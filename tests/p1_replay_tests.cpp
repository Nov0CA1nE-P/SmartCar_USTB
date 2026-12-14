#include "board_config.h"
#include "control.h"
#include "control_timing.h"
#include "encoder.h"
#include "encoder_driver.h"
#include "motor_driver.h"
#include "ring_tracker.h"
#include "roi_recorder.h"
#include "servo_driver.h"
#include "telemetry_ring.h"
#include "zebra_finish.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <vector>

namespace {

void Require(bool ok, const char *msg)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        std::abort();
    }
}

struct RecordedFrame {
    RoiFrameHeader header{};
    std::vector<uint8_t> pixels;
};

EncoderRawSample g_sim_left{};
EncoderRawSample g_sim_right{};
TelemetryRecord g_last_pushed{};
bool g_forward_telemetry = true;

} // namespace

extern "C" bool __real__Z14Telemetry_PushRK15TelemetryRecord(const TelemetryRecord &record);

extern "C" bool __wrap__Z14Telemetry_PushRK15TelemetryRecord(const TelemetryRecord &record)
{
    g_last_pushed = record;
    if (!g_forward_telemetry) return true;
    return __real__Z14Telemetry_PushRK15TelemetryRecord(record);
}

int Encoder_Init(Encoder *device, int pin, int)
{
    device->base_addr = static_cast<unsigned int>(pin);
    return 0;
}

void Encoder_Close(Encoder *) {}

int Encoder_ReadSample(Encoder *device, EncoderRawSample *sample)
{
    *sample = (device->base_addr == ENCODER_LEFT_PWM_PIN) ? g_sim_left : g_sim_right;
    return 0;
}

double Encoder_CalcSpeedFromSample(const EncoderRawSample *sample)
{
    if (sample == nullptr || !sample->valid || sample->full == 0) return 0.0;
    const double base = 1500000.0 / static_cast<double>(sample->full);
    return sample->dir_raw == 0 ? base : -base;
}

int Motor_Init(void) { return 0; }
void Motor_SetPwm(int, int) {}
void Motor_Stop(void) {}
void Motor_Close(void) {}
int Servo_Init(void) { return 0; }
void Servo_SetPulse(unsigned int) {}
void Servo_Close(void) {}

namespace {

EncoderRawSample MakeEncoderSample(uint32_t full, int dir_raw)
{
    EncoderRawSample s{};
    s.full = full;
    s.low = full / 2u;
    s.ctrl = 1u;
    s.dir_raw = dir_raw;
    s.valid = 1;
    return s;
}

std::vector<RecordedFrame> LoadRoiFile(const std::string &path, RoiFileHeader &out_hdr)
{
    std::ifstream in(path, std::ios::binary);
    Require(in.good(), "open ROI recording");
    in.read(reinterpret_cast<char *>(&out_hdr), sizeof(out_hdr));
    Require(in.good(), "read RoiFileHeader");
    Require(std::memcmp(out_hdr.magic, "AICRROI1", 8) == 0, "ROI magic match");
    Require(out_hdr.version == 1u && out_hdr.width == ROI_RECORDER_WIDTH && out_hdr.height == ROI_RECORDER_HEIGHT,
            "ROI header geometry match");
    Require(out_hdr.frame_header_size == sizeof(RoiFrameHeader) &&
            out_hdr.frame_pixel_bytes == ROI_RECORDER_PIXEL_BYTES,
            "ROI record dimensions match");

    std::vector<RecordedFrame> frames;
    while (true) {
        RecordedFrame item;
        if (!in.read(reinterpret_cast<char *>(&item.header), sizeof(item.header))) break;
        item.pixels.resize(out_hdr.frame_pixel_bytes);
        Require(static_cast<bool>(in.read(reinterpret_cast<char *>(item.pixels.data()),
                                          static_cast<std::streamsize>(item.pixels.size()))),
                "complete ROI frame payload");
        frames.push_back(std::move(item));
    }
    return frames;
}

std::vector<TelemetryRecord> LoadTelemetryFile(const std::string &path, TelemetryFileHeader &out_hdr)
{
    std::ifstream in(path, std::ios::binary);
    Require(in.good(), "open telemetry file");
    in.read(reinterpret_cast<char *>(&out_hdr), sizeof(out_hdr));
    Require(in.good(), "read TelemetryFileHeader");
    Require(std::memcmp(out_hdr.magic, "AICRTEL1", 8) == 0 && out_hdr.version == 1u &&
            out_hdr.record_size == sizeof(TelemetryRecord),
            "telemetry header valid");

    std::vector<TelemetryRecord> records;
    TelemetryRecord rec{};
    while (in.read(reinterpret_cast<char *>(&rec), sizeof(rec))) {
        records.push_back(rec);
    }
    return records;
}

struct FrameSynthesis {
    RoiFrameHeader roi{};
    ZebraFinishObservation zebra{};
    std::vector<ImagePoint> rings;
    ControlVisionSnapshot vision{};
    std::vector<uint8_t> pixels;
};

FrameSynthesis SynthesizeFrame(uint32_t frame_idx)
{
    FrameSynthesis out;
    out.pixels.assign(ROI_RECORDER_PIXEL_BYTES, static_cast<uint8_t>(20u + (frame_idx % 30u)));

    const uint64_t ts_ms = static_cast<uint64_t>(frame_idx) * 1000u / 60u;
    const bool start_zebra = (frame_idx >= 4u && frame_idx <= 12u);
    const bool finish_zebra = (frame_idx >= 1150u && frame_idx <= 1165u);
    const bool ring_visible = (frame_idx >= 295u && frame_idx <= 315u);
    const bool s_corridor = (frame_idx >= 480u && frame_idx <= 720u);
    const bool obstacle_slow = (frame_idx >= 820u && frame_idx <= 855u);

    float center = 80.0f;
    if (frame_idx >= 140u && frame_idx < 280u) {
        center = 80.0f + 16.0f * std::sin(static_cast<float>(frame_idx - 140u) * 0.05f);
    } else if (s_corridor) {
        center = 80.0f + 3.5f * std::sin(static_cast<float>(frame_idx - 480u) * 0.04f);
    } else if (frame_idx >= 900u && frame_idx < 1080u) {
        center = 80.0f - 18.0f * std::sin(static_cast<float>(frame_idx - 900u) * 0.045f);
    }

    const float far_err = (frame_idx >= 120u && frame_idx < 260u) ? 44.0f : 12.0f;

    out.zebra.frame_valid = true;
    out.zebra.detected = start_zebra || finish_zebra;
    if (out.zebra.detected) {
        const bool leaving_near = (frame_idx >= 9u && frame_idx <= 12u) || (frame_idx >= 1155u && frame_idx <= 1165u);
        out.zebra.near_row = leaving_near ? 6 : 30;
        out.zebra.far_row = static_cast<int16_t>(out.zebra.near_row + 16);
        out.zebra.left_col = 40;
        out.zebra.right_col = 120;
        out.zebra.stripe_count = 6;
    }

    int16_t ring_row = -1;
    int16_t ring_col = -1;
    if (ring_visible) {
        ring_row = static_cast<int16_t>(75 - static_cast<int>(frame_idx - 295u) * 2);
        ring_col = 82;
        out.rings.push_back({ring_row, ring_col});
        // Paint synthetic bright center on dark ring into raw ROI pixels
        for (int r = std::max(0, ring_row - 3); r <= std::min(96, ring_row + 3); ++r) {
            for (int c = std::max(0, ring_col - 5); c <= std::min(159, ring_col + 5); ++c) {
                const bool center_px = (std::abs(r - ring_row) <= 1 && std::abs(c - ring_col) <= 2);
                out.pixels[static_cast<size_t>(r) * ROI_RECORDER_WIDTH + c] = center_px ? 235u : 35u;
            }
        }
    }

    ControlCorridorTelemetry ctel{};
    ctel.state = s_corridor ? 1u : 0u;
    ctel.reject = s_corridor ? 0u : 3u;
    ctel.obs_rows = s_corridor ? 48u : 22u;
    ctel.far_rows = s_corridor ? 24u : 8u;
    ctel.far_res = s_corridor ? 4.5f : 28.0f;
    ctel.min_clr = s_corridor ? 11.25f : -1.0f;
    ctel.slope = s_corridor ? 0.04f : 0.0f;
    ctel.raw_center = center;
    ctel.target_col = center;
    ctel.out_center = center;
    ctel.frame_id = frame_idx;

    out.vision = {center, far_err, obstacle_slow, s_corridor, ctel};

    out.roi.timestamp_us = ts_ms * 1000u + 500u;
    out.roi.frame_id = frame_idx;
    out.roi.binary_threshold = 118u;
    out.roi.corridor_state = ctel.state;
    out.roi.corridor_reject = ctel.reject;
    out.roi.flags = static_cast<uint8_t>(
        ROI_FLAG_FRAME_VALID |
        (out.zebra.detected ? ROI_FLAG_ZEBRA_DETECTED : 0u) |
        (ring_visible ? ROI_FLAG_RING_DETECTED : 0u) |
        (obstacle_slow ? ROI_FLAG_OBSTACLE_SLOW : 0u) |
        (s_corridor ? ROI_FLAG_STRAIGHT_CORRIDOR : 0u));
    out.roi.turning_center_f = center;
    out.roi.far_curve_error = far_err;
    out.roi.ring_row = ring_row;
    out.roi.ring_col = ring_col;
    out.roi.zebra_near_row = out.zebra.near_row;
    return out;
}

void TestRecordAndExactReplay(const std::string &dir)
{
    const std::string roi_path = dir + "/aicar_frames.bin";
    const std::string tel_path = dir + "/aicar_telemetry.bin";

    Encoder_DriverInit();
    Control_Init();
    char summary[192]{};
    Require(Control_ApplySpeedPreset(610, summary, sizeof(summary)), "apply preset 610");
    Control_SetRunState(1);

    g_forward_telemetry = true;
    Require(Telemetry_Start(tel_path.c_str()), "start telemetry capture");
    Require(RoiRecorder_Start(roi_path.c_str()), "start ROI capture");

    ZebraFinishConfig zcfg;
    zcfg.stop_delay_ms = 0;
    ZebraFinishTracker zebra_tracker(zcfg);
    zebra_tracker.Start();
    RingStopConfig rcfg;
    rcfg.max_trigger_row = 60;
    rcfg.hold_ms = 1000;
    RingStopTracker ring_tracker(rcfg);

    constexpr uint32_t kTotalTicks = 4000;
    constexpr uint32_t kTotalFrames = 1200;
    int baseline_ring_stop_frame = -1;
    int baseline_zebra_stop_frame = -1;
    uint32_t next_frame = 0;

    for (uint32_t tick = 0; tick < kTotalTicks; ++tick) {
        const uint64_t tick_ms = static_cast<uint64_t>(tick) * 5u;
        while (next_frame < kTotalFrames && (static_cast<uint64_t>(next_frame) * 20000u) / kTotalFrames <= tick_ms) {
            const FrameSynthesis syn = SynthesizeFrame(next_frame);
            zebra_tracker.Update(syn.zebra, tick_ms);
            if (zebra_tracker.ConsumeStopEvent()) {
                Control_TriggerFinishStop();
                ring_tracker.Reset();
                if (baseline_zebra_stop_frame < 0) baseline_zebra_stop_frame = static_cast<int>(next_frame);
            } else if (ring_tracker.IsHolding() || !zebra_tracker.FinishSeen()) {
                const auto rres = ring_tracker.Update(syn.zebra.frame_valid, syn.rings, tick_ms, !zebra_tracker.FinishSeen());
                if (rres.event == RingStopEvent::RingStop) {
                    Control_SetRingHold(true);
                    zebra_tracker.PromoteStartIfWaiting(tick_ms);
                    if (baseline_ring_stop_frame < 0) baseline_ring_stop_frame = static_cast<int>(next_frame);
                } else if (rres.event == RingStopEvent::RingResume) {
                    Control_SetRingHold(false);
                }
            }
            Control_SetFinishApproach(Control_IsRunning() != 0 && zebra_tracker.FinishSeen() && !zebra_tracker.StopRequested());
            Control_PublishVisionSnapshot(syn.vision);
            Require(RoiRecorder_Push(syn.roi, syn.pixels.data(), syn.pixels.size()), "ROI push no drops");
            if ((next_frame & 7u) == 7u) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            ++next_frame;
        }

        const uint32_t full_base = (Control_IsRunning() != 0 && !Control_IsRingHeld())
            ? static_cast<uint32_t>(4200 + (tick % 600u))
            : 25000u;
        g_sim_left = MakeEncoderSample(full_base, 0);
        g_sim_right = MakeEncoderSample(full_base + 40u, 1);
        Control_UpdateWithTiming(0.005f, 5000u, 15u);
    }
    Require(next_frame == kTotalFrames, "pushed all 1200 frames");
    Require(baseline_ring_stop_frame > 295 && baseline_zebra_stop_frame > 1150,
            "baseline lap triggered both ring stop and finish zebra stop");

    RoiRecorder_Stop();
    Telemetry_Stop();
    Require(RoiRecorder_Dropped() == 0u && RoiRecorder_WrittenFrames() == kTotalFrames,
            "zero dropped frames in 1200-frame recording");

    RoiFileHeader roi_hdr{};
    TelemetryFileHeader tel_hdr{};
    const auto frames = LoadRoiFile(roi_path, roi_hdr);
    const auto telemetry = LoadTelemetryFile(tel_path, tel_hdr);
    Require(frames.size() == kTotalFrames && roi_hdr.drops == 0u, "loaded 1200 ROI frames with 0 drops");
    Require(telemetry.size() == kTotalTicks && tel_hdr.drops == 0u, "loaded 4000 telemetry records with 0 drops");

    // Replay deterministically without writing telemetry to disk
    g_forward_telemetry = false;
    Encoder_DriverInit();
    Control_Init();
    Require(Control_ApplySpeedPreset(610, summary, sizeof(summary)), "reapply preset 610");
    Control_SetRunState(1);

    zebra_tracker = ZebraFinishTracker(zcfg);
    zebra_tracker.Start();
    ring_tracker = RingStopTracker(rcfg);

    int replay_ring_stop_frame = -1;
    int replay_zebra_stop_frame = -1;
    size_t f_idx = 0;

    for (uint32_t tick = 0; tick < kTotalTicks; ++tick) {
        const uint64_t tick_ms = static_cast<uint64_t>(tick) * 5u;
        while (f_idx < frames.size() && (static_cast<uint64_t>(f_idx) * 20000u) / kTotalFrames <= tick_ms) {
            const auto &fh = frames[f_idx].header;
            ZebraFinishObservation obs{};
            obs.frame_valid = (fh.flags & ROI_FLAG_FRAME_VALID) != 0;
            obs.detected = (fh.flags & ROI_FLAG_ZEBRA_DETECTED) != 0;
            if (obs.detected) {
                obs.near_row = fh.zebra_near_row;
                obs.far_row = static_cast<int16_t>(fh.zebra_near_row + 16);
                obs.left_col = 40;
                obs.right_col = 120;
                obs.stripe_count = 6;
            }
            std::vector<ImagePoint> rings;
            if ((fh.flags & ROI_FLAG_RING_DETECTED) != 0 && fh.ring_row >= 0) {
                rings.push_back({fh.ring_row, fh.ring_col});
            }

            zebra_tracker.Update(obs, tick_ms);
            if (zebra_tracker.ConsumeStopEvent()) {
                Control_TriggerFinishStop();
                ring_tracker.Reset();
                if (replay_zebra_stop_frame < 0) replay_zebra_stop_frame = static_cast<int>(f_idx);
            } else if (ring_tracker.IsHolding() || !zebra_tracker.FinishSeen()) {
                const auto rres = ring_tracker.Update(obs.frame_valid, rings, tick_ms, !zebra_tracker.FinishSeen());
                if (rres.event == RingStopEvent::RingStop) {
                    Control_SetRingHold(true);
                    zebra_tracker.PromoteStartIfWaiting(tick_ms);
                    if (replay_ring_stop_frame < 0) replay_ring_stop_frame = static_cast<int>(f_idx);
                } else if (rres.event == RingStopEvent::RingResume) {
                    Control_SetRingHold(false);
                }
            }
            Control_SetFinishApproach(Control_IsRunning() != 0 && zebra_tracker.FinishSeen() && !zebra_tracker.StopRequested());

            ControlCorridorTelemetry ctel{};
            ctel.state = fh.corridor_state;
            ctel.reject = fh.corridor_reject;
            ctel.frame_id = fh.frame_id;
            ctel.obs_rows = (fh.corridor_state == 1u) ? 48u : 22u;
            ctel.far_rows = (fh.corridor_state == 1u) ? 24u : 8u;
            ctel.far_res = (fh.corridor_state == 1u) ? 4.5f : 28.0f;
            ctel.min_clr = (fh.corridor_state == 1u) ? 11.25f : -1.0f;
            ctel.slope = (fh.corridor_state == 1u) ? 0.04f : 0.0f;
            ctel.raw_center = fh.turning_center_f;
            ctel.target_col = fh.turning_center_f;
            ctel.out_center = fh.turning_center_f;

            Control_PublishVisionSnapshot({
                fh.turning_center_f,
                fh.far_curve_error,
                (fh.flags & ROI_FLAG_OBSTACLE_SLOW) != 0,
                (fh.flags & ROI_FLAG_STRAIGHT_CORRIDOR) != 0,
                ctel
            });
            ++f_idx;
        }

        const auto &expected = telemetry[tick];
        g_sim_left = MakeEncoderSample(expected.full_l, expected.dir_l);
        g_sim_right = MakeEncoderSample(expected.full_r, expected.dir_r);
        Control_UpdateWithTiming(0.005f, expected.period_us, expected.exec_us);

        Require(g_last_pushed.pulse == expected.pulse, "bit-exact pulse parity");
        Require(g_last_pushed.pwm_l == expected.pwm_l && g_last_pushed.pwm_r == expected.pwm_r,
                "bit-exact motor PWM parity");
        Require(g_last_pushed.ref_l == expected.ref_l && g_last_pushed.ref_r == expected.ref_r,
                "bit-exact ref speed parity");
        Require(g_last_pushed.pid_output == expected.pid_output, "bit-exact pid output parity");
        Require(g_last_pushed.flags == expected.flags, "bit-exact flags parity");
    }
    Require(replay_ring_stop_frame == baseline_ring_stop_frame, "bit-exact RING_STOP frame index");
    Require(replay_zebra_stop_frame == baseline_zebra_stop_frame, "bit-exact ZEBRA_STOP frame index");
    std::printf("PASS: 0-mismatch bit-exact replay across %u frames / %u ticks (ring=%d zebra=%d)\n",
                kTotalFrames, kTotalTicks, replay_ring_stop_frame, replay_zebra_stop_frame);

    // 100-config parameter sweep benchmark (< 5.0s required)
    const auto t0 = std::chrono::steady_clock::now();
    int configs_run = 0;
    const int presets[] = {500, 550, 580, 610, 650};
    const char *curve_cmds[] = {"CURVE_SLOW,0.35", "CURVE_SLOW,0.40", "CURVE_SLOW,0.45", "CURVE_SLOW,0.50", "CURVE_SLOW,0.55"};
    const char *dead_cmds[] = {"SERVO_DEAD,2", "SERVO_DEAD,4", "SERVO_DEAD,6", "SERVO_DEAD,8"};
    double best_score = 1e18;

    for (int preset : presets) {
        for (const char *curve_cmd : curve_cmds) {
            for (const char *dead_cmd : dead_cmds) {
                char rep[128]{};
                Encoder_DriverInit();
                Control_Init();
                Require(Control_ApplySpeedPreset(preset, rep, sizeof(rep)), "sweep preset");
                Require(Control_HandleRawCommand(curve_cmd, rep, sizeof(rep)) && std::strncmp(rep, "OK,", 3) == 0,
                        "sweep curve");
                Require(Control_HandleRawCommand(dead_cmd, rep, sizeof(rep)) && std::strncmp(rep, "OK,", 3) == 0,
                        "sweep deadband");
                Control_SetRunState(1);

                size_t sf = 0;
                double sum_abs_pwm = 0.0;
                for (uint32_t tick = 0; tick < kTotalTicks; ++tick) {
                    const uint64_t tick_ms = static_cast<uint64_t>(tick) * 5u;
                    while (sf < frames.size() && (static_cast<uint64_t>(sf) * 20000u) / kTotalFrames <= tick_ms) {
                        const auto &fh = frames[sf].header;
                        Control_PublishVisionSnapshot({
                            fh.turning_center_f, fh.far_curve_error,
                            (fh.flags & ROI_FLAG_OBSTACLE_SLOW) != 0,
                            (fh.flags & ROI_FLAG_STRAIGHT_CORRIDOR) != 0,
                            {fh.corridor_state, fh.corridor_reject, 0, 0, 0.0f, 0.0f, 0.0f,
                             fh.turning_center_f, fh.turning_center_f, fh.turning_center_f, fh.frame_id}
                        });
                        ++sf;
                    }
                    const auto &te = telemetry[tick];
                    g_sim_left = MakeEncoderSample(te.full_l, te.dir_l);
                    g_sim_right = MakeEncoderSample(te.full_r, te.dir_r);
                    Control_UpdateWithTiming(0.005f, 5000u, 10u);
                    sum_abs_pwm += std::abs(g_last_pushed.pwm_l) + std::abs(g_last_pushed.pwm_r);
                }
                if (sum_abs_pwm < best_score) best_score = sum_abs_pwm;
                ++configs_run;
            }
        }
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double sweep_sec = std::chrono::duration<double>(t1 - t0).count();
    Require(configs_run == 100 && sweep_sec < 5.0 && std::isfinite(best_score),
            "100-config sweep completed under 5.0s");
    std::printf("PASS: 100-config parameter sweep (400,000 ticks) completed in %.3fs\n", sweep_sec);
}

void TestMaxBytesCapAndCommands(const std::string &dir)
{
    const std::string cap_path = dir + "/capped_frames.bin";
    constexpr size_t kFrameRecordBytes = sizeof(RoiFrameHeader) + ROI_RECORDER_PIXEL_BYTES;
    constexpr size_t kCapBytes = sizeof(RoiFileHeader) + 10u * kFrameRecordBytes;
    std::vector<uint8_t> pixels(ROI_RECORDER_PIXEL_BYTES, 123u);

    Require(RoiRecorder_Start(cap_path.c_str(), kCapBytes), "start capped recorder");
    for (uint32_t i = 0; i < 25u; ++i) {
        RoiFrameHeader hdr{};
        hdr.frame_id = i;
        RoiRecorder_Push(hdr, pixels.data(), pixels.size());
    }
    RoiRecorder_Stop();

    struct stat st{};
    Require(stat(cap_path.c_str(), &st) == 0, "stat capped file");
    Require(static_cast<size_t>(st.st_size) == kCapBytes, "capped file did not exceed max_bytes");
    Require(RoiRecorder_WrittenFrames() == 10u && RoiRecorder_Dropped() >= 15u,
            "cap writes 10 frames and accounts drops");

    char reply[128]{};
    const std::string cmd_path = dir + "/cmd_frames.bin";
    Require(::setenv("AICAR_REC_PATH", cmd_path.c_str(), 1) == 0, "set AICAR_REC_PATH");

    Require(!RoiRecorder_HandleCommand("OTHER,1", reply, sizeof(reply), false), "ignore unrelated verb");
    Require(RoiRecorder_HandleCommand("REC_ROI", reply, sizeof(reply), false) &&
            std::strcmp(reply, "ERR,REC_ROI,BAD_ARG") == 0, "reject missing arg");
    Require(RoiRecorder_HandleCommand("REC_ROI,2", reply, sizeof(reply), false) &&
            std::strcmp(reply, "ERR,REC_ROI,BAD_ARG") == 0, "reject invalid arg");
    Require(RoiRecorder_HandleCommand("REC_ROI,1", reply, sizeof(reply), true) &&
            std::strcmp(reply, "ERR,REC_ROI,NOT_STOPPED") == 0, "reject when running");
    Require(RoiRecorder_HandleCommand("REC_ROI,1", reply, sizeof(reply), false) &&
            std::strcmp(reply, "OK,REC_ROI,1") == 0 && RoiRecorder_IsActive(), "start via REC_ROI,1");
    Require(RoiRecorder_HandleCommand("REC_ROI,1", reply, sizeof(reply), false) &&
            std::strcmp(reply, "OK,REC_ROI,1") == 0 && RoiRecorder_IsActive(), "idempotent REC_ROI,1");
    Require(RoiRecorder_HandleCommand("REC_ROI,0", reply, sizeof(reply), true) &&
            std::strcmp(reply, "ERR,REC_ROI,NOT_STOPPED") == 0 && RoiRecorder_IsActive(), "reject stop when busy");
    Require(RoiRecorder_HandleCommand("REC_ROI,0", reply, sizeof(reply), false) &&
            std::strcmp(reply, "OK,REC_ROI,0") == 0 && !RoiRecorder_IsActive(), "stop via REC_ROI,0");

    Require(::setenv("AICAR_REC_PATH", (dir + "/no_such_dir/fail.bin").c_str(), 1) == 0, "set bad path");
    Require(RoiRecorder_HandleCommand("REC_ROI,1", reply, sizeof(reply), false) &&
            std::strcmp(reply, "ERR,REC_ROI,START_FAILED") == 0 && !RoiRecorder_IsActive(),
            "report start failure");
    std::puts("PASS: max_bytes cap protection and REC_ROI command edge cases");
}

} // namespace

int main(int argc, char **argv)
{
    Require(argc == 2, "provide fixture dir");
    const std::string dir = argv[1];
    TestRecordAndExactReplay(dir);
    TestMaxBytesCapAndCommands(dir);
    return 0;
}

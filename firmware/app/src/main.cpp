#include <signal.h>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <mutex>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "zf_common_headfile.h"
#include "lq_ncnn.h"
#include <opencv2/opencv.hpp>

#include "beep_driver.h"
#include "board_config.h"
#include "control.h"
#include "image.h"
#include "init.h"
#include "motor_driver.h"
#include "ncnn_task.h"
#include "periodic_timer.h"
#include "protocol.h"
#include "ring_tracker.h"
#include "roi_recorder.h"
#include "servo_driver.h"
#include "telemetry_ring.h"
#include "vehicle_comm.h"
#include "voltage_driver.h"
#include "zebra_finish.h"

static_assert(std::atomic<bool>::is_always_lock_free, "Signal flag must be lock-free");
static_assert(MAX_VIDEO_LINE == ZebraFinishConfig::image_rows &&
              MAX_VIDEO_POINT == ZebraFinishConfig::image_cols,
              "Zebra geometry must match image dimensions");

static std::atomic<bool> g_program_running{true};
static std::atomic<int> g_transmit_fps{10};

static std::mutex g_run_mutex;
static std::uint64_t g_run_generation = 0;
static std::uint64_t g_applied_generation = 0;
static std::uint64_t g_finish_delay_ms = ZebraFinishConfig{}.stop_delay_ms;
static RingStopConfig g_ring_config{};
static bool g_zebra_enabled = true;
static bool g_ring_enabled = true;
static ZebraFinishTracker g_finish;
static RingStopTracker g_ring_tracker;

struct RunSnapshot {
    std::uint64_t generation = 0;
    bool running = false;
};

static std::uint64_t MonotonicMs(void)
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

static std::uint64_t MonotonicUs(void)
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

static RunSnapshot ReadRunSnapshot(void)
{
    const std::lock_guard<std::mutex> lock(g_run_mutex);
    return {g_run_generation, Control_IsRunning() != 0};
}

static void LogEvent(const char *tag, const char *message)
{
    printf("[%s] %s\n", tag, message);
    fflush(stdout);
    VehicleComm_SendText(message);
}

static std::string_view TrimSv(std::string_view text)
{
    constexpr auto ws = " \t\r\n";
    const auto first = text.find_first_not_of(ws);
    if (first == std::string_view::npos) return {};
    return text.substr(first, text.find_last_not_of(ws) - first + 1);
}

static bool ParseLongRange(std::string_view token, long lower, long upper, long &out)
{
    char buf[32];
    if (token.empty() || token.size() >= sizeof(buf)) return false;
    memcpy(buf, token.data(), token.size());
    buf[token.size()] = '\0';
    char *end = nullptr;
    errno = 0;
    const long val = strtol(buf, &end, 10);
    if (end != buf + token.size() || errno == ERANGE || val < lower || val > upper) return false;
    out = val;
    return true;
}

static bool HandleElementConfigCommand(const char *text, char *reply, size_t reply_size)
{
    if (text == nullptr || reply == nullptr || reply_size == 0) return false;
    std::string_view remaining(text);
    size_t sep = remaining.find(',');
    const std::string_view verb = TrimSv(remaining.substr(0, sep));

    if (verb == "FINISH_DELAY") {
        if (sep == std::string_view::npos) {
            snprintf(reply, reply_size, "ERR,FINISH_DELAY,BAD_ARG");
            return true;
        }
        remaining.remove_prefix(sep + 1);
        if (remaining.find(',') != std::string_view::npos) {
            snprintf(reply, reply_size, "ERR,FINISH_DELAY,BAD_ARG");
            return true;
        }
        long delay_ms = 0;
        if (!ParseLongRange(TrimSv(remaining), 0, static_cast<long>(ZebraFinishConfig::max_stop_delay_ms), delay_ms)) {
            snprintf(reply, reply_size, "ERR,FINISH_DELAY,BAD_ARG");
            return true;
        }
        const std::lock_guard<std::mutex> lock(g_run_mutex);
        if (Control_IsRunning() || Control_IsStartPending()) {
            snprintf(reply, reply_size, "ERR,FINISH_DELAY,NOT_STOPPED");
            return true;
        }
        g_finish_delay_ms = static_cast<std::uint64_t>(delay_ms);
        snprintf(reply, reply_size, "OK,FINISH_DELAY,%ld", delay_ms);
        return true;
    }

    if (verb == "RING_CFG") {
        if (sep == std::string_view::npos) {
            snprintf(reply, reply_size, "ERR,RING_CFG,BAD_ARG");
            return true;
        }
        remaining.remove_prefix(sep + 1);
        const size_t sep2 = remaining.find(',');
        if (sep2 == std::string_view::npos) {
            snprintf(reply, reply_size, "ERR,RING_CFG,BAD_ARG");
            return true;
        }
        const std::string_view f0 = TrimSv(remaining.substr(0, sep2));
        remaining.remove_prefix(sep2 + 1);
        if (remaining.find(',') != std::string_view::npos) {
            snprintf(reply, reply_size, "ERR,RING_CFG,BAD_ARG");
            return true;
        }
        const std::string_view f1 = TrimSv(remaining);
        long max_row = 0;
        long hold_ms = 0;
        if (!ParseLongRange(f0, RingStopConfig::kMinTriggerRow, RingStopConfig::kMaxTriggerRow, max_row) ||
            !ParseLongRange(f1, static_cast<long>(RingStopConfig::kMinHoldMs),
                            static_cast<long>(RingStopConfig::kMaxHoldMs), hold_ms)) {
            snprintf(reply, reply_size, "ERR,RING_CFG,BAD_ARG");
            return true;
        }
        const std::lock_guard<std::mutex> lock(g_run_mutex);
        if (Control_IsRunning() || Control_IsStartPending()) {
            snprintf(reply, reply_size, "ERR,RING_CFG,NOT_STOPPED");
            return true;
        }
        g_ring_config.max_trigger_row = static_cast<int>(max_row);
        g_ring_config.hold_ms = static_cast<std::uint64_t>(hold_ms);
        g_ring_tracker.SetConfig(g_ring_config);
        snprintf(reply, reply_size, "OK,RING_CFG,%ld,%ld", max_row, hold_ms);
        return true;
    }

    if (verb == "ELEM_EN") {
        if (sep == std::string_view::npos) {
            snprintf(reply, reply_size, "ERR,ELEM_EN,BAD_ARG");
            return true;
        }
        remaining.remove_prefix(sep + 1);
        const size_t sep2 = remaining.find(',');
        if (sep2 == std::string_view::npos) {
            snprintf(reply, reply_size, "ERR,ELEM_EN,BAD_ARG");
            return true;
        }
        const std::string_view f0 = TrimSv(remaining.substr(0, sep2));
        remaining.remove_prefix(sep2 + 1);
        if (remaining.find(',') != std::string_view::npos) {
            snprintf(reply, reply_size, "ERR,ELEM_EN,BAD_ARG");
            return true;
        }
        const std::string_view f1 = TrimSv(remaining);
        long z_en = 0, r_en = 0;
        if (!ParseLongRange(f0, 0, 1, z_en) || !ParseLongRange(f1, 0, 1, r_en)) {
            snprintf(reply, reply_size, "ERR,ELEM_EN,BAD_ARG");
            return true;
        }
        const std::lock_guard<std::mutex> lock(g_run_mutex);
        if (Control_IsRunning() || Control_IsStartPending()) {
            snprintf(reply, reply_size, "ERR,ELEM_EN,NOT_STOPPED");
            return true;
        }
        g_zebra_enabled = (z_en != 0);
        g_ring_enabled = (r_en != 0);
        snprintf(reply, reply_size, "OK,ELEM_EN,%ld,%ld", z_en, r_en);
        return true;
    }

    return false;
}

static void ProcessElementsFrame(const RunSnapshot &captured_session,
                                 const ImageZebraObservation &image,
                                 std::uint64_t now_ms,
                                 std::uint64_t frame,
                                 const std::vector<ImagePoint> &rings)
{
    RingUpdateResult ring_result{};
    ZebraFinishPhase previous = ZebraFinishPhase::IDLE;
    ZebraFinishPhase current = ZebraFinishPhase::IDLE;
    bool finish_event = false;
    bool stop_event = false;
    bool session_changed = false;
    bool applied_valid = false;
    std::uint64_t delay_ms = 0;
    std::uint64_t session = 0;

    {
        const std::lock_guard<std::mutex> lock(g_run_mutex);
        previous = g_finish.GetPhase();
        const bool running = (Control_IsRunning() != 0) && g_program_running.load();
        if (g_applied_generation != g_run_generation) {
            Control_SetRingHold(false);
            g_ring_tracker.SetConfig(g_ring_config);
            g_ring_tracker.Reset();
            session_changed = true;
            g_applied_generation = g_run_generation;
            ZebraFinishConfig config;
            config.stop_delay_ms = g_finish_delay_ms;
            g_finish = ZebraFinishTracker(config);
            if (running && g_zebra_enabled) {
                g_finish.Start();
            }
        }
        if (!running) {
            Control_SetRingHold(false);
            if (!g_finish.StopRequested()) {
                g_finish.Reset();
            }
        } else {
            ZebraFinishObservation observation{
                image.frame_valid, image.detected,
                image.near_row, image.far_row,
                image.left_col, image.right_col,
                image.stripe_count
            };
            if (!captured_session.running || captured_session.generation != g_run_generation) {
                observation.frame_valid = false;
            }
            applied_valid = observation.frame_valid;
            if (g_zebra_enabled) {
                g_finish.Update(observation, now_ms);
                finish_event = g_finish.ConsumeFinishEvent();
                stop_event = g_finish.ConsumeStopEvent();
            }
            if (stop_event) {
                Control_TriggerFinishStop();
                g_ring_tracker.Reset();
            } else if (g_ring_enabled && (g_ring_tracker.IsHolding() || !g_finish.FinishSeen())) {
                ring_result = g_ring_tracker.Update(applied_valid, rings, now_ms, !g_finish.FinishSeen(),
                                                    Control_IsRingBrakeDone() && !NcnnTask_IsBusy());
                if (ring_result.event == RingStopEvent::RingStop) {
                    Control_SetRingHold(true);
                    if (g_zebra_enabled && g_finish.GetPhase() == ZebraFinishPhase::WAIT_START_ZEBRA) {
                        g_finish.PromoteStartIfWaiting(now_ms);
                    }
                } else if (ring_result.event == RingStopEvent::RingResume) {
                    Control_SetRingHold(false);
                }
            }
        }
        Control_SetFinishApproach(running && g_zebra_enabled && g_finish.FinishSeen() && !g_finish.StopRequested());
        current = g_finish.GetPhase();
        delay_ms = g_finish_delay_ms;
        session = g_run_generation;
    }

    char message[224];
    if (previous != current || session_changed) {
        snprintf(message, sizeof(message),
                 "ZEBRA_PHASE,%s,session=%llu,frame=%llu,time_ms=%llu,valid=%d,detected=%d,near=%d,delay_ms=%llu",
                 ZebraFinishPhaseName(current),
                 static_cast<unsigned long long>(session),
                 static_cast<unsigned long long>(frame),
                 static_cast<unsigned long long>(now_ms),
                 static_cast<int>(applied_valid),
                 static_cast<int>(image.detected),
                 static_cast<int>(image.near_row),
                 static_cast<unsigned long long>(delay_ms));
        LogEvent("Zebra", message);
    }

    if (ring_result.event == RingStopEvent::RingStop) {
        char img_path[160];
        snprintf(img_path, sizeof(img_path), "%s%u.jpg",
                 NCNN_MODEL_IMAGE_PREFIX, ring_result.ring_index);
        const bool queued = NcnnTask_TriggerInfer(img_path);
        snprintf(message, sizeof(message),
                 "RING_STOP,idx=%u,row=%d,col=%d,img=%s,infer=%s",
                 ring_result.ring_index,
                 static_cast<int>(ring_result.trigger_center.x),
                 static_cast<int>(ring_result.trigger_center.y),
                 img_path,
                 queued ? "QUEUED" : "REJECTED");
        LogEvent("Ring", message);
    } else if (ring_result.event == RingStopEvent::RingResume) {
        LogEvent("Ring", "RING_RESUME");
    }

    if (finish_event) {
        LogEvent("Zebra", "ZEBRA_FINISH_SEEN,VISUAL_RETURN_ONLY");
    }
    if (stop_event) {
        LogEvent("Zebra", "ZEBRA_STOP_REQUESTED");
    }
}

static int g_start_button_fd = -1;
static bool g_start_button_rewind = true;

static void CloseStartButton(void)
{
    if (g_start_button_fd >= 0) close(g_start_button_fd);
    g_start_button_fd = -1;
    g_start_button_rewind = true;
}

// Read errors must not be interpreted as a pressed (low) start key.
static int ReadStartButton(void)
{
    if (g_start_button_fd < 0) g_start_button_fd = open(KEY_BEGIN, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (g_start_button_fd < 0) return -1;
    if (g_start_button_rewind && lseek(g_start_button_fd, 0, SEEK_SET) < 0) {
        if (errno != ESPIPE && errno != EINVAL) {
            CloseStartButton();
            return -1;
        }
        g_start_button_rewind = false;
    }
    unsigned char value = 0xff;
    const ssize_t count = read(g_start_button_fd, &value, 1);
    const int level = DecodeStartButtonRead(static_cast<long>(count), value);
    if (level < 0) CloseStartButton();
    return level;
}

static void UpdateStartButton(std::uint64_t now_ms)
{
    const int level = ReadStartButton();
    StartButtonEvent event;
    {
        const std::lock_guard<std::mutex> lock(g_run_mutex);
        event = Control_UpdateStartButton(level, now_ms);
        if (event == StartButtonEvent::Started) {
            ++g_run_generation;
        }
    }
    const char *message = nullptr;
    if (event == StartButtonEvent::Queued) message = "KEY_START,PENDING,2000ms";
    else if (event == StartButtonEvent::Started) message = "KEY_START,RUNNING";
    else if (event == StartButtonEvent::Cancelled) message = "KEY_START,CANCELLED,READ_ERROR";
    if (message != nullptr) {
        LogEvent("Key", message);
    }
}

static void OnSignal(int signal_number)
{
    (void)signal_number;
    g_program_running.store(false);
    Control_NotifySignalStop();
}

static void OnCommand(const char *text)
{
    char reply[256];
    if (Control_HandleRawCommand(text, reply, sizeof(reply))) {
        LogEvent("Command", reply);
        return;
    }
    if (HandleElementConfigCommand(text, reply, sizeof(reply))) {
        LogEvent("Command", reply);
        return;
    }
    const bool busy = (Control_IsRunning() != 0) || Control_IsStartPending();
    if (RoiRecorder_HandleCommand(text, reply, sizeof(reply), busy)) {
        LogEvent("Command", reply);
        return;
    }
    if (NcnnTask_HandleCommand(text, reply, sizeof(reply), busy)) {
        LogEvent("Command", reply);
        return;
    }

    ProtocolCommand command;
    if (Protocol_ParseCommand(text, &command) != 0) {
        return;
    }

    printf("[Command] %s\n", text);
    fflush(stdout);

    if (strcmp(command.type, "START") == 0) {
        const std::lock_guard<std::mutex> lock(g_run_mutex);
        if (g_program_running.load()) {
            const bool was_running = Control_IsRunning() != 0;
            Control_SetRunState(1);
            if (!was_running) ++g_run_generation;
        }
    } else if (strcmp(command.type, "STOP") == 0) {
        const std::lock_guard<std::mutex> lock(g_run_mutex);
        Control_SetRunState(0);
        ++g_run_generation;
    } else if (strcmp(command.type, "PING") == 0) {
        VehicleComm_SendText("PONG");
    } else if (strcmp(command.type, "BATTERY") == 0) {
        char msg[32] = {};
        snprintf(msg, sizeof(msg), "battery: %.2f", Voltage_Read());
        VehicleComm_SendText(msg);
    } else if (strcmp(command.type, "SET_FPS") == 0 && command.param_count >= 1) {
        int fps = atoi(command.params[0]);
        if (fps < 1) fps = 1;
        if (fps > 60) fps = 60;
        g_transmit_fps = fps;
    } else if (Control_HandleCommand(&command) != 0) {
        // Handled by control module
    } else {
        VehicleComm_SendText("ERROR,UNKNOWN_COMMAND");
    }
}

int main(int argc, char **argv)
{
    signal(SIGINT, OnSignal);

    bool race_mode = false;
    bool record_roi = false;
    int speed_preset = 550;
    if (const char *env = getenv("AICAR_RACE"); env != nullptr && env[0] == '1') {
        race_mode = true;
    }
    if (const char *env = getenv("AICAR_RECORD"); env != nullptr && env[0] == '1') {
        record_roi = true;
    }
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--race") == 0) {
            race_mode = true;
        } else if (strcmp(argv[i], "--record") == 0) {
            record_roi = true;
        } else if (strncmp(argv[i], "--preset=", 9) == 0) {
            char *end = nullptr;
            const long v = strtol(argv[i] + 9, &end, 10);
            if (end == argv[i] + 9 || *end != '\0' ||
                (v != 500 && v != 550 && v != 580 && v != 610 && v != 650)) {
                printf("[ERR] 不支持的档位: %s (可选: 500 / 550 / 580 / 610 / 650)\n", argv[i]);
                return 2;
            }
            speed_preset = static_cast<int>(v);
        } else {
            printf("[ERR] 未知参数: %s (支持: --race --record --preset=500|550|580|610|650)\n", argv[i]);
            return 2;
        }
    }

    if (systemInit(OnCommand, &g_program_running, !race_mode) != 0) {
        printf("systemInit failed\n");
        Servo_Close();
        Motor_Close();
        return 1;
    }

    if (record_roi && !RoiRecorder_Start()) {
        printf("[WARN] ROI recorder failed to start\n");
    }

    char preset_summary[192] = {};
    if (!Control_ApplySpeedPreset(speed_preset, preset_summary, sizeof(preset_summary))) {
        printf("[ERR] 应用速度档位 %d 失败\n", speed_preset);
        return 2;
    }

    char startup_msg[224];
    snprintf(startup_msg, sizeof(startup_msg),
             "STARTUP,MODE=%s,PRESET=%d,ZEBRA_DELAY=%llu,RING_ROW=%d,RING_HOLD=%llu,BEEP_PIN=%d,MODEL=%s",
             race_mode ? "RACE" : "WEB",
             speed_preset,
             static_cast<unsigned long long>(g_finish_delay_ms),
             g_ring_config.max_trigger_row,
             static_cast<unsigned long long>(g_ring_config.hold_ms),
             Beep_GetPin(),
             NcnnTask_IsModelReady() ? "READY" : "NONE");
    LogEvent("System", startup_msg);
    if (!race_mode) {
        char tel_reply[32] = {};
        Control_HandleRawCommand("LOG_TEL,1", tel_reply, sizeof(tel_reply));
    }
    printf("==================================================\n");
    printf("[就绪] 决赛W5b(可行域直线走廊+终点高速停稳+ABS) %s | 档位=%d | %s\n",
           race_mode ? "离线静默" : "网页调试", speed_preset, preset_summary);
    printf("[就绪] 模型=%s | 蜂鸣器=GPIO%d | 请按实体键发车 (Ctrl+C 随时急停)\n",
           NcnnTask_IsModelReady() ? "已加载" : "未加载", Beep_GetPin());
    printf("==================================================\n");
    fflush(stdout);

    int frame_index = 0;
    std::uint64_t element_frame = 0;
    while (g_program_running.load()) {
        if (Control_TakeEncoderFault()) {
            {
                const std::lock_guard<std::mutex> lock(g_run_mutex);
                ++g_run_generation;
            }
            LogEvent("Control", "MOTOR_FAULT,ENC_INVALID");
        }

        const std::uint64_t now_ms = MonotonicMs();
        UpdateStartButton(now_ms);
        const RunSnapshot captured_session = ReadRunSnapshot();
        {
            const std::lock_guard<std::mutex> lock(g_run_mutex);
            const bool ring_gate = g_ring_enabled && !g_ring_tracker.IsHolding() &&
                                   !g_ring_tracker.IsInCooldown(now_ms) && !g_finish.FinishSeen();
            Image_SetRingDetectionEnabled(ring_gate);
        }
        const int image_result = Image_Update();
        ImageZebraObservation zebra = Image_GetZebraObservation();
        if (image_result != 0) {
            zebra.frame_valid = false;
            Control_InvalidateVision();
        }
        ProcessElementsFrame(captured_session, zebra, MonotonicMs(), element_frame++,
                             Image_GetTargetRingCenters());
        if (image_result != 0) {
            usleep(1000);
            continue;
        }

        const ImagePathDiagnostics path_diag = Image_GetPathDiagnostics();
        ControlCorridorTelemetry ctel{};
        ctel.state = static_cast<uint8_t>(path_diag.corridor_state);
        ctel.reject = static_cast<uint8_t>(path_diag.corridor_reject);
        ctel.obs_rows = path_diag.corridor_obs_rows;
        ctel.far_rows = path_diag.corridor_far_rows;
        ctel.far_res = path_diag.corridor_far_res;
        ctel.min_clr = path_diag.corridor_min_clr;
        ctel.slope = path_diag.corridor_slope;
        ctel.raw_center = path_diag.corridor_raw_center;
        ctel.target_col = path_diag.corridor_target_col;
        ctel.out_center = path_diag.corridor_out_center;
        ctel.frame_id = static_cast<uint32_t>(frame_index);
        Control_PublishVisionSnapshot({Image_GetTurningCenterF(), path_diag.far_curve_error,
                                       path_diag.obstacle_slow, path_diag.straight_corridor, ctel});

        if (RoiRecorder_IsActive() && Control_IsRunning() != 0) {
            ImagePoint ring_pt{-1, -1};
            const bool ring_detected = Image_GetTargetRingCenter(&ring_pt);
            RoiFrameHeader hdr{};
            hdr.timestamp_us = MonotonicUs();
            hdr.frame_id = static_cast<uint32_t>(frame_index);
            hdr.binary_threshold = binary_threshold;
            hdr.corridor_state = ctel.state;
            hdr.corridor_reject = ctel.reject;
            hdr.flags = static_cast<uint8_t>(
                ROI_FLAG_FRAME_VALID |
                (zebra.detected ? ROI_FLAG_ZEBRA_DETECTED : 0u) |
                (ring_detected ? ROI_FLAG_RING_DETECTED : 0u) |
                (path_diag.obstacle_slow ? ROI_FLAG_OBSTACLE_SLOW : 0u) |
                (path_diag.straight_corridor ? ROI_FLAG_STRAIGHT_CORRIDOR : 0u));
            hdr.turning_center_f = Image_GetTurningCenterF();
            hdr.far_curve_error = path_diag.far_curve_error;
            hdr.ring_row = ring_pt.x;
            hdr.ring_col = ring_pt.y;
            hdr.zebra_near_row = zebra.near_row;
            RoiRecorder_Push(hdr, &g_VideoImageData[0][0], MAX_VIDEO_LINE * MAX_VIDEO_POINT);
        }

        if (!race_mode) {
            int fps = g_transmit_fps.load();
            if (fps < 1) fps = 1;
            if (fps > 60) fps = 60;
            int divider = CAMERA_FPS / fps;
            if (divider < 1) divider = 1;
            if ((frame_index % divider) == 0) {
                Image_DrawOverlay();
                const cv::Mat *img = Image_GetOverlayFrame();
                if (img != nullptr && !img->empty()) {
                    std::vector<unsigned char> jpeg;
                    cv::imencode(".jpg", *img, jpeg);
                    char meta[128];
                    if (Protocol_BuildImageMeta(Image_GetTurningCenter(), fps, meta, sizeof(meta)) >= 0) {
                        VehicleComm_SendImage(jpeg.data(), jpeg.size(), meta);
                    }
                }
            }
        }

        frame_index++;
    }

    Control_RequestShutdown();
    while (!Control_IsShutdownApplied()) usleep(1000);
    PeriodicTimer_Stop();
    CloseStartButton();
    Servo_Close();
    Motor_Close();
    RoiRecorder_Stop();
    Telemetry_Stop();
    NcnnTask_Stop();
    Beep_Close();
    Image_Release();
    fflush(stdout);
    std::_Exit(1);
}

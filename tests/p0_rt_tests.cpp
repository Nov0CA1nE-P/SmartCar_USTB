#include "board_config.h"
#include "control.h"
#include "control_timing.h"
#include "encoder_driver.h"
#include "motor_driver.h"
#include "periodic_timer.h"
#include "pwm_controller.h"
#include "servo_driver.h"
#include "telemetry_ring.h"

#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <time.h>
#include <unistd.h>

using namespace std::chrono_literals;

namespace {
void Require(bool success, const char *message)
{
    if (!success) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::abort();
    }
}

constexpr uint32_t kStressCount = 100000;
constexpr size_t kTimedCount = 100;
constexpr const char *kPwmPrefix = "/sys/class/pwm/";
constexpr const char *kLeftDuty = "pwmchip2/pwm0/duty_cycle";
constexpr const char *kRightDuty = "pwmchip1/pwm0/duty_cycle";

struct DeviceProbe {
    const char *leaf;
    std::atomic<int> fd{-1};
    int opens = 0;
    int writes = 0;
    int fail_writes = 0;
    bool return_zero = false;
};

DeviceProbe g_left{kLeftDuty}, g_right{kRightDuty}, g_servo{"servo"};
DeviceProbe *const kProbes[] = {&g_left, &g_right, &g_servo};
std::string g_fixture;
bool g_encoder_valid = true;
uint32_t g_sample_number = 0;
TelemetryRecord g_last_record{};
bool g_forward_records = false;

std::string LocalPath(const char *path)
{
    const size_t prefix_length = std::strlen(kPwmPrefix);
    if (std::strncmp(path, kPwmPrefix, prefix_length) == 0) return g_fixture + '/' + (path + prefix_length);
    if (std::strcmp(path, SERVO_PWM_DEVICE) == 0) return g_fixture + "/servo";
    return path;
}

void CreateFile(const std::string &path)
{
    std::ofstream stream(path, std::ios::binary);
    Require(stream.good(), "create local fixture file");
}

std::string ReadText(const std::string &path)
{
    std::ifstream stream(path, std::ios::binary);
    Require(stream.good(), "read local fixture file");
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

uint16_t ReadServoPulse()
{
    const std::string bytes = ReadText(g_fixture + "/servo");
    uint16_t pulse = 0;
    Require(bytes.size() == sizeof(pulse), "servo writes precisely two raw bytes");
    std::memcpy(&pulse, bytes.data(), sizeof(pulse));
    return pulse;
}
}

extern "C" int __real_open(const char *path, int flags, ...);
extern "C" int __real_close(int fd);
extern "C" FILE *__real_fopen(const char *path, const char *mode);
extern "C" int __real_stat(const char *path, struct stat *status);
extern "C" ssize_t __real_write(int fd, const void *data, size_t length);
extern "C" bool __real__Z14Telemetry_PushRK15TelemetryRecord(const TelemetryRecord &record);

extern "C" int __wrap_open(const char *path, int flags, ...)
{
    int mode = 0;
    if (flags & O_CREAT) {
        va_list args;
        va_start(args, flags);
        mode = va_arg(args, int);
        va_end(args);
    }
    const auto local_path = LocalPath(path);
    const int fd = __real_open(local_path.c_str(), flags, mode);
    for (auto *probe : kProbes) {
        if (local_path == g_fixture + '/' + probe->leaf && fd >= 0) {
            Require((flags & (O_ACCMODE | O_CLOEXEC)) == (O_WRONLY | O_CLOEXEC), "actuator fd flags");
            probe->fd.store(fd);
            ++probe->opens;
        }
    }
    return fd;
}

extern "C" int __wrap_close(int fd)
{
    if (fd >= 0) {
        for (auto *probe : kProbes) {
            int expected = fd;
            probe->fd.compare_exchange_strong(expected, -1);
        }
    }
    return __real_close(fd);
}

extern "C" FILE *__wrap_fopen(const char *path, const char *mode)
{
    return __real_fopen(LocalPath(path).c_str(), mode);
}

extern "C" int __wrap_stat(const char *path, struct stat *status)
{
    return __real_stat(LocalPath(path).c_str(), status);
}

extern "C" ssize_t __wrap_write(int fd, const void *data, size_t length)
{
    for (auto *probe : kProbes) {
        if (probe->fd.load() != fd) continue;
        ++probe->writes;
        if (probe->fail_writes > 0) {
            --probe->fail_writes;
            errno = EIO;
            return -1;
        }
        const auto result = __real_write(fd, data, length);
        return probe->return_zero && result == static_cast<ssize_t>(length) ? 0 : result;
    }
    return __real_write(fd, data, length);
}

extern "C" bool __wrap__Z14Telemetry_PushRK15TelemetryRecord(const TelemetryRecord &record)
{
    g_last_record = record;
    if (!g_forward_records) return true;
    Require(__real__Z14Telemetry_PushRK15TelemetryRecord(record), "paced telemetry push never drops");
    return true;
}

int Encoder_Init(Encoder *device, int pin, int)
{
    device->base_addr = static_cast<unsigned int>(pin);
    return 0;
}

void Encoder_Close(Encoder *) {}

int Encoder_ReadSample(Encoder *device, EncoderRawSample *sample)
{
    const bool right = device->base_addr == ENCODER_RIGHT_PWM_PIN;
    *sample = {++g_sample_number, 34, 289, right ? 1 : 0, g_encoder_valid ? 1 : 0};
    return 0;
}

double Encoder_CalcSpeedFromSample(const EncoderRawSample *sample)
{
    return sample->dir_raw == 0 ? 50.0 : -50.0;
}

namespace {
void TestPersistentDevices()
{
    Servo_SetPulse(1510);
    Require(g_servo.opens == 0, "missing servo is harmless");
    CreateFile(g_fixture + "/servo");
    Require(Servo_Init() == 0 && g_servo.opens == 1 && g_servo.writes == 1, "servo opens and writes once at init");
    Require(ReadServoPulse() == SERVO_MID_VALUE, "servo neutral payload");
    Servo_SetPulse(SERVO_MID_VALUE);
    Require(g_servo.writes == 1, "identical servo pulse makes no write");
    Servo_SetPulse(3000);
    Servo_SetPulse(2000);
    Require(ReadServoPulse() == SERVO_MAX_VALUE && g_servo.writes == 2 && g_servo.opens == 1, "clamp before dirty-check");
    g_servo.fail_writes = 1;
    g_servo.return_zero = true;
    Servo_SetPulse(1300);
    Servo_SetPulse(SERVO_MIN_VALUE);
    Require(ReadServoPulse() == SERVO_MIN_VALUE && g_servo.writes == 4 && g_servo.opens == 2, "servo error reopens; legacy zero return is accepted");
    g_servo.return_zero = false;
    const int servo_fd = g_servo.fd.load();
    Servo_Close();
    Require(fcntl(servo_fd, F_GETFD) < 0 && errno == EBADF, "servo close releases fd");
    Require(Servo_Init() == 0 && Servo_Init() == 0 && g_servo.writes == 6, "servo init writes even when pulse is unchanged");

    const std::string left_path = g_fixture + "/pwmchip2/pwm0/";
    const std::string right_path = g_fixture + "/pwmchip1/pwm0/";
    Require(mkdir((g_fixture + "/pwmchip2").c_str(), 0700) == 0 && mkdir(left_path.c_str(), 0700) == 0 &&
            mkdir((g_fixture + "/pwmchip1").c_str(), 0700) == 0 && mkdir(right_path.c_str(), 0700) == 0, "create fake sysfs directories");
    PwmController pwm;
    Require(pwm.duty_fd == -1 && PwmController_Init(&pwm, MOTOR_LEFT_PWM_PIN, 0) == 0 && pwm.duty_fd == -1,
            "PWM defaults closed and tolerates a late duty attribute");
    CreateFile(left_path + "duty_cycle");
    Require(PwmController_SetDutyCycle(&pwm, 25000) == 0 && g_left.opens == 1, "PWM lazy open");
    const int duty_fd = pwm.duty_fd;
    Require(PwmController_SetDutyCycle(&pwm, 26000) == 0 && pwm.duty_fd == duty_fd && g_left.opens == 1 &&
            ReadText(left_path + "duty_cycle") == "26000", "PWM overwrites from offset zero on one fd");
    g_left.fail_writes = 1;
    Require(PwmController_SetDutyCycle(&pwm, 27000) == 0 && g_left.opens == 2 &&
            ReadText(left_path + "duty_cycle") == "27000", "PWM reopens after write failure");
    const int reopened_duty_fd = pwm.duty_fd;
    PwmController_Close(&pwm);
    Require(pwm.duty_fd == -1 && fcntl(reopened_duty_fd, F_GETFD) < 0 && errno == EBADF, "PWM close releases fd");

    CreateFile(right_path + "duty_cycle");
    Require(Motor_Init() == 0, "kernel PWM motor init");
    for (const auto &path : {left_path, right_path}) {
        Require(ReadText(path + "period") == "50000" && ReadText(path + "polarity") == "inversed" &&
                ReadText(path + "duty_cycle") == "25000" && ReadText(path + "enable") == "1", "unchanged motor configuration");
    }
    Motor_SetPwm(-2000, 2000);
    Require(ReadText(left_path + "duty_cycle") == "20000" && ReadText(right_path + "duty_cycle") == "30000", "unchanged motor mapping");
    const int left_before = g_left.writes;
    const int right_before = g_right.writes;
    Motor_Stop();
    Motor_Stop();
    Require(g_left.writes == left_before + 2 && g_right.writes == right_before + 2 &&
            ReadText(left_path + "duty_cycle") == "25000" && ReadText(right_path + "duty_cycle") == "25000",
            "each stop still writes both neutral duties");
    std::puts("PASS: persistent PWM and servo recovery, binary payload, and unconditional neutral stop");
}

ControlVisionSnapshot MakeVision(uint32_t frame_id)
{
    ControlVisionSnapshot frame{};
    frame.turning_center_f = 50.25f + static_cast<float>(frame_id % 61u);
    frame.far_curve_error = static_cast<float>(frame_id * 7u % 81u);
    frame.obstacle_slow = (frame_id & 2u) != 0;
    frame.straight_corridor = (frame_id & 1u) != 0;
    frame.corridor = {static_cast<uint8_t>(frame_id % 3u), static_cast<uint8_t>(frame_id % 11u),
                      static_cast<uint8_t>(frame_id % 160u), static_cast<uint8_t>(frame_id % 32u),
                      frame.turning_center_f + 0.5f, 0.25f, -0.5f,
                      frame.turning_center_f - 1.0f, frame.turning_center_f + 1.0f, frame.turning_center_f, frame_id};
    return frame;
}

void CheckVision(const TelemetryRecord &record)
{
    const auto expected = MakeVision(record.frame_id);
    const auto &corridor = expected.corridor;
    Require(record.center == expected.turning_center_f && record.far_curve_error == expected.far_curve_error &&
            ((record.flags & TEL_OBSTACLE_SLOW) != 0) == expected.obstacle_slow &&
            ((record.flags & TEL_STRAIGHT_CORRIDOR) != 0) == expected.straight_corridor &&
            record.corridor_state == corridor.state && record.reject == corridor.reject &&
            record.obs_rows == corridor.obs_rows && record.far_rows == corridor.far_rows &&
            record.far_res == corridor.far_res && record.min_clr == corridor.min_clr && record.slope == corridor.slope &&
            record.raw_center == corridor.raw_center && record.target_col == corridor.target_col &&
            record.out_center == corridor.out_center, "tick observed one complete vision frame");
    Require(record.fresh_cnt == (corridor.state == 1) && record.held_cnt == (corridor.state == 2) &&
            record.off_cnt == (corridor.state == 0), "one corridor count per tick");
}

void TestVisionPublication()
{
    Control_Init();
    Control_PublishVisionSnapshot(MakeVision(0));
    std::atomic<bool> go{false};
    std::thread writer([&] {
        while (!go.load(std::memory_order_acquire)) std::this_thread::yield();
        for (uint32_t frame = 1; frame <= kStressCount; ++frame) {
            Control_PublishVisionSnapshot(MakeVision(frame));
            if (frame % 32u == 0) std::this_thread::yield();
        }
    });
    go.store(true, std::memory_order_release);
    uint32_t last_frame = 0;
    for (uint32_t tick = 0; tick < kStressCount; ++tick) {
        Control_Update5ms();
        CheckVision(g_last_record);
        Require(g_last_record.frame_id >= last_frame, "latest vision never goes backwards");
        last_frame = g_last_record.frame_id;
    }
    writer.join();
    Control_Update5ms();
    Require(g_last_record.frame_id == kStressCount, "final publication becomes visible");
    CheckVision(g_last_record);
    std::puts("PASS: 100000 concurrent vision publications; no torn tick snapshots");
}

void TestConfigMailbox()
{
    Control_Init();
    Control_SetServoPid(1.0f, 0.0f, 0.002f);
    std::atomic<bool> go{false};
    const auto publish = [&](float kp, float kd) {
        while (!go.load(std::memory_order_acquire)) std::this_thread::yield();
        for (uint32_t index = 0; index < kStressCount / 2u; ++index) {
            Control_SetServoPid(kp, 0.0f, kd);
            if (index % 32u == 0) std::this_thread::yield();
        }
    };
    std::thread writer_a(publish, 1.0f, 0.002f);
    std::thread writer_b(publish, 4.0f, 0.006f);
    go.store(true, std::memory_order_release);
    float previous = 0.0f;
    for (uint32_t tick = 0; tick < kStressCount; ++tick) {
        const float error = tick % 2u ? 2.0f : 3.0f;
        Control_SetTurningCenterF(IMAGE_CENTER_X + error);
        Control_Update5ms();
        const float dt = ClampControlDt(static_cast<float>(g_last_record.period_us) / 1000000.0f);
        const float derivative = (error - previous) / dt;
        const float expected_a = error + 0.002f * derivative;
        const float expected_b = 4.0f * error + 0.006f * derivative;
        const float actual = g_last_record.pid_output;
        Require(std::fabs(actual - expected_a) < 0.0001f || std::fabs(actual - expected_b) < 0.0001f,
                "tick uses a complete pair of mailbox gains");
        previous = error;
    }
    writer_a.join();
    writer_b.join();
    std::puts("PASS: 100000 config publications from two writers; no torn PID gains");
}

void Apply(const char *command)
{
    char reply[96];
    Require(Control_HandleRawCommand(command, reply, sizeof(reply)) && std::strncmp(reply, "OK,", 3) == 0, command);
}

void TestMeasuredDtAndStops()
{
    Control_Init();
    Encoder_ResetDistance();
    Control_SetServoPid(0.0f, 1.0f, 0.0f);
    Control_SetTurningCenterF(100.0f);
    Apply("MOTOR_FF,0,0,0");
    Apply("MOTOR_PID,0,1,0");
    Control_SetRunState(1);
    Control_UpdateWithTiming(0.020f, 20000, 137);
    Require(std::fabs(g_last_record.pid_output - 0.4f) < 0.0001f && g_last_record.dist_l == 2.0f &&
            g_last_record.period_us == 20000 && g_last_record.exec_us == 137, "explicit timing drives servo and encoder");
    Require(g_last_record.pwm_l == -std::lround((g_last_record.ref_l - g_last_record.enc_l) * 0.020f) &&
            g_last_record.pwm_r == std::lround((g_last_record.ref_r - g_last_record.enc_r) * 0.020f), "both wheel PID integrators use measured dt");
    Control_UpdateWithTiming(0.0001f, 100, 0);
    Control_UpdateWithTiming(2.0f, 2000000, 0);
    Encoder_UpdateDt(std::numeric_limits<float>::quiet_NaN());
    Encoder_Update();
    Require(std::fabs(Encoder_GetLeftDistance() - 8.1f) < 0.0001f, "encoder clamps dt, defaults invalid dt and keeps legacy 5 ms API");

    Control_Init();
    Apply("SERVO_PD2,0,0.01,0.1");
    Control_SetTurningCenterF(80.0f);
    Control_UpdateWithTiming(0.005f, 5000, 0);
    Control_UpdateWithTiming(0.010f, 10000, 0);
    Control_SetTurningCenterF(100.0f);
    Control_UpdateWithTiming(0.020f, 20000, 0);
    const float expected_output = 4.0f + 0.1f * 0.25f * (20.0f / 0.030f);
    Require(std::fabs(g_last_record.pid_output - expected_output) < 0.0001f, "frame derivative uses sum of unequal tick durations");

    StartButtonController button;
    button.SetRunning(true);
    const auto old_run = button.RunToken();
    button.SetRunning(false);
    button.SetRunning(true);
    Require(!button.StopIfUnchanged(old_run) && button.IsRunning(), "stale fault cannot cancel newer start");
    Require(button.StopIfUnchanged(button.RunToken()) && !button.IsRunning(), "fault stops matching run");
    Control_SetRunState(1);
    g_encoder_valid = false;
    Control_Update5ms();
    Require(!Control_IsRunning() && Control_TakeEncoderFault() && g_last_record.pwm_l == 0 && g_last_record.pwm_r == 0,
            "invalid encoder neutralizes the current closed-loop run");
    g_encoder_valid = true;
    Control_SetRunState(1);
    Control_NotifySignalStop();
    Control_Update5ms();
    Control_SetRunState(1);
    Require(Control_IsShutdownApplied() && !Control_IsRunning() && (g_last_record.flags & TEL_SHUTDOWN), "signal shutdown stays latched");
    std::puts("PASS: measured dt clamps, frame accumulation, encoder fault and shutdown");
}

std::atomic<size_t> g_measured{0};
size_t g_target_count = 0;
bool g_overrun = false;
std::array<PeriodicTimerTiming, kTimedCount> g_timing{};
std::array<TelemetryRecord, kTimedCount> g_expected_records{};
std::array<uint64_t, 16> g_deadlines{};
size_t g_deadline_count = 0;

void SimulateCallbackWork(std::chrono::microseconds duration)
{
    const auto end = std::chrono::steady_clock::now() + duration;
    while (std::chrono::steady_clock::now() < end) {}
}

void OnTimer()
{
    const size_t tick = g_measured.load(std::memory_order_relaxed);
    if (tick >= g_target_count) return;
    g_timing[tick] = PeriodicTimer_GetTiming();
    if (!g_overrun) {
        Control_Update5ms();
        g_expected_records[tick] = g_last_record;
        SimulateCallbackWork(750us);
    } else if (tick == 0) {
        SimulateCallbackWork(12ms);
    }
    g_measured.store(tick + 1, std::memory_order_release);
}

void RunTimer(size_t count, bool overrun)
{
    g_target_count = count;
    g_overrun = overrun;
    g_measured.store(0);
    Require(PeriodicTimer_InitMs(5, OnTimer) == 0, "start 5 ms PIT");
    const auto deadline = std::chrono::steady_clock::now() + 4s;
    while (g_measured.load(std::memory_order_acquire) < count && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(1ms);
    }
    PeriodicTimer_Stop();
    Require(g_measured.load() == count, "timer reaches requested tick count");
}
}

extern "C" int __real_clock_nanosleep(clockid_t clock, int flags, const timespec *deadline, timespec *remaining);
extern "C" int __wrap_clock_nanosleep(clockid_t clock, int flags, const timespec *deadline, timespec *remaining)
{
    Require(clock == CLOCK_MONOTONIC && flags == TIMER_ABSTIME, "PIT uses monotonic absolute deadlines");
    if (g_overrun && g_deadline_count < g_deadlines.size()) {
        g_deadlines[g_deadline_count++] = static_cast<uint64_t>(deadline->tv_sec) * 1000000000u + deadline->tv_nsec;
        if (g_deadline_count == 1) return EINTR;
    }
    return __real_clock_nanosleep(clock, flags, deadline, remaining);
}

namespace {
void TestTimerAndTelemetry()
{
    TelemetryRing ring;
    for (uint32_t index = 0; index < TelemetryRing::kCapacity; ++index) {
        TelemetryRecord record{};
        record.tick_seq = index;
        Require(ring.Push(record), "ring accepts full capacity");
    }
    TelemetryRecord record{};
    Require(!ring.Push(record) && ring.Dropped() == 1, "full ring drops newest and counts it");
    for (uint32_t index = 0; index < TelemetryRing::kCapacity; ++index) {
        Require(ring.Pop(record) && record.tick_seq == index, "ring preserves FIFO contents on overflow");
    }
    Require(!ring.Pop(record) && ring.Push(record) && ring.Pop(record), "ring reuses slots after wrapping");

    Control_Init();
    Encoder_ResetDistance();
    g_sample_number = 0;
    Control_SetServoPid(1.0f, 0.0f, 0.0f);
    Control_PublishVisionSnapshot(MakeVision(42));
    Control_SetRunState(1);
    const auto file_path = g_fixture + "/telemetry.bin";
    Require(Telemetry_Start(file_path.c_str()), "start binary capture");
    g_forward_records = true;
    RunTimer(kTimedCount, false);
    g_forward_records = false;
    Telemetry_Stop();
    Control_SetRunState(0);
    Motor_Stop();

    std::ifstream stream(file_path, std::ios::binary);
    TelemetryFileHeader header{};
    stream.read(reinterpret_cast<char *>(&header), sizeof(header));
    Require(stream && std::memcmp(header.magic, "AICRTEL1", 8) == 0 && header.version == 1 &&
            header.record_size == sizeof(TelemetryRecord) && header.drops == 0, "valid binary header with zero drops");
    uint64_t total_period_us = 0;
    for (size_t tick = 0; tick < kTimedCount; ++tick) {
        stream.read(reinterpret_cast<char *>(&record), sizeof(record));
        const auto &timing = g_timing[tick];
        Require(stream && std::memcmp(&record, &g_expected_records[tick], sizeof(record)) == 0, "all recorded fields match the producer byte-for-byte");
        Require(record.tick_seq == tick + 1 && record.timestamp_us == timing.timestamp_us && record.period_us == timing.period_us &&
                record.exec_us == timing.prev_exec_us, "PIT timing and tick sequence reach binary unmodified");
        if (tick != 0) {
            const uint64_t delta = record.timestamp_us - g_timing[tick - 1].timestamp_us;
            Require(delta == record.period_us || delta == static_cast<uint64_t>(record.period_us) + 1,
                    "period measures consecutive starts with microsecond rounding");
            Require(record.exec_us >= 700, "exec measures the previous callback, not just its control logic");
        }
        CheckVision(record);
        total_period_us += record.period_us;
    }
    Require(stream.peek() == std::char_traits<char>::eof(), "shutdown flushes exactly 100 ticks");
    const double mean_ms = static_cast<double>(total_period_us) / ((kTimedCount - 1) * 1000.0);
    Require(g_timing[0].period_us == 0 && g_timing[0].prev_exec_us == 0 && std::fabs(mean_ms - 5.0) <= 0.15,
            "100-tick mean period is 5.00 +/- 0.15 ms with callback work");
    std::printf("PASS: 100 PIT ticks, mean %.3f ms; 100 binary records, 0 drops, exact parity\n", mean_ms);

    g_deadline_count = 0;
    RunTimer(3, true);
    const uint64_t gap = g_deadlines[2] - g_deadlines[1];
    Require(g_deadline_count >= 4 && g_deadlines[0] == g_deadlines[1] && gap >= 15000000 && gap % 5000000 == 0 &&
            g_timing[1].prev_exec_us >= 11990 && g_timing[1].period_us >= g_timing[1].prev_exec_us,
            "EINTR retries the same deadline; overrun skips to an aligned future deadline");
    std::puts("PASS: PIT EINTR retry and overrun skip without catch-up");
}

void TestHumanLog()
{
    Apply("LOG_TEL,1");
    const auto path = g_fixture + "/legacy.bin";
    Require(Telemetry_Start(path.c_str()), "start text format fixture");
    TelemetryRecord record{};
    record.center = 90.25f;
    record.error = 10.25;
    record.pid_output = 5.5f;
    record.pulse = 1594;
    record.flags = TEL_DRIVE | TEL_MODE_OPEN | TEL_RING_HOLD | TEL_OBSTACLE_SLOW;
    record.full_l = 123;
    record.pwm_l = -250;
    record.dir_l = -1;
    record.encoder_flags = TEL_VALID_R | TEL_READY_L | TEL_STALLED_L;
    record.frame_id = 7;
    for (uint32_t tick = 1; tick <= 20; ++tick) {
        record.tick_seq = tick;
        record.fresh_cnt = tick <= 7;
        record.held_cnt = tick > 7 && tick <= 12;
        record.off_cnt = tick > 12;
        Require(__real__Z14Telemetry_PushRK15TelemetryRecord(record), "enqueue log formatter fixture");
    }
    Telemetry_Stop();
    Apply("LOG_TEL,0");
}
}

int main(int argc, char **argv)
{
    Require(argc == 2, "pass a local temporary fixture directory");
    g_fixture = argv[1];
    TestPersistentDevices();
    Require(Encoder_DriverInit() == 0, "initialize mock encoder");
    TestVisionPublication();
    TestConfigMailbox();
    TestMeasuredDtAndStops();
    TestTimerAndTelemetry();
    TestHumanLog();
    Servo_Close();
    Motor_Close();
    return 0;
}

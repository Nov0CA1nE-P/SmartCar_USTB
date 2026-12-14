#include "control.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <string_view>

#include "board_config.h"
#include "control_timing.h"
#include "encoder_driver.h"
#include "latest_snapshot.h"
#include "motor_driver.h"
#include "periodic_timer.h"
#include "servo_driver.h"
#include "telemetry_ring.h"

struct PidGains { float kp, ki, kd; };
struct MotorFfGains { float u0, kv, ka; };
struct WheelFfState {
    float prev_target = 0.0f;
    bool has_prev_target = false;
};
struct ControlConfig {
    MotorControlMode mode = MOTOR_MODE_CLOSED;
    int motor_base_pwm = 2000;
    float motor_base_speed = 550.0f;
    PidGains servo_pid{1.85f, 0.0f, 0.032f};
    float servo_kp2 = 0.018f;
    int servo_deadband = 4;
    PidGains motor_pid{8.0f, 15.0f, 0.0f};
    MotorFfGains motor_ff{650.0f, 6.2f, 0.25f};
    float motor_closed_diff_k = 0.22f;
    float curve_slow_k = 0.40f;
    float steer_deadband = 0.20f;
    int ring_brake_max_pwm = 4800;
    int corner_brake_max_pwm = 1500;
    float closed_max_pwm = 7200.0f;
    float speed_ramp_step = 0.0f;
    int left_sign = ENCODER_LEFT_DIR_SIGN_DEFAULT;
    int right_sign = ENCODER_RIGHT_DIR_SIGN_DEFAULT;
    int obstacle_slow_percent = 50;
    uint64_t reset_generation = 0;
};
struct TickConfig {
    ControlConfig config;
    uint64_t stop_generation;
    uint32_t run_token;

    bool Running() const { return StartButtonController::IsRunningToken(run_token); }
};
struct MotorOutput {
    float ref_left = 0.0f;
    float ref_right = 0.0f;
    int pwm_left = 0;
    int pwm_right = 0;
};
struct VisionFrame {
    ControlVisionSnapshot snapshot{};
    uint64_t center_seq = 0;
    uint64_t revision = 0;
};

static std::mutex g_mailbox_mutex;
static ControlConfig g_mailbox;
static LatestSnapshot<ControlConfig> g_tick_config{g_mailbox};
static std::mutex g_vision_writer_mutex;
static VisionFrame g_vision_latest;
static LatestSnapshot<VisionFrame> g_tick_vision{g_vision_latest};
static StartButtonController g_start_control;
static std::atomic<uint64_t> g_stop_generation{0};
static_assert(std::atomic<bool>::is_always_lock_free && std::atomic<uint64_t>::is_always_lock_free,
              "Control state must be lock-free");
static std::atomic<bool> g_shutdown_requested{false};
static std::atomic<bool> g_shutdown_applied{false};
static std::atomic<bool> g_encoder_fault{false};
static std::atomic<bool> g_ring_hold{false};
static std::atomic<bool> g_ring_brake_done{true};
static std::atomic<bool> g_finish_braking{false};
static std::atomic<bool> g_finish_approach{false};
static std::atomic<bool> g_log_telemetry{false};
static PidController g_servo_pid, g_motorL_pid, g_motorR_pid;
static WheelFfState g_motorL_ff, g_motorR_ff;
static float g_servo_d_filt = 0.0f;
static float g_ramped_base_speed = 0.0f;
static int g_servo_pulse = SERVO_MID_VALUE;
static uint64_t g_applied_stop_generation = 0;
static uint64_t g_applied_reset_generation = 0;
static uint64_t g_applied_center_seq = 0;
static constexpr uint64_t kNoFaultedVision = std::numeric_limits<uint64_t>::max();
static uint64_t g_faulted_vision_revision = kNoFaultedVision;
static unsigned int g_ticks_since_center_frame = 0;
static double g_servo_frame_elapsed = 0.0;
static uint32_t g_tick_seq = 0;
#ifndef CONTROL_OFFLINE_TEST
static uint64_t g_manual_start_us = 0;
static uint32_t g_manual_exec_us = 0;
#endif
static bool g_prev_brake_active = false;
static unsigned int g_brake_ticks = 0;
static bool g_brake_done_l = true;
static bool g_brake_done_r = true;
static unsigned int g_brake_low_ticks_l = 0;
static unsigned int g_brake_low_ticks_r = 0;

static float clamp_float(float value, float min_value, float max_value)
{
    return value < min_value ? min_value : (value > max_value ? max_value : value);
}

static void PublishVisionLocked()
{
    ++g_vision_latest.revision;
    g_tick_vision.Publish(g_vision_latest);
}

static void ClearVisionSlowFlags()
{
    const std::lock_guard<std::mutex> lock(g_vision_writer_mutex);
    g_vision_latest.snapshot.obstacle_slow = false;
    g_vision_latest.snapshot.straight_corridor = false;
    PublishVisionLocked();
}

/**
 * @brief 初始化 PID 控制器。
 * @param pid PID 控制器对象。
 * @param mode PID 类型。
 */
void Pid_Init(PidController *pid, PidMode mode)
{
    if(pid == NULL)
    {
        return;
    }
    memset(pid, 0, sizeof(*pid));
    pid->mode = mode;
    pid->dt = 0.005f;
    pid->output_limit = 0.0f;   // 默认不做输出限幅
    pid->integral_limit = 0.0f; // 默认不做积分限幅
}

/**
 * @brief 复位 PID 运行状态。
 * @param pid PID 控制器对象。
 */
void Pid_Reset(PidController *pid)
{
    if(pid == NULL)
    {
        return;
    }
    pid->target = 0.0f;
    pid->actual = 0.0f;
    pid->error = 0.0f;
    pid->last_error = 0.0f;
    pid->prev_error = 0.0f;
    pid->integral = 0.0f;
    pid->output = 0.0f;
}

/**
 * @brief 计算位置式 PID。
 * @param pid PID 控制器对象。
 * @param target 目标值。
 * @param actual 反馈值。
 * @retval PID 输出值。
 */
float Pid_CalcPosition(PidController *pid, float target, float actual)
{
    if(pid == NULL)
    {
        return 0.0f;
    }

    float dt = (pid->dt > 0.000001f) ? pid->dt : 0.005f;
    // 赋值
    pid->target = target;
    pid->actual = actual;
    pid->error = target - actual;
    // 积分项计算
    pid->integral += pid->error * dt;
    // 积分限幅
    if(pid->integral_limit > 0.0f)
    {
        pid->integral = clamp_float(pid->integral, -pid->integral_limit, pid->integral_limit);
    }
    // 微分项计算
    float derivative = (pid->error - pid->last_error) / dt;
    // 相加得输出
    pid->output = pid->kp * pid->error + pid->ki * pid->integral + pid->kd * derivative;
    // 输出限幅
    if(pid->output_limit > 0.0f)
    {
        pid->output = clamp_float(pid->output, -pid->output_limit, pid->output_limit);
    }
    // 这次误差 -> 上次误差
    pid->last_error = pid->error;
    return pid->output;
}

float Pid_CalcIncremental(PidController *pid, float target, float actual)
{
    if (pid == nullptr) return 0.0f;
    const float min_out = pid->min_output;
    const float max_out = pid->output_limit;
    if (!std::isfinite(min_out) || !std::isfinite(max_out) || min_out > max_out) return 0.0f;
    const float output = clamp_float(std::isfinite(pid->output) ? pid->output : 0.0f, min_out, max_out);
    if (!std::isfinite(target) || !std::isfinite(actual) || !std::isfinite(pid->dt) || pid->dt <= 0.0f ||
        !std::isfinite(pid->kp) || !std::isfinite(pid->ki) || !std::isfinite(pid->kd)) return output;
    const float error = target - actual;
    if (!std::isfinite(error) || !std::isfinite(pid->last_error) || !std::isfinite(pid->prev_error)) return output;

    const double delta_p = static_cast<double>(pid->kp) * (static_cast<double>(error) - pid->last_error);
    const double ki_eff = (error < -15.0f) ? (static_cast<double>(pid->ki) * 3.0) : static_cast<double>(pid->ki);
    const double delta_i = ki_eff * pid->dt * error;
    const double delta_d = pid->kd == 0.0f ? 0.0 : static_cast<double>(pid->kd) / pid->dt *
        (static_cast<double>(error) - 2.0 * pid->last_error + pid->prev_error);
    const double without_i = output + delta_p + delta_d;
    double candidate = without_i + delta_i;
    if (!std::isfinite(candidate)) return output;
    if ((candidate > max_out && delta_i > 0.0) || (candidate < min_out && delta_i < 0.0)) candidate = without_i;
    if (error < -35.0f && output > 0.0f) {
        candidate = std::min(candidate, static_cast<double>(output) - 120.0);
    }

    pid->output = static_cast<float>(candidate < min_out ? min_out : (candidate > max_out ? max_out : candidate));
    pid->target = target;
    pid->actual = actual;
    pid->error = error;
    pid->prev_error = pid->last_error;
    pid->last_error = error;
    return pid->output;
}

static void ResetMotors(void)
{
    Pid_Reset(&g_motorL_pid);
    Pid_Reset(&g_motorR_pid);
    g_motorL_ff = {};
    g_motorR_ff = {};
}

#ifdef CONTROL_OFFLINE_TEST
bool Control_TestMotorPidsReset(void)
{
    const auto reset = [](const PidController &pid) {
        return pid.target == 0.0f && pid.actual == 0.0f && pid.error == 0.0f &&
               pid.prev_error == 0.0f && pid.last_error == 0.0f && pid.output == 0.0f;
    };
    return reset(g_motorL_pid) && reset(g_motorR_pid);
}
#endif

static void ApplyGains(PidController &pid, const PidGains &gains)
{
    pid.kp = gains.kp;
    pid.ki = gains.ki;
    pid.kd = gains.kd;
}

void Control_Init(void)
{
    g_mailbox = {};
    // 编码器就绪时上电直接固化闭环（默认 340），仅在编码器初始化失败时降级开环
    g_mailbox.mode = Encoder_DriverIsReady() ? MOTOR_MODE_CLOSED : MOTOR_MODE_OPEN;
    g_tick_config.Publish(g_mailbox);
    g_start_control.SetRunning(false);
    g_stop_generation.store(0);
    g_vision_latest = {};
    g_vision_latest.snapshot.turning_center_f = IMAGE_CENTER_X;
    g_tick_vision.Publish(g_vision_latest);
    g_shutdown_requested.store(false);
    g_shutdown_applied.store(false);
    g_encoder_fault.store(false);
    g_ring_hold.store(false);
    g_finish_braking.store(false);
    g_finish_approach.store(false);
    g_log_telemetry.store(false);
    g_applied_stop_generation = g_applied_reset_generation = 0;
    g_applied_center_seq = 0;
    g_faulted_vision_revision = kNoFaultedVision;
    g_ticks_since_center_frame = 0;
    g_servo_frame_elapsed = 0.0;
    g_tick_seq = 0;
#ifndef CONTROL_OFFLINE_TEST
    g_manual_start_us = 0;
    g_manual_exec_us = 0;
#endif
    g_prev_brake_active = false;
    g_brake_ticks = 0;
    g_brake_done_l = g_brake_done_r = true;
    g_brake_low_ticks_l = g_brake_low_ticks_r = 0;
    g_servo_d_filt = 0.0f;
    g_ramped_base_speed = 0.0f;
    g_servo_pulse = SERVO_MID_VALUE;
    Pid_Init(&g_servo_pid, PID_POSITION);
    Pid_Init(&g_motorL_pid, PID_POSITION);
    Pid_Init(&g_motorR_pid, PID_POSITION);
    g_motorL_ff = {};
    g_motorR_ff = {};
    g_motorL_pid.dt = g_motorR_pid.dt = kNominalControlDt;
    g_motorL_pid.output_limit = g_motorR_pid.output_limit = g_mailbox.closed_max_pwm;
    Encoder_SetDirectionSigns(g_mailbox.left_sign, g_mailbox.right_sign);
}

static void SetRunStateLocked(bool running)
{
    g_finish_braking.store(false);
    g_start_control.SetRunning(running);
    if (!running) {
        g_stop_generation.fetch_add(1);
        g_ring_hold.store(false);
        g_ring_brake_done.store(true);
        g_finish_approach.store(false);
        ClearVisionSlowFlags();
    }
}

void Control_SetRunState(int running)
{
    const std::lock_guard<std::mutex> lock(g_mailbox_mutex);
    if (!running || !g_shutdown_requested.load()) SetRunStateLocked(running != 0);
}

void Control_TriggerFinishStop(void)
{
    const std::lock_guard<std::mutex> lock(g_mailbox_mutex);
    const bool was_running = g_start_control.StopIfUnchanged(g_start_control.RunToken());
    if (!was_running) g_start_control.SetRunning(false);
    g_stop_generation.fetch_add(1);
    g_ring_hold.store(false);
    g_ring_brake_done.store(true);
    g_finish_approach.store(false);
    ClearVisionSlowFlags();
    if (was_running && !g_shutdown_requested.load()) {
        g_finish_braking.store(true);
    }
}

int Control_IsRunning(void) { return !g_shutdown_requested.load() && g_start_control.IsRunning(); }
bool Control_IsStartPending(void) { return !g_shutdown_requested.load() && g_start_control.IsPending(); }

void Control_SetRingHold(bool hold)
{
    if (hold) {
        g_stop_generation.fetch_add(1);
        g_ring_brake_done.store(false);
    } else {
        g_ring_brake_done.store(true);
    }
    g_ring_hold.store(hold);
}

bool Control_IsRingHeld(void) { return g_ring_hold.load(); }
bool Control_IsRingBrakeDone(void) { return g_ring_brake_done.load(); }

void Control_SetObstacleSlow(bool slow)
{
    const std::lock_guard<std::mutex> lock(g_vision_writer_mutex);
    g_vision_latest.snapshot.obstacle_slow = slow;
    PublishVisionLocked();
}

void Control_SetStraightCorridor(bool active)
{
    const std::lock_guard<std::mutex> lock(g_vision_writer_mutex);
    g_vision_latest.snapshot.straight_corridor = active;
    PublishVisionLocked();
}

void Control_SetFinishApproach(bool active)
{
    g_finish_approach.store(active, std::memory_order_relaxed);
}

StartButtonEvent Control_UpdateStartButton(int level, uint64_t now_ms)
{
    const std::lock_guard<std::mutex> lock(g_mailbox_mutex);
    if (g_shutdown_requested.load()) return StartButtonEvent::None;
    const StartButtonEvent event = g_start_control.Update(level, now_ms);
    if (event == StartButtonEvent::Cancelled) SetRunStateLocked(false);
    return event;
}

void Control_NotifySignalStop(void) { g_shutdown_requested.store(true); }

void Control_RequestShutdown(void)
{
    Control_NotifySignalStop();
}

bool Control_IsShutdownApplied(void) { return g_shutdown_applied.load(); }
bool Control_TakeEncoderFault(void) { return g_encoder_fault.exchange(false); }
bool Control_IsLogTelemetryEnabled(void) { return g_log_telemetry.load(std::memory_order_relaxed); }

static float ValidCenter(float center)
{
    return std::isfinite(center) ? center : static_cast<float>(IMAGE_CENTER_X);
}

static float ValidFarCurveError(float error_px)
{
    return std::isfinite(error_px) ? clamp_float(error_px, 0.0f, 80.0f) : 0.0f;
}

void Control_PublishVisionSnapshot(const ControlVisionSnapshot &snapshot)
{
    const std::lock_guard<std::mutex> lock(g_vision_writer_mutex);
    g_vision_latest.snapshot = snapshot;
    g_vision_latest.snapshot.turning_center_f = ValidCenter(snapshot.turning_center_f);
    g_vision_latest.snapshot.far_curve_error = ValidFarCurveError(snapshot.far_curve_error);
    ++g_vision_latest.center_seq;
    PublishVisionLocked();
}

void Control_InvalidateVision(void)
{
    const std::lock_guard<std::mutex> lock(g_vision_writer_mutex);
    auto &snapshot = g_vision_latest.snapshot;
    const auto last_frame_id = snapshot.corridor.frame_id;
    snapshot.far_curve_error = 0.0f;
    snapshot.obstacle_slow = false;
    snapshot.straight_corridor = false;
    snapshot.corridor = {};
    snapshot.corridor.frame_id = last_frame_id;
    snapshot.corridor.raw_center = snapshot.corridor.out_center = snapshot.turning_center_f;
    PublishVisionLocked();
}

void Control_SetTurningCenterF(float center)
{
    const std::lock_guard<std::mutex> lock(g_vision_writer_mutex);
    g_vision_latest.snapshot.turning_center_f = ValidCenter(center);
    ++g_vision_latest.center_seq;
    PublishVisionLocked();
}
float Control_GetTurningCenterF(void)
{
    const std::lock_guard<std::mutex> lock(g_vision_writer_mutex);
    return g_vision_latest.snapshot.turning_center_f;
}
void Control_SetTurningCenter(int center) { Control_SetTurningCenterF(static_cast<float>(center)); }
int Control_GetTurningCenter(void) { return static_cast<int>(std::lround(Control_GetTurningCenterF())); }
void Control_SetFarCurveError(float error_px)
{
    const std::lock_guard<std::mutex> lock(g_vision_writer_mutex);
    g_vision_latest.snapshot.far_curve_error = ValidFarCurveError(error_px);
    PublishVisionLocked();
}

void Control_SetCorridorTelemetry(const ControlCorridorTelemetry &telemetry)
{
    const std::lock_guard<std::mutex> lock(g_vision_writer_mutex);
    g_vision_latest.snapshot.corridor = telemetry;
    PublishVisionLocked();
}

void Control_SetMotorBasePwm(int pwm)
{
    const std::lock_guard<std::mutex> lock(g_mailbox_mutex);
    g_mailbox.motor_base_pwm = pwm;
    g_tick_config.Publish(g_mailbox);
}

void Control_SetServoPid(float kp, float ki, float kd)
{
    const std::lock_guard<std::mutex> lock(g_mailbox_mutex);
    g_mailbox.servo_pid = {kp, ki, kd};
    g_mailbox.servo_kp2 = 0.0f;
    g_mailbox.servo_deadband = 0;
    g_tick_config.Publish(g_mailbox);
}

static void Control_ServoByTurningCenter(const VisionFrame &frame, const ControlConfig &config, bool in_corridor)
{
    const float center = frame.snapshot.turning_center_f;
    float output = 0.0f;
    if (g_ticks_since_center_frame < 11u) ++g_ticks_since_center_frame;
    g_servo_frame_elapsed += g_servo_pid.dt;
    const uint64_t frame_seq = frame.center_seq;
    const bool new_frame = (frame_seq != g_applied_center_seq);
    if (config.servo_kp2 <= 0.0f && config.servo_deadband <= 0) {
        output = Pid_CalcPosition(&g_servo_pid, center, IMAGE_CENTER_X);
        g_servo_d_filt = 0.0f;
        if (new_frame) {
            g_applied_center_seq = frame_seq;
            g_ticks_since_center_frame = 0;
            g_servo_frame_elapsed = 0.0;
        }
    } else {
        const float dt = (g_servo_pid.dt > 0.000001f) ? g_servo_pid.dt : 0.005f;
        const float error = center - IMAGE_CENTER_X;
        g_servo_pid.target = center;
        g_servo_pid.actual = IMAGE_CENTER_X;
        g_servo_pid.error = error;
        g_servo_pid.integral += error * dt;
        if (g_servo_pid.integral_limit > 0.0f) {
            g_servo_pid.integral = clamp_float(g_servo_pid.integral, -g_servo_pid.integral_limit, g_servo_pid.integral_limit);
        }
        if (new_frame) {
            const float frame_dt = static_cast<float>(std::clamp(g_servo_frame_elapsed, double{0.001f}, double{0.050f}));
            const float raw_d = clamp_float((error - g_servo_pid.last_error) / frame_dt, -1000.0f, 1000.0f);
            g_servo_d_filt = 0.75f * g_servo_d_filt + 0.25f * raw_d;
            g_servo_pid.last_error = error;
            g_applied_center_seq = frame_seq;
            g_ticks_since_center_frame = 0;
            g_servo_frame_elapsed = 0.0;
        } else if (g_ticks_since_center_frame > 10u) {
            g_servo_d_filt *= 0.75f;
        }
        output = g_servo_pid.kp * error +
                 config.servo_kp2 * error * std::fabs(error) +
                 g_servo_pid.ki * g_servo_pid.integral +
                 g_servo_pid.kd * g_servo_d_filt;
        const float eff_deadband = in_corridor
            ? static_cast<float>(std::max(config.servo_deadband, 7))
            : static_cast<float>(config.servo_deadband);
        if (std::fabs(output) < eff_deadband) {
            output = 0.0f;
        }
        g_servo_pid.output = output;
    }
    if (!std::isfinite(output)) {
        Pid_Reset(&g_servo_pid);
        g_servo_d_filt = 0.0f;
        output = 0.0f;
    }
    output = clamp_float(output, SERVO_MID_VALUE - SERVO_MAX_VALUE, SERVO_MID_VALUE - SERVO_MIN_VALUE);
    g_servo_pulse = SERVO_MID_VALUE - static_cast<int>(std::lround(output));
    Servo_SetPulse(static_cast<unsigned int>(g_servo_pulse));
}

static int OpenPwm(int base_pwm, int weight)
{
    const int64_t pwm = static_cast<int64_t>(base_pwm) * weight / 10000;
    const int64_t cap = MOTOR_MAX_VALUE;
    return static_cast<int>(pwm < -cap ? -cap : (pwm > cap ? cap : pwm));
}

static MotorOutput Control_MotorByPwm(int base_pwm, float servo_output)
{
    const int delta = 3 * static_cast<int>(clamp_float(servo_output, -1000.0f, 1000.0f));
    // 本车前进映射：左负、右正；差速大小保持不变
    return {0.0f, 0.0f, -OpenPwm(base_pwm, 10000 + delta), OpenPwm(base_pwm, 10000 - delta)};
}

static int ComputeClosedWheelPwm(PidController *pid,
                                 WheelFfState &state,
                                 const MotorFfGains &ff,
                                 float target,
                                 float actual,
                                 int corner_brake_max_pwm,
                                 float max_pwm_cap)
{
    constexpr float kCornerOverspeedDeadband = 36.0f;
    constexpr float kOverspeedFfFadeStart = 8.0f;
    constexpr float kOverspeedFfFadeEnd = 36.0f;
    constexpr float kCornerBrakeMinSpeed = 60.0f;
    constexpr float kCornerBrakeGain = 11.5f;
    constexpr float kMaxIntegralTerm = 1500.0f;
    constexpr float kIntegralSeparationErr = 45.0f;
    constexpr float kMinActiveTarget = 10.0f;
    constexpr float kMaxTargetAccel = 2000.0f;

    if (pid == nullptr) return 0;
    const float cap = (std::isfinite(max_pwm_cap) && max_pwm_cap > 0.0f)
        ? std::min(max_pwm_cap, MAX_CLOSED_PWM)
        : 0.0f;
    const float safe_prev = std::isfinite(pid->output) ? clamp_float(pid->output, 0.0f, cap) : 0.0f;
    if (cap <= 0.0f || !std::isfinite(target) || !std::isfinite(actual) ||
        !std::isfinite(pid->dt) || pid->dt <= 0.0f ||
        !std::isfinite(pid->kp) || !std::isfinite(pid->ki) || !std::isfinite(pid->integral) ||
        !std::isfinite(ff.u0) || !std::isfinite(ff.kv) || !std::isfinite(ff.ka)) {
        pid->output = safe_prev;
        return static_cast<int>(std::lround(safe_prev));
    }

    const float dt = pid->dt;
    float dtarget_dt = 0.0f;
    if (state.has_prev_target && std::isfinite(state.prev_target)) {
        dtarget_dt = clamp_float((target - state.prev_target) / dt, -kMaxTargetAccel, kMaxTargetAccel);
    }
    state.prev_target = target;
    state.has_prev_target = true;

    const float overspeed = actual - target;
    if (corner_brake_max_pwm > 0 && overspeed > kCornerOverspeedDeadband) {
        pid->target = target;
        pid->actual = actual;
        pid->error = target - actual;
        pid->prev_error = pid->last_error;
        pid->last_error = pid->error;
        pid->integral = 0.0f;
        const float ff_only = (target > kMinActiveTarget)
            ? clamp_float(ff.u0 + ff.kv * target, 0.0f, cap)
            : 0.0f;
        pid->output = ff_only;
        if (actual <= kCornerBrakeMinSpeed) {
            return 0;
        }
        const float brake = clamp_float((overspeed - kCornerOverspeedDeadband) * kCornerBrakeGain,
                                        0.0f, static_cast<float>(corner_brake_max_pwm));
        return -static_cast<int>(std::lround(brake));
    }

    const float error = target - actual;
    const bool ff_active = (ff.u0 > 0.0f || ff.kv > 0.0f);
    const float ff_scale = (ff_active && overspeed > kOverspeedFfFadeStart)
        ? clamp_float(1.0f - (overspeed - kOverspeedFfFadeStart) / (kOverspeedFfFadeEnd - kOverspeedFfFadeStart), 0.0f, 1.0f)
        : 1.0f;
    const float u_ff_raw = (target > kMinActiveTarget)
        ? (ff.u0 + ff.kv * target + ff.ka * dtarget_dt)
        : 0.0f;
    const float u_ff = (u_ff_raw > 0.0f) ? (u_ff_raw * ff_scale) : u_ff_raw;
    const float p_term = pid->kp * error;
    const float ki_eff = (error < -15.0f) ? (pid->ki * 2.5f) : pid->ki;
    const float pre_clamp = u_ff + p_term + pid->ki * pid->integral;

    float new_integral = pid->integral;
    if (pid->ki > 0.0f) {
        const bool sat_high = (pre_clamp >= cap && error > 0.0f);
        const bool sat_low = (pre_clamp <= 0.0f && error < 0.0f);
        const bool sep_freeze = (ff_active && error > kIntegralSeparationErr);
        if (!sat_high && !sat_low && !sep_freeze) {
            new_integral += (ki_eff / pid->ki) * error * dt;
        }
        const float max_i = kMaxIntegralTerm / pid->ki;
        new_integral = clamp_float(new_integral, -max_i, max_i);
        if (overspeed > 28.0f && new_integral > 0.0f) {
            new_integral = 0.0f;
        }
    } else {
        new_integral = 0.0f;
    }

    const float candidate = u_ff + p_term + pid->ki * new_integral;
    const float output = clamp_float(candidate, 0.0f, cap);
    pid->target = target;
    pid->actual = actual;
    pid->error = error;
    pid->prev_error = pid->last_error;
    pid->last_error = error;
    pid->integral = new_integral;
    pid->output = output;
    return static_cast<int>(std::lround(output));
}

static MotorOutput Control_MotorBySpeed(const ControlConfig &config, const EncoderDriverSnapshot &encoder,
                                        float base_speed, bool obstacle_slow, bool straight_corridor, float far_err)
{
    if (base_speed <= 0.0f) {
        ResetMotors();
        g_ramped_base_speed = 0.0f;
        return {};
    }
    const float steer = clamp_float((SERVO_MID_VALUE - g_servo_pulse) /
        static_cast<float>(SERVO_MAX_VALUE - SERVO_MID_VALUE), -1.0f, 1.0f);
    const float abs_steer = std::fabs(steer);
    const float dead = clamp_float(config.steer_deadband, 0.0f, 0.50f);
    const bool finish_approach = g_finish_approach.load(std::memory_order_relaxed);
    float eff_curve_steer = (abs_steer <= dead)
        ? 0.0f
        : (abs_steer - dead) / (1.0f - dead);
    if (straight_corridor && !obstacle_slow && !finish_approach) {
        eff_curve_steer = 0.0f;
    }
    // 远端速度前瞻解耦：当直道末端远行看到较明显弯道（偏折 > 26px）时提前柔和降速
    const float far_steer = (far_err > 26.0f) ? clamp_float((far_err - 26.0f) / 44.0f, 0.0f, 0.75f) : 0.0f;
    const float eff_speed_steer = (eff_curve_steer > far_steer) ? eff_curve_steer : far_steer;
    const float curve_scale = clamp_float(1.0f - config.curve_slow_k * eff_speed_steer, 0.35f, 1.0f);
    float desired_speed = base_speed * curve_scale;
    if (finish_approach) {
        desired_speed = std::min(desired_speed, 320.0f);
    }
    // 非对称加减速斜坡（借鉴 USTB_Swan Speed_Ramp）：加速平滑防高档位满电打滑，减速立刻响应
    if (config.speed_ramp_step > 0.0f) {
        if (desired_speed > g_ramped_base_speed) {
            g_ramped_base_speed += config.speed_ramp_step;
            if (g_ramped_base_speed > desired_speed) g_ramped_base_speed = desired_speed;
        } else {
            g_ramped_base_speed = desired_speed;
        }
        desired_speed = g_ramped_base_speed;
    } else {
        g_ramped_base_speed = desired_speed;
    }
    const float diff = clamp_float(config.motor_closed_diff_k * steer, -0.30f, 0.30f);
    const float target_left = clamp_float(desired_speed * (1.0f + diff), 0.0f, MAX_CLOSED_SPEED);
    const float target_right = clamp_float(desired_speed * (1.0f - diff), 0.0f, MAX_CLOSED_SPEED);
    // 仅实际大打角、障碍降速或终点进场收油时才允许入弯反刹；纯远端前瞻只柔和收油，绝不在直道提前猛踩反刹
    const int eff_corner_brake = (eff_curve_steer <= 0.0f && !obstacle_slow && !finish_approach) ? 0 : config.corner_brake_max_pwm;

    // Straight-line traction limiter: damp single-wheel spin when launching or cruising straight.
    float cap_left = config.closed_max_pwm;
    float cap_right = config.closed_max_pwm;
    bool apply_slip_guard = false;
    float slip_diff = 0.0f;
    bool left_faster = false;
    if (abs_steer <= dead && encoder.left.ready && encoder.right.ready &&
        encoder.left.raw.valid && encoder.right.raw.valid &&
        std::isfinite(encoder.left.speed_f) && std::isfinite(encoder.right.speed_f)) {
        const float avg_speed = 0.5f * (encoder.left.speed_f + encoder.right.speed_f);
        slip_diff = std::fabs(encoder.left.speed_f - encoder.right.speed_f);
        constexpr float kSlipTrigger = 45.0f;
        if (avg_speed > 50.0f && slip_diff > kSlipTrigger) {
            apply_slip_guard = true;
            left_faster = (encoder.left.speed_f > encoder.right.speed_f);
            const float cap_trim = clamp_float((slip_diff - kSlipTrigger) * 30.0f,
                                               0.0f, 0.45f * config.closed_max_pwm);
            if (left_faster) {
                cap_left = std::max(0.0f, config.closed_max_pwm - cap_trim);
            } else {
                cap_right = std::max(0.0f, config.closed_max_pwm - cap_trim);
            }
        }
    }

    int pwm_l = ComputeClosedWheelPwm(&g_motorL_pid, g_motorL_ff, config.motor_ff, target_left,
                                      encoder.left.speed_f, eff_corner_brake, cap_left);
    int pwm_r = ComputeClosedWheelPwm(&g_motorR_pid, g_motorR_ff, config.motor_ff, target_right,
                                      encoder.right.speed_f, eff_corner_brake, cap_right);
    if (apply_slip_guard) {
        const int extra_trim = static_cast<int>(std::lround(clamp_float((slip_diff - 45.0f) * 15.0f, 0.0f, 1500.0f)));
        if (left_faster && pwm_l > 0) {
            pwm_l = std::max(0, pwm_l - extra_trim);
        } else if (!left_faster && pwm_r > 0) {
            pwm_r = std::max(0, pwm_r - extra_trim);
        }
    }
    return {target_left, target_right, -pwm_l, pwm_r};
}

static TickConfig ReadMailbox(void)
{
    const uint64_t stop_generation = g_stop_generation.load();
    const uint32_t run_token = g_start_control.RunToken();
    return {g_tick_config.Read(), stop_generation, run_token};
}

static bool RunningForTick(const TickConfig &tick)
{
    return tick.Running() && !g_shutdown_requested.load() && g_start_control.RunToken() == tick.run_token &&
           !g_ring_hold.load() && g_stop_generation.load() == tick.stop_generation;
}

static void StopForEncoderFault(const TickConfig &tick, uint64_t vision_revision)
{
    if (RunningForTick(tick) && g_start_control.StopIfUnchanged(tick.run_token)) {
        g_faulted_vision_revision = vision_revision;
        g_finish_approach.store(false);
        g_encoder_fault.store(true);
    }
    ResetMotors();
}

static uint64_t MonotonicUs()
{
    using Clock = std::chrono::steady_clock;
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        Clock::now().time_since_epoch()).count());
}

static uint8_t Flag(bool enabled, uint8_t mask) { return enabled ? mask : uint8_t{0}; }

static void PushTickTelemetry(const PeriodicTimerTiming &timing, const ControlVisionSnapshot &vision,
                              const EncoderDriverSnapshot &encoder, const MotorOutput &output, uint8_t flags)
{
    const auto &left = encoder.left;
    const auto &right = encoder.right;
    const auto &corridor = vision.corridor;
    TelemetryRecord record{};
    record.timestamp_us = timing.timestamp_us;
    record.tick_seq = ++g_tick_seq;
    record.period_us = timing.period_us;
    record.exec_us = timing.prev_exec_us;
    record.center = vision.turning_center_f;
    record.error = static_cast<double>(record.center) - IMAGE_CENTER_X;
    record.pid_output = g_servo_pid.output;
    record.pulse = g_servo_pulse;
    record.full_l = left.raw.full;
    record.full_r = right.raw.full;
    record.low_l = left.raw.low;
    record.low_r = right.raw.low;
    record.ctrl_l = left.raw.ctrl;
    record.ctrl_r = right.raw.ctrl;
    record.dir_l = left.raw.dir_raw;
    record.dir_r = right.raw.dir_raw;
    record.enc_l = left.speed_f;
    record.enc_r = right.speed_f;
    record.ref_l = output.ref_left;
    record.ref_r = output.ref_right;
    record.pwm_l = output.pwm_left;
    record.pwm_r = output.pwm_right;
    record.raw_l = left.raw_speed_f;
    record.raw_r = right.raw_speed_f;
    record.dist_l = left.distance;
    record.dist_r = right.distance;
    record.far_curve_error = vision.far_curve_error;
    record.frame_id = corridor.frame_id;
    record.far_res = corridor.far_res;
    record.min_clr = corridor.min_clr;
    record.slope = corridor.slope;
    record.raw_center = corridor.raw_center;
    record.target_col = corridor.target_col;
    record.out_center = corridor.out_center;
    record.corridor_state = corridor.state;
    record.reject = corridor.reject;
    record.obs_rows = corridor.obs_rows;
    record.far_rows = corridor.far_rows;
    record.fresh_cnt = corridor.state == 1u;
    record.held_cnt = corridor.state == 2u;
    record.off_cnt = corridor.state != 1u && corridor.state != 2u;
    record.flags = flags;
    record.encoder_flags = Flag(left.raw.valid, TEL_VALID_L) | Flag(right.raw.valid, TEL_VALID_R) |
                           Flag(left.ready, TEL_READY_L) | Flag(right.ready, TEL_READY_R) |
                           Flag(left.stalled, TEL_STALLED_L) | Flag(right.stalled, TEL_STALLED_R);
    Telemetry_Push(record);
}

static void Control_UpdateTick(float dt_sec, const PeriodicTimerTiming &timing)
{
    const TickConfig tick = ReadMailbox();
    const VisionFrame frame = g_tick_vision.Read();
    const auto &vision = frame.snapshot;
    const uint8_t mode_flag = Flag(tick.config.mode == MOTOR_MODE_OPEN, TEL_MODE_OPEN);
    if (g_shutdown_requested.load()) {
        ResetMotors();
        Motor_Stop();
        PushTickTelemetry(timing, vision, Encoder_GetSnapshot(), {}, mode_flag | TEL_SHUTDOWN);
        g_shutdown_applied.store(true);
        return;
    }
    if (tick.stop_generation != g_applied_stop_generation ||
        tick.config.reset_generation != g_applied_reset_generation) {
        ResetMotors();
        g_applied_stop_generation = tick.stop_generation;
        g_applied_reset_generation = tick.config.reset_generation;
        Encoder_SetDirectionSigns(tick.config.left_sign, tick.config.right_sign);
    }
    ApplyGains(g_servo_pid, tick.config.servo_pid);
    ApplyGains(g_motorL_pid, tick.config.motor_pid);
    ApplyGains(g_motorR_pid, tick.config.motor_pid);
    g_motorL_pid.output_limit = g_motorR_pid.output_limit = tick.config.closed_max_pwm;
    const float dt = ClampControlDt(dt_sec);
    g_servo_pid.dt = g_motorL_pid.dt = g_motorR_pid.dt = dt;
    Encoder_UpdateDt(dt);
    const EncoderDriverSnapshot encoder = Encoder_GetSnapshot();
    const bool vision_active = frame.revision != g_faulted_vision_revision;
    const bool obstacle_slow = vision_active && vision.obstacle_slow;
    const bool straight_corridor = vision_active && vision.straight_corridor;
    Control_ServoByTurningCenter(frame, tick.config, straight_corridor);

    MotorOutput output;
    const bool ring_held = g_ring_hold.load();
    const bool finish_braking = g_finish_braking.load();
    const bool brake_active = (tick.Running() && ring_held) || (!tick.Running() && finish_braking);
    if (brake_active && !g_prev_brake_active) {
        g_brake_ticks = 0;
        g_brake_done_l = false;
        g_brake_done_r = false;
        g_brake_low_ticks_l = 0;
        g_brake_low_ticks_r = 0;
    } else if (!brake_active) {
        g_brake_ticks = 0;
        g_brake_done_l = true;
        g_brake_done_r = true;
        g_brake_low_ticks_l = 0;
        g_brake_low_ticks_r = 0;
    }
    g_prev_brake_active = brake_active;

    bool drive = tick.Running() && !ring_held;
    bool braking = false;
    if (brake_active) {
        ResetMotors();
        // 防抱死 ABS 主动电制动（圆环短停 & 终点斑马线停车共用）：最多 900ms，单拍抱死<=15立即释压归零，连续3拍<=15才永久锁死，防甩尾对称限幅
        constexpr unsigned int kMaxBrakeTicks = 180; // 180 * 5ms = 900ms 硬超时保护
        constexpr float kBrakeStopSpeed = 15.0f;
        if (!g_shutdown_requested.load() && tick.config.ring_brake_max_pwm > 0 &&
            g_brake_ticks < kMaxBrakeTicks &&
            encoder.left.ready && encoder.right.ready &&
            encoder.left.raw.valid && encoder.right.raw.valid) {
            ++g_brake_ticks;
            const float ramp = (g_brake_ticks <= 8u)
                ? (0.55f + 0.05625f * static_cast<float>(g_brake_ticks))
                : 1.0f;
            int mag_l = 0;
            int mag_r = 0;
            if (!g_brake_done_l) {
                if (encoder.left.stalled) {
                    g_brake_done_l = true;
                } else if (encoder.left.speed_f <= kBrakeStopSpeed) {
                    ++g_brake_low_ticks_l;
                    if (g_brake_low_ticks_l >= 3u) {
                        g_brake_done_l = true;
                    }
                } else {
                    g_brake_low_ticks_l = 0;
                    const float spd = encoder.left.speed_f;
                    const float gain = spd > 100.0f ? 22.0f : 18.0f;
                    const float min_brake = spd > 45.0f ? 1300.0f : 750.0f;
                    const float max_brake = static_cast<float>(tick.config.ring_brake_max_pwm) * ramp;
                    const float raw_mag = clamp_float(spd * gain, std::min(min_brake, max_brake), max_brake);
                    mag_l = static_cast<int>(std::lround(raw_mag));
                }
            }
            if (!g_brake_done_r) {
                if (encoder.right.stalled) {
                    g_brake_done_r = true;
                } else if (encoder.right.speed_f <= kBrakeStopSpeed) {
                    ++g_brake_low_ticks_r;
                    if (g_brake_low_ticks_r >= 3u) {
                        g_brake_done_r = true;
                    }
                } else {
                    g_brake_low_ticks_r = 0;
                    const float spd = encoder.right.speed_f;
                    const float gain = spd > 100.0f ? 22.0f : 18.0f;
                    const float min_brake = spd > 45.0f ? 1300.0f : 750.0f;
                    const float max_brake = static_cast<float>(tick.config.ring_brake_max_pwm) * ramp;
                    const float raw_mag = clamp_float(spd * gain, std::min(min_brake, max_brake), max_brake);
                    mag_r = static_cast<int>(std::lround(raw_mag));
                }
            }
            if (mag_l > 0 && mag_r > 0) {
                const int orig_l = mag_l;
                const int orig_r = mag_r;
                mag_l = std::min(orig_l, orig_r + 900);
                mag_r = std::min(orig_r, orig_l + 900);
            }
            output.pwm_left = mag_l;   // 左轮前进为负，刹车为正
            output.pwm_right = -mag_r; // 右轮前进为正，刹车为负
            braking = (!g_brake_done_l || !g_brake_done_r);
        }
        if (!braking && finish_braking) {
            g_finish_braking.store(false);
        }
        if (!braking && ring_held) {
            g_ring_brake_done.store(true);
        }
    } else if (drive && tick.config.mode == MOTOR_MODE_CLOSED) {
        if (!encoder.left.ready || !encoder.right.ready || !encoder.left.raw.valid || !encoder.right.raw.valid) {
            StopForEncoderFault(tick, frame.revision);
            drive = false;
        } else {
            const float eff_speed = obstacle_slow
                ? (tick.config.motor_base_speed * tick.config.obstacle_slow_percent / 100.0f)
                : tick.config.motor_base_speed;
            output = Control_MotorBySpeed(tick.config, encoder, eff_speed, obstacle_slow, straight_corridor,
                                          vision.far_curve_error);
        }
    } else if (drive) {
        const int eff_pwm = obstacle_slow
            ? static_cast<int>(static_cast<int64_t>(tick.config.motor_base_pwm) * tick.config.obstacle_slow_percent / 100)
            : tick.config.motor_base_pwm;
        output = Control_MotorByPwm(eff_pwm, g_servo_pid.output);
    }

    if (braking) {
        const auto brake_allowed = [&] {
            return !g_shutdown_requested.load() && g_start_control.RunToken() == tick.run_token &&
                   g_stop_generation.load() == tick.stop_generation &&
                   (tick.Running() ? g_ring_hold.load() : g_finish_braking.load());
        };
        braking = brake_allowed();
        if (braking) {
            Motor_SetPwm(output.pwm_left, output.pwm_right);
            braking = brake_allowed();
        }
        if (!braking) {
            output = {};
            Motor_Stop();
        }
    } else {
        drive = drive && RunningForTick(tick);
        if (drive) {
            Motor_SetPwm(output.pwm_left, output.pwm_right);
            drive = RunningForTick(tick);
        }
        if (!drive) {
            output = {};
            g_ramped_base_speed = 0.0f;
            Motor_Stop();
        }
    }
    PushTickTelemetry(timing, vision, encoder, output,
                      mode_flag | Flag(drive, TEL_DRIVE) | Flag(ring_held, TEL_RING_HOLD) |
                      Flag(obstacle_slow, TEL_OBSTACLE_SLOW) | Flag(braking, TEL_BRAKING) |
                      Flag(straight_corridor, TEL_STRAIGHT_CORRIDOR));
}

void Control_UpdateWithTiming(float dt_sec, uint32_t period_us, uint32_t prev_exec_us)
{
    Control_UpdateTick(dt_sec, {MonotonicUs(), period_us, prev_exec_us});
}

void Control_Update5ms(void)
{
#ifdef CONTROL_OFFLINE_TEST
    Control_UpdateWithTiming(0.005f, 5000, 0);
#else
    auto timing = PeriodicTimer_GetTiming();
    const bool manual_call = timing.timestamp_us == 0;
    if (manual_call) {
        timing.timestamp_us = MonotonicUs();
        if (g_manual_start_us != 0) {
            timing.period_us = static_cast<uint32_t>(std::min<uint64_t>(timing.timestamp_us - g_manual_start_us,
                                                                       std::numeric_limits<uint32_t>::max()));
        }
        timing.prev_exec_us = g_manual_exec_us;
        g_manual_start_us = timing.timestamp_us;
    }
    Control_UpdateTick(static_cast<float>(timing.period_us) / 1000000.0f, timing);
    if (manual_call) {
        g_manual_exec_us = static_cast<uint32_t>(std::min<uint64_t>(MonotonicUs() - g_manual_start_us,
                                                                   std::numeric_limits<uint32_t>::max()));
    }
#endif
}

int Control_HandleCommand(const ProtocolCommand *command)
{
    if (command == nullptr) return 0;
    if (strcmp(command->type, "SERVO_PID") == 0 && command->param_count >= 3) {
        Control_SetServoPid(static_cast<float>(atof(command->params[0])),
                            static_cast<float>(atof(command->params[1])),
                            static_cast<float>(atof(command->params[2])));
        return 1;
    }
    if (strcmp(command->type, "MOTOR_BASE") == 0 && command->param_count >= 1) {
        const long pwm = strtol(command->params[0], nullptr, 10);
        const long lower = std::numeric_limits<int>::min();
        const long upper = std::numeric_limits<int>::max();
        Control_SetMotorBasePwm(static_cast<int>(pwm < lower ? lower : (pwm > upper ? upper : pwm)));
        return 1;
    }
    return 0;
}

static std::string_view Trim(std::string_view text)
{
    constexpr auto whitespace = " \t\r\n";
    const auto start = text.find_first_not_of(whitespace);
    if (start == std::string_view::npos) return {};
    return text.substr(start, text.find_last_not_of(whitespace) - start + 1);
}

static bool ParseFloat(std::string_view token, float upper, float &value)
{
    char field[64];
    if (token.empty() || token.size() >= sizeof(field)) return false;
    memcpy(field, token.data(), token.size());
    field[token.size()] = '\0';
    char *end = nullptr;
    errno = 0;
    const float parsed = strtof(field, &end);
    if (end != field + token.size() || errno == ERANGE || !std::isfinite(parsed) ||
        parsed < 0.0f || parsed > upper) return false;
    const long double exact = strtold(field, nullptr);
    if (exact < 0.0L || exact > upper) return false;
    value = parsed;
    return true;
}

static bool ParseSign(std::string_view token, int &value)
{
    if (token != "1" && token != "-1") return false;
    const char field[] = {token.front(), token.size() == 2 ? token.back() : '\0', '\0'};
    char *end = nullptr;
    errno = 0;
    const long parsed = strtol(field, &end, 10);
    if (end != field + token.size() || errno == ERANGE || (parsed != 1 && parsed != -1)) return false;
    value = static_cast<int>(parsed);
    return true;
}

static bool ParseIntRange(std::string_view token, int lower, int upper, int &value)
{
    char field[32];
    if (token.empty() || token.size() >= sizeof(field)) return false;
    memcpy(field, token.data(), token.size());
    field[token.size()] = '\0';
    char *end = nullptr;
    errno = 0;
    const long parsed = strtol(field, &end, 10);
    if (end != field + token.size() || errno == ERANGE || parsed < lower || parsed > upper) return false;
    value = static_cast<int>(parsed);
    return true;
}

bool Control_HandleRawCommand(const char *text, char *reply, size_t reply_size)
{
    if (text == nullptr || reply == nullptr || reply_size == 0) return false;
    std::string_view remaining(text);
    size_t separator = remaining.find(',');
    const auto verb = Trim(remaining.substr(0, separator));
    enum class Command { Mode, Speed, Pid, Ff, Diff, CurveSlow, RingBrake, CornerBrake, Direction, ObstacleSlow, LogTel, Preset, ServoPd2, ServoDead, SteerDead, SpeedRamp };
    Command command;
    size_t count = 1;
    if (verb == "MOTOR_MODE") command = Command::Mode;
    else if (verb == "MOTOR_SPEED") command = Command::Speed;
    else if (verb == "MOTOR_PID") { command = Command::Pid; count = 3; }
    else if (verb == "MOTOR_FF") { command = Command::Ff; count = 3; }
    else if (verb == "MOTOR_DIFF") command = Command::Diff;
    else if (verb == "CURVE_SLOW") command = Command::CurveSlow;
    else if (verb == "RING_BRAKE") command = Command::RingBrake;
    else if (verb == "CORNER_BRAKE") command = Command::CornerBrake;
    else if (verb == "ENC_DIR") { command = Command::Direction; count = 2; }
    else if (verb == "OBSTACLE_SLOW") command = Command::ObstacleSlow;
    else if (verb == "LOG_TEL") command = Command::LogTel;
    else if (verb == "PRESET") command = Command::Preset;
    else if (verb == "SERVO_PD2") { command = Command::ServoPd2; count = 3; }
    else if (verb == "SERVO_DEAD") command = Command::ServoDead;
    else if (verb == "STEER_DEAD") command = Command::SteerDead;
    else if (verb == "SPEED_RAMP") command = Command::SpeedRamp;
    else return false;

    const auto reject = [&](const char *reason) {
        snprintf(reply, reply_size, "ERR,%.*s,%s", static_cast<int>(verb.size()), verb.data(), reason);
        return true;
    };
    std::string_view fields[3];
    for (size_t index = 0; index < count; ++index) {
        if (separator == std::string_view::npos) return reject("BAD_ARG");
        remaining.remove_prefix(separator + 1);
        separator = remaining.find(',');
        fields[index] = Trim(remaining.substr(0, separator));
        if (fields[index].empty()) return reject("BAD_ARG");
    }
    if (separator != std::string_view::npos) return reject("BAD_ARG");

    MotorControlMode mode = MOTOR_MODE_OPEN;
    float value = 0.0f;
    PidGains gains{};
    MotorFfGains ff_gains{};
    float servo_kp2_arg = 0.0f;
    int servo_dead_arg = 0;
    int left_sign = 0, right_sign = 0;
    int slow_percent = 50;
    int brake_pwm = 2500;
    int corner_brake_pwm = 1500;
    int preset_speed = 550;
    constexpr float gain_max = 1000.0f;
    switch (command) {
        case Command::Mode:
            if (fields[0] == "CLOSED") mode = MOTOR_MODE_CLOSED;
            else if (fields[0] != "OPEN") return reject("BAD_ARG");
            break;
        case Command::Speed:
            if (!ParseFloat(fields[0], MAX_CLOSED_SPEED, value)) return reject("BAD_ARG");
            break;
        case Command::Pid:
            if (!ParseFloat(fields[0], gain_max, gains.kp) || !ParseFloat(fields[1], gain_max, gains.ki) ||
                !ParseFloat(fields[2], gain_max, gains.kd)) return reject("BAD_ARG");
            break;
        case Command::Ff:
            if (!ParseFloat(fields[0], 3000.0f, ff_gains.u0) || !ParseFloat(fields[1], 30.0f, ff_gains.kv) ||
                !ParseFloat(fields[2], 10.0f, ff_gains.ka)) return reject("BAD_ARG");
            break;
        case Command::Diff:
            if (!ParseFloat(fields[0], 1.0f, value)) return reject("BAD_ARG");
            break;
        case Command::CurveSlow:
            if (!ParseFloat(fields[0], 0.65f, value)) return reject("BAD_ARG");
            break;
        case Command::RingBrake:
            if (!ParseIntRange(fields[0], 0, 6500, brake_pwm)) return reject("BAD_ARG");
            break;
        case Command::CornerBrake:
            if (!ParseIntRange(fields[0], 0, 3000, corner_brake_pwm)) return reject("BAD_ARG");
            break;
        case Command::Direction:
            if (!ParseSign(fields[0], left_sign) || !ParseSign(fields[1], right_sign)) return reject("BAD_ARG");
            break;
        case Command::ObstacleSlow:
            if (!ParseIntRange(fields[0], 30, 100, slow_percent)) return reject("BAD_ARG");
            break;
        case Command::LogTel: {
            int enable = 0;
            if (!ParseIntRange(fields[0], 0, 1, enable)) return reject("BAD_ARG");
            g_log_telemetry.store(enable != 0, std::memory_order_relaxed);
            snprintf(reply, reply_size, "OK,LOG_TEL,%d", enable);
            return true;
        }
        case Command::Preset:
            if (!ParseIntRange(fields[0], 500, 650, preset_speed) ||
                (preset_speed != 500 && preset_speed != 550 && preset_speed != 580 &&
                 preset_speed != 610 && preset_speed != 650)) {
                return reject("BAD_ARG");
            }
            break;
        case Command::ServoPd2:
            if (!ParseFloat(fields[0], 20.0f, gains.kp) || !ParseFloat(fields[1], 1.0f, servo_kp2_arg) ||
                !ParseFloat(fields[2], 5.0f, gains.kd)) return reject("BAD_ARG");
            gains.ki = 0.0f;
            break;
        case Command::ServoDead:
            if (!ParseIntRange(fields[0], 0, 20, servo_dead_arg)) return reject("BAD_ARG");
            break;
        case Command::SteerDead:
            if (!ParseFloat(fields[0], 0.50f, value)) return reject("BAD_ARG");
            break;
        case Command::SpeedRamp:
            if (!ParseFloat(fields[0], 50.0f, value)) return reject("BAD_ARG");
            break;
    }

    {
        const std::lock_guard<std::mutex> lock(g_mailbox_mutex);
        if (g_shutdown_requested.load()) return reject("SHUTTING_DOWN");
        if (g_start_control.IsPending()) return reject("KEY_PENDING");
        if (g_start_control.IsRunning()) return reject("NOT_STOPPED");
        if (command == Command::Mode && mode == MOTOR_MODE_CLOSED && !Encoder_DriverIsReady()) {
            return reject("ENC_NOT_READY");
        }
        switch (command) {
            case Command::Mode: g_mailbox.mode = mode; break;
            case Command::Speed: g_mailbox.motor_base_speed = value; break;
            case Command::Pid: g_mailbox.motor_pid = gains; break;
            case Command::Ff: g_mailbox.motor_ff = ff_gains; break;
            case Command::Diff: g_mailbox.motor_closed_diff_k = value; break;
            case Command::CurveSlow: g_mailbox.curve_slow_k = value; break;
            case Command::RingBrake: g_mailbox.ring_brake_max_pwm = brake_pwm; break;
            case Command::CornerBrake: g_mailbox.corner_brake_max_pwm = corner_brake_pwm; break;
            case Command::Direction: g_mailbox.left_sign = left_sign; g_mailbox.right_sign = right_sign; break;
            case Command::ObstacleSlow: g_mailbox.obstacle_slow_percent = slow_percent; break;
            case Command::LogTel: break;
            case Command::ServoPd2:
                g_mailbox.servo_pid = gains;
                g_mailbox.servo_kp2 = servo_kp2_arg;
                break;
            case Command::ServoDead: g_mailbox.servo_deadband = servo_dead_arg; break;
            case Command::SteerDead: g_mailbox.steer_deadband = value; break;
            case Command::SpeedRamp: g_mailbox.speed_ramp_step = value; break;
            case Command::Preset: {
                g_mailbox.servo_pid = {1.85f, 0.0f, 0.032f};
                g_mailbox.servo_kp2 = 0.018f;
                g_mailbox.servo_deadband = 4;
                g_mailbox.steer_deadband = 0.20f;
                g_mailbox.speed_ramp_step = 0.0f;
                g_mailbox.motor_pid = {8.0f, 15.0f, 0.0f};
                g_mailbox.motor_ff = {650.0f, 6.2f, 0.25f};
                if (preset_speed == 500) {
                    g_mailbox.motor_base_speed = 500.0f;
                    g_mailbox.curve_slow_k = 0.38f;
                    g_mailbox.motor_closed_diff_k = 0.18f;
                    g_mailbox.corner_brake_max_pwm = 1400;
                    g_mailbox.ring_brake_max_pwm = 4000;
                    g_mailbox.closed_max_pwm = 6500.0f;
                } else if (preset_speed == 550) {
                    g_mailbox.motor_base_speed = 550.0f;
                    g_mailbox.curve_slow_k = 0.40f;
                    g_mailbox.motor_closed_diff_k = 0.22f;
                    g_mailbox.corner_brake_max_pwm = 1500;
                    g_mailbox.ring_brake_max_pwm = 4400;
                    g_mailbox.closed_max_pwm = 7200.0f;
                } else if (preset_speed == 580) {
                    g_mailbox.motor_base_speed = 580.0f;
                    g_mailbox.curve_slow_k = 0.46f;
                    g_mailbox.motor_closed_diff_k = 0.22f;
                    g_mailbox.corner_brake_max_pwm = 1900;
                    g_mailbox.ring_brake_max_pwm = 4600;
                    g_mailbox.closed_max_pwm = 7600.0f;
                } else if (preset_speed == 610) {
                    g_mailbox.motor_base_speed = 610.0f;
                    g_mailbox.curve_slow_k = 0.50f;
                    g_mailbox.motor_closed_diff_k = 0.22f;
                    g_mailbox.corner_brake_max_pwm = 2300;
                    g_mailbox.ring_brake_max_pwm = 4800;
                    g_mailbox.closed_max_pwm = 8000.0f;
                } else {
                    g_mailbox.motor_base_speed = 650.0f;
                    g_mailbox.curve_slow_k = 0.47f;
                    g_mailbox.motor_closed_diff_k = 0.20f;
                    g_mailbox.corner_brake_max_pwm = 2400;
                    g_mailbox.ring_brake_max_pwm = 5000;
                    g_mailbox.closed_max_pwm = 8500.0f;
                }
                break;
            }
        }
        ++g_mailbox.reset_generation;
        g_tick_config.Publish(g_mailbox);
    }

    const std::string_view second = count > 1 ? fields[1] : std::string_view("");
    const std::string_view third = count > 2 ? fields[2] : std::string_view("");
    snprintf(reply, reply_size, "OK,%.*s,%.*s%s%.*s%s%.*s",
             static_cast<int>(verb.size()), verb.data(), static_cast<int>(fields[0].size()), fields[0].data(),
             count > 1 ? "," : "", static_cast<int>(second.size()), second.data(),
             count > 2 ? "," : "", static_cast<int>(third.size()), third.data());
    return true;
}

bool Control_ApplySpeedPreset(int speed_preset, char *summary, size_t summary_size)
{
    char cmd[32];
    char reply[64];
    snprintf(cmd, sizeof(cmd), "PRESET,%d", speed_preset);
    if (!Control_HandleRawCommand(cmd, reply, sizeof(reply)) || strncmp(reply, "OK,", 3) != 0) {
        return false;
    }
    if (summary != nullptr && summary_size > 0) {
        const std::lock_guard<std::mutex> lock(g_mailbox_mutex);
        snprintf(summary, summary_size,
                 "速度=%.0f PWM=%.0f FF=%.0f/%.1f/%.2f 弯减=%.2f 差速=%.2f 二阶PD=%.1f/%.3f/%.2f 死区=%d/%.2f 斜坡=%.0f 弯刹=%d 环刹=%d",
                 g_mailbox.motor_base_speed, g_mailbox.closed_max_pwm,
                 g_mailbox.motor_ff.u0, g_mailbox.motor_ff.kv, g_mailbox.motor_ff.ka,
                 g_mailbox.curve_slow_k,
                 g_mailbox.motor_closed_diff_k, g_mailbox.servo_pid.kp, g_mailbox.servo_kp2,
                 g_mailbox.servo_pid.kd, g_mailbox.servo_deadband, g_mailbox.steer_deadband,
                 g_mailbox.speed_ramp_step, g_mailbox.corner_brake_max_pwm, g_mailbox.ring_brake_max_pwm);
    }
    return true;
}

#include "control.h"

#include <cerrno>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <string_view>

#include "board_config.h"
#include "encoder_driver.h"
#include "motor_driver.h"
#include "servo_driver.h"

struct PidGains { float kp, ki, kd; };
struct ControlConfig {
    MotorControlMode mode = MOTOR_MODE_OPEN;
    int motor_base_pwm = 2000;
    float motor_base_speed = 0.0f;
    PidGains servo_pid{2.0f, 0.0f, 0.0f};
    PidGains motor_pid{10.0f, 2.0f, 0.0f};
    float motor_closed_diff_k = 0.0f;
    int left_sign = ENCODER_LEFT_DIR_SIGN_DEFAULT;
    int right_sign = ENCODER_RIGHT_DIR_SIGN_DEFAULT;
    uint64_t reset_generation = 0;
    bool shutting_down = false;
};
struct TickConfig {
    ControlConfig config;
    uint64_t stop_generation;
    bool running;
};
struct MotorOutput {
    float ref_left = 0.0f;
    float ref_right = 0.0f;
    int pwm_left = 0;
    int pwm_right = 0;
};

static std::mutex g_mailbox_mutex;
static ControlConfig g_mailbox;
static StartButtonController g_start_control;
static std::atomic<uint64_t> g_stop_generation{0};
static std::atomic<int> g_turning_center{IMAGE_CENTER_X};
static_assert(std::atomic<bool>::is_always_lock_free, "Signal stop flag must be lock-free");
static std::atomic<bool> g_signal_stop{false};
static std::atomic<bool> g_shutdown_applied{false};
static std::atomic<bool> g_encoder_fault{false};
static PidController g_servo_pid, g_motorL_pid, g_motorR_pid;
static int g_servo_pulse = SERVO_MID_VALUE;
static uint64_t g_applied_stop_generation = 0;
static uint64_t g_applied_reset_generation = 0;
static unsigned int g_log_divider = 0;

static float clamp_float(float value, float min_value, float max_value)
{
    return value < min_value ? min_value : (value > max_value ? max_value : value);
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
    const double delta_i = static_cast<double>(pid->ki) * pid->dt * error;
    const double delta_d = pid->kd == 0.0f ? 0.0 : static_cast<double>(pid->kd) / pid->dt *
        (static_cast<double>(error) - 2.0 * pid->last_error + pid->prev_error);
    const double without_i = output + delta_p + delta_d;
    double candidate = without_i + delta_i;
    if (!std::isfinite(candidate)) return output;
    if ((candidate > max_out && delta_i > 0.0) || (candidate < min_out && delta_i < 0.0)) candidate = without_i;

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
    g_start_control.SetRunning(false);
    g_stop_generation.store(0);
    g_turning_center.store(IMAGE_CENTER_X);
    g_signal_stop.store(false);
    g_shutdown_applied.store(false);
    g_encoder_fault.store(false);
    g_applied_stop_generation = g_applied_reset_generation = 0;
    g_log_divider = 0;
    g_servo_pulse = SERVO_MID_VALUE;
    Pid_Init(&g_servo_pid, PID_POSITION);
    Pid_Init(&g_motorL_pid, PID_INCREMENTAL);
    Pid_Init(&g_motorR_pid, PID_INCREMENTAL);
    g_motorL_pid.dt = g_motorR_pid.dt = CONTROL_PERIOD_MS / 1000.0f;
    g_motorL_pid.output_limit = g_motorR_pid.output_limit = MAX_CLOSED_PWM;
    Encoder_SetDirectionSigns(g_mailbox.left_sign, g_mailbox.right_sign);
}

static void SetRunStateLocked(bool running)
{
    if (!running) g_stop_generation.fetch_add(1);
    g_start_control.SetRunning(running);
}

void Control_SetRunState(int running)
{
    const std::lock_guard<std::mutex> lock(g_mailbox_mutex);
    if (!running || !g_mailbox.shutting_down) SetRunStateLocked(running != 0);
}

int Control_IsRunning(void) { return g_start_control.IsRunning(); }

StartButtonEvent Control_UpdateStartButton(int level, uint64_t now_ms)
{
    const std::lock_guard<std::mutex> lock(g_mailbox_mutex);
    if (g_mailbox.shutting_down) return StartButtonEvent::None;
    const StartButtonEvent event = g_start_control.Update(level, now_ms);
    if (event == StartButtonEvent::Cancelled) SetRunStateLocked(false);
    return event;
}

void Control_NotifySignalStop(void) { g_signal_stop.store(true); }

void Control_RequestShutdown(void)
{
    const std::lock_guard<std::mutex> lock(g_mailbox_mutex);
    if (g_mailbox.shutting_down) return;
    g_mailbox.shutting_down = true;
    SetRunStateLocked(false);
}

bool Control_IsShutdownApplied(void) { return g_shutdown_applied.load(); }
bool Control_TakeEncoderFault(void) { return g_encoder_fault.exchange(false); }
void Control_SetTurningCenter(int center) { g_turning_center.store(center); }
int Control_GetTurningCenter(void) { return g_turning_center.load(); }

void Control_SetMotorBasePwm(int pwm)
{
    const std::lock_guard<std::mutex> lock(g_mailbox_mutex);
    g_mailbox.motor_base_pwm = pwm;
}

void Control_SetServoPid(float kp, float ki, float kd)
{
    const std::lock_guard<std::mutex> lock(g_mailbox_mutex);
    g_mailbox.servo_pid = {kp, ki, kd};
}

static void Control_ServoByTurningCenter(int center)
{
    float output = Pid_CalcPosition(&g_servo_pid, static_cast<float>(center), IMAGE_CENTER_X);
    if (!std::isfinite(output)) {
        Pid_Reset(&g_servo_pid);
        output = 0.0f;
    }
    output = clamp_float(output, SERVO_MID_VALUE - SERVO_MAX_VALUE, SERVO_MID_VALUE - SERVO_MIN_VALUE);
    g_servo_pulse = SERVO_MID_VALUE - static_cast<int>(output);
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
    return {0.0f, 0.0f, -OpenPwm(base_pwm, 10000 + delta), OpenPwm(base_pwm, 10000 - delta)};
}

static MotorOutput Control_MotorBySpeed(const ControlConfig &config, const EncoderDriverSnapshot &encoder)
{
    if (config.motor_base_speed <= 0.0f) {
        ResetMotors();
        return {};
    }
    const float steer = clamp_float((SERVO_MID_VALUE - g_servo_pulse) /
        static_cast<float>(SERVO_MAX_VALUE - SERVO_MID_VALUE), -1.0f, 1.0f);
    const float diff = clamp_float(config.motor_closed_diff_k * steer, -0.30f, 0.30f);
    const float target_left = clamp_float(config.motor_base_speed * (1.0f + diff), 0.0f, MAX_CLOSED_SPEED);
    const float target_right = clamp_float(config.motor_base_speed * (1.0f - diff), 0.0f, MAX_CLOSED_SPEED);
    return {target_left, target_right,
        -static_cast<int>(std::lround(Pid_CalcIncremental(&g_motorL_pid, target_left, encoder.left.speed_f))),
         static_cast<int>(std::lround(Pid_CalcIncremental(&g_motorR_pid, target_right, encoder.right.speed_f)))};
}

static TickConfig ReadMailbox(void)
{
    const std::lock_guard<std::mutex> lock(g_mailbox_mutex);
    return {g_mailbox, g_stop_generation.load(), g_start_control.IsRunning()};
}

static bool RunningForTick(const TickConfig &tick)
{
return tick.running && !g_signal_stop.load() && g_start_control.IsRunning() &&
           g_stop_generation.load() == tick.stop_generation;
}

static void StopForEncoderFault(const TickConfig &tick)
{
    const std::lock_guard<std::mutex> lock(g_mailbox_mutex);
    if (RunningForTick(tick)) {
        SetRunStateLocked(false);
        g_encoder_fault.store(true);
    }
    ResetMotors();
}

void Control_Update5ms(void)
{
    if (g_signal_stop.exchange(false)) Control_RequestShutdown();
    const TickConfig tick = ReadMailbox();
    if (tick.config.shutting_down) {
        ResetMotors();
        Motor_Stop();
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
    Encoder_Update();
    const EncoderDriverSnapshot encoder = Encoder_GetSnapshot();
    const int center = Control_GetTurningCenter();
    Control_ServoByTurningCenter(center);

    MotorOutput output;
    bool drive = tick.running;
    if (drive && tick.config.mode == MOTOR_MODE_CLOSED) {
        if (!encoder.left.ready || !encoder.right.ready || !encoder.left.raw.valid || !encoder.right.raw.valid) {
            StopForEncoderFault(tick);
            drive = false;
        } else {
            output = Control_MotorBySpeed(tick.config, encoder);
        }
    } else if (drive) {
        output = Control_MotorByPwm(tick.config.motor_base_pwm, g_servo_pid.output);
    }

    drive = drive && RunningForTick(tick);
    if (drive) {
        Motor_SetPwm(output.pwm_left, output.pwm_right);
        drive = RunningForTick(tick);
    }
    if (!drive) {
        output = {};
        Motor_Stop();
    }
    if (++g_log_divider >= 20) {
        g_log_divider = 0;
        printf("center:%d error:%+.0f pid:%.1f pulse:%d run:%d mode=%s "
               "full=%" PRIu32 "/%" PRIu32 " low=%" PRIu32 "/%" PRIu32 " ctrl=%" PRIu32 "/%" PRIu32
               " dir=%d/%d valid=%d/%d ready=%d/%d enc=%.2f/%.2f ref=%.2f/%.2f pwm_cmd=%d/%d"
               " raw=%.2f/%.2f stall=%d/%d dist=%.2f/%.2f\n",
               center, static_cast<double>(center) - IMAGE_CENTER_X, g_servo_pid.output, g_servo_pulse,
               static_cast<int>(drive), tick.config.mode == MOTOR_MODE_OPEN ? "OP" : "CL",
               encoder.left.raw.full, encoder.right.raw.full, encoder.left.raw.low, encoder.right.raw.low,
               encoder.left.raw.ctrl, encoder.right.raw.ctrl, encoder.left.raw.dir_raw, encoder.right.raw.dir_raw,
               encoder.left.raw.valid, encoder.right.raw.valid, encoder.left.ready, encoder.right.ready,
               encoder.left.speed_f, encoder.right.speed_f, output.ref_left, output.ref_right,
               output.pwm_left, output.pwm_right, encoder.left.raw_speed_f, encoder.right.raw_speed_f,
               encoder.left.stalled, encoder.right.stalled, encoder.left.distance, encoder.right.distance);
        fflush(stdout);
    }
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

bool Control_HandleRawCommand(const char *text, char *reply, size_t reply_size)
{
    if (text == nullptr || reply == nullptr || reply_size == 0) return false;
    std::string_view remaining(text);
    size_t separator = remaining.find(',');
    const auto verb = Trim(remaining.substr(0, separator));
    enum class Command { Mode, Speed, Pid, Diff, Direction };
    Command command;
    size_t count = 1;
    if (verb == "MOTOR_MODE") command = Command::Mode;
    else if (verb == "MOTOR_SPEED") command = Command::Speed;
    else if (verb == "MOTOR_PID") { command = Command::Pid; count = 3; }
    else if (verb == "MOTOR_DIFF") command = Command::Diff;
    else if (verb == "ENC_DIR") { command = Command::Direction; count = 2; }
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
    int left_sign = 0, right_sign = 0;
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
        case Command::Diff:
            if (!ParseFloat(fields[0], 1.0f, value)) return reject("BAD_ARG");
            break;
        case Command::Direction:
            if (!ParseSign(fields[0], left_sign) || !ParseSign(fields[1], right_sign)) return reject("BAD_ARG");
            break;
    }

    {
        const std::lock_guard<std::mutex> lock(g_mailbox_mutex);
        if (g_mailbox.shutting_down) return reject("SHUTTING_DOWN");
        if (g_start_control.IsPending()) return reject("KEY_PENDING");
        if (g_start_control.IsRunning()) return reject("NOT_STOPPED");
        if (command == Command::Mode && mode == MOTOR_MODE_CLOSED && !Encoder_DriverIsReady()) {
            return reject("ENC_NOT_READY");
        }
        switch (command) {
            case Command::Mode: g_mailbox.mode = mode; break;
            case Command::Speed: g_mailbox.motor_base_speed = value; break;
            case Command::Pid: g_mailbox.motor_pid = gains; break;
            case Command::Diff: g_mailbox.motor_closed_diff_k = value; break;
            case Command::Direction: g_mailbox.left_sign = left_sign; g_mailbox.right_sign = right_sign; break;
        }
        ++g_mailbox.reset_generation;
    }

    const std::string_view second = count > 1 ? fields[1] : std::string_view("");
    const std::string_view third = count > 2 ? fields[2] : std::string_view("");
    snprintf(reply, reply_size, "OK,%.*s,%.*s%s%.*s%s%.*s",
             static_cast<int>(verb.size()), verb.data(), static_cast<int>(fields[0].size()), fields[0].data(),
             count > 1 ? "," : "", static_cast<int>(second.size()), second.data(),
             count > 2 ? "," : "", static_cast<int>(third.size()), third.data());
    return true;
}

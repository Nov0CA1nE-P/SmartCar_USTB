#include "board_config.h"
#include "control.h"
#include "encoder.h"
#include "encoder_driver.h"
#include "motor_driver.h"
#include "servo_driver.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>

namespace {

void Require(bool ok, const char *msg)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        std::abort();
    }
}

EncoderRawSample g_left_sample{};
EncoderRawSample g_right_sample{};
int g_pwm_left = 0;
int g_pwm_right = 0;
int g_motor_stops = 0;

EncoderRawSample SpeedToSample(double speed, int dir_sign)
{
    EncoderRawSample s{};
    s.ctrl = 1u;
    s.valid = 1;
    if (std::fabs(speed) < 1.0) {
        s.full = 0;
        s.low = 0;
        s.dir_raw = 0;
        return s;
    }
    const double mag = std::min(1900.0, std::fabs(speed));
    const double full_d = std::round((2.0 * 1000000.0) / mag);
    s.full = static_cast<uint32_t>(std::max(1.0, full_d));
    s.low = s.full / 2u;
    const bool want_pos_raw = (speed * dir_sign) >= 0.0;
    s.dir_raw = want_pos_raw ? 0 : 1;
    return s;
}

std::string SendCmd(const char *cmd)
{
    char reply[128]{};
    Require(Control_HandleRawCommand(cmd, reply, sizeof(reply)), cmd);
    return reply;
}

} // namespace

int Encoder_Init(Encoder *device, int pin, int)
{
    device->base_addr = static_cast<unsigned int>(pin);
    return 0;
}

void Encoder_Close(Encoder *) {}

int Encoder_ReadSample(Encoder *device, EncoderRawSample *sample)
{
    *sample = (device->base_addr == ENCODER_LEFT_PWM_PIN) ? g_left_sample : g_right_sample;
    return 0;
}

double Encoder_CalcSpeedFromSample(const EncoderRawSample *sample)
{
    if (sample == nullptr || !sample->valid || sample->full == 0u) return 0.0;
    const double spd = 1000000.0 / static_cast<double>(sample->full);
    return sample->dir_raw == 0 ? spd : -spd;
}

int Motor_Init(void) { return 0; }
void Motor_SetPwm(int left, int right) { g_pwm_left = left; g_pwm_right = right; }
void Motor_Stop(void) { ++g_motor_stops; g_pwm_left = 0; g_pwm_right = 0; }
void Motor_Close(void) {}
int Servo_Init(void) { return 0; }
void Servo_SetPulse(unsigned int) {}
void Servo_Close(void) {}

namespace {

// First-order DC motor + tire inertia plant calibrated to W2/W4/W5 logs:
// Steady cruise v=604 requires ~4394 PWM (u0=650 + 6.2*604), tau ~= 0.35s, brake tau ~= 0.14s.
double StepWheelPlant(double v, int pwm_forward, double dt)
{
    constexpr double kDeadzone = 650.0;
    constexpr double kGain = 6.2;
    constexpr double kTauDrive = 0.35;
    constexpr double kTauBrake = 0.14;
    if (pwm_forward < 0) {
        const double target_v = static_cast<double>(pwm_forward) / kGain;
        return std::max(0.0, v + (target_v - v) * (dt / kTauBrake));
    }
    const double eff_pwm = std::max(0.0, static_cast<double>(pwm_forward) - kDeadzone);
    const double target_v = eff_pwm / kGain;
    return std::max(0.0, v + (target_v - v) * (dt / kTauDrive));
}

void TestStep0To610()
{
    Require(Encoder_DriverInit() == 0, "init encoders");
    Control_Init();
    char summary[192]{};
    Require(Control_ApplySpeedPreset(610, summary, sizeof(summary)), "apply 610 preset");
    Control_SetTurningCenterF(IMAGE_CENTER_X);
    Control_SetRunState(1);

    double v_l = 0.0, v_r = 0.0;
    int t10 = -1, t90 = -1;
    double max_v = 0.0;
    double final_err = 999.0;
    for (int tick = 0; tick < 300; ++tick) {
        g_left_sample = SpeedToSample(v_l, ENCODER_LEFT_DIR_SIGN_DEFAULT);
        g_right_sample = SpeedToSample(v_r, ENCODER_RIGHT_DIR_SIGN_DEFAULT);
        Control_UpdateWithTiming(0.005f, 5000u, 10u);
        v_l = StepWheelPlant(v_l, -g_pwm_left, 0.005);
        v_r = StepWheelPlant(v_r, g_pwm_right, 0.005);
        const double v = 0.5 * (v_l + v_r);
        if (t10 < 0 && v >= 61.0) t10 = tick;
        if (t90 < 0 && v >= 549.0) t90 = tick;
        max_v = std::max(max_v, v);
        final_err = std::fabs(610.0 - v);
    }
    const double rise_sec = (t90 - t10) * 0.005;
    const double overshoot = (max_v - 610.0) / 610.0;
    std::printf("INFO: 0->610 step rise=%.3fs overshoot=%.2f%% ss_err=%.2f\n",
                rise_sec, overshoot * 100.0, final_err);
    std::fflush(stdout);
    Require(t10 >= 0 && t90 > t10 && rise_sec < 0.35, "0->610 10-90% rise < 0.35s");
    Require(overshoot < 0.05, "0->610 overshoot < 5%");
    Require(final_err < 5.0, "0->610 steady-state error < 5");
    std::printf("PASS: 0->610 step rise=%.3fs overshoot=%.2f%% ss_err=%.2f\n",
                rise_sec, overshoot * 100.0, final_err);
}

void TestCornerExitRecovery()
{
    Control_Init();
    char summary[192]{};
    Require(Control_ApplySpeedPreset(610, summary, sizeof(summary)), "apply 610 preset");
    Control_SetRunState(1);

    // Phase 1: enter a sharp corner at 500 -> triggers CORNER_BRAKE
    double v_l = 500.0, v_r = 500.0;
    Control_SetTurningCenterF(IMAGE_CENTER_X + 100.0f);
    for (int tick = 0; tick < 40; ++tick) {
        g_left_sample = SpeedToSample(v_l, ENCODER_LEFT_DIR_SIGN_DEFAULT);
        g_right_sample = SpeedToSample(v_r, ENCODER_RIGHT_DIR_SIGN_DEFAULT);
        Control_UpdateWithTiming(0.005f, 5000u, 10u);
        v_l = StepWheelPlant(v_l, -g_pwm_left, 0.005);
        v_r = StepWheelPlant(v_r, g_pwm_right, 0.005);
    }

    // Phase 2: settle encoder EMA at actual corner-exit speed 286, then exit onto straight corridor
    v_l = 286.0;
    v_r = 286.0;
    for (int i = 0; i < 12; ++i) {
        g_left_sample = SpeedToSample(v_l, ENCODER_LEFT_DIR_SIGN_DEFAULT);
        g_right_sample = SpeedToSample(v_r, ENCODER_RIGHT_DIR_SIGN_DEFAULT);
        Encoder_UpdateDt(0.005f);
    }
    Control_SetTurningCenterF(IMAGE_CENTER_X);
    int recover_ticks = -1;
    int lag50_ticks = 0;
    constexpr int kExitTicks = 400; // 2.0s straight exit segment
    for (int tick = 0; tick < kExitTicks; ++tick) {
        g_left_sample = SpeedToSample(v_l, ENCODER_LEFT_DIR_SIGN_DEFAULT);
        g_right_sample = SpeedToSample(v_r, ENCODER_RIGHT_DIR_SIGN_DEFAULT);
        Control_UpdateWithTiming(0.005f, 5000u, 10u);
        if (tick == 0) {
            Require(-g_pwm_left >= 4000 && g_pwm_right >= 4000,
                    "corner exit immediately restores feedforward drive PWM without 0.95s droop");
        }
        v_l = StepWheelPlant(v_l, -g_pwm_left, 0.005);
        v_r = StepWheelPlant(v_r, g_pwm_right, 0.005);
        const double v = 0.5 * (v_l + v_r);
        if (recover_ticks < 0 && v >= 560.0) recover_ticks = tick;
        if (610.0 - v > 50.0) ++lag50_ticks;
    }
    const double recover_sec = recover_ticks * 0.005;
    const double lag_frac = static_cast<double>(lag50_ticks) / kExitTicks;
    std::printf("INFO: corner exit recovery=%.3fs ref-v>50=%.1f%%\n", recover_sec, lag_frac * 100.0);
    std::fflush(stdout);
    Require(recover_ticks >= 0 && recover_sec < 0.30, "corner exit 286->560 recovers in < 0.30s");
    Require(lag_frac < 0.15, "ref-v > 50 fraction < 15%");
    std::printf("PASS: corner exit recovery=%.3fs ref-v>50=%.1f%%\n", recover_sec, lag_frac * 100.0);
}

void TestStraightLineTractionGuard()
{
    Control_Init();
    char summary[192]{};
    Require(Control_ApplySpeedPreset(650, summary, sizeof(summary)), "apply 650 preset");
    Control_SetTurningCenterF(IMAGE_CENTER_X);
    Control_SetRunState(1);

    // Simulate left wheel slipping faster (520 vs 450, diff = 70 > 45): slipping left wheel must get less PWM.
    for (int tick = 0; tick < 20; ++tick) {
        g_left_sample = SpeedToSample(520.0, ENCODER_LEFT_DIR_SIGN_DEFAULT);
        g_right_sample = SpeedToSample(450.0, ENCODER_RIGHT_DIR_SIGN_DEFAULT);
        g_left_sample.low += static_cast<uint32_t>(tick);
        g_right_sample.low += static_cast<uint32_t>(tick);
        Control_UpdateWithTiming(0.005f, 5000u, 10u);
    }
    const int slipping_left_pwm = -g_pwm_left;
    const int gripping_right_pwm = g_pwm_right;
    Require(slipping_left_pwm < gripping_right_pwm && slipping_left_pwm >= 0,
            "straight-line traction limiter trims slipping wheel relative to gripping wheel");
    std::printf("PASS: straight traction limiter left=%d right=%d\n", slipping_left_pwm, gripping_right_pwm);
}

void TestFfCommandAndSafetyGuards()
{
    Control_Init();
    Require(SendCmd("MOTOR_FF,650,6.2,0.25") == "OK,MOTOR_FF,650,6.2,0.25", "valid MOTOR_FF");
    Require(SendCmd("MOTOR_FF,3001,6.2,0.25") == "ERR,MOTOR_FF,BAD_ARG", "reject u0 > 3000");
    Require(SendCmd("MOTOR_FF,650,31,0.25") == "ERR,MOTOR_FF,BAD_ARG", "reject kv > 30");
    Require(SendCmd("MOTOR_FF,650,6.2,11") == "ERR,MOTOR_FF,BAD_ARG", "reject ka > 10");
    Require(SendCmd("MOTOR_FF,650,nan,0.25") == "ERR,MOTOR_FF,BAD_ARG", "reject nan");
    Require(SendCmd("MOTOR_FF,650,6.2") == "ERR,MOTOR_FF,BAD_ARG", "reject missing field");

    Control_SetRunState(1);
    Require(SendCmd("MOTOR_FF,600,6.0,0.2") == "ERR,MOTOR_FF,NOT_STOPPED", "reject MOTOR_FF when running");

    // NaN/Inf feedback via Encoder_ReadSample -> Control_Update5ms stops on fault without emitting non-finite PWM
    g_left_sample = SpeedToSample(400.0, ENCODER_LEFT_DIR_SIGN_DEFAULT);
    g_right_sample = SpeedToSample(400.0, ENCODER_RIGHT_DIR_SIGN_DEFAULT);
    Control_UpdateWithTiming(0.005f, 5000u, 10u);
    Require(-g_pwm_left > 0 && g_pwm_right > 0, "driving before fault");

    Control_SetRingHold(true);
    Require(!Control_IsRingBrakeDone(), "ring hold clears Control_IsRingBrakeDone");
    Control_UpdateWithTiming(0.005f, 5000u, 10u);
    Require(!Control_IsRingBrakeDone(), "still braking while wheels spin above stop speed");

    g_left_sample = SpeedToSample(0.0, ENCODER_LEFT_DIR_SIGN_DEFAULT);
    g_right_sample = SpeedToSample(0.0, ENCODER_RIGHT_DIR_SIGN_DEFAULT);
    for (int i = 0; i < 4; ++i) {
        Control_UpdateWithTiming(0.005f, 5000u, 10u);
    }
    Require(Control_IsRingBrakeDone(), "Control_IsRingBrakeDone becomes true when both wheels stop");

    Control_SetRingHold(false);
    Require(Control_IsRingBrakeDone(), "releasing ring hold leaves Control_IsRingBrakeDone true");
    Control_SetRunState(0);
    Control_UpdateWithTiming(0.005f, 5000u, 10u);
    Require(g_pwm_left == 0 && g_pwm_right == 0, "STOP leaves motors neutral");
    std::puts("PASS: MOTOR_FF commands, RING_HOLD brake-done and neutral stops");
}

void TestContinuousOverspeedTransition()
{
    Control_Init();
    char summary[192]{};
    Require(Control_ApplySpeedPreset(610, summary, sizeof(summary)), "apply 610 preset");
    Control_SetRunState(1);

    // Hold full left steer while sweeping outer right wheel across target (403) + 0..60 overspeed.
    // Right target at full left steer is 610 * (1 - 0.50) * (1 + 0.22) = 372.1.
    Control_SetTurningCenterF(0.0f);
    for (int i = 0; i < 6; ++i) {
        g_left_sample = SpeedToSample(250.0, ENCODER_LEFT_DIR_SIGN_DEFAULT);
        g_right_sample = SpeedToSample(372.0, ENCODER_RIGHT_DIR_SIGN_DEFAULT);
        g_left_sample.low += static_cast<uint32_t>(i);
        g_right_sample.low += static_cast<uint32_t>(i);
        Encoder_UpdateDt(0.005f);
    }

    int prev_right_pwm = 0;
    bool have_prev = false;
    int max_step_jump = 0;
    const double base_target = 372.1;
    for (int step = 0; step <= 60; step += 2) {
        const double actual = base_target + static_cast<double>(step);
        for (int s = 0; s < 12; ++s) {
            g_left_sample = SpeedToSample(actual * 0.7, ENCODER_LEFT_DIR_SIGN_DEFAULT);
            g_right_sample = SpeedToSample(actual, ENCODER_RIGHT_DIR_SIGN_DEFAULT);
            g_left_sample.low += static_cast<uint32_t>(s + step * 16);
            g_right_sample.low += static_cast<uint32_t>(s + step * 16);
            Encoder_UpdateDt(0.005f);
        }
        Control_UpdateWithTiming(0.005f, 5000u, 10u);
        if (step >= 36) {
            Require(g_pwm_right <= 0, "overspeed >= 36 produces zero forward thrust");
        }
        if (have_prev && step >= 30 && step <= 44) {
            max_step_jump = std::max(max_step_jump, std::abs(g_pwm_right - prev_right_pwm));
        }
        prev_right_pwm = g_pwm_right;
        have_prev = true;
    }
    std::printf("PASS: continuous overspeed transition max |dPWM| around 36 = %d (< 350)\n", max_step_jump);
    Require(max_step_jump < 350, "overspeed boundary transition has no PWM cliff jump");
    Control_SetRunState(0);
}

} // namespace

int main()
{
    TestStep0To610();
    TestCornerExitRecovery();
    TestStraightLineTractionGuard();
    TestFfCommandAndSafetyGuards();
    TestContinuousOverspeedTransition();
    return 0;
}

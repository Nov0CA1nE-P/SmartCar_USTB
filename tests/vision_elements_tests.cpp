#include <atomic>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "beep_driver.h"
#include "control.h"
#include "encoder_driver.h"
#include "motor_driver.h"
#include "ncnn_task.h"
#include "ring_tracker.h"
#include "servo_driver.h"
#include "zebra_finish.h"

extern bool Control_TestMotorPidsReset(void);

namespace {

int g_motor_left = 0;
int g_motor_right = 0;
unsigned int g_servo_pulse = 0;
EncoderDriverSnapshot g_enc_snapshot{};
int g_beep_init_pin = -1;
int g_beep_init_calls = 0;

void Require(bool cond, const char *msg)
{
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        std::exit(1);
    }
}

} // namespace

// Hardware stubs
void Motor_Stop(void) { g_motor_left = 0; g_motor_right = 0; }
void Motor_SetPwm(int left, int right) { g_motor_left = left; g_motor_right = right; }
void Servo_SetPulse(unsigned int pulse) { g_servo_pulse = pulse; }
void Encoder_Update(void) {}
void Encoder_UpdateDt(float) {}
int Encoder_DriverIsReady(void) { return 1; }
int Encoder_SetDirectionSigns(int, int) { return 0; }
EncoderDriverSnapshot Encoder_GetSnapshot(void) { return g_enc_snapshot; }

int Beep_Init(int gpio_pin)
{
    g_beep_init_pin = gpio_pin;
    ++g_beep_init_calls;
    return 0;
}
int Beep_IsReady(void) { return g_beep_init_pin >= 0 ? 1 : 0; }
int Beep_GetPin(void) { return g_beep_init_pin; }
int Beep_SetState(int) { return 0; }
void Beep_Pattern(int, int, int, const std::atomic<bool> *) {}
void Beep_Close(void) { g_beep_init_pin = -1; }

static void TestRingStopTracker()
{
    // 1. Default full-frame trigger + shifted-ring during hold + 2500ms cooldown + sequential ring index 1, 2
    RingStopTracker tracker;
    auto r1 = tracker.Update(true, {{60, 87}}, 100, true);
    Require(r1.event == RingStopEvent::RingStop && r1.ring_index == 1 && tracker.IsHolding(),
            "first ring triggers stop with index 1");
    // Ring shifts >25px horizontally while braking during hold: must NOT queue a duplicate stop!
    auto r2 = tracker.Update(true, {{35, 60}}, 500, true);
    Require(r2.event == RingStopEvent::None && tracker.IsHolding(), "ring holds during hold_ms without queueing shift");
    auto r3 = tracker.Update(true, {{35, 60}}, 1100, true);
    Require(r3.event == RingStopEvent::RingResume && !tracker.IsHolding(), "ring resumes at 1000ms");
    // Immediately after resume (within 2500ms cooldown), residual ring sight must NOT re-trigger
    auto r_cool1 = tracker.Update(true, {{30, 55}}, 1150, true);
    Require(r_cool1.event == RingStopEvent::None, "residual ring ignored immediately after resume");
    auto r_cool2 = tracker.Update(true, {{20, 50}}, 3599, true);
    Require(r_cool2.event == RingStopEvent::None, "cooldown suppresses triggers until 2500ms");
    // Second ring arrives after cooldown (>= 1100 + 2500 = 3600) -> index 2
    auto r4 = tracker.Update(true, {{70, 78}}, 3700, true);
    Require(r4.event == RingStopEvent::RingStop && r4.ring_index == 2,
            "second ring triggers stop with index 2 after cooldown");

    // 2. Proximity trigger threshold (max_trigger_row = 45, hold_ms = 600)
    RingStopConfig cfg;
    cfg.max_trigger_row = 45;
    cfg.hold_ms = 600;
    tracker.Reset();
    tracker.SetConfig(cfg);
    Require(tracker.GetStopCount() == 0, "Reset clears stop count");
    auto p1 = tracker.Update(true, {{75, 80}}, 100, true);
    Require(p1.event == RingStopEvent::None, "far ring above max_trigger_row does not stop yet");
    auto p2 = tracker.Update(true, {{58, 80}}, 150, true);
    Require(p2.event == RingStopEvent::None, "ring still above max_trigger_row does not stop yet");
    auto p3 = tracker.Update(true, {{44, 80}}, 200, true);
    Require(p3.event == RingStopEvent::RingStop && p3.ring_index == 1 && p3.trigger_center.x == 44,
            "tracked ring triggers exactly once when crossing max_trigger_row");
    auto p4 = tracker.Update(true, {{44, 80}}, 800, true);
    Require(p4.event == RingStopEvent::RingResume, "custom hold_ms resumes on schedule");
    auto p5 = tracker.Update(true, {{32, 80}}, 850, true);
    Require(p5.event == RingStopEvent::None, "already-triggered ring does not retrigger closer");
}

static void TestZebraFinishTracker()
{
    ZebraFinishConfig cfg;
    cfg.stop_delay_ms = 200;
    ZebraFinishTracker z(cfg);
    z.Start();

    ZebraFinishObservation hit{true, true, 6, 18, 20, 140, 6};
    ZebraFinishObservation miss{true, false, -1, -1, -1, -1, 0};

    // Start zebra confirm (3 frames >= 30ms)
    z.Update(hit, 100);
    z.Update(hit, 120);
    z.Update(hit, 140);
    Require(z.GetPhase() == ZebraFinishPhase::LEAVING_START, "start zebra confirmed");
    // Near hits + leave start (5 misses >= 600ms)
    z.Update(hit, 160);
    z.Update(hit, 180);
    for (int i = 0; i < 6; ++i) z.Update(miss, static_cast<uint64_t>(220 + i * 150));
    Require(z.GetPhase() == ZebraFinishPhase::RUNNING, "entered RUNNING after leaving start zebra");

    // Return to finish zebra after > rearm_ms (2000ms)
    z.Update(hit, 3000);
    z.Update(hit, 3020);
    z.Update(hit, 3040);
    Require(z.GetPhase() == ZebraFinishPhase::FINISH_APPROACH && z.ConsumeFinishEvent(),
            "finish zebra confirmed");
    z.Update(hit, 3060);
    z.Update(hit, 3080);
    z.Update(miss, 3120);
    z.Update(miss, 3170);
    z.Update(miss, 3220);
    Require(z.GetPhase() == ZebraFinishPhase::STOP_DELAY, "entered STOP_DELAY after leaving finish zebra");
    z.Update(miss, 3350);
    Require(!z.StopRequested(), "does not stop before stop_delay_ms");
    z.Update(miss, 3450);
    Require(z.StopRequested() && z.ConsumeStopEvent(), "requests stop once stop_delay_ms elapses");

    // 2. Start zebra miss fallback (>3500ms valid absent frames -> RUNNING -> finish zebra stops)
    ZebraFinishConfig cfg_fallback;
    cfg_fallback.stop_delay_ms = 0;
    ZebraFinishTracker zf(cfg_fallback);
    zf.Start();
    zf.Update(miss, 100);
    zf.Update(miss, 2000);
    Require(zf.GetPhase() == ZebraFinishPhase::WAIT_START_ZEBRA, "stays waiting before start_miss_fallback_ms");
    zf.Update(miss, 3600);
    Require(zf.GetPhase() == ZebraFinishPhase::RUNNING, "auto promotes to RUNNING after 3500ms miss fallback");
    zf.Update(hit, 3700);
    zf.Update(hit, 3720);
    zf.Update(hit, 3740);
    Require(zf.GetPhase() == ZebraFinishPhase::FINISH_APPROACH && zf.ConsumeFinishEvent(),
            "finish zebra confirmed after start miss fallback");
    zf.Update(hit, 3760);
    zf.Update(hit, 3780);
    zf.Update(miss, 3810);
    zf.Update(miss, 3840);
    Require(zf.StopRequested() && zf.ConsumeStopEvent(),
            "finish leave triggers stop after start miss fallback");

    // 3. High-speed 610/650 finish passage: zebra crosses row 24 -> 12 -> 0 in 3 frames then immediately vanishes
    ZebraFinishConfig cfg_fast;
    cfg_fast.stop_delay_ms = 0;
    ZebraFinishTracker zfast(cfg_fast);
    zfast.Start();
    zfast.Update(hit, 100);
    zfast.Update(hit, 120);
    zfast.Update(hit, 140);
    for (int i = 0; i < 6; ++i) zfast.Update(miss, static_cast<uint64_t>(200 + i * 150));
    Require(zfast.GetPhase() == ZebraFinishPhase::RUNNING, "fast test entered RUNNING");
    ZebraFinishObservation z24{true, true, 24, 34, 20, 140, 6};
    ZebraFinishObservation z12{true, true, 12, 22, 20, 140, 6};
    ZebraFinishObservation z0{true, true, 0, 10, 20, 140, 6};
    zfast.Update(z24, 5000);
    zfast.Update(z12, 5018);
    zfast.Update(z0, 5036);
    Require(zfast.GetPhase() == ZebraFinishPhase::FINISH_APPROACH, "fast finish enters FINISH_APPROACH at row 0");
    zfast.Update(miss, 5054);
    zfast.Update(miss, 5085);
    Require(zfast.StopRequested() && zfast.ConsumeStopEvent(),
            "high-speed single-frame bottom zebra passage triggers stop instead of getting stuck in FINISH_APPROACH");

    // 3. PromoteStartIfWaiting triggered by ring stop -> RUNNING -> finish zebra stops
    ZebraFinishTracker zp(cfg_fallback);
    zp.Start();
    zp.Update(miss, 100);
    Require(zp.GetPhase() == ZebraFinishPhase::WAIT_START_ZEBRA, "initially waiting for start zebra");
    zp.PromoteStartIfWaiting(500);
    Require(zp.GetPhase() == ZebraFinishPhase::RUNNING, "PromoteStartIfWaiting transitions to RUNNING");
    zp.Update(hit, 2500);
    zp.Update(hit, 2520);
    zp.Update(hit, 2540);
    Require(zp.GetPhase() == ZebraFinishPhase::FINISH_APPROACH && zp.ConsumeFinishEvent(),
            "finish zebra confirmed after ring-triggered promotion");
    zp.Update(hit, 2560);
    zp.Update(hit, 2580);
    zp.Update(miss, 2610);
    zp.Update(miss, 2640);
    Require(zp.StopRequested() && zp.ConsumeStopEvent(),
            "finish leave triggers stop after ring-triggered promotion");
}

static void TestControlRingHoldAndObstacleSlow()
{
    Control_Init();
    g_enc_snapshot = {};
    g_enc_snapshot.left.ready = g_enc_snapshot.right.ready = 1;
    g_enc_snapshot.left.raw.valid = g_enc_snapshot.right.raw.valid = 1;
    g_enc_snapshot.left.speed_f = g_enc_snapshot.right.speed_f = 50.0f;

    char reply[128] = {};
    Require(Control_HandleRawCommand("OBSTACLE_SLOW,60", reply, sizeof(reply)) &&
            std::string(reply) == "OK,OBSTACLE_SLOW,60",
            "OBSTACLE_SLOW accepts valid range");
    Require(Control_HandleRawCommand("OBSTACLE_SLOW,20", reply, sizeof(reply)) &&
            std::string(reply) == "ERR,OBSTACLE_SLOW,BAD_ARG",
            "OBSTACLE_SLOW rejects out-of-range value");

    // Open-loop obstacle slow test (Control_Init boots CLOSED when encoder ready, so switch to OPEN explicitly)
    Require(Control_HandleRawCommand("MOTOR_MODE,OPEN", reply, sizeof(reply)) &&
            std::string(reply) == "OK,MOTOR_MODE,OPEN", "switch to open for open-loop obstacle slow test");
    Control_SetMotorBasePwm(1000);
    Control_SetRunState(1);
    Control_SetObstacleSlow(false);
    Control_Update5ms();
    Require(g_motor_left == -1000 && g_motor_right == 1000, "open-loop full PWM");
    Control_SetObstacleSlow(true);
    Control_Update5ms();
    Require(g_motor_left == -600 && g_motor_right == 600, "open-loop scaled by OBSTACLE_SLOW");

    // Closed-loop ring hold resets PIDs and halts motors cleanly
    Control_SetRunState(0);
    Control_Update5ms();
    Require(Control_HandleRawCommand("MOTOR_MODE,CLOSED", reply, sizeof(reply)) &&
            std::string(reply) == "OK,MOTOR_MODE,CLOSED", "switch to closed");
    Require(Control_HandleRawCommand("MOTOR_SPEED,200", reply, sizeof(reply)) &&
            std::string(reply) == "OK,MOTOR_SPEED,200", "set closed speed");
    Require(Control_HandleRawCommand("MOTOR_PID,4,25,0", reply, sizeof(reply)) &&
            std::string(reply) == "OK,MOTOR_PID,4,25,0", "set closed PID");

    Control_SetRunState(1);
    Control_SetObstacleSlow(false);
    for (int i = 0; i < 5; ++i) Control_Update5ms();
    Require(g_motor_left < 0 && g_motor_right > 0, "closed loop drives forward");

    Control_SetRingHold(true);
    Control_Update5ms();
    Require(g_motor_left > 0 && g_motor_right < 0 && Control_IsRunning() && Control_TestMotorPidsReset(),
            "ring hold applies reverse active brake while moving >20 and resets PIDs");

    // ABS tick 1: momentary wheel lockup <= 15 outputs 0/0 immediately (no reverse), but does NOT permanently kill brake
    g_enc_snapshot.left.speed_f = g_enc_snapshot.right.speed_f = 15.0f;
    Control_Update5ms();
    Require(g_motor_left == 0 && g_motor_right == 0 && Control_IsRunning() && Control_TestMotorPidsReset(),
            "ABS single low-speed tick releases to 0/0 without reversing");

    // ABS release recovery: when speed recovers to 200 on tick 2, active braking automatically resumes
    g_enc_snapshot.left.speed_f = g_enc_snapshot.right.speed_f = 200.0f;
    Control_Update5ms();
    Require(g_motor_left > 0 && g_motor_right < 0,
            "ABS resumes active braking once wheel recovers rolling grip");

    // ABS 3 consecutive low-speed ticks (<= 15) permanently latch 0/0 for the hold
    g_enc_snapshot.left.speed_f = g_enc_snapshot.right.speed_f = 10.0f;
    Control_Update5ms();
    Require(g_motor_left == 0 && g_motor_right == 0, "ABS low tick 1 outputs 0/0");
    Control_Update5ms();
    Require(g_motor_left == 0 && g_motor_right == 0, "ABS low tick 2 outputs 0/0");
    Control_Update5ms();
    Require(g_motor_left == 0 && g_motor_right == 0, "ABS low tick 3 latches done at 0/0");

    // Once latched after 3 consecutive ticks, rising speed stays 0/0 during same hold
    g_enc_snapshot.left.speed_f = g_enc_snapshot.right.speed_f = 40.0f;
    Control_Update5ms();
    Require(g_motor_left == 0 && g_motor_right == 0,
            "latched ring brake stays neutral without re-pulsing");

    Control_SetRingHold(false);
    g_enc_snapshot.left.speed_f = g_enc_snapshot.right.speed_f = 50.0f;
    Control_Update5ms();
    Require(g_motor_left < 0 && g_motor_right > 0, "ring resume smoothly restarts closed loop");

    // Finish-zebra ABS active brake: momentary low-speed tick releases without clearing finish_braking,
    // 3 consecutive low ticks permanently latch 0/0
    Control_TriggerFinishStop();
    Control_Update5ms();
    Require(!Control_IsRunning() && g_motor_left > 0 && g_motor_right < 0 && Control_TestMotorPidsReset(),
            "finish stop exits running state and applies reverse active brake while moving >15");
    g_enc_snapshot.left.speed_f = g_enc_snapshot.right.speed_f = 10.0f;
    Control_Update5ms();
    Require(g_motor_left == 0 && g_motor_right == 0, "finish ABS low tick 1 releases to 0/0");
    g_enc_snapshot.left.speed_f = g_enc_snapshot.right.speed_f = 120.0f;
    Control_Update5ms();
    Require(g_motor_left > 0 && g_motor_right < 0, "finish ABS resumes braking if speed rebounds after 1 low tick");
    g_enc_snapshot.left.speed_f = g_enc_snapshot.right.speed_f = 10.0f;
    for (int i = 0; i < 3; ++i) {
        Control_Update5ms();
        Require(g_motor_left == 0 && g_motor_right == 0, "finish ABS consecutive low ticks output 0/0");
    }
    g_enc_snapshot.left.speed_f = g_enc_snapshot.right.speed_f = 80.0f;
    Control_Update5ms();
    Require(g_motor_left == 0 && g_motor_right == 0, "finish brake stays permanently cleared once 3-tick locked");

    // Explicit STOP immediately cancels active finish brake without waiting
    Control_SetRunState(1);
    Control_Update5ms();
    Control_TriggerFinishStop();
    Control_SetRunState(0);
    Control_Update5ms();
    Require(g_motor_left == 0 && g_motor_right == 0, "explicit STOP immediately cancels finish brake");
    Require(Control_HandleRawCommand("RING_BRAKE,0", reply, sizeof(reply)) &&
            std::string(reply) == "OK,RING_BRAKE,0", "RING_BRAKE can be disabled");
    Require(Control_HandleRawCommand("RING_BRAKE,6600", reply, sizeof(reply)) &&
            std::string(reply) == "ERR,RING_BRAKE,BAD_ARG", "RING_BRAKE rejects >6500");
}

static void TestNcnnTaskUpgrades()
{
    auto cat = NcnnTask_MapCategory("载具");
    Require(cat.group_code == "vehicle" && cat.group_zh == "交通工具" && cat.beep_count == 3,
            "载具 maps to vehicle / 交通工具 / 3 beeps");

    char reply[128] = {};
    Require(NcnnTask_HandleCommand("BEEP_PIN,61", reply, sizeof(reply), false) &&
            std::string(reply) == "ERR,BEEP_PIN,RESERVED_ENCODER_PIN",
            "BEEP_PIN protects right encoder GPIO 61");
    Require(NcnnTask_HandleCommand("BEEP_PIN,62", reply, sizeof(reply), false) &&
            std::string(reply) == "ERR,BEEP_PIN,RESERVED_ENCODER_PIN",
            "BEEP_PIN protects left encoder GPIO 62");
    Require(NcnnTask_HandleCommand("BEEP_PIN,45", reply, sizeof(reply), true) &&
            std::string(reply) == "ERR,BEEP_PIN,NOT_STOPPED",
            "BEEP_PIN rejected while running");
    Require(NcnnTask_HandleCommand("BEEP_PIN,45", reply, sizeof(reply), false) &&
            std::string(reply) == "OK,BEEP_PIN,45" && g_beep_init_pin == 45,
            "BEEP_PIN switches buzzer pin when stopped");
    Require(NcnnTask_HandleCommand("BEEP_PIN,41", reply, sizeof(reply), false) &&
            std::string(reply) == "OK,BEEP_PIN,41" && g_beep_init_pin == 41,
            "BEEP_PIN switches to 41 when stopped");

    Require(NcnnTask_HandleCommand("MODEL_SIZE,96", reply, sizeof(reply), true) &&
            std::string(reply) == "ERR,MODEL_SIZE,NOT_STOPPED",
            "MODEL_SIZE rejected while running");
    Require(NcnnTask_HandleCommand("MODEL_SIZE,96", reply, sizeof(reply), false) &&
            std::string(reply) == "OK,MODEL_SIZE,96",
            "MODEL_SIZE accepts 96 when stopped");
    Require(NcnnTask_HandleCommand("MODEL_SIZE,16", reply, sizeof(reply), false) &&
            std::string(reply) == "ERR,MODEL_SIZE,BAD_ARG",
            "MODEL_SIZE rejects out-of-range size");
}

int main()
{
    TestRingStopTracker();
    TestZebraFinishTracker();
    TestControlRingHoldAndObstacleSlow();
    TestNcnnTaskUpgrades();
    std::cout << "PASS: vision elements (ring tracker, zebra tracker, ring hold/PID reset, obstacle slow, BEEP_PIN/MODEL_SIZE/载具)\n";
    return 0;
}

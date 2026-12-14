#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>
#include <thread>
#include <sys/mman.h>

#include "board_config.h"
#include "control.h"
#include "encoder_driver.h"
#include "register.h"

bool Control_TestMotorPidsReset(void);

static void require(bool ok, const char *message)
{
    if (!ok) { fprintf(stderr, "FAIL: %s\n", message); std::abort(); }
}

static void requireNear(float actual, float expected, const char *message)
{
    require(std::fabs(actual - expected) < 0.001f, message);
}

static FILE *directions[2]{};
static void *registers[2]{};
static int map_count = 0;
static int fail_map = 0;
static int gpio_closes = 0;
static int motor_left = 0, motor_right = 0, motor_stops = 0;
static unsigned int servo_pulse = 0;
static std::atomic<int> servo_barrier{0};

int fakeGpioInit(Gpio *gpio, int pin) asm("__wrap__Z9Gpio_InitP4Gpioi");
int fakeGpioDirection(Gpio *, const char *) asm("__wrap__Z17Gpio_SetDirectionP4GpioPKc");
void fakeGpioClose(Gpio *gpio) asm("__wrap__Z10Gpio_CloseP4Gpio");

int fakeGpioInit(Gpio *gpio, int pin)
{
    const int side = pin == ENCODER_LEFT_DIR_GPIO_PIN ? 0 : 1;
    directions[side] = tmpfile();
    require(directions[side] != nullptr, "create direction file");
    gpio->fd = fileno(directions[side]);
    gpio->number = pin;
    return 0;
}
int fakeGpioDirection(Gpio *, const char *) { return 0; }
void fakeGpioClose(Gpio *gpio)
{
    if (gpio->fd < 0) return;
    const int side = gpio->number == ENCODER_LEFT_DIR_GPIO_PIN ? 0 : 1;
    fclose(directions[side]);
    directions[side] = nullptr;
    gpio->fd = -1;
    ++gpio_closes;
}

void *map_register(uint32_t address, size_t size)
{
    require(address == (PWM_BASE_ADDR & ~(PAGE_SIZE - 1u)) && size == PAGE_SIZE, "map encoder register page");
    const int map = ++map_count;
    if (map == fail_map) return nullptr;
    require(map <= 2, "at most two page mappings");
    void *mapped = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    require(mapped != MAP_FAILED, "allocate fake MMIO page");
    registers[map - 1] = mapped;
    return mapped;
}

void Servo_SetPulse(unsigned int value)
{
    servo_pulse = value;
    if (servo_barrier.load() == 1) {
        servo_barrier.store(2);
        while (servo_barrier.load() != 3) std::this_thread::yield();
    }
}
void Motor_SetPwm(int left, int right) { motor_left = left; motor_right = right; }
void Motor_Stop() { ++motor_stops; Motor_SetPwm(0, 0); }

static void setDirection(int side, char byte)
{
    rewind(directions[side]);
    require(fputc(byte, directions[side]) != EOF && fflush(directions[side]) == 0, "set GPIO sample");
}

static void setRegister(int side, uint32_t offset, uint32_t value)
{
    const uint32_t pin = side == 0 ? ENCODER_LEFT_PWM_PIN : ENCODER_RIGHT_PWM_PIN;
    const uint32_t base = (PWM_BASE_ADDR & (PAGE_SIZE - 1u)) + pin * PWM_OFFSET;
    auto *page = static_cast<unsigned char *>(registers[side]);
    REG_WRITE(page + base + offset, value);
}

static void setWheels(uint32_t full)
{
    setRegister(0, FULL_BUFFER_OFFSET, full);
    setRegister(1, FULL_BUFFER_OFFSET, full);
    setDirection(0, '1');
    setDirection(1, '0');
}

static std::string command(const char *text)
{
    char reply[256];
    require(Control_HandleRawCommand(text, reply, sizeof(reply)), "new command claimed before legacy parser");
    return reply;
}

static void ok(const char *text) { require(command(text) == std::string("OK,") + text, text); }
static void pwm(int left, int right, const char *message)
{
    if (motor_left != left || motor_right != right) {
        fprintf(stderr, "PWM actual %d/%d; expected %d/%d\n", motor_left, motor_right, left, right);
        require(false, message);
    }
}

static void testEncoder()
{
    fail_map = 1;
    require(Encoder_DriverInit() != 0 && !Encoder_DriverIsReady() && gpio_closes == 1, "left map failure closes fd");
    fail_map = 2;
    map_count = 0;
    require(Encoder_DriverInit() != 0 && !Encoder_DriverIsReady() && gpio_closes == 3 &&
            directions[0] == nullptr && directions[1] == nullptr, "right map failure closes both fds");
    Encoder_Update();
    auto snapshot = Encoder_GetSnapshot();
    require(!snapshot.left.ready && !snapshot.right.ready && !snapshot.left.raw.valid && !snapshot.right.raw.valid,
            "no half-initialized driver");
    Control_Init();
    require(command("MOTOR_MODE,CLOSED") == "ERR,MOTOR_MODE,ENC_NOT_READY", "closed entry requires both encoders");
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-2000, 2000, "open loop works with missing encoders");
    Control_SetRunState(0);

    map_count = fail_map = 0;
    require(Encoder_DriverInit() == 0 && Encoder_DriverIsReady(), "driver retry succeeds");
    setWheels(0);
    setRegister(0, LOW_BUFFER_OFFSET, 1234);
    Encoder_Update();
    snapshot = Encoder_GetSnapshot();
    require(snapshot.left.raw.valid && snapshot.left.raw.full == 0 && snapshot.left.raw.low == 1234 &&
            snapshot.left.raw.ctrl == (CNTR_ENABLE_BIT | MEASURE_PULSE_BIT | INT_ENABLE_BIT), "raw registers preserved; no reset");
    requireNear(snapshot.left.speed_f, 0.0f, "zero period maps to zero speed");
    setWheels(3000000);
    Encoder_Update();
    requireNear(Encoder_GetLeftSpeedF(), 0.35f * 2.0f / 3.0f, "left floating speed and default sign");
    requireNear(Encoder_GetRightSpeedF(), 0.35f * 2.0f / 3.0f, "right floating speed and default sign");
    require(Encoder_GetLeftSpeed() == 0 && Encoder_GetRightSpeed() == 0, "legacy integer getters");
    require(Encoder_SetDirectionSigns(-1, 1) == 0 && Encoder_SetDirectionSigns(-1, 0) == -1, "atomic validation of both signs");
    Encoder_Update();
    requireNear(Encoder_GetLeftSpeedF(), -0.35f * 2.0f / 3.0f, "left flipped sign");
    requireNear(Encoder_GetRightSpeedF(), -0.35f * 2.0f / 3.0f, "right flipped sign");
    setDirection(1, 'x');
    Gpio gpio{};
    gpio.fd = fileno(directions[1]);
    require(Gpio_ReadValueChecked(&gpio) == -1 && Gpio_ReadValue(&gpio) == 0, "GPIO invalid byte and legacy fallback");
    gpio.fd = -1;
    require(Gpio_ReadValueChecked(&gpio) == -1, "GPIO bad fd");
    Encoder_Update();
    snapshot = Encoder_GetSnapshot();
    require(snapshot.right.ready && !snapshot.right.raw.valid && snapshot.right.raw.dir_raw == -1 &&
            snapshot.right.raw.full == 3000000 && snapshot.right.speed_f == 0.0f, "GPIO error cannot fabricate negative speed");
    Encoder empty{};
    EncoderRawSample sample{123, 1, 1, 1, 1};
    require(Encoder_ReadSample(&empty, &sample) != 0 && !sample.valid, "raw read not ready");
    empty.ready = 1;
    require(Encoder_ReadSample(&empty, &sample) != 0 && !sample.valid, "raw read null registers");
    require(Encoder_CalcSpeedFromSample(nullptr) == 0.0, "null speed sample");
    sample = {3000000, 0, 0, -1, 1};
    require(Encoder_CalcSpeedFromSample(&sample) == 0.0, "invalid raw direction despite valid flag");
}

static PidController motorPid(float kp, float ki, float kd, float dt)
{
    PidController pid;
    Pid_Init(&pid, PID_INCREMENTAL);
    pid.kp = kp;
    pid.ki = ki;
    pid.kd = kd;
    pid.dt = dt;
    pid.output_limit = MAX_CLOSED_PWM;
    return pid;
}

static void testPid()
{
    auto pid = motorPid(2.0f, 0.0f, 0.0f, 0.5f);
    requireNear(Pid_CalcIncremental(&pid, 6, 2), 8, "P step 1");
    requireNear(Pid_CalcIncremental(&pid, 6, 3), 6, "P step 2");
    pid = motorPid(2, 4, 0, 0.5f);
    requireNear(Pid_CalcIncremental(&pid, 6, 2), 16, "PI step 1");
    requireNear(Pid_CalcIncremental(&pid, 6, 3), 20, "PI step 2");
    pid = motorPid(2, 4, 0.5f, 0.5f);
    requireNear(Pid_CalcIncremental(&pid, 6, 2), 20, "PID step 1");
    requireNear(Pid_CalcIncremental(&pid, 6, 3), 19, "PID step 2");
    requireNear(Pid_CalcIncremental(&pid, 6, 3), 26, "PID step 3");
    require(pid.last_error == 3 && pid.prev_error == 3, "error history advances");

    pid = motorPid(0, 1, 0, 1);
    pid.output = MAX_CLOSED_PWM - 1.0f;
    requireNear(Pid_CalcIncremental(&pid, 2, 0), MAX_CLOSED_PWM - 1.0f, "drop integral pushing above the cap");
    pid.kp = 10;
    requireNear(Pid_CalcIncremental(&pid, 6, 0), MAX_CLOSED_PWM, "P component is clipped at the hard cap");
    pid.kp = 0;
    requireNear(Pid_CalcIncremental(&pid, 0, 2), MAX_CLOSED_PWM - 2.0f, "reverse integral leaves upper saturation");
    pid.output = 1;
    requireNear(Pid_CalcIncremental(&pid, 0, 2), 1, "drop integral pushing below floor");
    pid.kp = 1000;
    requireNear(Pid_CalcIncremental(&pid, 0, 10), 0, "P component is clipped at the floor");
    pid.kp = 0;
    requireNear(Pid_CalcIncremental(&pid, 2, 0), 2, "reverse integral leaves lower saturation");
    pid = motorPid(0, 1, 0, 0.005f);
    for (int tick = 0; tick < 120; ++tick) Pid_CalcIncremental(&pid, 1, 0);
    requireNear(pid.output, 0.6f, "sub-PWM steps accumulate in float");
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    require(Pid_CalcIncremental(nullptr, 1, 0) == 0, "null PID");
    pid.output = MAX_CLOSED_PWM + 1000.0f;
    requireNear(Pid_CalcIncremental(&pid, nan, 0), MAX_CLOSED_PWM, "NaN target returns finite clipped prior output");
    requireNear(Pid_CalcIncremental(&pid, 0, inf), MAX_CLOSED_PWM, "Inf feedback returns clipped prior output");
    for (float dt : {0.0f, -1.0f, nan, inf}) {
        pid.dt = dt;
        requireNear(Pid_CalcIncremental(&pid, 0, 0), MAX_CLOSED_PWM, "bad dt returns clipped prior output");
    }
    pid.dt = 0.005f;
    for (float PidController::*gain : {&PidController::kp, &PidController::ki, &PidController::kd}) {
        pid.*gain = nan;
        requireNear(Pid_CalcIncremental(&pid, 0, 0), MAX_CLOSED_PWM, "bad gain returns clipped prior output");
        pid.*gain = 0;
    }
    require(pid.output == MAX_CLOSED_PWM + 1000.0f && pid.last_error == 1 && pid.prev_error == 1 && pid.target == 1,
            "invalid inputs do not advance state");
    pid.output = nan;
    requireNear(Pid_CalcIncremental(&pid, nan, 0), 0, "non-finite prior output never escapes");
    pid.output_limit = 0;
    requireNear(Pid_CalcIncremental(&pid, 5, 0), 0, "zero limit is not unlimited");

    // W4: straight overspeed (actual > target + 40) bleeds integral rapidly (>= 120 PWM/tick)
    pid = motorPid(4.0f, 25.0f, 0.0f, 0.005f);
    pid.output = 3000.0f;
    pid.last_error = -45.0f;
    pid.prev_error = -45.0f;
    const float bled = Pid_CalcIncremental(&pid, 600.0f, 645.0f);
    require(bled <= 2880.0f, "straight overspeed actual > target + 40 rapidly bleeds integral by >= 120");
    pid = motorPid(0.0f, 25.0f, 0.0f, 0.005f);
    pid.output = 1000.0f;
    const float bleed_3x = Pid_CalcIncremental(&pid, 600.0f, 620.0f);
    requireNear(bleed_3x, 1000.0f - (25.0f * 3.0f * 0.005f * 20.0f), "moderate overspeed (< -15) uses 3x integral bleed");
}

static void testCommandsAndControl()
{
    Control_Init();
    setWheels(0);
    Control_Update5ms();
    require(!Control_IsRunning() && servo_pulse == SERVO_MID_VALUE, "boot stopped and centered");
    pwm(0, 0, "boot motor stopped");
    // Encoders are ready here, so Control_Init boots directly into CLOSED with default speed 340.
    Control_SetRunState(1);
    Control_Update5ms();
    require(motor_left < 0 && motor_right > 0, "boot mode is CLOSED with default 340 forward speed");
    Control_SetRunState(0);
    ok("MOTOR_MODE,OPEN");
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-2000, 2000, "explicit OPEN mode works with current polarity");
    ProtocolCommand legacy;
    char reply[64];
    require(!Control_HandleRawCommand("MOTOR_BASE,500", reply, sizeof(reply)) &&
            Protocol_ParseCommand("MOTOR_BASE, 500", &legacy) == 0 && Control_HandleCommand(&legacy) == 1,
            "MOTOR_BASE still uses legacy parser");
    Control_SetServoPid(2.0f, 0.0f, 0.0f);
    Control_SetTurningCenter(IMAGE_CENTER_X + 10);
    Control_Update5ms();
    require(servo_pulse == SERVO_MID_VALUE - 20, "explicit steering P is 2");
    pwm(-503, 497, "original open differential and physical signs");
    const char *commands[] = {"MOTOR_MODE,CLOSED", "MOTOR_SPEED,80", "MOTOR_PID,10,2,0", "MOTOR_DIFF,1", "CURVE_SLOW,0.4", "CORNER_BRAKE,1200", "ENC_DIR,1,-1"};
    for (const char *text : commands) {
        const std::string verb = std::string(text).substr(0, std::string(text).find(','));
        require(command(text) == "ERR," + verb + ",NOT_STOPPED", "reject each command when running");
    }
    Control_SetRunState(0);
    Control_UpdateStartButton(1, 0);
    Control_UpdateStartButton(1, 30);
    Control_UpdateStartButton(0, 40);
    require(Control_UpdateStartButton(0, 70) == StartButtonEvent::Queued, "key queues start");
    for (const char *text : commands) {
        const std::string verb = std::string(text).substr(0, std::string(text).find(','));
        require(command(text) == "ERR," + verb + ",KEY_PENDING", "reject each command during countdown");
    }
    require(Control_UpdateStartButton(0, 2069) == StartButtonEvent::None && !Control_IsRunning(), "key waits full 2s");
    require(Control_UpdateStartButton(0, 2070) == StartButtonEvent::Started && Control_IsRunning(), "key starts at deadline");
    Control_Update5ms();
    pwm(-503, 497, "legacy key start drives open loop");
    Control_SetRunState(0);
    ok("MOTOR_MODE,CLOSED");
    require(!Control_IsRunning(), "mode transition does not start");
    Control_Update5ms();
    pwm(0, 0, "mode transition keeps PWM neutral");
    ok("MOTOR_SPEED,0");
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(0, 0, "zero target stays neutral");
    Control_SetRunState(0);
    ok("MOTOR_SPEED,80");
    for (const char *bad : {"MOTOR_PID,1,,0", "MOTOR_PID,1,2,3,4", "MOTOR_PID,1,2,", "MOTOR_PID,1001,0,0",
                           "MOTOR_PID,-1,0,0", "MOTOR_PID,1,nan,0", "MOTOR_SPEED,50abc", "MOTOR_SPEED,NaN",
                           "MOTOR_SPEED,Inf", "MOTOR_SPEED,701", "MOTOR_SPEED,700.00001", "MOTOR_SPEED,-1",
                           "MOTOR_SPEED,1e-1000", "MOTOR_SPEED,", "MOTOR_SPEED", "MOTOR_SPEED,,80",
                           "MOTOR_DIFF,1.01", "MOTOR_DIFF,0x1bad", "MOTOR_DIFF,-0.1", "CURVE_SLOW,0.66", "CURVE_SLOW,-0.1",
                           "CORNER_BRAKE,-1", "CORNER_BRAKE,3001", "CORNER_BRAKE,abc", "ENC_DIR,0,1",
                           "ENC_DIR,1,-2", "ENC_DIR,1,1abc", "MOTOR_MODE,OPEN,", "MOTOR_MODE,CL"}) {
        const std::string verb = std::string(bad).substr(0, std::string(bad).find(','));
        require(command(bad) == "ERR," + verb + ",BAD_ARG", bad);
    }
    const std::string long_command = "MOTOR_SPEED,80" + std::string(300, ' ') + "garbage";
    require(command(long_command.c_str()) == "ERR,MOTOR_SPEED,BAD_ARG", "garbage beyond legacy length limit");
    // Verify default curve slowdown + diff at full steer (curve_slow=0.40, diff=0.22, PID=1,0,0, FF=0,0,0, speed=100 -> 60 * 1.22 / 0.78 = 73 / 47)
    ok("MOTOR_FF,0,0,0");
    ok("MOTOR_PID,1,0,0");
    ok("MOTOR_SPEED,100");
    Control_SetTurningCenter(IMAGE_CENTER_X + 1000);
    Control_SetRunState(1);
    Control_Update5ms();
    require(servo_pulse == SERVO_MIN_VALUE, "right turn uses limited servo pulse");
    pwm(-73, 47, "default curve slowdown 0.40 and diff 0.22 at full right steer");
    Control_SetRunState(0);
    ok("CURVE_SLOW,0");
    ok("MOTOR_DIFF,1");
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-130, 70, "right turn speeds outside left; 30 percent max when curve_slow is 0");
    Control_SetTurningCenter(IMAGE_CENTER_X - 1000);
    Control_Update5ms();
    pwm(-70, 130, "left turn speeds outside right");
    Control_SetRunState(0);
    ok("MOTOR_SPEED,700");
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-490, 700, "left turn outer target capped at MAX_CLOSED_SPEED");
    Control_SetRunState(0);
    ok("MOTOR_PID,1000,2,0");
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-7200, 7200, "default 550 preset closed hard output limit is 7200");
    const int stops_before_fault = motor_stops;
    setDirection(1, 'x');
    Control_Update5ms();
    require(!Control_IsRunning() && motor_stops == stops_before_fault + 1 &&
            Control_TakeEncoderFault() && !Control_TakeEncoderFault(), "invalid sample stops both motors and reports once");
    pwm(0, 0, "encoder fault writes neutral PWM in the same tick");
    require(Control_TestMotorPidsReset(), "encoder fault clears both PID states");
    setWheels(0);
    Control_SetTurningCenter(IMAGE_CENTER_X);
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-7200, 7200, "fault reset permits a fresh P step capped at 7200");
    Control_SetRunState(0);
    ok("MOTOR_SPEED,0");
    Control_SetRunState(1);
    const int stops_before_zero = motor_stops;
    Control_Update5ms();
    pwm(0, 0, "zero target writes neutral PWM");
    require(Control_TestMotorPidsReset(), "zero target leaves both PID states clear");
    require(Control_IsRunning() && motor_stops == stops_before_zero, "zero target writes Motor_SetPwm(0,0)");
    Control_SetRunState(0);
    ok("ENC_DIR,-1,1");
    setWheels(100000);
    Control_Update5ms();
    requireNear(Encoder_GetLeftSpeedF(), -7, "ENC_DIR published to left sampling");
    requireNear(Encoder_GetRightSpeedF(), -7, "ENC_DIR published to right sampling");
    ok("MOTOR_MODE,OPEN");
    setDirection(1, 'x');
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-500, 500, "open mode retains MOTOR_BASE and ignores invalid encoder");
    require(!Control_TakeEncoderFault(), "open encoder errors do not raise motor fault");
}

static void testStopGenerationAndConcurrency()
{
    Control_Init();
    setWheels(0);
    ok("MOTOR_MODE,CLOSED");
    ok("MOTOR_FF,0,0,0");
    ok("MOTOR_SPEED,100");
    ok("MOTOR_PID,1,100,0");
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-150, 150, "first PI sample");
    Control_Update5ms();
    pwm(-200, 200, "PI state accumulated");
    Control_SetRunState(0);
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-150, 150, "STOP then START before next tick resets both PIDs");

    servo_barrier.store(1);
    std::thread in_flight(Control_Update5ms);
    while (servo_barrier.load() != 2) std::this_thread::yield();
    Control_SetRunState(0);
    Control_SetRunState(1);
    servo_barrier.store(3);
    in_flight.join();
    pwm(0, 0, "stop generation suppresses stale in-flight tick");
    Control_Update5ms();
    pwm(-150, 150, "after suppressed tick new run starts with reset PI");
    Control_SetRunState(0);
    ok("MOTOR_SPEED,1");
    ok("MOTOR_PID,100,0,0.1");
    std::thread writer([] {
        for (int index = 0; index < 1000; ++index) {
            Control_SetRunState(0);
            ok(index % 2 == 0 ? "MOTOR_PID,100,0,0.1" : "MOTOR_PID,200,0,0.4");
            Control_SetRunState(1);
            std::this_thread::yield();
        }
    });
    std::thread legacy_writer([] {
        for (int index = 0; index < 1000; ++index) {
            Control_SetMotorBasePwm(index);
            Control_SetServoPid(2, 0, 0);
            Control_SetTurningCenter(IMAGE_CENTER_X);
        }
    });
    for (int index = 0; index < 1000; ++index) {
        Control_Update5ms();
        require(motor_left == -motor_right && (motor_right == 0 || motor_right == 100 || motor_right == 120 ||
                motor_right == 200 || motor_right == 280), "both wheels see whole gain pairs, never mixed gains");
    }
    writer.join();
    legacy_writer.join();
    Control_NotifySignalStop();
    Control_Update5ms();
    require(Control_IsShutdownApplied() && !Control_IsRunning(), "signal flag is converted to a timer-owned stop");
    Control_SetRunState(1);
    require(!Control_IsRunning(), "shutdown cannot restart");
    pwm(0, 0, "shutdown PWM neutral");
}

static void testEncoderFeedback()
{
    Encoder_SetDirectionSigns(1, -1);
    setWheels(0);
    Encoder_Update();
    require(Encoder_GetSnapshot().left.stalled, "zero period stalls immediately");
    Encoder_ResetDistance();
    setWheels(10000);
    setRegister(1, FULL_BUFFER_OFFSET, 0);
    Encoder_Update();
    requireNear(Encoder_GetLeftSpeedF(), 70, "first EMA step from zero");
    for (int tick = 1; tick <= 15; ++tick) {
        Encoder_Update();
        const auto left = Encoder_GetSnapshot().left;
        require(!left.stalled && left.raw_speed_f == 200 && left.speed_f > 0, "15 repeats still moving");
        requireNear(left.distance, 1.0f + tick, "distance follows raw not EMA");
        if (tick == 1) requireNear(left.speed_f, 115.5f, "second EMA step");
    }
    for (int tick = 0; tick < 20; ++tick) {
        Encoder_Update();
        const auto left = Encoder_GetSnapshot().left;
        require(left.raw.valid && left.stalled && left.raw_speed_f == 0 && left.speed_f == 0, "repeat 16 cuts EMA immediately");
        requireNear(Encoder_GetLeftDistance(), 16, "no drift while latched");
    }
    requireNear(Encoder_GetAvgDistance(), 8, "average includes stationary wheel");
    setRegister(0, LOW_BUFFER_OFFSET, 4321);
    Encoder_Update();
    require(!Encoder_GetSnapshot().left.stalled, "low change releases latch");
    requireNear(Encoder_GetLeftSpeedF(), 70, "restart uses fresh EMA");
    setRegister(0, FULL_BUFFER_OFFSET, 8000);
    Encoder_Update();
    requireNear(Encoder_GetLeftSpeedF(), 133, "one-tick spike smoothed");
    setRegister(0, FULL_BUFFER_OFFSET, 10000);
    Encoder_Update();
    requireNear(Encoder_GetLeftSpeedF(), 156.45f, "EMA after spike");
    for (int tick = 0; tick < 16; ++tick) Encoder_Update();
    require(Encoder_GetSnapshot().left.stalled, "latched again");
    setRegister(0, FULL_BUFFER_OFFSET, 1);
    Encoder_Update();
    require(!Encoder_GetSnapshot().left.stalled && Encoder_GetSnapshot().left.raw_speed_f == 2000, "full change releases latch; capped");
    requireNear(Encoder_GetLeftSpeedF(), 700, "clamp precedes EMA");
    Encoder_ResetDistance();
    Encoder_SetDirectionSigns(-1, -1);
    Encoder_Update();
    requireNear(Encoder_GetLeftSpeedF(), -700, "sign flip drops old EMA");
    requireNear(Encoder_GetSnapshot().left.raw_speed_f, -2000, "negative spike capped");
    requireNear(Encoder_GetLeftDistance(), -10, "signed capped distance step");
    setDirection(0, 'x');
    Encoder_Update();
    const auto invalid = Encoder_GetSnapshot().left;
    require(!invalid.raw.valid && !invalid.stalled && invalid.raw_speed_f == 0 && invalid.speed_f == 0 && invalid.distance == -10,
            "invalid sample resets feedback without integrating");
    setDirection(0, '1');
    setRegister(1, FULL_BUFFER_OFFSET, 10000);
    Encoder_Update();
    requireNear(Encoder_GetLeftSpeedF(), -700, "valid sample after error starts fresh");
    requireNear(Encoder_GetRightDistance(), 1, "independent right distance");
    Encoder_ResetDistance();
    require(Encoder_GetLeftDistance() == 0 && Encoder_GetRightDistance() == 0 && Encoder_GetAvgDistance() == 0, "reset both wheels");
}

static void testCornerOverspeedBrake()
{
    Control_Init();
    Encoder_SetDirectionSigns(ENCODER_LEFT_DIR_SIGN_DEFAULT, ENCODER_RIGHT_DIR_SIGN_DEFAULT);
    auto setSpeed = [](uint32_t period) {
        setDirection(0, '1');
        setDirection(1, '0');
        for (uint32_t i = 0; i < 20; ++i) {
            setRegister(0, FULL_BUFFER_OFFSET, period);
            setRegister(1, FULL_BUFFER_OFFSET, period);
            setRegister(0, LOW_BUFFER_OFFSET, 100 + i);
            setRegister(1, LOW_BUFFER_OFFSET, 100 + i);
            Encoder_Update();
        }
    };

    // 1. Straight at 550 with actual ~556 (overspeed ~6 <= 45): keeps driving forward, no corner brake.
    setSpeed(3600); // ~555.6
    Control_SetTurningCenter(IMAGE_CENTER_X);
    Control_SetRunState(1);
    setRegister(0, LOW_BUFFER_OFFSET, 301);
    setRegister(1, LOW_BUFFER_OFFSET, 301);
    Control_Update5ms();
    require(motor_left <= 0 && motor_right >= 0, "small straight overspeed <=45 does not reverse brake");

    // 2. Sudden full-left turn while wheels are still ~556: target drops to ~257/403 -> both wheels overspeed > 45 -> reverse brake!
    Control_SetTurningCenter(IMAGE_CENTER_X - 1000);
    setRegister(0, LOW_BUFFER_OFFSET, 302);
    setRegister(1, LOW_BUFFER_OFFSET, 302);
    Control_Update5ms();
    require(motor_left > 0 && motor_left <= 1500, "inner left wheel applies bounded reverse corner brake");
    require(motor_right < 0 && motor_right >= -1500, "outer right wheel applies bounded reverse corner brake");
    require(motor_left > -motor_right, "inner wheel brakes harder than outer wheel to assist turn-in");

    // 3. Recovery once actual speed drops back near target (~360): smooth preloaded forward PWM, no stale huge spike.
    setSpeed(5556); // ~360 (left target ~257 still overspeed >45 -> brakes; right target ~403 -> resumes forward smoothly)
    setRegister(0, LOW_BUFFER_OFFSET, 303);
    setRegister(1, LOW_BUFFER_OFFSET, 303);
    Control_Update5ms();
    require(motor_left > 0, "inner wheel still >45 over target keeps gentle brake");
    require(motor_right >= 1500 && motor_right <= 4500, "outer wheel resumes near feedforward cruise PWM without spike");

    // 3b. LOG_TEL can be toggled cleanly (even while running) and rejects invalid values.
    ok("LOG_TEL,1");
    ok("LOG_TEL,0");
    require(command("LOG_TEL,2") == "ERR,LOG_TEL,BAD_ARG", "LOG_TEL rejects >1");
    require(command("LOG_TEL,-1") == "ERR,LOG_TEL,BAD_ARG", "LOG_TEL rejects <0");
    require(command("PRESET,580") == "ERR,PRESET,NOT_STOPPED", "PRESET rejected while running");

    // 4. CORNER_BRAKE,0 disables corner braking completely.
    Control_SetRunState(0);
    // Verify all 5 coordinated speed presets (500, 550, 580, 610, 650) and rejection of invalid presets.
    char summary[192] = {};
    require(!Control_ApplySpeedPreset(400, summary, sizeof(summary)), "reject invalid preset 400");
    require(!Control_ApplySpeedPreset(700, summary, sizeof(summary)), "reject invalid preset 700");
    require(command("PRESET,520") == "ERR,PRESET,BAD_ARG", "PRESET command rejects unlisted speed");
    for (int preset : {500, 550, 580, 610, 650}) {
        require(Control_ApplySpeedPreset(preset, summary, sizeof(summary)), "apply valid preset");
        require(std::string(summary).find(std::to_string(preset)) != std::string::npos, "summary includes speed");
    }
    // Check 650 preset full-right steer target with PID=1,0,0 (FF=0,0,0): 650 * (1-0.47) = 344.5 -> *1.20=413, *0.80=276
    require(Control_ApplySpeedPreset(650, summary, sizeof(summary)), "apply 650 preset");
    ok("SPEED_RAMP,0");
    ok("MOTOR_FF,0,0,0");
    ok("MOTOR_PID,1,0,0");
    setWheels(0);
    Control_SetTurningCenter(IMAGE_CENTER_X + 1000);
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-413, 276, "650 preset sets curve_slow=0.47 and diff=0.20");
    Control_SetRunState(0);
    // Verify per-gear PWM caps: 500 -> 6500, 550 -> 7200, 580 -> 7600, 610 -> 8000, 650 -> 8500
    Control_SetTurningCenter(IMAGE_CENTER_X);
    for (auto [preset, expected_cap] : std::initializer_list<std::pair<int, int>>{{500, 6500}, {550, 7200}, {580, 7600}, {610, 8000}, {650, 8500}}) {
        require(Control_ApplySpeedPreset(preset, summary, sizeof(summary)), "apply preset for PWM cap check");
        ok("SPEED_RAMP,0");
        ok("MOTOR_PID,1000,0,0");
        Control_SetRunState(1);
        Control_Update5ms();
        pwm(-expected_cap, expected_cap, "per-gear PWM cap enforced");
        Control_SetRunState(0);
    }
    // Check 580 preset full-right steer target with PID=1,0,0 (FF=0,0,0): 580 * (1-0.46) = 313.2 -> *1.22=382, *0.78=244
    require(Control_ApplySpeedPreset(580, summary, sizeof(summary)), "apply 580 preset");
    ok("MOTOR_FF,0,0,0");
    ok("MOTOR_PID,1,0,0");
    setWheels(0);
    Control_SetTurningCenter(IMAGE_CENTER_X + 1000);
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-382, 244, "580 preset sets curve_slow=0.46 and diff=0.22");
    Control_SetRunState(0);
    require(Control_ApplySpeedPreset(550, summary, sizeof(summary)), "restore 550 preset");
    ok("MOTOR_PID,4,25,0");

    // Verify Wave 1 2nd-order PD + servo deadband + small-steer speed deadband
    Control_Init();
    setWheels(0);
    Control_SetTurningCenter(IMAGE_CENTER_X + 1); // |e|=1 -> output ~2.23 < deadband 4 -> pulse stays centered 1600
    Control_Update5ms();
    require(servo_pulse == SERVO_MID_VALUE, "servo deadband eliminates 1px straight jitter");
    Control_SetTurningCenter(IMAGE_CENTER_X + 10); // |e|=10 -> soft 2nd-order PD (~25 pulse steady, <= 0.24 full steer)
    for (int i = 0; i < 20; ++i) Control_Update5ms();
    const int pulse_e10 = servo_pulse;
    require(pulse_e10 < SERVO_MID_VALUE && (SERVO_MID_VALUE - pulse_e10) < 34, "2nd-order PD is calmer than linear 3.4 at |e|=10");
    // Small steer (within 0.24 deadband) must NOT reduce base speed (curve_scale = 1.0)
    ok("MOTOR_FF,0,0,0");
    ok("MOTOR_PID,1,0,0");
    ok("MOTOR_SPEED,100");
    ok("MOTOR_DIFF,0");
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-100, 100, "small steer inside steer_deadband preserves 100% straight speed");
    Control_SetRunState(0);
    // Validate SERVO_PD2, SERVO_DEAD, STEER_DEAD commands
    ok("SERVO_PD2,2.0,0.03,0.05");
    ok("SERVO_DEAD,6");
    ok("STEER_DEAD,0.25");
    require(command("SERVO_PD2,25,0,0") == "ERR,SERVO_PD2,BAD_ARG", "SERVO_PD2 rejects kp1>20");
    require(command("SERVO_DEAD,25") == "ERR,SERVO_DEAD,BAD_ARG", "SERVO_DEAD rejects >20");
    require(command("STEER_DEAD,0.6") == "ERR,STEER_DEAD,BAD_ARG", "STEER_DEAD rejects >0.5");

    // Verify Wave 2 far speed lookahead slowdown + asymmetric Speed_Ramp
    Control_Init();
    setWheels(0);
    ok("MOTOR_FF,0,0,0");
    ok("MOTOR_PID,1,0,0");
    ok("MOTOR_SPEED,200");
    ok("MOTOR_DIFF,0");
    ok("CURVE_SLOW,0.40");
    ok("SPEED_RAMP,10");
    Control_SetTurningCenter(IMAGE_CENTER_X);
    Control_SetFarCurveError(0.0f);
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-10, 10, "asymmetric speed ramp steps smoothly up by 10 on tick 1");
    Control_Update5ms();
    pwm(-20, 20, "asymmetric speed ramp steps up to 20 on tick 2");
    Control_SetRunState(0);
    ok("SPEED_RAMP,0");
    Control_SetFarCurveError(56.0f); // >26px triggers proactive far-curve slowdown even while steering is straight
    Control_SetRunState(1);
    Control_Update5ms();
    require(motor_right < 200 && motor_right > 100, "far speed lookahead slows straight speed before steering locks");
    Control_SetFarCurveError(0.0f);
    Control_SetRunState(0);
    require(command("SPEED_RAMP,60") == "ERR,SPEED_RAMP,BAD_ARG", "SPEED_RAMP rejects >50");

    Control_Init();
    setWheels(0);
    ok("CORNER_BRAKE,0");
    setSpeed(4000); // ~500
    Control_SetTurningCenter(IMAGE_CENTER_X - 1000);
    Control_SetRunState(1);
    setRegister(0, LOW_BUFFER_OFFSET, 304);
    setRegister(1, LOW_BUFFER_OFFSET, 304);
    Control_Update5ms();
    require(motor_left <= 0 && motor_right >= 0, "with CORNER_BRAKE,0 closed wheel control never reverses");

    // W4: Control_SetFinishApproach(true) caps desired_speed <= 320 and enables gentle corner_brake bleed
    Control_Init();
    setWheels(0);
    ok("MOTOR_FF,0,0,0");
    ok("MOTOR_PID,1,0,0");
    ok("MOTOR_SPEED,650");
    ok("MOTOR_DIFF,0");
    Control_SetTurningCenter(IMAGE_CENTER_X);
    Control_SetFinishApproach(true);
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-320, 320, "finish approach caps target speed to <= 320");
    Control_SetFinishApproach(false);
    Control_Update5ms();
    pwm(-650, 650, "clearing finish approach restores full target speed");
    Control_SetRunState(0);

    // 5. Low-speed guard (actual <= 60): never outputs reverse brake even if overspeed > 45.
    Control_SetRunState(0);
    ok("CORNER_BRAKE,1500");
    ok("MOTOR_SPEED,5");
    setSpeed(36363); // ~55 (<= 60, overspeed ~50 > 45)
    Control_SetTurningCenter(IMAGE_CENTER_X);
    Control_SetRunState(1);
    setRegister(0, LOW_BUFFER_OFFSET, 305);
    setRegister(1, LOW_BUFFER_OFFSET, 305);
    Control_Update5ms();
    pwm(0, 0, "low-speed guard cuts to 0 instead of reversing");
    Control_SetRunState(0);
}

int main()
{
    testEncoder();
    testEncoderFeedback();
    testPid();
    testCommandsAndControl();
    testCornerOverspeedBrake();
    testStopGenerationAndConcurrency();
    for (int side = 0; side < 2; ++side) {
        fclose(directions[side]);
        require(munmap(registers[side], PAGE_SIZE) == 0, "release fake MMIO page");
    }
    puts("PASS: closed-loop control, encoder diagnostics, commands and concurrency");
}

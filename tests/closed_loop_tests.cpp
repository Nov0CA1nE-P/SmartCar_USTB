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
    setDirection(0, '0');
    setDirection(1, '1');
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
    require(Encoder_SetDirectionSigns(1, -1) == 0 && Encoder_SetDirectionSigns(-1, 0) == -1, "atomic validation of both signs");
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
    pid.output = 3999;
    requireNear(Pid_CalcIncremental(&pid, 2, 0), 3999, "drop integral pushing above the cap");
    pid.kp = 10;
    requireNear(Pid_CalcIncremental(&pid, 6, 0), 4000, "P component is clipped at the hard cap");
    pid.kp = 0;
    requireNear(Pid_CalcIncremental(&pid, 0, 2), 3998, "reverse integral leaves upper saturation");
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
    pid.output = 5000;
    requireNear(Pid_CalcIncremental(&pid, nan, 0), 4000, "NaN target returns finite clipped prior output");
    requireNear(Pid_CalcIncremental(&pid, 0, inf), 4000, "Inf feedback returns clipped prior output");
    for (float dt : {0.0f, -1.0f, nan, inf}) {
        pid.dt = dt;
        requireNear(Pid_CalcIncremental(&pid, 0, 0), 4000, "bad dt returns clipped prior output");
    }
    pid.dt = 0.005f;
    for (float PidController::*gain : {&PidController::kp, &PidController::ki, &PidController::kd}) {
        pid.*gain = nan;
        requireNear(Pid_CalcIncremental(&pid, 0, 0), 4000, "bad gain returns clipped prior output");
        pid.*gain = 0;
    }
    require(pid.output == 5000 && pid.last_error == 1 && pid.prev_error == 1 && pid.target == 1,
            "invalid inputs do not advance state");
    pid.output = nan;
    requireNear(Pid_CalcIncremental(&pid, nan, 0), 0, "non-finite prior output never escapes");
    pid.output_limit = 0;
    requireNear(Pid_CalcIncremental(&pid, 5, 0), 0, "zero limit is not unlimited");
}

static void testCommandsAndControl()
{
    Control_Init();
    setWheels(0);
    Control_Update5ms();
    require(!Control_IsRunning() && servo_pulse == SERVO_MID_VALUE, "boot stopped and centered");
    pwm(0, 0, "boot motor stopped");
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-2000, 2000, "boot mode is OPEN with old polarity");
    ProtocolCommand legacy;
    char reply[64];
    require(!Control_HandleRawCommand("MOTOR_BASE,500", reply, sizeof(reply)) &&
            Protocol_ParseCommand("MOTOR_BASE, 500", &legacy) == 0 && Control_HandleCommand(&legacy) == 1,
            "MOTOR_BASE still uses legacy parser");
    Control_SetTurningCenter(IMAGE_CENTER_X + 10);
    Control_Update5ms();
    require(servo_pulse == SERVO_MID_VALUE - 20, "boot steering P is 2");
    pwm(-503, 497, "original open differential and physical signs");
    const char *commands[] = {"MOTOR_MODE,CLOSED", "MOTOR_SPEED,80", "MOTOR_PID,10,2,0", "MOTOR_DIFF,1", "ENC_DIR,-1,1"};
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
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(0, 0, "default target zero");
    Control_SetRunState(0);
    ok("MOTOR_SPEED,80");
    for (const char *bad : {"MOTOR_PID,1,,0", "MOTOR_PID,1,2,3,4", "MOTOR_PID,1,2,", "MOTOR_PID,1001,0,0",
                           "MOTOR_PID,-1,0,0", "MOTOR_PID,1,nan,0", "MOTOR_SPEED,50abc", "MOTOR_SPEED,NaN",
                           "MOTOR_SPEED,Inf", "MOTOR_SPEED,501", "MOTOR_SPEED,500.00001", "MOTOR_SPEED,-1",
                           "MOTOR_SPEED,1e-1000", "MOTOR_SPEED,", "MOTOR_SPEED", "MOTOR_SPEED,,80",
                           "MOTOR_DIFF,1.01", "MOTOR_DIFF,0x1bad", "MOTOR_DIFF,-0.1", "ENC_DIR,0,1",
                           "ENC_DIR,1,-2", "ENC_DIR,1,1abc", "MOTOR_MODE,OPEN,", "MOTOR_MODE,CL"}) {
        const std::string verb = std::string(bad).substr(0, std::string(bad).find(','));
        require(command(bad) == "ERR," + verb + ",BAD_ARG", bad);
    }
    const std::string long_command = "MOTOR_SPEED,80" + std::string(300, ' ') + "garbage";
    require(command(long_command.c_str()) == "ERR,MOTOR_SPEED,BAD_ARG", "garbage beyond legacy length limit");
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-801, 801, "default motor gains / diff zero; invalid commands did not change settings");
    Control_SetRunState(0);
    ok("MOTOR_PID,1,0,0");
    ok("MOTOR_DIFF,1");
    ok("MOTOR_SPEED,100");
    Control_SetTurningCenter(IMAGE_CENTER_X + 1000);
    Control_SetRunState(1);
    Control_Update5ms();
    require(servo_pulse == SERVO_MIN_VALUE, "right turn uses limited servo pulse");
    pwm(-130, 70, "right turn speeds outside left; 30 percent max");
    Control_SetTurningCenter(IMAGE_CENTER_X - 1000);
    Control_Update5ms();
    pwm(-70, 130, "left turn speeds outside right");
    Control_SetRunState(0);
    ok("MOTOR_SPEED,500");
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-350, 500, "left turn outer target capped at MAX_CLOSED_SPEED");
    Control_SetRunState(0);
    ok("MOTOR_PID,1000,2,0");
    Control_SetRunState(1);
    Control_Update5ms();
    pwm(-4000, 4000, "independent closed hard output limit");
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
    pwm(-4000, 4000, "fault reset permits a fresh P step");
    Control_SetRunState(0);
    ok("MOTOR_SPEED,0");
    Control_SetRunState(1);
    const int stops_before_zero = motor_stops;
    Control_Update5ms();
    pwm(0, 0, "zero target writes neutral PWM");
    require(Control_TestMotorPidsReset(), "zero target leaves both PID states clear");
    require(Control_IsRunning() && motor_stops == stops_before_zero, "zero target writes Motor_SetPwm(0,0)");
    Control_SetRunState(0);
    ok("ENC_DIR,1,-1");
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
    Encoder_SetDirectionSigns(-1, 1);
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
    Encoder_SetDirectionSigns(1, 1);
    Encoder_Update();
    requireNear(Encoder_GetLeftSpeedF(), -700, "sign flip drops old EMA");
    requireNear(Encoder_GetSnapshot().left.raw_speed_f, -2000, "negative spike capped");
    requireNear(Encoder_GetLeftDistance(), -10, "signed capped distance step");
    setDirection(0, 'x');
    Encoder_Update();
    const auto invalid = Encoder_GetSnapshot().left;
    require(!invalid.raw.valid && !invalid.stalled && invalid.raw_speed_f == 0 && invalid.speed_f == 0 && invalid.distance == -10,
            "invalid sample resets feedback without integrating");
    setDirection(0, '0');
    setRegister(1, FULL_BUFFER_OFFSET, 10000);
    Encoder_Update();
    requireNear(Encoder_GetLeftSpeedF(), -700, "valid sample after error starts fresh");
    requireNear(Encoder_GetRightDistance(), 1, "independent right distance");
    Encoder_ResetDistance();
    require(Encoder_GetLeftDistance() == 0 && Encoder_GetRightDistance() == 0 && Encoder_GetAvgDistance() == 0, "reset both wheels");
}

int main()
{
    testEncoder();
    testEncoderFeedback();
    testPid();
    testCommandsAndControl();
    testStopGenerationAndConcurrency();
    for (int side = 0; side < 2; ++side) {
        fclose(directions[side]);
        require(munmap(registers[side], PAGE_SIZE) == 0, "release fake MMIO page");
    }
    puts("PASS: closed-loop control, encoder diagnostics, commands and concurrency");
}

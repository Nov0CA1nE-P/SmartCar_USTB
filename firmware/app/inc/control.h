#ifndef APP_CONTROL_H
#define APP_CONTROL_H

#include <stddef.h>
#include <stdint.h>
#include <type_traits>
#include "protocol.h"
#include "start_button.h"

/**
 * @brief PID 控制类型。
 */
typedef enum {
    PID_POSITION = 0,     // 位置式 PID
    PID_INCREMENTAL = 1   // 增量式 PID
} PidMode;

enum MotorControlMode { MOTOR_MODE_OPEN, MOTOR_MODE_CLOSED };
constexpr float MAX_CLOSED_SPEED = 700.0f;
constexpr float MAX_CLOSED_PWM = 9000.0f;

/**
 * @brief PID 控制器结构体。
 */
typedef struct {
    PidMode mode;        // PID 类型
    float kp;            // 比例系数
    float ki;            // 积分系数
    float kd;            // 微分系数
    float dt;            // 控制周期，单位秒
    float target;        // 目标值
    float actual;        // 反馈值
    float error;         // 本次误差
    float last_error;    // 上一次误差
    float prev_error;    // 上上次误差
    float integral;      // 位置式 PID 积分项
    float output;        // PID 输出
    float output_limit;  // 位置式为对称限幅（0 为不限幅）；增量式为上限
    float min_output;    // 增量式下限
    float integral_limit;// 积分限幅，0 表示不限幅
} PidController;


void Pid_Init(PidController *pid, PidMode mode);
void Pid_Reset(PidController *pid);
float Pid_CalcPosition(PidController *pid, float target, float actual);
float Pid_CalcIncremental(PidController *pid, float target, float actual);
void Control_Init(void);
void Control_Update5ms(void);
void Control_UpdateWithTiming(float dt_sec, uint32_t period_us, uint32_t prev_exec_us);
bool Control_IsLogTelemetryEnabled(void);
void Control_SetRunState(int running);
void Control_TriggerFinishStop(void);
int Control_IsRunning(void);
bool Control_IsStartPending(void);
void Control_SetRingHold(bool hold);
bool Control_IsRingHeld(void);
bool Control_IsRingBrakeDone(void);
void Control_SetObstacleSlow(bool slow);
void Control_SetStraightCorridor(bool active);
void Control_SetFinishApproach(bool active);
void Control_NotifySignalStop(void);
void Control_RequestShutdown(void);
bool Control_IsShutdownApplied(void);
bool Control_TakeEncoderFault(void);
StartButtonEvent Control_UpdateStartButton(int level, uint64_t now_ms);
void Control_SetTurningCenter(int center);
int Control_GetTurningCenter(void);
void Control_SetTurningCenterF(float center);
float Control_GetTurningCenterF(void);
struct ControlCorridorTelemetry {
    uint8_t state = 0;      // 0=Off, 1=Fresh, 2=Held
    uint8_t reject = 0;     // CorridorReject code
    uint8_t obs_rows = 0;
    uint8_t far_rows = 0;
    float far_res = -1.0f;
    float min_clr = -1.0f;
    float slope = 0.0f;
    float raw_center = 80.0f;
    float target_col = -1.0f;
    float out_center = 80.0f;
    uint32_t frame_id = 0;
};

struct ControlVisionSnapshot {
    float turning_center_f = 80.0f;
    float far_curve_error = 0.0f;
    bool obstacle_slow = false;
    bool straight_corridor = false;
    ControlCorridorTelemetry corridor{};
};
static_assert(std::is_trivially_copyable<ControlVisionSnapshot>::value, "Vision snapshots must be trivially copyable");

void Control_PublishVisionSnapshot(const ControlVisionSnapshot &snapshot);
void Control_InvalidateVision(void);
void Control_SetFarCurveError(float error_px);
void Control_SetCorridorTelemetry(const ControlCorridorTelemetry &telemetry);
void Control_SetMotorBasePwm(int pwm);
void Control_SetServoPid(float kp, float ki, float kd);
int Control_HandleCommand(const ProtocolCommand *command);
/** Handle and acknowledge a new command using the untruncated input. */
bool Control_HandleRawCommand(const char *text, char *reply, size_t reply_size);
/** Apply a coordinated race speed preset (500, 550, 580, 610, or 650) while stopped. */
bool Control_ApplySpeedPreset(int speed_preset, char *summary, size_t summary_size);

#endif /* APP_CONTROL_H */

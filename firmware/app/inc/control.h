#ifndef APP_CONTROL_H
#define APP_CONTROL_H

#include <stddef.h>
#include <stdint.h>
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
constexpr float MAX_CLOSED_SPEED = 500.0f;
constexpr float MAX_CLOSED_PWM = 4000.0f;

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
void Control_SetRunState(int running);
int Control_IsRunning(void);
void Control_NotifySignalStop(void);
void Control_RequestShutdown(void);
bool Control_IsShutdownApplied(void);
bool Control_TakeEncoderFault(void);
StartButtonEvent Control_UpdateStartButton(int level, uint64_t now_ms);
void Control_SetTurningCenter(int center);
int Control_GetTurningCenter(void);
void Control_SetMotorBasePwm(int pwm);
void Control_SetServoPid(float kp, float ki, float kd);
int Control_HandleCommand(const ProtocolCommand *command);
/** Handle and acknowledge a new command using the untruncated input. */
bool Control_HandleRawCommand(const char *text, char *reply, size_t reply_size);

#endif /* APP_CONTROL_H */

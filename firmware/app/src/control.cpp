#include "control.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include "board_config.h"
#include "encoder_driver.h"
#include "motor_driver.h"
#include "servo_driver.h"

#define MOTOR_CLOSED_LOOP false  // 电机闭环控制标志，如果编码器可用，则设为 true，否则为 false

#define ABS(x) ((x) > 0 ? (x) : -(x))

static PidController g_servo_pid; // 舵机 PID 
static StartButtonController g_start_control; // 按键与上位机共用同一个原子运行状态
static volatile int g_turning_center = IMAGE_CENTER_X; // 转向中心
static int g_servo_pulse = SERVO_MID_VALUE; // 最近下发给舵机的限幅后 PWM，非实测角度
#if MOTOR_CLOSED_LOOP
static PidController g_motorL_pid; // 左电机 PID
static PidController g_motorR_pid; // 右电机 PID
static volatile int g_motor_base_speed = 100; // 电机基础目标速度
#else
static volatile int g_motor_base_pwm = 2000;   // 开环控制 PWM 基础值
#endif
static int g_motor_diff_k = 3; // 电机差速因子


/**
 * @brief 浮点数限幅函数
 */
static float clamp_float(float value, float min_value, float max_value)
{
    if(value < min_value)
    {
        return min_value;
    }
    if(value > max_value)
    {
        return max_value;
    }
    return value;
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

/**
 * @brief 计算增量式 PID。
 * @param pid PID 控制器对象。
 * @param target 目标值。
 * @param actual 反馈值。
 * @retval PID 累加输出值。
 */
float Pid_CalcIncremental(PidController *pid, float target, float actual)
{
    // 请在此处编写增量式 PID 的计算代码...
}

/**
 * @brief 初始化控制模块。
 */
void Control_Init(void)
{
    Pid_Init(&g_servo_pid, PID_POSITION);
    g_start_control.SetRunning(false);
    g_turning_center = IMAGE_CENTER_X; // 将转向中心设为图像左右中心，保证一开始前轮朝前
    #if MOTOR_CLOSED_LOOP
    Pid_Init(&g_motorL_pid, PID_INCREMENTAL);
    Pid_Init(&g_motorR_pid, PID_INCREMENTAL);
    g_motorL_pid.output_limit = 4000.0f; // 舵机闭环输出限幅，影响加减速能力
    g_motorR_pid.output_limit = 4000.0f; // 舵机闭环输出限幅，影响加减速能力
    #else
    // g_motor_base_pwm = 2000;
    #endif
}

/**
 * @brief 5ms 周期控制中断回调函数
 */
void Control_Update5ms(void)
{
    // 读取编码器
    Encoder_Update();
    // 传入转向中心，计算舵机 PID 控制舵机
    const int center = g_turning_center;
    Control_ServoByTurningCenter(center);
    static unsigned int log_divider = 0;
    if(++log_divider >= 20) // 10Hz 诊断日志，避免每 5ms 刷屏
    {
        log_divider = 0;
        printf("center:%d error:%+d pid:%.1f pulse:%d run:%d\n", center,
               center - IMAGE_CENTER_X, g_servo_pid.output, g_servo_pulse, Control_IsRunning());
        fflush(stdout);
    }
    // 运行标志为 0 时停车
    if(!Control_IsRunning())
    {
        Motor_Stop();
        return;
    }
    // 控制电机
    #if MOTOR_CLOSED_LOOP
    Control_MotorBySpeed(g_motor_base_speed, g_servo_pid.output);
    #else
    Control_MotorByPwm(g_motor_base_pwm, g_servo_pid.output);
    #endif
}

/**
 * @brief 设置车辆运行状态。
 * @param running 非 0 表示发车，0 表示停车。
 */
void Control_SetRunState(int running)
{
    g_start_control.SetRunning(running != 0);
}

/**
 * @brief 获取车辆运行状态。
 * @retval 非 0 表示运行，0 表示停止。
 */
int Control_IsRunning(void)
{
    return g_start_control.IsRunning() ? 1 : 0;
}

StartButtonEvent Control_UpdateStartButton(int level, uint64_t now_ms)
{
    return g_start_control.Update(level, now_ms);
}

/**
 * @brief 设置转向中心。
 * @param center 图像处理得到的转向中心。
 */
void Control_SetTurningCenter(int center)
{
    g_turning_center = center;
}

/**
 * @brief 设置电机开环控制基础 PWM 值
 * @param pwm 基础 PWM 值
 */
void Control_SetMotorBasePwm(int pwm)
{
    #if !MOTOR_CLOSED_LOOP
    g_motor_base_pwm = pwm;
    #endif
}

/**
 * @brief 设置电机闭环控制基础速度
 * @param speed 基础速度
 */
void Control_SetMotorBaseSpeed(int speed)
{
    #if MOTOR_CLOSED_LOOP
    g_motor_base_speed = speed;
    #endif
}

/**
 * @brief 设置电机差速因子
 * @param diff_k 差速因子
 */
void Control_SetMotorDiff(int diff_k)
{
    g_motor_diff_k = diff_k;
}

/**
 * @brief 获取当前转向中心。
 * @retval 当前转向中心。
 */
int Control_GetTurningCenter(void)
{
    return g_turning_center;
}

/**
 * @brief 设置舵机 PID 参数。
 * @param kp 比例系数。
 * @param ki 积分系数。
 * @param kd 微分系数。
 */
void Control_SetServoPid(float kp, float ki, float kd)
{
    g_servo_pid.kp = kp;
    g_servo_pid.ki = ki;
    g_servo_pid.kd = kd;
}

/**
 * @brief 设置电机 PID 参数。
 * @param kp 比例系数。
 * @param ki 积分系数。
 * @param kd 微分系数。
 */
void Control_SetMotorPid(float kp, float ki, float kd)
{
    #if MOTOR_CLOSED_LOOP
    g_motorL_pid.kp = kp;
    g_motorL_pid.ki = ki;
    g_motorL_pid.kd = kd;

    g_motorR_pid.kp = kp;
    g_motorR_pid.ki = ki;
    g_motorR_pid.kd = kd;
    #endif
}

/**
 * @brief 根据转向中心计算并设置舵机输出。
 * @param center 图像处理得到的转向中心。
 */
void Control_ServoByTurningCenter(int center)
{
    float output = Pid_CalcPosition(&g_servo_pid, (float)center, (float)IMAGE_CENTER_X);
    // 舵机输出值 = 舵机中值 - 舵机 PID 输出值
    int servo_pulse = SERVO_MID_VALUE - (int)output;
    // 限幅
    if(servo_pulse > SERVO_MAX_VALUE)
    {
        servo_pulse = SERVO_MAX_VALUE;
    }
    if(servo_pulse < SERVO_MIN_VALUE)
    {
        servo_pulse = SERVO_MIN_VALUE;
    }
    // 调用舵机接口
    g_servo_pulse = servo_pulse;
    Servo_SetPulse((unsigned int)servo_pulse);
}

/**
 * @brief 电机开环控制
 * @param base_pwm PWM 基础值
 * @param servo_output 舵机输出值（用于计算差速）
 */
void Control_MotorByPwm(int base_pwm, float servo_output)
{
    #if !MOTOR_CLOSED_LOOP
    int diff_num = g_motor_diff_k * ABS((int)servo_output); // 差速中间变量
    // 差速限幅
    if(diff_num > 3000)
    {
        diff_num = 3000;
    }
    else if(diff_num < 0)
    {
        diff_num = 0;
    }
    // 应用差速
    int pwmL = base_pwm;
    int pwmR = base_pwm;
    if((int)servo_output < 0) // 左转
    {
        pwmR = (int)(pwmR * (10000 + diff_num) / 10000);
        pwmL = (int)(pwmL * (10000 - diff_num) / 10000);
    }
    else if((int)servo_output > 0) // 右转
    {
        pwmL = (int)(pwmL * (10000 + diff_num) / 10000);
        pwmR = (int)(pwmR * (10000 - diff_num) / 10000);
    }
    if(Control_IsRunning())
    {
        Motor_SetPwm(-pwmL, pwmR); // 本车正 PWM 前进：左通道负、右通道正；差速大小保持不变
    }
    else // 停车时停止 PWM 输出，小车会惯性滑行。想要快速开环停车可以短暂输出一个负的 PWM 值
    {
        Motor_SetPwm(0, 0);
    }
    #endif
}

/**
 * @brief 电机闭环控制
 * @param target_speed 目标速度
 * @param servo_output 舵机输出值（用于计算差速）
 */
void Control_MotorBySpeed(int target_speed, float servo_output)
{
    #if MOTOR_CLOSED_LOOP
    // 请在此处编写闭环控制代码
    #endif
}

/**
 * @brief 处理控制参数类指令。
 * @param command 解析后的上位机指令。
 * @retval 1 已处理。
 * @retval 0 不是本模块负责的指令。
 */
int Control_HandleCommand(const ProtocolCommand *command)
{
    if(command == NULL)
    {
        return 0;
    }

    if(strcmp(command->type, "SERVO_PID") == 0 && command->param_count >= 3) // 舵机 PID 设置指令
    {
        Control_SetServoPid((float)atof(command->params[0]), (float)atof(command->params[1]), (float)atof(command->params[2]));
        return 1;
    }

    if(strcmp(command->type, "MOTOR_BASE") == 0 && command->param_count >= 1) // 电机设置指令
    {
        #if MOTOR_CLOSED_LOOP
        g_motor_base_speed = atoi(command->params[0]);  // 闭环则设置基础目标速度
        #else
        g_motor_base_pwm = atoi(command->params[0]); // 开环则设置基础 PWM 值
        #endif
        return 1;
    }

    return 0;
}

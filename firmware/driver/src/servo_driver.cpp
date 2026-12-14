#include "servo_driver.h"

#include <cerrno>
#include <cstdio>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>

#include "board_config.h"

static int g_servo_fd = -1;
static int g_last_servo_pulse = -1;
static bool g_servo_rewind = true;

void Servo_Close(void)
{
    if (g_servo_fd >= 0) close(g_servo_fd);
    g_servo_fd = -1;
    g_last_servo_pulse = -1;
    g_servo_rewind = true;
}

static bool Servo_WritePulse(uint16_t pulse)
{
    if (g_servo_fd >= 0 && g_last_servo_pulse == pulse) return true;

    for (int attempt = 0; attempt < 2; ++attempt) {
        if (g_servo_fd < 0) g_servo_fd = open(SERVO_PWM_DEVICE, O_WRONLY | O_CLOEXEC);
        if (g_servo_fd < 0) return false;

        if (g_servo_rewind && lseek(g_servo_fd, 0, SEEK_SET) < 0) {
            if (errno != ESPIPE && errno != EINVAL) {
                Servo_Close();
                continue;
            }
            g_servo_rewind = false;
        }
        const ssize_t count = write(g_servo_fd, &pulse, sizeof(pulse));
        if (count == static_cast<ssize_t>(sizeof(pulse)) || count == 0) {
            g_last_servo_pulse = pulse;
            return true;
        }
        Servo_Close();
    }
    return false;
}

/**
 * @brief 初始化舵机。
 * @retval 0 成功。
 * @retval -1 失败。
 */
int Servo_Init(void)
{
    Servo_Close();
    return Servo_WritePulse(SERVO_MID_VALUE) ? 0 : -1;
}

/**
 * @brief 设置舵机脉宽。
 * @param pulse 舵机脉宽值，范围由板级配置决定。
 * @retval 无。
 */
void Servo_SetPulse(unsigned int pulse)
{
    if (pulse > SERVO_MAX_VALUE) {
        pulse = SERVO_MAX_VALUE;
    }
    if (pulse < SERVO_MIN_VALUE) {
        pulse = SERVO_MIN_VALUE;
    }
    (void)Servo_WritePulse(static_cast<uint16_t>(pulse));
}

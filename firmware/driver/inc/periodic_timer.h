#ifndef DRIVER_PERIODIC_TIMER_H
#define DRIVER_PERIODIC_TIMER_H

#include <stdint.h>

/**
 * @brief 周期定时器回调函数类型。
 */
typedef void (*PeriodicTimer_Callback)(void);

struct PeriodicTimerTiming {
    uint64_t timestamp_us;
    uint32_t period_us;
    uint32_t prev_exec_us;
};

int PeriodicTimer_InitMs(uint32_t ms, PeriodicTimer_Callback callback);
void PeriodicTimer_Stop(void);
/** Current callback timing, or all zeros outside the timer thread. */
PeriodicTimerTiming PeriodicTimer_GetTiming(void);

#endif /* DRIVER_PERIODIC_TIMER_H */

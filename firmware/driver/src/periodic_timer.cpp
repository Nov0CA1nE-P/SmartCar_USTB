#include "periodic_timer.h"

#include <memory>

#include "zf_driver_pit.h"

static std::unique_ptr<Pit_timer> g_timer;

/**
 * @brief 初始化毫秒级周期定时器。
 * @param ms 周期，单位毫秒。
 * @param callback 周期回调函数。
 * @retval 0 成功。
 * @retval -1 失败。
 */
int PeriodicTimer_InitMs(uint32_t ms, PeriodicTimer_Callback callback)
{
    if (callback == nullptr || ms == 0 || g_timer) return -1;
    g_timer = std::make_unique<Pit_timer>(std::chrono::milliseconds(ms), callback);
    return 0;
}

void PeriodicTimer_Stop(void)
{
    g_timer.reset();
}

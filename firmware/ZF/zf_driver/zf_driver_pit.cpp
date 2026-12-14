/*********************************************************************************************************************
* LS2K0300 Opensourec Library 即（LS2K0300 开源库）是一个基于官方 SDK 接口的第三方开源库
* Copyright (c) 2022 SEEKFREE 逐飞科技
*
* 本文件是LS2K0300 开源库的一部分
*
* LS2K0300 开源库 是免费软件
* 您可以根据自由软件基金会发布的 GPL（GNU General Public License，即 GNU通用公共许可证）的条款
* 即 GPL 的第3版（即 GPL3.0）或（您选择的）任何后来的版本，重新发布和/或修改它
*
* 本开源库的发布是希望它能发挥作用，但并未对其作任何的保证
* 甚至没有隐含的适销性或适合特定用途的保证
* 更多细节请参见 GPL
*
* 您应该在收到本开源库的同时收到一份 GPL 的副本
* 如果没有，请参阅<https://www.gnu.org/licenses/>
*
* 额外注明：
* 本开源库使用 GPL3.0 开源许可证协议 以上许可申明为译文版本
* 许可申明英文版在 libraries/doc 文件夹下的 GPL3_permission_statement.txt 文件中
* 许可证副本在 libraries 文件夹下 即该文件夹下的 LICENSE 文件
* 欢迎各位使用并传播本程序 但修改内容时必须保留逐飞科技的版权声明（即本声明）
*
* 文件名称          zf_driver_delay
* 公司名称          成都逐飞科技有限公司
* 适用平台          LS2K0300
* 店铺链接          https://seekfree.taobao.com/
*
* 修改记录
* 日期              作者           备注
* 2025-02-27        大W            first version
********************************************************************************************************************/

#include "zf_driver_pit.h"
#include "zf_driver_file.h"



#include <algorithm>
#include <cerrno>
#include <limits>
#include <sched.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <time.h>
#include <utility>

namespace {
constexpr uint64_t kNsPerSecond = 1000000000;
thread_local PitTickTiming g_tick_timing{};

uint64_t ToNs(const timespec &ts)
{
    return static_cast<uint64_t>(ts.tv_sec) * kNsPerSecond + ts.tv_nsec;
}

timespec ToTimespec(uint64_t ns)
{
    return {static_cast<time_t>(ns / kNsPerSecond), static_cast<long>(ns % kNsPerSecond)};
}

uint32_t ElapsedUs(uint64_t ns)
{
    return static_cast<uint32_t>(std::min<uint64_t>(ns / 1000, std::numeric_limits<uint32_t>::max()));
}

void ConfigureRealtimeThread()
{
    (void)prctl(PR_SET_TIMERSLACK, 1UL, 0UL, 0UL, 0UL);
    const int min_priority = sched_get_priority_min(SCHED_FIFO);
    const int max_priority = sched_get_priority_max(SCHED_FIFO);
    if (min_priority >= 0 && max_priority >= min_priority) {
        sched_param param{};
        param.sched_priority = std::clamp(60, min_priority, max_priority);
        (void)sched_setscheduler(0, SCHED_FIFO, &param);
    }
    (void)mlockall(MCL_CURRENT | MCL_FUTURE);
}
}

PitTickTiming Pit_timer::CurrentTiming() { return g_tick_timing; }

void Pit_timer::timerLoop()
{
    if (!callback || interval.count() <= 0 ||
        interval > std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::nanoseconds::max())) return;
    const auto interval_ns = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(interval).count());
    ConfigureRealtimeThread();

    timespec now{};
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return;
    uint64_t next_ns = ToNs(now) + interval_ns;
    uint64_t prev_start_ns = 0;
    uint32_t prev_exec_us = 0;
    while (running.load(std::memory_order_relaxed)) {
        const timespec next_ts = ToTimespec(next_ns);
        int result;
        do {
            result = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next_ts, nullptr);
        } while (result == EINTR && running.load(std::memory_order_relaxed));
        if (result != 0 || !running.load(std::memory_order_relaxed)) break;

        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) break;
        const uint64_t start_ns = ToNs(now);
        g_tick_timing = {start_ns / 1000,
                         prev_start_ns == 0 ? 0u : ElapsedUs(start_ns - prev_start_ns), prev_exec_us};
        callback();
        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) break;
        const uint64_t end_ns = ToNs(now);
        g_tick_timing = {};
        prev_exec_us = ElapsedUs(end_ns - start_ns);
        prev_start_ns = start_ns;
        next_ns += interval_ns;
        if (end_ns >= next_ns) {
            next_ns += ((end_ns - next_ns) / interval_ns + 1) * interval_ns;
        }
    }
}

// 实现构造函数
Pit_timer::Pit_timer(std::chrono::milliseconds interval, std::function<void()> callback)
    : running(true), interval(interval), callback(std::move(callback))
{
    timer_thread = std::thread(&Pit_timer::timerLoop, this);
}

// 实现析构函数
Pit_timer::~Pit_timer() 
{
    running = false;
    if (timer_thread.joinable()) 
    {
        timer_thread.join();
    }
}

Pit_timer* g_pit_timer = nullptr;
void pit_ms_init(uint32_t ms, std::function<void()> callback)
{
    // 创建一个定时器，周期为 10MS
    g_pit_timer = new Pit_timer(std::chrono::milliseconds(ms), callback);
}

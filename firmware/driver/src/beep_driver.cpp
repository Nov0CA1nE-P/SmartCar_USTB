#include "beep_driver.h"

#include <chrono>
#include <cstdio>
#include <mutex>
#include <thread>

#include "gpio.h"

static std::mutex g_beep_mutex;
static Gpio g_beep_gpio{-1, -1, ""};
static int g_beep_ready = 0;
static int g_beep_pin = -1;

static void SleepInterruptible(int ms, const std::atomic<bool> *cancel_flag)
{
    int remaining = ms;
    while (remaining > 0) {
        if (cancel_flag != nullptr && cancel_flag->load()) return;
        const int slice = remaining > 20 ? 20 : remaining;
        std::this_thread::sleep_for(std::chrono::milliseconds(slice));
        remaining -= slice;
    }
}

int Beep_Init(int gpio_pin)
{
    const std::lock_guard<std::mutex> lock(g_beep_mutex);
    if (g_beep_ready) {
        Gpio_SetValue(&g_beep_gpio, 0);
        Gpio_Close(&g_beep_gpio);
        g_beep_ready = 0;
        g_beep_pin = -1;
    }
    if (gpio_pin < 0) return -1;
    if (Gpio_Init(&g_beep_gpio, gpio_pin) != 0) {
        return -1;
    }
    if (Gpio_SetDirection(&g_beep_gpio, "out") != 0 || Gpio_SetValue(&g_beep_gpio, 0) != 0) {
        Gpio_Close(&g_beep_gpio);
        return -1;
    }
    g_beep_ready = 1;
    g_beep_pin = gpio_pin;
    return 0;
}

int Beep_IsReady(void)
{
    const std::lock_guard<std::mutex> lock(g_beep_mutex);
    return g_beep_ready;
}

int Beep_GetPin(void)
{
    const std::lock_guard<std::mutex> lock(g_beep_mutex);
    return g_beep_pin;
}

int Beep_SetState(int on)
{
    const std::lock_guard<std::mutex> lock(g_beep_mutex);
    if (!g_beep_ready) return -1;
    return Gpio_SetValue(&g_beep_gpio, on ? 1 : 0);
}

void Beep_Pattern(int count, int on_ms, int off_ms, const std::atomic<bool> *cancel_flag)
{
    if (count <= 0) return;
    if (count > 5) count = 5;
    if (on_ms < 20) on_ms = 20;
    if (on_ms > 1000) on_ms = 1000;
    if (off_ms < 20) off_ms = 20;
    if (off_ms > 1000) off_ms = 1000;

    if (!Beep_IsReady()) {
        printf("[Beep] GPIO not ready (pin=%d); simulated pattern count=%d\n", Beep_GetPin(), count);
        fflush(stdout);
        return;
    }

    for (int i = 0; i < count; ++i) {
        if (cancel_flag != nullptr && cancel_flag->load()) break;
        Beep_SetState(1);
        SleepInterruptible(on_ms, cancel_flag);
        Beep_SetState(0);
        if (i + 1 < count) {
            SleepInterruptible(off_ms, cancel_flag);
        }
    }
    Beep_SetState(0);
}

void Beep_Close(void)
{
    const std::lock_guard<std::mutex> lock(g_beep_mutex);
    if (!g_beep_ready) return;
    Gpio_SetValue(&g_beep_gpio, 0);
    Gpio_Close(&g_beep_gpio);
    g_beep_ready = 0;
    g_beep_pin = -1;
}

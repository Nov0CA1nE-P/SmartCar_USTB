#ifndef DRIVER_BEEP_DRIVER_H
#define DRIVER_BEEP_DRIVER_H

#include <atomic>

int Beep_Init(int gpio_pin);
int Beep_IsReady(void);
int Beep_GetPin(void);
int Beep_SetState(int on);
void Beep_Pattern(int count, int on_ms, int off_ms, const std::atomic<bool> *cancel_flag = nullptr);
void Beep_Close(void);

#endif /* DRIVER_BEEP_DRIVER_H */

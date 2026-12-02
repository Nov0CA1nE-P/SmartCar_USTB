#ifndef DRIVER_ENCODER_DRIVER_H
#define DRIVER_ENCODER_DRIVER_H

#include "encoder.h"

constexpr int ENCODER_LEFT_DIR_SIGN_DEFAULT = -1;
constexpr int ENCODER_RIGHT_DIR_SIGN_DEFAULT = 1;

struct EncoderChannelSnapshot {
    int ready;
    EncoderRawSample raw;
    float speed_f;
};

struct EncoderDriverSnapshot {
    EncoderChannelSnapshot left;
    EncoderChannelSnapshot right;
};

/** Initialization is only called before the control and command threads start. */
int Encoder_DriverInit(void);
int Encoder_DriverIsReady(void);
/** Sampling, direction changes and getters belong to the 5ms control thread. */
int Encoder_SetDirectionSigns(int left_sign, int right_sign);
void Encoder_Update(void);
EncoderDriverSnapshot Encoder_GetSnapshot(void);
float Encoder_GetLeftSpeedF(void);
float Encoder_GetRightSpeedF(void);
int Encoder_GetLeftSpeed(void);
int Encoder_GetRightSpeed(void);

#endif /* DRIVER_ENCODER_DRIVER_H */

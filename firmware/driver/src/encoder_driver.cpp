#include "encoder_driver.h"

#include "board_config.h"

struct EncoderChannel {
    Encoder device;
    int ready;
    int dir_sign;
    float scale;
};

static EncoderChannel g_left{{}, 0, ENCODER_LEFT_DIR_SIGN_DEFAULT, 2.0f};
static EncoderChannel g_right{{}, 0, ENCODER_RIGHT_DIR_SIGN_DEFAULT, 2.0f};
static EncoderDriverSnapshot g_snapshot{{0, {0, 0, 0, -1, 0}, 0.0f},
                                        {0, {0, 0, 0, -1, 0}, 0.0f}};

int Encoder_DriverInit(void)
{
    if (Encoder_DriverIsReady()) return 0;
    g_left.ready = Encoder_Init(&g_left.device, ENCODER_LEFT_PWM_PIN,
                                ENCODER_LEFT_DIR_GPIO_PIN) == 0;
    if (!g_left.ready) return -1;
    g_right.ready = Encoder_Init(&g_right.device, ENCODER_RIGHT_PWM_PIN,
                                 ENCODER_RIGHT_DIR_GPIO_PIN) == 0;
    if (!g_right.ready) {
        Encoder_Close(&g_left.device);
        g_left.ready = 0;
        return -1;
    }
    g_snapshot.left.ready = g_left.ready;
    g_snapshot.right.ready = g_right.ready;
    return 0;
}

int Encoder_DriverIsReady(void)
{
    return g_left.ready && g_right.ready;
}

int Encoder_SetDirectionSigns(int left_sign, int right_sign)
{
    if ((left_sign != 1 && left_sign != -1) || (right_sign != 1 && right_sign != -1)) return -1;
    g_left.dir_sign = left_sign;
    g_right.dir_sign = right_sign;
    return 0;
}

static EncoderChannelSnapshot SampleChannel(EncoderChannel &channel)
{
    EncoderChannelSnapshot sample{channel.ready, {0, 0, 0, -1, 0}, 0.0f};
    if (channel.ready && Encoder_ReadSample(&channel.device, &sample.raw) == 0 && sample.raw.full != 0) {
        sample.speed_f = static_cast<float>(Encoder_CalcSpeedFromSample(&sample.raw) *
                                            channel.dir_sign * channel.scale);
    }
    return sample;
}

void Encoder_Update(void)
{
    g_snapshot.left = SampleChannel(g_left);
    g_snapshot.right = SampleChannel(g_right);
}

EncoderDriverSnapshot Encoder_GetSnapshot(void) { return g_snapshot; }
float Encoder_GetLeftSpeedF(void) { return g_snapshot.left.speed_f; }
float Encoder_GetRightSpeedF(void) { return g_snapshot.right.speed_f; }
int Encoder_GetLeftSpeed(void) { return static_cast<int>(Encoder_GetLeftSpeedF()); }
int Encoder_GetRightSpeed(void) { return static_cast<int>(Encoder_GetRightSpeedF()); }

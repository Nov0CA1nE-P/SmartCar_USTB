#include "encoder_driver.h"

#include "board_config.h"
#include "control_timing.h"

#include <algorithm>

struct EncoderChannel {
    Encoder device;
    int ready;
    int dir_sign;
    float scale;
    uint32_t last_full = 0, last_low = 0;
    int has_prev_sample = 0;
    unsigned int unchanged_ticks = 0;
    float filtered_speed_f = 0.0f;
    int filter_initialized = 0;
    float distance = 0.0f;
};

static EncoderChannel g_left{{}, 0, ENCODER_LEFT_DIR_SIGN_DEFAULT, 2.0f};
static EncoderChannel g_right{{}, 0, ENCODER_RIGHT_DIR_SIGN_DEFAULT, 2.0f};
static constexpr EncoderChannelSnapshot empty_sample{0, {0, 0, 0, -1, 0}, 0, 0, 0, 0};
static EncoderDriverSnapshot g_snapshot{empty_sample, empty_sample};

int Encoder_DriverInit(void)
{
    Encoder_ResetDistance();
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

static void ResetFeedback(EncoderChannel &channel)
{
    channel.has_prev_sample = 0;
    channel.unchanged_ticks = 0;
    channel.filtered_speed_f = 0.0f;
    channel.filter_initialized = 0;
}

int Encoder_SetDirectionSigns(int left_sign, int right_sign)
{
    if ((left_sign != 1 && left_sign != -1) || (right_sign != 1 && right_sign != -1)) return -1;
    if (g_left.dir_sign != left_sign) ResetFeedback(g_left);
    if (g_right.dir_sign != right_sign) ResetFeedback(g_right);
    g_left.dir_sign = left_sign;
    g_right.dir_sign = right_sign;
    return 0;
}

static EncoderChannelSnapshot SampleChannel(EncoderChannel &channel, float dt_sec)
{
    auto sample = empty_sample;
    sample.ready = channel.ready;
    sample.distance = channel.distance;
    if (!channel.ready || Encoder_ReadSample(&channel.device, &sample.raw) != 0 || !sample.raw.valid) {
        ResetFeedback(channel);
        return sample;
    }
    if (sample.raw.full == 0) {
        channel.has_prev_sample = 0;
        channel.unchanged_ticks = ENCODER_STALL_TIMEOUT_TICKS;
    } else if (channel.has_prev_sample && sample.raw.full == channel.last_full && sample.raw.low == channel.last_low) {
        if (channel.unchanged_ticks < ENCODER_STALL_TIMEOUT_TICKS) ++channel.unchanged_ticks;
    } else {
        channel.last_full = sample.raw.full;
        channel.last_low = sample.raw.low;
        channel.has_prev_sample = 1;
        channel.unchanged_ticks = 0;
    }
    if (channel.unchanged_ticks >= ENCODER_STALL_TIMEOUT_TICKS) {
        sample.stalled = 1;
        channel.filtered_speed_f = 0.0f;
        channel.filter_initialized = 0;
        return sample;
    }
    const float speed = static_cast<float>(Encoder_CalcSpeedFromSample(&sample.raw) * channel.dir_sign * channel.scale);
    sample.raw_speed_f = std::clamp(speed, -ENCODER_MAX_ABS_SPEED, ENCODER_MAX_ABS_SPEED);
    sample.speed_f = ENCODER_SPEED_FILTER_ALPHA * sample.raw_speed_f;
    if (channel.filter_initialized) sample.speed_f += (1.0f - ENCODER_SPEED_FILTER_ALPHA) * channel.filtered_speed_f;
    channel.filtered_speed_f = sample.speed_f;
    channel.filter_initialized = 1;
    channel.distance += sample.raw_speed_f * dt_sec;
    sample.distance = channel.distance;
    return sample;
}

void Encoder_Update(void)
{
    Encoder_UpdateDt(kNominalControlDt);
}

void Encoder_UpdateDt(float dt_sec)
{
    const float dt = ClampControlDt(dt_sec);
    g_snapshot.left = SampleChannel(g_left, dt);
    g_snapshot.right = SampleChannel(g_right, dt);
}

EncoderDriverSnapshot Encoder_GetSnapshot(void) { return g_snapshot; }
void Encoder_ResetDistance(void)
{
    g_snapshot.left.distance = g_left.distance = 0.0f;
    g_snapshot.right.distance = g_right.distance = 0.0f;
}
float Encoder_GetLeftDistance(void) { return g_snapshot.left.distance; }
float Encoder_GetRightDistance(void) { return g_snapshot.right.distance; }
float Encoder_GetAvgDistance(void) { return 0.5f * (Encoder_GetLeftDistance() + Encoder_GetRightDistance()); }
float Encoder_GetLeftSpeedF(void) { return g_snapshot.left.speed_f; }
float Encoder_GetRightSpeedF(void) { return g_snapshot.right.speed_f; }
int Encoder_GetLeftSpeed(void) { return static_cast<int>(Encoder_GetLeftSpeedF()); }
int Encoder_GetRightSpeed(void) { return static_cast<int>(Encoder_GetRightSpeedF()); }

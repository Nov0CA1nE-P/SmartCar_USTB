#include "encoder.h"

#include <cmath>
#include <sys/mman.h>

#include "board_config.h"
#include "register.h"

int Encoder_Init(Encoder *encoder, int pwm_num, int gpio_num)
{
    if (encoder == nullptr) return -1;
    *encoder = {};
    encoder->base_addr = PWM_BASE_ADDR + static_cast<uint32_t>(pwm_num) * PWM_OFFSET;
    encoder->direction_gpio.fd = -1;
    if (Gpio_Init(&encoder->direction_gpio, gpio_num) != 0 ||
        Gpio_SetDirection(&encoder->direction_gpio, "in") != 0) {
        Gpio_Close(&encoder->direction_gpio);
        return -1;
    }

    const uint32_t page = encoder->base_addr & ~(PAGE_SIZE - 1u);
    const uint32_t offset = encoder->base_addr - page;
    if (offset > PAGE_SIZE - CONTROL_REG_OFFSET - sizeof(uint32_t)) {
        Gpio_Close(&encoder->direction_gpio);
        return -1;
    }
    encoder->mapping = map_register(page, PAGE_SIZE);
    if (encoder->mapping == nullptr) {
        Gpio_Close(&encoder->direction_gpio);
        return -1;
    }
    auto *base = static_cast<unsigned char *>(encoder->mapping) + offset;
    encoder->control_buffer = base + CONTROL_REG_OFFSET;
    encoder->low_buffer = base + LOW_BUFFER_OFFSET;
    encoder->full_buffer = base + FULL_BUFFER_OFFSET;
    REG_WRITE(encoder->control_buffer, CNTR_ENABLE_BIT | MEASURE_PULSE_BIT | INT_ENABLE_BIT);
    encoder->ready = 1;
    return 0;
}

void Encoder_Close(Encoder *encoder)
{
    if (encoder == nullptr) return;
    if (encoder->ready && encoder->control_buffer != nullptr) {
        REG_WRITE(encoder->control_buffer, 0u);
    }
    if (encoder->mapping != nullptr) munmap(encoder->mapping, PAGE_SIZE);
    Gpio_Close(&encoder->direction_gpio);
    *encoder = {};
    encoder->direction_gpio.fd = -1;
}

void Encoder_Reset(Encoder *encoder)
{
    if (encoder == nullptr || !encoder->ready || encoder->control_buffer == nullptr) return;
    REG_WRITE(encoder->control_buffer, REG_READ(encoder->control_buffer) | COUNTER_RESET_BIT);
}

int Encoder_ReadSample(Encoder *encoder, EncoderRawSample *sample)
{
    if (sample == nullptr) return -1;
    *sample = {};
    sample->dir_raw = -1;
    if (encoder == nullptr || !encoder->ready || encoder->full_buffer == nullptr ||
        encoder->low_buffer == nullptr || encoder->control_buffer == nullptr) return -1;

    sample->full = REG_READ(encoder->full_buffer);
    sample->low = REG_READ(encoder->low_buffer);
    sample->ctrl = REG_READ(encoder->control_buffer);
    sample->dir_raw = Gpio_ReadValueChecked(&encoder->direction_gpio);
    sample->valid = sample->dir_raw == 0 || sample->dir_raw == 1;
    return sample->valid ? 0 : -1;
}

double Encoder_CalcSpeedFromSample(const EncoderRawSample *sample)
{
    if (sample == nullptr || !sample->valid || sample->full == 0 ||
        (sample->dir_raw != 0 && sample->dir_raw != 1) || ENCODER_PPR <= 0) return 0.0;
    const double direction = sample->dir_raw == 1 ? 1.0 : -1.0;
    const double speed = 100000000.0 / static_cast<double>(sample->full) / ENCODER_PPR * direction;
    return std::isfinite(speed) ? speed : 0.0;
}

double Encoder_UpdatePulse(Encoder *encoder)
{
    EncoderRawSample sample;
    Encoder_ReadSample(encoder, &sample);
    return Encoder_CalcSpeedFromSample(&sample);
}

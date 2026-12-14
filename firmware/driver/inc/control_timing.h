#ifndef DRIVER_CONTROL_TIMING_H
#define DRIVER_CONTROL_TIMING_H

#include <algorithm>
#include <cmath>

#include "board_config.h"

constexpr float kNominalControlDt = CONTROL_PERIOD_MS / 1000.0f;

inline float ClampControlDt(float dt_sec)
{
    return std::isfinite(dt_sec) && dt_sec > 0.0f
        ? std::clamp(dt_sec, 0.001f, 0.050f) : kNominalControlDt;
}

#endif

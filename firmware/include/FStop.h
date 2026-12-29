#pragma once
/**
 * @file FStop.h
 * @brief F-stop arithmetic (spec 4.2): T = T_base * 2^(offset in EV).
 *
 * All step sizes are integer multiples of 1/12 EV, so the offset is rounded to the 1/12 grid after
 * every change: no floating-point drift, "0.00 EV" is exactly reachable.
 */

#include <math.h>
#include <stdint.h>

#include "config.h"
#include "types.h"

/// Step size in EV.
inline float fstopStepValue(FStopStep step) {
    switch (step) {
        case STEP_1_1:  return 1.0f;
        case STEP_1_2:  return 0.5f;
        case STEP_1_3:  return 1.0f / 3.0f;
        case STEP_1_6:  return 1.0f / 6.0f;
        case STEP_1_12: return 1.0f / 12.0f;
        default:        return 1.0f / 6.0f;
    }
}

/// Display label of the step size ("1/1", "1/3", "1/6", "1/12", ...).
inline const char *fstopStepLabel(FStopStep step) {
    switch (step) {
        case STEP_1_1:  return "1/1";
        case STEP_1_2:  return "1/2";
        case STEP_1_3:  return "1/3";
        case STEP_1_6:  return "1/6";
        case STEP_1_12: return "1/12";
        default:        return "?";
    }
}

/// Next step size in the cycle 1/6 -> 1/3 -> 1/1 -> 1/6. 1/12 is only the rounding grid and
/// is skipped (anything else starts at 1/6).
inline FStopStep fstopNextStep(FStopStep step) {
    switch (step) {
        case STEP_1_6:  return STEP_1_3;
        case STEP_1_3:  return STEP_1_1;
        default:        return STEP_1_6;
    }
}

/// Shift offset by 'steps' detents of the step size, round to 1/12 EV and clamp.
inline float fstopAdvance(float offsetEv, FStopStep step, int32_t steps) {
    float v = offsetEv + static_cast<float>(steps) * fstopStepValue(step);
    v = roundf(v * 12.0f) / 12.0f;
    if (v >  cfg::FSTOP_OFFSET_LIMIT_EV) v =  cfg::FSTOP_OFFSET_LIMIT_EV;
    if (v < -cfg::FSTOP_OFFSET_LIMIT_EV) v = -cfg::FSTOP_OFFSET_LIMIT_EV;
    return v + 0.0f;  // -0.0f -> +0.0f
}

/// Effective exposure time in ms: baseTimeMs * 2^fstopOffset, clamped to MIN/MAX_EXPOSURE_MS.
inline uint32_t effectiveTimeMs(const ExposureParams &params) {
    float timeMs = static_cast<float>(params.baseTimeMs) * exp2f(params.fstopOffset);
    if (timeMs < static_cast<float>(cfg::MIN_EXPOSURE_MS)) timeMs = static_cast<float>(cfg::MIN_EXPOSURE_MS);
    if (timeMs > static_cast<float>(cfg::MAX_EXPOSURE_MS)) timeMs = static_cast<float>(cfg::MAX_EXPOSURE_MS);
    return static_cast<uint32_t>(timeMs + 0.5f);
}

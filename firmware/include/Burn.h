#pragma once

#include <math.h>
#include <stdint.h>

#include "CalibrationMath.h"
#include "config.h"

enum class BurnPromptAction : uint8_t { WAIT, CONFIRM, CANCEL, TIMEOUT };

inline uint32_t burnPromptRemainingMs(uint32_t sinceMs, uint32_t nowMs) {
    const uint32_t elapsed = nowMs - sinceMs;
    return elapsed < cfg::BURN_PROMPT_TIMEOUT_MS ? cfg::BURN_PROMPT_TIMEOUT_MS - elapsed : 0;
}

inline BurnPromptAction burnPromptAction(uint32_t remainingMs, uint16_t pressedButtons, uint16_t okMask) {
    if (remainingMs == 0) {
        return BurnPromptAction::TIMEOUT;
    }
    if (pressedButtons & static_cast<uint16_t>(~okMask)) {
        return BurnPromptAction::CANCEL;
    }
    return pressedButtons & okMask ? BurnPromptAction::CONFIRM : BurnPromptAction::WAIT;
}

inline float burnAdditionalTimeMs(uint32_t mainTimeMs, float additionalEv, const PaperProfile &profile,
                                  GradeIndex mainGrade, GradeIndex burnGrade) {
    const float gradeTimeRatio =
        exp2f(calibration::log2DoseConstant(profile, burnGrade) -
              calibration::log2DoseConstant(profile, mainGrade));
    return static_cast<float>(mainTimeMs) * gradeTimeRatio * (exp2f(additionalEv) - 1.0f);
}

inline bool burnDurationValid(float durationMs) {
    return isfinite(durationMs) && durationMs >= static_cast<float>(cfg::MIN_EXPOSURE_MS) &&
           durationMs <= static_cast<float>(cfg::MAX_EXPOSURE_MS);
}

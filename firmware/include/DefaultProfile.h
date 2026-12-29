#pragma once
/**
 * @file DefaultProfile.h
 * @brief Built-in default paper profile (fallback when no valid NVS profile exists).
 */

#include "types.h"

/// Default profile per spec 4.3 (guideline PWM values). rangeEv/speedFactor are placeholders
/// until paper calibration. speedFactor is a time multiplier (1.0 = reference grade).
/// The PWM table also serves as the linearization basis for calibration synthesis.
inline const PaperProfile kDefaultProfile = {
    "ILFORD MG IV RC",
    {
        {255,   0, 6.0f, 1.0f},  // 00
        {255,  35, 5.6f, 1.0f},  // 0.0
        {255,  65, 5.2f, 1.0f},  // 0.5
        {255, 100, 4.8f, 1.0f},  // 1.0
        {230, 140, 4.4f, 1.0f},  // 1.5
        {200, 180, 4.0f, 1.0f},  // 2.0
        {160, 215, 3.7f, 1.0f},  // 2.5
        {120, 240, 3.4f, 1.0f},  // 3.0
        { 80, 255, 3.1f, 1.0f},  // 3.5
        { 45, 255, 2.9f, 1.0f},  // 4.0
        { 20, 255, 2.7f, 1.0f},  // 4.5
        {  0, 255, 2.5f, 1.0f},  // 5.0
    },
};

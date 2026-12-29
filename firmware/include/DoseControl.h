#pragma once

#include <stdint.h>

#include "config.h"
#include "types.h"

namespace dose {

constexpr uint16_t REFERENCE_FORMAT_VERSION = 1;
constexpr uint32_t US_PER_MS = 1000;
constexpr uint32_t US_PER_SECOND = 1000000;
static_assert(cfg::AS7341_INTEGRATION_US == 50040, "AS7341-Integrationszeit (ATIME/ASTEP) geaendert");
/// Reference measurement timeout: twice the pure integration time of all cycles.
constexpr uint32_t REFERENCE_TIMEOUT_MS =
    static_cast<uint32_t>(cfg::DOSE_REF_CYCLES) * cfg::AS7341_INTEGRATION_US * 2U / US_PER_MS;

/// Count rate per second of light from the sum of fixed integration cycles (dead time drops out).
inline uint32_t countsPerSecondFromCycles(uint32_t counts, uint16_t cycles) {
    if (cycles == 0) {
        return 0;
    }
    const uint64_t denominator = static_cast<uint64_t>(cycles) * cfg::AS7341_INTEGRATION_US;
    const uint64_t value = (static_cast<uint64_t>(counts) * US_PER_SECOND + denominator / 2) / denominator;
    return value > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(value);
}

/// Wall-time dose: cycle count * elapsed light time [ms] (rate extrapolated over dead time).
inline uint64_t countMsForInterval(uint16_t counts, uint32_t intervalMs) {
    return static_cast<uint64_t>(counts) * intervalMs;
}

/// Convert wall-time dose [count*ms] to counts per integration-cycle equivalent.
inline uint32_t countsFromCountMs(uint64_t countMs) {
    const uint64_t value = (countMs * US_PER_MS + cfg::AS7341_INTEGRATION_US / 2) / cfg::AS7341_INTEGRATION_US;
    return value > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(value);
}
constexpr uint32_t MAX_REFERENCE_COUNTS_PER_SECOND = 1310700;
constexpr uint32_t MIN_CLOSED_LOOP_EXPOSURE_MS = 500;
constexpr uint16_t CORRECTION_MIN_PERCENT = 80;
constexpr uint16_t CORRECTION_MAX_PERCENT = 120;
constexpr uint16_t COUNTS_PER_PWM_FULL_SCALE = 255;
constexpr uint32_t MS_PER_SECOND = 1000;

inline bool validReference(const DoseReference &reference) {
    return reference.formatVersion == REFERENCE_FORMAT_VERSION &&
           reference.greenCountsPerSecond > 0 &&
           reference.greenCountsPerSecond <= MAX_REFERENCE_COUNTS_PER_SECOND &&
           reference.blueCountsPerSecond > 0 &&
           reference.blueCountsPerSecond <= MAX_REFERENCE_COUNTS_PER_SECOND;
}

inline bool supportedExposure(uint32_t targetMs) {
    return targetMs >= MIN_CLOSED_LOOP_EXPOSURE_MS;
}

inline bool targetCounts(const DoseReference &reference, uint8_t pwmGreen, uint8_t pwmBlue,
                         uint32_t targetMs, uint64_t &out) {
    if (!validReference(reference) || (pwmGreen == 0 && pwmBlue == 0) || targetMs == 0) {
        return false;
    }

    const uint64_t rateTimesPwm =
        static_cast<uint64_t>(reference.greenCountsPerSecond) * pwmGreen +
        static_cast<uint64_t>(reference.blueCountsPerSecond) * pwmBlue;
    const uint64_t denominator = static_cast<uint64_t>(COUNTS_PER_PWM_FULL_SCALE) * MS_PER_SECOND;
    const uint64_t numerator = rateTimesPwm * targetMs;
    out = (numerator + denominator - 1) / denominator;
    return out > 0;
}

/// Compare target counts (counts per second of light * time) with the wall-time dose.
/// Readings already include PWM; only channels of active LEDs count (no crosstalk).
inline bool doseReached(uint64_t greenCountMs, uint64_t blueCountMs, uint8_t pwmGreen, uint8_t pwmBlue,
                        uint64_t targetCounts) {
    const uint64_t measured = (pwmGreen != 0 ? greenCountMs : 0) + (pwmBlue != 0 ? blueCountMs : 0);
    return measured * US_PER_MS >= targetCounts * cfg::AS7341_INTEGRATION_US;
}

inline bool correctionWithinLimits(uint32_t elapsedMs, uint32_t targetMs) {
    if (targetMs == 0) {
        return false;
    }
    const uint64_t scaledElapsed = static_cast<uint64_t>(elapsedMs) * 100;
    const uint64_t scaledTarget = static_cast<uint64_t>(targetMs);
    return scaledElapsed >= scaledTarget * CORRECTION_MIN_PERCENT &&
           scaledElapsed <= scaledTarget * CORRECTION_MAX_PERCENT;
}

}  // namespace dose

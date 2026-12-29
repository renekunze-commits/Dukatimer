#pragma once

#include <math.h>
#include <stdint.h>

#include "config.h"
#include "types.h"

namespace calibration {

constexpr float CALIBRATED_REFERENCE_ZONE = 8.0f;
constexpr float SECONDS_PER_MILLISECOND    = 0.001f;
constexpr float LOG2_TIME_LIMIT            = 20.0f;

inline float rangeFromSteps(uint8_t stepWhite, uint8_t stepBlack) {
    return (static_cast<int>(stepWhite) - static_cast<int>(stepBlack)) * cfg::CAL_STOUFFER_STEP_EV;
}

inline float speedRatioFromSteps(uint8_t stepWhiteG, uint8_t stepWhiteB) {
    const float deltaS = static_cast<float>(static_cast<int>(stepWhiteB) - static_cast<int>(stepWhiteG));
    return exp2f(deltaS * cfg::CAL_STOUFFER_STEP_EV);
}

/// Combined blank-field EV with the same weighting as Densitometer::combineEv() (ev = log2(lux)),
/// so that EV0,eff - EV_meas for a neutral negative is exactly its density.
inline float combinedEmptyEv(float ev0Green, float ev0Blue) {
    return log2f(cfg::MEAS_WEIGHT_GREEN * exp2f(ev0Green) + cfg::MEAS_WEIGHT_BLUE * exp2f(ev0Blue));
}

/// Zone VIII constants of the pure channels (PWM 255), relative to EV0,eff:
///  log2K_G/B = log2(T_cal) + EV0,eff - 0.5 * (S_white,G/B - 1)
inline bool absoluteDoseConstants(const CalibrationRawData &raw, float &log2KGreen, float &log2KBlue) {
    if (!raw.valid || !isfinite(raw.ev0Green) || !isfinite(raw.ev0Blue) || !isfinite(raw.calTimeSec) ||
        raw.calTimeSec <= 0.0f || raw.stepWhiteG < cfg::CAL_STEP_MIN ||
        raw.stepWhiteG > cfg::CAL_STEP_MAX || raw.stepWhiteB < cfg::CAL_STEP_MIN ||
        raw.stepWhiteB > cfg::CAL_STEP_MAX) {
        return false;
    }

    const float log2Time = log2f(raw.calTimeSec);
    const float ev0Effective = combinedEmptyEv(raw.ev0Green, raw.ev0Blue);
    log2KGreen = log2Time + ev0Effective -
                 cfg::CAL_STOUFFER_STEP_EV * static_cast<float>(raw.stepWhiteG - 1);
    log2KBlue = log2Time + ev0Effective -
                cfg::CAL_STOUFFER_STEP_EV * static_cast<float>(raw.stepWhiteB - 1);
    return isfinite(log2KGreen) && isfinite(log2KBlue);
}

inline float blueWeight(const PaperProfile &profile, GradeIndex grade) {
    if (grade >= NUM_GRADES) {
        return 0.0f;
    }
    const PaperProfile::GradeSetting &setting = profile.grades[grade];
    const float greenPower = static_cast<float>(setting.pwmGreen);
    const float bluePower = static_cast<float>(setting.pwmBlue) * profile.speedRatio;
    const float totalPower = greenPower + bluePower;
    return totalPower > 0.0f ? bluePower / totalPower : 0.0f;
}

/// Paper-effective power of a grade relative to the pure green calibration strip:
///  P_rel = (PWM_G + PWM_B * SR) / 255
inline float relativeActinicPower(const PaperProfile &profile, GradeIndex grade) {
    if (grade >= NUM_GRADES) {
        return 0.0f;
    }
    const PaperProfile::GradeSetting &setting = profile.grades[grade];
    return (static_cast<float>(setting.pwmGreen) + static_cast<float>(setting.pwmBlue) * profile.speedRatio) /
           255.0f;
}

inline float log2DoseConstant(const PaperProfile &profile, GradeIndex grade) {
    if (profile.doseCalibrationValid) {
        // Green and blue are lit simultaneously: add powers instead of averaging log2K.
        // Grade 5.0 yields exactly the blue constant because log2(SR) = log2K_G - log2K_B.
        const float power = relativeActinicPower(profile, grade);
        return power > 0.0f ? profile.log2KGreen - log2f(power) : profile.log2KGreen;
    }

    const GradeIndex safeGrade = grade < NUM_GRADES ? grade : cfg::DEFAULT_GRADE;
    const float gradeSpeed = profile.grades[safeGrade].speedFactor > 0.0f
                                 ? profile.grades[safeGrade].speedFactor
                                 : 1.0f;
    const float referenceSpeed = profile.grades[cfg::DEFAULT_GRADE].speedFactor > 0.0f
                                     ? profile.grades[cfg::DEFAULT_GRADE].speedFactor
                                     : 1.0f;
    const float speedFactor = gradeSpeed / referenceSpeed;
    return log2f(cfg::DENSITO_T_REF_MS * SECONDS_PER_MILLISECOND) + cfg::DENSITO_EV_REF +
           log2f(speedFactor);
}

inline float referenceZone(const PaperProfile &profile) {
    return profile.doseCalibrationValid ? CALIBRATED_REFERENCE_ZONE : cfg::ZONE_REFERENCE;
}

inline float anchorTimeMs(const PaperProfile &profile, GradeIndex grade, float measuredEv, float targetZone,
                          float zonesPerEv) {
    const float zoneOffsetEv = (referenceZone(profile) - targetZone) / zonesPerEv;
    const float log2TimeSec = log2DoseConstant(profile, grade) - measuredEv + zoneOffsetEv;
    const float boundedLog2TimeSec = fmaxf(-LOG2_TIME_LIMIT, fminf(LOG2_TIME_LIMIT, log2TimeSec));
    return exp2f(boundedLog2TimeSec) / SECONDS_PER_MILLISECOND;
}

inline float zoneAtExposure(const PaperProfile &profile, GradeIndex grade, float measuredEv, float exposureMs,
                            float zonesPerEv) {
    const float log2TimeSec = log2f(fmaxf(exposureMs, 1.0f) * SECONDS_PER_MILLISECOND);
    const float doseEv = log2TimeSec + measuredEv - log2DoseConstant(profile, grade);
    return referenceZone(profile) - zonesPerEv * doseEv;
}

}  // namespace calibration

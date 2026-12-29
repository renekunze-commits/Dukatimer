#include <unity.h>

#include "CalibrationMath.h"
#include "DefaultProfile.h"

void setUp() {}
void tearDown() {}

void test_calibration_example_and_speed_ratio() {
    const CalibrationRawData raw{8.0f, 7.0f, 16.0f, 16, 6, 13, 8, true};
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 5.0f, calibration::rangeFromSteps(raw.stepWhiteG, raw.stepBlackG));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 2.5f, calibration::rangeFromSteps(raw.stepWhiteB, raw.stepBlackB));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.353553f,
                             calibration::speedRatioFromSteps(raw.stepWhiteG, raw.stepWhiteB));
}

void test_absolute_dose_constants() {
    const CalibrationRawData raw{8.0f, 7.0f, 16.0f, 16, 6, 13, 8, true};
    float log2KGreen = 0.0f;
    float log2KBlue = 0.0f;
    // EV0,eff = log2(0.5*256 + 0.5*128) = log2(192)
    const float ev0Effective = log2f(192.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, ev0Effective, calibration::combinedEmptyEv(raw.ev0Green, raw.ev0Blue));
    TEST_ASSERT_TRUE(calibration::absoluteDoseConstants(raw, log2KGreen, log2KBlue));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 4.0f + ev0Effective - 7.5f, log2KGreen);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 4.0f + ev0Effective - 6.0f, log2KBlue);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, log2f(calibration::speedRatioFromSteps(raw.stepWhiteG, raw.stepWhiteB)),
                             log2KGreen - log2KBlue);
}

void test_white_threshold_round_trip_to_zone_eight_at_calibration_time() {
    const CalibrationRawData raw{8.0f, 7.0f, 16.0f, 16, 6, 13, 8, true};
    PaperProfile profile = kDefaultProfile;
    TEST_ASSERT_TRUE(calibration::absoluteDoseConstants(raw, profile.log2KGreen, profile.log2KBlue));
    profile.speedRatio = calibration::speedRatioFromSteps(raw.stepWhiteG, raw.stepWhiteB);
    profile.doseCalibrationValid = 1;
    profile.grades[GRADE_00].rangeEv = calibration::rangeFromSteps(raw.stepWhiteG, raw.stepBlackG);

    // Metering mode returns the combined EV through the white-threshold step
    const float measuredWhiteEv = calibration::combinedEmptyEv(raw.ev0Green, raw.ev0Blue) -
                                  cfg::CAL_STOUFFER_STEP_EV * (raw.stepWhiteG - 1);
    const float zonesPerEv = cfg::DENSITO_ZONE_SPAN_REF / profile.grades[GRADE_00].rangeEv;
    const float timeMs = calibration::anchorTimeMs(profile, GRADE_00, measuredWhiteEv,
                                                    calibration::CALIBRATED_REFERENCE_ZONE, zonesPerEv);
    TEST_ASSERT_FLOAT_WITHIN(1.0f, raw.calTimeSec * 1000.0f, timeMs);
    TEST_ASSERT_FLOAT_WITHIN(0.001f,
                             calibration::CALIBRATED_REFERENCE_ZONE,
                             calibration::zoneAtExposure(profile, GRADE_00, measuredWhiteEv, timeMs, zonesPerEv));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 7.0f, cfg::DENSITO_ZONE_SPAN_REF);
    const float blackTimeMs = timeMs * exp2f(profile.grades[GRADE_00].rangeEv);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f,
                             calibration::zoneAtExposure(profile, GRADE_00, measuredWhiteEv, blackTimeMs,
                                                         zonesPerEv));
}

void test_mixed_grade_adds_channel_power() {
    const CalibrationRawData raw{8.0f, 7.0f, 16.0f, 16, 6, 13, 8, true};
    PaperProfile profile = kDefaultProfile;
    TEST_ASSERT_TRUE(calibration::absoluteDoseConstants(raw, profile.log2KGreen, profile.log2KBlue));
    profile.speedRatio = calibration::speedRatioFromSteps(raw.stepWhiteG, raw.stepWhiteB);
    profile.doseCalibrationValid = 1;

    TEST_ASSERT_FLOAT_WITHIN(0.001f, profile.log2KGreen, calibration::log2DoseConstant(profile, GRADE_00));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, profile.log2KBlue, calibration::log2DoseConstant(profile, GRADE_5_0));
    const float power = (200.0f + 180.0f * profile.speedRatio) / 255.0f;
    TEST_ASSERT_FLOAT_WITHIN(0.001f, profile.log2KGreen - log2f(power),
                             calibration::log2DoseConstant(profile, GRADE_2_0));
}

// Physical model: neutral negative, paper response proportional to PWM, Zone VIII = dose 1.
void test_all_grades_hit_zone_eight_dose_through_neutral_negative() {
    const float srs[] = {0.35f, 1.0f, 2.0f};
    for (float srTarget : srs) {
        const uint8_t stepWhiteG = 14;
        const uint8_t stepWhiteB = static_cast<uint8_t>(lroundf(stepWhiteG + 2.0f * log2f(srTarget)));
        const CalibrationRawData raw{9.0f, 6.5f, 12.0f, stepWhiteG, 6, stepWhiteB, 5, true};
        PaperProfile profile = kDefaultProfile;
        TEST_ASSERT_TRUE(calibration::absoluteDoseConstants(raw, profile.log2KGreen, profile.log2KBlue));
        profile.speedRatio = calibration::speedRatioFromSteps(raw.stepWhiteG, raw.stepWhiteB);
        profile.doseCalibrationValid = 1;

        const float greenPower = 1.0f / (raw.calTimeSec *
                                         exp2f(-cfg::CAL_STOUFFER_STEP_EV * (raw.stepWhiteG - 1)));
        const float bluePower = 1.0f / (raw.calTimeSec *
                                        exp2f(-cfg::CAL_STOUFFER_STEP_EV * (raw.stepWhiteB - 1)));
        const float density = 3.0f;
        const float measuredEv = calibration::combinedEmptyEv(raw.ev0Green - density, raw.ev0Blue - density);

        for (uint8_t g = 0; g < NUM_GRADES; ++g) {
            const GradeIndex grade = static_cast<GradeIndex>(g);
            const float wG = profile.grades[g].pwmGreen / 255.0f;
            const float wB = profile.grades[g].pwmBlue / 255.0f;
            const float expectedMs = 1000.0f / (exp2f(-density) * (wG * greenPower + wB * bluePower));
            const float timeMs = calibration::anchorTimeMs(profile, grade, measuredEv,
                                                            calibration::CALIBRATED_REFERENCE_ZONE, 1.0f);
            TEST_ASSERT_FLOAT_WITHIN(expectedMs * 0.001f, expectedMs, timeMs);
        }
    }
}

void test_default_profile_keeps_legacy_reference() {
    const float timeMs = calibration::anchorTimeMs(kDefaultProfile, cfg::DEFAULT_GRADE, cfg::DENSITO_EV_REF,
                                                    cfg::ZONE_REFERENCE, 1.0f);
    TEST_ASSERT_FLOAT_WITHIN(1.0f, cfg::DENSITO_T_REF_MS, timeMs);
}

int main(int argc, char **argv) {
    UNITY_BEGIN();
    RUN_TEST(test_calibration_example_and_speed_ratio);
    RUN_TEST(test_absolute_dose_constants);
    RUN_TEST(test_white_threshold_round_trip_to_zone_eight_at_calibration_time);
    RUN_TEST(test_mixed_grade_adds_channel_power);
    RUN_TEST(test_all_grades_hit_zone_eight_dose_through_neutral_negative);
    RUN_TEST(test_default_profile_keeps_legacy_reference);
    return UNITY_END();
}

#include <unity.h>

#include "Burn.h"
#include "DefaultProfile.h"
#include "FStop.h"

void setUp() {}
void tearDown() {}

void test_two_thirds_ev_is_additional_not_total_time() {
    TEST_ASSERT_FLOAT_WITHIN(0.1f, 5874.0105f,
                             burnAdditionalTimeMs(10000, 2.0f / 3.0f, kDefaultProfile,
                                                  GRADE_2_0, GRADE_2_0));
    TEST_ASSERT_FLOAT_WITHIN(0.1f, 10000.0f,
                             burnAdditionalTimeMs(10000, 1.0f, kDefaultProfile, GRADE_2_0, GRADE_2_0));
    TEST_ASSERT_FLOAT_WITHIN(0.1f, 0.0f,
                             burnAdditionalTimeMs(10000, 0.0f, kDefaultProfile, GRADE_2_0, GRADE_1_0));
}

void test_additional_time_scales_for_main_and_burn_grade_actinic_power() {
    PaperProfile calibrated = kDefaultProfile;
    calibrated.doseCalibrationValid = 1;
    calibrated.log2KGreen = 4.0f;
    calibrated.log2KBlue = 3.0f;
    calibrated.speedRatio = 2.0f;
    const float mainPower = (200.0f + 180.0f * calibrated.speedRatio) / 255.0f;
    const float burnPower = (255.0f + 100.0f * calibrated.speedRatio) / 255.0f;
    const float calibratedExpected =
        10000.0f * (mainPower / burnPower) * (exp2f(2.0f / 3.0f) - 1.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.1f, calibratedExpected,
                             burnAdditionalTimeMs(10000, 2.0f / 3.0f, calibrated,
                                                  GRADE_2_0, GRADE_1_0));

    PaperProfile defaults = kDefaultProfile;
    defaults.grades[GRADE_2_0].speedFactor = 1.0f;
    defaults.grades[GRADE_1_0].speedFactor = 2.0f;
    TEST_ASSERT_FLOAT_WITHIN(0.1f, 11748.021f,
                             burnAdditionalTimeMs(10000, 2.0f / 3.0f, defaults,
                                                  GRADE_2_0, GRADE_1_0));
}

void test_prompt_exactly_thirty_seconds_and_millis_wrap() {
    TEST_ASSERT_EQUAL_UINT32(30000, burnPromptRemainingMs(100, 100));
    TEST_ASSERT_EQUAL_UINT32(1, burnPromptRemainingMs(100, 30099));
    TEST_ASSERT_EQUAL_UINT32(0, burnPromptRemainingMs(100, 30100));
    const uint32_t start = UINT32_MAX - 10000;
    TEST_ASSERT_EQUAL_UINT32(1, burnPromptRemainingMs(start, start + 29999u));
    TEST_ASSERT_EQUAL_UINT32(0, burnPromptRemainingMs(start, start + 30000u));
}

void test_only_ok_confirms_and_other_buttons_take_priority() {
    constexpr uint16_t ok = 1u << 2;
    TEST_ASSERT_TRUE(burnPromptAction(1, ok, ok) == BurnPromptAction::CONFIRM);
    TEST_ASSERT_TRUE(burnPromptAction(0, ok, ok) == BurnPromptAction::TIMEOUT);
    TEST_ASSERT_TRUE(burnPromptAction(30000, 0, ok) == BurnPromptAction::WAIT);
    for (uint8_t i = 0; i < 12; ++i) {
        const uint16_t button = static_cast<uint16_t>(1u << i);
        if (button != ok) {
            TEST_ASSERT_TRUE(burnPromptAction(30000, button, ok) == BurnPromptAction::CANCEL);
            TEST_ASSERT_TRUE(burnPromptAction(30000, button | ok, ok) == BurnPromptAction::CANCEL);
        }
    }
}

void test_burn_duration_limits_reject_without_clamping() {
    TEST_ASSERT_FALSE(burnDurationValid(0.0f));
    TEST_ASSERT_FALSE(burnDurationValid(99.0f));
    TEST_ASSERT_TRUE(burnDurationValid(100.0f));
    TEST_ASSERT_TRUE(burnDurationValid(99900.0f));
    TEST_ASSERT_FALSE(burnDurationValid(99901.0f));
    TEST_ASSERT_FALSE(burnDurationValid(NAN));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 2.0f / 3.0f,
                             fstopAdvance(cfg::BURN_DEFAULT_OFFSET_EV, STEP_1_6, 2));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_two_thirds_ev_is_additional_not_total_time);
    RUN_TEST(test_additional_time_scales_for_main_and_burn_grade_actinic_power);
    RUN_TEST(test_prompt_exactly_thirty_seconds_and_millis_wrap);
    RUN_TEST(test_only_ok_confirms_and_other_buttons_take_priority);
    RUN_TEST(test_burn_duration_limits_reject_without_clamping);
    return UNITY_END();
}

#include <unity.h>

#include "DoseControl.h"

void setUp() {}
void tearDown() {}

DoseReference validReference() {
    return {1000, 2000, dose::REFERENCE_FORMAT_VERSION};
}

void test_target_counts_for_pure_channels_and_mixed_pwm() {
    const DoseReference reference = validReference();
    uint64_t target = 0;

    TEST_ASSERT_TRUE(dose::targetCounts(reference, 255, 0, 10000, target));
    TEST_ASSERT_EQUAL_UINT64(10000, target);
    TEST_ASSERT_TRUE(dose::targetCounts(reference, 0, 255, 10000, target));
    TEST_ASSERT_EQUAL_UINT64(20000, target);
    TEST_ASSERT_TRUE(dose::targetCounts(reference, 100, 255, 2000, target));
    TEST_ASSERT_EQUAL_UINT64(4785, target);
}

void test_target_rounds_up_and_rejects_bad_inputs() {
    DoseReference reference = validReference();
    uint64_t target = 0;
    reference.greenCountsPerSecond = 1;
    reference.blueCountsPerSecond = 1;
    TEST_ASSERT_TRUE(dose::targetCounts(reference, 1, 0, 1, target));
    TEST_ASSERT_EQUAL_UINT64(1, target);
    TEST_ASSERT_FALSE(dose::targetCounts(reference, 0, 0, 1000, target));
    TEST_ASSERT_FALSE(dose::targetCounts(reference, 255, 0, 0, target));
    reference.blueCountsPerSecond = 0;
    TEST_ASSERT_FALSE(dose::targetCounts(reference, 255, 0, 1000, target));
    reference.blueCountsPerSecond = dose::MAX_REFERENCE_COUNTS_PER_SECOND + 1;
    TEST_ASSERT_FALSE(dose::targetCounts(reference, 255, 0, 1000, target));
}

void test_correction_window_and_minimum_duration() {
    TEST_ASSERT_TRUE(dose::correctionWithinLimits(800, 1000));
    TEST_ASSERT_TRUE(dose::correctionWithinLimits(1200, 1000));
    TEST_ASSERT_FALSE(dose::correctionWithinLimits(799, 1000));
    TEST_ASSERT_FALSE(dose::correctionWithinLimits(1201, 1000));
    TEST_ASSERT_FALSE(dose::correctionWithinLimits(0, 0));
    TEST_ASSERT_FALSE(dose::supportedExposure(499));
    TEST_ASSERT_TRUE(dose::supportedExposure(500));
}

void test_reference_rate_uses_fixed_integration_time() {
    TEST_ASSERT_EQUAL_UINT32(50040, cfg::AS7341_INTEGRATION_US);
    TEST_ASSERT_EQUAL_UINT32(200, dose::countsPerSecondFromCycles(200, 20));   // 199.84/s
    TEST_ASSERT_EQUAL_UINT32(19984, dose::countsPerSecondFromCycles(20000, 20));
    TEST_ASSERT_EQUAL_UINT32(0, dose::countsPerSecondFromCycles(200, 0));
    TEST_ASSERT_TRUE(dose::countsPerSecondFromCycles(UINT16_MAX * 20U, 20) <=
                     dose::MAX_REFERENCE_COUNTS_PER_SECOND);
}

void test_wall_time_dose_matches_reference_scale() {
    // 10 counts per cycle over 1000 ms of light = 199.84 cycle equivalents, however distributed
    const uint64_t evenly = dose::countMsForInterval(10, 500) + dose::countMsForInterval(10, 500);
    const uint64_t jittered = dose::countMsForInterval(10, 120) + dose::countMsForInterval(10, 880);
    TEST_ASSERT_EQUAL_UINT64(evenly, jittered);
    TEST_ASSERT_EQUAL_UINT32(200, dose::countsFromCountMs(evenly));

    uint64_t target = 0;
    const DoseReference reference{dose::countsPerSecondFromCycles(200, 20), 1, dose::REFERENCE_FORMAT_VERSION};
    TEST_ASSERT_TRUE(dose::targetCounts(reference, 255, 0, 1000, target));
    TEST_ASSERT_FALSE(dose::doseReached(dose::countMsForInterval(10, 1000), 0, 255, 0, target));
    TEST_ASSERT_TRUE(dose::doseReached(dose::countMsForInterval(10, 1001), 0, 255, 0, target));
}

// Constant lamp: per-channel cycle value = reference rate * PWM/255 * integration time.
// The dose must be reached exactly when the target time elapses, at every grade.
void assertMixedDoseReachedAtTarget(uint8_t pwmGreen, uint8_t pwmBlue) {
    const DoseReference reference{20000, 20000, dose::REFERENCE_FORMAT_VERSION};
    const uint32_t targetMs = 10000;
    uint64_t target = 0;
    TEST_ASSERT_TRUE(dose::targetCounts(reference, pwmGreen, pwmBlue, targetMs, target));
    const uint16_t green = static_cast<uint16_t>(20000ULL * pwmGreen * cfg::AS7341_INTEGRATION_US / 255 / 1000000);
    const uint16_t blue = static_cast<uint16_t>(20000ULL * pwmBlue * cfg::AS7341_INTEGRATION_US / 255 / 1000000);
    const uint32_t earlyMs = targetMs * 99 / 100;
    const uint32_t lateMs = targetMs * 101 / 100;
    TEST_ASSERT_FALSE(dose::doseReached(dose::countMsForInterval(green, earlyMs),
                                        dose::countMsForInterval(blue, earlyMs), pwmGreen, pwmBlue, target));
    TEST_ASSERT_TRUE(dose::doseReached(dose::countMsForInterval(green, lateMs),
                                       dose::countMsForInterval(blue, lateMs), pwmGreen, pwmBlue, target));
}

void test_mixed_grades_reach_dose_at_target_time() {
    assertMixedDoseReachedAtTarget(255, 0);
    assertMixedDoseReachedAtTarget(230, 140);
    assertMixedDoseReachedAtTarget(200, 180);
    assertMixedDoseReachedAtTarget(160, 215);
    assertMixedDoseReachedAtTarget(0, 255);
}

void test_inactive_channel_crosstalk_is_ignored() {
    uint64_t target = 0;
    const DoseReference reference{20000, 20000, dose::REFERENCE_FORMAT_VERSION};
    TEST_ASSERT_TRUE(dose::targetCounts(reference, 255, 0, 1000, target));
    // Green only: crosstalk into F3 (blue) must not trigger an early cutoff
    TEST_ASSERT_FALSE(dose::doseReached(dose::countMsForInterval(900, 900), dose::countMsForInterval(500, 900),
                                        255, 0, target));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_mixed_grades_reach_dose_at_target_time);
    RUN_TEST(test_inactive_channel_crosstalk_is_ignored);
    RUN_TEST(test_target_counts_for_pure_channels_and_mixed_pwm);
    RUN_TEST(test_target_rounds_up_and_rejects_bad_inputs);
    RUN_TEST(test_correction_window_and_minimum_duration);
    RUN_TEST(test_reference_rate_uses_fixed_integration_time);
    RUN_TEST(test_wall_time_dose_matches_reference_scale);
    return UNITY_END();
}

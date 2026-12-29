#include <unity.h>

#include "Burn.h"
#include "DefaultProfile.h"
#include "DoseControl.h"
#include "ExposureEngine.h"
#include "pins.h"

bool Densitometer::captureStart(float) { return false; }
CaptureStatus Densitometer::capturePoll(ChannelReading &) { return CAPTURE_DONE; }
void Densitometer::captureCancel() {}
bool Densitometer::combineEv(const ChannelReading &, const ChannelReading &, float &) { return false; }

void setUp() {
    fake::now = 0;
    fake::color = 0;
    fake::sensorAvailable = false;
    fake::sensorReady = false;
    fake::sensorConfigOk = true;
    fake::sensorBeginCalls = 0;
    fake::sensorConfigCalls = 0;
    fake::sensorLedEnabled = true;
    fake::sensorAtime = 0;
    fake::sensorAstep = 0;
    fake::sensorGain = UINT8_MAX;
    fake::sensorBlue = 1;
    fake::sensorGreen = 1;
}
void tearDown() {}

ExposureParams mainParams() {
    return {10000, 0.0f, STEP_1_3, GRADE_2_0, 0, TIME_MODE_FSTOP};
}

void completeExposure(ExposureEngine &engine) {
    fake::now += engine.getProgress().remainingMs;
    engine.update();
    TEST_ASSERT_EQUAL(STATE_BURN_WAIT, engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
}

void test_missing_sensor_reconnects_only_in_idle_and_restores_configuration() {
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    TEST_ASSERT_FALSE(engine.isSensorAvailable());
    TEST_ASSERT_EQUAL_UINT32(1, fake::sensorBeginCalls);

    fake::now += cfg::SENSOR_RECONNECT_MS - 1;
    engine.update();
    TEST_ASSERT_EQUAL_UINT32(1, fake::sensorBeginCalls);
    ++fake::now;
    engine.update();
    TEST_ASSERT_FALSE(engine.isSensorAvailable());
    TEST_ASSERT_EQUAL_UINT32(2, fake::sensorBeginCalls);

    fake::sensorAvailable = true;
    engine.setEnlargerFocus(true);
    fake::now += cfg::SENSOR_RECONNECT_MS;
    engine.update();
    TEST_ASSERT_EQUAL_UINT32(2, fake::sensorBeginCalls);
    engine.setEnlargerFocus(false);
    TEST_ASSERT_TRUE(engine.enterCalibration());
    fake::now += cfg::SENSOR_RECONNECT_MS;
    engine.update();
    TEST_ASSERT_EQUAL_UINT32(2, fake::sensorBeginCalls);
    engine.leaveCalibration();
    engine.update();
    TEST_ASSERT_TRUE(engine.isSensorAvailable());
    TEST_ASSERT_EQUAL_UINT32(3, fake::sensorBeginCalls);
    TEST_ASSERT_EQUAL_UINT32(4, fake::sensorConfigCalls);
    TEST_ASSERT_FALSE(fake::sensorLedEnabled);
    TEST_ASSERT_EQUAL_UINT8(cfg::AS7341_ATIME_VAL, fake::sensorAtime);
    TEST_ASSERT_EQUAL_UINT16(cfg::AS7341_ASTEP_VAL, fake::sensorAstep);
    TEST_ASSERT_EQUAL_UINT8(AS7341_GAIN_16X, fake::sensorGain);

    TEST_ASSERT_TRUE(engine.setDoseReference({199, 398, dose::REFERENCE_FORMAT_VERSION}));
    engine.startExposure(mainParams(), kDefaultProfile);
    TEST_ASSERT_TRUE(engine.isClosedLoopActive());
}

void test_reconnect_retries_after_configuration_failure_and_millis_wrap() {
    fake::now = UINT32_MAX - 1000;
    fake::sensorAvailable = true;
    fake::sensorConfigOk = false;
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    TEST_ASSERT_FALSE(engine.isSensorAvailable());
    TEST_ASSERT_EQUAL_UINT32(1, fake::sensorBeginCalls);

    fake::now += cfg::SENSOR_RECONNECT_MS - 1;
    engine.update();
    TEST_ASSERT_EQUAL_UINT32(1, fake::sensorBeginCalls);
    ++fake::now;
    engine.update();
    TEST_ASSERT_FALSE(engine.isSensorAvailable());
    TEST_ASSERT_EQUAL_UINT32(2, fake::sensorBeginCalls);

    fake::sensorConfigOk = true;
    fake::now += cfg::SENSOR_RECONNECT_MS - 1;
    engine.update();
    TEST_ASSERT_EQUAL_UINT32(2, fake::sensorBeginCalls);
    ++fake::now;
    engine.update();
    TEST_ASSERT_TRUE(engine.isSensorAvailable());
    TEST_ASSERT_EQUAL_UINT32(3, fake::sensorBeginCalls);
}

void test_sensor_loss_never_reconnects_during_exposure_or_pause() {
    fake::sensorAvailable = true;
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    TEST_ASSERT_TRUE(engine.setDoseReference({199, 398, dose::REFERENCE_FORMAT_VERSION}));
    engine.startExposure(mainParams(), kDefaultProfile);
    TEST_ASSERT_TRUE(engine.isClosedLoopActive());

    fake::now += cfg::SENSOR_TIMEOUT_MS + 1;
    engine.update();
    TEST_ASSERT_FALSE(engine.isSensorAvailable());
    TEST_ASSERT_FALSE(engine.isClosedLoopActive());
    fake::now += cfg::SENSOR_RECONNECT_MS;
    engine.update();
    TEST_ASSERT_EQUAL(STATE_EXPOSE, engine.getState());
    TEST_ASSERT_EQUAL_UINT32(1, fake::sensorBeginCalls);

    engine.pause();
    fake::now += cfg::SENSOR_RECONNECT_MS;
    engine.update();
    TEST_ASSERT_EQUAL(STATE_PAUSED, engine.getState());
    TEST_ASSERT_EQUAL_UINT32(1, fake::sensorBeginCalls);
    engine.resume();
    completeExposure(engine);
    engine.update();
    TEST_ASSERT_EQUAL_UINT32(1, fake::sensorBeginCalls);
    engine.abort();
    engine.update();
    TEST_ASSERT_TRUE(engine.isSensorAvailable());
    TEST_ASSERT_EQUAL_UINT32(2, fake::sensorBeginCalls);
}

void test_grade_one_two_thirds_ev_pause_and_repeated_burns() {
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    engine.setRoomRedSelected(true);
    const ExposureParams params = mainParams();
    PaperProfile profile = kDefaultProfile;
    profile.doseCalibrationValid = 1;
    profile.log2KGreen = 4.0f;
    profile.log2KBlue = 3.0f;
    profile.speedRatio = 2.0f;
    engine.startExposure(params, profile);
    completeExposure(engine);
    TEST_ASSERT_TRUE(engine.isRoomSafelightOn());
    TEST_ASSERT_TRUE(engine.confirmBurn());
    engine.adjustBurnTime(1);
    engine.adjustBurnGrade(-2);
    TEST_ASSERT_EQUAL(GRADE_1_0, engine.getBurnView().grade);
    const float mainPower = (200.0f + 180.0f * profile.speedRatio) / 255.0f;
    const float burnPower = (255.0f + 100.0f * profile.speedRatio) / 255.0f;
    const float expectedBurnMs =
        10000.0f * (mainPower / burnPower) * (exp2f(2.0f / 3.0f) - 1.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.1f, expectedBurnMs, engine.getBurnView().additionalTimeMs);
    engine.startBurn();
    TEST_ASSERT_EQUAL(STATE_BURN, engine.getState());
    TEST_ASSERT_EQUAL_UINT32(static_cast<uint32_t>(expectedBurnMs + 0.5f), engine.getTargetMs());
    TEST_ASSERT_EQUAL_UINT32((255u << 8) | 100u, fake::color);
    TEST_ASSERT_FALSE(engine.isRoomSafelightOn());

    fake::now += 1000;
    engine.pause();
    TEST_ASSERT_EQUAL(STATE_PAUSED, engine.getState());
    TEST_ASSERT_EQUAL_UINT32(static_cast<uint32_t>(expectedBurnMs + 0.5f) - 1000,
                             engine.getProgress().remainingMs);
    TEST_ASSERT_TRUE(engine.isRoomSafelightOn());
    engine.setRoomlightOverride(true);
    engine.resume();
    TEST_ASSERT_EQUAL(STATE_PAUSED, engine.getState());
    engine.setRoomlightOverride(false);
    engine.resume();
    TEST_ASSERT_EQUAL(STATE_BURN, engine.getState());
    engine.setRoomlightOverride(true);
    TEST_ASSERT_EQUAL(STATE_BURN, engine.getState());
    engine.setRoomlightOverride(false);
    completeExposure(engine);

    TEST_ASSERT_TRUE(engine.confirmBurn());
    TEST_ASSERT_EQUAL_UINT32(10000, engine.getBurnView().baseTimeMs);
    engine.startBurn();
    TEST_ASSERT_EQUAL_UINT32(static_cast<uint32_t>(expectedBurnMs + 0.5f), engine.getTargetMs());
    completeExposure(engine);
    TEST_ASSERT_EQUAL_UINT32(10000, params.baseTimeMs);
    TEST_ASSERT_EQUAL(GRADE_2_0, params.grade);
}

void test_deadline_is_exact_and_wrap_safe() {
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    fake::now = UINT32_MAX - 15000;
    engine.startExposure(mainParams(), kDefaultProfile);
    completeExposure(engine);
    fake::now += 29999;
    engine.update();
    TEST_ASSERT_EQUAL(STATE_BURN_WAIT, engine.getState());
    fake::now += 1;
    TEST_ASSERT_FALSE(engine.confirmBurn());
    TEST_ASSERT_EQUAL(STATE_IDLE, engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
}

void test_timeout_and_confirmed_setup_never_auto_start() {
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    engine.startExposure(mainParams(), kDefaultProfile);
    completeExposure(engine);
    engine.startBurn();
    engine.setEnlargerFocus(true);
    engine.setEnlargerSafeRed(true);
    TEST_ASSERT_EQUAL(STATE_BURN_WAIT, engine.getState());
    fake::now += 30000;
    engine.update();
    TEST_ASSERT_EQUAL(STATE_IDLE, engine.getState());

    engine.startExposure(mainParams(), kDefaultProfile);
    completeExposure(engine);
    fake::now += 29999;
    TEST_ASSERT_TRUE(engine.confirmBurn());
    fake::now += 60000;
    engine.update();
    TEST_ASSERT_EQUAL(STATE_BURN_SETUP, engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
    engine.adjustBurnTime(-1);
    TEST_ASSERT_FALSE(engine.getBurnView().durationValid);
    engine.startBurn();
    TEST_ASSERT_EQUAL(STATE_BURN_SETUP, engine.getState());
    engine.abort();
    TEST_ASSERT_EQUAL(STATE_IDLE, engine.getState());
}

void test_main_effective_time_is_frozen_and_white_blocks_burn_start() {
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    ExposureParams params = mainParams();
    params.fstopOffset = 1.0f;
    engine.startExposure(params, kDefaultProfile);
    params.baseTimeMs = 1000;
    completeExposure(engine);
    TEST_ASSERT_TRUE(engine.confirmBurn());
    engine.adjustBurnTime(2);
    TEST_ASSERT_EQUAL_UINT32(20000, engine.getBurnView().baseTimeMs);
    engine.setRoomlightOverride(true);
    engine.startBurn();
    TEST_ASSERT_EQUAL(STATE_BURN_SETUP, engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
    engine.setRoomlightOverride(false);
    engine.startBurn();
    TEST_ASSERT_EQUAL(STATE_BURN, engine.getState());
    TEST_ASSERT_EQUAL_UINT32(20000, engine.getTargetMs());
    engine.abort();
    TEST_ASSERT_EQUAL(STATE_IDLE, engine.getState());
}

void test_watchdog_and_sensor_fault_do_not_offer_burn() {
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    engine.startExposure(mainParams(), kDefaultProfile);
    fake::now += 13001;
    engine.update();
    TEST_ASSERT_EQUAL(STATE_FAULT, engine.getState());
    engine.clearFault();
    engine.startExposure(mainParams(), kDefaultProfile);
    engine.abort();
    TEST_ASSERT_EQUAL(STATE_IDLE, engine.getState());
    engine.startExposure(mainParams(), kDefaultProfile);
    completeExposure(engine);
    TEST_ASSERT_TRUE(engine.confirmBurn());
    engine.startBurn();
    fake::now += engine.getTargetMs() * 13 / 10 + 1;
    engine.update();
    TEST_ASSERT_EQUAL(STATE_FAULT, engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);

    fake::sensorAvailable = true;
    ExposureEngine sensorEngine;
    TEST_ASSERT_TRUE(sensorEngine.init());
    sensorEngine.startExposure(mainParams(), kDefaultProfile);
    completeExposure(sensorEngine);
    TEST_ASSERT_TRUE(sensorEngine.confirmBurn());
    sensorEngine.startBurn();
    fake::now += cfg::SENSOR_TIMEOUT_MS + 1;
    sensorEngine.update();
    TEST_ASSERT_EQUAL(STATE_BURN, sensorEngine.getState());
    TEST_ASSERT_FALSE(sensorEngine.isClosedLoopActive());
    fake::now += sensorEngine.getProgress().remainingMs;
    sensorEngine.update();
    TEST_ASSERT_EQUAL(STATE_BURN_WAIT, sensorEngine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
}

// Reference 199/s is deliberately just below the fake rate 10/50.04 ms = 199.84/s:
// Target dose at 995.8 ms -> cutoff exactly at the 20th poll (1000 ms).
void test_closed_loop_uses_low_bank_counts_and_respects_correction_window() {
    fake::sensorAvailable = true;
    fake::sensorReady = true;
    fake::sensorBlue = 20;
    fake::sensorGreen = 10;
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    TEST_ASSERT_TRUE(engine.setDoseReference({199, 398, dose::REFERENCE_FORMAT_VERSION}));

    PaperProfile profile = kDefaultProfile;
    profile.grades[GRADE_2_0].pwmGreen = 255;
    profile.grades[GRADE_2_0].pwmBlue = 0;
    ExposureParams params = mainParams();
    params.baseTimeMs = 1000;
    engine.startExposure(params, profile);
    TEST_ASSERT_TRUE(engine.isClosedLoopActive());

    for (uint8_t sample = 0; sample < 20 && engine.getState() == STATE_EXPOSE; ++sample) {
        fake::now += 50;
        engine.update();
    }
    TEST_ASSERT_EQUAL(STATE_BURN_WAIT, engine.getState());
    TEST_ASSERT_EQUAL_UINT32(200, engine.getDoseGreen());
    TEST_ASSERT_EQUAL_UINT32(400, engine.getDoseBlue());
    TEST_ASSERT_FALSE(engine.isClosedLoopActive());
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, engine.getDoseCorrectionEv());
}

void test_closed_loop_faults_outside_limits_and_falls_back_on_sensor_loss() {
    fake::sensorAvailable = true;
    fake::sensorReady = true;
    fake::sensorBlue = 1;
    fake::sensorGreen = 200;
    ExposureEngine earlyEngine;
    TEST_ASSERT_TRUE(earlyEngine.init());
    TEST_ASSERT_TRUE(earlyEngine.setDoseReference({199, 398, dose::REFERENCE_FORMAT_VERSION}));
    PaperProfile profile = kDefaultProfile;
    profile.grades[GRADE_2_0].pwmGreen = 255;
    profile.grades[GRADE_2_0].pwmBlue = 0;
    ExposureParams params = mainParams();
    params.baseTimeMs = 1000;
    earlyEngine.startExposure(params, profile);
    fake::now += 50;
    earlyEngine.update();
    TEST_ASSERT_EQUAL(STATE_FAULT, earlyEngine.getState());

    fake::now = 0;
    fake::color = 0;
    fake::sensorGreen = 8;
    ExposureEngine lateEngine;
    TEST_ASSERT_TRUE(lateEngine.init());
    TEST_ASSERT_TRUE(lateEngine.setDoseReference({199, 398, dose::REFERENCE_FORMAT_VERSION}));
    lateEngine.startExposure(params, profile);
    for (uint8_t sample = 0; sample < 30 && lateEngine.getState() == STATE_EXPOSE; ++sample) {
        fake::now += 50;
        lateEngine.update();
    }
    TEST_ASSERT_EQUAL(STATE_FAULT, lateEngine.getState());

    fake::now = 0;
    fake::color = 0;
    fake::sensorAvailable = true;
    fake::sensorReady = false;
    ExposureEngine fallbackEngine;
    TEST_ASSERT_TRUE(fallbackEngine.init());
    TEST_ASSERT_TRUE(fallbackEngine.setDoseReference({199, 398, dose::REFERENCE_FORMAT_VERSION}));
    params.baseTimeMs = 10000;
    fallbackEngine.startExposure(params, profile);
    TEST_ASSERT_TRUE(fallbackEngine.isClosedLoopActive());
    fake::now += cfg::SENSOR_TIMEOUT_MS + 1;
    fallbackEngine.update();
    TEST_ASSERT_EQUAL(STATE_EXPOSE, fallbackEngine.getState());
    TEST_ASSERT_FALSE(fallbackEngine.isClosedLoopActive());
    fake::now += fallbackEngine.getProgress().remainingMs;
    fallbackEngine.update();
    TEST_ASSERT_EQUAL(STATE_BURN_WAIT, fallbackEngine.getState());
}

void test_closed_loop_pause_freezes_dose_and_resume_keeps_accumulation() {
    fake::sensorAvailable = true;
    fake::sensorReady = true;
    fake::sensorBlue = 20;
    fake::sensorGreen = 10;
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    TEST_ASSERT_TRUE(engine.setDoseReference({199, 398, dose::REFERENCE_FORMAT_VERSION}));
    PaperProfile profile = kDefaultProfile;
    profile.grades[GRADE_2_0].pwmGreen = 255;
    profile.grades[GRADE_2_0].pwmBlue = 0;
    ExposureParams params = mainParams();
    params.baseTimeMs = 1000;
    engine.startExposure(params, profile);

    fake::now += 50;
    engine.update();
    TEST_ASSERT_EQUAL_UINT32(10, engine.getDoseGreen());
    engine.pause();
    fake::now += 500;
    engine.update();
    TEST_ASSERT_EQUAL_UINT32(10, engine.getDoseGreen());
    engine.resume();

    for (uint8_t sample = 0; sample < 20 && engine.getState() == STATE_EXPOSE; ++sample) {
        fake::now += 50;
        engine.update();
    }
    TEST_ASSERT_EQUAL(STATE_BURN_WAIT, engine.getState());
    TEST_ASSERT_EQUAL_UINT32(200, engine.getDoseGreen());
}

void test_focus_brightness_is_bounded_and_changes_pwm() {
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    TEST_ASSERT_FALSE(engine.setFocusBrightnessPercent(19));
    TEST_ASSERT_TRUE(engine.setFocusBrightnessPercent(20));
    TEST_ASSERT_EQUAL_UINT8(51, engine.getFocusBrightnessPwm());
    engine.setEnlargerFocus(true);
    TEST_ASSERT_EQUAL_UINT32(0x333333, fake::color);
    engine.setEnlargerFocus(false);
    TEST_ASSERT_TRUE(engine.setFocusBrightnessPercent(60));
    TEST_ASSERT_EQUAL_UINT8(153, engine.getFocusBrightnessPwm());
    TEST_ASSERT_TRUE(engine.setFocusBrightnessPercent(80));
    TEST_ASSERT_EQUAL_UINT8(204, engine.getFocusBrightnessPwm());
    TEST_ASSERT_FALSE(engine.setFocusBrightnessPercent(81));
    TEST_ASSERT_EQUAL_UINT8(204, engine.getFocusBrightnessPwm());
}

void test_head_reference_measurement_accumulates_one_second_per_channel() {
    fake::sensorAvailable = true;
    fake::sensorReady = true;
    fake::sensorBlue = 20;
    fake::sensorGreen = 10;
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    TEST_ASSERT_FALSE(engine.startDoseReferenceMeasurement(false));
    TEST_ASSERT_TRUE(engine.enterCalibration());

    TEST_ASSERT_TRUE(engine.startDoseReferenceMeasurement(false));
    for (uint8_t sample = 0; sample < cfg::DOSE_REF_CYCLES; ++sample) {
        TEST_ASSERT_FALSE(engine.takeCalibrationExposureDone());
        fake::now += 50;
        engine.update();
    }
    TEST_ASSERT_TRUE(engine.takeCalibrationExposureDone());
    TEST_ASSERT_FALSE(engine.doseReferenceMeasurementFailed());
    TEST_ASSERT_EQUAL_UINT32(200, engine.getDoseGreen());
    // 20 cycles * 10 counts / (20 * 50.04 ms) = 199.84/s, rounded half-up to 200
    TEST_ASSERT_EQUAL_UINT32(200, engine.doseReferenceCountsPerSecond(false));
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);

    TEST_ASSERT_TRUE(engine.startDoseReferenceMeasurement(true));
    for (uint8_t sample = 0; sample < cfg::DOSE_REF_CYCLES; ++sample) {
        fake::now += 50;
        engine.update();
    }
    TEST_ASSERT_TRUE(engine.takeCalibrationExposureDone());
    TEST_ASSERT_FALSE(engine.doseReferenceMeasurementFailed());
    TEST_ASSERT_EQUAL_UINT32(400, engine.getDoseBlue());
    TEST_ASSERT_EQUAL_UINT32(400, engine.doseReferenceCountsPerSecond(true));
    engine.leaveCalibration();
}

// Landmine 2: loop dead time (e.g. LCD I2C load) must not shift the reference or exposure dose.
// The fake returns fixed counts per cycle regardless of poll interval - like the real AS7341,
// whose integration takes 50.04 ms and counts nothing during the dead time until the next start.
void test_head_reference_is_independent_of_loop_dead_time() {
    fake::sensorAvailable = true;
    fake::sensorReady = true;
    fake::sensorGreen = 10;
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    TEST_ASSERT_TRUE(engine.enterCalibration());
    TEST_ASSERT_TRUE(engine.startDoseReferenceMeasurement(false));
    const uint32_t intervals[] = {52, 75, 51, 90};
    for (uint8_t sample = 0; sample < cfg::DOSE_REF_CYCLES; ++sample) {
        fake::now += intervals[sample % 4];
        engine.update();
    }
    TEST_ASSERT_TRUE(engine.takeCalibrationExposureDone());
    TEST_ASSERT_FALSE(engine.doseReferenceMeasurementFailed());
    TEST_ASSERT_EQUAL_UINT32(200, engine.doseReferenceCountsPerSecond(false));
    engine.leaveCalibration();
}

void test_head_reference_fails_when_cycles_do_not_arrive_in_time() {
    fake::sensorAvailable = true;
    fake::sensorReady = true;
    fake::sensorGreen = 10;
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    TEST_ASSERT_TRUE(engine.enterCalibration());
    TEST_ASSERT_TRUE(engine.startDoseReferenceMeasurement(false));
    for (uint8_t sample = 0; sample < cfg::DOSE_REF_CYCLES && !engine.takeCalibrationExposureDone(); ++sample) {
        fake::now += 150;
        engine.update();
    }
    TEST_ASSERT_TRUE(engine.doseReferenceMeasurementFailed());
    TEST_ASSERT_EQUAL_UINT32(0, engine.doseReferenceCountsPerSecond(false));
    TEST_ASSERT_EQUAL(STATE_CALIBRATE, engine.getState());
}

void test_closed_loop_dose_is_independent_of_loop_dead_time() {
    fake::sensorAvailable = true;
    fake::sensorReady = true;
    fake::sensorGreen = 10;
    PaperProfile profile = kDefaultProfile;
    profile.grades[GRADE_2_0].pwmGreen = 255;
    profile.grades[GRADE_2_0].pwmBlue = 0;
    ExposureParams params = mainParams();
    params.baseTimeMs = 4000;

    uint32_t endMs[2] = {0, 0};
    const uint32_t intervals[2][2] = {{51, 51}, {55, 85}};  // light vs. heavy loop
    for (uint8_t run = 0; run < 2; ++run) {
        fake::now = 0;
        ExposureEngine engine;
        TEST_ASSERT_TRUE(engine.init());
        TEST_ASSERT_TRUE(engine.setDoseReference({199, 398, dose::REFERENCE_FORMAT_VERSION}));
        engine.startExposure(params, profile);
        TEST_ASSERT_TRUE(engine.isClosedLoopActive());
        for (uint16_t sample = 0; sample < 200 && engine.getState() == STATE_EXPOSE; ++sample) {
            fake::now += intervals[run][sample % 2];
            engine.update();
        }
        TEST_ASSERT_EQUAL(STATE_BURN_WAIT, engine.getState());
        endMs[run] = fake::now;
        // End at most one poll interval after the target time (199/199.84 * 4000 ms)
        TEST_ASSERT_UINT32_WITHIN(90, 4000, endMs[run]);
        TEST_ASSERT_TRUE(endMs[run] >= 3983);
    }
}

void test_head_reference_sensor_failure_marks_result_invalid() {
    fake::sensorAvailable = true;
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    TEST_ASSERT_TRUE(engine.enterCalibration());
    TEST_ASSERT_TRUE(engine.startDoseReferenceMeasurement(false));
    fake::now += cfg::SENSOR_TIMEOUT_MS + 1;
    engine.update();
    TEST_ASSERT_TRUE(engine.takeCalibrationExposureDone());
    TEST_ASSERT_TRUE(engine.doseReferenceMeasurementFailed());
    TEST_ASSERT_EQUAL(STATE_CALIBRATE, engine.getState());
}

void test_head_reference_rejects_saturated_sensor_channel() {
    fake::sensorAvailable = true;
    fake::sensorReady = true;
    fake::sensorGreen = UINT16_MAX;
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    TEST_ASSERT_TRUE(engine.enterCalibration());
    TEST_ASSERT_TRUE(engine.startDoseReferenceMeasurement(false));
    fake::now += 50;
    engine.update();
    TEST_ASSERT_TRUE(engine.doseReferenceMeasurementFailed());
    for (uint8_t sample = 1; sample < 20; ++sample) {
        fake::now += 50;
        engine.update();
    }
    TEST_ASSERT_TRUE(engine.takeCalibrationExposureDone());
    TEST_ASSERT_EQUAL_UINT32(0, engine.getDoseGreen());
}

// Full scale at ATIME 29 / ASTEP 599 is (29+1)*(599+1) = 18000, not 65535.
void test_head_reference_rejects_channel_at_real_full_scale() {
    fake::sensorAvailable = true;
    fake::sensorReady = true;
    fake::sensorGreen = 18000;
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    TEST_ASSERT_TRUE(engine.enterCalibration());
    TEST_ASSERT_TRUE(engine.startDoseReferenceMeasurement(false));
    fake::now += 50;
    engine.update();
    TEST_ASSERT_TRUE(engine.doseReferenceMeasurementFailed());
}

void test_closed_loop_falls_back_to_time_at_real_full_scale() {
    fake::sensorAvailable = true;
    fake::sensorReady = true;
    fake::sensorGreen = 18000;
    fake::sensorBlue = 0;
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    TEST_ASSERT_TRUE(engine.setDoseReference({199, 398, dose::REFERENCE_FORMAT_VERSION}));
    PaperProfile profile = kDefaultProfile;
    profile.grades[GRADE_2_0].pwmGreen = 255;
    profile.grades[GRADE_2_0].pwmBlue = 0;
    ExposureParams params = mainParams();
    params.baseTimeMs = 1000;
    engine.startExposure(params, profile);
    TEST_ASSERT_TRUE(engine.isClosedLoopActive());
    fake::now += 50;
    engine.update();
    TEST_ASSERT_EQUAL(STATE_EXPOSE, engine.getState());
    TEST_ASSERT_FALSE(engine.isClosedLoopActive());
}

void test_oversized_burn_is_rejected_without_shortening() {
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    ExposureParams params = mainParams();
    params.baseTimeMs = cfg::MAX_EXPOSURE_MS;
    engine.startExposure(params, kDefaultProfile);
    completeExposure(engine);
    TEST_ASSERT_TRUE(engine.confirmBurn());
    engine.adjustBurnTime(17);
    TEST_ASSERT_FALSE(engine.getBurnView().durationValid);
    engine.startBurn();
    TEST_ASSERT_EQUAL(STATE_BURN_SETUP, engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
}

void runBurnThroughSetup(ExposureEngine &engine, const ExposureParams &params) {
    engine.startExposure(params, kDefaultProfile);
    completeExposure(engine);
    TEST_ASSERT_TRUE(engine.confirmBurn());
}

void test_started_burn_is_offered_again_for_next_print_until_reset() {
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    ExposureParams params = mainParams();
    runBurnThroughSetup(engine, params);
    TEST_ASSERT_EQUAL(GRADE_2_0, engine.getBurnView().grade);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, cfg::BURN_DEFAULT_OFFSET_EV, engine.getBurnView().offsetEv);
    engine.adjustBurnTime(1);       // +2/3 EV
    engine.adjustBurnGrade(-5);     // Grade 00 (sky)
    engine.startBurn();
    TEST_ASSERT_EQUAL(STATE_BURN, engine.getState());
    completeExposure(engine);
    engine.abort();

    // Second sheet, main grade changed meanwhile: burn setting is kept
    params.grade = GRADE_3_0;
    runBurnThroughSetup(engine, params);
    TEST_ASSERT_EQUAL(GRADE_00, engine.getBurnView().grade);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 2.0f / 3.0f, engine.getBurnView().offsetEv);

    // Only set, not started: not carried over
    engine.adjustBurnTime(3);
    engine.adjustBurnGrade(4);
    engine.abort();
    runBurnThroughSetup(engine, params);
    TEST_ASSERT_EQUAL(GRADE_00, engine.getBurnView().grade);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 2.0f / 3.0f, engine.getBurnView().offsetEv);
    engine.abort();

    // New negative (CLEAR long press): back to main grade + default extra
    TEST_ASSERT_TRUE(engine.resetBurnMemory());
    TEST_ASSERT_FALSE(engine.resetBurnMemory());
    runBurnThroughSetup(engine, params);
    TEST_ASSERT_EQUAL(GRADE_3_0, engine.getBurnView().grade);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, cfg::BURN_DEFAULT_OFFSET_EV, engine.getBurnView().offsetEv);
}

void test_rejected_burn_start_is_not_remembered() {
    ExposureEngine engine;
    TEST_ASSERT_TRUE(engine.init());
    ExposureParams params = mainParams();
    runBurnThroughSetup(engine, params);
    engine.adjustBurnGrade(-5);
    engine.setRoomlightOverride(true);
    engine.startBurn();               // WHITE blocks
    TEST_ASSERT_EQUAL(STATE_BURN_SETUP, engine.getState());
    engine.setRoomlightOverride(false);
    engine.abort();
    TEST_ASSERT_FALSE(engine.resetBurnMemory());
    runBurnThroughSetup(engine, params);
    TEST_ASSERT_EQUAL(GRADE_2_0, engine.getBurnView().grade);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_missing_sensor_reconnects_only_in_idle_and_restores_configuration);
    RUN_TEST(test_reconnect_retries_after_configuration_failure_and_millis_wrap);
    RUN_TEST(test_sensor_loss_never_reconnects_during_exposure_or_pause);
    RUN_TEST(test_grade_one_two_thirds_ev_pause_and_repeated_burns);
    RUN_TEST(test_deadline_is_exact_and_wrap_safe);
    RUN_TEST(test_timeout_and_confirmed_setup_never_auto_start);
    RUN_TEST(test_main_effective_time_is_frozen_and_white_blocks_burn_start);
    RUN_TEST(test_watchdog_and_sensor_fault_do_not_offer_burn);
    RUN_TEST(test_closed_loop_uses_low_bank_counts_and_respects_correction_window);
    RUN_TEST(test_closed_loop_faults_outside_limits_and_falls_back_on_sensor_loss);
    RUN_TEST(test_closed_loop_pause_freezes_dose_and_resume_keeps_accumulation);
    RUN_TEST(test_focus_brightness_is_bounded_and_changes_pwm);
    RUN_TEST(test_head_reference_measurement_accumulates_one_second_per_channel);
    RUN_TEST(test_head_reference_is_independent_of_loop_dead_time);
    RUN_TEST(test_head_reference_fails_when_cycles_do_not_arrive_in_time);
    RUN_TEST(test_closed_loop_dose_is_independent_of_loop_dead_time);
    RUN_TEST(test_head_reference_sensor_failure_marks_result_invalid);
    RUN_TEST(test_head_reference_rejects_saturated_sensor_channel);
    RUN_TEST(test_head_reference_rejects_channel_at_real_full_scale);
    RUN_TEST(test_closed_loop_falls_back_to_time_at_real_full_scale);
    RUN_TEST(test_oversized_burn_is_rejected_without_shortening);
    RUN_TEST(test_started_burn_is_offered_again_for_next_print_until_reset);
    RUN_TEST(test_rejected_burn_start_is_not_remembered);
    return UNITY_END();
}

#include <unity.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>

#include "CalibrationMath.h"
#include "DefaultProfile.h"
#include "main.cpp"

char capturedVersionBanner[128] = {};
bool versionBannerComplete = false;

void captureVersionBanner(const char *format, va_list args) {
    if (std::strncmp(format, "=== Dukatimer ", sizeof("=== Dukatimer ") - 1) == 0) {
        const int length = std::vsnprintf(capturedVersionBanner, sizeof(capturedVersionBanner), format, args);
        versionBannerComplete = length >= 0 && static_cast<size_t>(length) < sizeof(capturedVersionBanner);
    }
}

void restartDevice() {
    fake::now = 0;
    fake::color = 0;
    std::fill(fake::pins, fake::pins + 64, HIGH);
    std::fill(fake::pinModes, fake::pinModes + 64, 0);
    std::fill(fake::interruptHandlers, fake::interruptHandlers + 64, nullptr);
    std::fill(fake::interruptArgs, fake::interruptArgs + 64, nullptr);
    for (auto &row : fake::lcd) {
        std::fill(row, row + 20, ' ');
    }
    g_input = InputManager{};
    g_engine = ExposureEngine{};
    g_display = DisplayManager{};
    g_densito = Densitometer{};
    g_cal = CalibrationManager{};
    g_params = {cfg::DEFAULT_EXPOSURE_MS, 0.0f, cfg::DEFAULT_FSTOP_STEP,
                cfg::DEFAULT_GRADE, 0, TIME_MODE_FSTOP};
    g_measureMode = false;
    g_densDirty = false;
    g_headArmed = false;
    g_prevHead = HEAD_CENTER;
    g_simHeadValid = false;
    g_simRoomValid = false;
    g_ioMonitor = false;
    setup();
}

void setUp() {
    Serial.printfHook = nullptr;
    fake::sensorAvailable = true;
    fake::sensorReady = true;
    fake::sensorBlue = 10;
    fake::sensorGreen = 10;
    fake::probeAvailable = true;
    fake::displayAvailable = true;
    fake::delayHook = nullptr;
    fake::probeGreen = 20000;
    fake::probeBlue = 10000;
    fake::probeInfrared = 500;
    fake_nvs::values.clear();
    fake_nvs::failOpen = false;
    fake_nvs::failWrite = false;
    restartDevice();
}

void tearDown() {
    Serial.printfHook = nullptr;
}

void advance(uint32_t ms) {
    fake::now += ms;
    loop();
}

void click(uint8_t pin) {
    fake::pins[pin] = LOW;
    advance(cfg::DEBOUNCE_MS + 1);
    fake::pins[pin] = HIGH;
    advance(cfg::DEBOUNCE_MS + 1);
}

void roomWhite(bool on) {
    fake::pins[PIN_SW_ROOM_WHITE] = on ? LOW : HIGH;
    advance(cfg::DEBOUNCE_MS + 1);
}

bool lcdLineContains(uint8_t row, const char *text) {
    char line[21];
    std::memcpy(line, fake::lcd[row], 20);
    line[20] = '\0';
    return std::strstr(line, text) != nullptr;
}

void flushDisplay() {
    for (uint8_t i = 0; i < 12; ++i) {
        advance(cfg::LCD_UPDATE_MS + 1);
    }
}

void beginWizard() {
    TEST_ASSERT_TRUE(g_cal.enterWizard());
    TEST_ASSERT_EQUAL(CAL_STEP_MENU, g_cal.step());
}

void beginEmptyMeasurement() {
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_PROBE, g_cal.step());
    click(PIN_BTN_START);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_MEASURING, g_cal.step());
}

void completeEmptyMeasurement() {
    beginEmptyMeasurement();
    advance(150);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_RESULT, g_cal.step());
}

void completeStrip() {
    click(PIN_BTN_START);
    TEST_ASSERT_TRUE(g_engine.isCalibrationExposing());
    advance(cfg::CAL_DEFAULT_EXPOSURE_MS);
    TEST_ASSERT_FALSE(g_engine.isCalibrationExposing());
    click(PIN_DPAD_OK);
}

void reachGreenInput() {
    beginWizard();
    completeEmptyMeasurement();
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_EXPOSE_GREEN, g_cal.step());
    completeStrip();
    TEST_ASSERT_EQUAL(CAL_STEP_EXPOSE_BLUE, g_cal.step());
    completeStrip();
    TEST_ASSERT_EQUAL(CAL_STEP_INPUT_GREEN, g_cal.step());
}

void test_boot_screen_shows_beta_version() {
    TEST_ASSERT_TRUE(lcdLineContains(0, "Dukatimer"));
    TEST_ASSERT_TRUE(lcdLineContains(1, "v0.1.0-beta.1"));
    TEST_ASSERT_TRUE(lcdLineContains(2, "Initialisierung..."));
}

void test_boot_screen_keeps_probe_warning_with_beta_version() {
    fake::probeAvailable = false;
    restartDevice();
    TEST_ASSERT_TRUE(lcdLineContains(3, "WARN: Sonde fehlt"));
    TEST_ASSERT_TRUE(lcdLineContains(1, "v0.1.0-beta.1"));
}

void test_system_info_shows_beta_version() {
    advance(cfg::LCD_BOOT_SCREEN_MS + 1);
    beginWizard();
    g_cal.handleEncoders(5, 0);
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_SYSTEM_INFO, g_cal.step());
    flushDisplay();
    TEST_ASSERT_TRUE(lcdLineContains(0, "FW: 0.1.0-beta.1"));
    TEST_ASSERT_EQUAL_STRING("0.1.0-beta.1", cfg::FIRMWARE_VERSION);
}

void test_serial_banner_shows_beta_version() {
    capturedVersionBanner[0] = '\0';
    versionBannerComplete = false;
    Serial.printfHook = captureVersionBanner;
    printBanner();
    Serial.printfHook = nullptr;
    TEST_ASSERT_TRUE(versionBannerComplete);
    TEST_ASSERT_EQUAL_STRING("=== Dukatimer v0.1.0-beta.1: Kalibrierassistent & NVS-Profile ===\r\n",
                             capturedVersionBanner);
}

void test_white_room_light_keeps_menu_and_input_steps_active() {
    beginWizard();
    roomWhite(true);
    TEST_ASSERT_EQUAL(CAL_STEP_MENU, g_cal.step());
    TEST_ASSERT_EQUAL(STATE_CALIBRATE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
    roomWhite(false);
    g_cal.cancelWizard();

    reachGreenInput();
    roomWhite(true);
    TEST_ASSERT_EQUAL(CAL_STEP_INPUT_GREEN, g_cal.step());
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_INPUT_BLUE, g_cal.step());
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_SUMMARY_SAVE, g_cal.step());
    TEST_ASSERT_EQUAL(STATE_CALIBRATE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
}

void test_white_room_light_keeps_setup_submenus_active() {
    const int16_t menuEntries[] = {1, 3, 5};
    const CalStep expected[] = {CAL_STEP_PROFILE_SELECT, CAL_STEP_FOCUS_SETTING, CAL_STEP_SYSTEM_INFO};
    for (uint8_t i = 0; i < 3; ++i) {
        beginWizard();
        g_cal.handleEncoders(menuEntries[i], 0);
        click(PIN_DPAD_OK);
        TEST_ASSERT_EQUAL(expected[i], g_cal.step());
        roomWhite(true);
        TEST_ASSERT_EQUAL(expected[i], g_cal.step());
        TEST_ASSERT_EQUAL(STATE_CALIBRATE, g_engine.getState());
        TEST_ASSERT_EQUAL_UINT32(0, fake::color);
        roomWhite(false);
        g_cal.cancelWizard();
    }
}

void test_white_room_light_blocks_entry_to_light_sensitive_step() {
    beginWizard();
    roomWhite(true);
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_PROBE, g_cal.step());
    click(PIN_BTN_START);
    TEST_ASSERT_FALSE(g_cal.isActive());
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
}

void test_invalid_room_switch_is_treated_as_white() {
    beginWizard();
    fake::pins[PIN_SW_ROOM_WHITE] = LOW;
    fake::pins[PIN_SW_ROOM_RED] = LOW;
    advance(cfg::DEBOUNCE_MS + 1);
    TEST_ASSERT_EQUAL(ROOM_INVALID, effectiveRoomPos());
    TEST_ASSERT_EQUAL(CAL_STEP_MENU, g_cal.step());
    click(PIN_DPAD_OK);
    click(PIN_BTN_START);
    TEST_ASSERT_FALSE(g_cal.isActive());
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
}

void test_white_room_light_aborts_empty_measurement() {
    beginWizard();
    beginEmptyMeasurement();
    roomWhite(true);
    TEST_ASSERT_FALSE(g_cal.isActive());
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
}

void moveHeadToCenterDuringGreenFlash() {
    if (fake::color == (255u << 8)) {
        fake::pins[PIN_SW_FOCUS] = HIGH;
        fake::delayHook = nullptr;
    }
}

void makeHeadInvalidDuringBlueFlash() {
    if (fake::color == 255u) {
        fake::pins[PIN_SW_SAFELIGHT] = LOW;
        fake::delayHook = nullptr;
    }
}

void moveHeadToFocusDuringGreenFlash() {
    if (fake::color == (255u << 8)) {
        fake::pins[PIN_SW_FOCUS] = LOW;
        fake::delayHook = nullptr;
    }
}

void switchRoomWhiteDuringBlueFlash() {
    if (fake::color == 255u) {
        fake::pins[PIN_SW_ROOM_WHITE] = LOW;
        fake::delayHook = nullptr;
    }
}

void test_focus_flash_interlock_aborts_green_and_keeps_head_dark() {
    fake::pins[PIN_SW_FOCUS] = LOW;
    advance(cfg::DEBOUNCE_MS + 1);
    TEST_ASSERT_EQUAL(STATE_ENLARGER_FOCUS, g_engine.getState());
    fake::delayHook = moveHeadToCenterDuringGreenFlash;

    SplitReading reading{};
    TEST_ASSERT_FALSE(g_engine.runSplitMeasurement(g_densito, reading));
    TEST_ASSERT_EQUAL(CHQ_INTERLOCK, reading.green.quality);
    TEST_ASSERT_EQUAL(CHQ_TIMEOUT, reading.blue.quality);
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
    TEST_ASSERT_FALSE(g_headArmed);
}

void test_focus_flash_interlock_aborts_blue_and_keeps_head_dark() {
    fake::pins[PIN_SW_FOCUS] = LOW;
    advance(cfg::DEBOUNCE_MS + 1);
    fake::delayHook = makeHeadInvalidDuringBlueFlash;

    SplitReading reading{};
    TEST_ASSERT_FALSE(g_engine.runSplitMeasurement(g_densito, reading));
    TEST_ASSERT_EQUAL(CHQ_OK, reading.green.quality);
    TEST_ASSERT_EQUAL(CHQ_INTERLOCK, reading.blue.quality);
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
    TEST_ASSERT_FALSE(g_headArmed);
}

void test_interrupted_focus_measurement_does_not_store_a_sample() {
    fake::pins[PIN_SW_FOCUS] = LOW;
    advance(cfg::DEBOUNCE_MS + 1);
    setMeasureMode(true);
    fake::delayHook = moveHeadToCenterDuringGreenFlash;
    triggerMeasurement();
    TEST_ASSERT_EQUAL_UINT8(0, g_densito.slot(g_densito.activeSlot()).count);
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
}

void test_calibration_head_interlock_aborts_active_flash() {
    beginWizard();
    beginEmptyMeasurement();
    fake::delayHook = moveHeadToFocusDuringGreenFlash;
    advance(150);
    TEST_ASSERT_FALSE(g_cal.isActive());
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
    TEST_ASSERT_FALSE(g_headArmed);
}

void test_calibration_room_interlock_aborts_active_flash() {
    fake::pins[PIN_SW_ROOM_RED] = LOW;
    advance(cfg::DEBOUNCE_MS + 1);
    TEST_ASSERT_TRUE(g_engine.isRoomSafelightOn());
    beginWizard();
    beginEmptyMeasurement();
    fake::delayHook = switchRoomWhiteDuringBlueFlash;
    advance(150);
    TEST_ASSERT_FALSE(g_cal.isActive());
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
    TEST_ASSERT_FALSE(g_engine.isRoomSafelightOn());
    TEST_ASSERT_FALSE(g_headArmed);
}

void test_simulated_focus_allows_flash_but_physical_movement_aborts() {
    simHead(HEAD_FOCUS);
    advance(cfg::DEBOUNCE_MS + 1);
    TEST_ASSERT_EQUAL(STATE_ENLARGER_FOCUS, g_engine.getState());
    SplitReading reading{};
    TEST_ASSERT_TRUE(g_engine.runSplitMeasurement(g_densito, reading));
    TEST_ASSERT_EQUAL(STATE_ENLARGER_FOCUS, g_engine.getState());

    fake::delayHook = moveHeadToFocusDuringGreenFlash;
    TEST_ASSERT_FALSE(g_engine.runSplitMeasurement(g_densito, reading));
    TEST_ASSERT_EQUAL(CHQ_INTERLOCK, reading.green.quality);
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
    TEST_ASSERT_FALSE(g_headArmed);
}

void test_flash_without_interlock_is_rejected() {
    fake::pins[PIN_SW_FOCUS] = LOW;
    advance(cfg::DEBOUNCE_MS + 1);
    g_engine.setFlashInterlock(nullptr);
    SplitReading reading{};
    TEST_ASSERT_FALSE(g_engine.runSplitMeasurement(g_densito, reading));
    TEST_ASSERT_EQUAL(CHQ_INTERLOCK, reading.green.quality);
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
}

void test_white_room_light_aborts_running_strip_exposure() {
    beginWizard();
    completeEmptyMeasurement();
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_EXPOSE_GREEN, g_cal.step());
    click(PIN_BTN_START);
    TEST_ASSERT_TRUE(g_engine.isCalibrationExposing());
    TEST_ASSERT_NOT_EQUAL(0, fake::color);
    roomWhite(true);
    TEST_ASSERT_FALSE(g_cal.isActive());
    TEST_ASSERT_FALSE(g_engine.isCalibrationExposing());
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
}

void test_white_room_light_aborts_running_dose_reference() {
    beginWizard();
    g_cal.handleEncoders(2, 0);
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_DOSE_REF_GREEN, g_cal.step());
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_DOSE_REF_GREEN_RUNNING, g_cal.step());
    TEST_ASSERT_TRUE(g_engine.isCalibrationExposing());
    roomWhite(true);
    TEST_ASSERT_FALSE(g_cal.isActive());
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
}

void test_head_switch_still_aborts_in_input_step() {
    reachGreenInput();
    fake::pins[PIN_SW_FOCUS] = LOW;
    advance(cfg::DEBOUNCE_MS + 1);
    TEST_ASSERT_FALSE(g_cal.isActive());
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
    TEST_ASSERT_FALSE(g_headArmed);
    advance(cfg::DEBOUNCE_MS + 1);
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
    fake::pins[PIN_SW_FOCUS] = HIGH;
    advance(cfg::DEBOUNCE_MS + 1);
    TEST_ASSERT_TRUE(g_headArmed);
}

void test_back_prompt_can_be_declined_without_losing_input() {
    reachGreenInput();
    g_cal.handleEncoders(1, 0);
    roomWhite(true);
    click(PIN_BTN_BACK);
    TEST_ASSERT_EQUAL(CAL_STEP_INPUT_GREEN, g_cal.step());
    TEST_ASSERT_EQUAL(STATE_CALIBRATE, g_engine.getState());
    flushDisplay();
    TEST_ASSERT_TRUE(lcdLineContains(3, "OK=ABBR BACK=WEITER"));

    g_cal.handleEncoders(2, 0);
    click(PIN_BTN_BACK);
    TEST_ASSERT_EQUAL(CAL_STEP_INPUT_GREEN, g_cal.step());
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_INPUT_BLUE, g_cal.step());
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_SUMMARY_SAVE, g_cal.step());
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT8(15, g_cal.currentProfile().rawCal.stepWhiteG);
    TEST_ASSERT_TRUE(g_cal.currentProfile().rawCal.valid);
}

void test_back_prompt_remains_visible_until_confirmed() {
    reachGreenInput();
    click(PIN_BTN_BACK);
    TEST_ASSERT_EQUAL(CAL_STEP_INPUT_GREEN, g_cal.step());
    advance(cfg::NOTICE_MS + 1);
    flushDisplay();
    TEST_ASSERT_TRUE(lcdLineContains(3, "OK=ABBR BACK=WEITER"));
    click(PIN_DPAD_OK);
    TEST_ASSERT_FALSE(g_cal.isActive());
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
}

void test_head_switch_still_aborts_while_back_prompt_is_shown() {
    reachGreenInput();
    click(PIN_BTN_BACK);
    TEST_ASSERT_TRUE(g_cal.isActive());
    fake::pins[PIN_SW_SAFELIGHT] = LOW;
    advance(cfg::DEBOUNCE_MS + 1);
    TEST_ASSERT_FALSE(g_cal.isActive());
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT32(0, fake::color);
}

void test_back_navigation_in_later_input_steps_is_unchanged() {
    reachGreenInput();
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_INPUT_BLUE, g_cal.step());
    click(PIN_BTN_BACK);
    TEST_ASSERT_EQUAL(CAL_STEP_INPUT_GREEN, g_cal.step());
    click(PIN_DPAD_OK);
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_SUMMARY_SAVE, g_cal.step());
    click(PIN_BTN_BACK);
    TEST_ASSERT_EQUAL(CAL_STEP_INPUT_BLUE, g_cal.step());
}

void test_down_long_still_cancels_during_back_prompt() {
    reachGreenInput();
    click(PIN_BTN_BACK);
    fake::pins[PIN_DPAD_DOWN] = LOW;
    advance(cfg::DEBOUNCE_MS + 1);
    advance(cfg::LONG_PRESS_MS);
    TEST_ASSERT_FALSE(g_cal.isActive());
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
}

void savedEmptyValues(float &green, float &blue) {
    const auto it = fake_nvs::values.find("dukatimer:emptyField");
    TEST_ASSERT_TRUE(it != fake_nvs::values.end());
    TEST_ASSERT_EQUAL_UINT32(12, it->second.size());
    std::memcpy(&green, it->second.data(), sizeof(green));
    std::memcpy(&blue, it->second.data() + sizeof(green), sizeof(blue));
    uint32_t version = 0;
    std::memcpy(&version, it->second.data() + sizeof(green) + sizeof(blue), sizeof(version));
    TEST_ASSERT_EQUAL_UINT32(1, version);
}

void test_empty_values_are_offered_after_abort_and_restart() {
    reachGreenInput();
    float savedGreen = 0.0f;
    float savedBlue = 0.0f;
    savedEmptyValues(savedGreen, savedBlue);
    TEST_ASSERT_TRUE(savedGreen != savedBlue);
    click(PIN_BTN_BACK);
    click(PIN_DPAD_OK);
    TEST_ASSERT_FALSE(g_cal.isActive());

    fake::probeGreen = 15000;
    fake::probeBlue = 8000;
    restartDevice();
    beginWizard();
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_PROBE, g_cal.step());
    advance(cfg::LCD_BOOT_SCREEN_MS);
    flushDisplay();
    TEST_ASSERT_TRUE(lcdLineContains(0, "LEERFELD GESICHERT"));
    TEST_ASSERT_TRUE(lcdLineContains(2, "OK=ALT"));
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_RESULT, g_cal.step());
    click(PIN_DPAD_OK);
    completeStrip();
    completeStrip();
    click(PIN_DPAD_OK);
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_SUMMARY_SAVE, g_cal.step());
    click(PIN_DPAD_OK);
    TEST_ASSERT_FLOAT_WITHIN(0.00001f, savedGreen, g_cal.currentProfile().rawCal.ev0Green);
    TEST_ASSERT_FLOAT_WITHIN(0.00001f, savedBlue, g_cal.currentProfile().rawCal.ev0Blue);
}

void test_saved_empty_values_can_be_replaced_by_a_new_measurement() {
    beginWizard();
    completeEmptyMeasurement();
    float oldGreen = 0.0f;
    float oldBlue = 0.0f;
    savedEmptyValues(oldGreen, oldBlue);
    g_cal.cancelWizard();

    fake::probeGreen = 15000;
    fake::probeBlue = 8000;
    beginWizard();
    completeEmptyMeasurement();
    float newGreen = 0.0f;
    float newBlue = 0.0f;
    savedEmptyValues(newGreen, newBlue);
    TEST_ASSERT_TRUE(oldGreen != newGreen);
    TEST_ASSERT_TRUE(oldBlue != newBlue);
}

void test_failed_empty_save_warns_and_retries_without_losing_old_values() {
    beginWizard();
    completeEmptyMeasurement();
    float oldGreen = 0.0f;
    float oldBlue = 0.0f;
    savedEmptyValues(oldGreen, oldBlue);

    fake::probeGreen = 15000;
    fake::probeBlue = 8000;
    fake_nvs::failWrite = true;
    click(PIN_BTN_PROBE);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_MEASURING, g_cal.step());
    advance(150);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_RESULT, g_cal.step());
    flushDisplay();
    TEST_ASSERT_TRUE(lcdLineContains(3, "NVS FEHLER OK=RETRY"));
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_RESULT, g_cal.step());
    float storedGreen = 0.0f;
    float storedBlue = 0.0f;
    savedEmptyValues(storedGreen, storedBlue);
    TEST_ASSERT_FLOAT_WITHIN(0.00001f, oldGreen, storedGreen);
    TEST_ASSERT_FLOAT_WITHIN(0.00001f, oldBlue, storedBlue);

    fake_nvs::failWrite = false;
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_RESULT, g_cal.step());
    savedEmptyValues(storedGreen, storedBlue);
    TEST_ASSERT_TRUE(oldGreen != storedGreen);
    TEST_ASSERT_TRUE(oldBlue != storedBlue);
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_EXPOSE_GREEN, g_cal.step());
}

void test_invalid_saved_empty_values_are_not_offered_or_deleted() {
    beginWizard();
    completeEmptyMeasurement();
    auto &bytes = fake_nvs::values["dukatimer:emptyField"];
    TEST_ASSERT_EQUAL_UINT32(12, bytes.size());
    const float invalid = std::numeric_limits<float>::quiet_NaN();
    std::memcpy(bytes.data(), &invalid, sizeof(invalid));
    g_cal.cancelWizard();
    restartDevice();

    beginWizard();
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_PROBE, g_cal.step());
    advance(cfg::LCD_BOOT_SCREEN_MS);
    flushDisplay();
    TEST_ASSERT_FALSE(lcdLineContains(0, "LEERFELD GESICHERT"));
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_PROBE, g_cal.step());
    TEST_ASSERT_EQUAL_UINT32(12, fake_nvs::values["dukatimer:emptyField"].size());
}

void test_failed_new_measurement_preserves_saved_empty_values() {
    beginWizard();
    completeEmptyMeasurement();
    float oldGreen = 0.0f;
    float oldBlue = 0.0f;
    savedEmptyValues(oldGreen, oldBlue);
    fake::probeAvailable = false;
    click(PIN_BTN_PROBE);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_MEASURING, g_cal.step());
    advance(150);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_PROBE, g_cal.step());
    float storedGreen = 0.0f;
    float storedBlue = 0.0f;
    savedEmptyValues(storedGreen, storedBlue);
    TEST_ASSERT_FLOAT_WITHIN(0.00001f, oldGreen, storedGreen);
    TEST_ASSERT_FLOAT_WITHIN(0.00001f, oldBlue, storedBlue);
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_RESULT, g_cal.step());
}

void test_empty_save_open_failure_stays_visible_until_retry() {
    beginWizard();
    beginEmptyMeasurement();
    fake_nvs::failOpen = true;
    advance(150);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_RESULT, g_cal.step());
    advance(cfg::NOTICE_MS + 1);
    flushDisplay();
    TEST_ASSERT_TRUE(lcdLineContains(3, "NVS FEHLER OK=RETRY"));
    TEST_ASSERT_TRUE(fake_nvs::values.find("dukatimer:emptyField") == fake_nvs::values.end());

    fake_nvs::failOpen = false;
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_RESULT, g_cal.step());
    float green = 0.0f;
    float blue = 0.0f;
    savedEmptyValues(green, blue);
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_EXPOSE_GREEN, g_cal.step());
}

void test_saved_empty_wrong_version_is_not_used_or_deleted() {
    beginWizard();
    completeEmptyMeasurement();
    auto &bytes = fake_nvs::values["dukatimer:emptyField"];
    TEST_ASSERT_EQUAL_UINT32(12, bytes.size());
    const uint32_t wrongVersion = 2;
    std::memcpy(bytes.data() + 2 * sizeof(float), &wrongVersion, sizeof(wrongVersion));
    g_cal.cancelWizard();
    restartDevice();

    beginWizard();
    click(PIN_DPAD_OK);
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_EMPTY_PROBE, g_cal.step());
    TEST_ASSERT_EQUAL_UINT32(12, fake_nvs::values["dukatimer:emptyField"].size());
    TEST_ASSERT_EQUAL_MEMORY(&wrongVersion,
                             fake_nvs::values["dukatimer:emptyField"].data() + 2 * sizeof(float),
                             sizeof(wrongVersion));
}

void createCalibratedProfile() {
    reachGreenInput();
    click(PIN_DPAD_OK);
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(CAL_STEP_SUMMARY_SAVE, g_cal.step());
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL_UINT8(1, g_cal.activeSlot());
}

void test_idle_profile_switch_immediately_recalculates_measured_values() {
    createCalibratedProfile();
    const PaperProfile calibrated = g_cal.activeProfile();
    g_densito.cycleSlot(-1);
    TEST_ASSERT_TRUE(g_densito.addSample(9.0f));
    g_densito.cycleSlot(-1);
    TEST_ASSERT_TRUE(g_densito.addSample(6.0f));
    g_params.grade = GRADE_1_5;
    g_params.baseTimeMs = 31000;
    g_params.fstopOffset = 1.0f;
    g_densDirty = true;

    DensitometryResult expected{};
    TEST_ASSERT_TRUE(g_densito.evaluate(kDefaultProfile, g_params.grade, expected));
    TEST_ASSERT_TRUE(expected.gradeChanged);
    TEST_ASSERT_NOT_EQUAL(g_params.baseTimeMs, expected.baseTimeMs);
    click(PIN_DPAD_UP);
    TEST_ASSERT_EQUAL_UINT8(0, g_cal.activeSlot());
    TEST_ASSERT_EQUAL_UINT32(expected.baseTimeMs, g_params.baseTimeMs);
    TEST_ASSERT_EQUAL(expected.grade, g_params.grade);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.0f, g_params.fstopOffset);
    TEST_ASSERT_FALSE(g_densDirty);

    TEST_ASSERT_TRUE(g_densito.evaluate(calibrated, g_params.grade, expected));
    click(PIN_DPAD_DOWN);
    TEST_ASSERT_EQUAL_UINT8(1, g_cal.activeSlot());
    TEST_ASSERT_EQUAL_UINT32(expected.baseTimeMs, g_params.baseTimeMs);
    TEST_ASSERT_EQUAL(expected.grade, g_params.grade);
    TEST_ASSERT_FALSE(g_densDirty);
}

void test_idle_profile_switch_without_samples_preserves_parameters() {
    createCalibratedProfile();
    g_params.grade = GRADE_3_0;
    g_params.baseTimeMs = 23000;
    g_params.fstopOffset = 0.5f;
    click(PIN_DPAD_UP);
    TEST_ASSERT_EQUAL_UINT8(0, g_cal.activeSlot());
    TEST_ASSERT_EQUAL_UINT32(23000, g_params.baseTimeMs);
    TEST_ASSERT_EQUAL(GRADE_3_0, g_params.grade);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.5f, g_params.fstopOffset);
    TEST_ASSERT_FALSE(g_densDirty);
}

void test_unavailable_profile_switch_does_not_recalculate() {
    TEST_ASSERT_TRUE(g_densito.addSample(6.0f));
    g_params.baseTimeMs = 23000;
    g_params.fstopOffset = 0.5f;
    g_densDirty = true;
    click(PIN_DPAD_DOWN);
    TEST_ASSERT_EQUAL_UINT8(0, g_cal.activeSlot());
    TEST_ASSERT_EQUAL_UINT32(23000, g_params.baseTimeMs);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.5f, g_params.fstopOffset);
    TEST_ASSERT_TRUE(g_densDirty);
}

void addShadowAndHighlight(Densitometer &densito, float shadowEv, float highlightEv) {
    densito.cycleSlot(-1);
    TEST_ASSERT_EQUAL(SLOT_SHADOW, densito.activeSlot());
    TEST_ASSERT_TRUE(densito.addSample(shadowEv));
    densito.cycleSlot(-1);
    TEST_ASSERT_EQUAL(SLOT_HIGHLIGHT, densito.activeSlot());
    TEST_ASSERT_TRUE(densito.addSample(highlightEv));
}

void test_nonpositive_contrast_keeps_grade_in_densitometer() {
    const float shadowValues[] = {5.0f, nextafterf(6.0f, -INFINITY), 6.0f};
    for (float shadow : shadowValues) {
        Densitometer densito;
        addShadowAndHighlight(densito, shadow, 6.0f);
        DensitometryResult result{};
        TEST_ASSERT_TRUE(densito.evaluate(kDefaultProfile, GRADE_1_5, result));
        TEST_ASSERT_EQUAL_UINT8(1, result.fallNumber);
        TEST_ASSERT_TRUE(result.deltaEv <= 0.0f);
        TEST_ASSERT_FALSE(result.gradeChanged);
        TEST_ASSERT_EQUAL(GRADE_1_5, result.grade);
        const float zonesPerEv = cfg::DENSITO_ZONE_SPAN_REF / kDefaultProfile.grades[GRADE_1_5].rangeEv;
        const float expectedTime = calibration::anchorTimeMs(kDefaultProfile, GRADE_1_5, 6.0f,
                                                             cfg::DEFAULT_ZONE_HIGHLIGHT, zonesPerEv);
        TEST_ASSERT_EQUAL_UINT32(static_cast<uint32_t>(expectedTime + 0.5f), result.baseTimeMs);
    }
}

void test_smallest_positive_contrast_still_selects_grade() {
    Densitometer densito;
    addShadowAndHighlight(densito, nextafterf(6.0f, INFINITY), 6.0f);
    DensitometryResult result{};
    TEST_ASSERT_TRUE(densito.evaluate(kDefaultProfile, GRADE_1_5, result));
    TEST_ASSERT_TRUE(result.deltaEv > 0.0f);
    TEST_ASSERT_TRUE(result.gradeChanged);
}

void test_grade_selection_uses_seven_zone_reference_span() {
    Densitometer densito;
    const GradeIndex expectedGrade = GRADE_1_5;
    const float requiredRange = kDefaultProfile.grades[expectedGrade].rangeEv;
    const float measuredContrast = requiredRange * 6.0f / cfg::DENSITO_ZONE_SPAN_REF;
    addShadowAndHighlight(densito, 6.0f + measuredContrast, 6.0f);

    DensitometryResult result{};
    TEST_ASSERT_TRUE(densito.evaluate(kDefaultProfile, GRADE_2_0, result));
    TEST_ASSERT_TRUE(result.gradeChanged);
    TEST_ASSERT_EQUAL(expectedGrade, result.grade);
}

void test_invalid_contrast_warns_on_idle_display_and_expires() {
    addShadowAndHighlight(g_densito, 5.0f, 7.0f);
    g_params.grade = GRADE_1_5;
    g_params.fstopOffset = 1.0f;
    advance(cfg::LCD_BOOT_SCREEN_MS + 1);
    click(PIN_DPAD_OK);
    TEST_ASSERT_EQUAL(GRADE_1_5, g_params.grade);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.0f, g_params.fstopOffset);
    flushDisplay();
    TEST_ASSERT_TRUE(lcdLineContains(2, "S/L VERTAUSCHT?"));
    TEST_ASSERT_TRUE(lcdLineContains(3, "G:1.5"));
    advance(cfg::NOTICE_MS + 1);
    flushDisplay();
    TEST_ASSERT_FALSE(lcdLineContains(2, "S/L VERTAUSCHT?"));
}

void test_equal_contrast_warns_without_changing_grade() {
    addShadowAndHighlight(g_densito, 6.0f, 6.0f);
    g_params.grade = GRADE_2_5;
    g_params.timeMode = TIME_MODE_SECONDS;
    advance(cfg::LCD_BOOT_SCREEN_MS + 1);
    click(PIN_DPAD_OK);
    flushDisplay();
    TEST_ASSERT_EQUAL(GRADE_2_5, g_params.grade);
    TEST_ASSERT_TRUE(lcdLineContains(2, "S/L VERTAUSCHT?"));
    TEST_ASSERT_TRUE(lcdLineContains(3, "[SEK]"));
}

void test_positive_contrast_still_selects_grade_without_warning() {
    addShadowAndHighlight(g_densito, 9.0f, 6.0f);
    g_params.grade = GRADE_1_5;
    DensitometryResult expected{};
    TEST_ASSERT_TRUE(g_densito.evaluate(kDefaultProfile, g_params.grade, expected));
    TEST_ASSERT_TRUE(expected.gradeChanged);
    TEST_ASSERT_NOT_EQUAL(g_params.grade, expected.grade);
    advance(cfg::LCD_BOOT_SCREEN_MS + 1);
    click(PIN_DPAD_OK);
    flushDisplay();
    TEST_ASSERT_EQUAL(expected.grade, g_params.grade);
    TEST_ASSERT_FALSE(lcdLineContains(2, "S/L VERTAUSCHT?"));
}

void test_invalid_contrast_warns_after_profile_switch() {
    createCalibratedProfile();
    addShadowAndHighlight(g_densito, 5.0f, 7.0f);
    g_params.grade = GRADE_1_5;
    click(PIN_DPAD_UP);
    flushDisplay();
    TEST_ASSERT_EQUAL_UINT8(0, g_cal.activeSlot());
    TEST_ASSERT_EQUAL(GRADE_1_5, g_params.grade);
    TEST_ASSERT_TRUE(lcdLineContains(2, "S/L VERTAUSCHT?"));
}

void test_invalid_contrast_warns_when_leaving_focus_for_red() {
    addShadowAndHighlight(g_densito, 5.0f, 7.0f);
    g_params.grade = GRADE_1_5;
    advance(cfg::LCD_BOOT_SCREEN_MS + 1);
    fake::pins[PIN_SW_FOCUS] = LOW;
    advance(cfg::DEBOUNCE_MS + 1);
    TEST_ASSERT_EQUAL(STATE_ENLARGER_FOCUS, g_engine.getState());
    g_densDirty = true;
    fake::pins[PIN_SW_FOCUS] = HIGH;
    fake::pins[PIN_SW_SAFELIGHT] = LOW;
    advance(cfg::DEBOUNCE_MS + 1);
    TEST_ASSERT_EQUAL(STATE_ENLARGER_SAFE_RED, g_engine.getState());
    flushDisplay();
    TEST_ASSERT_EQUAL(GRADE_1_5, g_params.grade);
    TEST_ASSERT_TRUE(lcdLineContains(1, "S/L VERTAUSCHT?"));
}

void test_invalid_contrast_warns_when_leaving_focus_for_idle() {
    addShadowAndHighlight(g_densito, 5.0f, 7.0f);
    g_params.grade = GRADE_1_5;
    advance(cfg::LCD_BOOT_SCREEN_MS + 1);
    fake::pins[PIN_SW_FOCUS] = LOW;
    advance(cfg::DEBOUNCE_MS + 1);
    TEST_ASSERT_EQUAL(STATE_ENLARGER_FOCUS, g_engine.getState());
    g_densDirty = true;
    fake::pins[PIN_SW_FOCUS] = HIGH;
    advance(cfg::DEBOUNCE_MS + 1);
    flushDisplay();
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    TEST_ASSERT_EQUAL(GRADE_1_5, g_params.grade);
    TEST_ASSERT_FALSE(g_densDirty);
    TEST_ASSERT_TRUE(lcdLineContains(2, "S/L VERTAUSCHT?"));
}

void test_single_measurement_does_not_show_contrast_warning() {
    TEST_ASSERT_TRUE(g_densito.addSample(6.0f));
    g_params.grade = GRADE_1_5;
    advance(cfg::LCD_BOOT_SCREEN_MS + 1);
    click(PIN_DPAD_OK);
    flushDisplay();
    TEST_ASSERT_EQUAL(GRADE_1_5, g_params.grade);
    TEST_ASSERT_FALSE(lcdLineContains(2, "S/L VERTAUSCHT?"));
}

void assertCompleteExposureScreen() {
    TEST_ASSERT_TRUE(lcdLineContains(0, "** BELICHTUNG **"));
    TEST_ASSERT_TRUE(lcdLineContains(1, "G:2.0"));
    TEST_ASSERT_TRUE(lcdLineContains(1, "10.0s"));
    TEST_ASSERT_TRUE(lcdLineContains(2, "Rest:"));
    TEST_ASSERT_TRUE(lcdLineContains(3, "F3:"));
}

void test_exposure_screen_is_complete_when_light_starts() {
    advance(cfg::LCD_BOOT_SCREEN_MS + 1);
    flushDisplay();
    click(PIN_BTN_START);
    TEST_ASSERT_EQUAL(STATE_EXPOSE, g_engine.getState());
    assertCompleteExposureScreen();
}

void test_exposure_screen_is_complete_when_resuming() {
    advance(cfg::LCD_BOOT_SCREEN_MS + 1);
    click(PIN_BTN_START);
    click(PIN_BTN_START);
    TEST_ASSERT_EQUAL(STATE_PAUSED, g_engine.getState());
    flushDisplay();
    TEST_ASSERT_TRUE(lcdLineContains(0, "** PAUSIERT **"));
    click(PIN_BTN_START);
    TEST_ASSERT_EQUAL(STATE_EXPOSE, g_engine.getState());
    assertCompleteExposureScreen();
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_boot_screen_shows_beta_version);
    RUN_TEST(test_boot_screen_keeps_probe_warning_with_beta_version);
    RUN_TEST(test_system_info_shows_beta_version);
    RUN_TEST(test_serial_banner_shows_beta_version);
    RUN_TEST(test_white_room_light_keeps_menu_and_input_steps_active);
    RUN_TEST(test_white_room_light_keeps_setup_submenus_active);
    RUN_TEST(test_white_room_light_blocks_entry_to_light_sensitive_step);
    RUN_TEST(test_invalid_room_switch_is_treated_as_white);
    RUN_TEST(test_white_room_light_aborts_empty_measurement);
    RUN_TEST(test_focus_flash_interlock_aborts_green_and_keeps_head_dark);
    RUN_TEST(test_focus_flash_interlock_aborts_blue_and_keeps_head_dark);
    RUN_TEST(test_interrupted_focus_measurement_does_not_store_a_sample);
    RUN_TEST(test_calibration_head_interlock_aborts_active_flash);
    RUN_TEST(test_calibration_room_interlock_aborts_active_flash);
    RUN_TEST(test_simulated_focus_allows_flash_but_physical_movement_aborts);
    RUN_TEST(test_flash_without_interlock_is_rejected);
    RUN_TEST(test_white_room_light_aborts_running_strip_exposure);
    RUN_TEST(test_white_room_light_aborts_running_dose_reference);
    RUN_TEST(test_head_switch_still_aborts_in_input_step);
    RUN_TEST(test_back_prompt_can_be_declined_without_losing_input);
    RUN_TEST(test_back_prompt_remains_visible_until_confirmed);
    RUN_TEST(test_head_switch_still_aborts_while_back_prompt_is_shown);
    RUN_TEST(test_back_navigation_in_later_input_steps_is_unchanged);
    RUN_TEST(test_down_long_still_cancels_during_back_prompt);
    RUN_TEST(test_empty_values_are_offered_after_abort_and_restart);
    RUN_TEST(test_saved_empty_values_can_be_replaced_by_a_new_measurement);
    RUN_TEST(test_failed_empty_save_warns_and_retries_without_losing_old_values);
    RUN_TEST(test_invalid_saved_empty_values_are_not_offered_or_deleted);
    RUN_TEST(test_failed_new_measurement_preserves_saved_empty_values);
    RUN_TEST(test_empty_save_open_failure_stays_visible_until_retry);
    RUN_TEST(test_saved_empty_wrong_version_is_not_used_or_deleted);
    RUN_TEST(test_idle_profile_switch_immediately_recalculates_measured_values);
    RUN_TEST(test_idle_profile_switch_without_samples_preserves_parameters);
    RUN_TEST(test_unavailable_profile_switch_does_not_recalculate);
    RUN_TEST(test_nonpositive_contrast_keeps_grade_in_densitometer);
    RUN_TEST(test_smallest_positive_contrast_still_selects_grade);
    RUN_TEST(test_grade_selection_uses_seven_zone_reference_span);
    RUN_TEST(test_invalid_contrast_warns_on_idle_display_and_expires);
    RUN_TEST(test_equal_contrast_warns_without_changing_grade);
    RUN_TEST(test_positive_contrast_still_selects_grade_without_warning);
    RUN_TEST(test_invalid_contrast_warns_after_profile_switch);
    RUN_TEST(test_invalid_contrast_warns_when_leaving_focus_for_red);
    RUN_TEST(test_invalid_contrast_warns_when_leaving_focus_for_idle);
    RUN_TEST(test_single_measurement_does_not_show_contrast_warning);
    RUN_TEST(test_exposure_screen_is_complete_when_light_starts);
    RUN_TEST(test_exposure_screen_is_complete_when_resuming);
    return UNITY_END();
}

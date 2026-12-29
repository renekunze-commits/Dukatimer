#include <unity.h>
#include <algorithm>

#include "InputManager.h"
#include "config.h"
#include "pins.h"
#include "DefaultProfile.h"
// The UI handlers live in the firmware's anonymous namespace.
#include "main.cpp"

void setUp() {
    fake::now = 0;
    fake::color = 0;
    fake::sensorAvailable = false;
    fake::sensorReady = false;
    std::fill(fake::pins, fake::pins + 64, HIGH);
    std::fill(fake::pinModes, fake::pinModes + 64, 0);
    std::fill(fake::interruptHandlers, fake::interruptHandlers + 64, nullptr);
    std::fill(fake::interruptArgs, fake::interruptArgs + 64, nullptr);
    g_input = InputManager{};
    g_engine = ExposureEngine{};
    g_params = {cfg::DEFAULT_EXPOSURE_MS, 0.0f, cfg::DEFAULT_FSTOP_STEP,
                cfg::DEFAULT_GRADE, 0, TIME_MODE_FSTOP};
    g_measureMode = false;
}

void tearDown() {}

void sample(InputManager &input, uint32_t now, uint8_t pin, uint8_t level) {
    fake::now = now;
    fake::pins[pin] = level;
    input.update();
}

void assertNoButtonEvents(const InputManager &input) {
    for (uint8_t i = 0; i < BTN_COUNT; ++i) {
        const ButtonId button = static_cast<ButtonId>(i);
        TEST_ASSERT_FALSE(input.wasButtonPressed(button));
        TEST_ASSERT_FALSE(input.wasButtonReleased(button));
        TEST_ASSERT_FALSE(input.wasButtonShortPressed(button));
        TEST_ASSERT_FALSE(input.wasButtonLongPressed(button));
    }
}

void encoderEdge(InputManager &input, uint8_t pin, uint8_t level) {
    TEST_ASSERT_TRUE(fake::interruptHandlers[pin] != nullptr);
    fake::pins[pin] = level;
    fake::interruptHandlers[pin](fake::interruptArgs[pin]);
    fake::now += cfg::DEBOUNCE_MS + 1;
    input.update();
    assertNoButtonEvents(input);
}

void test_encoders_use_only_ab_interrupts_and_keep_rotation() {
    InputManager input;
    TEST_ASSERT_TRUE(input.init());
    for (uint8_t pin = 0; pin < 64; ++pin) {
        const bool encoderPin = pin == PIN_ENC_TIME_A || pin == PIN_ENC_TIME_B ||
                                pin == PIN_ENC_GRADE_A || pin == PIN_ENC_GRADE_B;
        TEST_ASSERT_EQUAL(encoderPin, fake::interruptHandlers[pin] != nullptr);
        if (encoderPin) {
            TEST_ASSERT_EQUAL_UINT8(INPUT_PULLUP, fake::pinModes[pin]);
        }
    }

    encoderEdge(input, PIN_ENC_TIME_A, LOW);
    encoderEdge(input, PIN_ENC_TIME_B, LOW);
    encoderEdge(input, PIN_ENC_TIME_A, HIGH);
    encoderEdge(input, PIN_ENC_TIME_B, HIGH);
    encoderEdge(input, PIN_ENC_GRADE_B, LOW);
    encoderEdge(input, PIN_ENC_GRADE_A, LOW);
    encoderEdge(input, PIN_ENC_GRADE_B, HIGH);
    encoderEdge(input, PIN_ENC_GRADE_A, HIGH);

    const int16_t stepsPerCycle = 4 / cfg::ENC_TICKS_PER_DETENT;
    TEST_ASSERT_EQUAL_INT16(cfg::ENC_TIME_INVERT ? -stepsPerCycle : stepsPerCycle,
                            input.getTimeEncoderDelta());
    TEST_ASSERT_EQUAL_INT16(cfg::ENC_GRADE_INVERT ? stepsPerCycle : -stepsPerCycle,
                            input.getGradeEncoderDelta());
    TEST_ASSERT_EQUAL_INT16(0, input.getTimeEncoderDelta());
    TEST_ASSERT_EQUAL_INT16(0, input.getGradeEncoderDelta());
}

void test_detent_rounding_is_symmetric_in_both_directions() {
    InputManager input;
    TEST_ASSERT_TRUE(input.init());
    auto *encoder = static_cast<QuadratureEncoder *>(fake::interruptArgs[PIN_ENC_TIME_B]);
    TEST_ASSERT_NOT_NULL(encoder);
    TEST_ASSERT_NOT_NULL(fake::interruptHandlers[PIN_ENC_TIME_B]);
    constexpr int32_t k = cfg::ENC_TICKS_PER_DETENT;

    for (int32_t ticks = -2 * k; ticks <= 2 * k; ++ticks) {
        const int32_t magnitude = ticks < 0 ? -ticks : ticks;
        const int32_t rounded = ((magnitude + k / 2) / k) * k;
        const int32_t expected = ticks < 0 ? -rounded : rounded;
        encoder->ticks = ticks - 1;
        encoder->prev = 0x02;
        fake::pins[PIN_ENC_TIME_A] = HIGH;
        fake::pins[PIN_ENC_TIME_B] = HIGH;
        fake::interruptHandlers[PIN_ENC_TIME_B](encoder);
        TEST_ASSERT_EQUAL_INT32(expected, encoder->ticks);
        TEST_ASSERT_EQUAL_INT16(cfg::ENC_TIME_INVERT ? -expected / k : expected / k,
                                input.getTimeEncoderDelta());
    }
}

void test_fstop_short_press_is_reported_only_on_release() {
    InputManager input;
    TEST_ASSERT_TRUE(input.init());
    TEST_ASSERT_EQUAL_UINT32(600, cfg::LONG_PRESS_MS);

    sample(input, 20, PIN_BTN_FSTOP, LOW);
    TEST_ASSERT_TRUE(input.wasButtonPressed(BTN_FSTOP));
    TEST_ASSERT_FALSE(input.wasButtonShortPressed(BTN_FSTOP));
    TEST_ASSERT_FALSE(input.wasButtonLongPressed(BTN_FSTOP));

    sample(input, 20 + cfg::LONG_PRESS_MS - 1, PIN_BTN_FSTOP, HIGH);
    TEST_ASSERT_TRUE(input.wasButtonShortPressed(BTN_FSTOP));
    TEST_ASSERT_FALSE(input.wasButtonLongPressed(BTN_FSTOP));
    input.update();
    TEST_ASSERT_FALSE(input.wasButtonShortPressed(BTN_FSTOP));
}

void test_fstop_long_press_fires_at_600ms_without_release_click() {
    InputManager input;
    TEST_ASSERT_TRUE(input.init());
    sample(input, 20, PIN_BTN_FSTOP, LOW);

    sample(input, 20 + cfg::LONG_PRESS_MS - 1, PIN_BTN_FSTOP, LOW);
    TEST_ASSERT_FALSE(input.wasButtonLongPressed(BTN_FSTOP));
    sample(input, 20 + cfg::LONG_PRESS_MS, PIN_BTN_FSTOP, LOW);
    TEST_ASSERT_TRUE(input.wasButtonLongPressed(BTN_FSTOP));
    TEST_ASSERT_FALSE(input.wasButtonShortPressed(BTN_FSTOP));
    input.update();
    TEST_ASSERT_FALSE(input.wasButtonLongPressed(BTN_FSTOP));

    sample(input, 20 + cfg::LONG_PRESS_MS + cfg::DEBOUNCE_MS, PIN_BTN_FSTOP, HIGH);
    TEST_ASSERT_FALSE(input.wasButtonShortPressed(BTN_FSTOP));
    TEST_ASSERT_FALSE(input.wasButtonLongPressed(BTN_FSTOP));
}

void test_fstop_released_at_threshold_is_long_even_without_intermediate_poll() {
    InputManager input;
    TEST_ASSERT_TRUE(input.init());
    sample(input, 20, PIN_BTN_FSTOP, LOW);
    sample(input, 20 + cfg::LONG_PRESS_MS, PIN_BTN_FSTOP, HIGH);
    TEST_ASSERT_TRUE(input.wasButtonLongPressed(BTN_FSTOP));
    TEST_ASSERT_FALSE(input.wasButtonShortPressed(BTN_FSTOP));
    input.update();
    TEST_ASSERT_FALSE(input.wasButtonLongPressed(BTN_FSTOP));
}

void test_fstop_long_press_remains_correct_across_millis_wrap() {
    fake::now = UINT32_MAX - 100;
    InputManager input;
    TEST_ASSERT_TRUE(input.init());
    const uint32_t started = fake::now + cfg::DEBOUNCE_MS;
    sample(input, started, PIN_BTN_FSTOP, LOW);
    sample(input, started + cfg::LONG_PRESS_MS, PIN_BTN_FSTOP, LOW);
    TEST_ASSERT_TRUE(input.wasButtonLongPressed(BTN_FSTOP));
    sample(input, started + cfg::LONG_PRESS_MS + cfg::DEBOUNCE_MS, PIN_BTN_FSTOP, HIGH);
    TEST_ASSERT_FALSE(input.wasButtonShortPressed(BTN_FSTOP));
    TEST_ASSERT_FALSE(input.wasButtonLongPressed(BTN_FSTOP));
}

void test_fstop_held_at_boot_is_ignored_until_next_press() {
    fake::pins[PIN_BTN_FSTOP] = LOW;
    InputManager input;
    TEST_ASSERT_TRUE(input.init());

    sample(input, cfg::LONG_PRESS_MS, PIN_BTN_FSTOP, LOW);
    TEST_ASSERT_FALSE(input.wasButtonLongPressed(BTN_FSTOP));
    sample(input, cfg::LONG_PRESS_MS + cfg::DEBOUNCE_MS, PIN_BTN_FSTOP, HIGH);
    TEST_ASSERT_FALSE(input.wasButtonShortPressed(BTN_FSTOP));
    TEST_ASSERT_FALSE(input.wasButtonLongPressed(BTN_FSTOP));

    sample(input, cfg::LONG_PRESS_MS + 2 * cfg::DEBOUNCE_MS, PIN_BTN_FSTOP, LOW);
    TEST_ASSERT_TRUE(input.wasButtonPressed(BTN_FSTOP));
    sample(input, cfg::LONG_PRESS_MS + 3 * cfg::DEBOUNCE_MS, PIN_BTN_FSTOP, HIGH);
    TEST_ASSERT_TRUE(input.wasButtonShortPressed(BTN_FSTOP));
}

void test_zero_is_an_independent_front_button() {
    InputManager input;
    TEST_ASSERT_TRUE(input.init());

    sample(input, 20, PIN_BTN_ZERO_EV, LOW);
    TEST_ASSERT_TRUE(input.wasButtonPressed(BTN_ZERO));
    TEST_ASSERT_FALSE(input.wasButtonPressed(BTN_FSTOP));
    TEST_ASSERT_EQUAL_INT16(0, input.getTimeEncoderDelta());
    TEST_ASSERT_EQUAL_INT16(0, input.getGradeEncoderDelta());

    sample(input, 20 + cfg::DEBOUNCE_MS, PIN_BTN_ZERO_EV, HIGH);
    TEST_ASSERT_TRUE(input.wasButtonShortPressed(BTN_ZERO));
    TEST_ASSERT_FALSE(input.wasButtonShortPressed(BTN_FSTOP));
}

void initControls() {
    TEST_ASSERT_TRUE(g_input.init());
    TEST_ASSERT_TRUE(g_engine.init());
}

void sampleControls(uint32_t now, uint8_t pin, uint8_t level) {
    sample(g_input, now, pin, level);
    handleEncoders();
    handleButtons();
}

void test_front_buttons_preserve_step_rotation_and_zero_actions() {
    initControls();
    sampleControls(20, PIN_BTN_FSTOP, LOW);
    TEST_ASSERT_EQUAL(STEP_1_6, g_params.stepSize);
    sampleControls(120, PIN_BTN_FSTOP, HIGH);
    TEST_ASSERT_EQUAL(STEP_1_3, g_params.stepSize);

    encoderEdge(g_input, PIN_ENC_TIME_A, LOW);
    encoderEdge(g_input, PIN_ENC_TIME_B, LOW);
    encoderEdge(g_input, PIN_ENC_TIME_A, HIGH);
    encoderEdge(g_input, PIN_ENC_TIME_B, HIGH);
    handleEncoders();
    TEST_ASSERT_FLOAT_WITHIN(0.001f, cfg::ENC_TIME_INVERT ? -1.0f / 3.0f : 1.0f / 3.0f,
                             g_params.fstopOffset);

    encoderEdge(g_input, PIN_ENC_GRADE_B, LOW);
    encoderEdge(g_input, PIN_ENC_GRADE_A, LOW);
    encoderEdge(g_input, PIN_ENC_GRADE_B, HIGH);
    encoderEdge(g_input, PIN_ENC_GRADE_A, HIGH);
    handleEncoders();
    TEST_ASSERT_EQUAL(cfg::ENC_GRADE_INVERT ? GRADE_2_5 : GRADE_1_5, g_params.grade);

    sampleControls(fake::now + cfg::DEBOUNCE_MS, PIN_BTN_ZERO_EV, LOW);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, g_params.fstopOffset);
    TEST_ASSERT_EQUAL(STEP_1_3, g_params.stepSize);
}

void test_front_fstop_long_toggles_mode_without_an_extra_short_action() {
    initControls();
    g_params.fstopOffset = 1.0f;
    sampleControls(20, PIN_BTN_FSTOP, LOW);
    sampleControls(20 + cfg::LONG_PRESS_MS, PIN_BTN_FSTOP, LOW);
    TEST_ASSERT_EQUAL(TIME_MODE_SECONDS, g_params.timeMode);
    TEST_ASSERT_EQUAL_UINT32(20000, g_params.baseTimeMs);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, g_params.fstopOffset);

    sampleControls(20 + cfg::LONG_PRESS_MS + cfg::DEBOUNCE_MS, PIN_BTN_FSTOP, HIGH);
    TEST_ASSERT_EQUAL_UINT32(20000, g_params.baseTimeMs);
    TEST_ASSERT_EQUAL(STEP_1_6, g_params.stepSize);

    sampleControls(20 + cfg::LONG_PRESS_MS + 2 * cfg::DEBOUNCE_MS, PIN_BTN_FSTOP, LOW);
    sampleControls(20 + cfg::LONG_PRESS_MS + 3 * cfg::DEBOUNCE_MS, PIN_BTN_FSTOP, HIGH);
    TEST_ASSERT_EQUAL_UINT32(cfg::DEFAULT_EXPOSURE_MS, g_params.baseTimeMs);
}

void test_front_fstop_released_at_threshold_toggles_mode() {
    initControls();
    sampleControls(20, PIN_BTN_FSTOP, LOW);
    sampleControls(20 + cfg::LONG_PRESS_MS, PIN_BTN_FSTOP, HIGH);
    TEST_ASSERT_EQUAL(TIME_MODE_SECONDS, g_params.timeMode);
    TEST_ASSERT_EQUAL(STEP_1_6, g_params.stepSize);
}

void test_fstop_cancels_burn_prompt_without_a_normal_short_action() {
    initControls();
    g_engine.startExposure(g_params, kDefaultProfile);
    fake::now += g_engine.getTargetMs();
    g_engine.update();
    TEST_ASSERT_EQUAL(STATE_BURN_WAIT, g_engine.getState());

    const uint32_t start = fake::now + cfg::DEBOUNCE_MS;
    sampleControls(start, PIN_BTN_FSTOP, LOW);
    TEST_ASSERT_EQUAL(STATE_IDLE, g_engine.getState());
    sampleControls(start + cfg::DEBOUNCE_MS, PIN_BTN_FSTOP, HIGH);
    TEST_ASSERT_EQUAL(STEP_1_6, g_params.stepSize);
    TEST_ASSERT_EQUAL(TIME_MODE_FSTOP, g_params.timeMode);

    sampleControls(start + 2 * cfg::DEBOUNCE_MS, PIN_BTN_FSTOP, LOW);
    sampleControls(start + 3 * cfg::DEBOUNCE_MS, PIN_BTN_FSTOP, HIGH);
    TEST_ASSERT_EQUAL(STEP_1_3, g_params.stepSize);
}

void test_front_fstop_short_still_changes_burn_step() {
    initControls();
    g_engine.startExposure(g_params, kDefaultProfile);
    fake::now += g_engine.getTargetMs();
    g_engine.update();
    TEST_ASSERT_EQUAL(STATE_BURN_WAIT, g_engine.getState());
    TEST_ASSERT_TRUE(g_engine.confirmBurn());
    TEST_ASSERT_EQUAL(STEP_1_6, g_engine.getBurnView().stepSize);

    const uint32_t start = fake::now + cfg::DEBOUNCE_MS;
    sampleControls(start, PIN_BTN_FSTOP, LOW);
    sampleControls(start + cfg::DEBOUNCE_MS, PIN_BTN_FSTOP, HIGH);
    TEST_ASSERT_EQUAL(STEP_1_3, g_engine.getBurnView().stepSize);
    TEST_ASSERT_EQUAL(STEP_1_6, g_params.stepSize);

    sampleControls(start + 2 * cfg::DEBOUNCE_MS, PIN_BTN_FSTOP, LOW);
    sampleControls(start + 2 * cfg::DEBOUNCE_MS + cfg::LONG_PRESS_MS, PIN_BTN_FSTOP, LOW);
    TEST_ASSERT_EQUAL(TIME_MODE_FSTOP, g_params.timeMode);
    sampleControls(start + 3 * cfg::DEBOUNCE_MS + cfg::LONG_PRESS_MS, PIN_BTN_FSTOP, HIGH);
    TEST_ASSERT_EQUAL(STEP_1_3, g_engine.getBurnView().stepSize);
    g_engine.abort();
    sampleControls(start + 4 * cfg::DEBOUNCE_MS + cfg::LONG_PRESS_MS, PIN_BTN_FSTOP, HIGH);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_encoders_use_only_ab_interrupts_and_keep_rotation);
    RUN_TEST(test_detent_rounding_is_symmetric_in_both_directions);
    RUN_TEST(test_fstop_short_press_is_reported_only_on_release);
    RUN_TEST(test_fstop_long_press_fires_at_600ms_without_release_click);
    RUN_TEST(test_fstop_released_at_threshold_is_long_even_without_intermediate_poll);
    RUN_TEST(test_fstop_long_press_remains_correct_across_millis_wrap);
    RUN_TEST(test_fstop_held_at_boot_is_ignored_until_next_press);
    RUN_TEST(test_zero_is_an_independent_front_button);
    RUN_TEST(test_front_buttons_preserve_step_rotation_and_zero_actions);
    RUN_TEST(test_front_fstop_long_toggles_mode_without_an_extra_short_action);
    RUN_TEST(test_front_fstop_released_at_threshold_toggles_mode);
    RUN_TEST(test_fstop_cancels_burn_prompt_without_a_normal_short_action);
    RUN_TEST(test_front_fstop_short_still_changes_burn_step);
    return UNITY_END();
}

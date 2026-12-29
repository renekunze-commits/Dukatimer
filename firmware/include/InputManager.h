#pragma once
/**
 * @file InputManager.h
 * @brief Non-blocking input layer: push buttons, toggle switches, 2 rotary encoders.
 *
 * - Buttons/switches: polling in update(), deterministic lockout debounce
 *   via millis() (cfg::DEBOUNCE_MS). All inputs switch to GND (INPUT_PULLUP).
 * - Rotary encoders: interrupt-driven quadrature state table on both edges of A/B.
 *   Invalid transitions (bounce) are discarded; at the detent (A=B=HIGH)
 *   the tick counter is resynchronized. cfg::ENC_TICKS_PER_DETENT ticks = 1 logical step.
 *   The encoder push buttons are not connected; FSTOP and ZERO are separate front buttons.
 * - No heap allocation, no FreeRTOS tasks.
 */

#include <Arduino.h>
#include <stdint.h>

/// Momentary push buttons (order = index into the internal tables).
enum ButtonId : uint8_t {
    BTN_DPAD_UP = 0, ///< 3x3 pad up
    BTN_DPAD_DOWN,   ///< 3x3 pad down
    BTN_DPAD_OK,     ///< 3x3 pad center
    BTN_DPAD_LEFT,   ///< 3x3 pad left
    BTN_DPAD_RIGHT,  ///< 3x3 pad right
    BTN_FSTOP,       ///< F-stop button (step size / time mode)
    BTN_CLEAR,       ///< Clear button
    BTN_BACK,        ///< Back button
    BTN_ZERO,        ///< offset zero button
    BTN_START,       ///< front start
    BTN_FOOT,        ///< external foot switch (J3)
    BTN_PROBE,       ///< easel probe measure button
    BTN_COUNT
};

/// Level-triggered toggle/rocker switches (LOW = on).
enum SwitchId : uint8_t {
    SW_FOCUS = 0,    ///< head switch up (GPIO 9)
    SW_SAFELIGHT,    ///< head switch down, electronic red (GPIO 10)
    SW_ROOM_RED,     ///< room switch red safelight (GPIO 11)
    SW_ROOM_WHITE,   ///< room switch white room light (GPIO 12)
    SW_COUNT
};

/// Position of the room switch (ON-OFF-ON).
enum RoomPos : uint8_t {
    ROOM_OFF = 0,    ///< center: no room light
    ROOM_WHITE,      ///< white room light (switched directly)
    ROOM_RED,        ///< red safelight via relay
    ROOM_INVALID     ///< both contacts LOW = wiring fault, treat as ROOM_WHITE
};

/// Internal state of a quadrature encoder (written by the ISR).
struct QuadratureEncoder {
    uint8_t          pinA;
    uint8_t          pinB;
    bool             invert;
    volatile uint8_t prev;  ///< last state (A<<1 | B)
    volatile int32_t ticks; ///< accumulated raw ticks not yet fetched
};

class InputManager {
public:
    /// Configures all GPIOs (INPUT_PULLUP), reads initial states and starts the encoder ISRs.
    /// @return false on invalid encoder pin; repeated calls are harmless (true).
    bool init();

    /// Must be called exactly once per loop() iteration.
    /// Clears the edge events of the previous cycle and generates new ones.
    void update();

    /// Step change of the time encoder since the last call (0 afterwards). CW = positive.
    int16_t getTimeEncoderDelta();
    /// Step change of the grade encoder since the last call (0 afterwards). CW = positive.
    int16_t getGradeEncoderDelta();

    /// true if the button was newly pressed in the current cycle (edge).
    bool wasButtonPressed(ButtonId btn) const;
    /// true if the button was released in the current cycle (edge).
    bool wasButtonReleased(ButtonId btn) const;
    /// Debounced static state of the button (true = pressed).
    bool isButtonDown(ButtonId btn) const;

    /// Separate short/long detection (valid only for the current cycle, exactly ONE event per press):
    ///  - LONG: held continuously >= cfg::LONG_PRESS_MS; fires immediately when the threshold is reached
    ///    (button still pressed). The later release generates no further event.
    ///  - SHORT: released before the threshold is reached.
    /// Buttons already held at boot generate no event.
    bool wasButtonShortPressed(ButtonId btn) const;
    bool wasButtonLongPressed(ButtonId btn) const;

    /// Debounced static switch state (true = on, pin LOW).
    bool isSwitchActive(SwitchId sw) const;
    /// true if the switch was toggled in the current cycle.
    bool wasSwitchChanged(SwitchId sw) const;

    /// Head light switch (3 positions ON-OFF-ON), based on the debounced pins.
    /// Mechanically, focus and red can never be active at the same time; on a wiring fault (both LOW)
    /// Focus and Red are both true and Center is false.
    bool isEnlargerSwitchFocus() const  { return isSwitchActive(SW_FOCUS); }      ///< GPIO 9 LOW
    bool isEnlargerSwitchRed() const    { return isSwitchActive(SW_SAFELIGHT); }  ///< GPIO 10 LOW
    bool isEnlargerSwitchCenter() const { return !isEnlargerSwitchFocus() && !isEnlargerSwitchRed(); }
    /// Room switch (3 positions ON-OFF-ON), based on the debounced pins GPIO 12 (white) / GPIO 11 (red).
    RoomPos getRoomPos() const;
    /// White light contact active (GPIO 12 LOW); includes the wiring fault ROOM_INVALID.
    bool isRoomlightSwitchOn() const    { return isSwitchActive(SW_ROOM_WHITE); }

private:
    struct Debounced {
        bool     active;        ///< debounced state (true = pin LOW)
        uint32_t lastChangeMs;  ///< time of the last accepted edge
    };

    /// Samples a pin; returns true if a new, debounced edge was accepted.
    static bool sample(uint8_t pin, Debounced &in, uint32_t nowMs);
    static int16_t takeSteps(QuadratureEncoder &enc);

    bool              m_initialized = false;

    Debounced         m_btn[BTN_COUNT] = {};
    Debounced         m_sw[SW_COUNT]   = {};
    uint16_t          m_btnPressed  = 0;   ///< bitmask, valid only for the current cycle
    uint16_t          m_btnReleased = 0;
    uint8_t           m_swChanged   = 0;

    uint32_t          m_pressStartMs[BTN_COUNT] = {};
    uint16_t          m_longFired   = 0;   ///< press still ongoing and has already fired/consumed its event
    uint16_t          m_shortEvt    = 0;   ///< valid only for the current cycle
    uint16_t          m_longEvt     = 0;

    QuadratureEncoder m_encTime{};
    QuadratureEncoder m_encGrade{};
};

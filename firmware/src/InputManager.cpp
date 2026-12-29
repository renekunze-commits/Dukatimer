/**
 * @file InputManager.cpp
 * @brief Implementation of the input layer (see InputManager.h).
 */

#include "InputManager.h"

#include "pins.h"
#include "config.h"

namespace {

static_assert(cfg::ENC_TICKS_PER_DETENT == 1 || cfg::ENC_TICKS_PER_DETENT == 2 ||
              cfg::ENC_TICKS_PER_DETENT == 4,
              "ENC_TICKS_PER_DETENT muss 1, 2 oder 4 sein");
static_assert(BTN_COUNT <= 16, "Tasterbitmaske ist 16 Bit breit");

constexpr uint8_t kButtonPins[BTN_COUNT] = {
    PIN_DPAD_UP, PIN_DPAD_DOWN, PIN_DPAD_OK, PIN_DPAD_LEFT, PIN_DPAD_RIGHT,
    PIN_BTN_FSTOP, PIN_BTN_CLEAR, PIN_BTN_BACK, PIN_BTN_ZERO_EV,
    PIN_BTN_START, PIN_BTN_FOOT, PIN_BTN_PROBE,
};

constexpr uint8_t kSwitchPins[SW_COUNT] = {
    PIN_SW_FOCUS, PIN_SW_SAFELIGHT, PIN_SW_ROOM_RED, PIN_SW_ROOM_WHITE,
};

/// Quadrature state table, index = (oldState << 2) | newState, state = (A << 1) | B.
/// Gray sequence for +1: 00 -> 10 -> 11 -> 01 -> 00 (A leads B). Invalid jumps = 0.
/// DRAM_ATTR: access from the ISR must not depend on the flash cache.
DRAM_ATTR const int8_t kQuadTable[16] = {
    /* 00->00 */  0, /* 00->01 */ -1, /* 00->10 */ +1, /* 00->11 */  0,
    /* 01->00 */ +1, /* 01->01 */  0, /* 01->10 */  0, /* 01->11 */ -1,
    /* 10->00 */ -1, /* 10->01 */  0, /* 10->10 */  0, /* 10->11 */ +1,
    /* 11->00 */  0, /* 11->01 */ +1, /* 11->10 */ -1, /* 11->11 */  0,
};

portMUX_TYPE g_encMux = portMUX_INITIALIZER_UNLOCKED;

void IRAM_ATTR encoderIsr(void *arg) {
    auto *enc = static_cast<QuadratureEncoder *>(arg);
    const uint8_t cur = static_cast<uint8_t>((digitalRead(enc->pinA) << 1) | digitalRead(enc->pinB));

    portENTER_CRITICAL_ISR(&g_encMux);
    int32_t t = enc->ticks + kQuadTable[(enc->prev << 2) | cur];
    if (cur == 0x03) {
        // Detent reached (A=B=HIGH): round to the next multiple of ticks per detent,
        // so that missed bounce transitions do not cause a permanent offset.
        constexpr int32_t k = cfg::ENC_TICKS_PER_DETENT;
        t = t >= 0 ? (t + k / 2) & ~(k - 1) : -((-t + k / 2) & ~(k - 1));
    }
    enc->ticks = t;
    enc->prev  = cur;
    portEXIT_CRITICAL_ISR(&g_encMux);
}

bool attachEncoder(QuadratureEncoder &enc, uint8_t pinA, uint8_t pinB, bool invert) {
    if (digitalPinToInterrupt(pinA) == NOT_AN_INTERRUPT ||
        digitalPinToInterrupt(pinB) == NOT_AN_INTERRUPT) {
        return false;
    }
    enc.pinA   = pinA;
    enc.pinB   = pinB;
    enc.invert = invert;
    enc.ticks  = 0;

    pinMode(pinA, INPUT_PULLUP);
    pinMode(pinB, INPUT_PULLUP);
    enc.prev = static_cast<uint8_t>((digitalRead(pinA) << 1) | digitalRead(pinB));

    attachInterruptArg(digitalPinToInterrupt(pinA), encoderIsr, &enc, CHANGE);
    attachInterruptArg(digitalPinToInterrupt(pinB), encoderIsr, &enc, CHANGE);
    return true;
}

}  // namespace

bool InputManager::init() {
    if (m_initialized) {
        return true;
    }

    const uint32_t now = millis();

    for (uint8_t i = 0; i < BTN_COUNT; ++i) {
        pinMode(kButtonPins[i], INPUT_PULLUP);
        m_btn[i].active       = (digitalRead(kButtonPins[i]) == LOW);
        m_btn[i].lastChangeMs = now - cfg::DEBOUNCE_MS;
        m_pressStartMs[i]     = now;
        if (m_btn[i].active) {
            m_longFired |= static_cast<uint16_t>(1u << i);  // held at boot: press consumed
        }
    }
    for (uint8_t i = 0; i < SW_COUNT; ++i) {
        pinMode(kSwitchPins[i], INPUT_PULLUP);
        m_sw[i].active       = (digitalRead(kSwitchPins[i]) == LOW);
        m_sw[i].lastChangeMs = now - cfg::DEBOUNCE_MS;
    }
    m_btnPressed = m_btnReleased = 0;
    m_swChanged  = 0;

    if (!attachEncoder(m_encTime, PIN_ENC_TIME_A, PIN_ENC_TIME_B, cfg::ENC_TIME_INVERT) ||
        !attachEncoder(m_encGrade, PIN_ENC_GRADE_A, PIN_ENC_GRADE_B, cfg::ENC_GRADE_INVERT)) {
        return false;
    }

    m_initialized = true;
    return true;
}

bool InputManager::sample(uint8_t pin, Debounced &in, uint32_t nowMs) {
    const bool raw = (digitalRead(pin) == LOW);
    // Lockout debounce: accept the edge immediately, then ignore for DEBOUNCE_MS.
    // Difference in uint32_t is overflow-safe.
    if (raw != in.active && (nowMs - in.lastChangeMs) >= cfg::DEBOUNCE_MS) {
        in.active       = raw;
        in.lastChangeMs = nowMs;
        return true;
    }
    return false;
}

void InputManager::update() {
    if (!m_initialized) {
        return;
    }
    const uint32_t now = millis();

    m_btnPressed = m_btnReleased = 0;
    m_swChanged  = 0;
    m_shortEvt = m_longEvt = 0;

    for (uint8_t i = 0; i < BTN_COUNT; ++i) {
        const uint16_t bit = static_cast<uint16_t>(1u << i);
        if (sample(kButtonPins[i], m_btn[i], now)) {
            if (m_btn[i].active) {
                m_btnPressed |= bit;
                m_pressStartMs[i] = now;
                m_longFired &= static_cast<uint16_t>(~bit);
            } else {
                m_btnReleased |= bit;
                if (!(m_longFired & bit)) {
                    // Even if the threshold was crossed between two polls, the press counts as LONG.
                    if (now - m_pressStartMs[i] >= cfg::LONG_PRESS_MS) {
                        m_longEvt |= bit;
                    } else {
                        m_shortEvt |= bit;
                    }
                }
                m_longFired &= static_cast<uint16_t>(~bit);
            }
        }
        if (m_btn[i].active && !(m_longFired & bit) && now - m_pressStartMs[i] >= cfg::LONG_PRESS_MS) {
            m_longFired |= bit;
            m_longEvt   |= bit;
        }
    }
    for (uint8_t i = 0; i < SW_COUNT; ++i) {
        if (sample(kSwitchPins[i], m_sw[i], now)) {
            m_swChanged |= static_cast<uint8_t>(1u << i);
        }
    }
}

int16_t InputManager::takeSteps(QuadratureEncoder &enc) {
    constexpr int32_t k = cfg::ENC_TICKS_PER_DETENT;

    portENTER_CRITICAL(&g_encMux);
    const int32_t steps = enc.ticks / k;   // integer division truncates toward 0
    enc.ticks -= steps * k;                // remaining ticks are kept for the next detent
    portEXIT_CRITICAL(&g_encMux);

    int32_t result = enc.invert ? -steps : steps;
    if (result > INT16_MAX) result = INT16_MAX;
    if (result < INT16_MIN) result = INT16_MIN;
    return static_cast<int16_t>(result);
}

int16_t InputManager::getTimeEncoderDelta()  { return m_initialized ? takeSteps(m_encTime)  : 0; }
int16_t InputManager::getGradeEncoderDelta() { return m_initialized ? takeSteps(m_encGrade) : 0; }

bool InputManager::wasButtonPressed(ButtonId btn) const {
    return btn < BTN_COUNT && (m_btnPressed & (1u << btn));
}

bool InputManager::wasButtonReleased(ButtonId btn) const {
    return btn < BTN_COUNT && (m_btnReleased & (1u << btn));
}

bool InputManager::isButtonDown(ButtonId btn) const {
    return btn < BTN_COUNT && m_btn[btn].active;
}

bool InputManager::wasButtonShortPressed(ButtonId btn) const {
    return btn < BTN_COUNT && (m_shortEvt & (1u << btn));
}

bool InputManager::wasButtonLongPressed(ButtonId btn) const {
    return btn < BTN_COUNT && (m_longEvt & (1u << btn));
}

bool InputManager::isSwitchActive(SwitchId sw) const {
    return sw < SW_COUNT && m_sw[sw].active;
}

bool InputManager::wasSwitchChanged(SwitchId sw) const {
    return sw < SW_COUNT && (m_swChanged & (1u << sw));
}

RoomPos InputManager::getRoomPos() const {
    const bool white = isSwitchActive(SW_ROOM_WHITE);
    const bool red   = isSwitchActive(SW_ROOM_RED);
    if (white && red) return ROOM_INVALID;
    if (white)        return ROOM_WHITE;
    if (red)          return ROOM_RED;
    return ROOM_OFF;
}

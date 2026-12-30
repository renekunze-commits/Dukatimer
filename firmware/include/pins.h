#pragma once
/**
 * @file pins.h
 * @brief GPIO assignment for the current dukaref board.
 *
 * GPIO 26..37 are occupied by flash/octal PSRAM and are not used.
 * GPIO 38/48 may be connected to the onboard RGB LED depending on the
 * DevKitC-1 revision; the LED is disconnected in hardware if needed.
 * GPIO 43/44 are UART0 TX/RX (ROM/bootloader log). The firmware does not
 * use UART0; Serial runs over USB-CDC (see check in main.cpp).
 */

#include <stdint.h>

// ---------------------------------------------------------------------------
// Rotary encoders (rotation only, to GND with internal PULLUP;
// encoder push buttons not connected)
// ---------------------------------------------------------------------------
constexpr uint8_t PIN_ENC_TIME_A    = 4;   ///< Encoder 1, Phase A
constexpr uint8_t PIN_ENC_TIME_B    = 5;   ///< Encoder 1, Phase B
constexpr uint8_t PIN_ENC_GRADE_A   = 6;   ///< Encoder 2, Phase A
constexpr uint8_t PIN_ENC_GRADE_B   = 7;   ///< Encoder 2, Phase B

// ---------------------------------------------------------------------------
// Front panel: 3x3 keypad and separate start button
// Matches the wired keypad verified with the 'i' monitor, not the schematic
// labels for LEFT/RIGHT/OK/FSTOP/CLEAR/BACK/ZERO.
// ---------------------------------------------------------------------------
constexpr uint8_t PIN_DPAD_UP       = 43;  ///< BTN_UP
constexpr uint8_t PIN_DPAD_DOWN     = 44;  ///< BTN_DOWN
constexpr uint8_t PIN_DPAD_LEFT     = 2;   ///< BTN_LEFT
constexpr uint8_t PIN_DPAD_RIGHT    = 1;   ///< BTN_RIGHT
constexpr uint8_t PIN_DPAD_OK       = 41;  ///< BTN_OK, center
constexpr uint8_t PIN_BTN_FSTOP     = 38;  ///< dedicated F-stop button
constexpr uint8_t PIN_BTN_CLEAR     = 42;  ///< dedicated Clear button
constexpr uint8_t PIN_BTN_BACK      = 39;  ///< dedicated Back button
constexpr uint8_t PIN_BTN_ZERO_EV   = 40;  ///< dedicated offset zero button
constexpr uint8_t PIN_BTN_START     = 48;  ///< separate front start

// ---------------------------------------------------------------------------
// External buttons and switches (to GND with internal PULLUP)
// ---------------------------------------------------------------------------
constexpr uint8_t PIN_BTN_PROBE     = 8;   ///< probe button, GX12
constexpr uint8_t PIN_BTN_FOOT      = 13;  ///< external foot switch, J3
constexpr uint8_t PIN_SW_FOCUS      = 9;   ///< head switch up: focus white
constexpr uint8_t PIN_SW_SAFELIGHT  = 10;  ///< head switch down: electronic red
constexpr uint8_t PIN_SW_ROOM_WHITE = 12;  ///< room switch: white room light (switched directly) -> exposure locked
constexpr uint8_t PIN_SW_ROOM_RED   = 11;  ///< room switch: red safelight (via SSR on GPIO 14)

// ---------------------------------------------------------------------------
// Actuators
// ---------------------------------------------------------------------------
// The board variant may define PIN_NEOPIXEL as a macro for the onboard LED.
#ifdef PIN_NEOPIXEL
#undef PIN_NEOPIXEL
#endif
constexpr uint8_t PIN_NEOPIXEL      = 47;  ///< WS2812B data line via 74AHCT125
constexpr uint8_t PIN_RELAY_LIGHT   = 14;  ///< SSR_TRIGGER; polarity in config.h
constexpr uint8_t PIN_BUZZER        = 21;  ///< piezo buzzer, PWM

// ---------------------------------------------------------------------------
// I2C buses
// ---------------------------------------------------------------------------
constexpr uint8_t PIN_I2C0_SDA      = 15;  ///< Display + TSL2591
constexpr uint8_t PIN_I2C0_SCL      = 16;
constexpr uint8_t PIN_I2C1_SDA      = 17;  ///< AS7341 chamber sensor
constexpr uint8_t PIN_I2C1_SCL      = 18;

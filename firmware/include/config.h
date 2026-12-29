#pragma once
/**
 * @file config.h
 * @brief Global configuration parameters of the Dukatimer.
 */

#include <stdint.h>
#include "types.h"

namespace cfg {

constexpr char FIRMWARE_VERSION[] = "0.1.0-beta.1";

// ---------------------------------------------------------------------------
// Serial interface
// ---------------------------------------------------------------------------
constexpr uint32_t SERIAL_BAUD        = 115200;

// ---------------------------------------------------------------------------
// I2C buses
// ---------------------------------------------------------------------------
constexpr uint32_t I2C0_FREQ_HZ       = 100000;  ///< bus 0: display + TSL2591
constexpr uint32_t I2C1_FREQ_HZ       = 400000;  ///< bus 1: AS7341 exclusive

constexpr uint8_t  I2C_ADDR_DISPLAY   = 0x27;    ///< 2004 VA Red (PCF8574 backpack)
constexpr uint8_t  I2C_ADDR_TSL2591   = 0x29;    ///< easel probe (bus 0)
constexpr uint8_t  I2C_ADDR_AS7341    = 0x39;    ///< chamber sensor (bus 1)

// ---------------------------------------------------------------------------
// Display 2004 (20 columns x 4 rows)
// ---------------------------------------------------------------------------
constexpr uint8_t  LCD_COLS           = 20;
constexpr uint8_t  LCD_ROWS           = 4;
static_assert((sizeof(FIRMWARE_VERSION) - 1) + (sizeof("FW: ") - 1) <= LCD_COLS,
              "Firmwareversion passt nicht in die LCD-Systeminfo");
/// Minimum interval between I2C updates (rate limiter, millis()-based).
constexpr uint32_t LCD_UPDATE_MS         = 50;
constexpr uint32_t LCD_UPDATE_EXPOSE_MS  = 100;  ///< less frequent during EXPOSE (less bus load)
/// Max. LCD operations (setCursor/char) per update; ~1.3 ms per operation on the 100 kHz bus.
/// Keep small during EXPOSE so the time until ExposureEngine::update() is called stays short.
constexpr uint8_t  LCD_OPS_PER_UPDATE        = 16;
constexpr uint8_t  LCD_OPS_PER_UPDATE_EXPOSE = 4;
constexpr uint32_t LCD_BOOT_SCREEN_MS        = 1500;

// ---------------------------------------------------------------------------
// LED matrix
// ---------------------------------------------------------------------------
constexpr uint16_t NUM_PIXELS         = 256;     ///< WS2812B, 15x15 cm matrix

/// ENLARGER_FOCUS_WHITE: configurable PWM white brightness for the grain focuser.
constexpr uint8_t  FOCUS_DEFAULT_PERCENT = 40;
constexpr uint8_t  FOCUS_MIN_PERCENT     = 20;
constexpr uint8_t  FOCUS_MAX_PERCENT     = 80;
constexpr uint8_t  FOCUS_MAX_PWM         =
    static_cast<uint8_t>((FOCUS_DEFAULT_PERCENT * 255U + 50U) / 100U);
constexpr uint16_t SYSTEM_SETTINGS_FORMAT_VERSION = 1;

/// ENLARGER_SAFE_RED: PWM of the electronic red filter (red channel only, G = B = 0).
constexpr uint8_t  ENLARGER_RED_PWM   = 120;

// ---------------------------------------------------------------------------
// Exposure
// ---------------------------------------------------------------------------
/// Dose timeout: abort if the target dose is not reached after target time x factor.
constexpr float    DOSE_TIMEOUT_FACTOR = 1.3f;

constexpr uint32_t DEFAULT_EXPOSURE_MS = 10000;  ///< default exposure time: 10 s
constexpr uint32_t MIN_EXPOSURE_MS     = 100;    ///< lower limit
constexpr uint32_t MAX_EXPOSURE_MS     = 99900; ///< upper limit (99 s)
constexpr uint32_t BURN_PROMPT_TIMEOUT_MS = 30000;
constexpr float    BURN_DEFAULT_OFFSET_EV = 1.0f / 3.0f;

constexpr FStopStep DEFAULT_FSTOP_STEP = STEP_1_6;
constexpr GradeIndex DEFAULT_GRADE     = GRADE_2_0;
/// Limits the f-stop offset (+/- EV); prevents nonsensical values on continuous turning.
constexpr float    FSTOP_OFFSET_LIMIT_EV = 6.0f;
/// Global long-press threshold (InputManager): from here on a press fires as LONG.
constexpr uint32_t LONG_PRESS_MS       = 600;
/// Seconds mode: step size per detent; finer below SECONDS_FINE_LIMIT_MS.
constexpr uint32_t SECONDS_STEP_MS      = 1000;
constexpr uint32_t SECONDS_FINE_STEP_MS = 500;
constexpr uint32_t SECONDS_FINE_LIMIT_MS = 10000;

// ---------------------------------------------------------------------------
// AS7341 chamber sensor (bus 1)
// ---------------------------------------------------------------------------
/// Integration time = (ATIME+1) * (ASTEP+1) * 2.78 us = 30 * 600 * 2.78 us ~ 50 ms per bank.
constexpr uint8_t  AS7341_ATIME_VAL    = 29;
constexpr uint16_t AS7341_ASTEP_VAL    = 599;
/// Exact integration time per cycle in us; between two cycles there is a loop-dependent dead time.
constexpr uint32_t AS7341_INTEGRATION_US =
    (static_cast<uint32_t>(AS7341_ATIME_VAL) + 1U) * (static_cast<uint32_t>(AS7341_ASTEP_VAL) + 1U) * 278U / 100U;
/// Digital full scale per channel = (ATIME+1) * (ASTEP+1), at most 65535 (datasheet); saturated from here.
constexpr uint16_t AS7341_FULL_SCALE =
    (static_cast<uint32_t>(AS7341_ATIME_VAL) + 1U) * (static_cast<uint32_t>(AS7341_ASTEP_VAL) + 1U) > 65535U
        ? 65535U
        : static_cast<uint16_t>((static_cast<uint32_t>(AS7341_ATIME_VAL) + 1U) *
                                (static_cast<uint32_t>(AS7341_ASTEP_VAL) + 1U));
/// Head reference: fixed number of integration cycles instead of fixed wall time (independent of loop load).
constexpr uint16_t DOSE_REF_CYCLES     = 20;
constexpr uint16_t SENSOR_POLL_MS      = 5;      ///< interval between data-ready polls
constexpr bool     CLOSED_LOOP_ENABLED = true;   ///< dose control active only with a valid head reference
/// If no low-bank reading arrives for this long during EXPOSE, the sensor is considered failed.
constexpr uint32_t SENSOR_TIMEOUT_MS   = 1000;
constexpr uint32_t SENSOR_RECONNECT_MS = 5000;   ///< retry interval in IDLE on sensor failure

// ---------------------------------------------------------------------------
// TSL2591 easel probe (bus 0, direct register access without blocking library delays)
// ---------------------------------------------------------------------------
constexpr uint16_t I2C_TIMEOUT_MS      = 50;     ///< Wire timeout (bus error/unplugged probe -> no hang)
constexpr uint8_t  TSL_ID_VALUE        = 0x50;   ///< content of the ID register (0x12)
/// Integration time: ATIME code 0x00 = 100 ms (shortest time, fits into the 150 ms measurement flash).
constexpr uint8_t  TSL_ATIME_CODE      = 0x00;
constexpr float    TSL_ATIME_MS        = 100.0f;
/// Digital saturation value at 100 ms integration is 36863; above that the channel is considered overdriven.
constexpr uint16_t TSL_SATURATION_COUNT = 35000;
constexpr uint16_t TSL_LOW_COUNT        = 600;   ///< below this the gain is increased (auto-gain)
constexpr uint16_t TSL_TARGET_COUNT     = 15000; ///< target raw value after gain adjustment
constexpr uint16_t TSL_MIN_VALID_COUNT  = 10;    ///< below this at max gain = "too dark"
constexpr uint8_t  TSL_MAX_ATTEMPTS     = 4;     ///< integration passes per channel (auto-gain retries)
/// Gain factors LOW / MED / HIGH / MAX (datasheet, as in the Adafruit lux formula).
constexpr float    TSL_GAIN_FACTOR[4]   = {1.0f, 25.0f, 428.0f, 9876.0f};
/// Lux formula (Adafruit): CPL = (ATIME_ms * gain) / DF; lux = max((C0 - B*C1), (C*C0 - D*C1)) / CPL
constexpr float    TSL_LUX_DF          = 408.0f;
constexpr float    TSL_LUX_COEF_B      = 1.64f;
constexpr float    TSL_LUX_COEF_C      = 0.59f;
constexpr float    TSL_LUX_COEF_D      = 0.86f;
/// Calibration factors per LED channel (spectral matching sensor <-> paper); placeholders until calibration.
constexpr float    TSL_CAL_GREEN       = 1.0f;
constexpr float    TSL_CAL_BLUE        = 1.0f;
/// Channel weighting in the effective (linear) reading: E = wG*E_green + wB*E_blue.
constexpr float    MEAS_WEIGHT_GREEN   = 0.5f;
constexpr float    MEAS_WEIGHT_BLUE    = 0.5f;

// ---------------------------------------------------------------------------
// Sequential split measurement flash (green -> blue -> focus white)
// ---------------------------------------------------------------------------
constexpr uint32_t SPLIT_FLASH_MS      = 150;    ///< minimum on-time per color
constexpr uint32_t SPLIT_TIMEOUT_MS    = 1000;   ///< upper limit per color incl. auto-gain retries

// ---------------------------------------------------------------------------
// Densitometry / zone system
// ---------------------------------------------------------------------------
/// Target zones are floating-point values on the 1/12 EV grid (1 zone = 1 stop).
constexpr float    ZONE_MIN            = 0.0f;   ///< zone 0
constexpr float    ZONE_MAX            = 9.0f;   ///< zone IX
constexpr float    ZONE_REFERENCE      = 5.0f;   ///< zone V = neutral gray (reference for time calculation)
constexpr float    DEFAULT_ZONE_SHADOW    = 2.0f;  ///< [S] zone II
constexpr float    DEFAULT_ZONE_MIDTONE   = 5.0f;  ///< [M] zone V
constexpr float    DEFAULT_ZONE_HIGHLIGHT = 8.0f;  ///< [L] zone VIII
/// Calibration point: time T_REF at measured reference EV (log2 lux) for zone V at grade DEFAULT_GRADE.
/// Placeholder - calibrate with a test exposure (zone V patch).
constexpr float    DENSITO_T_REF_MS    = 10000.0f;
constexpr float    DENSITO_EV_REF      = 6.0f;
/// Reference span zone VIII to zone I (7 zones) for mapping the measured negative range.
constexpr float    DENSITO_ZONE_SPAN_REF = 7.0f;
/// Weights for balancing the base time once [M] is also present (highlight priority: L counts double).
constexpr float    DENSITO_WEIGHT_SHADOW    = 1.0f;
constexpr float    DENSITO_WEIGHT_MIDTONE   = 1.0f;
constexpr float    DENSITO_WEIGHT_HIGHLIGHT = 2.0f;
constexpr uint32_t NOTICE_MS           = 2500;   ///< display duration of LCD notices (e.g. "SONDE FEHLT")

// ---------------------------------------------------------------------------
// Sensitometric calibration wizard / NVS
// ---------------------------------------------------------------------------
constexpr uint32_t CAL_DEFAULT_EXPOSURE_MS = 16000; ///< 16.0 s reference time for Stouffer T2115 at f/8
constexpr float    CAL_STOUFFER_STEP_EV    = 0.5f;  ///< delta D = 0.15 corresponds to 0.5 EV
constexpr uint8_t  CAL_STEP_MIN            = 1;     ///< lowest step number of the 21-step wedge
constexpr uint8_t  CAL_STEP_MAX            = 21;
constexpr float    CAL_MIN_RANGE_EV        = 1.0f;  ///< minimum contrast range per channel
constexpr uint32_t CAL_SPLIT_FLASH_MS      = 300;   ///< on-time per color for the blank field measurement
constexpr uint32_t CAL_MEASURE_TIMEOUT_MS  = 2000;  ///< upper limit per color incl. auto-gain
constexpr const char* NVS_NAMESPACE        = "dukatimer";

// ---------------------------------------------------------------------------
// Piezo buzzer (LEDC)
// ---------------------------------------------------------------------------
constexpr uint8_t  BUZZER_LEDC_CHANNEL = 4;
constexpr uint16_t BUZZER_FREQ_HZ      = 1000;
constexpr uint16_t BUZZER_BEEP_MS      = 50;     ///< duration of a tone / metronome click
constexpr uint16_t BUZZER_GAP_MS       = 80;     ///< pause between tones of a sequence
/// Error tone on locked start (head light active), duration BUZZER_ERROR_MS.
constexpr uint16_t BUZZER_FREQ_ERROR   = 400;
constexpr uint16_t BUZZER_ERROR_MS     = 150;
/// Acknowledge tone on mode change (FSTOP long).
constexpr uint16_t BUZZER_FREQ_CONFIRM = 2000;
constexpr uint16_t BUZZER_CONFIRM_MS   = 60;
/// Short beep after a successful measurement.
constexpr uint16_t BUZZER_FREQ_MEASURE = 2000;
constexpr uint16_t BUZZER_MEASURE_MS   = 40;

// ---------------------------------------------------------------------------
// Relay RAUM_SAFELIGHT (red room light, 230 V), ACTIVE-LOW
// Verify polarity on the real module during hardware bring-up and swap if needed.
// ---------------------------------------------------------------------------
constexpr uint8_t  RELAY_ON           = 0;       ///< LOW  = relay energized
constexpr uint8_t  RELAY_OFF          = 1;       ///< HIGH = relay released (safe state)

// ---------------------------------------------------------------------------
// Inputs / timing
// ---------------------------------------------------------------------------
constexpr uint32_t DEBOUNCE_MS        = 20;      ///< debounce lockout time for buttons/switches
constexpr uint32_t HEARTBEAT_MS       = 100;     ///< heartbeat interval in loop()

// ---------------------------------------------------------------------------
// Rotary encoders
// ---------------------------------------------------------------------------
/// Quadrature ticks per mechanical detent (EC11 type: 4). Allowed: 1, 2 or 4.
constexpr uint8_t  ENC_TICKS_PER_DETENT = 4;
/// Reverse direction if A/B are swapped due to wiring.
constexpr bool     ENC_TIME_INVERT    = false;
constexpr bool     ENC_GRADE_INVERT   = false;

}  // namespace cfg

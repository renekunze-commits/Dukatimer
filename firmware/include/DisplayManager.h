#pragma once
/**
 * @file DisplayManager.h
 * @brief Non-blocking display driver for the Surenoo 2004 VA Red (20x4, PCF8574, Wire/bus 0, 0x27).
 *
 * - The screen content is composed into a RAM frame (4x20) on every tick and only the
 *   characters that differ from the LCD shadow buffer are written via I2C.
 * - Rate limiter via millis() (cfg::LCD_UPDATE_MS, during EXPOSE cfg::LCD_UPDATE_EXPOSE_MS) and
 *   operation budget per tick (cfg::LCD_OPS_PER_UPDATE[_EXPOSE]): a tick blocks only a few ms,
 *   remaining changes are caught up round-robin in the following ticks.
 * - On exposure start or resume, renderExposureNow() draws the full screen before light-on.
 * - The boot screen is shown for cfg::LCD_BOOT_SCREEN_MS without blocking.
 * - No heap allocation, no delay() calls in update(). Only init() blocks once
 *   (the library waits approx. 1.1 s for the LCD reset).
 * - If no display is on the bus, update() becomes a no-op (bench operation without hardware).
 */

#include <Arduino.h>
#include <LiquidCrystal_I2C.h>
#include <stdint.h>

#include "config.h"
#include "types.h"

class DisplayManager {
public:
    DisplayManager();

    /// Wire (bus 0) must be started beforehand. Checks the address, initializes the LCD, loads the
    /// custom characters, turns on the backlight and shows the boot screen.
    /// @return false if no display responds (update() then has no effect).
    bool init();

    /// Call once per loop() iteration; writes to the bus at most at the rate-limiter interval.
    void update(SystemState state, const ExposureParams &params, const PaperProfile &profile,
                const ExposureProgress &progress, bool sensorOk, uint32_t doseBlue,
                uint32_t doseGreen, const char *faultReason);

    /// Forces a complete redraw (all characters are treated as changed).
    void forceRefresh();

    /// Draws the exposure screen in one pass before light-on; later updates are rate-limited.
    void renderExposureNow(GradeIndex grade, const ExposureProgress &progress, bool sensorOk,
                           uint32_t doseBlue, uint32_t doseGreen, bool burn);

    /// Markers [S]/[M]/[L] on the zone scale (zone 0..9 = 0..IX); negative = no marker.
    /// If several markers share the same zone, the more important one wins (priority L > M > S).
    void setZoneMarkers(int8_t shadowZone, int8_t midtoneZone, int8_t highlightZone);

    /// Densitometry data snapshot for the focus views (measure mode, slots, target zones).
    void setMeasureView(const MeasureView &view) { m_view = view; }

    /// Calibration wizard data snapshot (only for STATE_CALIBRATE).
    void setCalibrationView(const CalibrationView &view) { m_cal = view; }
    void setBurnView(const BurnView &view) { m_burn = view; }
    void setFocusBrightnessPercent(uint8_t percent) { m_focusBrightnessPercent = percent; }

    /// Probe present at boot? Controls the warning line on the boot screen (set before init()).
    void setProbeAvailable(bool available) { m_bootProbeOk = available; }

    /// Shows 'text' (max. 20 chars) for 'durationMs' in IDLE, FOCUS and RED FILTER.
    void showNotice(const char *text, uint32_t durationMs);

    bool isPresent() const { return m_present; }

private:
    static constexpr uint8_t COLS  = cfg::LCD_COLS;
    static constexpr uint8_t ROWS  = cfg::LCD_ROWS;
    static constexpr uint8_t CELLS = COLS * ROWS;

    // Custom characters (CGRAM codes)
    enum CustomChar : uint8_t {
        CG_TICK = 0,  ///< scale tick with baseline (zone start)
        CG_BASE,      ///< baseline (zone middle)
        CG_FULL,      ///< bar: full
        CG_EMPTY,     ///< bar: empty (rails)
        CG_PART,      ///< bar: partially filled
        CG_ARROW,     ///< bar: tip
        CG_COUNT
    };

    void loadCustomChars();

    // Frame composition (RAM only, no I2C)
    void clearFrame();
    void putChar(uint8_t row, uint8_t col, uint8_t c);
    void putText(uint8_t row, uint8_t col, const char *text);
    void putCentered(uint8_t row, const char *text);
    void printAt(uint8_t row, uint8_t col, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
    void drawBar(uint8_t row, uint8_t col, float fraction);

    void composeBoot();
    void composeIdle(const ExposureParams &params, const PaperProfile &profile);
    void composeExpose(GradeIndex grade, const ExposureProgress &progress, bool sensorOk,
                       uint32_t doseBlue, uint32_t doseGreen, bool burn);
    void composePaused(const ExposureProgress &progress);
    void composeBurnWait();
    void composeBurnSetup();
    void composeFocus();
    void composeFocusInspect();
    void composeFocusMeasure();
    void composeSafeRed();
    void composeFault(const char *faultReason);
    void composeCalibrate();
    void composeOther(SystemState state);

    /// Writes changed characters (max. 'maxOps' LCD operations). Round-robin from m_scanPos.
    void flush(uint8_t maxOps);

    LiquidCrystal_I2C m_lcd;

    bool     m_present      = false;
    bool     m_bootActive   = false;
    uint32_t m_bootUntilMs  = 0;
    uint32_t m_lastTickMs   = 0;

    int8_t   m_shadowZone    = -1;
    int8_t   m_midtoneZone   = -1;
    int8_t   m_highlightZone = -1;

    MeasureView m_view{};
    CalibrationView m_cal{};
    BurnView m_burn{};
    bool     m_bootProbeOk = true;
    uint8_t  m_focusBrightnessPercent = cfg::FOCUS_DEFAULT_PERCENT;
    char     m_notice[COLS + 1] = {};
    uint32_t m_noticeUntilMs    = 0;
    bool     m_noticeActive     = false;

    uint8_t  m_frame[ROWS][COLS]  = {};  ///< desired content
    uint8_t  m_shadow[ROWS][COLS] = {};  ///< content currently on the LCD
    uint32_t m_invalid[ROWS]      = {};  ///< bitmask per row: character must be rewritten regardless of the comparison

    uint8_t  m_scanPos  = 0;             ///< start position of the next flush pass
    bool     m_curValid = false;         ///< LCD cursor known?
    uint8_t  m_curRow   = 0;
    uint8_t  m_curCol   = 0;
};

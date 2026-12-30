/**
 * @file DisplayManager.cpp
 * @brief Implementation of the non-blocking 2004 display (see DisplayManager.h).
 */

#include "DisplayManager.h"

#include <stdarg.h>
#include <stdio.h>

#include "pins.h"
#include "FStop.h"
#include "ExposureEngine.h"  // only for ExposureEngine::gradeLabel()

namespace {

// 5x8 glyph bitmaps, top row first. Row 8 stays empty (cursor row).
uint8_t kGlyphTick[8]  = {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F, 0x00};
uint8_t kGlyphBase[8]  = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F, 0x00};
uint8_t kGlyphFull[8]  = {0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x00};
uint8_t kGlyphEmpty[8] = {0x1F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F, 0x00};
uint8_t kGlyphPart[8]  = {0x1F, 0x18, 0x18, 0x18, 0x18, 0x18, 0x1F, 0x00};
uint8_t kGlyphArrow[8] = {0x1C, 0x1E, 0x1F, 0x1F, 0x1F, 0x1E, 0x1C, 0x00};

constexpr uint8_t kBarInnerCells = 6;  // "[" + 6 cells + "]" = 8 chars
constexpr uint8_t kZones         = 10; // zone 0 .. IX, 2 chars each
const char *const kZoneRoman[kZones] = {"0", "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX"};

/// Compact counter format: written out up to 999999, above that in millions ("1234M").
void formatCount(char *out, size_t size, uint32_t value) {
    if (value < 1000000UL) {
        snprintf(out, size, "%lu", static_cast<unsigned long>(value));
    } else {
        snprintf(out, size, "%luM", static_cast<unsigned long>(value / 1000000UL));
    }
}

float toSeconds(uint32_t ms) { return static_cast<float>(ms) / 1000.0f; }

}  // namespace

DisplayManager::DisplayManager() : m_lcd(cfg::I2C_ADDR_DISPLAY, cfg::LCD_COLS, cfg::LCD_ROWS) {}

// ---------------------------------------------------------------------------
// Initialization
// ---------------------------------------------------------------------------
bool DisplayManager::init() {
    Wire.beginTransmission(cfg::I2C_ADDR_DISPLAY);
    if (Wire.endTransmission() != 0) {
        m_present = false;
        Serial.printf("[WARN] Display (0x%02X) antwortet nicht - Anzeige deaktiviert\n",
                      cfg::I2C_ADDR_DISPLAY);
        return false;
    }

    m_lcd.init();       // blocks once for approx. 1.1 s (library LCD reset)
    m_lcd.backlight();
    loadCustomChars();

    composeBoot();
    forceRefresh();
    flush(255);         // one-time full redraw (boot only)

    m_present     = true;
    m_bootActive  = true;
    m_bootUntilMs = millis() + cfg::LCD_BOOT_SCREEN_MS;
    m_lastTickMs  = millis();
    return true;
}

void DisplayManager::loadCustomChars() {
    m_lcd.createChar(CG_TICK,  kGlyphTick);
    m_lcd.createChar(CG_BASE,  kGlyphBase);
    m_lcd.createChar(CG_FULL,  kGlyphFull);
    m_lcd.createChar(CG_EMPTY, kGlyphEmpty);
    m_lcd.createChar(CG_PART,  kGlyphPart);
    m_lcd.createChar(CG_ARROW, kGlyphArrow);
    m_curValid = false;  // after CGRAM access the DDRAM address is undefined
}

void DisplayManager::forceRefresh() {
    for (uint8_t r = 0; r < ROWS; ++r) {
        m_invalid[r] = (1UL << COLS) - 1UL;
    }
    m_curValid = false;
}

void DisplayManager::renderExposureNow(GradeIndex grade, const ExposureProgress &progress, bool sensorOk,
                                       uint32_t doseBlue, uint32_t doseGreen, bool burn) {
    if (!m_present) {
        return;
    }
    m_bootActive = false;
    clearFrame();
    composeExpose(grade, progress, sensorOk, doseBlue, doseGreen, burn);
    // Covers the worst case: 80 characters and a cursor command for each.
    flush(UINT8_MAX);
    m_lastTickMs = millis();
}

void DisplayManager::setZoneMarkers(int8_t shadowZone, int8_t midtoneZone, int8_t highlightZone) {
    const auto norm = [](int8_t z) -> int8_t {
        return (z >= 0 && z < static_cast<int8_t>(kZones)) ? z : static_cast<int8_t>(-1);
    };
    m_shadowZone    = norm(shadowZone);
    m_midtoneZone   = norm(midtoneZone);
    m_highlightZone = norm(highlightZone);
}

void DisplayManager::showNotice(const char *text, uint32_t durationMs) {
    snprintf(m_notice, sizeof(m_notice), "%.*s", static_cast<int>(COLS), text != nullptr ? text : "");
    m_noticeUntilMs = millis() + durationMs;
    m_noticeActive  = true;
}

// ---------------------------------------------------------------------------
// Periodic update
// ---------------------------------------------------------------------------
void DisplayManager::update(SystemState state, const ExposureParams &params,
                            const PaperProfile &profile, const ExposureProgress &progress,
                            bool sensorOk, uint32_t doseBlue, uint32_t doseGreen,
                            const char *faultReason) {
    if (!m_present) {
        return;
    }
    const uint32_t now = millis();

    if (m_bootActive) {
        if (static_cast<int32_t>(now - m_bootUntilMs) < 0) {
            return;
        }
        m_bootActive = false;
    }

    // During calibration exposures (wedge, head reference) the same bus throttling applies as during exposure
    const bool exposing    = (state == STATE_EXPOSE || state == STATE_BURN ||
                              (state == STATE_CALIBRATE && m_cal.exposeRunning));
    const uint32_t interval = exposing ? cfg::LCD_UPDATE_EXPOSE_MS : cfg::LCD_UPDATE_MS;
    if (now - m_lastTickMs < interval) {
        return;
    }
    m_lastTickMs = now;

    if (m_noticeActive && static_cast<int32_t>(now - m_noticeUntilMs) >= 0) {
        m_noticeActive = false;
    }

    clearFrame();
    switch (state) {
        case STATE_IDLE:             composeIdle(params, profile);                               break;
        case STATE_EXPOSE:           composeExpose(params.grade, progress, sensorOk, doseBlue, doseGreen, false); break;
        case STATE_BURN:             composeExpose(m_burn.grade, progress, sensorOk, doseBlue, doseGreen, true); break;
        case STATE_BURN_WAIT:        composeBurnWait();                                          break;
        case STATE_BURN_SETUP:       composeBurnSetup();                                         break;
        case STATE_PAUSED:           composePaused(progress);                                    break;
        case STATE_ENLARGER_FOCUS:   composeFocus();                                             break;
        case STATE_ENLARGER_SAFE_RED: composeSafeRed();                                          break;
        case STATE_FAULT:            composeFault(faultReason);                                  break;
        case STATE_CALIBRATE:        composeCalibrate();                                         break;
        default:                     composeOther(state);                                        break;
    }
    flush(exposing ? cfg::LCD_OPS_PER_UPDATE_EXPOSE : cfg::LCD_OPS_PER_UPDATE);
}

// ---------------------------------------------------------------------------
// Frame helpers
// ---------------------------------------------------------------------------
void DisplayManager::clearFrame() {
    for (uint8_t r = 0; r < ROWS; ++r) {
        for (uint8_t c = 0; c < COLS; ++c) {
            m_frame[r][c] = ' ';
        }
    }
}

void DisplayManager::putChar(uint8_t row, uint8_t col, uint8_t c) {
    if (row < ROWS && col < COLS) {
        m_frame[row][col] = c;
    }
}

void DisplayManager::putText(uint8_t row, uint8_t col, const char *text) {
    for (; *text != '\0' && col < COLS; ++text, ++col) {
        putChar(row, col, static_cast<uint8_t>(*text));
    }
}

void DisplayManager::putCentered(uint8_t row, const char *text) {
    const size_t len = strlen(text);
    putText(row, len < COLS ? static_cast<uint8_t>((COLS - len) / 2) : 0, text);
}

void DisplayManager::printAt(uint8_t row, uint8_t col, const char *fmt, ...) {
    char buf[COLS + 1];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    putText(row, col, buf);
}

/// "[" + 6 cells + "]": full cells, a tip/partial cell at the front, rest empty.
void DisplayManager::drawBar(uint8_t row, uint8_t col, float fraction) {
    if (fraction < 0.0f) fraction = 0.0f;
    if (fraction > 1.0f) fraction = 1.0f;

    const float    pos    = fraction * kBarInnerCells;
    const uint8_t  filled = static_cast<uint8_t>(pos);
    const float    rest   = pos - static_cast<float>(filled);

    putChar(row, col, '[');
    for (uint8_t i = 0; i < kBarInnerCells; ++i) {
        uint8_t glyph = CG_EMPTY;
        if (i < filled) {
            glyph = CG_FULL;
        } else if (i == filled && rest > 0.0f) {
            glyph = (rest >= 0.5f) ? CG_ARROW : CG_PART;
        }
        putChar(row, col + 1 + i, glyph);
    }
    putChar(row, col + 1 + kBarInnerCells, ']');
}

// ---------------------------------------------------------------------------
// Screens
// ---------------------------------------------------------------------------
void DisplayManager::composeBoot() {
    clearFrame();
    char versionLabel[sizeof(cfg::FIRMWARE_VERSION) + 1];
    snprintf(versionLabel, sizeof(versionLabel), "v%s", cfg::FIRMWARE_VERSION);
    putCentered(0, "Dukatimer");
    putCentered(1, versionLabel);
    putCentered(2, "Initialisierung...");
    if (!m_bootProbeOk) {
        putCentered(3, "WARN: Sonde fehlt");
    }
}

void DisplayManager::composeIdle(const ExposureParams &params, const PaperProfile &profile) {
    printAt(0, 0, "%.16s", profile.name);

    // Row 1: zone scale zone 0..IX, 2 chars per zone (tick + baseline)
    for (uint8_t z = 0; z < kZones; ++z) {
        putChar(1, 2 * z, CG_TICK);
        putChar(1, 2 * z + 1, CG_BASE);
    }

    // Row 2: notice, seconds mode, markers or active step size.
    const bool secondsMode = (params.timeMode == TIME_MODE_SECONDS);
    if (m_noticeActive) {
        putCentered(2, m_notice);
    } else if (secondsMode) {
        putCentered(2, ">> BASISZEIT EDIT <<");
    } else if (m_shadowZone >= 0 || m_midtoneZone >= 0 || m_highlightZone >= 0) {
        // Priority on the same zone: L > M > S (protect highlights, midtones are the anchor)
        const int8_t zones[3]  = {m_shadowZone, m_midtoneZone, m_highlightZone};
        const char   labels[3] = {'S', 'M', 'L'};
        bool draw[3] = {zones[0] >= 0, zones[1] >= 0, zones[2] >= 0};
        if (zones[0] == zones[1] || zones[0] == zones[2]) draw[0] = false;
        if (zones[1] == zones[2]) draw[1] = false;

        // All brackets first, then the letters: adjacent markers never overwrite each other.
        // Zone IX: label in column 19, the closing bracket (column 20) is dropped ("[L" at the edge).
        for (uint8_t i = 0; i < 3; ++i) {
            if (draw[i]) {
                const uint8_t col = static_cast<uint8_t>(2 * zones[i] + 1);
                putChar(2, static_cast<uint8_t>(col - 1), '[');
                if (col + 1 < COLS) {
                    putChar(2, static_cast<uint8_t>(col + 1), ']');
                }
            }
        }
        for (uint8_t i = 0; i < 3; ++i) {
            if (draw[i]) {
                putChar(2, static_cast<uint8_t>(2 * zones[i] + 1), labels[i]);
            }
        }
    } else {
        char step[COLS + 1];
        snprintf(step, sizeof(step), "Step: %s EV", fstopStepLabel(params.stepSize));
        putCentered(2, step);
    }

    // Row 3: grade | time | f-stop offset (2 decimals: 1/12 EV = 0.08) or [SEK]
    printAt(3, 0, "G:%s", ExposureEngine::gradeLabel(params.grade));
    if (secondsMode) {
        printAt(3, 6, "%5.1fs", toSeconds(params.baseTimeMs));
        printAt(3, 13, "[SEK]");
        return;
    }
    float ev = params.fstopOffset;
    if (fabsf(ev) < 0.005f) ev = 0.0f;
    printAt(3, 6, "%5.1fs", toSeconds(effectiveTimeMs(params)));
    printAt(3, 13, "%+.2fEV", ev);
}

void DisplayManager::composeExpose(GradeIndex grade, const ExposureProgress &progress,
                                   bool sensorOk, uint32_t doseBlue, uint32_t doseGreen, bool burn) {
    // Target time of the running exposure = already exposed + remaining (independent of later parameter changes)
    const uint32_t targetMs = progress.elapsedMs + progress.remainingMs;

    putText(0, 0, burn ? "** NACHBELICHTUNG **" : "** BELICHTUNG **");
    printAt(1, 0, "G:%s", ExposureEngine::gradeLabel(grade));
    printAt(1, 6, "%5.1fs", toSeconds(targetMs));
    printAt(2, 0, "Rest:%5.1fs", toSeconds(progress.remainingMs));
    drawBar(2, 12, progress.progressFraction);

    if (sensorOk) {
        char f3[12];
        char f4[12];
        formatCount(f3, sizeof(f3), doseBlue);   // F3 = 480 nm (blue)
        formatCount(f4, sizeof(f4), doseGreen);  // F4 = 515 nm (green)
        printAt(3, 0, "F3:%-7s F4:%-6s", f3, f4);
    } else {
        putText(3, 0, "Zeit-Modus (kein AS)");
    }
}

void DisplayManager::composePaused(const ExposureProgress &progress) {
    const uint32_t targetMs = progress.elapsedMs + progress.remainingMs;

    putText(0, 0, m_burn.runningBurn ? "** BURN PAUSIERT **" : "** PAUSIERT **");
    printAt(1, 0, "Rest:%5.1fs / %.1fs", toSeconds(progress.remainingMs), toSeconds(targetMs));
    putText(2, 0, "START = Weiter");
    putText(3, 0, "BACK  = Abbruch");
}

void DisplayManager::composeBurnWait() {
    printAt(0, 0, "BURN?           %2lus",
            static_cast<unsigned long>((m_burn.waitRemainingMs + 999) / 1000));
    putText(1, 0, "OK = Nachbelichten");
    putText(2, 0, "Andere Taste = Ende");
    printAt(3, 0, "Hauptzeit: %.1fs", toSeconds(m_burn.baseTimeMs));
}

void DisplayManager::composeBurnSetup() {
    putText(0, 0, "** BURN EINSTELLEN *");
    printAt(1, 0, "G:%s  +%.2fEV %s", ExposureEngine::gradeLabel(m_burn.grade), m_burn.offsetEv,
            fstopStepLabel(m_burn.stepSize));
    if (m_burn.durationValid) {
        printAt(2, 0, "Zusatz: %6.2fs", m_burn.additionalTimeMs / 1000.0f);
    } else {
        putText(2, 0, "Zeit ausser Bereich!");
    }
    putText(3, 0, "START=Los BACK=Ende");
}

void DisplayManager::composeFocus() {
    if (m_view.measureMode) {
        composeFocusMeasure();
    } else {
        composeFocusInspect();
    }
}

void DisplayManager::composeFocusInspect() {
    putText(0, 0, "** FOKUS (WEISS) **");
    printAt(1, 0, "Matrix: %u%% Dimmung",
            static_cast<unsigned>(m_focusBrightnessPercent));
    putText(2, 0, "OK lang = Messmodus");
    if (m_noticeActive) {
        putText(3, 0, m_notice);
    } else {
        putText(3, 0, "Schalter MITTE = AUS");
    }
}

void DisplayManager::composeFocusMeasure() {
    putText(0, 0, "** MESSUNG (FOKUS) *");

    // Row 1: per slot "<label><count>:<mean EV>" or "--" without reading (columns 0 / 7 / 14)
    static constexpr uint8_t kCols[SLOT_COUNT]   = {0, 7, 14};
    static constexpr char    kLabels[SLOT_COUNT] = {'S', 'M', 'L'};
    for (uint8_t i = 0; i < SLOT_COUNT; ++i) {
        if (m_view.count[i] > 0) {
            printAt(1, kCols[i], "%c%u:%.1f", kLabels[i], static_cast<unsigned>(m_view.count[i]),
                    static_cast<double>(m_view.meanEv[i]));
        } else {
            printAt(1, kCols[i], "%c0:--", kLabels[i]);
        }
    }

    // Row 2: active slot and target zone on the 1/12 grid. Whole zone "ZONE V", +-1/6 and +-1/3 as
    // fraction relative to the nearest zone ("V +1/3"), everything else as a number ("Z: 5.08"). If the long form
    // does not fit in 20 chars, the shorter one follows.
    const uint8_t active = (m_view.activeSlot < SLOT_COUNT) ? m_view.activeSlot : 0;
    float zone = m_view.targetZone[active];
    if (zone < cfg::ZONE_MIN) zone = cfg::ZONE_MIN;
    if (zone > cfg::ZONE_MAX) zone = cfg::ZONE_MAX;
    const int     whole   = static_cast<int>(roundf(zone));
    const int     twelfth = static_cast<int>(lroundf((zone - static_cast<float>(whole)) * 12.0f));
    const char   *roman   = kZoneRoman[whole];
    const char    label   = kLabels[active];

    char longForm[32];
    char shortForm[32];
    if (twelfth == 0) {
        snprintf(longForm, sizeof(longForm), ">> [%c] ZIEL: ZONE %s", label, roman);
        snprintf(shortForm, sizeof(shortForm), ">> [%c] ZIEL: Z-%s", label, roman);
    } else if (twelfth == 2 || twelfth == -2 || twelfth == 4 || twelfth == -4) {
        const char *frac = (twelfth == 2 || twelfth == -2) ? "1/6" : "1/3";
        const char  sign = (twelfth > 0) ? '+' : '-';
        snprintf(longForm, sizeof(longForm), ">> [%c] ZIEL: %s %c%s", label, roman, sign, frac);
        snprintf(shortForm, sizeof(shortForm), ">> [%c] %s %c%s", label, roman, sign, frac);
    } else {
        snprintf(longForm, sizeof(longForm), ">> [%c] Z: %.2f", label, static_cast<double>(zone));
        snprintf(shortForm, sizeof(shortForm), "%s", longForm);
    }
    putText(2, 0, strlen(longForm) <= COLS ? longForm : shortForm);

    // Row 3: notice > probe missing > default layout with active step size
    if (m_noticeActive) {
        putText(3, 0, m_notice);
    } else if (!m_view.probeOk) {
        putText(3, 0, "SONDE FEHLT!");
    } else {
        printAt(3, 0, "FUSS=Mess   Step:%s", fstopStepLabel(m_view.stepSize));
    }
}

void DisplayManager::composeSafeRed() {
    putText(0, 0, "** ROTFILTER **");
    putText(1, 0, m_noticeActive ? m_notice : "Papier einrichten");
    putText(2, 0, "Schalter MITTE = AUS");
    putText(3, 0, "Start ist blockiert");
}

void DisplayManager::composeFault(const char *faultReason) {
    putText(0, 0, "!!! STOERUNG !!!");
    printAt(1, 0, "%.20s", faultReason != nullptr ? faultReason : "");
    putText(2, 0, "Matrix NOT-AUS");
    putText(3, 0, "BACK  = Reset");
}

void DisplayManager::composeCalibrate() {
    const CalibrationView &c = m_cal;

    switch (c.step) {
        case CAL_STEP_MENU: {
            const uint8_t entryCount = 7;
            uint8_t first = c.menuCursor > 1 ? static_cast<uint8_t>(c.menuCursor - 1) : 0;
            if (first > entryCount - 3) {
                first = entryCount - 3;
            }
            putText(0, 0, c.message[0] != '\0' ? c.message : "** SYSTEM SETUP **");
            for (uint8_t row = 0; row < 3; ++row) {
                const uint8_t entry = static_cast<uint8_t>(first + row);
                switch (entry) {
                    case 0: putText(row + 1, 0, c.menuCursor == entry ? ">1. Papier kalibri." : " 1. Papier kalibri."); break;
                    case 1: putText(row + 1, 0, c.menuCursor == entry ? ">2. Profil waehlen" : " 2. Profil waehlen"); break;
                    case 2:
                        printAt(row + 1, 0, "%c3. Kopf-Ref:%s", c.menuCursor == entry ? '>' : ' ',
                                c.doseReferenceValid ? "OK" : "--");
                        break;
                    case 3:
                        printAt(row + 1, 0, "%c4. Fokus: %u%%", c.menuCursor == entry ? '>' : ' ',
                                static_cast<unsigned>(c.focusBrightnessPercent));
                        break;
                    case 4:
                        printAt(row + 1, 0, "%c5. Metronom: %s", c.menuCursor == entry ? '>' : ' ',
                                c.metronomeEnabled ? "EIN" : "AUS");
                        break;
                    case 5: putText(row + 1, 0, c.menuCursor == entry ? ">6. System-Info" : " 6. System-Info"); break;
                    default: putText(row + 1, 0, c.menuCursor == entry ? ">7. Zurueck" : " 7. Zurueck"); break;
                }
            }
            break;
        }
        case CAL_STEP_PROFILE_SELECT: {
            putText(0, 0, "PROFIL WAEHLEN");
            // Window of 3 out of MAX_PROFILES+1 entries (0 = default, 1..4 = NVS slots)
            uint8_t top = (c.menuCursor > 0) ? static_cast<uint8_t>(c.menuCursor - 1) : 0;
            if (top > MAX_PROFILES - 2) {
                top = MAX_PROFILES - 2;
            }
            for (uint8_t row = 0; row < 3; ++row) {
                const uint8_t e = static_cast<uint8_t>(top + row);
                char label[17];
                if (e == 0) {
                    snprintf(label, sizeof(label), "Standard");
                } else if (c.profileUsed[e - 1]) {
                    snprintf(label, sizeof(label), "P%u %.12s", e, c.slotName[e - 1]);
                } else {
                    snprintf(label, sizeof(label), "P%u (leer)", e);
                }
                printAt(static_cast<uint8_t>(row + 1), 0, "%c%-17.17s%c", e == c.menuCursor ? '>' : ' ', label,
                        e == c.activeProfile ? '*' : ' ');
            }
            break;
        }
        case CAL_STEP_FOCUS_SETTING:
            putText(0, 0, "FOKUS-HELLIGKEIT");
            printAt(1, 0, "Aktuell: %u%%", static_cast<unsigned>(c.focusBrightnessPercent));
            putText(2, 0, "Encoder +/-1%  <>5%");
            putText(3, 0, c.message[0] != '\0' ? c.message : "OK/BACK = Menue");
            break;
        case CAL_STEP_SYSTEM_INFO:
            printAt(0, 0, "FW: %s", cfg::FIRMWARE_VERSION);
            printAt(1, 0, "I2C0 LCD:%s TSL:%s", c.displayOk ? "OK" : "NO", c.probeOk ? "OK" : "NO");
            printAt(2, 0, "I2C1 AS7341:%s", c.sensorOk ? "OK" : "NO");
            putText(3, 0, "OK/BACK = Menue");
            break;
        case CAL_STEP_DOSE_REF_GREEN:
        case CAL_STEP_DOSE_REF_BLUE: {
            const bool blue = c.step == CAL_STEP_DOSE_REF_BLUE;
            putText(0, 0, blue ? "KOPF-REFERENZ BLAU" : "KOPF-REFERENZ GRUEN");
            putText(1, 0, "Kopf kalt; Lichtweg");
            putText(2, 0, "frei, ohne Papier");
            putText(3, 0, c.message[0] != '\0' ? c.message : "OK=1s Messung BACK");
            break;
        }
        case CAL_STEP_DOSE_REF_GREEN_RUNNING:
        case CAL_STEP_DOSE_REF_BLUE_RUNNING: {
            const bool blue = c.step == CAL_STEP_DOSE_REF_BLUE_RUNNING;
            putText(0, 0, blue ? "REFERENZ BLAU" : "REFERENZ GRUEN");
            putText(1, 0, "20 Zyklen ~1s PWM255");
            printAt(2, 0, "Rest: %4.1fs", static_cast<double>(c.exposeRemainingMs) / 1000.0);
            putText(3, 0, c.doseReferenceMeasurementFailed ? "SENSOR FEHLER" : "BACK=Abbruch");
            break;
        }
        case CAL_STEP_DOSE_REF_SAVE:
            putText(0, 0, "KOPF-REFERENZ");
            printAt(1, 0, "G:%7lu/s", static_cast<unsigned long>(c.doseReferenceGreen));
            printAt(2, 0, "B:%7lu/s", static_cast<unsigned long>(c.doseReferenceBlue));
            putText(3, 0, c.message[0] != '\0' ? c.message : "OK=Speichern BACK");
            break;
        case CAL_STEP_EMPTY_PROBE:
            if (c.savedEmptyValid) {
                putText(0, 0, "LEERFELD GESICHERT");
                printAt(1, 0, "G:%5.2f B:%5.2f", c.ev0Green, c.ev0Blue);
                putText(2, 0, "OK=ALT; WEG PRUEFEN");
                putText(3, 0, "FUSS/PROBE = NEU");
            } else {
                putText(0, 0, "CAL: LEERFELD (f/8)");
                putText(1, 0, "Buehne LEER, Sonde!");
                putText(2, 0, c.probeOk ? "" : "SONDE FEHLT!");
                putText(3, 0, "FUSS/PROBE = Messen");
            }
            break;
        case CAL_STEP_EMPTY_MEASURING:
            putText(0, 0, "CAL: LEERFELD (f/8)");
            putText(2, 0, "MESSE ...");
            putText(3, 0, "Nicht bewegen!");
            break;
        case CAL_STEP_EMPTY_RESULT:
            putText(0, 0, "LEERFELD ERFASST:");
            printAt(1, 0, "G:%5.2fEV  B:%5.2fEV", c.ev0Green, c.ev0Blue);
            printAt(2, 0, "AS7341: %s", c.sensorOk ? "OK" : "fehlt");
            putText(3, 0, "OK=Weiter PROBE=Neu");
            break;
        case CAL_STEP_EXPOSE_GREEN:
        case CAL_STEP_EXPOSE_BLUE: {
            const bool blue = (c.step == CAL_STEP_EXPOSE_BLUE);
            putText(0, 0, blue ? "CAL: STREIFEN BLAU" : "CAL: STREIFEN GRUEN");
            putText(1, 0, c.exposeRunning ? "Belichte ..." : (c.exposeDone ? "FERTIG! Papier neu" : "Keil auflegen"));
            printAt(2, 0, "%s %4.1fs (%c=255)", c.exposeRunning ? "Rest: " : "Dauer:",
                    static_cast<double>(c.exposeRemainingMs) / 1000.0, blue ? 'B' : 'G');
            putText(3, 0, c.exposeRunning ? "BACK = Abbruch"
                                          : (c.exposeDone ? "OK=Weiter START=Neu" : "START = Belichten"));
            break;
        }
        case CAL_STEP_INPUT_GREEN:
        case CAL_STEP_INPUT_BLUE:
            putText(0, 0, c.step == CAL_STEP_INPUT_GREEN ? "KEIL: GRUEN (00)" : "KEIL: BLAU (5.0)");
            printAt(1, 0, "%cWeiss  (Dmin): %3u", c.editBlack ? ' ' : '>', c.stepWhite);
            printAt(2, 0, "%cSchwarz(Dmax): %3u", c.editBlack ? '>' : ' ', c.stepBlack);
            printAt(3, 0, "Span:%4.1f EV   OK->", static_cast<double>(c.spanEv));
            break;
        case CAL_STEP_SUMMARY_SAVE:
            putText(0, 0, "PROFIL BERECHNET:");
            printAt(1, 0, "R:%.1f/%.1fEV SR:%.2f", static_cast<double>(c.rangeG), static_cast<double>(c.rangeB),
                    static_cast<double>(c.speedRatio));
            printAt(2, 0, "In Profil %u sichern", c.targetProfile);
            putText(3, 0, "OK=Sichern  <> Slot");
            break;
        default:
            putText(0, 0, "** KALIBRIERUNG **");
            break;
    }

    if (c.message[0] != '\0') {  // notice replaces row 3
        for (uint8_t col = 0; col < COLS; ++col) {
            putChar(3, col, ' ');
        }
        printAt(3, 0, "%.20s", c.message);
    }
}

void DisplayManager::composeOther(SystemState state) {
    putText(0, 0, state == STATE_BURN ? "** NACHBELICHTUNG **" : "** KALIBRIERUNG **");
}

// ---------------------------------------------------------------------------
// Differential rendering
// ---------------------------------------------------------------------------
void DisplayManager::flush(uint8_t maxOps) {
    uint8_t ops = 0;
    for (uint8_t i = 0; i < CELLS; ++i) {
        const uint8_t pos = static_cast<uint8_t>((m_scanPos + i) % CELLS);
        const uint8_t row = pos / COLS;
        const uint8_t col = pos % COLS;

        const bool dirty = ((m_invalid[row] >> col) & 1UL) || (m_shadow[row][col] != m_frame[row][col]);
        if (!dirty) {
            continue;
        }

        const bool    needCursor = !(m_curValid && m_curRow == row && m_curCol == col);
        const uint8_t cost       = needCursor ? 2 : 1;
        if (ops + cost > maxOps) {
            m_scanPos = pos;  // continue here on the next tick
            return;
        }

        if (needCursor) {
            m_lcd.setCursor(col, row);
        }
        m_lcd.write(m_frame[row][col]);
        ops += cost;

        m_shadow[row][col] = m_frame[row][col];
        m_invalid[row] &= ~(1UL << col);

        // The cursor advances to the right; at the end of a row the DDRAM address is no longer row-linear.
        m_curValid = (col + 1 < COLS);
        m_curRow   = row;
        m_curCol   = static_cast<uint8_t>(col + 1);
    }
}

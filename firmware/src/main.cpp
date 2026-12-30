/**
 * @file main.cpp
 * @brief Dukatimer - exposure control with switch interlocks and calibration.
 *
 * Linear super-loop, no tasks, no dynamic heap allocation of its own.
 *
 * Switch 1 (head light, 3-position ON-OFF-ON): GPIO 9 LOW = FOCUS (up, white),
 *   GPIO 10 LOW = RED (down, electronic red filter), both HIGH = CENTER (off).
 * Switch 2 (room light, ON-OFF-ON): GPIO 12 LOW = white room light (switched directly, blocks
 *   Start/Resume), GPIO 11 LOW = red safelight (SSR GPIO 14). The position is provided by
 *   InputManager::getRoomPos(). WHITE (or both LOW) blocks Start/Resume/calibration, but does not abort a running
 *   exposure. RED: relay on, except during exposure/focus/measurement flash. CENTER: relay off.
 *
 * Safety logic:
 *  - Head light only on switch edge (change of lever position), never level-triggered.
 *    Boot arming: if the lever is not centered at startup, the matrix stays dark until it
 *    has been centered once. The same applies after a wiring fault (both pins LOW).
 *  - Start (from IDLE) and Resume (from PAUSED) only with lever centered AND room switch not WHITE;
 *    otherwise error tone (400 Hz / 150 ms) + serial warning. Pause and abort are never blocked.
 *  - After finish/abort the head stays dark, even if the lever is not centered.
 *
 * Bench simulation via serial (115200 baud). A simulated position applies until the real
 * switch is moved: f, c, r, l, s, a, ?
 * Encoder 1 = time. F-stop mode (default): turn = offset (T = base time * 2^offset), FSTOP short =
 * step size 1/6 -> 1/3 -> 1/1. FSTOP long (>= 600 ms, fires when the threshold is reached, with
 * confirmation beep) switches to seconds mode: turn = base time (1 s, below 10 s 0.5 s), FSTOP short =
 * default time 10 s; FSTOP long back = offset 0, f-stop mode. Active only in IDLE/FOCUS/RED.
 * Encoder 2 = grade, ZERO = offset 0. Serial: + / - (turn encoder 1), e (FSTOP short),
 * m (FSTOP long = mode change), z (ZERO), > / < (turn encoder 2), i (IO diagnostics).
 * Buttons: START = start/pause/resume, BACK = abort or FAULT reset, UP/DOWN (IDLE) = profile change,
 * FOOT = measurement in measure mode, inactive in FOCUS without measure mode, otherwise like START.
 * Display: DisplayManager (2004 LCD, non-blocking, differential rendering).
 *
 * Step 5 - TSL2591 easel probe & multi-point densitometry:
 * Long press (>= 600 ms, fires when the threshold is reached, confirmation beep) = mode/level change,
 * short (release < 600 ms) = confirm/select. Lever UP (FOCUS): OK long or probe button long
 * toggles measure mode. In measure mode: LEFT/RIGHT = slot [S]/[M]/[L], encoder 1 = target zone, foot/
 * probe button = measurement (green/blue split flash), CLEAR short = drop last reading, CLEAR long = clear slot.
 * Lever CENTER: measure mode ends, evaluation (grade/base time) and zone markers; IDLE: OK short = re-
 * evaluate, CLEAR long = clear all slots, OK long = calibration wizard (see step 6).
 * Serial: p = trigger measurement, P = toggle measure mode.
 *
 * Step 6 - Sensitometric calibration wizard (CalibrationManager) and NVS profiles:
 * Start only in IDLE with lever CENTER and no room light: OK long. Lever movement always aborts the wizard;
 * room switch WHITE aborts it only during blank-field, exposure and head reference steps.
 * BACK goes back in the later input steps and asks before aborting in the first step entry;
 * DOWN long aborts. In the profile submenu BACK goes back. While the
 * wizard is active, the CalibrationManager owns all buttons and encoders; the active profile (NVS or
 * built-in default profile) is used everywhere as activeProfile().
 *
 * After a regular end of exposure: BURN? for 30 s. OK = set EV/grade, any other
 * button = finish (the key press is consumed). START/FOOT = burn/pause/resume, BACK = finish.
 * Extra time = effective main time * (2^EV - 1); BURN? again after each burn, main parameters are kept.
 */

#include <Arduino.h>
#include <Wire.h>

#include "pins.h"
#include "types.h"
#include "config.h"
#include "InputManager.h"
#include "ExposureEngine.h"
#include "DisplayManager.h"
#include "Densitometer.h"
#include "CalibrationManager.h"
#include "FStop.h"
#include "Burn.h"

// GPIO 43/44 (UART0) are front-panel buttons UP/DOWN: Serial must not use UART0.
#if !defined(ARDUINO_USB_CDC_ON_BOOT) || !ARDUINO_USB_CDC_ON_BOOT
#error "ARDUINO_USB_CDC_ON_BOOT=1 erforderlich: UART0 (GPIO 43/44) ist mit Tastern belegt"
#endif

namespace {

InputManager       g_input;
ExposureEngine     g_engine;
DisplayManager     g_display;
Densitometer       g_densito;
CalibrationManager g_cal;

/// Active paper profile (NVS profile or built-in default profile).
const PaperProfile &activeProfile() { return g_cal.activeProfile(); }

bool g_measureMode = false;  ///< Measure mode (only possible in STATE_ENLARGER_FOCUS)
bool g_densDirty   = false;  ///< Slots/target zones changed since the last evaluation

/// Position of switch 1.
enum HeadPos : uint8_t { HEAD_CENTER = 0, HEAD_FOCUS, HEAD_RED, HEAD_INVALID };

bool    g_headArmed    = false;       ///< Head light may switch only after a phase in the center
HeadPos g_prevHead     = HEAD_CENTER; ///< last evaluated position (edge detection)

// Simulation via serial: replaces the real switch until it is moved
bool    g_simHeadValid = false;
HeadPos g_simHead      = HEAD_CENTER;
bool    g_simRoomValid = false;
RoomPos g_simRoom      = ROOM_OFF;

ExposureParams g_params = {
    cfg::DEFAULT_EXPOSURE_MS,  // baseTimeMs
    0.0f,                      // fstopOffset
    cfg::DEFAULT_FSTOP_STEP,   // stepSize
    cfg::DEFAULT_GRADE,        // grade
    0,                         // profileIndex
    TIME_MODE_FSTOP,           // timeMode
};

const char *headName(HeadPos pos) {
    switch (pos) {
        case HEAD_CENTER:  return "MITTE (aus)";
        case HEAD_FOCUS:   return "FOKUS (oben)";
        case HEAD_RED:     return "ROTFILTER (unten)";
        default:           return "UNGUELTIG (beide Pins LOW)";
    }
}

const char *roomName(RoomPos pos) {
    switch (pos) {
        case ROOM_OFF:   return "MITTE (aus)";
        case ROOM_WHITE: return "WEISS (Start gesperrt)";
        case ROOM_RED:   return "ROT (Safelight)";
        default:         return "UNGUELTIG (beide Pins LOW, gesperrt)";
    }
}

// ---------------------------------------------------------------------------
// Initialization
// ---------------------------------------------------------------------------
/// Put the relay into the safe (released) state.
/// Level is set BEFORE pinMode(OUTPUT) so the relay sees no glitch.
void initRelaySafe() {
    digitalWrite(PIN_RELAY_LIGHT, cfg::RELAY_OFF);
    pinMode(PIN_RELAY_LIGHT, OUTPUT);
    digitalWrite(PIN_RELAY_LIGHT, cfg::RELAY_OFF);
}

void initOutputs() {
    initRelaySafe();  // Relay stays off until the room switch is on RED (applyRoomSwitch)

    digitalWrite(PIN_BUZZER, LOW);
    pinMode(PIN_BUZZER, OUTPUT);
    digitalWrite(PIN_BUZZER, LOW);

    // Hold the data line LOW until the engine (Adafruit_NeoPixel) initializes it
    digitalWrite(PIN_NEOPIXEL, LOW);
    pinMode(PIN_NEOPIXEL, OUTPUT);
    digitalWrite(PIN_NEOPIXEL, LOW);

}

void initI2C() {
    if (!Wire.begin(PIN_I2C0_SDA, PIN_I2C0_SCL, cfg::I2C0_FREQ_HZ)) {
        Serial.println(F("[WARN] I2C0 (Display/TSL2591) konnte nicht gestartet werden"));
    }
    if (!Wire1.begin(PIN_I2C1_SDA, PIN_I2C1_SCL, cfg::I2C1_FREQ_HZ)) {
        Serial.println(F("[WARN] I2C1 (AS7341) konnte nicht gestartet werden"));
    }
}

void printBanner() {
    Serial.println();
    Serial.printf("=== Dukatimer v%s: Kalibrierassistent & NVS-Profile ===\r\n", cfg::FIRMWARE_VERSION);
    Serial.printf("Chip: %s Rev %d, %u MHz\n", ESP.getChipModel(), ESP.getChipRevision(),
                  ESP.getCpuFreqMHz());
    Serial.printf("Profil: %s | Basis: %.1fs | Grade: %s | Step: %s EV\n", activeProfile().name,
                  g_params.baseTimeMs / 1000.0f, ExposureEngine::gradeLabel(g_params.grade),
                  fstopStepLabel(g_params.stepSize));
    Serial.println(F("Serial: f/c/r=Schalter 1 Fokus/Mitte/Rot  l=Raumschalter Mitte/Weiss/Rot  "
                     "s=Start/Pause/Weiter  a=Abbruch  +/-=F-Stop  e=Schrittweite  z=Offset 0  "
                     ">/<=Grade  b=OK bei BURN?  p=Messung  P=Messmodus  i=IO-Diagnose  I=AS7341-Diagnose  ?=Status"));
}

// ---------------------------------------------------------------------------
// Switch positions (real or simulated)
// ---------------------------------------------------------------------------
HeadPos physicalHead() {
    const bool focus = g_input.isEnlargerSwitchFocus();
    const bool red   = g_input.isEnlargerSwitchRed();
    if (focus && red) return HEAD_INVALID;
    if (focus)        return HEAD_FOCUS;
    if (red)          return HEAD_RED;
    return HEAD_CENTER;
}

HeadPos effectiveHead() { return g_simHeadValid ? g_simHead : physicalHead(); }
RoomPos effectiveRoomPos() { return g_simRoomValid ? g_simRoom : g_input.getRoomPos(); }
/// Room switch blocks Start/Resume/calibration: WHITE or wiring fault (both contacts LOW).
bool    effectiveRoom() {
    const RoomPos pos = effectiveRoomPos();
    return pos == ROOM_WHITE || pos == ROOM_INVALID;
}

bool splitFlashInterlock(SystemState state) {
    const bool focus = digitalRead(PIN_SW_FOCUS) == LOW;
    const bool red = digitalRead(PIN_SW_SAFELIGHT) == LOW;
    HeadPos head = focus && red ? HEAD_INVALID : (focus ? HEAD_FOCUS : (red ? HEAD_RED : HEAD_CENTER));
    bool safe = true;
    if (g_simHeadValid) {
        safe = focus == g_input.isEnlargerSwitchFocus() && red == g_input.isEnlargerSwitchRed();
        head = g_simHead;
    }
    safe = safe && ((state == STATE_ENLARGER_FOCUS && head == HEAD_FOCUS) ||
                    (state == STATE_CALIBRATE && head == HEAD_CENTER));
    if (state == STATE_CALIBRATE) {
        const bool white = digitalRead(PIN_SW_ROOM_WHITE) == LOW;
        const bool roomRed = digitalRead(PIN_SW_ROOM_RED) == LOW;
        const bool roomSafe = g_simRoomValid
                                  ? white == g_input.isSwitchActive(SW_ROOM_WHITE) &&
                                        roomRed == g_input.isSwitchActive(SW_ROOM_RED) && !effectiveRoom()
                                  : !white;
        if (!roomSafe) {
            g_engine.setRoomlightOverride(true);
        }
        safe = safe && roomSafe;
    }
    if (!safe) {
        g_headArmed = false;
    }
    return safe;
}

void renderExposureStart(SystemState next, GradeIndex grade, const ExposureProgress &progress) {
    g_display.renderExposureNow(grade, progress, g_engine.isSensorAvailable(), g_engine.getDoseBlue(),
                                g_engine.getDoseGreen(), next == STATE_BURN);
}

void applyRoomSwitch() {
    const RoomPos pos = effectiveRoomPos();
    g_engine.setRoomlightOverride(pos == ROOM_WHITE || pos == ROOM_INVALID);
    g_engine.setRoomRedSelected(pos == ROOM_RED);
}

/// Turn off head light (effective only in FOCUS/SAFE_RED; otherwise silent no-op).
void darkenHead() {
    g_engine.setEnlargerFocus(false);
    g_engine.setEnlargerSafeRed(false);
}

/// Boot arming: lever not centered -> matrix stays dark, warning.
void armHeadSwitch() {
    const HeadPos pos = effectiveHead();
    g_prevHead  = pos;
    g_headArmed = (pos == HEAD_CENTER);
    if (!g_headArmed) {
        Serial.printf("[WARN] Kopfschalter steht beim Start auf %s - Matrix bleibt DUNKEL, Zustand IDLE. "
                      "Hebel zuerst in die MITTE (OFF) legen.\n", headName(pos));
    }
}

/// A real switch movement cancels a simulation; hardware applies again afterwards.
void dropSimulationOnPhysicalChange() {
    if (g_input.wasSwitchChanged(SW_FOCUS) || g_input.wasSwitchChanged(SW_SAFELIGHT)) {
        g_simHeadValid = false;
    }
    if (g_input.wasSwitchChanged(SW_ROOM_WHITE) || g_input.wasSwitchChanged(SW_ROOM_RED)) {
        g_simRoomValid = false;
    }
}

void handleHeadSwitch() {
    const HeadPos pos = effectiveHead();

    if (pos == HEAD_INVALID) {  // Wiring fault: dark and re-arm
        if (g_prevHead != HEAD_INVALID) {
            Serial.println(F("[WARN] Kopfschalter: Fokus- und Rot-Kontakt gleichzeitig aktiv "
                             "(Verdrahtung pruefen) - Kopf dunkel, Hebel erst in die MITTE legen."));
        }
        darkenHead();
        g_headArmed = false;
        g_prevHead  = pos;
        return;
    }

    if (!g_headArmed) {
        if (pos == HEAD_CENTER) {
            g_headArmed = true;
            Serial.println(F("[SW] Kopfschalter in MITTE - scharf"));
        }
        g_prevHead = pos;
        return;
    }

    if (pos == HEAD_CENTER) {
        darkenHead();  // level-triggered only towards dark
    } else if (pos != g_prevHead) {
        // Edge: the light source is activated only by deliberate lever movement. The lever passes
        // the center mechanically, so the other source is switched off first.
        if (pos == HEAD_FOCUS) {
            g_engine.setEnlargerSafeRed(false);
            g_engine.setEnlargerFocus(true);
        } else {
            g_engine.setEnlargerFocus(false);
            g_engine.setEnlargerSafeRed(true);
        }
    }
    g_prevHead = pos;
}

// ---------------------------------------------------------------------------
// Parameters
// ---------------------------------------------------------------------------
/// Parameters can only be changed with a dark machine or during head setup.
bool paramsEditable() {
    const SystemState st = g_engine.getState();
    return st == STATE_IDLE || st == STATE_ENLARGER_FOCUS || st == STATE_ENLARGER_SAFE_RED;
}

/// Measurement context: lever UP (STATE_ENLARGER_FOCUS) AND measure mode active.
bool measureContext() {
    return g_engine.getState() == STATE_ENLARGER_FOCUS && g_measureMode;
}

void printGrade() {
    const PaperProfile::GradeSetting &gs = activeProfile().grades[g_params.grade];
    Serial.printf("[PARAM] Grade: %s (G:%u B:%u)\n", ExposureEngine::gradeLabel(g_params.grade),
                  gs.pwmGreen, gs.pwmBlue);
}

void printTimeParams() {
    if (g_params.timeMode == TIME_MODE_SECONDS) {
        Serial.printf("[PARAM] Basiszeit: %.1fs (Modus SEKUNDEN)\n", g_params.baseTimeMs / 1000.0f);
        return;
    }
    Serial.printf("[PARAM] Offset: %+.2f EV (Step %s) -> Zeit %.1fs (Basis %.1fs)\n", g_params.fstopOffset,
                  fstopStepLabel(g_params.stepSize), effectiveTimeMs(g_params) / 1000.0f,
                  g_params.baseTimeMs / 1000.0f);
}

/// Seconds mode: one detent = 1 s, down to and including 10 s, or below 10 s
/// upwards 0.5 s. Clamped to MIN/MAX_EXPOSURE_MS.
void adjustBaseSeconds(int32_t detents) {
    int32_t ms = static_cast<int32_t>(g_params.baseTimeMs);
    for (; detents > 0; --detents) {
        ms += (ms < static_cast<int32_t>(cfg::SECONDS_FINE_LIMIT_MS)) ? cfg::SECONDS_FINE_STEP_MS
                                                                       : cfg::SECONDS_STEP_MS;
    }
    for (; detents < 0; ++detents) {
        ms -= (ms <= static_cast<int32_t>(cfg::SECONDS_FINE_LIMIT_MS)) ? cfg::SECONDS_FINE_STEP_MS
                                                                        : cfg::SECONDS_STEP_MS;
    }
    if (ms < static_cast<int32_t>(cfg::MIN_EXPOSURE_MS)) ms = cfg::MIN_EXPOSURE_MS;
    if (ms > static_cast<int32_t>(cfg::MAX_EXPOSURE_MS)) ms = cfg::MAX_EXPOSURE_MS;
    g_params.baseTimeMs  = static_cast<uint32_t>(ms);
    g_params.fstopOffset = 0.0f;  // always 0 in seconds mode
}

/// Turn encoder 1: f-stop mode = offset by 'steps' detents of the active step size
/// (T = base * 2^offset); seconds mode = base time directly.
void adjustTimeEncoder(int32_t steps) {
    if (g_engine.getState() == STATE_BURN_SETUP) {
        g_engine.adjustBurnTime(steps);
        return;
    }
    if (steps == 0 || !paramsEditable()) {
        return;
    }
    if (g_params.timeMode == TIME_MODE_SECONDS) {
        adjustBaseSeconds(steps);
    } else {
        g_params.fstopOffset = fstopAdvance(g_params.fstopOffset, g_params.stepSize, steps);
    }
    printTimeParams();
}

/// FSTOP short: f-stop mode: step size 1/6 -> 1/3 -> 1/1 -> 1/6.
/// Seconds mode: base time to the default time.
/// In measure mode encoder 1 drives the target zone: FSTOP always cycles the step size.
void pressFStopShort() {
    if (g_engine.getState() == STATE_BURN_SETUP) {
        g_engine.cycleBurnStep();
        return;
    }
    if (!paramsEditable()) {
        return;
    }
    if (g_params.timeMode == TIME_MODE_SECONDS && !measureContext()) {
        g_params.baseTimeMs = cfg::DEFAULT_EXPOSURE_MS;
        Serial.printf("[UI] Basiszeit zurueckgesetzt: %.1fs\n", g_params.baseTimeMs / 1000.0f);
        return;
    }
    g_params.stepSize = fstopNextStep(g_params.stepSize);
    Serial.printf("[UI] F-Stop Schrittweite: %s EV\n", fstopStepLabel(g_params.stepSize));
}

/// FSTOP long: mode f-stop <-> seconds, with confirmation beep.
/// F-stop -> seconds: an existing offset is folded into the base time (displayed time
/// stays the same, offset = 0). Seconds -> f-stop: offset = 0.
void toggleTimeMode() {
    if (!paramsEditable()) {
        return;
    }
    if (g_params.timeMode == TIME_MODE_FSTOP) {
        g_params.baseTimeMs  = effectiveTimeMs(g_params);
        g_params.fstopOffset = 0.0f;
        g_params.timeMode    = TIME_MODE_SECONDS;
        Serial.println(F("[UI] Modus: SEKUNDEN-EINGABE"));
    } else {
        g_params.fstopOffset = 0.0f;
        g_params.timeMode    = TIME_MODE_FSTOP;
        Serial.println(F("[UI] Modus: F-STOP (+/- EV)"));
    }
    g_engine.playConfirmTone();
    printTimeParams();
}

/// ZERO button: offset to 0.0 EV (always 0 in seconds mode anyway).
void resetFStopOffset() {
    if (!paramsEditable()) {
        return;
    }
    g_params.fstopOffset = 0.0f;
    printTimeParams();
}

/// One step = one grade step (0.5; "00" is one step below "0.0").
void adjustGrade(int16_t steps) {
    if (g_engine.getState() == STATE_BURN_SETUP) {
        g_engine.adjustBurnGrade(steps);
        return;
    }
    if (steps == 0 || !paramsEditable()) {
        return;
    }
    int32_t g = static_cast<int32_t>(g_params.grade) + steps;
    if (g < 0) g = 0;
    if (g > NUM_GRADES - 1) g = NUM_GRADES - 1;
    g_params.grade = static_cast<GradeIndex>(g);
    printGrade();
}

// ---------------------------------------------------------------------------
// Densitometry (step 5)
// ---------------------------------------------------------------------------
void notify(const char *text) { g_display.showNotice(text, cfg::NOTICE_MS); }

void printSlots() {
    for (uint8_t i = 0; i < SLOT_COUNT; ++i) {
        const ProbeSlot &s = g_densito.slot(static_cast<ProbeSlotId>(i));
        Serial.printf("  %s[%c] n=%u/%u  EV=%s%.2f  Ziel=Zone %.2f\n",
                      g_densito.activeSlot() == i ? ">" : " ", Densitometer::slotLabel(static_cast<ProbeSlotId>(i)),
                              s.count, ProbeSlot::MAX_SAMPLES, s.count ? "" : "(-) ", s.meanEv,
                              static_cast<double>(s.targetZone));
    }
}

/// Toggle measure mode (can only be enabled from STATE_ENLARGER_FOCUS), with confirmation beep.
void setMeasureMode(bool on) {
    if (on == g_measureMode) {
        return;
    }
    if (on) {
        if (g_engine.getState() != STATE_ENLARGER_FOCUS) {
            g_engine.playErrorTone();
            Serial.println(F("[UI] Messmodus nur bei Hebel OBEN (FOKUS) moeglich"));
            return;
        }
        if (!g_densito.isPresent() && !g_densito.reconnect()) {
            Serial.println(F("[WARN] Messmodus aktiv, aber keine Sonde erkannt (Messversuch -> Fehlerton)"));
            notify("SONDE FEHLT!");
        }
    }
    g_measureMode = on;
    g_engine.playConfirmTone();
    Serial.printf("[UI] Messmodus %s\n", on ? "AKTIV" : "AUS (Inspektion)");
}

/// Perform split measurement (green, blue) and store it as a reading in the active slot.
void triggerMeasurement() {
    if (!measureContext()) {
        Serial.println(F("[UI] Messung ignoriert (Messmodus inaktiv bzw. Hebel nicht OBEN)"));
        return;
    }
    if (!g_densito.isPresent() && !g_densito.reconnect()) {
        g_engine.playErrorTone();
        notify("SONDE FEHLT!");
        Serial.println(F("[ERROR] Messung nicht moeglich: TSL2591-Sonde fehlt"));
        return;
    }

    SplitReading r;
    const bool ok = g_engine.runSplitMeasurement(g_densito, r);
    Serial.printf("[PROBE] Gruen: %s lux=%.3f (C0=%u C1=%u Gain#%u) | Blau: %s lux=%.3f (C0=%u C1=%u Gain#%u)\n",
                  Densitometer::qualityText(r.green.quality), r.green.lux, r.green.ch0, r.green.ch1,
                  r.green.gain, Densitometer::qualityText(r.blue.quality), r.blue.lux, r.blue.ch0,
                  r.blue.ch1, r.blue.gain);
    if (!ok) {
        const ChannelQuality q = (r.green.quality != CHQ_OK) ? r.green.quality : r.blue.quality;
        g_engine.playErrorTone();
        notify(Densitometer::qualityText(q));
        Serial.printf("[ERROR] Messung fehlgeschlagen: %s\n", Densitometer::qualityText(q));
        return;
    }
    if (!g_densito.addSample(r.effectiveEv)) {
        g_engine.playErrorTone();
        notify("SLOT VOLL (5/5)");
        Serial.println(F("[ERROR] Slot voll - CLEAR kurz = letzten Wert loeschen, CLEAR lang = Slot leeren"));
        return;
    }
    g_densDirty = true;
    g_engine.playMeasureTone();
    const ProbeSlot &s = g_densito.slot(g_densito.activeSlot());
    Serial.printf("[MEASURE] EV=%.2f -> [%c] n=%u, Mittel-EV=%.2f\n", r.effectiveEv,
                  Densitometer::slotLabel(g_densito.activeSlot()), s.count, s.meanEv);
}

/// Evaluation: apply grade (full contrast only) and base time to the parameters, f-stop offset = 0.
void evaluateDensitometry() {
    DensitometryResult res;
    if (!g_densito.evaluate(activeProfile(), g_params.grade, res)) {
        Serial.println(F("[DENSITO] Keine Messdaten - Parameter unveraendert"));
        g_densDirty = false;
        return;
    }
    if (!paramsEditable()) {
        return;
    }
    g_params.baseTimeMs  = res.baseTimeMs;
    g_params.fstopOffset = 0.0f;
    if (res.gradeChanged) {
        g_params.grade = res.grade;
    }
    g_densDirty = false;

    Serial.printf("[DENSITO] Fall %u:", res.fallNumber);
    if (res.fallNumber == 1) {
        Serial.printf(" dEV=%.2f, dZone=%.2f -> Grade %s;", res.deltaEv, res.deltaZone,
                      ExposureEngine::gradeLabel(res.grade));
        if (res.deltaEv <= 0.0f) {
            Serial.print(F(" [WARN] Negativumfang <= 0: Schatten/Lichter vertauscht gemessen?"));
            notify("S/L VERTAUSCHT?");
        }
    } else {
        Serial.printf(" Gradation unveraendert (%s);", ExposureEngine::gradeLabel(g_params.grade));
    }
    Serial.printf(" Basiszeit %.1fs\n", g_params.baseTimeMs / 1000.0f);
    printSlots();
}

/// Encoder 1 in measure mode: target zone of the active slot in the current step size (1/6, 1/3, 1/1 EV).
void adjustTargetZone(int32_t steps) {
    if (steps == 0) {
        return;
    }
    if (g_densito.adjustTargetZone(steps, g_params.stepSize)) {
        if (g_densito.hasData()) {
            g_densDirty = true;
        }
        const ProbeSlotId id = g_densito.activeSlot();
        Serial.printf("[UI] [%c] Zielzone: %.2f (Step %s EV)\n", Densitometer::slotLabel(id),
                      static_cast<double>(g_densito.slot(id).targetZone), fstopStepLabel(g_params.stepSize));
    }
}

/// Measure mode ends automatically as soon as the head leaves the focus state (lever CENTER/RED).
/// When leaving FOCUS with new readings, evaluation runs automatically; the data is kept.
void updateMeasureLifecycle() {
    static SystemState prev = STATE_IDLE;
    const SystemState  cur  = g_engine.getState();

    if (g_measureMode && cur != STATE_ENLARGER_FOCUS) {
        g_measureMode = false;
        Serial.println(F("[UI] Messmodus beendet (Kopf nicht mehr im Fokus-Zustand)"));
    }
    if (prev == STATE_ENLARGER_FOCUS && cur != STATE_ENLARGER_FOCUS && g_densDirty) {
        evaluateDensitometry();
    }
    prev = cur;
}

/// Update display data (markers and measurement view) every pass; pure RAM computation.
void updateDisplayData() {
    g_display.setBurnView(g_engine.getBurnView());
    g_display.setFocusBrightnessPercent(g_engine.getFocusBrightnessPercent());
    const ZoneMarkers m = g_densito.computeMarkers(g_params, activeProfile());
    g_display.setZoneMarkers(m.shadow, m.midtone, m.highlight);
    g_display.setMeasureView(g_densito.makeView(g_measureMode, g_params.stepSize));
}

/// Interlock guard: lever out of CENTER always, room light override only during light-sensitive steps.
/// On abort the matrix stays dark and the lever must be centered again afterwards.
void guardCalibration() {
    if (!g_cal.isActive()) {
        return;
    }
    const HeadPos pos = effectiveHead();
    const bool roomInterlock = effectiveRoom() && g_cal.isLightSensitiveStep();
    if (pos == HEAD_CENTER && !roomInterlock) {
        return;
    }
    g_cal.cancelWizard();
    g_engine.playErrorTone();
    g_headArmed = false;
    g_prevHead  = pos;
    Serial.printf("[CAL] ABBRUCH durch Interlock: %s%s\n",
                  pos != HEAD_CENTER ? "Kopfschalter nicht in MITTE" : "",
                  roomInterlock ? (pos != HEAD_CENTER ? " + Raumlicht-Override" : "Raumlicht-Override") : "");
}

/// Always fetch encoders (otherwise deltas accumulate); change parameters only in an allowed state.
/// In measure mode encoder 1 belongs to the active slot's target zone, in the calibration wizard to the wizard.
void handleEncoders() {
    const int16_t timeDelta  = g_input.getTimeEncoderDelta();
    const int16_t gradeDelta = g_input.getGradeEncoderDelta();
    if (g_cal.isActive()) {
        g_cal.handleEncoders(timeDelta, gradeDelta);
        return;
    }
    if (measureContext()) {
        adjustTargetZone(timeDelta);
    } else {
        adjustTimeEncoder(timeDelta);
    }
    adjustGrade(gradeDelta);
}

// ---------------------------------------------------------------------------
// Actions (shared by buttons and serial commands)
// ---------------------------------------------------------------------------
/// Start interlock: exposure only with lever centered, dark head and no room light override.
/// When blocked: error tone (non-blocking, LEDC) and serial warning.
bool startInterlockOk(const char *action) {
    const SystemState st = g_engine.getState();
    const HeadPos pos    = effectiveHead();
    const bool headLit   = (st == STATE_ENLARGER_FOCUS || st == STATE_ENLARGER_SAFE_RED);
    const bool room      = effectiveRoom();

    if (pos == HEAD_CENTER && !headLit && !room) {
        return true;
    }
    g_engine.playErrorTone();
    Serial.printf("[ERROR] %s GESPERRT:", action);
    if (pos != HEAD_CENTER) Serial.printf(" Kopfschalter nicht in MITTE (%s);", headName(pos));
    if (headLit)            Serial.printf(" Kopflicht aktiv (%s);", ExposureEngine::stateName(st));
    if (room)               Serial.print(F(" Raumschalter WEISS/ungueltig;"));
    Serial.println();
    return false;
}

/// Start button: start from IDLE, pause from EXPOSE, resume from PAUSED.
void pressStart() {
    switch (g_engine.getState()) {
        case STATE_IDLE:
        case STATE_ENLARGER_FOCUS:
        case STATE_ENLARGER_SAFE_RED:
            if (startInterlockOk("Start")) {
                g_engine.startExposure(g_params, activeProfile());
            }
            break;
        case STATE_EXPOSE:
        case STATE_BURN:
            g_engine.pause();  // never blocked
            break;
        case STATE_BURN_WAIT:
            g_engine.abort();  // only OK may confirm the prompt
            break;
        case STATE_BURN_SETUP:
            if (startInterlockOk("Nachbelichtung")) {
                g_engine.startBurn();
            }
            break;
        case STATE_PAUSED:
            if (startInterlockOk("Weiter")) {
                g_engine.resume();
            }
            break;
        default:
            Serial.printf("[ENGINE] Start ignoriert (State: %s)\n",
                          ExposureEngine::stateName(g_engine.getState()));
            break;
    }
}

/// BACK or serial 'a': abort (EXPOSE/PAUSED) or acknowledge a FAULT.
void pressAbort() {
    if (g_engine.getState() == STATE_FAULT) {
        g_engine.clearFault();
    } else {
        g_engine.abort();
    }
}

/// FSTOP: short and long press of the separate front button.
void handleFStopButton() {
    if (g_input.wasButtonLongPressed(BTN_FSTOP)) {
        toggleTimeMode();
    } else if (g_input.wasButtonShortPressed(BTN_FSTOP)) {
        pressFStopShort();
    }
}

/// ZERO resets the f-stop offset on press.
void handleZeroButton() {
    if (g_input.wasButtonPressed(BTN_ZERO)) {
        resetFStopOffset();
    }
}

/// D-pad OK: short/long depending on lever context (FAULT acknowledge is on BACK).
void handleOkButton() {
    const SystemState st = g_engine.getState();
    if (g_input.wasButtonLongPressed(BTN_DPAD_OK)) {
        if (st == STATE_ENLARGER_FOCUS) {
            setMeasureMode(!g_measureMode);
        } else if (st == STATE_IDLE) {
            if (effectiveHead() != HEAD_CENTER || effectiveRoom()) {
                g_engine.playErrorTone();
                Serial.println(F("[UI] Kalibrierung nur bei Hebel in der MITTE und Raumschalter nicht auf WEISS"));
            } else if (g_cal.enterWizard()) {
                g_engine.playConfirmTone();
            } else {
                g_engine.playErrorTone();
            }
        }
    }
    if (g_input.wasButtonShortPressed(BTN_DPAD_OK) && st == STATE_IDLE) {
        evaluateDensitometry();
    }
}

/// BACK: abort (EXPOSE/PAUSED) or FAULT acknowledge immediately on press (never delayed).
void handleBackButton() {
    if (!g_input.wasButtonPressed(BTN_BACK)) {
        return;
    }
    const SystemState st = g_engine.getState();
    if (st == STATE_EXPOSE || st == STATE_BURN || st == STATE_PAUSED || st == STATE_FAULT) {
        pressAbort();
    }
}

/// CLEAR: measure mode short = delete last reading, long = clear slot; IDLE long = clear all slots
/// and discard remembered burn.
void handleClearButton() {
    if (g_input.wasButtonLongPressed(BTN_CLEAR)) {
        if (measureContext()) {
            if (g_densito.clearActive()) {
                g_densDirty = true;
                g_engine.playDoubleConfirmTone();
                Serial.printf("[UI] Slot [%c] geleert\n", Densitometer::slotLabel(g_densito.activeSlot()));
            } else {
                g_engine.playErrorTone();
            }
        } else if (g_engine.getState() == STATE_IDLE) {
            // New negative: discard slots and remembered burn together
            const bool slotsCleared = g_densito.clearAll();
            const bool burnCleared = g_engine.resetBurnMemory();
            if (slotsCleared) {
                g_densDirty = false;
                Serial.println(F("[UI] Alle Slots geleert"));
            }
            if (slotsCleared || burnCleared) {
                g_engine.playDoubleConfirmTone();
            }
        }
    }
    if (g_input.wasButtonShortPressed(BTN_CLEAR) && measureContext()) {
        if (g_densito.undoSample()) {
            g_densDirty = true;
            g_engine.playConfirmTone();
            Serial.printf("[UI] Letzter Messwert in [%c] geloescht (n=%u)\n",
                          Densitometer::slotLabel(g_densito.activeSlot()),
                          g_densito.slot(g_densito.activeSlot()).count);
        } else {
            g_engine.playErrorTone();
        }
    }
}

/// START: start/pause/resume. FOOT: measure mode = measurement; FOCUS without measure mode = inactive
/// (phase separation); otherwise like START.
void handleStartButtons() {
    if (g_input.wasButtonPressed(BTN_START)) {
        pressStart();
    }
    if (g_input.wasButtonPressed(BTN_FOOT)) {
        if (measureContext()) {
            triggerMeasurement();
        } else if (g_engine.getState() == STATE_ENLARGER_FOCUS) {
            Serial.println(F("[UI] Fussschalter inaktiv (Fokus ohne Messmodus)"));
        } else {
            pressStart();
        }
    }
}

/// UP/DOWN on the main screen (IDLE): change paper profile (default + occupied NVS slots).
void handleProfileButtons() {
    if (g_engine.getState() != STATE_IDLE) {
        return;
    }
    int8_t dir = 0;
    if (g_input.wasButtonPressed(BTN_DPAD_UP))   dir = -1;
    if (g_input.wasButtonPressed(BTN_DPAD_DOWN)) dir = +1;
    if (dir == 0) {
        return;
    }
    if (g_cal.cycleProfile(dir)) {
        g_engine.playConfirmTone();
        g_densDirty = g_densito.hasData();
        if (g_densDirty) {
            evaluateDensitometry();
        }
    } else {
        g_engine.playErrorTone();
        Serial.println(F("[UI] Kein weiteres Profil gespeichert"));
    }
}

/// Probe button: short = measurement (in measure mode), long = toggle measure mode (lever UP).
void handleProbeButton() {
    if (g_input.wasButtonLongPressed(BTN_PROBE) && g_engine.getState() == STATE_ENLARGER_FOCUS) {
        setMeasureMode(!g_measureMode);
    }
    if (g_input.wasButtonShortPressed(BTN_PROBE) && g_engine.getState() == STATE_ENLARGER_FOCUS) {
        if (g_measureMode) {
            triggerMeasurement();
        } else {
            Serial.println(F("[UI] Messmodus inaktiv - OK lang oder Sondentaste lang = Messmodus"));
        }
    }
}

/// D-pad LEFT/RIGHT: slot selection [S] <-> [M] <-> [L] in measure mode.
void handleSlotNavigation() {
    if (!measureContext()) {
        return;
    }
    int8_t dir = 0;
    if (g_input.wasButtonPressed(BTN_DPAD_RIGHT)) dir = +1;
    if (g_input.wasButtonPressed(BTN_DPAD_LEFT))  dir = -1;
    if (dir != 0) {
        g_densito.cycleSlot(dir);
        const ProbeSlotId id = g_densito.activeSlot();
        Serial.printf("[UI] Aktiver Slot: [%c] (n=%u, Ziel Zone %.2f)\n", Densitometer::slotLabel(id),
                              g_densito.slot(id).count, static_cast<double>(g_densito.slot(id).targetZone));
    }
}

bool handleBurnButtons() {
    static bool suppressUntilRelease = false;
    static bool previousBurnContext = false;
    const SystemState state = g_engine.getState();
    const bool burnContext = state == STATE_BURN_WAIT || state == STATE_BURN_SETUP || state == STATE_BURN ||
                             (state == STATE_PAUSED && g_engine.isBurnExposure());
    if (previousBurnContext && !burnContext) {
        suppressUntilRelease = true;
    }
    previousBurnContext = burnContext;

    uint16_t pressed = 0;
    bool anyDown = false;
    for (uint8_t i = 0; i < BTN_COUNT; ++i) {
        const ButtonId id = static_cast<ButtonId>(i);
        if (g_input.wasButtonPressed(id)) pressed |= static_cast<uint16_t>(1u << i);
        anyDown = anyDown || g_input.isButtonDown(id);
    }
    const bool startPressed = g_input.wasButtonPressed(BTN_START) || g_input.wasButtonPressed(BTN_FOOT);
    if (suppressUntilRelease) {
        // Consume the whole triggering key press, but still abort/pause running light.
        if (state == STATE_BURN_WAIT || state == STATE_BURN_SETUP || state == STATE_EXPOSE ||
            state == STATE_BURN || state == STATE_PAUSED || state == STATE_FAULT) {
            if (g_input.wasButtonPressed(BTN_BACK)) pressAbort();
            else if (startPressed && (state == STATE_EXPOSE || state == STATE_BURN || state == STATE_PAUSED)) {
                pressStart();
            }
        }
        if (!anyDown) suppressUntilRelease = false;
        return true;
    }

    if (state == STATE_BURN_WAIT) {
        const BurnPromptAction action = burnPromptAction(g_engine.getBurnView().waitRemainingMs, pressed,
                                                         static_cast<uint16_t>(1u << BTN_DPAD_OK));
        if (action == BurnPromptAction::CONFIRM) {
            g_engine.confirmBurn();
        } else if (action == BurnPromptAction::CANCEL || action == BurnPromptAction::TIMEOUT) {
            Serial.println(F("[BURN] Abfrage verworfen"));
            g_engine.abort();
        }
        if (action != BurnPromptAction::WAIT) suppressUntilRelease = true;
        return true;
    }
    if (state == STATE_BURN_SETUP) {
        if (g_input.wasButtonPressed(BTN_BACK)) {
            pressAbort();
            suppressUntilRelease = true;
        } else {
            handleFStopButton();
            if (startPressed) pressStart();
        }
        return true;
    }
    if (state == STATE_BURN || (state == STATE_PAUSED && g_engine.isBurnExposure())) {
        if (g_input.wasButtonPressed(BTN_BACK)) pressAbort();
        else if (startPressed) pressStart();
        return true;
    }
    return false;
}

void handleButtons() {
    if (handleBurnButtons()) {
        return;
    }
    if (g_cal.isActive()) {
        g_cal.handleButtons(g_input);  // Calibration wizard owns all buttons
        return;
    }
    handleStartButtons();
    handleBackButton();
    handleClearButton();
    handleOkButton();
    handleProbeButton();
    handleSlotNavigation();
    handleProfileButtons();
    handleFStopButton();
    handleZeroButton();
}

void simHead(HeadPos pos) {
    g_simHead      = pos;
    g_simHeadValid = true;
    Serial.printf("[SIM] Schalter 1 -> %s\n", headName(pos));
}

/// Serial 'l': simulate room switch cycling CENTER -> WHITE -> RED -> CENTER.
void simRoomToggle() {
    switch (effectiveRoomPos()) {
        case ROOM_OFF:   g_simRoom = ROOM_WHITE; break;
        case ROOM_WHITE: g_simRoom = ROOM_RED;   break;
        default:         g_simRoom = ROOM_OFF;   break;
    }
    g_simRoomValid = true;
    Serial.printf("[SIM] Schalter 2 (Raum) -> %s\n", roomName(g_simRoom));
}

// ---------------------------------------------------------------------------
// IO diagnostics (serial 'i'): show inputs live, buttons/encoders without function
// ---------------------------------------------------------------------------
bool g_ioMonitor = false;

const char *const kButtonNames[BTN_COUNT] = {
    "UP", "DOWN", "OK", "LEFT", "RIGHT", "FSTOP", "CLEAR", "BACK", "ZERO", "START", "FOOT", "PROBE",
};

void printIoLine(int32_t encTime, int32_t encGrade) {
    Serial.print(F("[IO] Tasten:"));
    bool any = false;
    for (uint8_t i = 0; i < BTN_COUNT; ++i) {
        if (g_input.isButtonDown(static_cast<ButtonId>(i))) {
            Serial.printf(" %s", kButtonNames[i]);
            any = true;
        }
    }
    if (!any) {
        Serial.print(F(" -"));
    }
    Serial.printf(" | Kopf: %s | Raum: %s | Enc Zeit %ld, Grade %ld\n", headName(physicalHead()),
                  roomName(g_input.getRoomPos()), static_cast<long>(encTime), static_cast<long>(encGrade));
}

/// Prints a line on every change (button, switch, encoder), plus short/long events.
void runIoMonitor(bool forcePrint) {
    static int32_t  encTime  = 0;
    static int32_t  encGrade = 0;
    static uint16_t lastBtn  = 0;
    static uint8_t  lastSw   = 0;

    const int16_t dt = g_input.getTimeEncoderDelta();
    const int16_t dg = g_input.getGradeEncoderDelta();
    encTime  += dt;
    encGrade += dg;

    uint16_t btn = 0;
    for (uint8_t i = 0; i < BTN_COUNT; ++i) {
        const ButtonId id = static_cast<ButtonId>(i);
        if (g_input.isButtonDown(id)) {
            btn |= static_cast<uint16_t>(1u << i);
        }
        if (g_input.wasButtonShortPressed(id)) {
            Serial.printf("[IO] %s kurz\n", kButtonNames[i]);
        }
        if (g_input.wasButtonLongPressed(id)) {
            Serial.printf("[IO] %s lang\n", kButtonNames[i]);
        }
    }
    uint8_t sw = 0;
    for (uint8_t i = 0; i < SW_COUNT; ++i) {
        if (g_input.isSwitchActive(static_cast<SwitchId>(i))) {
            sw |= static_cast<uint8_t>(1u << i);
        }
    }
    if (forcePrint || btn != lastBtn || sw != lastSw || dt != 0 || dg != 0) {
        lastBtn = btn;
        lastSw  = sw;
        printIoLine(encTime, encGrade);
    }
}

void toggleIoMonitor() {
    g_ioMonitor = !g_ioMonitor;
    if (g_ioMonitor) {
        Serial.println(F("[IO] Diagnose EIN - Tasten und Encoder ohne Funktion, 'i' beendet"));
        runIoMonitor(true);
    } else {
        Serial.println(F("[IO] Diagnose AUS"));
    }
}

// ---------------------------------------------------------------------------
// Serial commands and status report
// ---------------------------------------------------------------------------
void printMatrixState() {
    const PaperProfile::GradeSetting &gs = activeProfile().grades[g_params.grade];
    switch (g_engine.getState()) {
        case STATE_ENLARGER_FOCUS:
            Serial.printf("ENLARGER_FOCUS_WHITE (R=G=B=%u)", g_engine.getFocusBrightnessPwm());
            break;
        case STATE_ENLARGER_SAFE_RED:
            Serial.printf("ENLARGER_SAFE_RED (R=%u G=0 B=0)", cfg::ENLARGER_RED_PWM);
            break;
        case STATE_EXPOSE:
            Serial.printf("ENLARGER_EXPOSURE (R=0 G=%u B=%u)", gs.pwmGreen, gs.pwmBlue);
            break;
        case STATE_BURN: {
            const PaperProfile::GradeSetting &burn = activeProfile().grades[g_engine.getBurnView().grade];
            Serial.printf("BURN (R=0 G=%u B=%u)", burn.pwmGreen, burn.pwmBlue);
            break;
        }
        default:
            Serial.print(F("AUS (0,0,0)"));
            break;
    }
}

const char *pinLevel(uint8_t pin) { return digitalRead(pin) == LOW ? "LOW" : "HIGH"; }

void printStatus() {
    const SystemState st = g_engine.getState();
    Serial.println(F("--- STATUS ---"));
    Serial.printf("Zustand       : %s\n", ExposureEngine::stateName(st));
    if (st == STATE_FAULT) {
        Serial.printf("Fehler        : %s\n", g_engine.getFaultReason());
    }
    Serial.printf("Zeit-Encoder  : %s\n", g_params.timeMode == TIME_MODE_SECONDS ? "SEKUNDEN-EINGABE" : "F-STOP (+/- EV)");
    Serial.printf("Parameter     : %s | Grade %s | Basis %.1fs | Offset %+.2f EV (Step %s) | Zeit %.1fs\n",
                  activeProfile().name, ExposureEngine::gradeLabel(g_params.grade),
                  g_params.baseTimeMs / 1000.0f, g_params.fstopOffset, fstopStepLabel(g_params.stepSize),
                  effectiveTimeMs(g_params) / 1000.0f);

    Serial.printf("Reale Pins    : GPIO%u (FOKUS) %s | GPIO%u (ROT) %s | GPIO%u (RAUM WEISS) %s | GPIO%u (RAUM ROT) %s\n",
                  PIN_SW_FOCUS, pinLevel(PIN_SW_FOCUS), PIN_SW_SAFELIGHT, pinLevel(PIN_SW_SAFELIGHT),
                  PIN_SW_ROOM_WHITE, pinLevel(PIN_SW_ROOM_WHITE), PIN_SW_ROOM_RED, pinLevel(PIN_SW_ROOM_RED));
    Serial.printf("Schalter 1 real: %s\n", headName(physicalHead()));
    Serial.printf("Schalter 1 sim : %s\n", g_simHeadValid ? headName(g_simHead) : "-");
    Serial.printf("Schalter 1 gilt: %s (%s)\n", headName(effectiveHead()),
                  g_headArmed ? "scharf" : "NICHT scharf - erst MITTE");
    Serial.printf("Schalter 2 real: %s\n", roomName(g_input.getRoomPos()));
    Serial.printf("Schalter 2 sim : %s\n", g_simRoomValid ? roomName(g_simRoom) : "-");
    Serial.printf("Schalter 2 gilt: %s\n", roomName(effectiveRoomPos()));

    Serial.print(F("Matrix        : "));
    printMatrixState();
    Serial.println();
    const bool relayOn = g_engine.isRoomSafelightOn();
    Serial.printf("Relais GPIO%u : %s (Pegel %s)%s\n", PIN_RELAY_LIGHT, relayOn ? "AN" : "AUS",
                  (relayOn ? cfg::RELAY_ON : cfg::RELAY_OFF) == LOW ? "LOW" : "HIGH",
                  g_engine.isRoomlightOverride() ? " [Raum WEISS: gesperrt]" : "");
    if (st == STATE_BURN_WAIT || st == STATE_BURN_SETUP || st == STATE_BURN ||
        (st == STATE_PAUSED && g_engine.isBurnExposure())) {
        const BurnView burn = g_engine.getBurnView();
        Serial.printf("Nachbelichtung: G:%s +%.2f EV (Step %s), Zusatz %.2fs, Hauptzeit %.2fs, BURN? %lus%s\n",
                      ExposureEngine::gradeLabel(burn.grade), burn.offsetEv, fstopStepLabel(burn.stepSize),
                      burn.additionalTimeMs / 1000.0f, burn.baseTimeMs / 1000.0f,
                      static_cast<unsigned long>((burn.waitRemainingMs + 999) / 1000),
                      burn.durationValid ? "" : " [Zusatzzeit ungueltig]");
    }
    if (st == STATE_EXPOSE || st == STATE_BURN || st == STATE_PAUSED) {
        const ExposureProgress p = g_engine.getProgress();
        Serial.printf("Restzeit      : %.1fs (%.1fs / %.1fs, %u%%)%s\n", p.remainingMs / 1000.0f,
                      p.elapsedMs / 1000.0f, g_engine.getTargetMs() / 1000.0f,
                      static_cast<unsigned>(p.progressFraction * 100.0f), p.isPaused ? " PAUSIERT" : "");
    } else {
        Serial.println(F("Restzeit      : -"));
    }
    Serial.printf("AS7341        : %s\n", g_engine.isSensorAvailable() ? "verbunden" : "nicht verbunden");
    Serial.printf("TSL2591-Sonde : %s | Messmodus: %s\n", g_densito.isPresent() ? "verbunden" : "nicht verbunden",
                  g_measureMode ? "AKTIV" : "aus");
    Serial.printf("Profil        : %s (%s)\n", activeProfile().name,
                  g_cal.activeSlot() == 0 ? "Standard, einkompiliert" : "NVS-Slot");
    Serial.printf("Kalibrierung  : %s\n", g_cal.isActive() ? "Assistent AKTIV" : "inaktiv");
    printSlots();
}

void printAS7341Bus(TwoWire &wire, uint8_t bus, uint8_t sda, uint8_t scl) {
    const uint32_t clock = wire.getClock();
    Serial.printf("[I2C%u] %lu Hz, SDA GPIO%u=%s, SCL GPIO%u=%s: ", bus,
                  static_cast<unsigned long>(clock), sda, pinLevel(sda), scl, pinLevel(scl));
    if (clock == 0) {
        Serial.println(F("Bus nicht gestartet"));
        return;
    }

    constexpr uint8_t addr = cfg::I2C_ADDR_AS7341;
    wire.beginTransmission(addr);
    const uint8_t status = wire.endTransmission();
    if (status != 0) {
        Serial.printf("0x%02X antwortet nicht (Wire-Fehler %u)\n", addr, status);
        return;
    }

    wire.beginTransmission(addr);
    if (wire.write(AS7341_WHOAMI) != 1) {
        wire.endTransmission();
        Serial.printf("0x%02X ACK, WHOAMI konnte nicht angefordert werden\n", addr);
        return;
    }
    if (wire.endTransmission(false) != 0 ||
        wire.requestFrom(static_cast<uint16_t>(addr), size_t{1}, true) != 1) {
        Serial.printf("0x%02X ACK, WHOAMI nicht lesbar\n", addr);
        return;
    }
    const int id = wire.read();
    if (id < 0) {
        Serial.printf("0x%02X ACK, WHOAMI fehlt\n", addr);
        return;
    }
    Serial.printf("0x%02X ACK, WHOAMI 0x%02X (%s)\n", addr, static_cast<unsigned>(id),
                  (id >> 2) == AS7341_CHIP_ID ? "AS7341" : "kein AS7341");
}

void printAS7341Diagnostics() {
    if (g_engine.getState() != STATE_IDLE) {
        Serial.println(F("[I2C] AS7341-Diagnose nur im Leerlauf (IDLE)"));
        return;
    }
    printAS7341Bus(Wire, 0, PIN_I2C0_SDA, PIN_I2C0_SCL);
    printAS7341Bus(Wire1, 1, PIN_I2C1_SDA, PIN_I2C1_SCL);

    constexpr uint32_t slowClock = 100000;
    if (cfg::I2C1_FREQ_HZ == slowClock || Wire1.getClock() == 0) {
        return;
    }
    if (!Wire1.setClock(slowClock)) {
        Serial.println(F("[WARN] I2C1: Diagnose mit 100 kHz nicht moeglich"));
        return;
    }
    printAS7341Bus(Wire1, 1, PIN_I2C1_SDA, PIN_I2C1_SCL);
    if (!Wire1.setClock(cfg::I2C1_FREQ_HZ)) {
        Serial.println(F("[WARN] I2C1: Normalen Bustakt nicht wiederhergestellt"));
    }
}

void handleSerial() {
    while (Serial.available() > 0) {
        const char c = static_cast<char>(Serial.read());
        if (g_engine.getState() == STATE_BURN_WAIT &&
            (c == 's' || c == 'a' || c == 'e' || c == 'm' || c == 'z' || c == 'p' || c == 'P')) {
            g_engine.abort();
            continue;
        }
        switch (c) {
            case 'f': simHead(HEAD_FOCUS);   break;
            case 'c': simHead(HEAD_CENTER);  break;
            case 'r': simHead(HEAD_RED);     break;
            case 'l': simRoomToggle();       break;
            case 's': pressStart();          break;
            case 'a': pressAbort();          break;
            case 'b': g_engine.confirmBurn(); break;
            case '+': adjustTimeEncoder(+1);    break;
            case '-': adjustTimeEncoder(-1);    break;
            case 'e': pressFStopShort();       break;
            case 'm': toggleTimeMode();         break;
            case 'z': resetFStopOffset();       break;
            case '>': adjustGrade(+1);       break;
            case '<': adjustGrade(-1);       break;
            case '?': printStatus();         break;
            case 'p': triggerMeasurement();  break;
            case 'P': setMeasureMode(!g_measureMode); break;
            case 'i': toggleIoMonitor();     break;
            case 'I': printAS7341Diagnostics(); break;
            default: break;  // ignore CR/LF and unknown characters
        }
    }
}

/// Progress log once per full second during EXPOSE.
void logProgress() {
    static uint32_t lastSec = 0;
    if (g_engine.getState() != STATE_EXPOSE && g_engine.getState() != STATE_BURN) {
        if (g_engine.getState() != STATE_PAUSED) {
            lastSec = 0;
        }
        return;
    }
    const ExposureProgress p = g_engine.getProgress();
    const uint32_t sec = p.elapsedMs / 1000;
    if (sec != lastSec) {
        lastSec = sec;
        Serial.printf("[%s] %.1fs / %.1fs (%u%%)\n",
                      g_engine.getState() == STATE_BURN ? "BURN" : "EXPOSE", p.elapsedMs / 1000.0f,
                      g_engine.getTargetMs() / 1000.0f,
                      static_cast<unsigned>(p.progressFraction * 100.0f));
    }
}

}  // namespace

void setup() {
    initOutputs();  // Relay first: safe state as early as possible
    // Right after: pinMode() detaches GPIO 43 from UART0 TX (boot log) so UP does not drive against an output
    const bool inputOk = g_input.init();

    Serial.begin(cfg::SERIAL_BAUD);
    initI2C();

    if (!inputOk) {
        Serial.println(F("[FAULT] InputManager-Initialisierung fehlgeschlagen"));
    }
    if (!g_engine.init()) {
        Serial.println(F("[FAULT] ExposureEngine-Initialisierung fehlgeschlagen"));
    }
    g_engine.setFlashInterlock(splitFlashInterlock);
    g_engine.setLightStartHook(renderExposureStart);
    g_cal.init(g_engine, g_densito, g_display);  // load NVS profile (fallback: default profile); before the banner
    printBanner();
    const bool probeOk = g_densito.begin(Wire);  // missing probe: warning, no hang
    g_display.setProbeAvailable(probeOk);
    armHeadSwitch();  // Boot protection: matrix stays dark even if the lever is already on FOCUS/RED
    applyRoomSwitch();  // Room switch: WHITE blocks, RED enables the safelight relay, CENTER = relay off

    // Display last: init() blocks once for approx. 1.1 s; matrix/relay are already safe by then.
    g_display.init();
}

void loop() {
    g_input.update();
    dropSimulationOnPhysicalChange();
    applyRoomSwitch();
    guardCalibration();  // before handleHeadSwitch(): abort disarms the lever
    handleHeadSwitch();
    updateMeasureLifecycle();
    if (g_ioMonitor) {
        runIoMonitor(false);
    } else {
        handleEncoders();
        handleButtons();
    }
    handleSerial();
    g_engine.update();  // before the display: end of exposure is never delayed by I2C output
    g_cal.update();     // right after the engine: wizard's end of exposure/measurement
    logProgress();
    updateDisplayData();
    g_display.update(g_engine.getState(), g_params, activeProfile(), g_engine.getProgress(),
                     g_engine.isSensorAvailable(), g_engine.getDoseBlue(), g_engine.getDoseGreen(),
                     g_engine.getFaultReason());
}

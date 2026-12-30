/**
 * @file ExposureEngine.cpp
 * @brief Exposure engine implementation (see ExposureEngine.h).
 */

#include "ExposureEngine.h"

#include <Wire.h>
#include <math.h>

#include "pins.h"
#include "FStop.h"
#include "Burn.h"
#include "DoseControl.h"

namespace {

const char *const kStateNames[] = {"IDLE", "ENLARGER_FOCUS", "ENLARGER_SAFE_RED", "EXPOSE", "PAUSED",
                                 "BURN_WAIT", "BURN_SETUP", "BURN", "CALIBRATE", "FAULT"};

const char *const kGradeLabels[NUM_GRADES] = {
    "00", "0.0", "0.5", "1.0", "1.5", "2.0", "2.5", "3.0", "3.5", "4.0", "4.5", "5.0",
};

inline float toSeconds(uint32_t ms) { return static_cast<float>(ms) / 1000.0f; }

}  // namespace

ExposureEngine::ExposureEngine()
    : m_pixels(cfg::NUM_PIXELS, PIN_NEOPIXEL, NEO_GRB + NEO_KHZ800) {}

const char *ExposureEngine::stateName(SystemState state) {
    return state <= STATE_FAULT ? kStateNames[state] : "?";
}

const char *ExposureEngine::gradeLabel(GradeIndex grade) {
    return grade < NUM_GRADES ? kGradeLabels[grade] : "?";
}

// ---------------------------------------------------------------------------
// Initialization
// ---------------------------------------------------------------------------
bool ExposureEngine::init() {
    // Buzzer: LEDC channel, idle level LOW (duty 0)
    ledcSetup(cfg::BUZZER_LEDC_CHANNEL, cfg::BUZZER_FREQ_HZ, 8);
    ledcAttachPin(PIN_BUZZER, cfg::BUZZER_LEDC_CHANNEL);
    ledcWriteTone(cfg::BUZZER_LEDC_CHANNEL, 0);

    m_pixels.begin();
    if (m_pixels.getPixels() == nullptr) {
        Serial.println(F("[FAULT] Matrix: Pixelpuffer konnte nicht angelegt werden"));
        setRoomSafelight(true);
        return false;
    }
    showColor(0, 0, 0);
    setRoomSafelight(true);  // IDLE: room safelight on

    m_sensorOk = initializeSensor();
    m_lastSensorReconnectMs = millis();
    if (m_sensorOk) {
        Serial.println(F("[ENGINE] AS7341 initialisiert (Wire1, 0x39)"));
    } else {
        Serial.println(F("[WARN] AS7341 nicht initialisiert - Belichtung laeuft rein zeitgesteuert"));
    }

    m_state = STATE_IDLE;
    return true;
}

bool ExposureEngine::initializeSensor() {
    if (!m_sensor.begin(cfg::I2C_ADDR_AS7341, &Wire1)) {
        return false;
    }
    return m_sensor.enableLED(false) && m_sensor.setATIME(cfg::AS7341_ATIME_VAL) &&
           m_sensor.setASTEP(cfg::AS7341_ASTEP_VAL) && m_sensor.setGain(AS7341_GAIN_16X);
}

// ---------------------------------------------------------------------------
// Hardware helpers
// ---------------------------------------------------------------------------
void ExposureEngine::setRoomSafelight(bool on) {
    m_roomWanted = on;
    applyRelay();
}

void ExposureEngine::applyRelay() {
    // Red room safelight only with the room switch at RED and only when the state machine allows it
    // (off during exposure, focus and measurement flash). WHITE/CENTER: relay always off.
    m_roomSafelightOn = m_roomWanted && m_roomRedSelected && !m_roomOverride;
    digitalWrite(PIN_RELAY_LIGHT, m_roomSafelightOn ? cfg::RELAY_ON : cfg::RELAY_OFF);
}

void ExposureEngine::setRoomRedSelected(bool selected) {
    if (selected == m_roomRedSelected) {
        return;
    }
    m_roomRedSelected = selected;
    applyRelay();
    Serial.printf("[ENGINE] Raumschalter ROT %s (Relais %s)\n", selected ? "AN" : "AUS",
                  m_roomSafelightOn ? "AN" : "AUS");
}

void ExposureEngine::setRoomlightOverride(bool overrideActive) {
    if (overrideActive == m_roomOverride) {
        return;
    }
    m_roomOverride = overrideActive;
    applyRelay();
    Serial.printf("[ENGINE] Raumschalter WEISS %s\n", overrideActive ? "AN (Start/Weiter/Kalibrierung gesperrt)" : "AUS");
    if (overrideActive && (m_state == STATE_EXPOSE || m_state == STATE_BURN)) {
        playErrorTone();  // a running exposure is intentionally not aborted
        Serial.println(F("[WARN] Weisses Raumlicht waehrend laufender Belichtung eingeschaltet!"));
    }
}

void ExposureEngine::showColor(uint8_t r, uint8_t g, uint8_t b) {
    m_pixels.fill(m_pixels.Color(r, g, b), 0, cfg::NUM_PIXELS);
    m_pixels.show();
}

void ExposureEngine::setState(SystemState to) {
    const SystemState from = m_state;
    m_state = to;
    Serial.printf("[ENGINE] State: %s -> %s", stateName(from), stateName(to));
    if (to == STATE_EXPOSE || to == STATE_BURN) {
        Serial.printf(" (Time: %.1fs, Grade: %s, G:%u B:%u)", toSeconds(m_targetMs),
                      gradeLabel(m_grade), m_pwmGreen, m_pwmBlue);
    }
    Serial.println();
}

uint32_t ExposureEngine::elapsedNow(uint32_t nowMs) const {
    return (m_state == STATE_EXPOSE || m_state == STATE_BURN)
               ? m_accumMs + (nowMs - m_segStartMs) : m_accumMs;
}

// ---------------------------------------------------------------------------
// Buzzer (non-blocking)
// ---------------------------------------------------------------------------
void ExposureEngine::startBeeps(uint8_t count, uint16_t freqHz, uint16_t onMs) {
    if (count == 0) {
        stopBeeps();
        return;
    }
    m_beepsLeft   = count;
    m_beepHz      = freqHz;
    m_beepOnMs    = onMs;
    m_beepOn      = true;
    m_beepPhaseMs = millis();
    ledcWriteTone(cfg::BUZZER_LEDC_CHANNEL, m_beepHz);
}

void ExposureEngine::stopBeeps() {
    m_beepsLeft = 0;
    m_beepOn    = false;
    ledcWriteTone(cfg::BUZZER_LEDC_CHANNEL, 0);
}

void ExposureEngine::updateBuzzer(uint32_t nowMs) {
    if (m_beepsLeft == 0) {
        return;
    }
    if (m_beepOn) {
        if (nowMs - m_beepPhaseMs >= m_beepOnMs) {
            ledcWriteTone(cfg::BUZZER_LEDC_CHANNEL, 0);
            m_beepOn = false;
            --m_beepsLeft;
            m_beepPhaseMs = nowMs;
        }
    } else if (nowMs - m_beepPhaseMs >= cfg::BUZZER_GAP_MS) {
        ledcWriteTone(cfg::BUZZER_LEDC_CHANNEL, m_beepHz);
        m_beepOn      = true;
        m_beepPhaseMs = nowMs;
    }
}

// ---------------------------------------------------------------------------
// Control commands
// ---------------------------------------------------------------------------
void ExposureEngine::startExposure(const ExposureParams &params, const PaperProfile &profile) {
    // Start lock: only from STATE_IDLE (head dark); in FOCUS/SAFE_RED the head stays dark
    if (m_state != STATE_IDLE) {
        Serial.printf("[ENGINE] Start ignoriert (State: %s)\n", stateName(m_state));
        return;
    }
    if (m_roomOverride) {
        playErrorTone();
        Serial.println(F("[ENGINE] Start GESPERRT: Raumschalter WEISS"));
        return;
    }
    if (params.grade >= NUM_GRADES) {
        Serial.println(F("[ENGINE] Start ignoriert (ungueltige Gradation)"));
        return;
    }

    m_burnBaseTimeMs = effectiveTimeMs(params);
    m_burnProfile = profile;
    m_burnMainGrade = params.grade;
    // Follow-up print: offer the last started burn again (extra time is relative to the main time)
    m_burnGrade = m_burnRemembered ? m_rememberedBurnGrade : params.grade;
    m_burnStep = params.stepSize;
    m_burnOffsetEv = m_burnRemembered ? m_rememberedBurnOffsetEv : cfg::BURN_DEFAULT_OFFSET_EV;
    beginExposure(m_burnBaseTimeMs, params.grade, profile.grades[params.grade], false);
}

bool ExposureEngine::setDoseReference(const DoseReference &reference) {
    m_doseReferenceValid = cfg::CLOSED_LOOP_ENABLED && dose::validReference(reference);
    m_doseReference = m_doseReferenceValid ? reference : DoseReference{};
    if (!m_doseReferenceValid) {
        Serial.println(F("[DOSE] Closed-Loop deaktiviert: keine gueltige Kopf-Referenz"));
    } else {
        Serial.printf("[DOSE] Kopf-Referenz geladen (Gruen %lu/s, Blau %lu/s)\n",
                      static_cast<unsigned long>(reference.greenCountsPerSecond),
                      static_cast<unsigned long>(reference.blueCountsPerSecond));
    }
    return m_doseReferenceValid;
}

bool ExposureEngine::setFocusBrightnessPercent(uint8_t percent) {
    if (percent < cfg::FOCUS_MIN_PERCENT || percent > cfg::FOCUS_MAX_PERCENT) {
        return false;
    }
    m_focusBrightnessPercent = percent;
    Serial.printf("[SETUP] Fokushelligkeit: %u%% (PWM %u)\n", percent, getFocusBrightnessPwm());
    return true;
}

void ExposureEngine::beginExposure(uint32_t durationMs, GradeIndex grade,
                                   const PaperProfile::GradeSetting &setting, bool burn) {
    m_targetMs = durationMs;
    m_grade = grade;
    m_pwmGreen = setting.pwmGreen;
    m_pwmBlue = setting.pwmBlue;
    m_runningBurn = burn;
    m_accumMs   = 0;
    m_lastClickSec = 0;
    m_doseBlue  = 0;
    m_doseGreen = 0;
    m_doseBlueCountMs  = 0;
    m_doseGreenCountMs = 0;
    m_haveSample = false;
    m_doseCorrectionEv = 0.0f;
    m_closedLoopActive = false;
    m_doseTargetCounts = 0;
    m_faultReason = "";
    stopBeeps();

    if (m_sensorOk && m_doseReferenceValid && dose::supportedExposure(durationMs) &&
        dose::targetCounts(m_doseReference, setting.pwmGreen, setting.pwmBlue, durationMs,
                           m_doseTargetCounts)) {
        m_closedLoopActive = true;
    } else if (!m_doseReferenceValid) {
        Serial.println(F("[WARN] Keine Kopf-Referenz - Belichtung rein zeitgesteuert"));
    } else if (!dose::supportedExposure(durationMs)) {
        Serial.println(F("[WARN] Belichtung unter 500 ms - Closed-Loop nicht ausreichend aufgeloest"));
    } else if (m_sensorOk) {
        Serial.println(F("[WARN] Keine wirksame Kanal-PWM - Closed-Loop nicht verfuegbar"));
    }

    if (m_lightStartHook) {
        const ExposureProgress progress{0, durationMs, 0.0f, false};
        m_lightStartHook(burn ? STATE_BURN : STATE_EXPOSE, grade, progress);
    }

    // Exposure timing starts right before light-on (show() latency is symmetric)
    setRoomSafelight(false);
    m_segStartMs = millis();
    showColor(0, m_pwmGreen, m_pwmBlue);

    const uint32_t now = millis();
    m_lastPollMs = now;
    m_lastSensorDataMs = now;
    m_lastSampleMs = m_segStartMs;  // dose counts from light-on, not from the first integration cycle
    if (m_sensorOk) {
        m_sensor.startReading();
        m_sensorLowBankPending = true;
    } else {
        Serial.println(F("[WARN] Kein AS7341 - rein zeitgesteuerte Belichtung"));
        m_sensorLowBankPending = false;
    }

    setState(burn ? STATE_BURN : STATE_EXPOSE);
    if (m_closedLoopActive) {
        Serial.printf("[DOSE] Closed-Loop aktiv, Sollzaehler %llu\n",
                      static_cast<unsigned long long>(m_doseTargetCounts));
    }
}

BurnView ExposureEngine::getBurnView() const {
    const float duration = burnAdditionalTimeMs(m_burnBaseTimeMs, m_burnOffsetEv, m_burnProfile,
                                                m_burnMainGrade, m_burnGrade);
    return {m_burnBaseTimeMs,
            m_state == STATE_BURN_WAIT ? burnPromptRemainingMs(m_burnWaitSinceMs, millis()) : 0,
            m_burnOffsetEv, duration, m_burnStep, m_burnGrade, burnDurationValid(duration), m_runningBurn};
}

bool ExposureEngine::confirmBurn() {
    if (m_state != STATE_BURN_WAIT) {
        Serial.println(F("[BURN] OK ignoriert: keine BURN-Abfrage aktiv"));
        return false;
    }
    if (burnPromptRemainingMs(m_burnWaitSinceMs, millis()) == 0) {
        Serial.println(F("[BURN] 30-s-Frist abgelaufen"));
        abort();
        return false;
    }
    setState(STATE_BURN_SETUP);
    playConfirmTone();
    return true;
}

void ExposureEngine::startBurn() {
    if (m_state != STATE_BURN_SETUP) {
        Serial.println(F("[BURN] Start ignoriert: Nachbelichtung nicht bestaetigt"));
        return;
    }
    if (m_roomOverride) {
        playErrorTone();
        Serial.println(F("[BURN] Start GESPERRT: Raumschalter WEISS"));
        return;
    }
    const BurnView view = getBurnView();
    if (!view.durationValid || m_burnGrade >= NUM_GRADES) {
        playErrorTone();
        Serial.println(F("[BURN] Start GESPERRT: Zusatzzeit ausserhalb 0.1..99.9 s oder Gradation ungueltig"));
        return;
    }
    m_burnRemembered = true;
    m_rememberedBurnGrade = m_burnGrade;
    m_rememberedBurnOffsetEv = m_burnOffsetEv;
    beginExposure(static_cast<uint32_t>(view.additionalTimeMs + 0.5f), m_burnGrade,
                  m_burnProfile.grades[m_burnGrade], true);
}

void ExposureEngine::adjustBurnTime(int32_t steps) {
    if (m_state != STATE_BURN_SETUP || steps == 0) {
        return;
    }
    m_burnOffsetEv = fmaxf(0.0f, fstopAdvance(m_burnOffsetEv, m_burnStep, steps));
    Serial.printf("[BURN] Zuschlag: +%.2f EV -> Zusatz %.2fs (Hauptzeit %.2fs)\n",
                  m_burnOffsetEv, getBurnView().additionalTimeMs / 1000.0f, toSeconds(m_burnBaseTimeMs));
}

void ExposureEngine::adjustBurnGrade(int32_t steps) {
    if (m_state != STATE_BURN_SETUP || steps == 0) {
        return;
    }
    int32_t grade = static_cast<int32_t>(m_burnGrade) + steps;
    if (grade < 0) grade = 0;
    if (grade >= NUM_GRADES) grade = NUM_GRADES - 1;
    m_burnGrade = static_cast<GradeIndex>(grade);
    Serial.printf("[BURN] Gradation: %s\n", gradeLabel(m_burnGrade));
}

bool ExposureEngine::resetBurnMemory() {
    const bool wasRemembered = m_burnRemembered;
    m_burnRemembered = false;
    m_rememberedBurnGrade = cfg::DEFAULT_GRADE;
    m_rememberedBurnOffsetEv = cfg::BURN_DEFAULT_OFFSET_EV;
    if (wasRemembered) {
        Serial.println(F("[BURN] Gemerkte Nachbelichtung verworfen"));
    }
    return wasRemembered;
}

void ExposureEngine::cycleBurnStep() {
    if (m_state == STATE_BURN_SETUP) {
        m_burnStep = fstopNextStep(m_burnStep);
        Serial.printf("[BURN] Schrittweite: %s EV\n", fstopStepLabel(m_burnStep));
    }
}

void ExposureEngine::pause() {
    if (m_state != STATE_EXPOSE && m_state != STATE_BURN) {
        return;
    }
    const uint32_t pauseMs = millis();
    m_accumMs += pauseMs - m_segStartMs;  // freeze remaining time exactly
    showColor(0, 0, 0);
    if (m_closedLoopActive && m_haveSample) {
        // Book light since the last sample at its rate (the partial cycle is discarded)
        accumulateDose(m_lastSampleGreen, m_lastSampleBlue, pauseMs);
    }
    setRoomSafelight(true);
    stopBeeps();

    if (m_accumMs >= m_targetMs) {  // time had already elapsed -> finish normally
        finishExposure();
        return;
    }
    setState(STATE_PAUSED);
    Serial.printf("[ENGINE] PAUSED at %.1fs (Remaining: %.1fs)\n", toSeconds(m_accumMs),
                  toSeconds(m_targetMs - m_accumMs));
}

void ExposureEngine::resume() {
    if (m_state != STATE_PAUSED) {
        return;
    }
    if (m_roomOverride) {
        playErrorTone();
        Serial.println(F("[ENGINE] Resume GESPERRT: Raumschalter WEISS"));
        return;
    }
    if (m_lightStartHook) {
        const uint32_t remaining = m_targetMs > m_accumMs ? m_targetMs - m_accumMs : 0;
        const ExposureProgress progress{
            m_accumMs, remaining,
            m_targetMs ? static_cast<float>(m_accumMs) / static_cast<float>(m_targetMs) : 0.0f, false};
        m_lightStartHook(m_runningBurn ? STATE_BURN : STATE_EXPOSE, m_grade, progress);
    }
    setRoomSafelight(false);
    m_segStartMs = millis();
    showColor(0, m_pwmGreen, m_pwmBlue);

    const uint32_t now = millis();
    m_lastClickSec     = m_accumMs / 1000;
    m_lastPollMs       = now;
    m_lastSensorDataMs = now;
    m_lastSampleMs     = m_segStartMs;
    if (m_sensorOk) {
        m_sensor.startReading();  // discard the partial measurement cycle (light was off)
        m_sensorLowBankPending = true;
    }

    setState(m_runningBurn ? STATE_BURN : STATE_EXPOSE);
}

void ExposureEngine::abort() {
    if (m_state != STATE_EXPOSE && m_state != STATE_PAUSED && m_state != STATE_BURN &&
        m_state != STATE_BURN_WAIT && m_state != STATE_BURN_SETUP) {
        return;
    }
    const uint32_t elapsed = elapsedNow(millis());
    showColor(0, 0, 0);
    setRoomSafelight(true);
    stopBeeps();
    setState(STATE_IDLE);
    Serial.printf("[ENGINE] Exposure ABORTED at %.1fs\n", toSeconds(elapsed));
    m_accumMs = 0;
    m_runningBurn = false;
}

void ExposureEngine::setEnlargerFocus(bool active) {
    if (active) {
        if (m_state == STATE_ENLARGER_FOCUS) {
            return;
        }
        // Paper protection: only from IDLE; in ENLARGER_SAFE_RED (and any other state) the head stays dark
        if (m_state != STATE_IDLE) {
            Serial.printf("[ENGINE] Fokus-Weiss GESPERRT (State: %s)\n", stateName(m_state));
            return;
        }
        setRoomSafelight(false);
        const uint8_t focusPwm = getFocusBrightnessPwm();
        showColor(focusPwm, focusPwm, focusPwm);
        setState(STATE_ENLARGER_FOCUS);
    } else if (m_state == STATE_ENLARGER_FOCUS) {
        showColor(0, 0, 0);
        setRoomSafelight(true);
        setState(STATE_IDLE);
    }
}

void ExposureEngine::setEnlargerSafeRed(bool active) {
    if (active) {
        if (m_state == STATE_ENLARGER_SAFE_RED) {
            return;
        }
        if (m_state != STATE_IDLE) {
            Serial.printf("[ENGINE] Rotfilter ignoriert (State: %s)\n", stateName(m_state));
            return;
        }
        showColor(cfg::ENLARGER_RED_PWM, 0, 0);
        setRoomSafelight(true);
        setState(STATE_ENLARGER_SAFE_RED);
    } else if (m_state == STATE_ENLARGER_SAFE_RED) {
        showColor(0, 0, 0);
        setState(STATE_IDLE);
    }
}

void ExposureEngine::playErrorTone() {
    startBeeps(1, cfg::BUZZER_FREQ_ERROR, cfg::BUZZER_ERROR_MS);
}

void ExposureEngine::playConfirmTone() {
    startBeeps(1, cfg::BUZZER_FREQ_CONFIRM, cfg::BUZZER_CONFIRM_MS);
}

void ExposureEngine::playMeasureTone() {
    startBeeps(1, cfg::BUZZER_FREQ_MEASURE, cfg::BUZZER_MEASURE_MS);
}

void ExposureEngine::playDoubleConfirmTone() {
    startBeeps(2, cfg::BUZZER_FREQ_CONFIRM, cfg::BUZZER_CONFIRM_MS);
}

bool ExposureEngine::flashInterlockOk() const {
    return m_flashInterlock && m_flashInterlock(m_state);
}

void ExposureEngine::interruptFlash(Densitometer &probe, ChannelReading &out) {
    showColor(0, 0, 0);
    probe.captureCancel();
    out = ChannelReading{};
    out.quality = CHQ_INTERLOCK;
    Serial.println(F("[WARN] Messblitz durch Interlock abgebrochen"));
}

bool ExposureEngine::flashChannel(Densitometer &probe, uint8_t r, uint8_t g, uint8_t b, float calFactor,
                                  uint32_t minFlashMs, uint32_t timeoutMs, ChannelReading &out) {
    if (!flashInterlockOk()) {
        interruptFlash(probe, out);
        return false;
    }
    showColor(r, g, b);
    const uint32_t startMs = millis();

    if (!probe.captureStart(calFactor)) {
        if (!flashInterlockOk()) {
            interruptFlash(probe, out);
        } else {
            out         = ChannelReading{};
            out.quality = CHQ_BUS_ERROR;
        }
        return false;
    }
    for (;;) {
        if (!flashInterlockOk()) {
            interruptFlash(probe, out);
            return false;
        }
        const uint32_t now = millis();
        updateBuzzer(now);

        const bool done = (probe.capturePoll(out) == CAPTURE_DONE);
        if (!flashInterlockOk()) {
            interruptFlash(probe, out);
            return false;
        }
        if (done && out.quality != CHQ_OK) {
            return false;
        }
        if (done && now - startMs >= minFlashMs) {
            return true;  // reading available and minimum flash duration reached
        }
        if (now - startMs >= timeoutMs) {
            probe.captureCancel();
            out         = ChannelReading{};
            out.quality = CHQ_TIMEOUT;
            return false;
        }
        delay(2);  // wait bounded by timeoutMs; yields the CPU to the scheduler
    }
}

bool ExposureEngine::runSplitMeasurement(Densitometer &probe, SplitReading &out) {
    out = SplitReading{};
    out.green.quality = CHQ_TIMEOUT;
    out.blue.quality  = CHQ_TIMEOUT;

    const bool calibrate = (m_state == STATE_CALIBRATE);
    if (m_state != STATE_ENLARGER_FOCUS && !(calibrate && !m_calExposing)) {
        Serial.printf("[ENGINE] Messblitz ignoriert (State: %s)\n", stateName(m_state));
        return false;
    }
    if (!probe.isPresent()) {
        out.green.quality = CHQ_BUS_ERROR;
        out.blue.quality  = CHQ_BUS_ERROR;
        return false;
    }

    const uint32_t flashMs   = calibrate ? cfg::CAL_SPLIT_FLASH_MS : cfg::SPLIT_FLASH_MS;
    const uint32_t timeoutMs = calibrate ? cfg::CAL_MEASURE_TIMEOUT_MS : cfg::SPLIT_TIMEOUT_MS;

    if (calibrate) {
        setRoomSafelight(false);  // blank-field measurement without stray light (in FOCUS the relay is already off)
    }
    bool ok = flashChannel(probe, 0, 255, 0, cfg::TSL_CAL_GREEN, flashMs, timeoutMs, out.green);
    if (ok) {
        ok = flashChannel(probe, 0, 0, 255, cfg::TSL_CAL_BLUE, flashMs, timeoutMs, out.blue);
    }
    if (out.green.quality != CHQ_INTERLOCK && out.blue.quality != CHQ_INTERLOCK && !flashInterlockOk()) {
        ChannelReading &interrupted = out.green.quality == CHQ_OK ? out.blue : out.green;
        interruptFlash(probe, interrupted);
        ok = false;
    }
    const bool interrupted = out.green.quality == CHQ_INTERLOCK || out.blue.quality == CHQ_INTERLOCK;
    if (calibrate) {
        showColor(0, 0, 0);
        setRoomSafelight(true);
    } else if (interrupted) {
        setEnlargerFocus(false);
    } else {
        const uint8_t focusPwm = getFocusBrightnessPwm();
        showColor(focusPwm, focusPwm, focusPwm);
    }

    return ok && Densitometer::combineEv(out.green, out.blue, out.effectiveEv);
}

// ---------------------------------------------------------------------------
// Calibration mode
// ---------------------------------------------------------------------------
bool ExposureEngine::enterCalibration() {
    if (m_state != STATE_IDLE) {
        Serial.printf("[ENGINE] Kalibrierung gesperrt (State: %s)\n", stateName(m_state));
        return false;
    }
    if (m_roomOverride) {
        playErrorTone();
        Serial.println(F("[ENGINE] Kalibrierung GESPERRT: Raumschalter WEISS"));
        return false;
    }
    showColor(0, 0, 0);
    setRoomSafelight(true);
    m_calExposing = false;
    m_calDone     = false;
    m_doseReferenceMeasuring = false;
    m_doseReferenceMeasurementFailed = false;
    setState(STATE_CALIBRATE);
    return true;
}

void ExposureEngine::leaveCalibration() {
    if (m_state != STATE_CALIBRATE) {
        return;
    }
    showColor(0, 0, 0);  // light off first
    setRoomSafelight(true);
    stopBeeps();
    m_calExposing = false;
    m_calDone     = false;
    m_doseReferenceMeasuring = false;
    setState(STATE_IDLE);
}

bool ExposureEngine::startCalibrationExposure(uint8_t pwmGreen, uint8_t pwmBlue, uint32_t durationMs) {
    if (m_state != STATE_CALIBRATE || m_calExposing || durationMs == 0) {
        return false;
    }
    if (m_roomOverride) {
        playErrorTone();
        Serial.println(F("[ENGINE] Kalibrierbelichtung GESPERRT: Raumschalter WEISS"));
        return false;
    }
    stopBeeps();
    m_calDone         = false;
    m_calDurationMs   = durationMs;
    m_calLastClickSec = 0;
    setRoomSafelight(false);
    m_calStartMs = millis();
    showColor(0, pwmGreen, pwmBlue);
    m_calExposing = true;
    Serial.printf("[ENGINE] Kalibrierbelichtung START (%.1fs, G:%u B:%u)\n", toSeconds(durationMs), pwmGreen,
                  pwmBlue);
    return true;
}

bool ExposureEngine::startDoseReferenceMeasurement(bool blue) {
    if (m_state != STATE_CALIBRATE || !m_sensorOk || m_calExposing) {
        Serial.println(F("[DOSE] Kopf-Referenzmessung gesperrt (Kalibriermodus/Sensor pruefen)"));
        return false;
    }
    const uint8_t pwmGreen = blue ? 0 : 255;
    const uint8_t pwmBlue = blue ? 255 : 0;
    m_pwmGreen = pwmGreen;
    m_pwmBlue = pwmBlue;
    m_doseBlue = 0;
    m_doseGreen = 0;
    m_doseReferenceCycles = 0;
    m_doseReferenceMeasurementFailed = false;
    // The duration is only a timeout; normally the measurement ends after cfg::DOSE_REF_CYCLES cycles.
    if (!startCalibrationExposure(pwmGreen, pwmBlue, dose::REFERENCE_TIMEOUT_MS)) {
        return false;
    }
    const uint32_t now = millis();
    m_lastPollMs = now;
    m_lastSensorDataMs = now;
    m_sensor.startReading();
    m_sensorLowBankPending = true;
    m_doseReferenceMeasuring = true;
    return true;
}

void ExposureEngine::abortCalibrationExposure() {
    if (!m_calExposing) {
        return;
    }
    showColor(0, 0, 0);
    setRoomSafelight(true);
    stopBeeps();
    m_calExposing = false;
    m_doseReferenceMeasuring = false;
    Serial.println(F("[ENGINE] Kalibrierbelichtung ABGEBROCHEN"));
}

uint32_t ExposureEngine::calibrationRemainingMs() const {
    if (!m_calExposing) {
        return 0;
    }
    if (m_doseReferenceMeasuring) {
        const uint16_t open = m_doseReferenceCycles < cfg::DOSE_REF_CYCLES
                                  ? cfg::DOSE_REF_CYCLES - m_doseReferenceCycles
                                  : 0;
        return static_cast<uint32_t>(open) * cfg::AS7341_INTEGRATION_US / dose::US_PER_MS;
    }
    const uint32_t elapsed = millis() - m_calStartMs;
    return elapsed >= m_calDurationMs ? 0 : m_calDurationMs - elapsed;
}

bool ExposureEngine::takeCalibrationExposureDone() {
    const bool done = m_calDone;
    m_calDone = false;
    return done;
}

void ExposureEngine::updateCalibrationExposure(uint32_t nowMs) {
    const uint32_t elapsed = nowMs - m_calStartMs;
    const uint32_t watchdogMs = static_cast<uint32_t>(static_cast<float>(m_calDurationMs) * cfg::DOSE_TIMEOUT_FACTOR);
    if (elapsed > watchdogMs) {
        enterFault("Zeit-Watchdog 1.3x");
        return;
    }
    if (elapsed >= m_calDurationMs) {
        if (m_doseReferenceMeasuring) {
            m_doseReferenceMeasurementFailed = true;
            Serial.println(F("[WARN] Kopf-Referenzmessung: Zyklenzahl nicht rechtzeitig erreicht"));
        }
        completeCalibrationExposure();
        return;
    }
    if (m_metronome) {
        const uint32_t sec = elapsed / 1000;
        if (sec != m_calLastClickSec) {
            m_calLastClickSec = sec;
            startBeeps(1);
        }
    }
}

void ExposureEngine::completeCalibrationExposure() {
    showColor(0, 0, 0);
    setRoomSafelight(true);
    m_calExposing = false;
    m_calDone     = true;
    m_doseReferenceMeasuring = false;
    startBeeps(2);
    Serial.println(F("[ENGINE] Kalibrierbelichtung FERTIG"));
}

uint32_t ExposureEngine::doseReferenceCountsPerSecond(bool blue) const {
    if (m_doseReferenceMeasuring || m_doseReferenceMeasurementFailed ||
        m_doseReferenceCycles != cfg::DOSE_REF_CYCLES) {
        return 0;
    }
    return dose::countsPerSecondFromCycles(blue ? m_doseBlue : m_doseGreen, m_doseReferenceCycles);
}

void ExposureEngine::clearFault() {
    if (m_state != STATE_FAULT) {
        return;
    }
    showColor(0, 0, 0);
    setRoomSafelight(true);
    m_faultReason = "";
    setState(STATE_IDLE);
}

void ExposureEngine::enterFault(const char *reason) {
    showColor(0, 0, 0);  // light off first
    setRoomSafelight(true);
    m_faultReason = reason;
    m_accumMs     = 0;
    m_runningBurn = false;
    m_closedLoopActive = false;
    m_calExposing = false;
    m_calDone     = false;
    startBeeps(3);
    setState(STATE_FAULT);
    Serial.printf("[FAULT] %s\n", reason);
}

void ExposureEngine::finishExposure() {
    if (m_closedLoopActive) {
        Serial.printf("[DOSE] Belichtung nach %.3f EV Zeitkorrektur beendet\n", m_doseCorrectionEv);
    }
    m_closedLoopActive = false;
    showColor(0, 0, 0);
    setRoomSafelight(true);
    startBeeps(2);  // acknowledgment: double beep
    m_burnWaitSinceMs = millis();
    setState(STATE_BURN_WAIT);
    Serial.printf("[ENGINE] Exposure FINISHED successfully. (Dose F3: %lu, F4: %lu%s)\n",
                  static_cast<unsigned long>(m_doseBlue), static_cast<unsigned long>(m_doseGreen),
                  m_sensorOk ? "" : ", kein Sensor");
    m_accumMs = 0;
    m_runningBurn = false;
}

// ---------------------------------------------------------------------------
// Cyclic processing
// ---------------------------------------------------------------------------
void ExposureEngine::update() {
    const uint32_t now = millis();
    updateBuzzer(now);
    if (m_state == STATE_EXPOSE || m_state == STATE_BURN) {
        updateExposure(now);
    } else if (m_state == STATE_BURN_WAIT && burnPromptRemainingMs(m_burnWaitSinceMs, now) == 0) {
        Serial.println(F("[BURN] 30-s-Frist abgelaufen"));
        abort();
    } else if (m_state == STATE_CALIBRATE && m_calExposing) {
        if (m_doseReferenceMeasuring) {
            pollSensor(now);
        }
        if (m_calExposing) {
            updateCalibrationExposure(now);
        }
    } else if (m_state == STATE_IDLE && !m_sensorOk &&
               now - m_lastSensorReconnectMs >= cfg::SENSOR_RECONNECT_MS) {
        m_sensorOk = initializeSensor();
        m_lastSensorReconnectMs = millis();
        if (m_sensorOk) {
            Serial.println(F("[ENGINE] AS7341 wieder initialisiert"));
        } else {
            Serial.println(F("[WARN] AS7341-Reconnect fehlgeschlagen"));
        }
    }
}

void ExposureEngine::updateExposure(uint32_t nowMs) {
    uint32_t elapsed = elapsedNow(nowMs);
    const uint32_t watchdogMs = static_cast<uint32_t>(static_cast<float>(m_targetMs) * cfg::DOSE_TIMEOUT_FACTOR);
    if (!m_closedLoopActive && elapsed > watchdogMs) {
        enterFault("Zeit-Watchdog 1.3x");
        return;
    }
    if (!m_closedLoopActive && elapsed >= m_targetMs) {
        finishExposure();
        return;
    }

    if (m_metronome) {
        const uint32_t sec = elapsed / 1000;
        if (sec != m_lastClickSec) {
            m_lastClickSec = sec;
            startBeeps(1);
        }
    }

    pollSensor(nowMs);
    if (m_state != STATE_EXPOSE && m_state != STATE_BURN) {
        return;
    }

    elapsed = elapsedNow(nowMs);
    if (m_closedLoopActive) {
        if (static_cast<uint64_t>(elapsed) * 100 >
            static_cast<uint64_t>(m_targetMs) * dose::CORRECTION_MAX_PERCENT) {
            enterFault("Dosis innerhalb +20% nicht erreicht");
        }
        return;
    }
    if (elapsed > watchdogMs) {
        enterFault("Zeit-Watchdog 1.3x");
    } else if (elapsed >= m_targetMs) {
        finishExposure();
    }
}

void ExposureEngine::pollSensor(uint32_t nowMs) {
    if (!m_sensorOk) {
        return;
    }
    if (nowMs - m_lastPollMs >= cfg::SENSOR_POLL_MS) {
        m_lastPollMs = nowMs;
        if (m_sensor.getIsDataReady()) {
            m_sensor.checkReadingProgress();
            if (m_sensorLowBankPending) {
                const uint16_t blue = m_sensor.getChannel(AS7341_CHANNEL_480nm_F3);
                const uint16_t green = m_sensor.getChannel(AS7341_CHANNEL_515nm_F4);
                if ((m_pwmBlue != 0 && blue >= cfg::AS7341_FULL_SCALE) ||
                    (m_pwmGreen != 0 && green >= cfg::AS7341_FULL_SCALE)) {
                    if (m_doseReferenceMeasuring) {
                        m_doseReferenceMeasurementFailed = true;
                        Serial.println(F("[WARN] Kopf-Referenzmessung: AS7341-Kanal gesaettigt"));
                    } else {
                        disableClosedLoop("AS7341-Kanal gesaettigt; Zeitsteuerung aktiv");
                    }
                } else if (m_doseReferenceMeasuring) {
                    // Reference: raw sum of fixed cycles; dead time between cycles does not matter.
                    m_doseBlue = UINT32_MAX - m_doseBlue < blue ? UINT32_MAX : m_doseBlue + blue;
                    m_doseGreen = UINT32_MAX - m_doseGreen < green ? UINT32_MAX : m_doseGreen + green;
                } else {
                    accumulateDose(green, blue, nowMs);
                    m_lastSampleGreen = green;
                    m_lastSampleBlue = blue;
                    m_haveSample = true;
                }
                m_lastSensorDataMs = nowMs;
                m_sensorLowBankPending = false;

                if (m_doseReferenceMeasuring && ++m_doseReferenceCycles >= cfg::DOSE_REF_CYCLES) {
                    completeCalibrationExposure();
                    return;
                }
                if (m_closedLoopActive &&
                    dose::doseReached(m_doseGreenCountMs, m_doseBlueCountMs, m_pwmGreen, m_pwmBlue,
                                      m_doseTargetCounts)) {
                    const uint32_t elapsed = elapsedNow(nowMs);
                    if (!dose::correctionWithinLimits(elapsed, m_targetMs)) {
                        enterFault("Dosis-Korrektur ausserhalb +/-20%");
                        return;
                    }
                    m_doseCorrectionEv =
                        log2f(static_cast<float>(elapsed) / static_cast<float>(m_targetMs));
                    finishExposure();
                    return;
                }
                // F3/F4 are in the low bank; skip the high bank, which is irrelevant for exposure.
                m_sensor.startReading();
                m_sensorLowBankPending = true;
            }
        }
    }
    if (nowMs - m_lastSensorDataMs > cfg::SENSOR_TIMEOUT_MS) {
        m_sensorOk = false;
        m_sensorLowBankPending = false;
        m_lastSensorReconnectMs = nowMs;
        if (m_doseReferenceMeasuring) {
            m_doseReferenceMeasurementFailed = true;
            playErrorTone();
            Serial.println(F("[WARN] AS7341 Datenausfall waehrend Kopf-Referenzmessung"));
            completeCalibrationExposure();
        } else if (m_closedLoopActive) {
            disableClosedLoop("AS7341 Datenausfall; Zeitsteuerung aktiv");
        } else {
            playErrorTone();
            Serial.println(F("[WARN] AS7341 Datenausfall; Zeitsteuerung aktiv"));
        }
    }
}

void ExposureEngine::accumulateDose(uint16_t green, uint16_t blue, uint32_t nowMs) {
    // Each cycle measures the rate (counts per 50.04 ms); it is booked over the full light time
    // since the last sample. Dead time from poll latency or I2C load thus drops out.
    const uint32_t intervalMs = nowMs - m_lastSampleMs;
    m_lastSampleMs = nowMs;
    m_doseGreenCountMs += dose::countMsForInterval(green, intervalMs);
    m_doseBlueCountMs += dose::countMsForInterval(blue, intervalMs);
    m_doseGreen = dose::countsFromCountMs(m_doseGreenCountMs);
    m_doseBlue = dose::countsFromCountMs(m_doseBlueCountMs);
}

void ExposureEngine::disableClosedLoop(const char *reason) {
    if (m_closedLoopActive) {
        m_closedLoopActive = false;
        playErrorTone();
        Serial.printf("[WARN] %s\n", reason);
    }
}

ExposureProgress ExposureEngine::getProgress() const {
    ExposureProgress p{};
    if (m_state != STATE_EXPOSE && m_state != STATE_PAUSED && m_state != STATE_BURN) {
        return p;
    }
    uint32_t elapsed = elapsedNow(millis());
    if (elapsed > m_targetMs) {
        elapsed = m_targetMs;
    }
    p.elapsedMs        = elapsed;
    p.remainingMs      = m_targetMs - elapsed;
    p.progressFraction = m_targetMs ? static_cast<float>(elapsed) / static_cast<float>(m_targetMs) : 0.0f;
    p.isPaused         = (m_state == STATE_PAUSED);
    return p;
}

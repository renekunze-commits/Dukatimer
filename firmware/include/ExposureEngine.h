#pragma once
/**
 * @file ExposureEngine.h
 * @brief Exposure engine with main exposure, confirmed burn and interlocks.
 *
 * - Drives the WS2812B matrix (ENLARGER_EXPOSURE green+blue, ENLARGER_FOCUS_WHITE, ENLARGER_SAFE_RED),
 *   the RAUM_SAFELIGHT relay (active-low) and the piezo buzzer (LEDC, non-blocking).
 * - Engine-side interlock: focus white and red filter can only be activated from STATE_IDLE,
 *   startExposure() only acts from STATE_IDLE; after finish/abort the head stays dark.
 *   Switch edges, boot arming and red-filter priority over white are handled in main.cpp.
 * - Exposure time is tracked exclusively via millis() (exposure master).
 *   The AS7341 (Wire1) accumulates F3 (480 nm, blue) and F4 (515 nm, green) in parallel and
 *   monitors the sensor connection as a plausibility watchdog.
 * - If the sensor is missing at init(), exposure runs purely time-based (Serial warning).
 * - No own heap allocation, no FreeRTOS tasks; call update() once per loop().
 * - The caller must start Wire1 before init() (Wire1.begin(SDA, SCL, 400 kHz)).
 */

#include <Arduino.h>
#include <Adafruit_NeoPixel.h>
#include <Adafruit_AS7341.h>
#include <stdint.h>

#include "config.h"
#include "types.h"
#include "Densitometer.h"

class ExposureEngine {
public:
    using FlashInterlock = bool (*)(SystemState state);
    /// Called after the start checks, before light-on and timing, on start, burn or resume.
    using LightStartHook = void (*)(SystemState next, GradeIndex grade, const ExposureProgress &progress);

    ExposureEngine();

    /// Initializes matrix, buzzer, relay (IDLE: RAUM_SAFELIGHT on) and AS7341.
    /// @return false if the matrix could not be initialized.
    ///         A missing AS7341 is NOT an error (purely time-based operation).
    bool init();

    /// Starts an exposure. Strictly ignored if state != STATE_IDLE
    /// (including ENLARGER_FOCUS / ENLARGER_SAFE_RED). Time = baseTimeMs * 2^fstopOffset.
    void startExposure(const ExposureParams &params, const PaperProfile &profile);
    /// Enables closed loop only with a valid head reference; false discards the reference.
    bool setDoseReference(const DoseReference &reference);
    /// Starts a head reference measurement at PWM 255 in STATE_CALIBRATE: exactly cfg::DOSE_REF_CYCLES
    /// AS7341 integration cycles (~1 s), independent of loop load.
    bool startDoseReferenceMeasurement(bool blue);
    bool doseReferenceMeasurementFailed() const { return m_doseReferenceMeasurementFailed; }
    /// Result of the last reference measurement in counts per second of light (0 = invalid/incomplete).
    uint32_t doseReferenceCountsPerSecond(bool blue) const;
    /// Configure focus white brightness (20..80 %).
    bool setFocusBrightnessPercent(uint8_t percent);
    uint8_t getFocusBrightnessPercent() const { return m_focusBrightnessPercent; }
    uint8_t getFocusBrightnessPwm() const {
        return static_cast<uint8_t>((static_cast<uint16_t>(m_focusBrightnessPercent) * 255U + 50U) / 100U);
    }
    /// BURN_WAIT -> BURN_SETUP, only within the 30 s window; does not turn on any light.
    bool confirmBurn();
    /// BURN_SETUP -> BURN, extra time relative to the original main time.
    void startBurn();
    void adjustBurnTime(int32_t steps);
    void adjustBurnGrade(int32_t steps);
    void cycleBurnStep();
    /// Discard the remembered burn (grade + EV offset of the last started BURN);
    /// subsequent main exposures again offer the main grade and cfg::BURN_DEFAULT_OFFSET_EV.
    /// @return true if a burn was remembered.
    bool resetBurnMemory();
    BurnView getBurnView() const;
    bool isBurnExposure() const { return m_runningBurn; }
    /// EXPOSE/BURN -> PAUSED: matrix off, room safelight on, remaining time frozen.
    void pause();
    /// PAUSED -> EXPOSE/BURN: room safelight off, identical PWM values for the remaining time.
    void resume();
    /// Exposure/burn including prompt/setup -> IDLE, without a further BURN prompt.
    void abort();
    /// ENLARGER_FOCUS_WHITE on/off with persisted brightness.
    /// Activate only from STATE_IDLE (hence also locked in ENLARGER_SAFE_RED): matrix white,
    /// relay OFF. Deactivate (only from ENLARGER_FOCUS): matrix off, relay ON, IDLE.
    void setEnlargerFocus(bool active);
    /// ENLARGER_SAFE_RED (R=cfg::ENLARGER_RED_PWM, G=B=0) on/off.
    /// Activate only from STATE_IDLE: matrix red, relay request ON (effective only with room switch RED).
    /// Deactivate (only from ENLARGER_SAFE_RED): matrix off, IDLE.
    void setEnlargerSafeRed(bool active);
    /// Room switch WHITE (or wiring fault): relay off, startExposure()/resume()/calibration
    /// refused (error tone). A running exposure is NOT aborted (warning tone + Serial warning).
    void setRoomlightOverride(bool overrideActive);
    /// Room switch RED: enable the red room safelight via the relay. The relay only engages while
    /// the state machine also allows it (off during EXPOSE, FOCUS, measurement flash, calibration exposure).
    void setRoomRedSelected(bool selected);
    /// FAULT -> IDLE (acknowledged by the operator).
    void clearFault();
    /// Non-blocking error tone (cfg::BUZZER_FREQ_ERROR, cfg::BUZZER_ERROR_MS), e.g. on a locked start.
    void playErrorTone();
    /// Non-blocking confirmation tone (cfg::BUZZER_FREQ_CONFIRM, cfg::BUZZER_CONFIRM_MS).
    void playConfirmTone();
    /// Non-blocking short beep after a successful measurement (cfg::BUZZER_FREQ_MEASURE, BUZZER_MEASURE_MS).
    void playMeasureTone();
    /// Non-blocking double beep (acknowledges "slot/all slots cleared").
    void playDoubleConfirmTone();

    /// Checks the switches during a measurement flash; without a callback the flash is refused.
    void setFlashInterlock(FlashInterlock interlock) { m_flashInterlock = interlock; }
    void setLightStartHook(LightStartHook hook) { m_lightStartHook = hook; }
    /// Sequential LED split measurement: matrix set to pure green (0,255,0), then pure blue (0,0,255);
    /// the probe is read for each color.
    ///  - STATE_ENLARGER_FOCUS: flash duration cfg::SPLIT_FLASH_MS, then back to focus white
    ///    at the set brightness; on interlock abort the head stays dark.
    ///  - STATE_CALIBRATE (blank-field measurement): flash duration cfg::CAL_SPLIT_FLASH_MS, then matrix dark.
    /// Blocks at most 2 x timeout per color (typ. approx. 0.3 s or 0.6 s); the buzzer sequencer keeps running.
    /// @return true if both channels were measured validly (CHQ_OK) and out.effectiveEv is set.
    bool runSplitMeasurement(Densitometer &probe, SplitReading &out);

    // --- Calibration mode (step 6) -------------------------------------------------------------------
    /// IDLE -> CALIBRATE (only from STATE_IDLE, not with room light override): matrix dark, room safelight on.
    /// @return true on successful transition.
    bool enterCalibration();
    /// CALIBRATE -> IDLE: abort running calibration exposure, matrix dark, room safelight on.
    void leaveCalibration();
    /// Monochrome calibration exposure (only in CALIBRATE, one at a time): matrix with the given
    /// PWM values (R=0), room safelight off, metronome click per second, double beep at end, 1.3x time watchdog.
    /// Touches neither STATE_IDLE parameters nor the regular exposure.
    /// @return false on a locked start (wrong state, room light override, time 0).
    bool startCalibrationExposure(uint8_t pwmGreen, uint8_t pwmBlue, uint32_t durationMs);
    /// Aborts a running calibration exposure (matrix dark, room safelight on), stays in CALIBRATE.
    void abortCalibrationExposure();
    bool     isCalibrationExposing() const { return m_calExposing; }
    uint32_t calibrationRemainingMs() const;
    /// true exactly once after a calibration exposure finished normally.
    bool     takeCalibrationExposureDone();

    /// Call exactly once per loop() iteration.
    void update();

    SystemState      getState() const { return m_state; }
    ExposureProgress getProgress() const;

    uint32_t    getTargetMs() const      { return m_targetMs; }
    bool        isSensorAvailable() const { return m_sensorOk; }
    /// true if the RAUM_SAFELIGHT relay is engaged (state machine AND room switch RED).
    bool        isRoomSafelightOn() const { return m_roomSafelightOn; }
    bool        isRoomlightOverride() const { return m_roomOverride; }
    /// Accumulated AS7341 raw counts (F3 blue / F4 green) of the current/last exposure.
    uint32_t    getDoseBlue() const      { return m_doseBlue; }
    uint32_t    getDoseGreen() const     { return m_doseGreen; }
    bool        isClosedLoopActive() const { return m_closedLoopActive; }
    float       getDoseCorrectionEv() const { return m_doseCorrectionEv; }
    /// Reason for the last FAULT (static string), otherwise "".
    const char *getFaultReason() const   { return m_faultReason; }

    void setMetronomeEnabled(bool enabled) { m_metronome = enabled; }

    static const char *stateName(SystemState state);
    /// Display label of the grade: "00", "0.0", "0.5" ... "5.0".
    static const char *gradeLabel(GradeIndex grade);

private:
    void     setState(SystemState to);
    bool     initializeSensor();
    /// State machine relay request; combined with the room switch position in applyRelay().
    void     setRoomSafelight(bool on);
    void     applyRelay();
    void     showColor(uint8_t r, uint8_t g, uint8_t b);
    bool     flashInterlockOk() const;
    void     interruptFlash(Densitometer &probe, ChannelReading &out);
    /// One color of the split measurement flash: switch matrix, measure probe (bounded by timeoutMs).
    bool     flashChannel(Densitometer &probe, uint8_t r, uint8_t g, uint8_t b, float calFactor,
                          uint32_t minFlashMs, uint32_t timeoutMs, ChannelReading &out);
    uint32_t elapsedNow(uint32_t nowMs) const;
    void     updateExposure(uint32_t nowMs);
    void     updateCalibrationExposure(uint32_t nowMs);
    void     completeCalibrationExposure();
    void     pollSensor(uint32_t nowMs);
    void     accumulateDose(uint16_t green, uint16_t blue, uint32_t nowMs);
    void     disableClosedLoop(const char *reason);
    void     finishExposure();
    void     beginExposure(uint32_t durationMs, GradeIndex grade, const PaperProfile::GradeSetting &setting,
                           bool burn);
    void     enterFault(const char *reason);

    void     startBeeps(uint8_t count, uint16_t freqHz = cfg::BUZZER_FREQ_HZ,
                        uint16_t onMs = cfg::BUZZER_BEEP_MS);
    void     stopBeeps();
    void     updateBuzzer(uint32_t nowMs);

    Adafruit_NeoPixel m_pixels;
    Adafruit_AS7341   m_sensor;
    FlashInterlock m_flashInterlock = nullptr;
    LightStartHook m_lightStartHook = nullptr;

    SystemState m_state       = STATE_IDLE;
    bool        m_sensorOk    = false;
    bool        m_sensorLowBankPending = false;
    uint32_t    m_lastSensorReconnectMs = 0;
    bool        m_doseReferenceValid = false;
    bool        m_closedLoopActive = false;
    bool        m_doseReferenceMeasuring = false;
    bool        m_doseReferenceMeasurementFailed = false;
    DoseReference m_doseReference{};
    uint64_t    m_doseTargetCounts = 0;
    float       m_doseCorrectionEv = 0.0f;
    uint8_t     m_focusBrightnessPercent = cfg::FOCUS_DEFAULT_PERCENT;
    bool        m_metronome   = true;
    bool        m_roomWanted      = false;  ///< State machine relay request
    bool        m_roomOverride    = false;  ///< Room switch WHITE/invalid: lock, relay off
    bool        m_roomRedSelected = false;  ///< Room switch RED: safelight enabled
    bool        m_roomSafelightOn = false;  ///< actually driven (request && RED && !WHITE)
    const char *m_faultReason = "";

    // Parameters of the running exposure
    uint32_t   m_targetMs = 0;
    uint8_t    m_pwmGreen = 0;
    uint8_t    m_pwmBlue  = 0;
    GradeIndex m_grade    = GRADE_0_0;

    uint32_t m_burnBaseTimeMs = 0;
    uint32_t m_burnWaitSinceMs = 0;
    PaperProfile m_burnProfile{};
    GradeIndex m_burnMainGrade = cfg::DEFAULT_GRADE;
    GradeIndex m_burnGrade = cfg::DEFAULT_GRADE;
    FStopStep m_burnStep = cfg::DEFAULT_FSTOP_STEP;
    float m_burnOffsetEv = cfg::BURN_DEFAULT_OFFSET_EV;
    bool m_runningBurn = false;
    // Last started burn as default for follow-up prints (until resetBurnMemory())
    bool m_burnRemembered = false;
    GradeIndex m_rememberedBurnGrade = cfg::DEFAULT_GRADE;
    float m_rememberedBurnOffsetEv = cfg::BURN_DEFAULT_OFFSET_EV;

    // Timing: elapsed = m_accumMs + (now - m_segStartMs) during EXPOSE
    uint32_t m_accumMs    = 0;  ///< Sum of all completed exposure segments
    uint32_t m_segStartMs = 0;  ///< Start of the current segment (millis())
    uint32_t m_lastClickSec = 0;

    // Calibration exposure (STATE_CALIBRATE)
    bool     m_calExposing    = false;
    bool     m_calDone        = false;
    uint32_t m_calStartMs     = 0;
    uint32_t m_calDurationMs  = 0;
    uint32_t m_calLastClickSec = 0;

    // Sensor
    uint32_t m_doseBlue         = 0;  ///< Exposure: wall-time dose; reference: raw sum of cycles
    uint32_t m_doseGreen        = 0;
    uint64_t m_doseBlueCountMs  = 0;  ///< Wall-time dose [count*ms]
    uint64_t m_doseGreenCountMs = 0;
    uint16_t m_lastSampleBlue   = 0;  ///< last cycle count (rate for the pause partial segment)
    uint16_t m_lastSampleGreen  = 0;
    bool     m_haveSample       = false;
    uint32_t m_lastSampleMs     = 0;  ///< End of the last booked light interval
    uint16_t m_doseReferenceCycles = 0;
    uint32_t m_lastPollMs       = 0;
    uint32_t m_lastSensorDataMs = 0;

    // Buzzer sequencer
    uint8_t  m_beepsLeft   = 0;  ///< remaining tones to play (incl. current one)
    bool     m_beepOn      = false;
    uint16_t m_beepHz      = cfg::BUZZER_FREQ_HZ;
    uint16_t m_beepOnMs    = cfg::BUZZER_BEEP_MS;
    uint32_t m_beepPhaseMs = 0;
};

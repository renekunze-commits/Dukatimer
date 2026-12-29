#pragma once
/**
 * @file CalibrationManager.h
 * @brief Sensitometric calibration wizard (2-channel Stouffer T2115) and NVS profile storage.
 *
 * Flow: blank-field measurement (split measurement flash) -> 16 s strip pure green -> 16 s strip pure blue ->
 * entry of the four read wedge steps -> synthesis of the 12-step PaperProfile -> save (NVS).
 *
 * - Runs cooperatively in the super loop (millis()), no tasks, no heap allocation.
 * - Display output goes exclusively through DisplayManager::setCalibrationView() (framebuffer + diff flush).
 * - The engine stays in STATE_CALIBRATE during the wizard (head dark, except during a
 *   calibration exposure or the blank-field measurement flash).
 * - Profile NVS writes happen on user commit; system values and the blank-field backup are saved immediately.
 */

#include <Arduino.h>
#include <Preferences.h>
#include <stdint.h>

#include "config.h"
#include "types.h"
#include "InputManager.h"
#include "ExposureEngine.h"
#include "Densitometer.h"
#include "DisplayManager.h"

class CalibrationManager {
public:
    /// Loads the active profile from NVS (fallback: kDefaultProfile). The references must
    /// remain valid for the entire runtime.
    bool init(ExposureEngine &engine, Densitometer &densito, DisplayManager &display);

    /// Starts the wizard (only from STATE_IDLE, room light off). @return true on success.
    bool enterWizard();
    /// Aborts: stop calibration exposure, matrix dark, engine back to STATE_IDLE.
    void cancelWizard();
    bool isActive() const { return m_step != CAL_STEP_IDLE; }
    CalStep step() const  { return m_step; }
    /// Whether room light must abort the running wizard in this step.
    bool isLightSensitiveStep() const;

    /// Once per loop(): measurement sequence, exposure end, notice timeout, display snapshot.
    void update();
    void handleButtons(const InputManager &input);
    void handleEncoders(int16_t timeDelta, int16_t gradeDelta);

    /// Loads NVS slot 'index' (0..MAX_PROFILES-1). false if empty or implausible.
    bool loadProfile(uint8_t index, PaperProfile &out);
    /// Writes NVS slot 'index'. false on invalid index or write error.
    bool saveProfile(uint8_t index, const PaperProfileStorage &storage);
    /// Loads the global AS7341 head reference, independent of paper profiles.
    bool loadDoseReference(DoseReference &out);
    /// Saves a plausible global AS7341 head reference.
    bool saveDoseReference(const DoseReference &reference);
    const SystemSettings &systemSettings() const { return m_systemSettings; }
    bool setFocusBrightnessPercent(uint8_t percent);
    bool toggleMetronome();

    /// Active profile including raw data (kDefaultProfile if no NVS profile is selected/valid).
    const PaperProfileStorage &currentProfile() const { return m_active; }
    const PaperProfile        &activeProfile() const  { return m_active.profile; }
    /// 0 = default profile, 1..MAX_PROFILES = NVS slot.
    uint8_t                    activeSlot() const     { return m_activeSlot; }
    /// Activates the next/previous available profile (default + occupied NVS slots, cyclic) and records
    /// it as active in NVS. Only outside the wizard. @return false if nothing changed.
    bool                       cycleProfile(int8_t dir);

    /// Synthesizes the 12-step profile incl. absolute Zone VIII constants (pure computation, no I/O).
    ///  rangeEv(i)     = (1 - wB(i)) * R_G + wB(i) * R_B,  wB = PWM_B*SR / (PWM_G + PWM_B*SR)
    ///  speedFactor(i) = S(reference grade) / S(i),         S = PWM_G + SR * PWM_B  (time multiplier)
    ///  log2K_G/B      = log2(T_cal) + EV0,eff - 0.5 * (S_white,G/B - 1)  (EV0,eff combined as in metering mode)
    /// PWM table from kDefaultProfile. @return false on implausible raw data.
    static bool synthesizeProfile(const CalibrationRawData &raw, PaperProfile &out);
    /// Range of a channel in EV: (white - black) * CAL_STOUFFER_STEP_EV.
    static float rangeFromSteps(uint8_t stepWhite, uint8_t stepBlack);
    /// Blue/green sensitivity ratio 2^((S_white,B - S_white,G) * 0.5 EV).
    static float speedRatioFromSteps(uint8_t stepWhiteG, uint8_t stepWhiteB);

private:
    static constexpr uint8_t SLOT_NONE = 0;

    void     goTo(CalStep next);
    void     notify(const char *text);
    void     runEmptyMeasurement();
    void     adjust(int16_t delta);
    bool     validateInput(bool blueChannel);
    void     buildSummary();
    void     commitSave();
    void     commitProfileSelect();
    bool     probeReady();
    void     publishView();
    void     persistActiveSlot(uint8_t slot);

    bool     loadStorage(uint8_t slot, PaperProfileStorage &out);
    bool     isPlausible(const PaperProfileStorage &s) const;
    bool     loadSystemSettings(SystemSettings &out);
    bool     saveSystemSettings(const SystemSettings &settings);
    bool     loadEmptyBackup();
    bool     saveEmptyBackup(float green, float blue);
    void     useDefaultProfile();
    uint8_t *editedWhite();
    uint8_t *editedBlack();

    ExposureEngine  *m_engine  = nullptr;
    Densitometer    *m_densito = nullptr;
    DisplayManager  *m_display = nullptr;
    Preferences      m_prefs;

    CalStep  m_step      = CAL_STEP_IDLE;
    uint32_t m_stepSinceMs = 0;

    PaperProfileStorage m_active{};       ///< active profile
    SystemSettings m_systemSettings{};
    uint8_t  m_focusEditPercent = cfg::FOCUS_DEFAULT_PERCENT;
    DoseReference m_doseReference{};
    bool     m_doseReferenceValid = false;
    uint32_t m_doseReferenceGreen = 0;
    uint32_t m_doseReferenceBlue = 0;
    uint8_t  m_activeSlot = SLOT_NONE;
    bool     m_slotUsed[MAX_PROFILES] = {};
    char     m_slotName[MAX_PROFILES][16] = {};

    // Wizard intermediate values
    CalibrationRawData  m_raw{};
    PaperProfileStorage m_work{};         ///< synthesized result (summary)
    uint8_t  m_menuCursor    = 0;
    uint8_t  m_targetSlot    = 1;         ///< 1..MAX_PROFILES
    bool     m_editBlack     = false;
    bool     m_exposeDone    = false;
    bool     m_emptyValid    = false;
    bool     m_confirmCancel = false;
    float    m_savedEv0Green = 0.0f;
    float    m_savedEv0Blue  = 0.0f;
    bool     m_savedEmptyValid = false;
    bool     m_emptySaveFailed = false;

    char     m_msg[21]       = {};
    uint32_t m_msgUntilMs    = 0;
};

/**
 * @file CalibrationManager.cpp
 * @brief Sensitometric calibration wizard and NVS profile storage (see CalibrationManager.h).
 */

#include "CalibrationManager.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "CalibrationMath.h"
#include "DoseControl.h"
#include "DefaultProfile.h"

namespace {

constexpr const char *kActiveKey      = "active";
constexpr const char *kDoseReferenceKey = "doseRef";
constexpr const char *kSystemSettingsKey = "settings";
constexpr const char *kEmptyFieldKey = "emptyField";
constexpr uint32_t    kEmptyFieldFormatVersion = 1;
constexpr uint16_t    kProfileFormatVersion = 3;  ///< v3: log2K relative to combined blank-field EV
constexpr uint16_t    kProfileFormatV2      = 2;  ///< v2: log2K from single-channel blank-field EV (migrated)
constexpr uint8_t     kMenuEntries = 7;
constexpr uint32_t    kMeasureDelayMs = 150;  ///< delay so "MESSE..." is visible before the blocking measurement flash
constexpr uint8_t     kDefaultWhite   = 14;   ///< initial values for step entry
constexpr uint8_t     kDefaultBlack   = 7;

struct LegacyPaperProfile {
    char name[PaperProfile::NAME_LEN];
    PaperProfile::GradeSetting grades[NUM_GRADES];
};

struct LegacyPaperProfileStorage {
    char name[16];
    CalibrationRawData rawCal;
    LegacyPaperProfile profile;
};

struct EmptyFieldStorage {
    float ev0Green;
    float ev0Blue;
    uint32_t formatVersion;
};

static_assert(sizeof(EmptyFieldStorage) == 12, "Leerfeld-NVS-Layout muss stabil bleiben");

bool validEmptyField(const EmptyFieldStorage &data) {
    return data.formatVersion == kEmptyFieldFormatVersion && isfinite(data.ev0Green) &&
           isfinite(data.ev0Blue) && isfinite(calibration::combinedEmptyEv(data.ev0Green, data.ev0Blue));
}

static_assert(offsetof(PaperProfileStorage, profile) == offsetof(LegacyPaperProfileStorage, profile),
              "NVS-Migrationspraefix muss unveraendert bleiben");
static_assert(offsetof(PaperProfile, log2KGreen) == sizeof(LegacyPaperProfile),
              "NVS-Migrationspraefix des Profils muss unveraendert bleiben");

int32_t clampi(int32_t v, int32_t lo, int32_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

void slotKey(uint8_t slot, char (&key)[8]) {
    snprintf(key, sizeof(key), "prof%u", static_cast<unsigned>(slot));
}

}  // namespace

// ---------------------------------------------------------------------------
// Synthesis (pure computation)
// ---------------------------------------------------------------------------
float CalibrationManager::rangeFromSteps(uint8_t stepWhite, uint8_t stepBlack) {
    return calibration::rangeFromSteps(stepWhite, stepBlack);
}

float CalibrationManager::speedRatioFromSteps(uint8_t stepWhiteG, uint8_t stepWhiteB) {
    return calibration::speedRatioFromSteps(stepWhiteG, stepWhiteB);
}

bool CalibrationManager::synthesizeProfile(const CalibrationRawData &raw, PaperProfile &out) {
    const uint8_t steps[4] = {raw.stepWhiteG, raw.stepBlackG, raw.stepWhiteB, raw.stepBlackB};
    for (uint8_t s : steps) {
        if (s < cfg::CAL_STEP_MIN || s > cfg::CAL_STEP_MAX) {
            return false;
        }
    }
    if (raw.stepWhiteG <= raw.stepBlackG || raw.stepWhiteB <= raw.stepBlackB) {
        return false;
    }
    const float rangeG = rangeFromSteps(raw.stepWhiteG, raw.stepBlackG);
    const float rangeB = rangeFromSteps(raw.stepWhiteB, raw.stepBlackB);
    if (rangeG < cfg::CAL_MIN_RANGE_EV || rangeB < cfg::CAL_MIN_RANGE_EV) {
        return false;
    }
    const float sr = speedRatioFromSteps(raw.stepWhiteG, raw.stepWhiteB);
    float log2KGreen = 0.0f;
    float log2KBlue  = 0.0f;
    if (!calibration::absoluteDoseConstants(raw, log2KGreen, log2KBlue)) {
        return false;
    }

    // Paper-effective total power per grade (blue weighted by SR), reference grade for normalization
    float power[NUM_GRADES];
    for (uint8_t i = 0; i < NUM_GRADES; ++i) {
        power[i] = static_cast<float>(kDefaultProfile.grades[i].pwmGreen) +
                   static_cast<float>(kDefaultProfile.grades[i].pwmBlue) * sr;
    }
    const float refPower = power[cfg::DEFAULT_GRADE];
    if (!(refPower > 0.0f)) {
        return false;
    }

    for (uint8_t i = 0; i < NUM_GRADES; ++i) {
        PaperProfile::GradeSetting &g = out.grades[i];
        g.pwmGreen = kDefaultProfile.grades[i].pwmGreen;
        g.pwmBlue  = kDefaultProfile.grades[i].pwmBlue;

        const float blueWeight = (power[i] > 0.0f)
                                     ? static_cast<float>(g.pwmBlue) * sr / power[i]
                                     : 0.0f;
        g.rangeEv     = (1.0f - blueWeight) * rangeG + blueWeight * rangeB;
        g.speedFactor = (power[i] > 0.0f) ? refPower / power[i] : 1.0f;
    }
    out.log2KGreen = log2KGreen;
    out.log2KBlue = log2KBlue;
    out.speedRatio = sr;
    out.doseCalibrationValid = 1;
    return true;
}

// ---------------------------------------------------------------------------
// Initialization / NVS
// ---------------------------------------------------------------------------
bool CalibrationManager::isPlausible(const PaperProfileStorage &s) const {
    if (s.formatVersion != kProfileFormatVersion || !s.rawCal.valid || !s.profile.doseCalibrationValid ||
        !isfinite(s.profile.log2KGreen) || !isfinite(s.profile.log2KBlue) ||
        !isfinite(s.profile.speedRatio) || s.profile.speedRatio <= 0.0f) {
        return false;
    }
    const uint8_t steps[4] = {s.rawCal.stepWhiteG, s.rawCal.stepBlackG, s.rawCal.stepWhiteB, s.rawCal.stepBlackB};
    for (uint8_t v : steps) {
        if (v < cfg::CAL_STEP_MIN || v > cfg::CAL_STEP_MAX) {
            return false;
        }
    }
    for (uint8_t i = 0; i < NUM_GRADES; ++i) {
        const PaperProfile::GradeSetting &g = s.profile.grades[i];
        if (!isfinite(g.rangeEv) || g.rangeEv < 0.5f || g.rangeEv > 12.0f) {
            return false;
        }
        if (!isfinite(g.speedFactor) || g.speedFactor < 0.1f || g.speedFactor > 10.0f) {
            return false;
        }
    }
    return true;
}

bool CalibrationManager::loadStorage(uint8_t slot, PaperProfileStorage &out) {
    if (slot >= MAX_PROFILES) {
        return false;
    }
    char key[8];
    slotKey(slot, key);

    if (!m_prefs.begin(cfg::NVS_NAMESPACE, true)) {
        return false;  // namespace not created yet
    }
    bool ok = false;
    bool migrate = false;
    bool migrateDoseConstants = false;
    const size_t storedLength = m_prefs.getBytesLength(key);
    if (storedLength == sizeof(PaperProfileStorage)) {
        ok = (m_prefs.getBytes(key, &out, sizeof(PaperProfileStorage)) == sizeof(PaperProfileStorage));
        migrateDoseConstants = ok && out.formatVersion == kProfileFormatV2;
    } else if (storedLength == sizeof(LegacyPaperProfileStorage)) {
        out = PaperProfileStorage{};
        ok = (m_prefs.getBytes(key, &out, sizeof(LegacyPaperProfileStorage)) == sizeof(LegacyPaperProfileStorage));
        migrate = ok;
    }
    m_prefs.end();

    if (ok) {
        if (migrate) {
            if (!out.rawCal.valid || !synthesizeProfile(out.rawCal, out.profile)) {
                Serial.printf("[CAL] NVS-Profil %u kann nicht migriert werden: Rohdaten ungueltig\n",
                              static_cast<unsigned>(slot + 1));
                return false;
            }
            out.formatVersion = kProfileFormatVersion;
        }
        if (migrateDoseConstants) {
            if (!calibration::absoluteDoseConstants(out.rawCal, out.profile.log2KGreen, out.profile.log2KBlue)) {
                Serial.printf("[CAL] NVS-Profil %u kann nicht migriert werden: Rohdaten ungueltig\n",
                              static_cast<unsigned>(slot + 1));
                return false;
            }
            out.formatVersion = kProfileFormatVersion;
            migrate = true;
        }
        out.name[sizeof(out.name) - 1]                 = '\0';
        out.profile.name[PaperProfile::NAME_LEN - 1]   = '\0';
        ok = isPlausible(out);
        if (ok && migrate && !saveProfile(slot, out)) {
            Serial.printf("[CAL] NVS-Profil %u migriert, konnte aber nicht dauerhaft gespeichert werden\n",
                          static_cast<unsigned>(slot + 1));
        }
    }
    return ok;
}

bool CalibrationManager::loadProfile(uint8_t index, PaperProfile &out) {
    PaperProfileStorage tmp{};
    if (!loadStorage(index, tmp)) {
        return false;
    }
    out = tmp.profile;
    return true;
}

bool CalibrationManager::saveProfile(uint8_t index, const PaperProfileStorage &storage) {
    if (index >= MAX_PROFILES) {
        return false;
    }
    if (storage.formatVersion != kProfileFormatVersion) {
        Serial.println(F("[CAL] NVS-Formatversion ungueltig"));
        return false;
    }
    char key[8];
    slotKey(index, key);

    if (!m_prefs.begin(cfg::NVS_NAMESPACE, false)) {
        Serial.println(F("[CAL] NVS-Namespace         nicht oeffnbar"));
        return false;
    }
    const size_t written = m_prefs.putBytes(key, &storage, sizeof(PaperProfileStorage));
    m_prefs.end();
    if (written != sizeof(PaperProfileStorage)) {
        Serial.println(F("[CAL] NVS-Schreibfehler"));
        return false;
    }
    m_slotUsed[index] = true;
    memcpy(m_slotName[index], storage.name, sizeof(m_slotName[index]));
    m_slotName[index][sizeof(m_slotName[index]) - 1] = '\0';
    return true;
}

bool CalibrationManager::loadDoseReference(DoseReference &out) {
    if (!m_prefs.begin(cfg::NVS_NAMESPACE, true)) {
        return false;
    }
    const size_t storedLength = m_prefs.getBytesLength(kDoseReferenceKey);
    const bool readOk = storedLength == sizeof(DoseReference) &&
                        m_prefs.getBytes(kDoseReferenceKey, &out, sizeof(DoseReference)) == sizeof(DoseReference);
    m_prefs.end();
    if (storedLength == 0) {
        return false;
    }
    if (!readOk || !dose::validReference(out)) {
        Serial.println(F("[DOSE] Kopf-Referenz im NVS ungueltig"));
        return false;
    }
    return true;
}

bool CalibrationManager::saveDoseReference(const DoseReference &reference) {
    if (!dose::validReference(reference)) {
        Serial.println(F("[DOSE] Kopf-Referenz ungueltig; nicht gespeichert"));
        return false;
    }
    if (!m_prefs.begin(cfg::NVS_NAMESPACE, false)) {
        Serial.println(F("[DOSE] NVS-Namespace nicht oeffnbar"));
        return false;
    }
    const size_t written = m_prefs.putBytes(kDoseReferenceKey, &reference, sizeof(DoseReference));
    m_prefs.end();
    if (written != sizeof(DoseReference)) {
        Serial.println(F("[DOSE] NVS-Schreibfehler fuer Kopf-Referenz"));
        return false;
    }
    m_doseReference = reference;
    m_doseReferenceValid = true;
    if (m_engine != nullptr) {
        m_engine->setDoseReference(reference);
    }
    return true;
}

bool CalibrationManager::loadSystemSettings(SystemSettings &out) {
    if (!m_prefs.begin(cfg::NVS_NAMESPACE, true)) {
        return false;
    }
    const size_t storedLength = m_prefs.getBytesLength(kSystemSettingsKey);
    const bool readOk = storedLength == sizeof(SystemSettings) &&
                        m_prefs.getBytes(kSystemSettingsKey, &out, sizeof(SystemSettings)) == sizeof(SystemSettings);
    m_prefs.end();
    if (storedLength == 0) {
        return false;
    }
    if (!readOk || out.formatVersion != cfg::SYSTEM_SETTINGS_FORMAT_VERSION ||
        out.focusBrightnessPercent < cfg::FOCUS_MIN_PERCENT ||
        out.focusBrightnessPercent > cfg::FOCUS_MAX_PERCENT || out.metronomeEnabled > 1) {
        Serial.println(F("[SETUP] NVS-Einstellungen ungueltig; verwende Standardwerte"));
        return false;
    }
    return true;
}

bool CalibrationManager::saveSystemSettings(const SystemSettings &settings) {
    if (settings.formatVersion != cfg::SYSTEM_SETTINGS_FORMAT_VERSION ||
        settings.focusBrightnessPercent < cfg::FOCUS_MIN_PERCENT ||
        settings.focusBrightnessPercent > cfg::FOCUS_MAX_PERCENT || settings.metronomeEnabled > 1) {
        Serial.println(F("[SETUP] Einstellungen ungueltig; nicht gespeichert"));
        return false;
    }
    if (!m_prefs.begin(cfg::NVS_NAMESPACE, false)) {
        Serial.println(F("[SETUP] NVS-Namespace nicht oeffnbar"));
        return false;
    }
    const size_t written = m_prefs.putBytes(kSystemSettingsKey, &settings, sizeof(SystemSettings));
    m_prefs.end();
    if (written != sizeof(SystemSettings)) {
        Serial.println(F("[SETUP] NVS-Schreibfehler fuer Einstellungen"));
        return false;
    }
    return true;
}

bool CalibrationManager::loadEmptyBackup() {
    if (!m_prefs.begin(cfg::NVS_NAMESPACE, true)) {
        Serial.println(F("[CAL] NVS-Leerfeldsicherung nicht verfuegbar"));
        return false;
    }
    EmptyFieldStorage stored{};
    const bool keyPresent = m_prefs.isKey(kEmptyFieldKey);
    const size_t storedLength = m_prefs.getBytesLength(kEmptyFieldKey);
    const bool readOk = storedLength == sizeof(stored) &&
                        m_prefs.getBytes(kEmptyFieldKey, &stored, sizeof(stored)) == sizeof(stored);
    m_prefs.end();
    if (!keyPresent) {
        return false;
    }
    if (!readOk || !validEmptyField(stored)) {
        Serial.println(F("[CAL] NVS-Leerfeldsicherung ungueltig"));
        return false;
    }
    m_savedEv0Green = stored.ev0Green;
    m_savedEv0Blue = stored.ev0Blue;
    return true;
}

bool CalibrationManager::saveEmptyBackup(float green, float blue) {
    const EmptyFieldStorage stored{green, blue, kEmptyFieldFormatVersion};
    if (!validEmptyField(stored)) {
        Serial.println(F("[CAL] Leerfeldwerte ungueltig; nicht gespeichert"));
        return false;
    }
    if (!m_prefs.begin(cfg::NVS_NAMESPACE, false)) {
        Serial.println(F("[CAL] NVS-Namespace fuer Leerfeld nicht oeffnbar"));
        return false;
    }
    const size_t written = m_prefs.putBytes(kEmptyFieldKey, &stored, sizeof(stored));
    m_prefs.end();
    if (written != sizeof(stored)) {
        Serial.println(F("[CAL] NVS-Schreibfehler fuer Leerfeld"));
        return false;
    }
    m_savedEv0Green = green;
    m_savedEv0Blue = blue;
    m_savedEmptyValid = true;
    return true;
}

bool CalibrationManager::setFocusBrightnessPercent(uint8_t percent) {
    SystemSettings updated = m_systemSettings;
    updated.focusBrightnessPercent = percent;
    if (!saveSystemSettings(updated)) {
        return false;
    }
    m_systemSettings = updated;
    if (m_engine != nullptr) {
        m_engine->setFocusBrightnessPercent(percent);
    }
    return true;
}

bool CalibrationManager::toggleMetronome() {
    SystemSettings updated = m_systemSettings;
    updated.metronomeEnabled = updated.metronomeEnabled == 0 ? 1 : 0;
    if (!saveSystemSettings(updated)) {
        return false;
    }
    m_systemSettings = updated;
    if (m_engine != nullptr) {
        m_engine->setMetronomeEnabled(updated.metronomeEnabled != 0);
    }
    return true;
}

void CalibrationManager::useDefaultProfile() {
    m_active = PaperProfileStorage{};
    strncpy(m_active.name, "Standard", sizeof(m_active.name) - 1);
    m_active.profile = kDefaultProfile;
    m_activeSlot     = SLOT_NONE;
}

void CalibrationManager::persistActiveSlot(uint8_t slot) {
    if (!m_prefs.begin(cfg::NVS_NAMESPACE, false)) {
        Serial.println(F("[CAL] NVS-Namespace         nicht oeffnbar"));
        return;
    }
    m_prefs.putUChar(kActiveKey, slot);
    m_prefs.end();
}

bool CalibrationManager::init(ExposureEngine &engine, Densitometer &densito, DisplayManager &display) {
    m_engine  = &engine;
    m_densito = &densito;
    m_display = &display;
    m_step    = CAL_STEP_IDLE;

    m_systemSettings = {cfg::SYSTEM_SETTINGS_FORMAT_VERSION, cfg::FOCUS_DEFAULT_PERCENT, true};
    SystemSettings storedSettings{};
    if (loadSystemSettings(storedSettings)) {
        m_systemSettings = storedSettings;
    }
    m_engine->setFocusBrightnessPercent(m_systemSettings.focusBrightnessPercent);
    m_engine->setMetronomeEnabled(m_systemSettings.metronomeEnabled != 0);

    DoseReference doseReference{};
    m_doseReferenceValid = loadDoseReference(doseReference);
    if (m_doseReferenceValid) {
        m_doseReference = doseReference;
        m_engine->setDoseReference(doseReference);
    }
    m_savedEmptyValid = loadEmptyBackup();

    uint8_t wanted = SLOT_NONE;
    if (m_prefs.begin(cfg::NVS_NAMESPACE, true)) {
        wanted = m_prefs.getUChar(kActiveKey, SLOT_NONE);
        m_prefs.end();
    }

    useDefaultProfile();
    PaperProfileStorage tmp{};
    for (uint8_t slot = 0; slot < MAX_PROFILES; ++slot) {
        m_slotUsed[slot] = loadStorage(slot, tmp);
        if (m_slotUsed[slot]) {
            memcpy(m_slotName[slot], tmp.name, sizeof(m_slotName[slot]));
            if (wanted == slot + 1) {
                m_active     = tmp;
                m_activeSlot = wanted;
            }
        }
    }

    if (wanted != SLOT_NONE && m_activeSlot != wanted) {
        Serial.printf("[CAL] NVS-Profil %u nicht verfuegbar/ungueltig -> Standardprofil\n", wanted);
    }
    Serial.printf("[CAL] Aktives Profil: %s (%s)\n", m_active.name,
                  m_activeSlot == SLOT_NONE ? "einkompiliert" : "NVS");
    return true;
}

// ---------------------------------------------------------------------------
// Wizard: lifecycle
// ---------------------------------------------------------------------------
void CalibrationManager::goTo(CalStep next) {
    m_step         = next;
    m_stepSinceMs  = millis();
    if (next == CAL_STEP_INPUT_GREEN || next == CAL_STEP_INPUT_BLUE) {
        m_editBlack = false;
    }
    if (next == CAL_STEP_EXPOSE_GREEN || next == CAL_STEP_EXPOSE_BLUE) {
        m_exposeDone = false;
    }
    Serial.printf("[CAL] Schritt %u\n", static_cast<unsigned>(next));
}

void CalibrationManager::notify(const char *text) {
    strncpy(m_msg, text, sizeof(m_msg) - 1);
    m_msg[sizeof(m_msg) - 1] = '\0';
    m_msgUntilMs = millis() + cfg::NOTICE_MS;
}

bool CalibrationManager::enterWizard() {
    if (isActive()) {
        return true;
    }
    if (m_engine == nullptr || !m_engine->enterCalibration()) {
        return false;
    }
    m_raw        = CalibrationRawData{};
    m_raw.stepWhiteG = m_raw.stepWhiteB = kDefaultWhite;
    m_raw.stepBlackG = m_raw.stepBlackB = kDefaultBlack;
    m_menuCursor = 0;
    m_exposeDone = false;
    m_emptyValid = false;
    m_emptySaveFailed = false;
    m_confirmCancel = false;
    m_msg[0]     = '\0';

    // Target profile: first free slot, otherwise the active one or slot 1
    m_targetSlot = (m_activeSlot != SLOT_NONE) ? m_activeSlot : 1;
    for (uint8_t slot = 0; slot < MAX_PROFILES; ++slot) {
        if (!m_slotUsed[slot]) {
            m_targetSlot = static_cast<uint8_t>(slot + 1);
            break;
        }
    }
    Serial.println(F("[CAL] Kalibrierassistent gestartet"));
    goTo(CAL_STEP_MENU);
    return true;
}

void CalibrationManager::cancelWizard() {
    if (!isActive()) {
        return;
    }
    if (m_engine != nullptr) {
        m_engine->abortCalibrationExposure();
        m_engine->leaveCalibration();
    }
    m_step = CAL_STEP_IDLE;
    m_confirmCancel = false;
    Serial.println(F("[CAL] Kalibrierassistent beendet"));
}

bool CalibrationManager::isLightSensitiveStep() const {
    switch (m_step) {
        case CAL_STEP_IDLE:
        case CAL_STEP_MENU:
        case CAL_STEP_PROFILE_SELECT:
        case CAL_STEP_FOCUS_SETTING:
        case CAL_STEP_SYSTEM_INFO:
        case CAL_STEP_INPUT_GREEN:
        case CAL_STEP_INPUT_BLUE:
        case CAL_STEP_SUMMARY_SAVE:
            return false;
        default:
            return true;
    }
}

// ---------------------------------------------------------------------------
// Wizard: cyclic processing
// ---------------------------------------------------------------------------
bool CalibrationManager::probeReady() {
    if (!m_densito->isPresent()) {
        m_densito->reconnect();
    }
    if (!m_densito->isPresent()) {
        m_engine->playErrorTone();
        notify("SONDE FEHLT!");
        Serial.println(F("[WARN] Kalibrierung: Sonde nicht verbunden"));
        return false;
    }
    return true;
}

void CalibrationManager::runEmptyMeasurement() {
    SplitReading reading{};
    const bool ok = m_engine->runSplitMeasurement(*m_densito, reading);
    if (ok) {
        const EmptyFieldStorage measured{reading.green.ev, reading.blue.ev, kEmptyFieldFormatVersion};
        if (!validEmptyField(measured)) {
            m_engine->playErrorTone();
            notify("LEERFELD UNGUELTIG");
            Serial.println(F("[WARN] Leerfeldmessung ungueltig; nicht gespeichert"));
            goTo(CAL_STEP_EMPTY_PROBE);
            return;
        }
        m_raw.ev0Green = reading.green.ev;
        m_raw.ev0Blue  = reading.blue.ev;
        m_emptyValid   = true;
        m_emptySaveFailed = !saveEmptyBackup(m_raw.ev0Green, m_raw.ev0Blue);
        if (m_emptySaveFailed) {
            m_engine->playErrorTone();
        } else {
            m_engine->playMeasureTone();
        }
        Serial.printf("[CAL] Leerfeld: EV_G=%.2f EV_B=%.2f EV_eff=%.2f\n", m_raw.ev0Green, m_raw.ev0Blue,
                      calibration::combinedEmptyEv(m_raw.ev0Green, m_raw.ev0Blue));
        goTo(CAL_STEP_EMPTY_RESULT);
        return;
    }
    const ChannelReading &bad = (reading.green.quality != CHQ_OK) ? reading.green : reading.blue;
    m_engine->playErrorTone();
    notify(Densitometer::qualityText(bad.quality));
    Serial.printf("[WARN] Leerfeldmessung fehlgeschlagen: %s\n", Densitometer::qualityText(bad.quality));
    if (bad.quality == CHQ_INTERLOCK) {
        cancelWizard();
        return;
    }
    goTo(CAL_STEP_EMPTY_PROBE);
}

void CalibrationManager::update() {
    if (!isActive()) {
        return;
    }
    if (m_engine->getState() != STATE_CALIBRATE) {
        m_step = CAL_STEP_IDLE;  // engine left the mode (e.g. FAULT) - display follows engine state
        m_confirmCancel = false;
        Serial.println(F("[CAL] Assistent beendet (Engine nicht mehr im Kalibriermodus)"));
        return;
    }

    const uint32_t now = millis();
    if (m_msg[0] != '\0' && static_cast<int32_t>(now - m_msgUntilMs) >= 0) {
        m_msg[0] = '\0';
    }

    switch (m_step) {
        case CAL_STEP_EMPTY_MEASURING:
            if (now - m_stepSinceMs >= kMeasureDelayMs) {
                runEmptyMeasurement();
            }
            break;
        case CAL_STEP_DOSE_REF_GREEN_RUNNING:
            if (m_engine->takeCalibrationExposureDone()) {
                if (m_engine->doseReferenceMeasurementFailed() ||
                    m_engine->doseReferenceCountsPerSecond(false) == 0) {
                    m_engine->playErrorTone();
                    notify("MESSUNG FEHLGESCHLAGEN");
                    goTo(CAL_STEP_DOSE_REF_GREEN);
                } else {
                    m_doseReferenceGreen = m_engine->doseReferenceCountsPerSecond(false);
                    goTo(CAL_STEP_DOSE_REF_BLUE);
                }
            }
            break;
        case CAL_STEP_DOSE_REF_BLUE_RUNNING:
            if (m_engine->takeCalibrationExposureDone()) {
                if (m_engine->doseReferenceMeasurementFailed() ||
                    m_engine->doseReferenceCountsPerSecond(true) == 0) {
                    m_engine->playErrorTone();
                    notify("MESSUNG FEHLGESCHLAGEN");
                    goTo(CAL_STEP_DOSE_REF_BLUE);
                } else {
                    m_doseReferenceBlue = m_engine->doseReferenceCountsPerSecond(true);
                    goTo(CAL_STEP_DOSE_REF_SAVE);
                }
            }
            break;
        case CAL_STEP_EXPOSE_GREEN:
        case CAL_STEP_EXPOSE_BLUE:
            if (m_engine->takeCalibrationExposureDone()) {
                m_exposeDone = true;
            }
            break;
        default:
            break;
    }
    publishView();
}

// ---------------------------------------------------------------------------
// Wizard: inputs
// ---------------------------------------------------------------------------
uint8_t *CalibrationManager::editedWhite() {
    if (m_step == CAL_STEP_INPUT_GREEN) return &m_raw.stepWhiteG;
    if (m_step == CAL_STEP_INPUT_BLUE)  return &m_raw.stepWhiteB;
    return nullptr;
}

uint8_t *CalibrationManager::editedBlack() {
    if (m_step == CAL_STEP_INPUT_GREEN) return &m_raw.stepBlackG;
    if (m_step == CAL_STEP_INPUT_BLUE)  return &m_raw.stepBlackB;
    return nullptr;
}

void CalibrationManager::adjust(int16_t delta) {
    switch (m_step) {
        case CAL_STEP_MENU:
            m_menuCursor = static_cast<uint8_t>(clampi(m_menuCursor + delta, 0, kMenuEntries - 1));
            break;
        case CAL_STEP_PROFILE_SELECT:
            m_menuCursor = static_cast<uint8_t>(clampi(m_menuCursor + delta, 0, MAX_PROFILES));
            break;
        case CAL_STEP_INPUT_GREEN:
        case CAL_STEP_INPUT_BLUE: {
            uint8_t *value = m_editBlack ? editedBlack() : editedWhite();
            *value = static_cast<uint8_t>(clampi(*value + delta, cfg::CAL_STEP_MIN, cfg::CAL_STEP_MAX));
            break;
        }
        case CAL_STEP_SUMMARY_SAVE:
            m_targetSlot = static_cast<uint8_t>(clampi(m_targetSlot + delta, 1, MAX_PROFILES));
            break;
        default:
            break;
    }
}

void CalibrationManager::handleEncoders(int16_t timeDelta, int16_t gradeDelta) {
    (void)gradeDelta;  // encoder 2 has no function in the wizard
    if (!isActive() || m_confirmCancel || timeDelta == 0 || m_engine->isCalibrationExposing() ||
        m_step == CAL_STEP_EMPTY_MEASURING) {
        return;
    }
    if (m_step == CAL_STEP_FOCUS_SETTING) {
        const uint8_t percent = static_cast<uint8_t>(clampi(
            static_cast<int16_t>(m_focusEditPercent) + timeDelta, cfg::FOCUS_MIN_PERCENT, cfg::FOCUS_MAX_PERCENT));
        if (percent != m_focusEditPercent) {
            m_focusEditPercent = percent;
        } else {
            m_engine->playErrorTone();
        }
        return;
    }
    adjust(timeDelta);
}

bool CalibrationManager::validateInput(bool blueChannel) {
    const uint8_t white = blueChannel ? m_raw.stepWhiteB : m_raw.stepWhiteG;
    const uint8_t black = blueChannel ? m_raw.stepBlackB : m_raw.stepBlackG;
    if (white <= black) {
        m_engine->playErrorTone();
        notify("WEISS MUSS > SCHW.");
        return false;
    }
    if (rangeFromSteps(white, black) < cfg::CAL_MIN_RANGE_EV) {
        m_engine->playErrorTone();
        notify("SPAN < 1.0 EV");
        return false;
    }
    return true;
}

void CalibrationManager::buildSummary() {
    m_raw.calTimeSec = static_cast<float>(cfg::CAL_DEFAULT_EXPOSURE_MS) / 1000.0f;
    m_raw.valid      = true;

    m_work = PaperProfileStorage{};
    m_work.rawCal = m_raw;
    if (!synthesizeProfile(m_raw, m_work.profile)) {
        m_engine->playErrorTone();
        notify("PROFIL UNGUELTIG");
        goTo(CAL_STEP_INPUT_GREEN);
        return;
    }
    goTo(CAL_STEP_SUMMARY_SAVE);
}

void CalibrationManager::commitSave() {
    snprintf(m_work.name, sizeof(m_work.name), "KALIBR. %u", static_cast<unsigned>(m_targetSlot));
    memcpy(m_work.profile.name, m_work.name, PaperProfile::NAME_LEN);
    m_work.profile.name[PaperProfile::NAME_LEN - 1] = '\0';
    m_work.formatVersion = kProfileFormatVersion;

    if (!saveProfile(static_cast<uint8_t>(m_targetSlot - 1), m_work)) {
        m_engine->playErrorTone();
        notify("NVS FEHLER");
        return;
    }
    persistActiveSlot(m_targetSlot);
    m_active     = m_work;
    m_activeSlot = m_targetSlot;

    const float sr = speedRatioFromSteps(m_raw.stepWhiteG, m_raw.stepWhiteB);
    Serial.printf("[CAL] Profil %u gespeichert und aktiviert: R_G=%.1f EV, R_B=%.1f EV, SR(B/G)=%.2f\n",
                  m_targetSlot, rangeFromSteps(m_raw.stepWhiteG, m_raw.stepBlackG),
                  rangeFromSteps(m_raw.stepWhiteB, m_raw.stepBlackB), sr);
    for (uint8_t i = 0; i < NUM_GRADES; ++i) {
        const PaperProfile::GradeSetting &g = m_work.profile.grades[i];
        Serial.printf("[CAL]   %-3s G=%3u B=%3u range=%.2f EV speed=%.3f\n",
                      ExposureEngine::gradeLabel(static_cast<GradeIndex>(i)), g.pwmGreen, g.pwmBlue, g.rangeEv,
                      g.speedFactor);
    }

    m_engine->leaveCalibration();
    m_step = CAL_STEP_IDLE;
    m_engine->playConfirmTone();
}

void CalibrationManager::commitProfileSelect() {
    if (m_menuCursor == SLOT_NONE) {
        useDefaultProfile();
    } else {
        PaperProfileStorage tmp{};
        if (!m_slotUsed[m_menuCursor - 1] || !loadStorage(static_cast<uint8_t>(m_menuCursor - 1), tmp)) {
            m_engine->playErrorTone();
            notify("PROFIL LEER");
            return;
        }
        m_active     = tmp;
        m_activeSlot = m_menuCursor;
    }
    persistActiveSlot(m_activeSlot);
    Serial.printf("[CAL] Aktives Profil: %s\n", m_active.name);
    m_engine->playConfirmTone();
    goTo(CAL_STEP_MENU);
}

bool CalibrationManager::cycleProfile(int8_t dir) {
    if (isActive() || dir == 0) {
        return false;
    }
    constexpr int kCount = MAX_PROFILES + 1;  // default + NVS slots
    const uint8_t before = m_activeSlot;
    int slot = m_activeSlot;
    for (int n = 0; n < kCount; ++n) {
        slot = (slot + (dir > 0 ? 1 : kCount - 1)) % kCount;
        if (slot == SLOT_NONE) {
            useDefaultProfile();
            break;
        }
        PaperProfileStorage tmp{};
        if (m_slotUsed[slot - 1] && loadStorage(static_cast<uint8_t>(slot - 1), tmp)) {
            m_active     = tmp;
            m_activeSlot = static_cast<uint8_t>(slot);
            break;
        }
    }
    if (m_activeSlot == before) {
        return false;
    }
    persistActiveSlot(m_activeSlot);
    Serial.printf("[CAL] Aktives Profil: %s\n", m_active.name);
    return true;
}

void CalibrationManager::handleButtons(const InputManager &input) {
    if (!isActive()) {
        return;
    }
    if (m_confirmCancel) {
        if (input.wasButtonPressed(BTN_BACK)) {
            m_confirmCancel = false;
            m_engine->playConfirmTone();
        } else if (input.wasButtonShortPressed(BTN_DPAD_OK) || input.wasButtonLongPressed(BTN_DPAD_DOWN)) {
            cancelWizard();
            m_engine->playDoubleConfirmTone();
        }
        return;
    }
    if (input.wasButtonPressed(BTN_BACK)) {
        if (m_step == CAL_STEP_PROFILE_SELECT) {  // submenu: one level back
            m_menuCursor = 1;
            m_engine->playConfirmTone();
            goTo(CAL_STEP_MENU);
        } else if (m_step == CAL_STEP_FOCUS_SETTING || m_step == CAL_STEP_SYSTEM_INFO ||
                   m_step == CAL_STEP_DOSE_REF_GREEN || m_step == CAL_STEP_DOSE_REF_BLUE ||
                   m_step == CAL_STEP_DOSE_REF_SAVE) {
            m_focusEditPercent = m_systemSettings.focusBrightnessPercent;
            m_engine->playConfirmTone();
            goTo(CAL_STEP_MENU);
        } else if (m_step == CAL_STEP_DOSE_REF_GREEN_RUNNING ||
                   m_step == CAL_STEP_DOSE_REF_BLUE_RUNNING) {
            m_engine->abortCalibrationExposure();
            m_engine->playConfirmTone();
            goTo(CAL_STEP_MENU);
        } else if (m_step == CAL_STEP_INPUT_BLUE || m_step == CAL_STEP_SUMMARY_SAVE) {
            // step entry: one step back, blank field and inputs are kept
            m_engine->playConfirmTone();
            goTo(m_step == CAL_STEP_SUMMARY_SAVE ? CAL_STEP_INPUT_BLUE : CAL_STEP_INPUT_GREEN);
        } else if (m_step == CAL_STEP_INPUT_GREEN) {
            m_confirmCancel = true;
            m_engine->playConfirmTone();
        } else {                                  // otherwise abort (also during exposure/measurement flash)
            cancelWizard();
            m_engine->playDoubleConfirmTone();
        }
        return;
    }
    if (input.wasButtonLongPressed(BTN_DPAD_OK)) {
        if (m_step == CAL_STEP_MENU) {
            cancelWizard();
            m_engine->playConfirmTone();
            return;
        }
        if (m_step == CAL_STEP_FOCUS_SETTING || m_step == CAL_STEP_SYSTEM_INFO ||
            m_step == CAL_STEP_DOSE_REF_GREEN || m_step == CAL_STEP_DOSE_REF_BLUE ||
            m_step == CAL_STEP_DOSE_REF_SAVE) {
            m_focusEditPercent = m_systemSettings.focusBrightnessPercent;
            m_engine->playConfirmTone();
            goTo(CAL_STEP_MENU);
            return;
        }
    }
    if (input.wasButtonLongPressed(BTN_DPAD_DOWN)) {
        cancelWizard();
        m_engine->playDoubleConfirmTone();
        return;
    }
    // During exposure/measurement flash all other buttons have no effect
    if (m_engine->isCalibrationExposing() || m_step == CAL_STEP_EMPTY_MEASURING) {
        return;
    }

    const bool ok    = input.wasButtonShortPressed(BTN_DPAD_OK);
    const bool up    = input.wasButtonShortPressed(BTN_DPAD_UP);
    const bool down  = input.wasButtonShortPressed(BTN_DPAD_DOWN);
    const bool left  = input.wasButtonPressed(BTN_DPAD_LEFT);
    const bool right = input.wasButtonPressed(BTN_DPAD_RIGHT);
    const bool start = input.wasButtonPressed(BTN_START) || input.wasButtonPressed(BTN_FOOT);
    const bool probe = input.wasButtonPressed(BTN_PROBE);

    switch (m_step) {
        case CAL_STEP_MENU:
            if (up) {
                adjust(-1);
            } else if (down) {
                adjust(1);
            } else if (ok) {
                if (m_menuCursor == 0) {
                    m_emptyValid = false;
                    m_engine->playConfirmTone();
                    goTo(CAL_STEP_EMPTY_PROBE);
                } else if (m_menuCursor == 1) {
                    m_menuCursor = m_activeSlot;
                    m_engine->playConfirmTone();
                    goTo(CAL_STEP_PROFILE_SELECT);
                } else if (m_menuCursor == 2) {
                    if (!m_engine->isSensorAvailable()) {
                        m_engine->playErrorTone();
                        notify("AS7341 FEHLT");
                    } else {
                        m_doseReferenceGreen = 0;
                        m_doseReferenceBlue = 0;
                        m_engine->playConfirmTone();
                        goTo(CAL_STEP_DOSE_REF_GREEN);
                    }
                } else if (m_menuCursor == 3) {
                    m_focusEditPercent = m_systemSettings.focusBrightnessPercent;
                    m_engine->playConfirmTone();
                    goTo(CAL_STEP_FOCUS_SETTING);
                } else if (m_menuCursor == 4) {
                    if (toggleMetronome()) {
                        m_engine->playConfirmTone();
                    } else {
                        m_engine->playErrorTone();
                        notify("NVS-SCHREIBFEHLER");
                    }
                } else if (m_menuCursor == 5) {
                    m_engine->playConfirmTone();
                    goTo(CAL_STEP_SYSTEM_INFO);
                } else {
                    cancelWizard();
                    m_engine->playConfirmTone();
                }
            }
            break;

        case CAL_STEP_FOCUS_SETTING:
            if (left || right) {
                const int16_t delta = right ? 5 : -5;
                const uint8_t percent = static_cast<uint8_t>(clampi(
                    static_cast<int16_t>(m_focusEditPercent) + delta,
                    cfg::FOCUS_MIN_PERCENT, cfg::FOCUS_MAX_PERCENT));
                if (percent != m_focusEditPercent) {
                    m_focusEditPercent = percent;
                    m_engine->playConfirmTone();
                } else {
                    m_engine->playErrorTone();
                }
            } else if (ok) {
                if (m_focusEditPercent == m_systemSettings.focusBrightnessPercent ||
                    setFocusBrightnessPercent(m_focusEditPercent)) {
                    m_engine->playConfirmTone();
                    goTo(CAL_STEP_MENU);
                } else {
                    m_engine->playErrorTone();
                    notify("NVS-SCHREIBFEHLER");
                }
            }
            break;

        case CAL_STEP_SYSTEM_INFO:
            if (ok) {
                m_engine->playConfirmTone();
                goTo(CAL_STEP_MENU);
            }
            break;

        case CAL_STEP_DOSE_REF_GREEN:
            if (ok) {
                if (m_engine->startDoseReferenceMeasurement(false)) {
                    goTo(CAL_STEP_DOSE_REF_GREEN_RUNNING);
                } else {
                    m_engine->playErrorTone();
                    notify("MESSUNG GESPERRT");
                }
            }
            break;

        case CAL_STEP_DOSE_REF_BLUE:
            if (ok) {
                if (m_engine->startDoseReferenceMeasurement(true)) {
                    goTo(CAL_STEP_DOSE_REF_BLUE_RUNNING);
                } else {
                    m_engine->playErrorTone();
                    notify("MESSUNG GESPERRT");
                }
            }
            break;

        case CAL_STEP_DOSE_REF_SAVE:
            if (ok) {
                const DoseReference reference = {
                    m_doseReferenceGreen, m_doseReferenceBlue, dose::REFERENCE_FORMAT_VERSION};
                if (saveDoseReference(reference)) {
                    m_engine->playConfirmTone();
                    goTo(CAL_STEP_MENU);
                } else {
                    m_engine->playErrorTone();
                    notify("REFERENZ/NVS FEHLER");
                }
            }
            break;

        case CAL_STEP_PROFILE_SELECT:
            if (up || left) {
                adjust(-1);
            } else if (down || right) {
                adjust(1);
            } else if (ok) {
                commitProfileSelect();
            } else if (probe) {
                m_menuCursor = 1;
                goTo(CAL_STEP_MENU);
            }
            break;

        case CAL_STEP_EMPTY_PROBE:
            if (start || probe) {
                if (probeReady()) {
                    m_emptyValid = false;
                    m_emptySaveFailed = false;
                    goTo(CAL_STEP_EMPTY_MEASURING);
                }
            } else if (ok && m_savedEmptyValid) {
                m_raw.ev0Green = m_savedEv0Green;
                m_raw.ev0Blue = m_savedEv0Blue;
                m_emptyValid = true;
                m_emptySaveFailed = false;
                m_engine->playConfirmTone();
                Serial.println(F("[CAL] Gesicherte Leerfeldwerte uebernommen"));
                goTo(CAL_STEP_EMPTY_RESULT);
            }
            break;

        case CAL_STEP_EMPTY_RESULT:
            if (ok) {
                if (m_emptySaveFailed) {
                    if (saveEmptyBackup(m_raw.ev0Green, m_raw.ev0Blue)) {
                        m_emptySaveFailed = false;
                        m_engine->playConfirmTone();
                        notify("LEERFELD GESICHERT");
                    } else {
                        m_engine->playErrorTone();
                    }
                } else {
                    m_engine->playConfirmTone();
                    goTo(CAL_STEP_EXPOSE_GREEN);
                }
            } else if (probe && probeReady()) {
                m_emptyValid = false;
                m_emptySaveFailed = false;
                goTo(CAL_STEP_EMPTY_MEASURING);
            }
            break;

        case CAL_STEP_EXPOSE_GREEN:
        case CAL_STEP_EXPOSE_BLUE: {
            const bool blue = (m_step == CAL_STEP_EXPOSE_BLUE);
            if (start) {
                if (m_engine->startCalibrationExposure(blue ? 0 : 255, blue ? 255 : 0,
                                                       cfg::CAL_DEFAULT_EXPOSURE_MS)) {
                    m_exposeDone = false;
                }
            } else if (ok) {
                if (m_exposeDone) {
                    m_engine->playConfirmTone();
                    goTo(blue ? CAL_STEP_INPUT_GREEN : CAL_STEP_EXPOSE_BLUE);
                } else {
                    m_engine->playErrorTone();
                    notify("ERST BELICHTEN");
                }
            }
            break;
        }

        case CAL_STEP_INPUT_GREEN:
        case CAL_STEP_INPUT_BLUE:
            if (up || down) {
                m_editBlack = !m_editBlack;
            } else if (left) {
                adjust(-1);
            } else if (right) {
                adjust(1);
            } else if (ok) {
                const bool blue = (m_step == CAL_STEP_INPUT_BLUE);
                if (validateInput(blue)) {
                    m_engine->playConfirmTone();
                    if (blue) {
                        buildSummary();
                    } else {
                        goTo(CAL_STEP_INPUT_BLUE);
                    }
                }
            }
            break;

        case CAL_STEP_SUMMARY_SAVE:
            if (left) {
                adjust(-1);
            } else if (right) {
                adjust(1);
            } else if (ok) {
                commitSave();
            }
            break;

        default:
            break;
    }
}

// ---------------------------------------------------------------------------
// Display snapshot
// ---------------------------------------------------------------------------
void CalibrationManager::publishView() {
    CalibrationView v{};
    v.step          = m_step;
    v.menuCursor    = m_menuCursor;
    v.activeProfile = m_activeSlot;
    v.targetProfile = m_targetSlot;
    memcpy(v.activeName, m_active.name, sizeof(v.activeName));
    for (uint8_t i = 0; i < MAX_PROFILES; ++i) {
        v.profileUsed[i] = m_slotUsed[i];
        memcpy(v.slotName[i], m_slotName[i], sizeof(v.slotName[i]));
    }
    v.probeOk           = m_densito->isPresent();
    v.savedEmptyValid   = m_savedEmptyValid;
    v.sensorOk          = m_engine->isSensorAvailable();
    v.displayOk         = m_display->isPresent();
    v.focusBrightnessPercent = m_step == CAL_STEP_FOCUS_SETTING
                                   ? m_focusEditPercent
                                   : m_systemSettings.focusBrightnessPercent;
    v.metronomeEnabled = m_systemSettings.metronomeEnabled != 0;
    v.doseReferenceValid = m_doseReferenceValid;
    v.doseReferenceMeasurementFailed = m_engine->doseReferenceMeasurementFailed();
    v.doseReferenceGreen = m_doseReferenceGreen;
    v.doseReferenceBlue = m_doseReferenceBlue;
    const bool showSavedEmpty = m_step == CAL_STEP_EMPTY_PROBE && m_savedEmptyValid;
    v.ev0Green          = showSavedEmpty ? m_savedEv0Green : m_raw.ev0Green;
    v.ev0Blue           = showSavedEmpty ? m_savedEv0Blue : m_raw.ev0Blue;
    const bool referenceRunning = m_step == CAL_STEP_DOSE_REF_GREEN_RUNNING ||
                                  m_step == CAL_STEP_DOSE_REF_BLUE_RUNNING;
    v.exposeTotalMs     = referenceRunning ? 1000 : cfg::CAL_DEFAULT_EXPOSURE_MS;
    v.exposeRunning     = m_engine->isCalibrationExposing();
    v.exposeRemainingMs = v.exposeRunning ? m_engine->calibrationRemainingMs() : cfg::CAL_DEFAULT_EXPOSURE_MS;
    v.exposeDone        = m_exposeDone;
    v.editBlack         = m_editBlack;

    const uint8_t *white = editedWhite();
    const uint8_t *black = editedBlack();
    if (white != nullptr && black != nullptr) {
        v.stepWhite = *white;
        v.stepBlack = *black;
        v.spanEv    = rangeFromSteps(*white, *black);
    }
    v.rangeG     = rangeFromSteps(m_raw.stepWhiteG, m_raw.stepBlackG);
    v.rangeB     = rangeFromSteps(m_raw.stepWhiteB, m_raw.stepBlackB);
    v.speedRatio = speedRatioFromSteps(m_raw.stepWhiteG, m_raw.stepWhiteB);
    if (m_confirmCancel) {
        snprintf(v.message, sizeof(v.message), "OK=ABBR BACK=WEITER");
    } else if (m_step == CAL_STEP_EMPTY_RESULT && m_emptySaveFailed) {
        snprintf(v.message, sizeof(v.message), "NVS FEHLER OK=RETRY");
    } else {
        memcpy(v.message, m_msg, sizeof(v.message));
    }

    m_display->setCalibrationView(v);
}

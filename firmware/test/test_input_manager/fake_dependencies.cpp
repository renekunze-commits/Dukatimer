#include <unity.h>

#include "CalibrationManager.h"
#include "Densitometer.h"
#include "DisplayManager.h"

// The tested input paths must not call any of these functions.
#define UNEXPECTED_CALL() TEST_FAIL_MESSAGE(__func__)

Densitometer::Densitometer() {}
bool Densitometer::begin(TwoWire &) { UNEXPECTED_CALL(); return false; }
bool Densitometer::reconnect() { UNEXPECTED_CALL(); return false; }
bool Densitometer::captureStart(float) { UNEXPECTED_CALL(); return false; }
CaptureStatus Densitometer::capturePoll(ChannelReading &) { UNEXPECTED_CALL(); return CAPTURE_DONE; }
void Densitometer::captureCancel() { UNEXPECTED_CALL(); }
bool Densitometer::combineEv(const ChannelReading &, const ChannelReading &, float &) {
    UNEXPECTED_CALL();
    return false;
}
const char *Densitometer::qualityText(ChannelQuality) { UNEXPECTED_CALL(); return ""; }
char Densitometer::slotLabel(ProbeSlotId) { UNEXPECTED_CALL(); return '?'; }
void Densitometer::cycleSlot(int8_t) { UNEXPECTED_CALL(); }
bool Densitometer::addSample(float) { UNEXPECTED_CALL(); return false; }
bool Densitometer::undoSample() { UNEXPECTED_CALL(); return false; }
bool Densitometer::clearActive() { UNEXPECTED_CALL(); return false; }
bool Densitometer::clearAll() { UNEXPECTED_CALL(); return false; }
bool Densitometer::adjustTargetZone(int32_t, FStopStep) { UNEXPECTED_CALL(); return false; }
bool Densitometer::hasData() const { UNEXPECTED_CALL(); return false; }
bool Densitometer::evaluate(const PaperProfile &, GradeIndex, DensitometryResult &) const {
    UNEXPECTED_CALL();
    return false;
}
ZoneMarkers Densitometer::computeMarkers(const ExposureParams &, const PaperProfile &) const {
    UNEXPECTED_CALL();
    return {};
}
MeasureView Densitometer::makeView(bool, FStopStep) const { UNEXPECTED_CALL(); return {}; }

DisplayManager::DisplayManager() : m_lcd(cfg::I2C_ADDR_DISPLAY, cfg::LCD_COLS, cfg::LCD_ROWS) {}
bool DisplayManager::init() { UNEXPECTED_CALL(); return false; }
void DisplayManager::showNotice(const char *, uint32_t) { UNEXPECTED_CALL(); }
void DisplayManager::setZoneMarkers(int8_t, int8_t, int8_t) { UNEXPECTED_CALL(); }
void DisplayManager::update(SystemState, const ExposureParams &, const PaperProfile &,
                            const ExposureProgress &, bool, uint32_t, uint32_t, const char *) {
    UNEXPECTED_CALL();
}

void DisplayManager::renderExposureNow(GradeIndex, const ExposureProgress &, bool, uint32_t, uint32_t, bool) {}

bool CalibrationManager::init(ExposureEngine &, Densitometer &, DisplayManager &) {
    UNEXPECTED_CALL();
    return false;
}
bool CalibrationManager::enterWizard() { UNEXPECTED_CALL(); return false; }
void CalibrationManager::cancelWizard() { UNEXPECTED_CALL(); }
bool CalibrationManager::isLightSensitiveStep() const { UNEXPECTED_CALL(); return true; }
void CalibrationManager::update() { UNEXPECTED_CALL(); }
void CalibrationManager::handleButtons(const InputManager &) { UNEXPECTED_CALL(); }
void CalibrationManager::handleEncoders(int16_t, int16_t) { UNEXPECTED_CALL(); }
bool CalibrationManager::cycleProfile(int8_t) { UNEXPECTED_CALL(); return false; }

#undef UNEXPECTED_CALL

/**
 * @file Densitometer.cpp
 * @brief Implementation of the TSL2591 probe, measurement slots and zone evaluation (see Densitometer.h).
 */

#include "Densitometer.h"

#include <math.h>

#include "CalibrationMath.h"
#include "FStop.h"

namespace {

// TSL2591 registers (command byte: 0x80 | 0x20 "normal operation" | register address)
constexpr uint8_t kCmdNormal  = 0xA0;
constexpr uint8_t kRegEnable  = 0x00;
constexpr uint8_t kRegConfig  = 0x01;
constexpr uint8_t kRegId      = 0x12;
constexpr uint8_t kRegStatus  = 0x13;
constexpr uint8_t kRegC0Data  = 0x14;  // C0DATAL, C0DATAH, C1DATAL, C1DATAH

constexpr uint8_t kEnablePowerOn = 0x01;  // PON
constexpr uint8_t kEnableAen     = 0x02;  // ALS enable
constexpr uint8_t kStatusAvalid  = 0x01;

constexpr uint8_t kGainMax = 3;
constexpr char kSlotLabels[SLOT_COUNT] = {'S', 'M', 'L'};

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

}  // namespace

Densitometer::Densitometer() {
    const float defaults[SLOT_COUNT] = {cfg::DEFAULT_ZONE_SHADOW, cfg::DEFAULT_ZONE_MIDTONE,
                                        cfg::DEFAULT_ZONE_HIGHLIGHT};
    for (uint8_t i = 0; i < SLOT_COUNT; ++i) {
        m_slots[i] = ProbeSlot{};
        m_slots[i].targetZone = defaults[i];
    }
}

// ---------------------------------------------------------------------------
// Sensor: register access (every transaction bounded by the Wire timeout)
// ---------------------------------------------------------------------------
bool Densitometer::writeReg(uint8_t reg, uint8_t value) {
    if (m_wire == nullptr) {
        return false;
    }
    m_wire->beginTransmission(cfg::I2C_ADDR_TSL2591);
    m_wire->write(static_cast<uint8_t>(kCmdNormal | reg));
    m_wire->write(value);
    return m_wire->endTransmission() == 0;
}

bool Densitometer::readRegs(uint8_t reg, uint8_t *buf, uint8_t len) {
    if (m_wire == nullptr) {
        return false;
    }
    m_wire->beginTransmission(cfg::I2C_ADDR_TSL2591);
    m_wire->write(static_cast<uint8_t>(kCmdNormal | reg));
    if (m_wire->endTransmission(false) != 0) {
        return false;
    }
    if (m_wire->requestFrom(static_cast<uint16_t>(cfg::I2C_ADDR_TSL2591), static_cast<size_t>(len),
                            true) != len) {
        return false;
    }
    for (uint8_t i = 0; i < len; ++i) {
        if (m_wire->available() <= 0) {
            return false;
        }
        buf[i] = static_cast<uint8_t>(m_wire->read());
    }
    return true;
}

void Densitometer::powerDown() {
    writeReg(kRegEnable, 0x00);
}

void Densitometer::markLost(const char *why) {
    if (m_present) {
        Serial.printf("[WARN] TSL2591-Sonde verloren (%s)\n", why);
    }
    m_present   = false;
    m_capActive = false;
    m_capDone   = false;
}

bool Densitometer::begin(TwoWire &wire) {
    m_wire = &wire;
    m_wire->setTimeOut(cfg::I2C_TIMEOUT_MS);
    m_present   = false;
    m_capActive = false;
    m_capDone   = false;

    m_wire->beginTransmission(cfg::I2C_ADDR_TSL2591);
    if (m_wire->endTransmission() != 0) {
        Serial.printf("[WARN] TSL2591 (0x%02X) antwortet nicht - Sonde fehlt oder nicht angesteckt\n",
                      cfg::I2C_ADDR_TSL2591);
        return false;
    }
    uint8_t id = 0;
    if (!readRegs(kRegId, &id, 1) || id != cfg::TSL_ID_VALUE) {
        Serial.printf("[WARN] Geraet an 0x%02X ist kein TSL2591 (ID 0x%02X)\n", cfg::I2C_ADDR_TSL2591, id);
        return false;
    }
    powerDown();
    m_present = true;
    Serial.printf("[PROBE] TSL2591 initialisiert (Wire, 0x%02X)\n", cfg::I2C_ADDR_TSL2591);
    return true;
}

bool Densitometer::reconnect() {
    if (m_present) {
        return true;
    }
    return begin(m_wire != nullptr ? *m_wire : Wire);
}

// ---------------------------------------------------------------------------
// Sensor: channel measurement with auto-gain (non-blocking)
// ---------------------------------------------------------------------------
bool Densitometer::startIntegration() {
    // Power cycle restarts integration: the result contains only light from this moment on.
    if (!writeReg(kRegEnable, 0x00) ||
        !writeReg(kRegConfig, static_cast<uint8_t>((m_gain << 4) | cfg::TSL_ATIME_CODE)) ||
        !writeReg(kRegEnable, static_cast<uint8_t>(kEnablePowerOn | kEnableAen))) {
        markLost("Schreibfehler");
        return false;
    }
    return true;
}

bool Densitometer::captureStart(float calFactor) {
    m_capActive   = false;
    m_capDone     = false;
    m_capAttempts = 0;
    m_capCal      = calFactor;
    m_capResult   = ChannelReading{};
    if (!m_present) {
        m_capResult.quality = CHQ_BUS_ERROR;
        return false;
    }
    if (m_gain > kGainMax) {
        m_gain = 1;
    }
    if (!startIntegration()) {
        m_capResult.quality = CHQ_BUS_ERROR;
        return false;
    }
    m_capActive = true;
    return true;
}

void Densitometer::captureCancel() {
    if (m_capActive) {
        powerDown();
    }
    m_capActive = false;
    m_capDone   = false;
}

CaptureStatus Densitometer::capturePoll(ChannelReading &out) {
    if (m_capDone || !m_capActive) {
        out = m_capResult;
        return CAPTURE_DONE;
    }

    const auto finish = [&](ChannelQuality q) {
        m_capResult.quality = q;
        m_capResult.gain    = m_gain;
        m_capDone           = true;
        m_capActive         = false;
        if (m_present) {
            powerDown();
        }
        out = m_capResult;
        return CAPTURE_DONE;
    };

    uint8_t status = 0;
    if (!readRegs(kRegStatus, &status, 1)) {
        markLost("Lesefehler");
        return finish(CHQ_BUS_ERROR);
    }
    if ((status & kStatusAvalid) == 0) {
        return CAPTURE_BUSY;
    }

    uint8_t raw[4];
    if (!readRegs(kRegC0Data, raw, sizeof(raw))) {
        markLost("Lesefehler");
        return finish(CHQ_BUS_ERROR);
    }
    const uint16_t ch0 = static_cast<uint16_t>(raw[0] | (raw[1] << 8));
    const uint16_t ch1 = static_cast<uint16_t>(raw[2] | (raw[3] << 8));
    ++m_capAttempts;
    m_capResult.ch0 = ch0;
    m_capResult.ch1 = ch1;

    const bool canRetry = m_capAttempts < cfg::TSL_MAX_ATTEMPTS;
    const bool saturated = (ch0 >= cfg::TSL_SATURATION_COUNT) || (ch1 >= cfg::TSL_SATURATION_COUNT);

    if (saturated) {
        if (m_gain > 0 && canRetry) {
            --m_gain;
            if (!startIntegration()) {
                return finish(CHQ_BUS_ERROR);
            }
            return CAPTURE_BUSY;
        }
        m_capResult.lux = 0.0f;
        m_capResult.ev  = 0.0f;
        return finish(CHQ_SATURATED);
    }

    if (ch0 < cfg::TSL_LOW_COUNT && m_gain < kGainMax && canRetry) {
        // Target 15000 counts: largest gain that does not exceed the factor
        const float wanted = cfg::TSL_GAIN_FACTOR[m_gain] *
                             (static_cast<float>(cfg::TSL_TARGET_COUNT) / static_cast<float>(ch0 > 0 ? ch0 : 1));
        uint8_t next = static_cast<uint8_t>(m_gain + 1);
        for (uint8_t g = kGainMax; g > next; --g) {
            if (cfg::TSL_GAIN_FACTOR[g] <= wanted) {
                next = g;
                break;
            }
        }
        m_gain = next;
        if (!startIntegration()) {
            return finish(CHQ_BUS_ERROR);
        }
        return CAPTURE_BUSY;
    }

    if (ch0 < cfg::TSL_MIN_VALID_COUNT) {
        return finish(CHQ_TOO_DARK);
    }

    const float cpl = (cfg::TSL_ATIME_MS * cfg::TSL_GAIN_FACTOR[m_gain]) / cfg::TSL_LUX_DF;
    const float c0  = static_cast<float>(ch0);
    const float c1  = static_cast<float>(ch1);
    float lux = fmaxf((c0 - cfg::TSL_LUX_COEF_B * c1) / cpl,
                      (cfg::TSL_LUX_COEF_C * c0 - cfg::TSL_LUX_COEF_D * c1) / cpl);
    if (lux <= 0.0f) {
        lux = c0 / cpl;  // IR share overestimated (pure LED light): use broadband value
    }
    lux *= m_capCal;
    if (!(lux > 0.0f)) {
        return finish(CHQ_TOO_DARK);
    }
    m_capResult.lux = lux;
    m_capResult.ev  = log2f(lux);
    return finish(CHQ_OK);
}

bool Densitometer::combineEv(const ChannelReading &green, const ChannelReading &blue, float &evOut) {
    if (green.quality != CHQ_OK || blue.quality != CHQ_OK) {
        return false;
    }
    const float e = cfg::MEAS_WEIGHT_GREEN * green.lux + cfg::MEAS_WEIGHT_BLUE * blue.lux;
    if (!(e > 0.0f)) {
        return false;
    }
    evOut = log2f(e);
    return true;
}

const char *Densitometer::qualityText(ChannelQuality q) {
    switch (q) {
        case CHQ_OK:        return "OK";
        case CHQ_SATURATED: return "ZU HELL (SAETTIG.)";
        case CHQ_TOO_DARK:  return "ZU DUNKEL";
        case CHQ_BUS_ERROR: return "SONDE FEHLT!";
        case CHQ_TIMEOUT:   return "MESS-TIMEOUT";
        case CHQ_INTERLOCK: return "INTERLOCK ABBRUCH";
        default:            return "?";
    }
}

// ---------------------------------------------------------------------------
// Slots
// ---------------------------------------------------------------------------
char Densitometer::slotLabel(ProbeSlotId id) {
    return id < SLOT_COUNT ? kSlotLabels[id] : '?';
}

void Densitometer::recomputeMean(ProbeSlot &slot) {
    if (slot.count == 0) {
        slot.meanEv = 0.0f;
        return;
    }
    float sum = 0.0f;
    for (uint8_t i = 0; i < slot.count; ++i) {
        sum += slot.ev[i];
    }
    slot.meanEv = sum / static_cast<float>(slot.count);
}

void Densitometer::cycleSlot(int8_t dir) {
    int8_t next = static_cast<int8_t>(m_active) + (dir >= 0 ? 1 : -1);
    if (next < 0) next = SLOT_COUNT - 1;
    if (next >= SLOT_COUNT) next = 0;
    m_active = static_cast<ProbeSlotId>(next);
}

bool Densitometer::addSample(float ev) {
    ProbeSlot &s = m_slots[m_active];
    if (s.count >= ProbeSlot::MAX_SAMPLES) {
        return false;
    }
    s.ev[s.count++] = ev;
    recomputeMean(s);
    return true;
}

bool Densitometer::undoSample() {
    ProbeSlot &s = m_slots[m_active];
    if (s.count == 0) {
        return false;
    }
    --s.count;
    recomputeMean(s);
    return true;
}

bool Densitometer::clearActive() {
    ProbeSlot &s = m_slots[m_active];
    if (s.count == 0) {
        return false;
    }
    s.count = 0;
    recomputeMean(s);
    return true;
}

bool Densitometer::clearAll() {
    bool any = false;
    for (uint8_t i = 0; i < SLOT_COUNT; ++i) {
        any = any || (m_slots[i].count > 0);
        m_slots[i].count = 0;
        recomputeMean(m_slots[i]);
    }
    return any;
}

bool Densitometer::adjustTargetZone(int32_t steps, FStopStep stepSize) {
    ProbeSlot &s = m_slots[m_active];
    const float oldZone = s.targetZone;
    float z = oldZone + static_cast<float>(steps) * fstopStepValue(stepSize);
    z = roundf(z * 12.0f) / 12.0f;  // drift-free onto the 1/12 EV grid
    z = clampf(z, cfg::ZONE_MIN, cfg::ZONE_MAX);
    s.targetZone = z;
    return fabsf(z - oldZone) >= 0.01f;
}

bool Densitometer::hasData() const {
    for (uint8_t i = 0; i < SLOT_COUNT; ++i) {
        if (m_slots[i].count > 0) {
            return true;
        }
    }
    return false;
}

MeasureView Densitometer::makeView(bool measureMode, FStopStep stepSize) const {
    MeasureView v{};
    v.measureMode = measureMode;
    v.probeOk     = m_present;
    v.activeSlot  = m_active;
    v.stepSize    = stepSize;
    for (uint8_t i = 0; i < SLOT_COUNT; ++i) {
        v.count[i]      = m_slots[i].count;
        v.meanEv[i]     = m_slots[i].meanEv;
        v.targetZone[i] = m_slots[i].targetZone;
    }
    return v;
}

// ---------------------------------------------------------------------------
// Evaluation
// ---------------------------------------------------------------------------
float Densitometer::zonesPerEv(const PaperProfile &profile, GradeIndex grade) {
    const float rangeEv = (grade < NUM_GRADES) ? profile.grades[grade].rangeEv : 0.0f;
    return (rangeEv > 0.1f) ? (cfg::DENSITO_ZONE_SPAN_REF / rangeEv) : 1.0f;
}

/// The Zone VIII constant of a calibrated profile, or the legacy reference values of the default.
float Densitometer::anchorTimeMs(const ProbeSlot &slot, const PaperProfile &profile, GradeIndex grade) const {
    return calibration::anchorTimeMs(profile, grade, slot.meanEv, slot.targetZone, zonesPerEv(profile, grade));
}

GradeIndex Densitometer::pickGrade(const PaperProfile &profile, float requiredRangeEv) {
    uint8_t best     = 0;
    float   bestDiff = fabsf(profile.grades[0].rangeEv - requiredRangeEv);
    for (uint8_t g = 1; g < NUM_GRADES; ++g) {
        const float diff = fabsf(profile.grades[g].rangeEv - requiredRangeEv);
        if (diff < bestDiff) {
            best     = g;
            bestDiff = diff;
        }
    }
    return static_cast<GradeIndex>(best);
}

bool Densitometer::evaluate(const PaperProfile &profile, GradeIndex currentGrade,
                            DensitometryResult &out) const {
    out = DensitometryResult{};
    out.grade = currentGrade;

    const ProbeSlot &sh = m_slots[SLOT_SHADOW];
    const ProbeSlot &mi = m_slots[SLOT_MIDTONE];
    const ProbeSlot &hi = m_slots[SLOT_HIGHLIGHT];
    const bool hasS = sh.count > 0;
    const bool hasM = mi.count > 0;
    const bool hasL = hi.count > 0;
    if (!hasS && !hasM && !hasL) {
        return false;
    }
    out.valid = true;

    if (hasS && hasL) {
        // Case 1: full contrast - grade from the negative range. The zone distance scales the
        // required paper range (reference: Zone VIII to Zone I = 7 zones correspond to rangeEv).
        out.fallNumber = 1;
        out.deltaEv    = sh.meanEv - hi.meanEv;
        out.deltaZone  = hi.targetZone - sh.targetZone;
        if (out.deltaEv > 0.0f && out.deltaZone >= 1.0f) {
            const float required = out.deltaEv * cfg::DENSITO_ZONE_SPAN_REF / out.deltaZone;
            out.grade        = pickGrade(profile, required);
            out.gradeChanged = true;
        }
    } else if (hasL) {
        out.fallNumber = 3;  // highlights without [S] (optionally with [M]): high-key
    } else if (!hasS) {
        out.fallNumber = 2;  // midtones only
    } else {
        out.fallNumber = 4;  // shadows without [L] (optionally with [M]): low-key
    }
    // Grade stays unchanged in cases 2..4; with [M] + one edge anchor the weighted mean
    // below balances the base time.

    // Base time: full contrast without [M] -> highlight priority (only [L]); otherwise weighted balance
    // in log-time space over all occupied anchors (single anchor = exactly its target zone).
    float weightSum = 0.0f;
    float logSum    = 0.0f;
    const auto addAnchor = [&](const ProbeSlot &slot, float weight) {
        if (slot.count == 0) {
            return;
        }
        const float t = fmaxf(anchorTimeMs(slot, profile, out.grade), 1.0f);
        logSum    += weight * log2f(t);
        weightSum += weight;
    };
    if (hasS && hasL && !hasM) {
        addAnchor(hi, 1.0f);
    } else {
        addAnchor(sh, cfg::DENSITO_WEIGHT_SHADOW);
        addAnchor(mi, cfg::DENSITO_WEIGHT_MIDTONE);
        addAnchor(hi, cfg::DENSITO_WEIGHT_HIGHLIGHT);
    }
    const float timeMs = clampf(exp2f(logSum / weightSum), static_cast<float>(cfg::MIN_EXPOSURE_MS),
                                static_cast<float>(cfg::MAX_EXPOSURE_MS));
    out.baseTimeMs = static_cast<uint32_t>(timeMs + 0.5f);
    return true;
}

/// Zone Z_i = Z_ref - kGrad * dDose_i. The zone depends only on the actual dose (time, reading,
/// paper speed), not on the desired target zone; each extra stop of dose darkens by kGrad
/// zones (hard grade spreads, soft compresses). Inverse of anchorTimeMs().
ZoneMarkers Densitometer::computeMarkers(const ExposureParams &params, const PaperProfile &profile) const {
    ZoneMarkers m{-1, -1, -1};
    int8_t *const outs[SLOT_COUNT] = {&m.shadow, &m.midtone, &m.highlight};

    const float effMs = fmaxf(static_cast<float>(effectiveTimeMs(params)), 1.0f);
    const float kGrad = zonesPerEv(profile, params.grade);

    for (uint8_t i = 0; i < SLOT_COUNT; ++i) {
        const ProbeSlot &s = m_slots[i];
        if (s.count == 0) {
            continue;
        }
        const float z = calibration::zoneAtExposure(profile, params.grade, s.meanEv, effMs, kGrad);
        *outs[i] = static_cast<int8_t>(clampf(roundf(z), cfg::ZONE_MIN, cfg::ZONE_MAX));
    }
    return m;
}

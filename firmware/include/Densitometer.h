#pragma once
/**
 * @file Densitometer.h
 * @brief TSL2591 easel probe (Wire/bus 0, 0x29), measurement slots and zone evaluation.
 *
 * - The sensor is accessed directly via registers (Adafruit lux formula). This is deliberately
 *   not the Adafruit class: its getFullLuminosity() blocks via delay() and does not report
 *   I2C errors. Here every transaction is bounded by the Wire timeout, every wait is
 *   bounded by the caller (millis-based), and there are no endless loops.
 * - Missing/unplugged probe: begin()/reconnect() return false, measurements end with CHQ_BUS_ERROR.
 * - A channel measurement (captureStart()/capturePoll()) is non-blocking and adjusts gain
 *   automatically (retry on saturation or insufficient signal).
 * - EV = log2(illuminance in lux): bright = high EV. In the negative, shadows are thin (high EV),
 *   highlights dense (low EV), hence negative range = EV(S) - EV(L) > 0.
 * - No heap allocation; all data is fixed-size.
 */

#include <Arduino.h>
#include <Wire.h>
#include <stdint.h>

#include "config.h"
#include "types.h"

enum CaptureStatus : uint8_t {
    CAPTURE_BUSY = 0,  ///< integration still running
    CAPTURE_DONE       ///< result available (even with poor quality, see ChannelReading::quality)
};

class Densitometer {
public:
    Densitometer();

    // ----- Sensor ---------------------------------------------------------
    /// Checks address and ID, initializes the sensor (power-down). Wire must be started.
    /// @return false if no probe responds (no hang, warning on Serial).
    bool begin(TwoWire &wire = Wire);
    /// Reconnect attempt (probe hot-plug); Serial output only on success.
    bool reconnect();
    bool isPresent() const { return m_present; }

    /// Starts a channel measurement. 'calFactor' = calibration factor of the LED channel (cfg::TSL_CAL_*).
    /// @return false on bus error (probe is then considered absent).
    bool captureStart(float calFactor);
    /// Non-blocking. Returns BUSY until the measurement (incl. auto-gain retries) is complete;
    /// then DONE (can be polled repeatedly without further bus traffic).
    CaptureStatus capturePoll(ChannelReading &out);
    /// Aborts a running measurement (sensor to power-down).
    void captureCancel();

    /// Effective EV from both channels: log2(wG*lux_green + wB*lux_blue). false if a channel is not CHQ_OK.
    static bool combineEv(const ChannelReading &green, const ChannelReading &blue, float &evOut);
    static const char *qualityText(ChannelQuality q);

    // ----- Slots ----------------------------------------------------------
    ProbeSlotId activeSlot() const { return m_active; }
    const ProbeSlot &slot(ProbeSlotId id) const { return m_slots[id]; }
    static char slotLabel(ProbeSlotId id);

    /// Switches the active slot: dir > 0 = [S]->[M]->[L]->[S], dir < 0 reversed.
    void cycleSlot(int8_t dir);
    /// Adds a sample to the active slot. false if the slot is full (MAX_SAMPLES).
    bool addSample(float ev);
    /// Deletes the last sample of the active slot. false if empty.
    bool undoSample();
    /// Clears the active slot (target zone is kept). false if already empty.
    bool clearActive();
    /// Clears all slots (target zones are kept). false if all were empty.
    bool clearAll();
    /// Shifts the active slot's target zone by 'steps' detents of size 'stepSize' (EV = zones),
    /// rounds to the 1/12 grid and clamps to 0..IX.
    /// @return true if the value changed.
    bool adjustTargetZone(int32_t steps, FStopStep stepSize);
    bool hasData() const;
    bool slotHasData(ProbeSlotId id) const { return m_slots[id].count > 0; }

    // ----- Evaluation ----------------------------------------------------
    /// Evaluates the slots (cases 1..4 of the specification); does not modify any parameters.
    /// With negative range <= 0 the grade stays unchanged.
    /// @param currentGrade Grade that stays unchanged in cases 2..4.
    /// @return false if no slot is occupied.
    bool evaluate(const PaperProfile &profile, GradeIndex currentGrade, DensitometryResult &out) const;
    /// Zone position of each occupied slot at the current effective time/grade (otherwise -1).
    /// Purely dose-based (Z = V - kGrad * dDose): a hard grade spreads the markers, a soft one compresses them.
    ZoneMarkers computeMarkers(const ExposureParams &params, const PaperProfile &profile) const;
    MeasureView makeView(bool measureMode, FStopStep stepSize) const;

private:
    // Sensor registers
    bool writeReg(uint8_t reg, uint8_t value);
    bool readRegs(uint8_t reg, uint8_t *buf, uint8_t len);
    bool startIntegration();
    void powerDown();
    void markLost(const char *why);

    /// Time in ms (float, unclamped) at which the slot lands exactly on its target zone.
    float anchorTimeMs(const ProbeSlot &slot, const PaperProfile &profile, GradeIndex grade) const;
    /// Zones per stop of paper dose: kGrad = zone span reference / rangeEv (hard > 1, soft < 1).
    static float zonesPerEv(const PaperProfile &profile, GradeIndex grade);
    static GradeIndex pickGrade(const PaperProfile &profile, float requiredRangeEv);
    static void recomputeMean(ProbeSlot &slot);

    TwoWire *m_wire    = nullptr;
    bool     m_present = false;

    // Auto-gain and measurement state
    uint8_t        m_gain        = 1;      ///< index into cfg::TSL_GAIN_FACTOR (retained between measurements)
    bool           m_capActive   = false;
    bool           m_capDone     = false;
    uint8_t        m_capAttempts = 0;
    float          m_capCal      = 1.0f;
    ChannelReading m_capResult{};

    ProbeSlot   m_slots[SLOT_COUNT];
    ProbeSlotId m_active = SLOT_MIDTONE;
};

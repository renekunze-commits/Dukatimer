#pragma once
/**
 * @file types.h
 * @brief Central data types of the Dukatimer (enums and static structs).
 *
 * Dynamic types (std::string, std::vector, ...) are deliberately not
 * used: all structures have a fixed size and live in static
 * memory or on the stack.
 */

#include <stdint.h>

// ---------------------------------------------------------------------------
// Grade: exactly 12 discrete steps (00 ... 5.0 in 0.5 increments)
// ---------------------------------------------------------------------------
enum GradeIndex : uint8_t {
    GRADE_00 = 0,   ///< grade 00
    GRADE_0_0,      ///< grade 0
    GRADE_0_5,
    GRADE_1_0,
    GRADE_1_5,
    GRADE_2_0,
    GRADE_2_5,
    GRADE_3_0,
    GRADE_3_5,
    GRADE_4_0,
    GRADE_4_5,
    GRADE_5_0,
    NUM_GRADES = 12 ///< number of steps (not a valid index!)
};

// ---------------------------------------------------------------------------
// Step sizes for f-stop adjustments of the exposure time
// ---------------------------------------------------------------------------
enum FStopStep : uint8_t {
    STEP_1_1 = 0,   ///< 1    stop per detent
    STEP_1_2,       ///< 1/2  stop
    STEP_1_3,       ///< 1/3  stop
    STEP_1_6,       ///< 1/6  stop
    STEP_1_12,      ///< 1/12 stop
    NUM_FSTOP_STEPS
};

// ---------------------------------------------------------------------------
// Input mode of the time encoder (toggled with FSTOP long)
// ---------------------------------------------------------------------------
enum TimeInputMode : uint8_t {
    TIME_MODE_FSTOP = 0,    ///< turning changes the f-stop offset
    TIME_MODE_SECONDS       ///< turning changes the base time directly in seconds (offset = 0)
};

// ---------------------------------------------------------------------------
// System states (state machine in the super loop)
// ---------------------------------------------------------------------------
enum SystemState : uint8_t {
    STATE_IDLE = 0,             ///< ready, matrix dark, room safelight ON
    STATE_ENLARGER_FOCUS,       ///< grain focusing: matrix white (40%), room safelight OFF
    STATE_ENLARGER_SAFE_RED,    ///< paper setup: matrix red, room safelight ON
    STATE_EXPOSE,               ///< exposure running: matrix green+blue, room safelight OFF
    STATE_PAUSED,               ///< exposure paused: matrix dark, room safelight ON
    STATE_BURN_WAIT,            ///< 30 s prompt after regular end of exposure, head dark
    STATE_BURN_SETUP,           ///< confirmed burn: set EV and grade
    STATE_BURN,                 ///< burn running
    STATE_CALIBRATE,            ///< calibration mode
    STATE_FAULT                 ///< fault, matrix dark, room safelight ON
};

// ---------------------------------------------------------------------------
// Paper profile: LED mix and paper behavior per grade
// ---------------------------------------------------------------------------
struct PaperProfile {
    static constexpr uint8_t NAME_LEN = 16;

    char name[NAME_LEN];        ///< profile name, null-terminated (max. 15 chars)

    struct GradeSetting {
        uint8_t pwmGreen;       ///< PWM green channel (0..255)
        uint8_t pwmBlue;        ///< PWM blue channel  (0..255)
        float   rangeEv;        ///< paper exposure range in EV
        float   speedFactor;    ///< time multiplier of the grade relative to the reference grade (<1 = shorter exposure)
    } grades[NUM_GRADES];       ///< exactly 12 grade steps

    float   log2KGreen = 0.0f; ///< zone VIII constant for pure green (PWM 255), relative to combined blank field EV
    float   log2KBlue  = 0.0f; ///< zone VIII constant for pure blue (PWM 255), = log2KGreen - log2(speedRatio)
    float   speedRatio = 1.0f; ///< sensitivity ratio blue/green
    uint8_t doseCalibrationValid = 0;
};

// ---------------------------------------------------------------------------
// Runtime parameters of an exposure
// ---------------------------------------------------------------------------
struct ExposureParams {
    uint32_t  baseTimeMs;   ///< base exposure time in milliseconds
    float     fstopOffset;  ///< current f-stop offset (+/- stops)
    FStopStep stepSize;     ///< active step size of the time encoder
    GradeIndex grade;       ///< selected grade
    uint8_t   profileIndex; ///< index of the active paper profile
    TimeInputMode timeMode; ///< operating mode of the time encoder (display/UI only)
};

// ---------------------------------------------------------------------------
// Progress of a running/paused exposure (for display routines)
// ---------------------------------------------------------------------------
struct ExposureProgress {
    uint32_t elapsedMs;         ///< time already exposed (excluding pauses)
    uint32_t remainingMs;       ///< remaining time until target time
    float    progressFraction;  ///< 0.0f ... 1.0f
    bool     isPaused;          ///< true in state STATE_PAUSED
};

struct BurnView {
    uint32_t baseTimeMs;         ///< unchanged effective main exposure time
    uint32_t waitRemainingMs;
    float    offsetEv;
    float    additionalTimeMs;
    FStopStep stepSize;
    GradeIndex grade;
    bool     durationValid;
    bool     runningBurn;        ///< also during a paused burn
};

// ---------------------------------------------------------------------------
// Densitometry (step 5): measurement slots, readings, zone structures
// ---------------------------------------------------------------------------
/// The three fixed semantic measurement slots ([S] shadows, [M] midtones, [L] highlights).
enum ProbeSlotId : uint8_t {
    SLOT_SHADOW = 0,
    SLOT_MIDTONE,
    SLOT_HIGHLIGHT,
    SLOT_COUNT
};

/// One slot: up to MAX_SAMPLES individual readings (EV = log2 of the effective illuminance)
/// and the assigned target zone (0.0 .. 9.0 = zone 0..IX, drift-free on the 1/12 EV grid).
struct ProbeSlot {
    static constexpr uint8_t MAX_SAMPLES = 5;

    float   ev[MAX_SAMPLES];  ///< individual values
    uint8_t count;            ///< number of valid individual values
    float   targetZone;       ///< target zone of this slot
    float   meanEv;           ///< logarithmic mean (valid only if count > 0)
};

/// Quality of a channel reading.
enum ChannelQuality : uint8_t {
    CHQ_OK = 0,
    CHQ_SATURATED,   ///< overdriven even at lowest gain (too bright)
    CHQ_TOO_DARK,    ///< barely any signal even at highest gain
    CHQ_BUS_ERROR,   ///< probe missing / I2C error / wrong ID
    CHQ_TIMEOUT,     ///< no completed integration within the time limit
    CHQ_INTERLOCK    ///< measurement aborted due to uncertain switch position
};

/// Measurement result of one LED channel (green or blue).
struct ChannelReading {
    ChannelQuality quality;
    uint16_t       ch0;    ///< raw broadband value (visible + IR)
    uint16_t       ch1;    ///< raw IR value
    uint8_t        gain;   ///< gain index 0..3 (LOW..MAX)
    float          lux;    ///< calibrated illuminance
    float          ev;     ///< log2(lux)
};

/// Result of the sequential split measurement flash.
struct SplitReading {
    ChannelReading green;
    ChannelReading blue;
    float          effectiveEv;  ///< log2(wG*E_green + wB*E_blue); valid only if both channels are CHQ_OK
};

/// Zone positions of the markers on the LCD scale (0..9; negative = no marker).
struct ZoneMarkers {
    int8_t shadow;
    int8_t midtone;
    int8_t highlight;
};

/// Evaluation result (see Densitometer::evaluate()).
struct DensitometryResult {
    bool       valid;           ///< at least one slot populated
    bool       gradeChanged;    ///< true at full contrast ([S] and [L])
    GradeIndex grade;           ///< selected grade (otherwise unchanged)
    uint32_t   baseTimeMs;      ///< calculated base time
    float      deltaEv;         ///< negative contrast range EV(S) - EV(L) (full contrast only)
    float      deltaZone;       ///< target distance Z(L) - Z(S) (full contrast only)
    uint8_t    fallNumber;      ///< 1..4 per specification; 0 = invalid
};

/// Snapshot for the LCD (no pointer into the data store).
struct MeasureView {
    bool        measureMode;                 ///< measure mode active
    bool        probeOk;                     ///< probe connected
    ProbeSlotId activeSlot;
    FStopStep   stepSize;                    ///< active step size (encoder 1 in measure mode)
    uint8_t     count[SLOT_COUNT];
    float       meanEv[SLOT_COUNT];
    float       targetZone[SLOT_COUNT];
};

static_assert(NUM_GRADES == 12, "Es muessen genau 12 Gradationsstufen existieren");

// ---------------------------------------------------------------------------
// Sensitometric calibration (step 6): raw data, NVS storage format, LCD snapshot
// ---------------------------------------------------------------------------
/// Number of paper profiles that can be stored persistently (NVS).
constexpr uint8_t MAX_PROFILES = 4;

/// Raw data of a calibration (blank field measurement + four read wedge steps 1..21).
struct CalibrationRawData {
    float    ev0Green;     ///< blank field EV, pure green
    float    ev0Blue;      ///< blank field EV, pure blue
    float    calTimeSec;   ///< calibration exposure time used, in s
    uint8_t  stepWhiteG;   ///< last step still distinguishable from paper white, green
    uint8_t  stepBlackG;   ///< first step with full paper black, green
    uint8_t  stepWhiteB;
    uint8_t  stepBlackB;
    bool     valid;        ///< raw data complete and plausible
};

/// Head reference: sum of AS7341 F3/F4 counts per second at PWM 255 and fixed polling cycle.
struct DoseReference {
    uint32_t greenCountsPerSecond;
    uint32_t blueCountsPerSecond;
    uint16_t formatVersion;
};

/// Global, versioned settings independent of paper profiles.
struct SystemSettings {
    uint16_t formatVersion;
    uint8_t focusBrightnessPercent;
    uint8_t metronomeEnabled; ///< 0 = off, 1 = on
};

static_assert(sizeof(SystemSettings) == 4, "SystemSettings-NVS-Layout muss stabil bleiben");

/// Persisted entry (raw data + profile synthesized from it). formatVersion identifies the NVS layout.
struct PaperProfileStorage {
    char                name[16];
    CalibrationRawData  rawCal;
    PaperProfile        profile;
    uint16_t            formatVersion = 0;
};

/// Steps of the calibration wizard.
enum CalStep : uint8_t {
    CAL_STEP_IDLE = 0,        ///< calibration mode inactive
    CAL_STEP_MENU,            ///< setup: calibration, profile, head reference, focus, metronome, info, exit
    CAL_STEP_PROFILE_SELECT,  ///< select active profile
    CAL_STEP_EMPTY_PROBE,     ///< blank field prompt: probe centered, stage empty, f/8
    CAL_STEP_EMPTY_MEASURING, ///< split measurement flash running
    CAL_STEP_EMPTY_RESULT,    ///< EV_0,G and EV_0,B; OK = continue, PROBE = repeat
    CAL_STEP_EXPOSE_GREEN,    ///< wedge on paper, START = expose green
    CAL_STEP_EXPOSE_BLUE,     ///< wedge on new paper, START = expose blue
    CAL_STEP_INPUT_GREEN,     ///< enter S_weiss_G and S_schwarz_G (1..21)
    CAL_STEP_INPUT_BLUE,      ///< enter S_weiss_B and S_schwarz_B (1..21)
    CAL_STEP_SUMMARY_SAVE,    ///< summary (R_G, R_B, speedRatio), OK = save
    CAL_STEP_FOCUS_SETTING,   ///< focus brightness in percent
    CAL_STEP_SYSTEM_INFO,     ///< I2C device status and firmware version
    CAL_STEP_DOSE_REF_GREEN,  ///< head reference green: prepare 1 s measurement
    CAL_STEP_DOSE_REF_GREEN_RUNNING,
    CAL_STEP_DOSE_REF_BLUE,   ///< head reference blue: prepare 1 s measurement
    CAL_STEP_DOSE_REF_BLUE_RUNNING,
    CAL_STEP_DOSE_REF_SAVE    ///< confirm and save head reference values
};

/// Wizard snapshot for the LCD (no pointer into the data store).
struct CalibrationView {
    CalStep  step;
    uint8_t  menuCursor;       ///< setup: 0..6; profile selection: 0..MAX_PROFILES
    uint8_t  activeProfile;    ///< active profile (0-based)
    uint8_t  targetProfile;    ///< target profile when saving (0-based)
    char     activeName[16];   ///< name of the active profile
    bool     profileUsed[MAX_PROFILES]; ///< slot contains a calibrated profile
    char     slotName[MAX_PROFILES][16];
    bool     probeOk;
    bool     savedEmptyValid;  ///< stored blank field values available for explicit adoption
    bool     sensorOk;         ///< AS7341 present (display only)
    bool     displayOk;        ///< LCD present on I2C bus 0
    uint8_t  focusBrightnessPercent;
    bool     metronomeEnabled;
    bool     doseReferenceValid;
    bool     doseReferenceMeasurementFailed;
    uint32_t doseReferenceGreen;
    uint32_t doseReferenceBlue;
    float    ev0Green;
    float    ev0Blue;
    uint32_t exposeTotalMs;
    uint32_t exposeRemainingMs;
    bool     exposeRunning;
    bool     exposeDone;       ///< exposure of this channel already completed
    uint8_t  stepWhite;        ///< currently edited channel
    uint8_t  stepBlack;
    bool     editBlack;        ///< cursor: false = white (Dmin), true = black (Dmax)
    float    spanEv;           ///< live range of the current channel
    float    rangeG;           ///< Summary
    float    rangeB;
    float    speedRatio;
    char     message[21];      ///< short notice (replaces row 3), empty = none
};

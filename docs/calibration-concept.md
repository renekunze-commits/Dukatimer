# Sensitometric Calibration Concept: Dukatimer

## 2-Channel Paper Characterization via a 21-Step Stouffer Step Wedge

**Project:** Dukatimer (monolithic multigrade & split-grade controller)  
**Document type:** Technical specification & darkroom procedure  
**Target hardware:** ESP32-S3, AS7341 (mixing chamber), TSL2591 (easel probe), $15 \times 15\text{ cm}$ WS2812B matrix  
**Status:** Binding basis for the firmware module `CalibrationManager`

---

## 1. Sensitometric Fundamentals

### 1.1 Why Global 2-Point Models Fail
A simplified approach based on a scalar brightness value without a negative ($EV_{\text{Ref}}$) and an average exposure time ($T_{\text{Ref}}$ for Zone V) fails in the printing darkroom for three physical reasons:

1. **Mathematical redundancy:** The product $T_{\text{Ref}} \cdot 2^{EV_{\text{Ref}}}$ merely describes a single scalar quantity of light (lux-seconds) for a single fixed grade. It provides no information whatsoever about the spectral behavior.
2. **The two-emulsion nature of multigrade paper:** Black-and-white multigrade papers consist of two separate layers:
   * A **green-sensitized emulsion** (soft, low contrast, large exposure range $R_G$).
   * A **blue-sensitive emulsion** (hard, steep contrast, small exposure range $R_B$).
   If the threshold sensitivities and contrast ranges of these two layers are not captured separately, every automatic grade change or split exposure leads to uncontrolled tonal shifts.
3. **Zone V as a false anchor:** Without a reflection densitometer, the human eye cannot reliably classify a middle gray density ($D \approx 0.70 \dots 0.75$) on a wet test strip. In contrast, the **highlight threshold (Zone VIII, $D_{\text{min}} + 0.04$)** is the most sensitive and visually most sharply distinguishable point of the photographic printing process: the boundary between pure paper white and the faintest tonal detail can be determined reliably by eye to within $0.25\text{ EV}$ (half a step).

### 1.2 The Sensitometric Minimum
Under narrow-band LED light sources (green $525\text{ nm}$, blue $465\text{ nm}$), every multigrade paper can be fully described by **exactly two orthogonal vectors**:
* The behavior under **pure green light** (grade 00, soft component).
* The behavior under **pure blue light** (grade 5.0, hard component).

All intermediate grades (grade 0.0 to 4.5) as well as synchronous simultaneous exposures are mathematical superpositions of these two boundary states.

---

## 2. Sensor Reference System & Decoupling

To keep the calibration independent of enlarger height, bellows extension and lens aperture, the system links two sensors:

```
[WS2812B Matrix]
       │
       ▼
 [AS7341 Sensor]      <-- Reference plane head / mixing chamber (Bus 1, 0x39)
       │                  Captures photons emitted by the matrix (F3 blue / F4 green)
   [Negative]
       │
   [Lens] (f/8)
       │
       ▼
 [TSL2591 Probe]      <-- Reference plane paper plane (Bus 0, 0x29)
                          Captures incident illuminance on the easel
```

1. **AS7341 (head):** Measures the raw spectral counts in the mixing chamber. During the calibration exposure it serves as a dose reference for drift compensation.
2. **TSL2591 (easel):** Measures the actual illuminance at the paper plane ($EV_{0,G}$ and $EV_{0,B}$) with an empty negative carrier.
3. **Result:** The system knows the absolute optical transfer ratio from the light head to the easel.

---

## 3. The 2-Strip Darkroom Workflow

Fully calibrating a new paper profile requires **two test strips** and **four read-off numeric values**.

```text
[1. Blank field meas.] ──> [2. Strip green] ──> [3. Strip blue] ──> [4. Evaluation]
  TSL2591 split flash       12-16 s at f/8        12-16 s at f/8      4 values via D-pad
```

### Step 1: Blank-Field Reference with the Probe ($10\text{ s}$)
* Negative carrier empty, lens set to working aperture (recommended: $f/8$), enlarger at a realistic working distance (e.g., magnification for $18 \times 24\text{ cm}$).
* Place the TSL2591 probe in the center of the easel.
* Trigger the measurement: the matrix fires the sequential split measurement flash ($150\text{ ms}$ green $\rightarrow$ $150\text{ ms}$ blue).
* The controller stores:
  $$EV_{0,G} = \log_2(\text{Lux}_G)$$
  $$EV_{0,B} = \log_2(\text{Lux}_B)$$

### Step 2: Exposing the Two Calibration Strips
Place two narrow strips of the target paper one after the other under the 21-step Stouffer step wedge (T2115):
* **Green strip:** Exposure with pure green ($G=255, B=0$) for the reference time $T_{\text{cal}} = 16.0\text{ s}$.
* **Blue strip:** Exposure with pure blue ($G=0, B=255$) for the same reference time $T_{\text{cal}} = 16.0\text{ s}$.

> **Why $T_{\text{cal}} = 16.0\text{ s}$ at $f/8$?**  
> The Stouffer T2115 step wedge has a step constant of $\Delta D = 0.15 \approx 0.5\text{ EV}$ per step (10 stops of dynamic range in total). At $16\text{ s}$ and aperture 8, the pictorially relevant range of typical papers (5 to 11 stops of exposure range) lands exactly in the usable middle section of the wedge (steps 3 to 17), without under- or overexposing the paper.

### Step 3: Wet Processing & Drying
* Develop to completion in fresh paper developer (e.g., Neutol, Dokumol, Multigrade) for the time specified by the manufacturer (typically 60 to 90 s for PE/RC, 120 to 180 s for fiber-based).
* Stop bath, fixer, wash.
* **Complete drying:** The thresholds must only be assessed after drying, because the *dry-down effect* (darkening while drying) shifts the highlight threshold by up to half a wedge step.

---

## 4. Sensitometric Evaluation (The 4 Key Figures)

On the dried positive strip, two step numbers ($1 \dots 21$) are determined for each of green and blue:

```text
Steps:   [01] [02] [03] [04] [05] ... [12] [13] [14] [15] [16] [17] ... [21]
Tone:    Black ────────────────► Dark gray ──► Light gray ─► First gray ─► Paper white
                                                 ▲           ▲
                                                 │           │
                                           S_black       S_white
                                           (D_max)        (D_min + 0.04)
```

1. **Highlight threshold ($S_{\text{white}}$):**  
   Counting downward from untouched paper white (step 21): the **first step number** that just barely stands out from the pure base white as a faint gray tone (Zone VIII, $D_{\text{min}} + 0.04$).
2. **Black threshold ($S_{\text{black}}$):**  
   Counting upward from deep black (step 1): the **last step number** that still shows the unbroken maximum black ($D_{\text{max}}$) before the field loses even a minimal amount of density (Zone I).

---

## 5. Mathematical Profile Derivation

From the four values ($S_{\text{white},G}, S_{\text{black},G}, S_{\text{white},B}, S_{\text{black},B}$), the ESP32 calculates the complete 12-grade paper table.

### 5.1 Contrast Ranges of the Boundary Grades
Since each wedge step attenuates by $0.5\text{ EV}$, the exposure range is:
$$R_G = (S_{\text{white},G} - S_{\text{black},G}) \times 0.5\text{ EV} \quad (\text{Grade 00})$$
$$R_B = (S_{\text{white},B} - S_{\text{black},B}) \times 0.5\text{ EV} \quad (\text{Grade 5.0})$$

*Typical practical values: $R_G \approx 4.5 \dots 5.5\text{ EV}$; $R_B \approx 2.0 \dots 2.5\text{ EV}$.*

### 5.2 Sensitivity Ratio (Speed Ratio)
If the emulsion is more sensitive to blue light than to green light, the blue light penetrates a higher step of the density wedge. The step offset of the highlights defines the relative sensitivity factor:
$$\Delta S = S_{\text{white},B} - S_{\text{white},G}$$
$$\text{SpeedRatio}_{B/G} = 2^{\Delta S \times 0.5\text{ EV}}$$

### 5.3 Absolute Dose Constants for Zone VIII
The minimum exposure dose required to reach the highlight threshold (Zone VIII) is calculated in absolute terms as:
$$\log_2(K_G) = \log_2(T_{\text{cal}}) + EV_{0,G} - 0.5 \cdot (S_{\text{white},G} - 1)$$
$$\log_2(K_B) = \log_2(T_{\text{cal}}) + EV_{0,B} - 0.5 \cdot (S_{\text{white},B} - 1)$$

### 5.4 Synthesis of the 12 Intermediate Grades
For each index $i \in \{0 \dots 11\}$ (grades $00 \dots 5.0$):

1. **PWM values ($PWM_G, PWM_B$):** Taken from the preconfigured linearization table.
2. **Contrast range ($rangeEv$):**  
   Linearly interpolated based on the optical mixing ratio:
   $$w_B(i) = \frac{PWM_B(i) \cdot \text{SpeedRatio}_{B/G}}{PWM_G(i) + PWM_B(i) \cdot \text{SpeedRatio}_{B/G}}$$
   $$\text{rangeEv}(i) = (1 - w_B(i)) \cdot R_G + w_B(i) \cdot R_B$$
3. **Sensitivity factor ($speedFactor$):**  
   Compensates for the change in effective light when the grade changes, so that the highlights (Zone VIII) stay fixed:
   $$\text{speedFactor}(i) = \frac{1}{(1 - w_B(i)) + w_B(i) \cdot \text{SpeedRatio}_{B/G}}$$

---

## 6. User Interface & Menu Workflow (2004 LCD)

The wizard guides the user step by step through the calibration procedure via the 5-way D-pad. The on-device LCD texts are in German; English glosses are given below each screen.

### Screen 1: Entering the Menu
Invoked from `STATE_IDLE` by holding **D-pad OK ($\ge 600\text{ ms}$)**:
```text
+--------------------+
|** SYSTEM SETUP **  |
|>1. Papier kalibr.  |
| 2. Profil waehlen  |
| 3. System-Info     |
+--------------------+
```
*Gloss: "Papier kalibr." = calibrate paper, "Profil waehlen" = select profile.*

### Screen 2: Blank-Field Measurement
```text
+--------------------+
|CAL: LEERFELD (f/8) |
|Buehne LEER, Sonde! |
|                    |
|FUSS/PROBE = Messen |
+--------------------+
```
*Gloss: "LEERFELD" = blank field, "Buehne LEER, Sonde!" = carrier EMPTY, place probe!, "FUSS/PROBE = Messen" = foot switch/probe = measure.*

*After triggering (split flash):*
```text
+--------------------+
|LEERFELD ERFASST:   |
|G: 8.35EV  B: 7.90EV|
|AS7341: OK          |
|OK = Weiter         |
+--------------------+
```
*Gloss: "LEERFELD ERFASST" = blank field captured, "Weiter" = continue.*

### Screen 3: Green Test Exposure
```text
+--------------------+
|CAL: STREIFEN GRUEN |
|Keil auflegen       |
|Dauer: 16.0s (G=255)|
|START = Belichten   |
+--------------------+
```
*Gloss: "STREIFEN GRUEN" = green strip, "Keil auflegen" = place step wedge, "Dauer" = duration, "Belichten" = expose.*

*The START key starts the sequence. When it finishes, a signal tone sounds to prompt a paper change.*

### Screen 4: Blue Test Exposure
```text
+--------------------+
|CAL: STREIFEN BLAU  |
|Keil auflegen       |
|Dauer: 16.0s (B=255)|
|START = Belichten   |
+--------------------+
```
*Gloss: "STREIFEN BLAU" = blue strip.*

### Screen 5: Input Green Strip (00)
```text
+--------------------+
|KEIL: GRUEN (00)    |
|>Weiss  (Dmin):  16 |  <- D-pad up/down switches the line
| Schwarz(Dmax):  06 |  <- Encoder 1 changes the step (1..21)
|Span: 5.0 EV   OK-> |  <- Live calculation of R_G
+--------------------+
```
*Gloss: "KEIL" = step wedge, "Weiss" = white, "Schwarz" = black.*

### Screen 6: Input Blue Strip (5.0)
```text
+--------------------+
|KEIL: BLAU (5.0)    |
|>Weiss  (Dmin):  13 |
| Schwarz(Dmax):  08 |
|Span: 2.5 EV   OK-> |  <- Live calculation of R_B
+--------------------+
```

### Screen 7: Confirmation & NVS Storage
```text
+--------------------+
|PROFIL BERECHNET:   |
|R: 5.0..2.5EV Sp:1.4|
|In Profil 1 sichern?|
|OK = NVS Speichern  |
+--------------------+
```
*Gloss: "PROFIL BERECHNET" = profile calculated, "In Profil 1 sichern?" = save to profile 1?, "NVS Speichern" = save to NVS.*

*D-pad OK writes the calculated `PaperProfile` via `Preferences` to the internal flash file system.*

---

## 7. Data Structure for NVS Storage

To keep storage lean and free of fragmentation, one compact structure is serialized per paper profile:

```cpp
struct CalibrationRawData {
    float    ev0Green;      // Blank-field measurement green
    float    ev0Blue;       // Blank-field measurement blue
    float    calTimeSec;    // Reference time (e.g., 16.0)
    uint8_t  stepWhiteG;    // Step 1..21
    uint8_t  stepBlackG;    // Step 1..21
    uint8_t  stepWhiteB;    // Step 1..21
    uint8_t  stepBlackB;    // Step 1..21
    uint8_t  reserved;
};

struct PaperProfileStorage {
    char                name[16];
    CalibrationRawData  rawCal;
    PaperProfile        derived; // Complete 12-grade table
};
```

With this structure, the original measurement readings are preserved: if the mathematical mixing model is refined later, the table values can be re-synthesized at any time without having to expose new test strips.

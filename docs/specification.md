# Technical Specification: Dukatimer (Consolidated Version 2.4)

Status: Draft / under active development

> **Status: Work in progress**  
> This project is still under active development. Specifications, firmware modules, test suites and hardware revisions (`dukaref`) may change and are not yet approved as a final release.

## Monolithic Multigrade & Split-Grade Controller for the Large-Format Darkroom

**Project:** Dukatimer (Open Source Hardware & Firmware)

**Target hardware:** 1× ESP32-S3 on a Liesegang Rajah 5 ($15 \times 15\text{ cm}$ LED head, 256× WS2812B)

**PCB basis:** 100 % pin compatibility with the v0.5 hardware layout (legacy board)

**Power supply:** Regulated switching power supply $5\text{ V} / 20\text{ A}$ ($100\text{ W}$)

**Document version:** 2.4 (Updated: event-based AS7341 dose integration \[$50\text{ ms}$\], large-format drift compensation & consolidated v0.5 pin mapping)

**Status:** Draft (reference design under active development)

## 1. System Overview & Guiding Philosophy

The Dukatimer is a low-level, photochemically precise controller for black-and-white enlargers in medium and large format ($6 \times 6\text{ cm}$ to $4 \times 5\text{ inches}$). The system combines the workflows of two established industry standards in a single, self-contained desktop unit:

* **Heiland Splitgrade:** Densitometric two-point and multi-point measurement for automatic determination of the base exposure time and paper contrast.

* **RH Designs Analyzer Pro:** Logarithmic f-stop timing ($T = T_0 \cdot 2^{\Delta f}$) in practical increments ($1/3$, $1/6$, $1/12\text{ EV}$) and transparent tone placement via an interactive 20-character zone scale.

### 1.1 Guiding Principles of Architecture & Operation (Anti-Overengineering)

1. **Full reuse of the v0.5 PCB layout:** No cut traces, no add-on boards. All functions (including the 5-way D-pad and the probe button) use the existing terminals and connectors of the v0.5 board.

2. **No mode traps on the rotary encoders:** The two rotary encoders are used exclusively for continuous parameters (Encoder 1: time / f-stop; Encoder 2: grade).

3. **The 5-way D-pad as discrete command center:** Confirm, profile switching, multi-point averaging, setup and the standalone Stouffer calibration are all handled via the buttons of the former Encoders 3 and 4.

4. **Monolithic single-core/dual-core guideline:** A single ESP32-S3 controls the entire system deterministically, without multi-MCU bus wars, IPC protocols or external auxiliary controllers.

5. **Deterministic simultaneous exposure:** The green and blue channels run at the same time with fixed PWM values from paper tables. The light spectrum remains constant over the entire exposure duration; neutral dodging is possible without restriction.

6. **Closed loop without false precision (Closed-Loop Path B):** The AS7341 operates as an event-based dose accumulator with a native integration time of $50\text{ ms}$. It reliably compensates thermal drift during long exposures (up to $50\text{ s}$ in large format).

## 2. Hardware Architecture & Components

```
                         +-----------------------------------+
                         |       ESP32-S3 DevKitC (v0.5 PCB) |
                         +----+------------+------------+----+
                              |            |            |
         I2C bus 1 (head/mix) |            | NeoPixel   |     I2C bus 0 (front/external)
       400 kHz fast mode      |            | GPIO 38    |     100 kHz standard mode
       GPIO 17 (SDA), 18 (SCL)|            |            |     GPIO 8 (SDA), 9 (SCL)
           +------------------+            |            +-------------------+
           |                               |                                |
+----------v---------+           +---------v--------+           +-----------v--------+
| AS7341-V1 module   |           | 15x15 matrix     |           | Surenoo 2004A1 LCD |
| Mixing-chamber lid |           | 256x WS2812B     |           | (I2C backpack 0x27)|
| (failsafe monitor &|           | Alu heatsink     |           +-----------+--------+
| dose integrator)   |           +------------------+                       |
+--------------------+                                          +-----------v--------+
                                                                | RJ45 front jack    |
                                                                | -> TSL2591 probe   |
                                                                +--------------------+

```

### 2.1 Component Specification

| Assembly | Model / Specification | Rationale & Sizing | 
| ----- | ----- | ----- | 
| **Microcontroller** | ESP32-S3-WROOM-1 | Integrated hardware pulse counters (`PCNT`) for jitter-free encoder capture. Two separate hardware I2C controllers. | 
| **Chamber sensor** | ams-OSRAM AS7341-V1 (or TSL2561) | On I2C bus 1 (address `0x39`). Separates blue ($480\text{ nm}$, F3) and green ($515\text{ nm}$, F4) without crosstalk. Desolder the white SMD LED before installation. | 
| **Easel probe** | Adafruit TSL2591 breakout in a measuring probe | On I2C bus 0 (address `0x29`). Dynamic range of $600{,}000{,}000:1$ for dense shadow areas. Connected via a shielded RJ45 front jack. | 
| **Light source** | $15 \times 15\text{ cm}$ WS2812B matrix (256 LEDs) | On pin 38. Signal level shifting from $3.3\text{ V} \rightarrow 5.0\text{ V}$ via 74HCT125. Mounted full-surface on a $3\text{-mm}$ aluminium plate. | 
| **Display** | Surenoo 2004A1-VAR-IIC (20×4 characters) | On I2C bus 0 (address `0x27`). VA black negative with **red LED backlight**. Deep-black mask prevents stray light in the darkroom. | 
| **Rotary controls** | 2× incremental rotary encoders (PEC11R) | Encoder 1 (time / f-stop) on pins 5, 4, 42. Encoder 2 (grade) on pins 6, 7, 41. | 
| **Directional control** | 1× 5-way button cap (B3F-4055) | Placed on the pins of the former Encoders 3 & 4 (pins 15, 16, 39, 40, 47). | 
| **Toggle switches** | Mechanical switches (front/lid) | Focus light (pin 14), safelight override (pin 21), room light (pin 13). | 
| **Relay / safelight** | Solid-state relay (active-low) | Pin 12 switches the darkroom red light / room light. | 
| **Piezo buzzer** | PWM buzzer | Pin 45 (acoustic signal / metronome). | 

### 2.2 Power Budget & Ergonomic Dimming

* **Power supply sizing:** The design calls for a regulated $5\text{ V} / 20\text{ A}$ switching power supply ($100\text{ W}$). The matrix's theoretical maximum at full white is $256 \times 60\text{ mA} = 15.36\text{ A}$. The supply rating alone does not rule out brownouts.

* **Ergonomic focus dimming (purely a visual comfort feature):**

  * White light in the `FOCUS` state is throttled in software by default to approx. $40\text{ to }50\,\%$ **PWM** (freely adjustable in the setup menu via the D-pad).

  * **Rationale:** This serves **purely to protect the eyes and prevent glare**: undimmed LED light ($15.4\text{ A}$) is extremely dazzling on the easel and lastingly destroys the operator's dark adaptation. At $40\,\%$ dimming, the grain in the focus finder (e.g. Peak or Paterson) remains pin-sharp and glare-free.

* **Exposure current:** Since red always stays at $0$ during simultaneous exposure and green and blue are driven complementarily, the current during exposure stays at only $4\text{ to }8\text{ A}$. The 20 A power supply thus runs in its optimal partial-load range with minimal ripple.

* **Wire cross-sections & power feed:** For currents up to $15\text{ A}$, supply leads with a cross-section of at least $1.5\text{ to }2.5\text{ mm}^2$ must be provided. The matrix is fed directly with $5\text{ V}$ and GND at at least two corners.

## 3. I2C Bus Topology & Binding GPIO Table (v0.5 Legacy Board)

The ESP32-S3 uses both hardware I2C controllers independently of each other. The mapping corresponds exactly to the existing printed circuit board of the v0.5 layout.

### 3.1 Bus Allocation

* **I2C bus 0 (front & external):** `GPIO 8` (SDA), `GPIO 9` (SCL) $\rightarrow$ Surenoo 2004 VA LCD (`0x27`) and RJ45 front jack for the TSL2591 (`0x29`) ($100\text{ kHz}$).

* **I2C bus 1 (internal / mixing chamber):** `GPIO 17` (SDA), `GPIO 18` (SCL) $\rightarrow$ AS7341 or TSL2561 chamber sensor (`0x39`) ($400\text{ kHz}$).

### 3.2 Complete GPIO Assignment Table

| GPIO | Hardware resource (v0.5) | Function in the streamlined Dukatimer | Electrical level / mode | 
| ----- | ----- | ----- | ----- | 
| **GPIO 1** | NEXTION_RX | *Free / reserve (UART0)* | Serial monitor / debug | 
| **GPIO 2** | NEXTION_TX | *Free / reserve (UART0)* | Serial monitor / debug | 
| **GPIO 3** | PIN_ENC_MODE_SW | **Probe button** (RJ45 pin 6) | Input, `INPUT_PULLUP` to GND | 
| **GPIO 4** | PIN_ENC_SOFT_B | **Encoder 1 phase B** (time / f-stop) | Input, `PCNT_UNIT_0_CH1` | 
| **GPIO 5** | PIN_ENC_SOFT_A | **Encoder 1 phase A** (time / f-stop) | Input, `PCNT_UNIT_0_CH0` | 
| **GPIO 6** | PIN_ENC_HARD_A | **Encoder 2 phase A** (grade) | Input, `PCNT_UNIT_1_CH0` | 
| **GPIO 7** | PIN_ENC_HARD_B | **Encoder 2 phase B** (grade) | Input, `PCNT_UNIT_1_CH1` | 
| **GPIO 8** | I2C_SDA | **I2C bus 0 SDA** (display & probe) | 3.3 V (pull-up 4.7 kΩ) | 
| **GPIO 9** | I2C_SCL | **I2C bus 0 SCL** (display & probe) | 3.3 V (pull-up 4.7 kΩ) | 
| **GPIO 10** | PIN_ONEWIRE | *Free / reserve* | Internal pull-up | 
| **GPIO 11** | PIN_BTN_START | **Start button / footswitch** (rear) | Input, `INPUT_PULLUP` to GND | 
| **GPIO 12** | PIN_RELAY_ROOMLIGHT | **Safelight / room light relay** | Output (active-low) | 
| **GPIO 13** | PIN_BTN_ROOM | **Room light toggle switch** | Input, switch to GND | 
| **GPIO 14** | PIN_BTN_WHITE | **Focus toggle switch** (ergonomic dimming active) | Input, switch to GND | 
| **GPIO 15** | PIN_ENC_GRADE_A | **D-pad up** (navigation / value +) | Input, `INPUT_PULLUP` to GND | 
| **GPIO 16** | PIN_ENC_GRADE_B | **D-pad down** (navigation / value - / del) | Input, `INPUT_PULLUP` to GND | 
| **GPIO 17** | PIN_I2C1_SDA | **I2C bus 1 SDA** (AS7341 chamber sensor) | 3.3 V (pull-up 4.7 kΩ) | 
| **GPIO 18** | PIN_I2C1_SCL | **I2C bus 1 SCL** (AS7341 chamber sensor) | 3.3 V (pull-up 4.7 kΩ) | 
| **GPIO 21** | PIN_BTN_RED | **Safelight override toggle switch** | Input, switch to GND | 
| **GPIO 38** | PIN_NEOPIXEL | **WS2812 data line** (to 74HCT125) | Output (3.3 V $\rightarrow$ 5.0 V shifter) | 
| **GPIO 39** | PIN_ENC_GRADE_SW | **D-pad center (OK)** (averaging / apply) | Input, `INPUT_PULLUP` to GND | 
| **GPIO 40** | PIN_ENC_MODE_A | **D-pad left** (cursor left / previous point) | Input, `INPUT_PULLUP` to GND | 
| **GPIO 41** | PIN_ENC_HARD_SW | **Encoder 2 push** (reset / default value) | Input, `INPUT_PULLUP` to GND | 
| **GPIO 42** | PIN_ENC_SOFT_SW | **Encoder 1 push** ($1/3 \leftrightarrow 1/12\text{ EV}$) | Input, `INPUT_PULLUP` to GND | 
| **GPIO 45** | PIN_BUZZER | **Piezo buzzer** (signal / metronome) | Output (LEDC PWM) | 
| **GPIO 46** | PIN_TSL2561_INT | **AS7341 interrupt** (`INT` pin) | Input, hardware data-ready | 
| **GPIO 47** | PIN_ENC_MODE_B | **D-pad right** (cursor right / next point) | Input, `INPUT_PULLUP` to GND | 

## 4. Opto-Physical Measurement, Exposure & Calibration Logic

### 4.1 Densitometric Measurement & Multi-Point Averaging

In addition to the classic two-point measurement, the system supports precise **multi-point averaging** in order to reliably average out grain offsets or inhomogeneous areas (e.g. cheeks in a portrait):

1. Place the probe on the measuring spot $\rightarrow$ press the probe button (pin 3) $\rightarrow$ reading `M1` is stored.

2. Measure further points $\rightarrow$ `M2`, `M3` etc. are stored (up to 5 points each for highlights and shadows).

3. **D-pad left/right (pins 40/47):** Step through the individual readings on the display. Outliers can be discarded with **D-pad down (pin 16, delete)**.

4. **D-pad center (pin 39, OK):** Immediately calculates the geometric mean:
   

   $$
   \overline{\text{Lux}} = \left( \prod_{i=1}^{n} \text{Lux}_i \right)^{\frac{1}{n}} \quad \Longleftrightarrow \quad \overline{\text{EV}} = \frac{1}{n} \sum_{i=1}^{n} \log_2(\text{Lux}_i)
   $$

5. Density range:
   

   $$
   \Delta \text{EV} = \overline{\text{EV}}_{\text{Highlight}} - \overline{\text{EV}}_{\text{Shadow}}
   $$

6. Automatic selection of the grade whose `rangeEv` is closest to $\Delta \text{EV}$.

7. Base exposure time:
   

   $$
   T_{\text{Base}} = \frac{\text{SpeedConstant}}{\overline{\text{Lux}}_{\text{Highlight}}} \times \text{speedFactor}(\text{Grade}) \times \text{ScaleFactor}_{\text{Matrix}}
   $$

### 4.2 F-Stop Timing & Zone Scale

Times are calculated strictly logarithmically in stops:

$$
T = T_{\text{Base}} \times 2^{\Delta f} \quad \text{with } \Delta f \in \left\{ \pm \frac{1}{12}, \pm \frac{1}{6}, \pm \frac{1}{3} \right\}
$$

**Visualization on the 2004 display:**

```
+--------------------+
|ILFORD MG IV RC     |  <- Line 1: active paper profile
|[I·II·III·IV·V·VI··]|  <- Line 2: 20-character zone scale
|      [S]     [L]   |  <- Line 3: shadow / highlight markers
|G:2.5   14.2s 0.0EV |  <- Line 4: grade | time | f-stop offset
+--------------------+

```

* **Encoder 1 (time, pins 5/4):** Shifts $[S]$ and $[L]$ synchronously to the left/right.

* **Encoder 1 click (pin 42):** Toggles the step size ($1/3 \leftrightarrow 1/12\text{ EV}$).

* **Encoder 2 (grade, pins 6/7):** Expands or compresses the distance between $[S]$ and $[L]$.

* **D-pad up/down (pins 15/16):** Switches the stored paper profile on the main screen.

### 4.3 Paper Model with 12 Steps

```
struct GradeStep {
    uint8_t pwmGreen;    // 0 .. 255
    uint8_t pwmBlue;     // 0 .. 255
    float   rangeEv;     // Density range in EV (ISO R)
    float   speedFactor; // Speed compensation
};

struct PaperProfile {
    char name[16];
    GradeStep grades[12]; // Indices 0 (00) to 11 (5.0)
};

```

**Default value-pair table (guide values for synchronous simultaneous exposure):**

| Index | Grade | PWM green | PWM blue | Characteristic | 
| ----- | ----- | ----- | ----- | ----- | 
| **0** | **00** | 255 | 0 | Softest grade (pure green, $525\text{ nm}$) | 
| **1** | **0.0** | 255 | 35 | Very soft | 
| **2** | **0.5** | 255 | 65 |  | 
| **3** | **1.0** | 255 | 100 | Soft | 
| **4** | **1.5** | 230 | 140 |  | 
| **5** | **2.0** | 200 | 180 | **Normal / standard** | 
| **6** | **2.5** | 160 | 215 | Slightly harder | 
| **7** | **3.0** | 120 | 240 | Noticeably hard | 
| **8** | **3.5** | 80 | 255 |  | 
| **9** | **4.0** | 45 | 255 | Very hard | 
| **10** | **4.5** | 20 | 255 | Extremely hard | 
| **11** | **5.0** | 0 | 255 | Hardest grade (pure blue, $465\text{ nm}$) | 

### 4.4 Synchronous Simultaneous Exposure & Event-Based Dose Integration (Path B)

Instead of imprecise 10 ms polling, the system works with **event-based dose accumulation** ("photon accumulator"):

#### 1. The physical necessity in large format (50 s exposure):

* With dense $4 \times 5\text{ negatives}$ and a working aperture of $f/16$, exposure times are frequently between $30\text{ and }60\text{ seconds}$.

* The 256 LEDs on the aluminium plate heat up continuously over this period. The thermal efficiency loss (*thermal droop*) reduces the actual light output by $8\text{ to }12\,\%$.

* A light loss of $10\,\%$ corresponds to a photochemical deviation of $\Delta\text{EV} \approx -0.15\text{ EV}$ – almost a sixth of a stop and twice the darkroom visibility threshold ($\pm 1/12\text{ EV}$).

* In addition, the blue and green chips drift asymmetrically with temperature. Pure time control leads to incorrect exposure in the highlights on long prints.

#### 2. The control sequence (photon accumulator):

* The AS7341 is configured in hardware to a fixed integration time of $T_{\text{int}} = 50\text{ ms}$ (`ATIME`, `ASTEP`).

* At the start of the exposure, the controller calculates the photochemical target dose:
  

  $$
  \text{Dose}_{\text{Target}} = T_{\text{Target}} \times \left( c_{\text{Blue}} \cdot \text{PWM}_{\text{Blue}} + c_{\text{Green}} \cdot \text{PWM}_{\text{Green}} \right)
  $$

* **Event-driven:** The ESP32 only queries the AS7341 when the hardware interrupt line (`GPIO 46`) falls or the `AVALID` status bit signals that a full 50 ms cycle has completed.

* Every $50\text{ ms}$, the spectral counts are added up:
  

  $$
  \text{Dose}_{\text{Actual}} += \left( c_{\text{Blue}} \cdot \text{Counts}_{\text{F3}} + c_{\text{Green}} \cdot \text{Counts}_{\text{F4}} \right)
  $$

* Once $\text{Dose}_{\text{Actual}} \ge \text{Dose}_{\text{Target}}$, the controller switches off both color channels simultaneously.

* **Safety watchdog:** If the exposure runs more than $30\,\%$ beyond the calculated target time (e.g. defective sensor, broken cable or blinded mixing chamber), an emergency-stop interrupt (`STATE_FAULT`) is triggered.

### 4.5 Standalone Paper Calibration via a 21-Step Stouffer Step Wedge (No PC)

Each wedge step corresponds to $\Delta D = 0.15 \approx 0.5\text{ EV}$. Three test strips (grade 00, grade 2.0, grade 5.0) are exposed at a fixed reference time and dried (quick drying with a hair dryer in 1–2 minutes).

**The calibration assistant in the D-pad menu:**

1. Open the "Kalibrierung" (calibration) menu via the D-pad.

2. The display shows: `Grad 2.0 | S-Weiss: 14` (grade 2.0 | white step: 14).

3. **D-pad up/down (pins 15/16):** Increment/decrement the step number read from the dried step wedge ($1 \dots 21$).

4. **D-pad right (pin 47):** Switch to `S-Schwarz: 07` (black step: 07).

5. **D-pad up/down:** Set the black step.

6. **D-pad center (pin 39, OK):** The controller calculates:
   

   $$
   \text{rangeEv} = (S_{\text{white}} - S_{\text{black}}) \times 0.5\text{ EV}
   $$

   $$
   \text{speedFactor} = 2^{(S_{\text{white, Ref}} - S_{\text{white}}) \times 0.5}
   $$

7. The remaining intermediate grades are linearly interpolated and permanently stored in the internal flash (NVS) via `Preferences.putBytes()`.

## 5. Firmware Architecture & State Machine

The software runs deterministically as a lean monolith. Multithreading splits across CPU cores and RTOS task wars are deliberately avoided.

```
                  +-----------------------------------+
                  |            BOOT / INIT            |
                  | Hardware check, I2C scan, NVS load|
                  +-----------------+-----------------+
                                    |
                                    v
     +----------------------> [ STATE_IDLE ] <----------------------+
     |                        - Safelight ON (Pin 12)               |
     |                        - Encoders (Pins 4,5,6,7) active      |
     |                        - D-pad (Pins 15,16,39,40,47) active  |
     |                        - Probe ready (Pin 3)                 |
     |                        - 2004 display zone scale             |
     |                        +----------+----------+               |
     |                                   |                          |
Focus Switch ON (Pin 14)       Start Key / Footswitch (Pin 11)   Focus Switch OFF
     |                                   |                          |
     v                                   v                          |
[ STATE_FOCUS ]                 [ STATE_EXPOSE ]                    |
- Safelight OFF                 - Safelight OFF                     |
- Matrix WHITE (dimmed)         - Simultaneous start green + blue   |
- Status: "FOKUS AKTIV"         - AS7341 50ms dose integrator       |
                                - Audible metronome on (Pin 45)     |
                                +--------+------------+             |
                                         |            |             |
                        Dose reached     |            | Abort /     |
                                         |            | Watchdog    |
                                         v            v             |
                                 [ STATE_BURN_WAIT ] [ STATE_FAULT ]|
                                 - Safelight ON      - Light E-STOP |
                                 - Prompt: "BURN?"   - Error display|
                                 - Timeout -> IDLE   - Reset button |
                                         |                          |
                           Burn Trigger  v                          |
                                [ STATE_BURN ]                      |
                                - Relative f-stop /                 |
                                  Grade 00 / Grade 5                |
                                         +--------------------------+

```

The on-device focus status string "FOKUS AKTIV" means "focus active".

## 6. Mechanical Design & Enclosure Construction

The chassis is the desktop enclosure with its detent bracket folded back by $180^\circ$ (stable console configuration with a $15\text{–}20^\circ$ tilt towards the operator).

### 6.1 Control Surface Layout

* **Top side (**$180 \times 165\text{ mm}$**, tilted main control surface):**

  * *Top center:* 2004 VA red display (viewing window $76 \times 26\text{ mm}$).

  * *Top right:* 2× toggle switches for focus (pin 14) and safelight override (pin 21).

  * *Middle left:* Encoder 1 (time / f-stop, pins 5/4/42) with a $30\text{-mm}$ aluminium knob.

  * *Middle right:* Encoder 2 (grade, pins 6/7/41) with a $30\text{-mm}$ aluminium knob.

  * *Bottom center:* 5-way D-pad (pins 15/16/39/40/47) for navigation, multi-point averaging and setup.

* **Front side (sloping steeply downwards):**

  * 1× RJ45 jack (shielded I2C line to the TSL2591 probe on pins 8/9 plus the probe button on pin 3). Routes the flexible cable ergonomically towards the front.

* **Rear side (vertical):**

  * High-current $5\text{V}$ power input for the $20\text{A}$ power supply (XT60 jack or screw terminal).

  * GX16 4-pin flange socket (feed line to the matrix from pin 38).

  * 6.3 mm jack socket for the footswitch (on pin 11).

  * IEC power socket (switched via the safelight relay, pin 12).

### 6.2 CNC Machining of the Upper Enclosure Shell

* **Clamping method:** Mill a precisely fitting wooden support block (MDF) that fills the inner volume of the upper shell without play.

* **Fixing:** The half-shell is fixed to the block with double-sided tape (tape-and-CA-glue method) to eliminate vibrations of thin-walled webs.

* **Display cut-out:** Only the visible glass area ($76 \times 26\text{ mm}$) is milled, with a $1\text{-mm}$ chamfer; the display is screwed on from behind.

## 7. Streamlining Matrix (Explicit Non-Goals)

| Function / component | Status | Rationale | 
| ----- | ----- | ----- | 
| **SD card reader** | **Dropped** | Unnecessary GPIOs, media break to the office; NVS stores 6 numbers self-contained at the enlarger. | 
| **Environmental sensors** | **Dropped** | BMP280/AHT20/DS18B20 omitted; room climate at the head has no measurable influence on the print. | 
| **Wireless transmission** | **Dropped** | No ESP-NOW/Bluetooth; a shielded RJ45 cable rules out packet loss in the darkroom. | 
| **Touch GUI / LVGL** | **Dropped** | No graphics framebuffer; the 2004 VA display offers perfect blind operation and stray-light protection. | 
| **Dual-MCU concepts** | **Dropped** | Teensy 4.1 and RP2040 omitted; 1× ESP32-S3 controls the system as a monolith. | 

## 8. Milestone Plan for Completion

1. **Milestone 1 (mechanics & enclosure):**

   * Mill the top of the enclosure using the support-block method.

   * Desolder the white SMD LED on the AS7341-V1 module.

   * Mount the display, encoders, D-pad, jacks and v0.5 PCB.

2. **Milestone 2 (firmware base & hardware drivers):**

   * Set up a new PlatformIO project (`Dukatimer-Core`) with the v0.5 pin mapping.

   * Drivers for hardware PCNT (Encoders 1 & 2), D-pad debouncing and switches.

   * I2C drivers for the AS7341 ($50\text{ ms}$ data-ready) and the 2004 LCD.

3. **Milestone 3 (exposure engine & workflows):**

   * Synchronous simultaneous exposure on pin 38 with the 12-step table.

   * Event-based AS7341 dose integration (Path B) with a $30\,\%$ safety watchdog.

   * Multi-point averaging, f-stop arithmetic and zone scale rendering.

   * Standalone Stouffer calibration assistant in the D-pad menu.

4. **Milestone 4 (darkroom validation):**

   * Expose the 3 Stouffer step wedges (grade 00, 2.0, 5.0) on standard paper.

   * Standalone calibration directly on the device via the D-pad.

   * First 50-second large-format print on the Liesegang Rajah 5 to validate drift compensation.

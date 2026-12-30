# Technical Specification: Dukatimer (Consolidated Version 2.4)

Status: Draft / under active development

> **Status: Work in progress**  
> This project is still under active development. Specifications, firmware modules, test suites and hardware revisions (`dukaref`) may change and are not yet approved as a final release.

## Monolithic Multigrade & Split-Grade Controller for the Large-Format Darkroom

**Project:** Dukatimer (Open Source Hardware & Firmware)

**Target hardware:** 1× ESP32-S3 on a Liesegang Rajah 5 ($15 \times 15\text{ cm}$ LED head, 256× WS2812B)

**PCB:** Controller board in [`hardware/kicad/dukaref`](../hardware/kicad/dukaref.kicad_pro)

**Power supply:** Regulated switching power supply $5\text{ V} / 20\text{ A}$ ($100\text{ W}$)

**Document version:** 2.4 (Updated: AS7341 dose integration \[$50\text{ ms}$\], large-format drift compensation & consolidated pin mapping)

**Status:** Draft (reference design under active development)

## 1. System Overview & Guiding Philosophy

The Dukatimer is a low-level, photochemically precise controller for black-and-white enlargers in medium and large format ($6 \times 6\text{ cm}$ to $4 \times 5\text{ inches}$). The system combines the workflows of two established industry standards in a single, self-contained desktop unit:

* **Heiland Splitgrade:** Densitometric two-point and multi-point measurement for automatic determination of the base exposure time and paper contrast.

* **RH Designs Analyzer Pro:** Logarithmic f-stop timing ($T = T_0 \cdot 2^{\Delta f}$) in practical increments ($1/3$, $1/6$, $1/12\text{ EV}$) and transparent tone placement via an interactive 20-character zone scale.

### 1.1 Guiding Principles of Architecture & Operation (Anti-Overengineering)

1. **A single controller PCB:** No cut traces, no add-on boards. All functions (including the front keypad and the probe button) use the terminals and connectors of the controller PCB.

2. **No mode traps on the rotary encoders:** The two rotary encoders are used exclusively for continuous parameters (Encoder 1: time / f-stop; Encoder 2: grade).

3. **The front keypad (D-pad + dedicated keys) as discrete command center:** Confirm, profile switching, multi-point averaging, setup and the standalone Stouffer calibration are all handled via the D-pad buttons.

4. **Monolithic single-core/dual-core guideline:** A single ESP32-S3 controls the entire system deterministically, without multi-MCU bus wars, IPC protocols or external auxiliary controllers.

5. **Deterministic simultaneous exposure:** The green and blue channels run at the same time with fixed PWM values from paper tables. The light spectrum remains constant over the entire exposure duration; neutral dodging is possible without restriction.

6. **Closed loop without false precision (Closed-Loop Path B):** The AS7341 operates as a dose accumulator with a native integration time of $50\text{ ms}$. It reliably compensates thermal drift during long exposures (up to $50\text{ s}$ in large format).

## 2. Hardware Architecture & Components

```
                         +-----------------------------------+
                         | ESP32-S3 DevKitC (controller PCB) |
                         +----+------------+------------+----+
                              |            |            |
         I2C bus 1 (head/mix) |            | NeoPixel   |     I2C bus 0 (front/external)
       400 kHz fast mode      |            | GPIO 47    |     100 kHz standard mode
       GPIO 17 (SDA), 18 (SCL)|            |            |     GPIO 15 (SDA), 16 (SCL)
           +------------------+            |            +-------------------+
           |                               |                                |
+----------v---------+           +---------v--------+           +-----------v--------+
| AS7341-V1 module   |           | 15x15 matrix     |           | Surenoo 2004A1 LCD |
| Mixing-chamber lid |           | 256x WS2812B     |           | (I2C backpack 0x27)|
| (failsafe monitor &|           | Alu heatsink     |           +-----------+--------+
| dose integrator)   |           +------------------+                       |
+--------------------+                                          +-----------v--------+
                                                                | GX12 front jack    |
                                                                | -> TSL2591 probe   |
                                                                +--------------------+

```

### 2.1 Component Specification

| Assembly | Model / Specification | Rationale & Sizing | 
| ----- | ----- | ----- | 
| **Microcontroller** | ESP32-S3 DevKitC-1 (N16R8) | Two separate hardware I2C controllers. Encoders are read via GPIO change interrupts (no PCNT). | 
| **Chamber sensor** | ams-OSRAM AS7341-V1 | On I2C bus 1 (address `0x39`), polled (no interrupt pin). Separates blue ($480\text{ nm}$, F3) and green ($515\text{ nm}$, F4) without crosstalk. Desolder the white SMD LED before installation. | 
| **Easel probe** | Adafruit TSL2591 breakout in a measuring probe | On I2C bus 0 (address `0x29`). Dynamic range of $600{,}000{,}000:1$ for dense shadow areas. Connected via a GX12 front jack, which also carries the probe button. | 
| **Light source** | $15 \times 15\text{ cm}$ WS2812B matrix (256 LEDs) | On GPIO 47. Signal level shifting from $3.3\text{ V} \rightarrow 5.0\text{ V}$ via 74AHCT125. Mounted full-surface on a $3\text{-mm}$ aluminium plate. | 
| **Display** | Surenoo 2004A1-VAR-IIC (20×4 characters) | On I2C bus 0 (address `0x27`). VA black negative with **red LED backlight**. Deep-black mask prevents stray light in the darkroom. | 
| **Rotary controls** | 2× incremental rotary encoders | Encoder 1 (time / f-stop) on GPIO 4/5, encoder 2 (grade) on GPIO 6/7. Encoder push buttons are not connected. | 
| **Front keypad** | 3×3 push-button keypad + separate start button | Up/down/left/right/OK plus dedicated F-stop, Clear, Back and Zero-EV keys; start on GPIO 48 (see table below). | 
| **Toggle switches** | Mechanical switches (head / room) | Head switch: focus white (GPIO 9) / electronic red (GPIO 10). Room switch: white room light (GPIO 12) / red safelight (GPIO 11). | 
| **Relay / safelight** | Solid-state relay (active-low) | GPIO 14 switches the darkroom red safelight. | 
| **Piezo buzzer** | PWM buzzer | GPIO 21 (acoustic signal / metronome). | 
| **External inputs** | Foot switch (J3), probe button (GX12) | GPIO 13 and GPIO 8. | 

### 2.2 Power Budget & Ergonomic Dimming

* **Power supply sizing:** The design calls for a regulated $5\text{ V} / 20\text{ A}$ switching power supply ($100\text{ W}$). The matrix's theoretical maximum at full white is $256 \times 60\text{ mA} = 15.36\text{ A}$. The supply rating alone does not rule out brownouts.

* **Ergonomic focus dimming (purely a visual comfort feature):**

  * White light in the `FOCUS` state is throttled in software by default to $40\,\%$ **PWM** (adjustable from $20$ to $80\,\%$ in the setup menu).

  * **Rationale:** This serves **purely to protect the eyes and prevent glare**: undimmed LED light ($15.4\text{ A}$) is extremely dazzling on the easel and lastingly destroys the operator's dark adaptation. At $40\,\%$ dimming, the grain in the focus finder (e.g. Peak or Paterson) remains pin-sharp and glare-free.

* **Exposure current:** Since red always stays at $0$ during simultaneous exposure and green and blue are driven complementarily, the current during exposure stays at only $4\text{ to }8\text{ A}$. The 20 A power supply thus runs in its optimal partial-load range with minimal ripple.

* **Wire cross-sections & power feed:** For currents up to $15\text{ A}$, supply leads with a cross-section of at least $1.5\text{ to }2.5\text{ mm}^2$ must be provided. The matrix is fed directly with $5\text{ V}$ and GND at at least two corners.

## 3. I2C Bus Topology & GPIO Table

The ESP32-S3 uses both hardware I2C controllers independently of each other. The authoritative mapping is [`firmware/include/pins.h`](../firmware/include/pins.h); the net names refer to the KiCad schematic in [`hardware/kicad/`](../hardware/kicad/).

### 3.1 Bus Allocation

* **I2C bus 0 (front & external):** `GPIO 15` (SDA), `GPIO 16` (SCL) $\rightarrow$ Surenoo 2004 VA LCD (`0x27`) and the TSL2591 easel probe via the GX12 front jack (`0x29`) ($100\text{ kHz}$).

* **I2C bus 1 (internal / mixing chamber):** `GPIO 17` (SDA), `GPIO 18` (SCL) $\rightarrow$ AS7341 chamber sensor (`0x39`) ($400\text{ kHz}$, exclusive).

### 3.2 Complete GPIO Assignment Table

All buttons and switches switch to GND and use the internal pull-up (`INPUT_PULLUP`).

The assignments below match the [wired prototype](../hardware/README.md#prototype-bring-up). Seven front button labels differ from the reference schematic: LEFT, RIGHT, OK, FSTOP, CLEAR, BACK and ZERO.

| GPIO | Firmware constant | Function | Mode | 
| ----- | ----- | ----- | ----- | 
| **GPIO 1** | `PIN_DPAD_RIGHT` | Keypad **right** | Input |
| **GPIO 2** | `PIN_DPAD_LEFT` | Keypad **left** | Input |
| **GPIO 4** | `PIN_ENC_TIME_A` | Encoder 1 phase A (time / f-stop) | Input, change interrupt | 
| **GPIO 5** | `PIN_ENC_TIME_B` | Encoder 1 phase B (time / f-stop) | Input, change interrupt | 
| **GPIO 6** | `PIN_ENC_GRADE_A` | Encoder 2 phase A (grade) | Input, change interrupt | 
| **GPIO 7** | `PIN_ENC_GRADE_B` | Encoder 2 phase B (grade) | Input, change interrupt | 
| **GPIO 8** | `PIN_BTN_PROBE` | Probe button (GX12 jack) | Input | 
| **GPIO 9** | `PIN_SW_FOCUS` | Head switch up: focus white | Input | 
| **GPIO 10** | `PIN_SW_SAFELIGHT` | Head switch down: electronic red | Input | 
| **GPIO 11** | `PIN_SW_ROOM_RED` | Room switch: red safelight (via SSR) | Input | 
| **GPIO 12** | `PIN_SW_ROOM_WHITE` | Room switch: white room light (switched directly) $\rightarrow$ exposure locked | Input | 
| **GPIO 13** | `PIN_BTN_FOOT` | External foot switch (J3) | Input | 
| **GPIO 14** | `PIN_RELAY_LIGHT` | SSR trigger, red safelight | Output, active-low (`RELAY_ON = LOW`) | 
| **GPIO 15** | `PIN_I2C0_SDA` | I2C bus 0 SDA (display & probe) | Open drain, 3.3 V | 
| **GPIO 16** | `PIN_I2C0_SCL` | I2C bus 0 SCL (display & probe) | Open drain, 3.3 V | 
| **GPIO 17** | `PIN_I2C1_SDA` | I2C bus 1 SDA (AS7341) | Open drain, 3.3 V | 
| **GPIO 18** | `PIN_I2C1_SCL` | I2C bus 1 SCL (AS7341) | Open drain, 3.3 V | 
| **GPIO 21** | `PIN_BUZZER` | Piezo buzzer (signal / metronome) | Output, LEDC PWM | 
| **GPIO 38** | `PIN_BTN_FSTOP` | Dedicated F-stop key | Input |
| **GPIO 39** | `PIN_BTN_BACK` | Dedicated Back key | Input |
| **GPIO 40** | `PIN_BTN_ZERO_EV` | Dedicated offset-zero key | Input |
| **GPIO 41** | `PIN_DPAD_OK` | Keypad **OK** (center) | Input |
| **GPIO 42** | `PIN_BTN_CLEAR` | Dedicated Clear key | Input |
| **GPIO 43** | `PIN_DPAD_UP` | Keypad **up** (shares UART0 TX) | Input | 
| **GPIO 44** | `PIN_DPAD_DOWN` | Keypad **down** (shares UART0 RX) | Input | 
| **GPIO 47** | `PIN_NEOPIXEL` | WS2812B data line (via 74AHCT125) | Output, 3.3 V $\rightarrow$ 5 V | 
| **GPIO 48** | `PIN_BTN_START` | Separate front start button | Input | 

Notes:

* GPIO 26–37 are occupied by flash / octal PSRAM and are not used.
* GPIO 43/44 are UART0 TX/RX, which the ROM bootloader uses for its log output. The firmware does not use UART0; `Serial` runs over USB-CDC.
* GPIO 38/48 may be wired to the on-board RGB LED, depending on the DevKitC-1 revision; disconnect the LED if necessary.

## 4. Opto-Physical Measurement, Exposure & Calibration Logic

### 4.1 Densitometric Measurement & Multi-Point Averaging

In addition to the classic two-point measurement, the system supports precise **multi-point averaging** in order to reliably average out grain offsets or inhomogeneous areas (e.g. cheeks in a portrait):

1. Place the probe on the measuring spot $\rightarrow$ press the probe button (GPIO 8) $\rightarrow$ reading `M1` is stored.

2. Measure further points $\rightarrow$ `M2`, `M3` etc. are stored (up to 5 points each for highlights and shadows).

3. **D-pad left/right (GPIO 2/1):** Select the measurement slot. A short press of **CLEAR (GPIO 42)** deletes the last reading in the active slot.

4. **D-pad center (GPIO 41, OK):** Immediately calculates the geometric mean:
   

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

* **Encoder 1 (time, GPIO 4/5):** Shifts $[S]$ and $[L]$ synchronously to the left/right.

* **F-stop key (GPIO 38), short press:** Cycles the step size (1/6, 1/3 and 1 EV; default 1/6). Long press toggles between f-stop and seconds mode.

* **Encoder 2 (grade, GPIO 6/7):** Expands or compresses the distance between $[S]$ and $[L]$.

* **D-pad up/down (GPIO 43/44):** Switches the stored paper profile on the main screen.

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

### 4.4 Synchronous Simultaneous Exposure & Dose Integration (Path B)

Instead of time-only control, the system works with **dose accumulation** ("photon accumulator"):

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

* **Data-ready polling:** The firmware polls the AS7341 every few milliseconds and only accumulates a reading once the `AVALID` status bit signals that a full 50 ms cycle has completed. No interrupt pin is used.

* Every $50\text{ ms}$, the spectral counts are added up:
  

  $$
  \text{Dose}_{\text{Actual}} += \left( c_{\text{Blue}} \cdot \text{Counts}_{\text{F3}} + c_{\text{Green}} \cdot \text{Counts}_{\text{F4}} \right)
  $$

* Once $\text{Dose}_{\text{Actual}} \ge \text{Dose}_{\text{Target}}$, the controller switches off both color channels simultaneously.

* **Safety watchdog:** If the exposure runs more than $30\,\%$ beyond the calculated target time (e.g. defective sensor, broken cable or blinded mixing chamber), an emergency-stop interrupt (`STATE_FAULT`) is triggered.

* **Implemented limits (firmware):** Closed-loop control is used only for exposures of at least $500\text{ ms}$ and only within a correction window of $80\text{ to }120\,\%$ of the nominal time. Without a valid head reference, on sensor saturation, timeout or loss, the exposure falls back to pure time control (`DoseControl.h`, `ExposureEngine.cpp`).

### 4.5 Standalone Paper Calibration via a 21-Step Stouffer Step Wedge (No PC)

Each wedge step corresponds to $\Delta D = 0.15 \approx 0.5\text{ EV}$. Three test strips (grade 00, grade 2.0, grade 5.0) are exposed at a fixed reference time and dried (quick drying with a hair dryer in 1–2 minutes).

**The calibration assistant in the D-pad menu:**

1. Open the "Kalibrierung" (calibration) menu via the D-pad.

2. The display shows: `Grad 2.0 | S-Weiss: 14` (grade 2.0 | white step: 14).

3. **D-pad up/down (GPIO 43/44):** Increment/decrement the step number read from the dried step wedge ($1 \dots 21$).

4. **D-pad right (GPIO 1):** Switch to `S-Schwarz: 07` (black step: 07).

5. **D-pad up/down:** Set the black step.

6. **D-pad center (GPIO 41, OK):** The controller calculates:
   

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
     |                        - Safelight ON (GPIO 14)              |
     |                        - Encoders (Pins 4,5,6,7) active      |
     |                        - Keypad active                       |
     |                        - Probe ready (GPIO 8)                |
     |                        - 2004 display zone scale             |
     |                        +----------+----------+               |
     |                                   |                          |
Focus Switch ON (GPIO 9)  Start Key / Footswitch (GPIO 48/13) Focus Switch OFF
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

  * *Top right:* 2× toggle switches for focus white / electronic red (GPIO 9/10).

  * *Middle left:* Encoder 1 (time / f-stop, GPIO 4/5) with a $30\text{-mm}$ aluminium knob.

  * *Middle right:* Encoder 2 (grade, GPIO 6/7) with a $30\text{-mm}$ aluminium knob.

  * *Bottom center:* 3×3 keypad (D-pad + F-stop/Clear/Back/Zero-EV keys) and separate start button for navigation, multi-point averaging and setup.

* **Front side (sloping steeply downwards):**

  * 1× GX12 jack (I2C line to the TSL2591 probe on GPIO 15/16 plus the probe button on GPIO 8). Routes the flexible cable ergonomically towards the front.

* **Rear side (vertical):**

  * High-current $5\text{V}$ power input for the $20\text{A}$ power supply (XT60 jack or screw terminal).

  * GX16 4-pin flange socket (feed line to the matrix from GPIO 47).

  * 6.3 mm jack socket for the footswitch (on GPIO 13).

  * IEC power socket (switched via the safelight SSR, GPIO 14).

### 6.2 CNC Machining of the Upper Enclosure Shell

* **Clamping method:** Mill a precisely fitting wooden support block (MDF) that fills the inner volume of the upper shell without play.

* **Fixing:** The half-shell is fixed to the block with double-sided tape (tape-and-CA-glue method) to eliminate vibrations of thin-walled webs.

* **Display cut-out:** Only the visible glass area ($76 \times 26\text{ mm}$) is milled, with a $1\text{-mm}$ chamfer; the display is screwed on from behind.

## 7. Streamlining Matrix (Explicit Non-Goals)

| Function / component | Status | Rationale | 
| ----- | ----- | ----- | 
| **SD card reader** | **Dropped** | Unnecessary GPIOs, media break to the office; NVS stores 6 numbers self-contained at the enlarger. | 
| **Environmental sensors** | **Dropped** | BMP280/AHT20/DS18B20 omitted; room climate at the head has no measurable influence on the print. | 
| **Wireless transmission** | **Dropped** | No ESP-NOW/Bluetooth; a wired probe cable rules out packet loss in the darkroom. | 
| **Touch GUI / LVGL** | **Dropped** | No graphics framebuffer; the 2004 VA display offers perfect blind operation and stray-light protection. | 
| **Dual-MCU concepts** | **Dropped** | Teensy 4.1 and RP2040 omitted; 1× ESP32-S3 controls the system as a monolith. | 

## 8. Milestone Plan for Completion

1. **Milestone 1 (mechanics & enclosure):**

   * Mill the top of the enclosure using the support-block method.

   * Desolder the white SMD LED on the AS7341-V1 module.

   * Mount the display, encoders, D-pad, jacks and controller PCB.

2. **Milestone 2 (firmware base & hardware drivers):**

   * Set up a new PlatformIO project (`Dukatimer-Core`) with the pin mapping from section 3.

   * Encoder drivers (GPIO change interrupts), keypad debouncing and switches.

   * I2C drivers for the AS7341 ($50\text{ ms}$ data-ready) and the 2004 LCD.

3. **Milestone 3 (exposure engine & workflows):**

   * Synchronous simultaneous exposure on GPIO 47 with the 12-step table.

   * AS7341 dose integration (Path B) with a $30\,\%$ safety watchdog.

   * Multi-point averaging, f-stop arithmetic and zone scale rendering.

   * Standalone Stouffer calibration assistant in the D-pad menu.

4. **Milestone 4 (darkroom validation):**

   * Expose the 3 Stouffer step wedges (grade 00, 2.0, 5.0) on standard paper.

   * Standalone calibration directly on the device via the D-pad.

   * First 50-second large-format print on the Liesegang Rajah 5 to validate drift compensation.

# Summary of Findings: Densitometry, Zone Logic & Sensor Hardware Binding

> **Design concept.** The operating sequence described here is only partially implemented and may differ from the firmware; `firmware/src/main.cpp` and `firmware/include/pins.h` are authoritative.

This document summarizes the consolidated architecture decisions and physical findings regarding the easel probe, the photometric measurement sequence, zone placement and electrical signal transmission for the Dukatimer.

---

## 1. Photometric Fundamentals: Why TSL2591 + Sequential Split Measurement?

### 1.1 The Problem with White-Light Measurement
A simple densitometric measurement under unfiltered enlarger white light ($R=G=B$) leads to photometric measurement errors:
1. **Spectral discrepancy:** Silicon photodiodes have their highest sensitivity in the red and near-infrared range ($700\text{–}850\text{ nm}$). Photographic paper (multigrade) is completely blind above approx. $580\text{ nm}$. A white-light reading is therefore dominated primarily by the red component of the WS2812B, which has no photochemical effect.
2. **Film base & staining developers (pyro/stain):** Masked film bases or brownish oxidized silver images (e.g., 510-Pyro) block blue light heavily but let red pass unhindered. Under white light, the probe would report a negative that is too thin – the print would be underexposed and too flat.
3. **Grade-dependent exposure:** Multigrade paper separates hard (blue) and soft (green) emulsion layers. A scalar white-light value cannot capture the ratio of the two densities in the negative.

### 1.2 The Solution: Sequential LED Split Measurement
Instead of optical interference filters on the sensor, the WS2812B matrix itself acts as a monochromator:
* **Focus light:** Comfortable, glare-free white light ($40\,\%$ dimming) for setup and grain focusing.
* **Measurement trigger (foot switch / probe button):**
  1. $150\text{ ms}$ **pure green** ($525\text{ nm}$, $R=0, G=255, B=0$) $\rightarrow$ TSL2591 measures green transmission ($EV_{\text{green}}$ = soft emulsion).
  2. $150\text{ ms}$ **pure blue** ($465\text{ nm}$, $R=0, G=0, B=255$) $\rightarrow$ TSL2591 measures blue transmission ($EV_{\text{blue}}$ = hard emulsion).
  3. Immediate return to the white focus light.
* **Advantage over an AS7341 on the easel:** By dispensing with internal narrow-band filters, the TSL2591 offers maximum sensitivity (down to $188\ \mu\text{Lux}$), which is decisive for dense large-format negatives ($D \ge 2.0$) at a working aperture of $f/11$ to prevent noise in the signal.

---

## 2. Measurement Mode & Ergonomics: The Simplified 3-Slot Zone System

To avoid over-engineering through confusing measurement modes, a single zone model covers all conceivable workflows.

### 2.1 The 3-Slot Memory Model
The system manages exactly three semantic memory slots:
* **`[S]` (shadows):** Default target: **Zone II** (first threshold detail).
* **`[M]` (midtones / key):** Default target: **Zone V** (18 % neutral gray) or **Zone VI** (skin tone).
* **`[L]` (highlights):** Default target: **Zone VIII** (faintest tonal detail).

Each slot can hold $1\text{ to }5$ partial measurements and automatically forms the **logarithmic mean** ($\overline{\text{EV}}$) from them:
$$
\overline{\text{EV}}_{\text{Slot}} = \frac{1}{N} \sum_{i=1}^{N} \text{EV}_i
$$

### 2.2 Binding Key Logic (Long-Press Rule)
* **Long press ($\ge 600\text{ ms}$):** Reserved for level and mode changes (threshold trigger with $2000\text{ Hz}$ acknowledgment tone).
* **Short press ($< 600\text{ ms}$):** Confirm, select, acknowledge.

### 2.3 Workflow in the Darkroom
1. **Lever 1 UP:** The enlarger lights white ($40\,\%$). State: *inspection / grain focusing*. The foot switch is strictly inactive (protection against an accidental measurement flash).
2. **D-pad OK (long, $\ge 600\text{ ms}$):** Switches **measurement mode active**.
3. **Select slot:** D-pad LEFT / RIGHT selects `[S]`, `[M]` or `[L]`.
4. **Measure:** Press the foot switch or probe button $\rightarrow$ $300\text{ ms}$ split flash $\rightarrow$ the reading is stored. Multiple measurements average the slot automatically.
5. **Shift target zone:** Turning **encoder 1** shifts the target zone of the active slot in f-stop increments (e.g., shift face `[M]` from Zone V to Zone VI).
6. **Correction:** 
   * D-pad DOWN (short): Delete the last measurement point in the slot (undo).
   * D-pad DOWN (long): Clear the entire active slot.
7. **Completion & exposure:** Set lever 1 to the **CENTER (OFF)**. The evaluation takes place immediately, and zone markers appear on the 20-character scale. The readings remain persistent until they are deleted manually (no unpredictable auto-reset).

---

## 3. Hardware Connection: GX12 Screw Connector Instead of RJ45

### 3.1 Mechanical Superiority of the GX12
* **No hot-plug required:** The probe is attached before the session under normal room light via the screw-locked GX12 metal connector. Accidental disconnection or intermittent contacts under safelight are mechanically ruled out.
* **Compact design:** The GX12 (12 mm front panel hole) is approx. $40\,\%$ smaller than a GX16, sits discreetly in the front panel and goes well with thin sensor cables.
* **Cable choice:** Use highly flexible silicone or LiYCY cable ($5 \times 0.14\text{ mm}^2$, shielded). Prevents the probe from tilting on the masking easel due to cable stiffness.

### 3.2 Streamlined Circuit Concept (Zero Component Overhead)
Dispensing with hot-plug eliminates expensive special-purpose ICs (no TCA9511A hot-swap buffer, no PCA9615 differential driver):

```
ESP32-S3 (I2C bus 0, 100 kHz)
GPIO 8 (SDA) ──┬── [33 Ω] ─────── Pin 4 (GX12)
               └── [2.2 kΩ] ── 3.3V
GPIO 9 (SCL) ──┬── [33 Ω] ─────── Pin 3 (GX12)
               └── [2.2 kΩ] ── 3.3V
GPIO 3 (PROBE) ────────────────── Pin 5 (GX12)  (internal pull-up)
GND            ────────────────── Pin 2 (GX12) + metal collar (shield)
3.3V           ────────────────── Pin 1 (GX12)
```

1. **2× 2.2 kΩ pull-ups:** Ensure steep edges over the 1.5 m cable run ($C_{\text{cable}} \approx 100\text{ pF}$).
2. **2× 33 Ω series resistors:** Damp line reflections on the switching edges.
3. **ESD protection:** A USBLC6-2SC6 TVS diode array at the front socket protects the GPIOs.
4. **Sensor decoupling (inside the probe):** $100\text{ nF} + 10\ \mu\text{F}$ buffer capacitors directly at VCC/GND of the TSL2591.

### 3.3 Firmware Failsafe
* **I2C timeout:** `Wire.setTimeOut(25);` prevents any blocking of the firmware if the probe is not connected at power-up.
* **ACK check:** Before each measurement, a short ping to address `0x29` checks whether the probe responds. If the acknowledgment is missing, an error tone sounds without a system crash.

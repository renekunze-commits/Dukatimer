# Specification: Measurement Mode & Menu Interaction Logic (Step 5)

> **Design concept.** This document describes the intended interaction. The firmware implements it only partially and differs in details (e.g. input mapping); `firmware/src/main.cpp` and `firmware/include/pins.h` are authoritative.

## 1. Background & Design Goal

To keep the large-format darkroom device free of operating errors under safelight, the firmware follows two strict principles:
1. **Strict phase separation:** The white focus light primarily serves to set up the negative carrier, align the masking easel and focus with the grain magnifier. In this phase the foot switch is locked by default so that an accidental step cannot trigger a measurement flash.
2. **Cognitive consistency (muscle memory):** The key assignment on the 5-way D-pad follows a fixed rule without context breaks:
   * **Long press ($\ge 600\text{ ms}$):** Change mode / change level (vertical navigation).
   * **Short press ($< 600\text{ ms}$):** Confirm / select / acknowledge (execute action).

---

## 2. Binding Interaction Logic: D-Pad OK (Center)

Entering deeper functional states requires holding **D-pad OK ($\ge 600\text{ ms}$)**. The trigger fires as a **threshold trigger** exactly when the 600 ms threshold is reached and is accompanied by an acknowledgment tone ($2000\text{ Hz} / 60\text{ ms}$).

| System state | D-pad OK: short click ($< 600\text{ ms}$) | D-pad OK: long press ($\ge 600\text{ ms}$) |
| :--- | :--- | :--- |
| **`STATE_IDLE`**<br>(lever center, head dark) | **Recalculate / apply**<br>*(Recalculates zones if values are available)* | **Open main menu**<br>(profiles, calibration, setup) |
| **`STATE_ENLARGER_FOCUS`**<br>(lever up, white light 40 %) | No action / harmless<br>*(Protection while focusing)* | **Activate measurement mode**<br>(foot switch becomes armed) |
| **In the menu** | **Select / confirm parameter** | **Exit menu / go back one level** |
| **In active measurement mode** | **Apply and calculate readings**<br>(return to main display) | **Cancel measurement mode**<br>(discard values / back to focus) |

### Key advantages of this definition:
* **No modality trap:** A short click *always* performs a confirming action and never unexpectedly changes the working level.
* **Protection against operating errors:** Accidentally touching the D-pad while handling the negative carrier or the lens has no effect in either of the two main states.
* **Special role of the probe button (`BTN_PROBE`):** The physical button on the easel probe (GX12 jack, GPIO 8) has no double assignment. With the lever in the focus position, it activates measurement mode immediately with a short click.

---

## 3. The Complete Measurement & Zone Workflow (Step 5)

```text
                  +----------------------------------+
                  |    STATE_IDLE (lever center)     |
                  +-----------------+----------------+
                                    |
                            Lever 1 UP
                                    v
                  +----------------------------------+
                  | STATE_ENLARGER_FOCUS (inspection)|
                  |  - Matrix: 40 % white light      |
                  |  - Ceiling safelight: OFF        |
                  |  - Foot switch: INACTIVE         |
                  +-----------------+----------------+
                                    |
                Hold D-pad OK long (>= 600 ms)
                or probe button (BTN_PROBE)
                                    v
                  +----------------------------------+
                  |     MEASUREMENT MODE ACTIVE      |
                  |  - LCD: slot & zone view         |
                  |  - Foot switch: ARMED            |
                  |  - Encoder 1: zone offset        |
                  +-----------------+----------------+
                                    |
                 Take measurements (slots S, M, L)
                                    |
                +-------------------+-------------------+
                |                                       |
    Lever 1 to CENTER (OFF)                  D-pad OK (short click)
                |                                       |
                +------------------->+<-----------------+
                                     |
                                     v
                  +----------------------------------+
                  |       STATE_IDLE (result)        |
                  |  - Automatic grade               |
                  |  - Calculated base time          |
                  |  - Markers [S], [M], [L] on      |
                  |    20-character zone scale       |
                  +----------------------------------+
```

### Phase 1: Preparation & Inspection
1. **Switch 1 up:** The matrix lights up with $40\,\%$ white light (`FOCUS_MAX_PWM = 102`), the ceiling safelight relay drops out.
2. The enlarger is in the inspection state.
3. **Apply the grain magnifier:** Focus the negative, set up the image crop and masking blades. The foot switch is inactive.

### Phase 2: Deliberately Arming Measurement Mode
* **Activation:** **Hold D-pad OK long ($\ge 600\text{ ms}$)** (or press the probe button `BTN_PROBE`).
* **Feedback:** Acoustic confirmation tone ($2000\text{ Hz} / 60\text{ ms}$).
* **Display switch:** The 2004 LCD switches to the dedicated measurement screen:

```text
+--------------------+
|** MESSUNG (FOKUS) **|  <- Line 0: mode header
|S(0):-- M(0):-- L(0)|  <- Line 1: sample count & mean value
|>> SLOT: [M] MITTEN |  <- Line 2: active (selected) slot
|DOWN:Del   OK:Rechne|  <- Line 3: operating hints
+--------------------+
```
*Gloss: "MESSUNG (FOKUS)" = measurement (focus), "MITTEN" = midtones, "Rechne" = calculate.*

### Phase 3: Taking & Averaging Samples
1. **Select slot:** Use **D-pad left/right** to navigate to the desired measurement slot:
   * `[S]` = shadows (default target: Zone II)
   * `[M]` = midtones / key (default target: Zone V)
   * `[L]` = highlights (default target: Zone VIII)
2. **Place the probe & trigger:**
   * Step on the **foot switch** (or click the probe button).
   * The matrix performs the non-blocking $300\text{ ms}$ split measurement ($150\text{ ms}$ green $\rightarrow$ $150\text{ ms}$ blue $\rightarrow$ back to white).
   * The TSL2591 reads in the values, the buzzer acknowledges with a short beep ($2000\text{ Hz} / 40\text{ ms}$).
   * The reading is entered into the slot.
3. **Multiple measurements (averaging):**
   * Move the probe (e.g., from cheek to forehead), press the foot switch again.
   * The slot counter increments (`M(2)`), the display shows the logarithmic mean $\overline{\text{EV}}$:
     $$\overline{\text{EV}} = \frac{1}{n} \sum_{i=1}^{n} \text{EV}_i$$

### Phase 4: Direct Zone Placement via Encoder 1
As long as a slot is selected, its target zone can be shifted directly via **encoder 1**:
* **Turning encoder 1 in slot `[M]`:**
  * Turning by $+1.0\text{ EV}$ shifts the target from Zone V to **Zone VI** (skin tone optimization for portraits).
  * Line 2 shows live: `>> [M] ZIEL: ZONE VI (+1.0EV)` ("ZIEL" = target)
* **Turning encoder 1 in slot `[S]`:**
  * Turning by $-1.0\text{ EV}$ shifts the target from Zone II to **Zone I** (shadows intentionally without detail).

### Phase 5: Corrections & Erroneous Measurements
* **D-pad DOWN (short click):** Deletes the last partial measurement in the active slot (undo).
* **D-pad DOWN (long press $\ge 600\text{ ms}$):** Clears the entire current slot to zero (`count = 0`).

---

## 4. Calculation Logic & Transfer to the Main System

The measurement is ended either by flipping the hardware switch or via a button:
* **Path 1 (hardware workflow):** Set switch 1 to the center (OFF).
* **Path 2 (button workflow):** **Briefly press D-pad OK**.

Both paths evaluate the occupied slots hierarchically:

| Occupied slots | Calculated grade | Calculated exposure time |
| :--- | :--- | :--- |
| **Only `[L]` (highlights)**<br>*(high-key, snow)* | Remains **unchanged** at encoder 2. | Sets the exposure time so that $\overline{\text{EV}}_L$ lands exactly on the target zone (default: Zone VIII). |
| **Only `[S]` (shadows)**<br>*(low-key, night)* | Remains **unchanged** at encoder 2. | Sets the exposure time so that $\overline{\text{EV}}_S$ lands exactly on the target zone (default: Zone II). |
| **Only `[M]` (midtones)**<br>*(portrait, reportage)* | Remains **unchanged** at encoder 2. | Sets the exposure time so that $\overline{\text{EV}}_M$ lands exactly on the target zone (Zone V or VI). |
| **`[S]` and `[L]` (full contrast)** | Calculates the density range:$$\Delta\text{EV} = \overline{\text{EV}}_S - \overline{\text{EV}}_L$$Automatically selects the grade from the active paper profile whose `rangeEv` fits best. | Aligns the base time primarily to the highlights `[L]` (Zone VIII threshold), taking the selected offset into account. |

### Visualization on the Main Screen (`STATE_IDLE`)
Back in the idle state, the 2004 display shows the measurement points relative to the zone scale:

```text
+--------------------+
|ILFORD MG IV RC     |  <- Active profile
|[||||||||||||||||||]|  <- 20-character zone scale (0 .. IX)
|    [S]     [M]  [L]|  <- Placed zone markers
|G:2.5   14.2s +0.00EV|  <- Calculated parameters
+--------------------+
```

* **Manual fine control via the rotary encoders:**
  * Turning **encoder 1 (time):** Shifts all zone markers synchronously to the left/right.
  * Turning **encoder 2 (grade):** Spreads or compresses the distance between `[S]` and `[L]`.

---

## 5. The Storage Principle (No Data Loss)

1. **Static retention:** The measured slots and zone markers are retained in RAM permanently. Even after any number of exposures, the markers remain on the display as a reference.
2. **Metering a new negative:** The memory is only overwritten when switch 1 is set to focus again and new points are deliberately recorded in measurement mode, or when they are deleted via **D-pad DOWN long**. There is no automatic deletion.

# Hardware

KiCad project: [`kicad/dukaref.kicad_pro`](kicad/dukaref.kicad_pro) (KiCad 10). PDF previews: [schematic](schematic.pdf), [PCB copper and outline](pcb-layout.pdf). The [SKiDL files](skidl) are earlier references; the KiCad files are the source of truth.

Licensed under [CERN-OHL-S-2.0](LICENSE).

## Prototype bring-up

**29–31 December 2026 · firmware `0.1.0-beta.1` · ESP32-S3-DevKitC-1.** Full hardware and lab acceptance are pending.

| Checked on the prototype | Result |
| --- | --- |
| 20×4 LCD and menu | Boot screen, display and basic menu navigation work. |
| Front buttons and head switch | All ten front buttons were checked individually with the serial `i` monitor; the head switch works. The wired keypad differs from the schematic labels for LEFT, RIGHT, OK, FSTOP, CLEAR, BACK and ZERO. Follow [`pins.h`](../firmware/include/pins.h) for this prototype. |
| Time and grade encoders | Both count one step per detent in both directions. Reworking the grade encoder's solder joints resolved missed and reversed steps. The direction flags are set so clockwise rotation increases values. |
| AS7341 | The original wiring gave an address ACK but register reads failed. With short, direct wiring, the chip ID was read on bus 1 at 100 and 400 kHz. The exact fault in the original wiring was not isolated. |
| WS2812B LED matrix | Works. The green/blue mix across the paper grades is plausible. |
| Head reference measurement | Green and blue reference readings from the setup menu are plausible. |
| Focus light | Focus brightness is adjustable in the setup menu; the head switch toggles between focus white and red for setup. |

For AS7341 troubleshooting, send uppercase `I` over USB serial at 115200 baud while the controller is idle. The command reports SDA/SCL levels, the ACK at `0x39` and the chip ID on both buses, including a 100 kHz check on bus 1.

The firmware now draws the full exposure screen before light-on at start, burn and resume. The exposure clock starts after the redraw.

**Pending:** TSL2591 easel probe (not yet connected); room-light relay; I2C stability under full-white matrix load; foot switch, probe button and room switch checks; LCD bus levels, relay state at reset and interlocks; Stouffer calibration and closed-loop dose validation in the lab.

## PCB review (`hardware/kicad/dukaref`)

Current state: isolation-milled and assembled. See [prototype bring-up](#prototype-bring-up) for test status.

External contributions only as a separate branch/PR with a concrete goal:
- ERC/DRC report and a justification for every geometry change
- Keep manual soldering/test points and milling constraints (isolation, annular ring, drill holes)
- Add manufacturing data (Gerber/drill/BOM) without overwriting the reference revision

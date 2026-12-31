# Dukatimer

Status: Draft / under active development

> **Status: Work in progress**  
> This project is still under active development. Specifications, firmware modules, test suites and hardware revisions (`dukaref`) may change and are not yet approved as a final release.

**Open-source split-grade / multigrade exposure controller for black-and-white darkroom enlargers.**

Dukatimer is a standalone ESP32-S3 controller for a 15 x 15 cm WS2812B LED head in a black-and-white enlarger. It combines f-stop timing, easel-probe measurements for exposure and paper grade, and closed-loop light-dose control.

Current versions: beta firmware (`0.1.0-beta.1`); the hardware is a reference design, not a finished product.

## Features

- Simultaneous green/blue exposure with fixed PWM ratios per grade (12 grades, 00 to 5); dodging and burning without spectrum shifts
- **Closed-loop dose control**: an AS7341 spectral sensor in the mixing chamber integrates the delivered light dose and compensates LED thermal drift during long exposures
- **Easel probe** (TSL2591, auto-gain) with sequential green/blue measurement flash for shadow / midtone / highlight readings
- **Paper calibration without a PC** using a 21-step Stouffer step wedge; profiles stored in NVS
- Burn-in workflow after the main exposure, focus light, safe-red preview, room-light (safelight) relay control, buzzer metronome
- Two rotary encoders (time / grade), a 3×3 keypad and a separate Start button; red-backlit LCD for darkroom use

## Repository layout

| Path | Content |
| --- | --- |
| [`firmware/`](firmware) | PlatformIO project (Arduino framework, ESP32-S3 N16R8) with native unit tests |
| [`hardware/`](hardware) | Editable KiCad project, schematic and PCB PDFs, and earlier SKiDL reference files |
| [`docs/`](docs) | Technical specification, calibration concept, measurement-mode UI, densitometry/zone logic |

## Building and testing

Requires [PlatformIO](https://platformio.org/).

```sh
cd firmware
pio run -e dukatimer -t upload        # build and flash the ESP32-S3
pio test -e native -e native_engine -e native_input -e native_workflow   # host unit tests
```

Key parameters (I2C addresses, timings, sensor settings) are in [`firmware/include/config.h`](firmware/include/config.h). The GPIO mapping is in [`firmware/include/pins.h`](firmware/include/pins.h).

> Note: on-device LCD texts are in German.

## Hardware design

Open [`dukaref.kicad_pro`](hardware/kicad/dukaref.kicad_pro) in KiCad 10. PDF previews: [schematic](hardware/schematic.pdf), [PCB copper and outline](hardware/pcb-layout.pdf). Use the KiCad files as the source for the PCB design; the [SKiDL files](hardware/skidl) are earlier references.

The isolation-milled prototype is assembled and undergoing bring-up. The display, front buttons, encoders, head switch, AS7341, LED matrix, head reference and focus light have been checked. The easel probe, room-light relay and lab validation are still pending. See the [bring-up report](hardware/README.md#prototype-bring-up) for details.

See the [technical specification](docs/specification.md) for hardware and firmware design details. The specification and concept documents describe design intent; check the KiCad files and firmware for the implemented design.

The hardware design has not been safety-certified. Mains wiring should be handled by a qualified electrician.

## Open ideas, removals & optimizations

This project thrives on criticism and counter-proposals, explicitly including places where things should be **simplified or removed**.

### What we are looking for
- **Hardware & efficiency:** A multi-layer THT redesign for PCB manufacturers (Gerber/drill/BOM), a smaller board area, simpler and less error-prone button wiring (e.g. connector or sub-board concepts), and a critical review of which assemblies could be dropped.
- **Workflow & ergonomics:** Shorter paths in everyday darkroom use, fewer states/modes, clearer feedback, and methodical improvements to the calibration workflow (no third-party paper data sets as "ready-made profiles").
- **Software & implementation:** Leaner modules, less redundancy, better I2C/timing efficiency, and pragmatic alternatives to existing implementations.
- **Deliberate omission (kill your darlings):** Suggestions for features, menus, displays or parameters that are unnecessary in real-world use.

### Deliberate constraints (not a refactoring goal right now)
- **Reference revision `dukaref`:** Leave the single-layer, isolation-milled prototype untouched as the reference; put redesigns in a separate branch/PR or subfolder.
- **Blocking measurement flash ([`flashChannel()`](firmware/src/ExposureEngine.cpp)):** Intentionally lets no other logic interfere during the split flash.
- **Serial input in `STATE_BURN_WAIT`:** Intentionally discards non-confirming commands without changing menus.
- **Low-priority maintenance:** Interlock unification, NVS edge cases and additional native tests are not a priority at the moment.

## License

This repository uses a different license for each part. Each directory contains its own license text; the root [`LICENSE`](LICENSE) summarizes the mapping.

| Path | License | Covers |
| --- | --- | --- |
| [`firmware/`](firmware) | [GPL-3.0-only](firmware/LICENSE) | Firmware source, PlatformIO configuration, unit tests and test stubs in [`firmware/test/`](firmware/test) |
| [`hardware/`](hardware) | [CERN-OHL-S-2.0](hardware/LICENSE) | KiCad project, schematic/PCB PDFs and the SKiDL scripts in [`hardware/skidl/`](hardware/skidl) |
| [`docs/`](docs) | [CC-BY-SA-4.0](docs/LICENSE) | Specification, concepts and workflow descriptions |
| Root files (`README.md`, `.gitignore`) | [CC-BY-SA-4.0](docs/LICENSE) | Project description |

The SKiDL scripts are Python source, but they are part of the hardware design (they describe the board netlist) and are licensed under CERN-OHL-S-2.0, not GPL-3.0.

Source location for CERN-OHL-S-2.0: <https://github.com/renekunze-commits/Dukatimer>

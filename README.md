# Dukatimer

**Open-source split-grade / multigrade exposure controller for black-and-white darkroom enlargers.**

Dukatimer is a standalone ESP32-S3 controller for a 15 x 15 cm WS2812B LED head in a black-and-white enlarger. It combines f-stop timing, easel-probe measurements for exposure and paper grade, and closed-loop light-dose control.

> Status: **beta firmware** (`0.1.0-beta.1`). The hardware is a reference design, not a finished product.

## Features

- Simultaneous green/blue exposure with fixed PWM ratios per grade (12 grades, 00 to 5); dodging and burning without spectrum shifts
- **Closed-loop dose control**: an AS7341 spectral sensor in the mixing chamber integrates the delivered light dose and compensates LED thermal drift during long exposures
- **Easel probe** (TSL2591, auto-gain) with sequential green/blue measurement flash for shadow / midtone / highlight readings
- **Paper calibration without a PC** using a 21-step Stouffer step wedge; profiles stored in NVS
- Burn-in workflow after the main exposure, focus light, safe-red preview, room-light (safelight) relay control, buzzer metronome
- Two rotary encoders (time / grade) and a 5-way D-pad; red-backlit LCD suitable for darkroom use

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

See the [technical specification](docs/specification.md) for hardware and firmware design details. The specification and concept documents describe design intent; check the KiCad files and firmware for the implemented design.

The hardware design has not been safety-certified. Mains wiring should be handled by a qualified electrician.

## License

- Firmware ([`firmware/`](firmware)): [GPL-3.0-only](firmware/LICENSE)
- Hardware ([`hardware/`](hardware)): [CERN-OHL-S-2.0](hardware/LICENSE)
- Documentation ([`docs/`](docs)): CERN-OHL-S-2.0, as part of the hardware design

The hardware and design documentation are licensed under CERN-OHL-S-2.0. The source location is <https://github.com/renekunze-commits/Dukatimer>.

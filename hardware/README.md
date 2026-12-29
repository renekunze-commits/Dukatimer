# Hardware

KiCad project: [`kicad/dukaref.kicad_pro`](kicad/dukaref.kicad_pro) (KiCad 10). PDF previews: [schematic](schematic.pdf), [PCB copper and outline](pcb-layout.pdf). The [SKiDL files](skidl) are earlier references; the KiCad files are the source of truth.

Licensed under [CERN-OHL-S-2.0](LICENSE).

## PCB optimization (`hardware/kicad/dukaref`)

The current revision has been **isolation-milled, assembled and verified in basic operation (display, buttons)**.  
Optimization PRs are welcome, but should:
- leave the existing revision untouched as a reference (make changes in a separate branch/PR),
- follow the milling and assembly rules (isolation clearances, annular ring, pads that can be hand-soldered and probed),
- document ERC/DRC findings and the reasoning behind layout changes.

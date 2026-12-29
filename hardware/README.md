# Hardware

KiCad project: [`kicad/dukaref.kicad_pro`](kicad/dukaref.kicad_pro) (KiCad 10). PDF previews: [schematic](schematic.pdf), [PCB copper and outline](pcb-layout.pdf). The [SKiDL files](skidl) are earlier references; the KiCad files are the source of truth.

Licensed under [CERN-OHL-S-2.0](LICENSE).

## PCB review (`hardware/kicad/dukaref`)

Current state: isolation-milled and assembled; display and buttons checked in basic operation.  
External contributions only as a separate branch/PR with a concrete goal:
- ERC/DRC report and a justification for every geometry change
- Keep manual soldering/test points and milling constraints (isolation, annular ring, drill holes)
- Add manufacturing data (Gerber/drill/BOM) without overwriting the reference revision

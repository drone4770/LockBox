# Key detection PCB (liner floor)

A contact board that covers the whole floor of the liner
(`../liner box v2.3mf`, drawing `../Liner_v2.pdf`, inner floor 143 x 50 mm).
Two interdigitated combs in bare gold: a metal key lying anywhere on the board
bridges them and pulls the sense pin to ground, like a push button.

![Top view](preview.svg)

## Files

- `LockBoxKeyPad_gerbers.zip`: Gerber and drill files, ready to upload.
- `gerber/`: the same files, unzipped.
- `generate_keypad_pcb.py`: generates the files, checks clearances and draws
  `preview.svg`. Plain Python 3, no dependencies. Edit the parameters at the
  top (board size, finger width, gap) to fit another floor, then run
  `python3 generate_keypad_pcb.py`.

## Board

- 142 x 49 mm (0.5 mm clearance in the 143 x 50 mm floor).
- 188 fingers, 0.5 mm wide, 0.25 mm gaps.
- GND comb on the bus bar at y = 0, SENSE comb on the bus bar at y = 49.
- Two plated 1.0 mm holes at the left end for the wires: GND at (4, 2),
  SENSE at (4, 47). Wires are soldered on the bottom side.

## Ordering (JLCPCB settings used)

- FR-4, 2 layers, 1.0 mm thick, 1 oz copper.
- Surface finish: **ENIG** (required: the top is bare copper used as a
  contact; OSP wears off and HASL can bridge the 0.25 mm gaps).
- Any mask colour: the mask is on the bottom only.
- Remove Mark (no order number printed), flying probe test.
- Confirm Production file: Yes is a good idea, the board has no top mask on
  purpose. If asked, it is a contact surface.

## Assembly

- Drill two holes of about 4 mm in the liner floor under the pads so the solder
  joints do not lift the board, then glue the board with thin double-sided
  tape.
- SENSE to the ESP32 input (GPIO10 in `LockBox.ino`) through a 1 kOhm series
  resistor, GND to ground. Use the internal pull-up: a LOW read means the key
  is in the box.
- Keep metal chips out of the box: one in a gap reads as "key present".

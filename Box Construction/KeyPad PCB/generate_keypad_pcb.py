#!/usr/bin/env python3
"""Generate the Gerber and drill files of the LockBox key-detection PCB.

The board is the floor of the liner (inner floor 143 x 50 mm). Its top side
carries two interdigitated combs in bare ENIG copper:
  - comb GND   : bus bar along the bottom edge (y = 0), to ground
  - comb SENSE : bus bar along the top edge (y = max), to GPIO10 with pull-up
A metal key lying anywhere on the board touches fingers of both combs and
pulls SENSE low, exactly like the old two-contact switch.

Fine pitch (0.5 mm fingers, 0.25 mm gaps) so that even a small contact patch,
or a key edge lying parallel to the fingers, bridges the two combs.

Two plated holes at the left end take the wires, soldered on the bottom side.
Run: python3 generate_keypad_pcb.py  (no dependencies)
Outputs: gerber/*.G* + .DRL, LockBoxKeyPad_gerbers.zip, preview.svg
"""

import os
import re
import zipfile

# ---------------------------------------------------------------- parameters
BOARD_W = 142.0      # liner floor 143 mm, 0.5 mm clearance each side
BOARD_H = 49.0       # liner floor 50 mm
EDGE = 0.5           # copper to board edge
BUS = 3.0            # bus bar width
FINGER = 0.5         # finger width
GAP = 0.25           # finger to finger gap
TIP_GAP = 0.5        # finger tip to opposite bus bar
PAD_D = 2.0          # wire pad diameter
PAD_MASK_D = 2.3     # bottom solder mask opening
DRILL_D = 1.0        # wire hole (up to 22 AWG)
PAD_X = 4.0          # pads at the left end
PAD_GND = (PAD_X, EDGE + BUS / 2)
PAD_SENSE = (PAD_X, BOARD_H - EDGE - BUS / 2)
NAME = "LockBoxKeyPad"

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "gerber")


# ---------------------------------------------------------------- geometry
def copper_rects():
    """Top copper rectangles (x0, y0, x1, y1) and their net."""
    rects = []
    y_bus_gnd_top = EDGE + BUS
    y_bus_sense_bot = BOARD_H - EDGE - BUS
    rects.append(((EDGE, EDGE, BOARD_W - EDGE, y_bus_gnd_top), "GND"))
    rects.append(((EDGE, y_bus_sense_bot, BOARD_W - EDGE, BOARD_H - EDGE), "SENSE"))
    span = BOARD_W - 2 * EDGE
    n = int((span + GAP) // (FINGER + GAP))
    used = n * FINGER + (n - 1) * GAP
    x = EDGE + (span - used) / 2
    for i in range(n):
        if i % 2 == 0:  # GND finger, rises from the bottom bus bar
            rects.append(((x, y_bus_gnd_top, x + FINGER, y_bus_sense_bot - TIP_GAP), "GND"))
        else:           # SENSE finger, hangs from the top bus bar
            rects.append(((x, y_bus_gnd_top + TIP_GAP, x + FINGER, y_bus_sense_bot), "SENSE"))
        x += FINGER + GAP
    return rects, n


# ---------------------------------------------------------------- writers
def c(v):
    """Gerber coordinate, format 4.6 in mm."""
    return str(int(round(v * 1_000_000)))


def header(function, polarity="Positive"):
    return [
        "%TF.GenerationSoftware,LockBox,generate_keypad_pcb.py,1*%",
        f"%TF.FileFunction,{function}*%",
        f"%TF.FilePolarity,{polarity}*%",
        "%FSLAX46Y46*%",
        "%MOMM*%",
        "%LPD*%",
    ]


def region(x0, y0, x1, y1):
    return [
        "G36*",
        f"X{c(x0)}Y{c(y0)}D02*",
        "G01*",
        f"X{c(x1)}Y{c(y0)}D01*",
        f"X{c(x1)}Y{c(y1)}D01*",
        f"X{c(x0)}Y{c(y1)}D01*",
        f"X{c(x0)}Y{c(y0)}D01*",
        "G37*",
    ]


def write(name, lines):
    with open(os.path.join(OUT, name), "w", newline="\n") as f:
        f.write("\n".join(lines + ["M02*"]) + "\n")


def generate():
    os.makedirs(OUT, exist_ok=True)
    rects, n = copper_rects()
    pads = [PAD_GND, PAD_SENSE]

    # Top copper: bus bars, fingers, wire pads
    top = header("Copper,L1,Top")
    top += [f"%ADD10C,{PAD_D:.3f}*%"]
    for (x0, y0, x1, y1), _ in rects:
        top += region(x0, y0, x1, y1)
    top += ["D10*"] + [f"X{c(x)}Y{c(y)}D03*" for x, y in pads]
    write(f"{NAME}.GTL", top)

    # Bottom copper: wire pads only
    bot = header("Copper,L2,Bot") + [f"%ADD10C,{PAD_D:.3f}*%", "D10*"]
    bot += [f"X{c(x)}Y{c(y)}D03*" for x, y in pads]
    write(f"{NAME}.GBL", bot)

    # Top solder mask: fully open (bare ENIG contact surface)
    tmask = header("Soldermask,Top", "Negative")
    tmask += region(0, 0, BOARD_W, BOARD_H)
    write(f"{NAME}.GTS", tmask)

    # Bottom solder mask: openings on the pads only
    bmask = header("Soldermask,Bot", "Negative") + [f"%ADD10C,{PAD_MASK_D:.3f}*%", "D10*"]
    bmask += [f"X{c(x)}Y{c(y)}D03*" for x, y in pads]
    write(f"{NAME}.GBS", bmask)

    # Board outline
    edge = header("Profile,NP") + ["%ADD11C,0.100*%", "D11*", "G01*",
                                    f"X{c(0)}Y{c(0)}D02*",
                                    f"X{c(BOARD_W)}Y{c(0)}D01*",
                                    f"X{c(BOARD_W)}Y{c(BOARD_H)}D01*",
                                    f"X{c(0)}Y{c(BOARD_H)}D01*",
                                    f"X{c(0)}Y{c(0)}D01*"]
    write(f"{NAME}.GKO", edge)

    # Excellon drill, plated
    drl = ["M48", "; LockBox key pad, plated wire holes", "FMAT,2", "METRIC,TZ",
           f"T1C{DRILL_D:.3f}", "%", "G90", "G05", "T1"]
    drl += [f"X{x:.3f}Y{y:.3f}" for x, y in pads]
    drl += ["T0", "M30"]
    with open(os.path.join(OUT, f"{NAME}.DRL"), "w", newline="\n") as f:
        f.write("\n".join(drl) + "\n")

    zpath = os.path.join(HERE, f"{NAME}_gerbers.zip")
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as z:
        for fn in sorted(os.listdir(OUT)):
            z.write(os.path.join(OUT, fn), fn)
    return n


# ---------------------------------------------------------------- check
def parse_top_copper():
    """Read the regions and flashes back from the top copper Gerber."""
    text = open(os.path.join(OUT, f"{NAME}.GTL")).read()
    regions = []
    for body in re.findall(r"G36\*(.*?)G37\*", text, re.S):
        pts = [(int(x) / 1e6, int(y) / 1e6) for x, y in re.findall(r"X(-?\d+)Y(-?\d+)D0[12]", body)]
        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        regions.append((min(xs), min(ys), max(xs), max(ys)))
    flashes = [(int(x) / 1e6, int(y) / 1e6) for x, y in re.findall(r"X(-?\d+)Y(-?\d+)D03", text)]
    return regions, flashes


def check(regions):
    """Design-rule checks on what was actually written."""
    rects, _ = copper_rects()
    nets = [net for _, net in rects]
    assert len(regions) == len(rects), "region count mismatch"
    min_gap = 1e9
    for i, a in enumerate(regions):
        assert a[0] >= EDGE - 1e-6 and a[2] <= BOARD_W - EDGE + 1e-6, "copper too close to edge"
        assert a[1] >= EDGE - 1e-6 and a[3] <= BOARD_H - EDGE + 1e-6, "copper too close to edge"
        for j in range(i + 1, len(regions)):
            if nets[i] == nets[j]:
                continue
            b = regions[j]
            dx = max(b[0] - a[2], a[0] - b[2], 0)
            dy = max(b[1] - a[3], a[1] - b[3], 0)
            gap = (dx * dx + dy * dy) ** 0.5
            assert gap > 0, f"short between regions {i} and {j}"
            min_gap = min(min_gap, gap)
    # Each pad must sit only on its own bus bar
    for (px, py), net in ((PAD_GND, "GND"), (PAD_SENSE, "SENSE")):
        r = PAD_D / 2
        for k, a in enumerate(regions):
            dx = max(a[0] - px, 0, px - a[2])
            dy = max(a[1] - py, 0, py - a[3])
            if (dx * dx + dy * dy) ** 0.5 < r:
                assert nets[k] == net, f"pad {net} touches the other comb"
            elif nets[k] != net:
                clear = (dx * dx + dy * dy) ** 0.5 - r
                min_gap = min(min_gap, clear)
    return min_gap


def preview(regions, flashes, path):
    rects, _ = copper_rects()
    s = 6  # px per mm
    W, H = BOARD_W * s, BOARD_H * s
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{W + 40:.0f}" height="{H + 70:.0f}" '
           f'viewBox="-20 -20 {W + 40:.0f} {H + 70:.0f}" font-family="Helvetica" font-size="13">',
           f'<rect x="0" y="0" width="{W}" height="{H}" fill="#1f5f3a" stroke="#000"/>']
    color = {"GND": "#d9b44a", "SENSE": "#e8d07a"}
    for (x0, y0, x1, y1), (_, net) in zip(regions, rects):
        out.append(f'<rect x="{x0 * s:.2f}" y="{(BOARD_H - y1) * s:.2f}" width="{(x1 - x0) * s:.2f}" '
                   f'height="{(y1 - y0) * s:.2f}" fill="{color[net]}"/>')
    for x, y in flashes:
        out.append(f'<circle cx="{x * s:.2f}" cy="{(BOARD_H - y) * s:.2f}" r="{PAD_D / 2 * s:.2f}" fill="#c9a23a" stroke="#000" stroke-width="0.5"/>')
        out.append(f'<circle cx="{x * s:.2f}" cy="{(BOARD_H - y) * s:.2f}" r="{DRILL_D / 2 * s:.2f}" fill="#fff"/>')
    out.append(f'<text x="{PAD_GND[0] * s + 16:.0f}" y="{(BOARD_H - PAD_GND[1]) * s + 5:.0f}">GND</text>')
    out.append(f'<text x="{PAD_SENSE[0] * s + 16:.0f}" y="{(BOARD_H - PAD_SENSE[1]) * s + 5:.0f}">SENSE (GPIO10)</text>')
    out.append(f'<text x="0" y="{H + 25:.0f}">{NAME}: {BOARD_W:g} x {BOARD_H:g} mm, '
               f'fingers {FINGER} mm / gap {GAP} mm, top view</text>')
    out.append("</svg>")
    with open(path, "w") as f:
        f.write("\n".join(out))


if __name__ == "__main__":
    fingers = generate()
    regions, flashes = parse_top_copper()
    gap = check(regions)
    preview(regions, flashes, os.path.join(HERE, "preview.svg"))
    print(f"{fingers} fingers, min copper gap between nets {gap:.3f} mm, files in {OUT}")

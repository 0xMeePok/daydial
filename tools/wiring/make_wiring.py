"""Draws the breadboard wiring diagram: docs/wiring.svg (and wiring.png via render.sh).

The connections are defined once in WIRES / PARTS below; the table on the
right of the picture is generated from the same list.
"""
import math
import os

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "..", "docs", "wiring.svg")

P = 32                 # hole pitch in px (2.54 mm)
X0 = 300               # x of column 1
BT = 560               # top edge of the breadboard
W, H = 2200, 1330

# ---- breadboard geometry ---------------------------------------------------
Y_TM = BT + 26          # top rail, "-" row
Y_TP = Y_TM + P         # top rail, "+" row
Y_NUM_T = Y_TP + 44     # column numbers (top)
Y = {}
Y["j"] = Y_NUM_T + 30
for k, r in enumerate("jihgf"):
    Y[r] = Y["j"] + k * P
Y["e"] = Y["f"] + 3 * P
for k, r in enumerate("edcba"):
    Y[r] = Y["e"] + k * P
Y_NUM_B = Y["a"] + 30
Y_BM = Y_NUM_B + 44     # bottom rail, "-" row
Y_BP = Y_BM + P         # bottom rail, "+" row
BB = Y_BP + 26          # bottom edge
BL, BR = X0 - 1.3 * P, X0 + 29 * P + 1.3 * P
RAIL_COLS = [c for g in range(5) for c in range(2 + 6 * g, 7 + 6 * g)]  # 5 groups of 5


def x(col):
    return X0 + (col - 1) * P


def hole(spec):
    """'15a' -> (x, y); '+B27' / '-B3' -> bottom rail hole under column."""
    if spec[0] in "+-":
        row = Y_BP if spec[0] == "+" else Y_BM
        return x(int(spec[2:])), row
    return x(int(spec[:-1])), Y[spec[-1]]


# ---- what connects where -----------------------------------------------------
ESP_TOP = ["VIN", "GND", "D13", "D12", "D14", "D27", "D26", "D25", "D33", "D32", "D35", "D34", "VN", "VP", "EN"]
ESP_BOT = ["3V3", "GND", "D15", "D2", "D4", "D16", "D17", "D5", "D18", "D19", "D21", "RX0", "TX0", "D22", "D23"]
DISPLAY = ["RST", "CS", "DC", "SDA", "SCL", "GND", "VCC"]  # pins in row j, columns 24-30
DISPLAY_COL0 = 24

RED, BLACK = "#e53935", "#262626"
# (number, from, to, colour, from label, to label, purpose)
WIRES = [
    (1, "1a", "+B2", RED, "ESP32 3V3", "", "3.3 V to the + rail"),
    (2, "2a", "-B3", BLACK, "ESP32 GND", "", "ground to the – rail"),
    (3, "+B30", "30a", RED, "", "3.3 V hub", "3.3 V to column 30"),
    (4, "-B29", "29a", BLACK, "", "ground hub", "ground to column 29"),
    (5, "30e", "30g", RED, "3.3 V hub", "display VCC", "display power"),
    (6, "29e", "29g", BLACK, "ground hub", "display GND", "display ground"),
    (7, "15a", "27g", "#1e88e5", "ESP32 D23", "display SDA", "SPI data (MOSI)"),
    (8, "9a", "28g", "#f2c200", "ESP32 D18", "display SCL", "SPI clock"),
    (9, "11a", "25g", "#fb8c00", "ESP32 D21", "display CS", "chip select"),
    (10, "10a", "26g", "#43a047", "ESP32 D19", "display DC", "data / command"),
    (11, "14a", "24g", "#8e24aa", "ESP32 D22", "display RST", "reset"),
    (12, "10h", "21h", "#00a3b4", "ESP32 D32", "column 21", "lies flat under the ESP32"),
    (13, "21f", "25a", "#00a3b4", "column 21", "sensor junction", "light reading (GPIO32)"),
]
UNDER_BOARD = {12}  # drawn dashed: a low-profile wire under the ESP32
USED_PINS = {"3V3", "GND", "D18", "D19", "D21", "D22", "D23"}
USED_TOP = {"D32"}
# Bezier bends (dx1, dy1, dx2, dy2) relative to the two ends, tuned by eye.
BENDS = {
    1: (0, 40, 0, -40), 2: (0, 34, 0, -30),
    3: (0, -20, 0, 20), 4: (0, -20, 0, 20),
    5: (16, -30, 16, 30), 6: (-16, -30, -16, 30),
    8: (40, 150, -150, 230), 10: (40, 135, -150, 220), 9: (40, 120, -150, 210),
    11: (40, 105, -150, 200), 7: (40, 90, -120, 230),
    12: (0, 0, 0, 0), 13: (20, 80, -40, -150),
}
BADGE_T = {n: 0.5 for n in range(1, 14)}
BADGE_T.update({12: 0.42, 13: 0.45})
BADGE_T.update({7: 0.14, 8: 0.14, 9: 0.14, 10: 0.14, 11: 0.14})


def esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def text(x_, y_, s, size=14, fill="#333", anchor="middle", weight=400, family="Helvetica Neue, Helvetica, Arial, sans-serif", extra=""):
    return (f'<text x="{x_:.1f}" y="{y_:.1f}" font-size="{size}" fill="{fill}" text-anchor="{anchor}" '
            f'font-weight="{weight}" font-family="{family}" {extra}>{esc(s)}</text>')


def breadboard():
    o = [f'<rect x="{BL}" y="{BT}" width="{BR - BL}" height="{BB - BT}" rx="10" fill="#f3f2ee" stroke="#d6d4cc" stroke-width="2"/>']
    # rail stripes and signs
    for ytop, ybot in ((Y_TM, Y_TP), (Y_BM, Y_BP)):
        o.append(f'<line x1="{BL + 20}" y1="{ytop - 17}" x2="{BR - 20}" y2="{ytop - 17}" stroke="#4a90d9" stroke-width="3"/>')
        o.append(f'<line x1="{BL + 20}" y1="{ybot + 17}" x2="{BR - 20}" y2="{ybot + 17}" stroke="#e0464a" stroke-width="3"/>')
        for xx in (BL + 18, BR - 18):
            o.append(text(xx, ytop + 6, "–", 22, "#4a90d9", weight=700))
            o.append(text(xx, ybot + 7, "+", 22, "#e0464a", weight=700))
        for c in RAIL_COLS:
            for yy in (ytop, ybot):
                o.append(hole_svg(x(c), yy))
    # trench
    yt = (Y["f"] + Y["e"]) / 2
    o.append(f'<rect x="{BL + 6}" y="{yt - 9}" width="{BR - BL - 12}" height="18" fill="#e4e2da"/>')
    # column numbers and row letters
    for c in range(1, 31):
        if c == 1 or c % 5 == 0:
            o.append(text(x(c), Y_NUM_T + 5, str(c), 13, "#8a877c"))
            o.append(text(x(c), Y_NUM_B + 5, str(c), 13, "#8a877c"))
    for r in "jihgfedcba":
        o.append(text(BL + 16, Y[r] + 5, r, 14, "#8a877c"))
        o.append(text(BR - 16, Y[r] + 5, r, 14, "#8a877c"))
        for c in range(1, 31):
            o.append(hole_svg(x(c), Y[r]))
    return o


def hole_svg(cx, cy, fill="#55534c"):
    return f'<rect x="{cx - 5.5}" y="{cy - 5.5}" width="11" height="11" rx="2" fill="{fill}"/>'


def callout(px, py, tx, ty, title, sub):
    return (f'<path d="M{px},{py} L{tx},{ty - 30}" stroke="#7a776d" stroke-width="1.5" fill="none" stroke-dasharray="4 3"/>'
            f'<circle cx="{px}" cy="{py}" r="3" fill="#7a776d"/>'
            + text(tx, ty, title, 16, "#222", weight=700) + text(tx, ty + 20, sub, 14, "#555"))


def esp32():
    o = []
    left, right = x(1) - 0.9 * P - 30, x(15) + 2.6 * P
    top, bot = Y["j"] - 0.75 * P, Y["b"] + 0.7 * P
    # USB-C sticking out on the left
    o.append(f'<rect x="{left - 46}" y="{(top + bot) / 2 - 30}" width="70" height="60" rx="9" fill="#b9bcc0" stroke="#8a8d92" stroke-width="2"/>')
    o.append(f'<rect x="{left}" y="{top}" width="{right - left}" height="{bot - top}" rx="12" fill="#1d1f22" opacity="0.94"/>')
    # ESP-WROOM-32 module + antenna
    mx = x(9) - 10
    o.append(f'<rect x="{mx}" y="{Y["h"] - 6}" width="{right - mx - 16}" height="{Y["c"] - Y["h"] + 12}" rx="6" fill="#2a2c30" stroke="#3b3e44"/>')
    o.append(f'<rect x="{mx + 14}" y="{Y["h"] + 10}" width="{x(14) - mx - 30}" height="{Y["c"] - Y["h"] - 20}" rx="5" fill="#a9adb3"/>')
    o.append(text(mx + 14 + (x(14) - mx - 30) / 2, (Y["h"] + Y["c"]) / 2 - 8, "ESP32", 30, "#3a3d42", weight=700))
    o.append(text(mx + 14 + (x(14) - mx - 30) / 2, (Y["h"] + Y["c"]) / 2 + 22, "WROOM-32", 16, "#3a3d42", weight=600))
    o.append(text((left + mx) / 2 - 10, (top + bot) / 2 + 6, "ESP32 DevKit (30-pin)", 17, "#d7d9dc", weight=600))
    o.append(text((left + mx) / 2 - 10, (top + bot) / 2 + 30, "covers rows b–j", 14, "#9ea2a8"))
    # header pins
    used = USED_PINS
    for i, name in enumerate(ESP_TOP):
        cx = x(i + 1)
        hot = name in USED_TOP
        o.append(f'<circle cx="{cx}" cy="{Y["j"]}" r="{7.5 if hot else 7}" fill="{"#f0c75e" if hot else "#6f7277"}"/>')
        o.append(text(cx, Y["j"] + 25, name, 11.5, "#ffffff" if hot else "#8e9298", weight=700 if hot else 600))
    for i, name in enumerate(ESP_BOT):
        cx = x(i + 1)
        hot = name in used and not (name == "GND" and i != 1)
        o.append(f'<circle cx="{cx}" cy="{Y["b"]}" r="7.5" fill="{"#f0c75e" if hot else "#6f7277"}"/>')
        o.append(text(cx, Y["b"] - 16, name, 11.5, "#ffffff" if hot else "#8e9298", weight=700 if hot else 600))
    o.append(text(x(5), Y["j"] + 48, "top header: rows f–i are under the board", 13, "#7f848a", extra='font-style="italic"'))
    return o


def display():
    o = []
    cx = x(DISPLAY_COL0 + 3)
    r = 170  # drawn smaller than real life so it does not hide the board
    tab_top = Y["j"] - 62
    cy = tab_top - r + 40
    o.append(f'<g opacity="0.95">')
    o.append(f'<rect x="{x(DISPLAY_COL0) - 26}" y="{tab_top}" width="{6 * P + 52}" height="{Y["j"] - tab_top + 20}" rx="12" fill="#1f4fa8"/>')
    o.append(f'<circle cx="{cx}" cy="{cy}" r="{r}" fill="#1f4fa8"/>')
    o.append(f'<circle cx="{cx}" cy="{cy}" r="{r - 20}" fill="#0c0d10" stroke="#2c2f36" stroke-width="3"/>')
    o.append('</g>')
    o.append(text(cx, cy - 14, "GC9A01", 28, "#d9dce2", weight=700))
    o.append(text(cx, cy + 16, "1.28\" round TFT, 240×240", 16, "#aab0ba"))
    o.append(text(cx, cy + 42, "no backlight (BLK) pin", 14, "#7d8591", extra='font-style="italic"'))
    for i, name in enumerate(DISPLAY):
        px = x(DISPLAY_COL0 + i)
        o.append(text(px, Y["j"] - 26, name, 12.5, "#ffffff", weight=700))
        o.append(f'<circle cx="{px}" cy="{Y["j"]}" r="7.5" fill="#f0c75e"/>')
    o.append(text(cx - r - 16, cy - 40, "display pins:", 15, "#555", anchor="end", weight=700))
    o.append(text(cx - r - 16, cy - 18, "row j, columns 24–30", 15, "#555", anchor="end"))
    o.append(text(cx - r - 16, cy + 4, "(screen hangs over", 15, "#777", anchor="end", extra='font-style="italic"'))
    o.append(text(cx - r - 16, cy + 24, "the top rail)", 15, "#777", anchor="end", extra='font-style="italic"'))
    return o


def parts():
    o = []
    # 10 kOhm resistor lying flat: 25d to 29d
    (x1, y1), (x2, y2) = hole("25d"), hole("29d")
    o.append(f'<path d="M{x1},{y1} v-10 H{x2} v10" stroke="#9a9a9a" stroke-width="3" fill="none"/>')
    mx = (x1 + x2) / 2
    o.append(f'<rect x="{mx - 30}" y="{y1 - 21}" width="60" height="22" rx="8" fill="#d9b98c" stroke="#a88c63" stroke-width="1.5"/>')
    for k, col in enumerate(("#8b5a2b", "#111", "#f28c28", "#c9a227")):  # brown black orange gold
        o.append(f'<rect x="{mx - 20 + k * 11}" y="{y1 - 21}" width="5" height="22" fill="{col}"/>')
    o.append(f'<circle cx="{x1}" cy="{y1}" r="5" fill="#9a9a9a"/><circle cx="{x2}" cy="{y2}" r="5" fill="#9a9a9a"/>')
    o.append(callout(mx + 30, y1 - 10, x(30) + 120, Y["d"] + 70, "10 kΩ resistor", "25d to 29d"))
    # photoresistor: 25b to 30b
    (a1, b1), (a2, b2) = hole("25b"), hole("30b")
    lx, ly = (a1 + a2) / 2, b1 - 2
    o.append(f'<path d="M{a1},{b1} Q{a1 + 20},{ly - 12} {lx - 20},{ly} M{a2},{b2} Q{a2 - 20},{ly - 12} {lx + 20},{ly}" stroke="#9a9a9a" stroke-width="3" fill="none"/>')
    o.append(f'<circle cx="{lx}" cy="{ly}" r="21" fill="#e8a33c" stroke="#b5791f" stroke-width="2"/>')
    o.append(f'<path d="M{lx - 13},{ly - 5} h6 v10 h6 v-10 h6 v10 h6" stroke="#7a3d0a" stroke-width="2.5" fill="none"/>')
    o.append(f'<circle cx="{a1}" cy="{b1}" r="5" fill="#9a9a9a"/><circle cx="{a2}" cy="{b2}" r="5" fill="#9a9a9a"/>')
    o.append(callout(lx + 18, ly + 10, x(30) + 120, Y["a"] + 80, "photoresistor", "25b to 30b"))
    return o


def wires():
    o = []
    for n, a, b, color, *_ in WIRES:
        (x1, y1), (x2, y2) = hole(a), hole(b)
        dx1, dy1, dx2, dy2 = BENDS[n]
        d = f"M{x1},{y1} C{x1 + dx1},{y1 + dy1} {x2 + dx2},{y2 + dy2} {x2},{y2}"
        outline = "#000" if color != BLACK else "#777"
        dash = ' stroke-dasharray="10 7"' if n in UNDER_BOARD else ""
        o.append(f'<path d="{d}" stroke="{outline}" stroke-opacity="0.35" stroke-width="9" fill="none" stroke-linecap="round"{dash}/>')
        o.append(f'<path d="{d}" stroke="{color}" stroke-width="6" fill="none" stroke-linecap="round"{dash}/>')
        for px, py in ((x1, y1), (x2, y2)):
            o.append(f'<circle cx="{px}" cy="{py}" r="6.5" fill="{color}" stroke="#fff" stroke-width="2"/>')
    return o


def badges():
    o = []
    for n, a, b, color, *_ in WIRES:
        (x1, y1), (x2, y2) = hole(a), hole(b)
        dx1, dy1, dx2, dy2 = BENDS[n]
        bx, by = bezier((x1, y1), (x1 + dx1, y1 + dy1), (x2 + dx2, y2 + dy2), (x2, y2), BADGE_T[n])
        o.append(f'<circle cx="{bx}" cy="{by}" r="12" fill="#fff" stroke="{color}" stroke-width="3"/>')
        o.append(text(bx, by + 5, str(n), 14, "#222", weight=700))
    return o


def bezier(p0, p1, p2, p3, t):
    u = 1 - t
    bx = u ** 3 * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t ** 3 * p3[0]
    by = u ** 3 * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t ** 3 * p3[1]
    return bx, by


def schematic():
    """Light-sensor divider drawn as a schematic, top left."""
    o = []
    bx, by, bw, bh = 60, 150, 520, 330
    o.append(f'<rect x="{bx}" y="{by}" width="{bw}" height="{bh}" rx="12" fill="#fff" stroke="#e2e0d8"/>')
    o.append(text(bx + 24, by + 38, "Light sensor circuit", 20, "#222", anchor="start", weight=700))
    lx = bx + 120
    top, mid, bot = by + 80, by + 190, by + 300
    o.append(text(lx, top - 8, "3V3 (+ rail)", 15, "#e53935", weight=700))
    o.append(f'<line x1="{lx}" y1="{top}" x2="{lx}" y2="{top + 20}" stroke="#333" stroke-width="2.5"/>')
    # photoresistor symbol: box with arrows
    o.append(f'<rect x="{lx - 12}" y="{top + 20}" width="24" height="64" fill="#fff" stroke="#333" stroke-width="2.5"/>')
    for k in (0, 18):
        o.append(f'<path d="M{lx - 46},{top + 26 + k} l22,12 m-8,-1 l8,1 l-4,-7" stroke="#e8a33c" stroke-width="2.5" fill="none"/>')
    o.append(text(lx + 22, top + 56, "photoresistor", 15, "#333", anchor="start"))
    o.append(f'<line x1="{lx}" y1="{top + 84}" x2="{lx}" y2="{mid + 6}" stroke="#333" stroke-width="2.5"/>')
    o.append(f'<circle cx="{lx}" cy="{mid}" r="5" fill="#333"/>')
    o.append(f'<line x1="{lx}" y1="{mid}" x2="{lx + 120}" y2="{mid}" stroke="#00a3b4" stroke-width="3"/>')
    o.append(text(lx + 128, mid + 5, "GPIO32 (D32)", 15, "#00808d", anchor="start", weight=700))
    o.append(f'<line x1="{lx}" y1="{mid}" x2="{lx}" y2="{mid + 16}" stroke="#333" stroke-width="2.5"/>')
    o.append(f'<rect x="{lx - 12}" y="{mid + 16}" width="24" height="64" fill="#fff" stroke="#333" stroke-width="2.5"/>')
    o.append(text(lx + 22, mid + 54, "10 kΩ", 15, "#333", anchor="start"))
    o.append(f'<line x1="{lx}" y1="{mid + 80}" x2="{lx}" y2="{bot}" stroke="#333" stroke-width="2.5"/>')
    o.append(f'<path d="M{lx - 16},{bot} h32 M{lx - 10},{bot + 6} h20 M{lx - 4},{bot + 12} h8" stroke="#333" stroke-width="2.5"/>')
    o.append(text(lx + 26, bot + 8, "GND (– rail)", 15, "#333", anchor="start", weight=700))
    notes = ["More light → lower LDR", "resistance → higher", "voltage on GPIO32 →", "brighter screen."]
    for k, line in enumerate(notes):
        o.append(text(bx + bw - 24, top + 140 + k * 22, line, 14, "#666", anchor="end"))
    return o


def hole_name(spec):
    if spec[0] in "+-":
        return f"{spec[0]} rail (bottom)"
    return spec


def table():
    o = []
    tx, ty = BR + 200, 120
    o.append(text(tx, ty, "Jumper wires", 26, "#222", anchor="start", weight=700))
    ty += 40
    head = ["#", "From", "", "To", "", "Signal"]
    cols = [tx, tx + 66, tx + 128, tx + 272, tx + 334, tx + 482]
    for c, h in zip(cols, head):
        o.append(text(c, ty, h, 14, "#888", anchor="start", weight=700))
    ty += 12
    for n, a, b, color, la, lb, purpose in WIRES:
        ty += 44
        o.append(f'<line x1="{tx}" y1="{ty - 29}" x2="{tx + 690}" y2="{ty - 29}" stroke="#e6e4de"/>')
        o.append(f'<circle cx="{tx + 11}" cy="{ty - 6}" r="12" fill="#fff" stroke="{color}" stroke-width="3"/>')
        o.append(text(tx + 11, ty - 1, str(n), 13, "#222", weight=700))
        for spec, label, c_hole, c_label in ((a, la, cols[1], cols[2]), (b, lb, cols[3], cols[4])):
            if spec[0] in "+-":
                o.append(text(c_hole, ty, ("+" if spec[0] == "+" else "–") + " rail", 17, "#222", anchor="start", weight=700))
                o.append(text(c_label, ty, "bottom rail", 14, "#666", anchor="start"))
            else:
                o.append(text(c_hole, ty, spec, 17, "#222", anchor="start", weight=700))
                o.append(text(c_label, ty, label, 14, "#666", anchor="start"))
        o.append(text(cols[5], ty, purpose, 14, "#444", anchor="start"))
        o.append(f'<line x1="{tx + 34}" y1="{ty - 6}" x2="{tx + 52}" y2="{ty - 6}" stroke="{color}" stroke-width="6" stroke-linecap="round"/>')
    ty += 50
    o.append(text(tx, ty, "Parts on the board", 22, "#222", anchor="start", weight=700))
    rows = [
        ("Display", "7 pins in row j, columns 24–30 (RST 24 … VCC 30)"),
        ("Photoresistor", "legs in 25b and 30b (either way round)"),
        ("10 kΩ resistor", "legs in 25d and 29d (either way round)"),
        ("ESP32", "bottom header in row b, columns 1–15 (3V3 = column 1)"),
    ]
    for k, (a, b) in enumerate(rows):
        ty += 32
        o.append(text(tx, ty, a, 16, "#222", anchor="start", weight=700))
        o.append(text(tx + 150, ty, b, 15, "#444", anchor="start"))
    ty += 50
    o.append(text(tx, ty, "Good to know", 22, "#222", anchor="start", weight=700))
    notes = [
        "Each ESP32 wire goes in row a of that pin's column: the",
        "board covers rows b–j, so row a is the only free hole.",
        "Wire 12 is the exception: a short flat wire (a pre-cut",
        "breadboard jumper, or insulated solid wire bent flat)",
        "lying under the ESP32. Lift the ESP32 out, put wire 12",
        "in 10h and 21h, then press the ESP32 back in over it.",
        "(Any free column past the end of the ESP32 works.)",
        "Display wires can use any free hole in rows f–i of the",
        "display's column; the picture uses row g.",
        "Bottom columns 29 and 30 act as ground and 3.3 V hubs.",
        "Both rails used are the bottom ones. If your rail's line",
        "has a break in the middle, bridge the two halves.",
        "Column 25 (bottom) joins the sensor, the resistor and",
        "wire 13, which brings D32 over from column 21.",
    ]
    for line in notes:
        ty += 24
        o.append(text(tx, ty, line, 15, "#444", anchor="start"))
    return o


def main():
    parts_svg = []
    parts_svg.append(f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}">')
    parts_svg.append(f'<rect width="{W}" height="{H}" fill="#fbfaf7"/>')
    parts_svg.append(text(60, 70, "DayDial wiring", 36, "#1b1b1b", anchor="start", weight=700))
    parts_svg.append(text(60, 102, "ESP32 DevKit 30-pin  ·  GC9A01 1.28\" round display  ·  photoresistor + 10 kΩ", 18, "#666", anchor="start"))
    parts_svg += breadboard()
    parts_svg += esp32()
    parts_svg += display()
    parts_svg += wires()
    parts_svg += parts()
    parts_svg += badges()
    parts_svg += table()
    parts_svg += schematic()
    parts_svg.append("</svg>")
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", encoding="utf-8") as f:
        f.write("\n".join(parts_svg))
    print("wrote", os.path.normpath(OUT))


if __name__ == "__main__":
    main()

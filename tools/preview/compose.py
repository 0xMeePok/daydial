"""Turns the preview's PPM frames into round PNGs and one contact sheet.

Usage: python3 compose.py out/ ../../docs/ui-preview.png   (needs Pillow)
"""
import glob
import os
import sys

from PIL import Image, ImageDraw, ImageFont

SCALE = 2
BEZEL = (28, 30, 34)
PAGE = (246, 246, 243)


def round_face(ppm_path, night=False):
    img = Image.open(ppm_path).convert("RGB")
    if night:  # what the software dimming does in a dim room (~20 %)
        img = img.point(lambda v: int(v * 0.2))
    img = img.resize((240 * SCALE, 240 * SCALE), Image.NEAREST)
    size = 240 * SCALE + 24
    face = Image.new("RGB", (size, size), PAGE)
    d = ImageDraw.Draw(face)
    d.ellipse([0, 0, size - 1, size - 1], fill=BEZEL)
    mask = Image.new("L", img.size, 0)
    ImageDraw.Draw(mask).ellipse([0, 0, img.size[0] - 1, img.size[1] - 1], fill=255)
    face.paste(img, (12, 12), mask)
    return face


def label_font(size):
    for path in ("/System/Library/Fonts/Helvetica.ttc", "/System/Library/Fonts/SFNS.ttf"):
        if os.path.exists(path):
            return ImageFont.truetype(path, size)
    return ImageFont.load_default()


def main():
    src, sheet_path = sys.argv[1], sys.argv[2]
    frames = sorted(glob.glob(os.path.join(src, "*.ppm")))
    picks = [
        ("01-afternoon-24h.ppm", "Afternoon (24 h)", False),
        ("08-tomorrow.ppm", "6 s later: tomorrow", False),
        ("09-markets.ppm", "6 s later: markets", False),
        ("01-afternoon-24h.ppm", "Same, dim room (auto-dimmed)", True),
        ("03-evening-done.ppm", "Evening, day finished", False),
        ("04-alarm-ringing.ppm", "Alarm ringing", False),
        ("06-calendar-error.ppm", "Calendar error", False),

        ("07-setup.ppm", "First-time setup", False),
    ]
    for f in frames:
        round_face(f).save(f[:-4] + ".png")

    tile = 240 * SCALE + 24
    cols, rows = 4, 2
    pad, label_h = 36, 54
    sheet = Image.new("RGB", (cols * tile + (cols + 1) * pad, rows * (tile + label_h) + (rows + 1) * pad), PAGE)
    d = ImageDraw.Draw(sheet)
    font = label_font(26)
    for i, (name, label, night) in enumerate(picks):
        x = pad + (i % cols) * (tile + pad)
        y = pad + (i // cols) * (tile + label_h + pad)
        sheet.paste(round_face(os.path.join(src, name), night), (x, y))
        w = d.textlength(label, font=font)
        d.text((x + (tile - w) / 2, y + tile + 14), label, fill=(60, 60, 60), font=font)
    sheet.save(sheet_path, optimize=True)
    print("wrote", sheet_path)


if __name__ == "__main__":
    main()

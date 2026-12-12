"""make_test_frames.py -- generate 3 flat, round-safe 368x368 test frames for the
badge speed pass. Distinct + obviously flat so on-screen it doubles as a mini
presence demo. PNG in; the e87 lib re-encodes to JPEG under the 14KB cap.
"""
import sys
sys.path.insert(0, r"C:\Users\<user>\r09lib")  # PIL lives here

from PIL import Image, ImageDraw, ImageFont

D = 368
CX = CY = D // 2
R = int(D * 0.44)  # inscribed-circle-safe ring radius

FRAMES = [
    ("pm_idle.png",  (40, 90, 160),  "IDLE"),   # dim blue
    ("pm_think.png", (210, 150, 20), "..."),    # amber
    ("pm_ship.png",  (40, 160, 70),  "SHIP"),   # green
]


def _font(size: int):
    for name in ("arialbd.ttf", "arial.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            continue
    return ImageFont.load_default()


for fname, colour, label in FRAMES:
    img = Image.new("RGB", (D, D), (0, 0, 0))
    dr = ImageDraw.Draw(img)
    # thick bold ring, well inside the inscribed circle
    dr.ellipse([CX - R, CY - R, CX + R, CY + R], outline=colour, width=26)
    f = _font(96 if len(label) <= 4 else 120)
    tb = dr.textbbox((0, 0), label, font=f)
    tw, th = tb[2] - tb[0], tb[3] - tb[1]
    dr.text((CX - tw / 2 - tb[0], CY - th / 2 - tb[1]), label, fill=colour, font=f)
    path = r"C:\Users\<user>\\" + fname
    img.save(path)
    print("wrote", path)

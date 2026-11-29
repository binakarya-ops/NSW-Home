"""The album viewer's sharpness (issue #26), for tools/albumsharp_test.sh.
  make <png> <w> <h>                 a capture of fine text and one-pixel lines
  psnr <frame> <source> [min_db] [x0]  the frame against the source, pixel for pixel
                                     (from the source's column x0: a 16:9 screen shows
                                     the middle of a wider capture)
  ratio <frame> <source> <x0> <y0> <x1> <y1> [min_db]
                                     a box of the frame against the source reduced
                                     to it with a good filter (a downscaled view)
"""
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont


def make(path, w, h):
    im = Image.new("RGB", (w, h), (24, 26, 30))
    d = ImageDraw.Draw(im)
    rng = np.random.default_rng(26)
    try:
        f = ImageFont.truetype("arial.ttf", 13)
    except OSError:
        f = ImageFont.load_default()
    for y in range(0, h, 18):
        x = 4 + (y // 18) % 7
        d.text((x, y), "The quick brown fox 0123456789 jumps over THE LAZY DOG ilI1|/ " * 6, fill=(235, 235, 235), font=f)
    for x in range(w // 2, w // 2 + 200, 2):
        d.line([(x, 0), (x, h - 1)], fill=(255, 64, 64))
    a = np.asarray(im).copy()
    a[h // 3:h // 3 + 120, 40:240] = rng.integers(0, 256, (120, 200, 3), dtype=np.uint8)
    Image.fromarray(a).save(path)


def psnr(a, b):
    mse = np.mean((a.astype(np.float64) - b.astype(np.float64)) ** 2)
    return 99.0 if mse == 0 else 10 * np.log10(255.0 ** 2 / mse)


def load(p):
    return np.asarray(Image.open(p).convert("RGB"))


def main():
    cmd = sys.argv[1]
    if cmd == "make":
        make(sys.argv[2], int(sys.argv[3]), int(sys.argv[4]))
        return 0
    frame, src = load(sys.argv[2]), load(sys.argv[3])
    if cmd == "psnr":
        lim = float(sys.argv[4]) if len(sys.argv) > 4 else 40.0
        if len(sys.argv) > 5:
            x0 = int(sys.argv[5])
            src = src[:, x0:x0 + frame.shape[1]]
        if frame.shape != src.shape:
            print(f"  sizes differ: {frame.shape} {src.shape}")
            return 1
        v = psnr(frame, src)
    else:
        x0, y0, x1, y1 = map(int, sys.argv[4:8])
        lim = float(sys.argv[8]) if len(sys.argv) > 8 else 28.0
        box = frame[y0:y1, x0:x1]
        ref = np.asarray(Image.fromarray(src).resize((x1 - x0, y1 - y0), Image.LANCZOS))
        v = psnr(box, ref)
    print(f"  PSNR {v:.2f} dB (at least {lim})")
    return 0 if v >= lim else 1


sys.exit(main())

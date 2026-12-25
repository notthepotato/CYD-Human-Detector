#!/usr/bin/env python3
"""Renders the README screenshots and animation with the firmware's own drawing code.

    pip install pillow qrcode
    python3 tools/render_screens.py

Needs a C++ compiler (g++ or clang++) and the Adafruit GFX library that PlatformIO downloads
(build the firmware once first). Writes PNGs and radar.gif to docs/images/.
"""
import glob
import os
import shutil
import subprocess
import sys
import tempfile

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "docs", "images")
SCALE = 2


def find_gfx():
    for path in glob.glob(os.path.join(ROOT, ".pio", "libdeps", "*", "Adafruit GFX Library")):
        return path
    sys.exit("Adafruit GFX Library not found: build the firmware once (pio run) first")


def write_qr(path, text):
    import qrcode

    q = qrcode.QRCode(border=0, error_correction=qrcode.constants.ERROR_CORRECT_L)
    q.add_data(text)
    q.make(fit=True)
    with open(path, "w") as f:
        for row in q.get_matrix():
            f.write("".join("1" if m else "0" for m in row) + "\n")


def main():
    gfx = find_gfx()
    work = tempfile.mkdtemp(prefix="cyd-render-")
    try:
        exe = os.path.join(work, "render")
        sources = ["tools/render_screens.cpp", "src/radar_view.cpp", "src/ui.cpp", "src/canvas8.cpp",
                   "src/settings.cpp", "src/tracker.cpp", "src/detector.cpp", "src/calibration.cpp",
                   "src/field_cal.cpp"]
        compiler = shutil.which("g++") or shutil.which("clang++")
        subprocess.check_call([compiler, "-std=c++17", "-O2", "-DPROGMEM=", "-Iinclude", "-Itools/host_stubs", "-I" + gfx, "-o", exe]
                              + sources, cwd=ROOT)
        frames = os.path.join(work, "frames")
        os.makedirs(frames)
        write_qr(os.path.join(frames, "qr.txt"), "WIFI:T:WPA;S:HumanDetector-3F2A;P:k7mvq2xa;;")
        write_qr(os.path.join(frames, "qr-web.txt"), "http://192.168.1.57/?key=k7mvq2xa")
        subprocess.check_call([exe, frames])
        os.makedirs(OUT, exist_ok=True)

        anim = []
        for path in sorted(glob.glob(os.path.join(frames, "*.ppm"))):
            name = os.path.splitext(os.path.basename(path))[0]
            img = Image.open(path).convert("RGB")
            if name.startswith("anim-"):
                anim.append(img)
                continue
            img.resize((img.width * SCALE, img.height * SCALE), Image.NEAREST).save(os.path.join(OUT, name + ".png"))
        if anim:
            # Full size, every frame at 15 fps; a shared palette keeps the file small.
            pal = anim[len(anim) // 2].quantize(colors=64, method=Image.Quantize.MEDIANCUT)
            frames_p = [f.quantize(palette=pal, dither=Image.Dither.NONE) for f in anim]
            frames_p[0].save(os.path.join(OUT, "radar.gif"), save_all=True, append_images=frames_p[1:],
                             duration=67, loop=0, optimize=False, disposal=1)
        print("wrote", OUT)
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    main()

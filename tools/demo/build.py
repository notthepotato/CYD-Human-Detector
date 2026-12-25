#!/usr/bin/env python3
"""Builds the browser demo: the firmware's own screen code in one HTML file.

    pip install qrcode
    python3 tools/demo/build.py [out.html]

Needs Emscripten (emcc) and the Adafruit GFX library that PlatformIO downloads (build the firmware
once first). Writes docs/demo.html unless told otherwise. The copy people use is
human-detector/index.html in github.com/notthepotato/notthepotato.github.io: copy it over again
when the screen, the filters or the demo change.
"""
import glob
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
SOURCES = ["tools/demo/demo.cpp", "src/radar_view.cpp", "src/ui.cpp", "src/canvas8.cpp", "src/settings.cpp",
           "src/tracker.cpp", "src/detector.cpp", "src/calibration.cpp", "src/field_cal.cpp"]


def find_gfx():
    for path in glob.glob(os.path.join(ROOT, ".pio", "libdeps", "*", "Adafruit GFX Library")):
        return path
    sys.exit("Adafruit GFX Library not found: build the firmware once (pio run) first")


def version():
    with open(os.path.join(ROOT, "include", "firmware_image.h")) as f:
        return re.search(r'FW_VERSION\s+"([^"]+)"', f.read()).group(1)


def write_qr(path):
    import qrcode

    with open(path, "w") as f:
        f.write("#pragma once\n#include <stdint.h>\n")
        # At home, the real one opens the detector's own address. This one opens the demo.
        for name, text in (("kDemoQr", "Just a demo: the real detector shows its Wi-Fi here."), ("kDemoWebQr", "https://notthepotato.github.io/human-detector/")):
            q = qrcode.QRCode(border=0, error_correction=qrcode.constants.ERROR_CORRECT_L)
            q.add_data(text)
            q.make(fit=True)
            rows = q.get_matrix()
            f.write("static const int %sSize = %d;\n" % (name, len(rows)))
            f.write("static const uint8_t %s[] = {%s};\n" % (name, ",".join(str(int(m)) for row in rows for m in row)))


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "docs", "demo.html")
    with tempfile.TemporaryDirectory(prefix="cyd-demo-") as work:
        write_qr(os.path.join(work, "demo_qr.h"))
        js = os.path.join(work, "demo.js")
        subprocess.check_call(
            ["emcc", "-std=c++17", "-O2", "-DPROGMEM=", '-DFW_VERSION="%s"' % version(), "-Iinclude",
             "-Itools/host_stubs", "-I" + find_gfx(), "-I" + work, "-fno-exceptions", "-fno-rtti",
             "-sSINGLE_FILE=1", "-sENVIRONMENT=web", "-sINITIAL_MEMORY=33554432", "-sMODULARIZE=1",
             "-sEXPORT_NAME=loadDetector", "-sFILESYSTEM=0", "-o", js] + SOURCES, cwd=ROOT)
        with open(js) as f:
            code = f.read()
    if "</script" in code:
        sys.exit("the compiled code would end the page's script early")
    with open(os.path.join(HERE, "page.html")) as f:
        page = f.read()
    page = page.replace("/*DETECTOR*/", code).replace("{{VERSION}}", version())
    with open(out, "w") as f:
        f.write(page)
    print("wrote %s (%d KB)" % (out, len(page) // 1024))


if __name__ == "__main__":
    main()

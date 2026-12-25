#!/usr/bin/env python3
"""Builds tools/device_sim into /tmp/device_sim (or the path given). Needs g++ and one firmware
build first, for the Arduino core's sources in ~/.platformio."""
import glob
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
CORE = os.path.expanduser("~/.platformio/packages/framework-arduinoespressif32")
IDF = os.path.expanduser("~/.platformio/packages/framework-arduinoespressif32-libs/esp32/include")
OUT = next((a for a in sys.argv[1:] if not a.startswith("-") and not a.isdigit()), "/tmp/device_sim")
PORT = next((a for a in sys.argv[1:] if a.isdigit()), "8080")


def main():
    lib, core = os.path.join(CORE, "libraries"), os.path.join(CORE, "cores", "esp32")
    web, network = os.path.join(lib, "WebServer", "src"), os.path.join(lib, "Network", "src")
    # Copies, so that the sources find shim/Arduino.h rather than the core's own next to them.
    inc = OUT + "_src"
    shutil.rmtree(inc, ignore_errors=True)
    os.makedirs(inc)

    def take(folder, names, sub=""):
        os.makedirs(os.path.join(inc, sub), exist_ok=True)
        return [shutil.copy(os.path.join(folder, n), os.path.join(inc, sub, os.path.basename(n))) for n in names]

    take(network, ["NetworkClient.h", "NetworkServer.h"])
    take(core, ["WString.h", "Print.h", "Printable.h", "Stream.h", "StreamString.h", "Client.h", "Server.h", "IPAddress.h",
                "pgmspace.h", "stdlib_noniso.h", "base64.h", "HEXBuilder.h", "HashBuilder.h"])
    take(os.path.join(core, "libb64"), ["cdecode.h", "cencode.h"], "libb64")
    take(IDF, ["http_parser/include/http_parser.h"] if os.path.exists(os.path.join(IDF, "http_parser/include/http_parser.h"))
         else [os.path.relpath(p, IDF) for p in glob.glob(os.path.join(IDF, "**", "http_parser.h"), recursive=True)[:1]])
    sources = [os.path.join(HERE, "device_sim.cpp"), os.path.join(HERE, "shim", "IPAddress_sim.cpp")]
    sources += [os.path.join(ROOT, "src", n) for n in ("net.cpp", "event_log.cpp", "mqtt.cpp", "mqtt_link.cpp", "settings.cpp", "tracker.cpp", "detector.cpp", "firmware_image.cpp", "update_signature.cpp",
                                                       "calibration.cpp")]
    sources += take(core, ["WString.cpp", "Print.cpp", "Stream.cpp", "base64.cpp", "HEXBuilder.cpp"])
    sources += take(network, ["NetworkClient.cpp", "NetworkServer.cpp"])
    shutil.copytree(web, os.path.join(inc, "web"))
    web = os.path.join(inc, "web")
    sources += [os.path.join(web, n) for n in ("WebServer.cpp", "Parsing.cpp", "detail/mimetable.cpp", "middleware/MiddlewareChain.cpp",
                                               "middleware/AuthenticationMiddleware.cpp", "middleware/CorsMiddleware.cpp",
                                               "middleware/LoggingMiddleware.cpp")]
    c_sources = take(core, ["stdlib_noniso.c", "libb64/cencode.c", "libb64/cdecode.c"])
    flags = ["-g", "-O1", "-w", "-fsanitize=address,undefined", "-DWEB_PORT=" + PORT, "-DWEBSERVER_MAX_POST_ARG_LEN=512", "-DARDUINO=10812", "-DESP32", "-I" + os.path.join(HERE, "shim"), "-I" + inc,
             "-I" + os.path.join(ROOT, "include"), "-I" + web, "-I" + os.path.join(inc, "libb64")]
    objs = []
    for c in c_sources:
        o = os.path.join(inc, os.path.basename(c) + ".o")
        subprocess.check_call(["gcc", "-c", "-include", "stdbool.h"] + flags + ["-o", o, c])
        objs.append(o)
    subprocess.check_call(["g++", "-std=gnu++2a"] + flags + ["-o", OUT] + sources + objs + ["-lpthread", "-lmbedcrypto"])
    print("built", OUT)


if __name__ == "__main__":
    main()

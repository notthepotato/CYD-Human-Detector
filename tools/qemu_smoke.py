#!/usr/bin/env python3
"""Boots the firmware in Espressif's QEMU and walks a pretend person past the radar.

    python3 tools/qemu_smoke.py path/to/qemu-system-xtensa .pio/build/cyd/firmware.factory.bin

QEMU has no screen, touch panel, SD card or Wi-Fi, but it runs the real firmware: start-up,
settings in flash, the radar link (fed RD-03D frames over UART2), the tracker, presence and the
log. Passes if the board starts, asks the radar for 3-target mode, logs an arrival and a
departure, notices the radar going quiet, never crashes, and starts again from its saved settings.
"""
import os
import re
import socket
import struct
import subprocess
import sys
import tempfile
import time


def signed(v):
    return struct.pack("<H", (abs(v) & 0x7FFF) | (0x8000 if v >= 0 else 0))


def frame(targets):
    f = b"\xAA\xFF\x03\x00"
    for i in range(3):
        if i < len(targets):
            x, y, s = targets[i]
            f += signed(x) + signed(y) + signed(s) + struct.pack("<H", 320)
        else:
            f += b"\0" * 8
    return f + b"\x55\xCC"


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def console(qemu, image, commands, after, radar=None):
    """Boots, types `commands` into the USB serial console, waits `after` seconds, then cuts the power.
    `radar(bytes received)` returns what the pretend radar sends next."""
    port, radar_port = free_port(), free_port()
    proc = subprocess.Popen(
        [qemu, "-nographic", "-machine", "esp32", "-m", "4M", "-drive", "file=%s,if=mtd,format=raw" % image,
         "-serial", "tcp:127.0.0.1:%d,server=on,wait=on" % port, "-serial", "null",
         "-serial", "tcp:127.0.0.1:%d,server=on,wait=off" % radar_port if radar else "null", "-monitor", "none"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    for _ in range(100):
        try:
            uart = socket.create_connection(("127.0.0.1", port))
            break
        except OSError:
            time.sleep(0.1)
    uart.settimeout(0.2)
    if radar:
        for _ in range(100):  # its port opens once the console is connected
            try:
                link = socket.create_connection(("127.0.0.1", radar_port))
                break
            except OSError:
                time.sleep(0.1)
        link.settimeout(0.02)
    log = ""

    def read_for(seconds, until=None):
        nonlocal log
        end = time.time() + seconds
        mark = len(log)
        while time.time() < end and not (until and until in log[mark:]):
            try:
                log += uart.recv(4096).decode(errors="replace")
            except socket.timeout:
                pass
            if radar:
                try:
                    link.sendall(radar(link.recv(200)))
                except socket.timeout:
                    link.sendall(radar(b""))

    read_for(25, "Ready.")
    read_for(5)  # the start-up screen
    for c in commands:
        uart.sendall((c + "\n").encode())
        read_for(3, "(end)" if c == "show" else "OK")
    read_for(after)
    proc.kill()  # no clean shutdown, like pulling the plug
    proc.wait(10)
    uart.close()
    return log


CHANGED = {"filter": "max", "theme": "blue", "brightness": "35", "units": "m", "show_raw": "on",
           "zone2": "alert, -100, 50, 100, 300", "distance_offset": "-45", "wifi_ssid": "Field Wifi"}


def boot(qemu, image, seconds, feed):
    port = free_port()
    uart0 = image + ".uart0.log"
    proc = subprocess.Popen(
        [qemu, "-nographic", "-machine", "esp32", "-m", "4M", "-drive", "file=%s,if=mtd,format=raw" % image,
         "-serial", "file:" + uart0, "-serial", "null", "-serial", "tcp:127.0.0.1:%d,server=on,wait=off" % port,
         "-monitor", "none"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    sent = b""
    radar = None
    for _ in range(100):
        try:
            radar = socket.create_connection(("127.0.0.1", port))
            break
        except OSError:
            time.sleep(0.1)
    start = time.time()
    if radar:
        radar.setblocking(False)
    while time.time() - start < seconds:
        t = time.time() - start
        targets = feed(t)
        if radar and targets is not None:
            try:
                radar.sendall(frame(targets))
                sent += radar.recv(1000)
            except (BlockingIOError, OSError):
                pass
        time.sleep(0.1)
    proc.terminate()
    proc.wait(10)
    with open(uart0, errors="replace") as f:
        return f.read(), sent


def walk(t):
    if t < 9:
        return []  # nobody (the board is starting up)
    if t < 19:
        k = (t - 9) / 10
        return [(int(-1500 + 1800 * k), int(5000 - 3200 * k), -60)]  # walks in to about 1.8 m
    if t < 27:
        return []  # gone: "left" after the clear delay
    return None  # radar unplugged


def main():
    qemu, firmware = sys.argv[1], sys.argv[2]
    with open(firmware, "rb") as f:
        data = f.read()
    work = tempfile.mkdtemp(prefix="cyd-qemu-")
    image = os.path.join(work, "flash.bin")
    with open(image, "wb") as f:
        f.write(data + b"\xff" * (4 * 1024 * 1024 - len(data)))

    log, sent = boot(qemu, image, 36, walk)
    print(log)
    problems = []

    def need(pattern, why):
        if not re.search(pattern, log):
            problems.append(why)

    need(r"Human Detector \d+\.\d+\.\d+", "didn't print its version")
    need(r"Ready\.", "didn't finish starting")
    need(r"Radar found", "didn't find the radar")
    need(r",arrived,1,\d+,\d+,0,", "didn't log the arrival")
    need(r",left,0,0,\d+,\d+,", "didn't log the departure")
    need(r"Radar LOST", "didn't notice the radar going quiet")
    if sent.count(bytes.fromhex("fdfcfbfa0200900004030201")) != 2:
        problems.append("didn't ask the radar for 3-target tracking twice (sent %s)" % sent.hex())
    for bad in ("Guru Meditation", "Backtrace:", "abort()", "rst:0xc", "Stack canary", "assert failed"):
        if bad in log:
            problems.append("crashed: " + bad)
    m = re.search(r",left,0,0,(\d+),(\d+),", log)
    if m and not (150 <= int(m.group(1)) <= 200):
        problems.append("closest distance %s cm, expected about 170" % m.group(1))

    # Second start: the settings saved in flash come back, and nothing crashes.
    log2, _ = boot(qemu, image, 10, lambda t: [])
    print(log2)
    if "Ready." not in log2:
        problems.append("didn't start a second time")
    if "Guru Meditation" in log2 or "Backtrace:" in log2:
        problems.append("crashed on the second start")

    # Change settings, cut the power 2 seconds later, and see that they're all there afterwards. (They're
    # saved after 0.6 to 0.8 s, but a busy computer runs the emulator slower than real time.)
    typed = console(qemu, image, ["%s = %s" % kv for kv in CHANGED.items()], 2.0)
    if typed.count("OK") != len(CHANGED):
        problems.append("settings typed over USB weren't all accepted:\n" + typed[-600:])
    kept = console(qemu, image, ["show"], 0.2)
    for key, value in CHANGED.items():
        if "%s = %s" % (key, value) not in kept.replace("\r", ""):
            problems.append("lost after a power cut: %s = %s" % (key, value))
    if "sensitivity = strictest" not in kept:
        problems.append("filter = max didn't set the filters")
    print("Settings after a power cut: %d of %d kept" % (
        sum("%s = %s" % kv in kept.replace("\r", "") for kv in CHANGED.items()), len(CHANGED)))

    # An LD2450 left in single-target mode: it only listens between "start" and "end".
    got = b""

    def ld2450(data):
        nonlocal got
        got += data
        out = b""
        for word, start in ((0xFF, "0400ff000100"), (0x90, "02009000"), (0xFE, "0200fe00")):
            if bytes.fromhex("fdfcfbfa" + start + "04030201") in data:
                out += bytes.fromhex("fdfcfbfa0400%02x01000004030201" % word)
        return out + frame([(300, 2000, 20)])

    said = console(qemu, image, ["ld2450"], 3, ld2450)
    steps = [got.rfind(bytes.fromhex("fdfcfbfa" + s + "04030201")) for s in ("0400ff000100", "02009000", "0200fe00")]
    if "set to track 3 people" not in said or -1 in steps or steps != sorted(steps):
        problems.append("setting up an LD2450 didn't work: %s\n%s" % (got.hex(), said[-400:]))
    else:
        print("LD2450 set to 3 people")
    if "no answer to the LD2450" not in console(qemu, image, ["ld2450"], 3):
        problems.append("didn't say that no LD2450 answered")

    # A battery picked in Heartbeat-Flasher.exe: used on the first start, then wiped, so it can't undo
    # what's changed later.
    text = b"battery = on\nbattery_type = custom\nbattery_divider = 5.7\nbattery_full = 14.6\nbattery_empty = 11.2\n"
    fnv = 2166136261
    for c in text:
        fnv = (fnv ^ c) * 16777619 & 0xFFFFFFFF
    with open(image, "r+b") as f:
        f.seek(0x3D0000)
        f.write(b"CYDHD-SETUP".ljust(16, b"\0") + struct.pack("<II", len(text), fnv) + text)
    first = console(qemu, image, ["show", "battery_full = 13.8"], 2.0).replace("\r", "")
    again = console(qemu, image, ["show"], 0.2).replace("\r", "")
    with open(image, "rb") as f:
        f.seek(0x3D0000)
        wiped = f.read(4096) == b"\xff" * 4096
    if text.decode() not in first.replace("battery_cells = auto\n", "") or "from the flasher loaded" not in first or \
            "battery_full = 13.8" not in again or "theme = blue" not in again or not wiped:
        problems.append("the battery picked in the flasher wasn't used once and wiped:\n" + first[-1500:] + again[-1500:])
    else:
        print("Battery from the flasher: set once")

    # A main loop that stops for good: the board restarts by itself, and says so.
    froze = console(qemu, image, ["freeze"], 75)
    if "froze, restarted by itself" not in froze or "Ready." not in froze.split("Freezing")[-1]:
        problems.append("didn't recover from a freeze:\n" + froze[-600:])
    else:
        print("Recovered from a freeze")

    if problems:
        print("QEMU smoke test FAILED:\n  " + "\n  ".join(problems))
        sys.exit(1)
    print("QEMU smoke test passed")


if __name__ == "__main__":
    main()

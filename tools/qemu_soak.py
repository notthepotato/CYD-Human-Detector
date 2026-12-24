#!/usr/bin/env python3
"""Runs the firmware in Espressif's QEMU for a long time under a worst case, and watches its memory.

    python3 tools/qemu_soak.py path/to/qemu-system-xtensa .pio/build/cyd/firmware.factory.bin [minutes] [log file]

Three people wander, flicker and swap places while the radar link drops bytes, sends junk and
loses power now and then, and settings keep changing. Asks for "status" every 20 seconds. Fails if
it crashes or restarts, if free memory keeps shrinking, or if the main loop ever stalls. The board's
clock runs on the instructions it has run (-icount), not on the PC's clock: otherwise a busy PC that
stops the emulator for a second trips the watchdogs, which looks just like a crash.
"""
import math
import os
import random
import re
import socket
import subprocess
import sys
import tempfile
import time

from qemu_smoke import frame, free_port

STATUS = re.compile(r"running (\d+) s, free memory (\d+) \(lowest (\d+), biggest piece (\d+)\).*?(\d+) so far, (\d+) bad, "
                    r"lost (\d+) times.*?Slowest turn (\d+) ms", re.S)
SETTINGS = ["filter = off", "filter = max", "filter = medium", "theme = blue", "theme = green", "zone1 = ignore, 0, 100, 150, 250",
            "zone1 = off", "units = m", "units = ft", "trails = off", "trails = on", "clutter_filter = on", "smoothing = high",
            "rotation = 180", "rotation = 0", "brightness = 30", "field_of_view = 40", "field_of_view = 60", "nonsense = 5"]


def connect(port):
    for _ in range(100):
        try:
            s = socket.create_connection(("127.0.0.1", port))
            s.setblocking(False)
            return s
        except OSError:
            time.sleep(0.1)
    sys.exit("QEMU didn't start")


def main():
    qemu, firmware = sys.argv[1], sys.argv[2]
    minutes = float(sys.argv[3]) if len(sys.argv) > 3 else 10
    keep = open(sys.argv[4], "w", buffering=1) if len(sys.argv) > 4 else None
    with open(firmware, "rb") as f:
        data = f.read()
    image = os.path.join(tempfile.mkdtemp(prefix="cyd-soak-"), "flash.bin")
    with open(image, "wb") as f:
        f.write(data + b"\xff" * (4 * 1024 * 1024 - len(data)))
    p0, p2 = free_port(), free_port()
    proc = subprocess.Popen(
        [qemu, "-nographic", "-machine", "esp32", "-m", "4M", "-icount", "2", "-drive", "file=%s,if=mtd,format=raw" % image,
         "-serial", "tcp:127.0.0.1:%d,server=on,wait=on" % p0, "-serial", "null",
         "-serial", "tcp:127.0.0.1:%d,server=on,wait=off" % p2, "-monitor", "none"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    usb, radar = connect(p0), connect(p2)
    rng = random.Random(1)
    log, start, next_status, next_setting = "", time.time(), 25, 30
    try:
        while time.time() - start < minutes * 60:
            t = time.time() - start
            people = []
            for i in range(3):
                if rng.random() < 0.12:
                    continue  # flickers
                a = t * (0.11 + 0.05 * i) + i * 2
                people.append((int(1800 * math.sin(a * 1.7) + rng.gauss(0, 60)),
                               int(2600 + 1700 * math.cos(a) + rng.gauss(0, 60)), int(40 * math.sin(a * 3))))
            rng.shuffle(people)
            out = frame(people)
            r = rng.random()
            if r < 0.02:
                out = out[:rng.randrange(30)] + out[rng.randrange(30):]
            elif r < 0.03:
                out = bytes(rng.randrange(256) for _ in range(200))
            if t % 180 > 170:
                out = b""  # unplugged for 10 s every 3 minutes
            try:
                if out:
                    radar.send(out)
                radar.recv(1000)
            except OSError:
                pass
            try:
                if t > next_status:
                    next_status += 20
                    usb.send(b"status\n")
                if t > next_setting:
                    next_setting += 7
                    usb.send(rng.choice(SETTINGS).encode() + b"\n")
                new = usb.recv(65536).decode(errors="replace")
                log += new
                if keep:
                    keep.write(new)
            except OSError:
                pass
            time.sleep(0.09)
    finally:
        proc.kill()
        proc.wait(10)

    problems = []
    for bad in ("Guru Meditation", "Backtrace:", "abort()", "rst:0xc", "Stack canary", "assert failed"):
        if bad in log:
            problems.append("crashed: " + bad)
    if log.count("Ready.") != 1:
        problems.append("started %d times" % log.count("Ready."))
    seen = [tuple(int(x) for x in m) for m in STATUS.findall(log)]
    for s in seen:
        print("%5d s  free %6d  lowest %6d  biggest %6d  reports %6d  bad %4d  lost %d  slowest %d ms" % s)
    if len(seen) < minutes * 2:
        problems.append("answered only %d status questions" % len(seen))
    if len(seen) >= 6:
        third = len(seen) // 3
        early, late = min(s[1] for s in seen[:third]), min(s[1] for s in seen[-third:])
        print("Free memory: %d in the first third, %d in the last" % (early, late))
        if late < early - 2000:
            problems.append("free memory keeps shrinking: %d to %d" % (early, late))
        if max(s[7] for s in seen[1:]) > 300:
            problems.append("the main loop stalled for %d ms" % max(s[7] for s in seen[1:]))
    if problems:
        crash = min((log.find(w) for w in ("Guru Meditation", "abort()", "assert failed", "Task watchdog") if w in log), default=-1)
        print(log[max(0, crash - 2000):crash + 2500] if crash >= 0 else log[-3000:])
        sys.exit("Soak test FAILED:\n  " + "\n  ".join(problems))
    print("Soak test passed (%g minutes, %d arrivals)" % (minutes, log.count(",arrived,")))


if __name__ == "__main__":
    main()

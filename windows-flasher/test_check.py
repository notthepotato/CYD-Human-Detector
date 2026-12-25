"""Heartbeat-Flasher.exe --check (the Check my sensor button) against emulated sensors, healthy and broken:

    python test_check.py Heartbeat-Flasher.exe path\\to\\qemu-system-xtensa.exe cyd-human-detector-full.bin out

Elsewhere than on Windows it runs the EXE with Mono (needs a display, like xvfb-run gives).
"""
import os
import re
import socket
import struct
import subprocess
import sys
import threading
import time

FLASH = 4 * 1024 * 1024
exe, qemu, firmware, out = (os.path.abspath(a) for a in sys.argv[1:5])
os.makedirs(out, exist_ok=True)
data = open(firmware, "rb").read()
version = re.search(rb"CYDHD-FIRMWARE\0*(\d+\.\d+\.\d+)", data)[1].decode()
problems = []


def need(ok, why):
    print(("ok      " if ok else "FAILED  ") + why, flush=True)
    if not ok:
        problems.append(why)


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def connect(port, tries=100):
    for _ in range(tries):
        try:
            return socket.create_connection(("127.0.0.1", port))
        except OSError:
            time.sleep(0.1)
    raise OSError("the emulator's port didn't open")


def check(name, port):
    log = os.path.join(out, "check-%s.log" % name)
    if os.path.exists(log):
        os.remove(log)
    run = [exe] if os.name == "nt" else ["mono", exe]
    code = subprocess.run(run + ["--port", "socket://127.0.0.1:%d" % port, "--emulated", "--check", "--log", log], timeout=90).returncode
    return code, open(log, encoding="utf-8", errors="replace").read()


def sensor(name, flash, radar):
    """Checks an emulated board that's switched on as the check starts. radar: None, or bytes it sends 10 times a second."""
    for attempt in range(5):
        image = os.path.join(out, "check-%s.bin" % name)
        with open(image, "wb") as f:
            f.write(flash.ljust(FLASH, b"\xFF"))
        port, radar_port = free_port(), free_port()
        run = subprocess.Popen([qemu, "-nographic", "-machine", "esp32", "-m", "4M", "-drive", "file=%s,if=mtd,format=raw" % os.path.basename(image),
                                "-serial", "tcp:127.0.0.1:%d,server=on,wait=on" % port, "-serial", "null",
                                "-serial", "tcp:127.0.0.1:%d,server=on,wait=off" % radar_port, "-monitor", "none"],
                               cwd=out, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(2)
        stop = threading.Event()

        def feed():
            link = connect(radar_port)      # its port opens once the console is connected
            while not stop.is_set():
                try:
                    link.sendall(radar)
                except OSError:
                    return
                time.sleep(0.1)

        if radar:
            threading.Thread(target=feed, daemon=True).start()
        try:
            result = check(name, port)
        finally:
            stop.set()
            run.kill()
            run.wait(10)
            os.remove(image)
        if "Cache error" not in result[1]:      # the emulator's own crash: see test_flasher.py
            break
        print(name + ": the emulator stopped with a cache error: once more", flush=True)
    return result


def talker(name, says):
    """Checks something that isn't a sensor: it only says this, over and over."""
    server = socket.create_server(("127.0.0.1", 0))

    def talk():
        link = server.accept()[0]
        try:
            while True:
                link.sendall(says)
                time.sleep(0.5)
        except OSError:
            pass

    threading.Thread(target=talk, daemon=True).start()
    return check(name, server.getsockname()[1])


report = b"\xAA\xFF\x03\x00" + struct.pack("<HHHH", 0x8000 | 300, 0x8000 | 1700, 0, 320) + b"\0" * 16 + b"\x55\xCC"
cases = {
    "healthy": (lambda n: sensor(n, data, report), 0, ["running, with version " + version, "Radar: answering, about ", "SD card: none found. That's fine", "only you can see"]),
    "no-radar": (lambda n: sensor(n, data, None), 1, ["running, with version " + version, "Radar: NOT answering"]),
    "bad-wire": (lambda n: sensor(n, data, report + b"\xAA\xFF\x03\x00" + b"\x13" * 26), 1, ["reports arrive damaged"]),
    "empty": (lambda n: sensor(n, b"", None), 1, ["There's no firmware on this board"]),
    "silent": (lambda n: talker(n, b""), 1, ["Nothing came back"]),
    "other": (lambda n: talker(n, b"Swiss army firmware ready\r\n"), 1, ["something else on it"]),
    "bootloader": (lambda n: talker(n, b"rst:0x1 (POWERON_RESET),boot:0x3 (DOWNLOAD_BOOT)\r\nwaiting for download\r\n"), 1, ["in bootloader mode"]),
    "crashing": (lambda n: talker(n, b"rst:0xc (SW_CPU_RESET),boot:0x13 (SPI_FAST_FLASH_BOOT)\r\nHuman Detector 9.9.9\r\nGuru Meditation Error: Core 1 panic'ed\r\nRebooting...\r\n"), 1, ["starts, but crashes"]),
}
results = {}


def run(name):
    try:
        results[name] = cases[name][0](name)
    except Exception as e:
        results[name] = None, "the test itself failed: %r" % e


for group in (["healthy", "no-radar"], ["bad-wire", "empty"], ["silent", "other", "bootloader", "crashing"]):
    threads = [threading.Thread(target=run, args=(n,)) for n in group]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    for n in group:
        code, text = results[n]
        ok = code == cases[n][1] and all(w in text for w in cases[n][2])
        need(ok, "check, %s: %s" % (n, cases[n][2][-1]))
        print(text if not ok else text.strip()[-420:], flush=True)

if problems:
    sys.exit("%d problem(s):\n  %s" % (len(problems), "\n  ".join(problems)))
print("All good")

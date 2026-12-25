"""Heartbeat-Flasher.exe against emulated ESP32s (Espressif's QEMU). Runs on Windows:

    python test_flasher.py Heartbeat-Flasher.exe path\\to\\qemu-system-xtensa.exe out

Two boards with something already in their flash are flashed at the same time, with the firmware
the EXE gets from GitHub: one from the window, keeping the settings, and one from the command
line, erasing them. Then the new firmware has to start on both. QEMU can't show whether the USB
chip's automatic reset into download mode works: that needs a real board.
"""
import os
import re
import socket
import subprocess
import sys
import threading
import time

FLASH = 4 * 1024 * 1024
NVS = slice(0x9000, 0xE000)
NOTE = 0x3D0000
WANTED = {"keep": b"battery_type = cell\n", "erase": b"battery_type = custom\nbattery_divider = 5.7\nbattery_full = 14.6\nbattery_empty = 11.2\n"}
exe, qemu, out = (os.path.abspath(a) for a in sys.argv[1:4])
os.makedirs(out, exist_ok=True)
problems = []


def need(ok, why):
    print(("ok      " if ok else "FAILED  ") + why, flush=True)
    if not ok:
        problems.append(why)


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def board(image, serial, download):
    mode = ["-global", "driver=esp32.gpio,property=strap_mode,value=0x0f"] if download else []
    return subprocess.Popen([qemu, "-nographic", "-machine", "esp32", "-m", "4M", "-drive",
                             "file=%s,if=mtd,format=raw" % os.path.basename(image), *mode, "-serial", serial, "-monitor", "none"],
                            cwd=out, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def flash(name, window, results):
    image = os.path.join(out, name + ".bin")
    with open(image, "wb") as f:
        f.write(b"\x5A" * FLASH)
    port = free_port()
    qemu_run = board(image, "tcp:127.0.0.1:%d,server=on,wait=off" % port, True)
    time.sleep(3)
    url = "socket://127.0.0.1:%d" % port
    folder = os.path.join(out, "downloads-" + name)
    log = os.path.join(out, "pictures", "real-log.txt") if window else os.path.join(out, name + ".log")
    command = [exe, "--test-window", url, os.path.join(out, "pictures"), folder] if window else \
        [exe, "--port", url, "--emulated", "--fresh", "--battery", "custom:14.6,11.2,47,10", "--log", log, "--folder", folder]
    try:
        code = subprocess.run(command, timeout=900).returncode
    except subprocess.TimeoutExpired:
        code = "none: it took too long"
    time.sleep(1)
    qemu_run.kill()
    qemu_run.wait(10)
    text = open(log, encoding="utf-8", errors="replace").read() if os.path.exists(log) else "(no log)"
    firmware = [f for f in os.listdir(folder) if f.startswith("firmware-")] if os.path.isdir(folder) else []
    data = open(os.path.join(folder, firmware[0]), "rb").read() if firmware else None
    results[name] = code, text, data, image


results = {}
runs = [threading.Thread(target=flash, args=a) for a in (("keep", True, results), ("erase", False, results))]
for r in runs:
    r.start()
for r in runs:
    r.join()

for name, (code, text, firmware, image) in results.items():
    print("----- %s\n%s\n-----" % (name, text))
    need(code == 0, "%s: finished without errors (code %s)" % (name, code))
    need(firmware is not None, name + ": the firmware was downloaded")
    if code != 0 or firmware is None:
        continue
    now = bytearray(open(image, "rb").read())
    note = now[NOTE:NOTE + 4096]
    need(note.startswith(b"CYDHD-SETUP\0") and WANTED[name] in note, name + ": the battery is in the flash")
    now[NOTE:NOTE + 4096] = b"\xFF" * 4096
    if name == "keep":
        need(now[NVS] == b"\x5A" * 0x5000, "keep: the settings weren't touched")
    else:
        need(now[NVS] == b"\xFF" * 0x5000, "erase: the settings are gone")
        need(now[len(firmware):] == b"\xFF" * (FLASH - len(firmware)), "erase: so is everything else")
    now[NVS] = firmware[NVS]
    need(now[:len(firmware)] == firmware, name + ": the rest is exactly the firmware")

    log = os.path.join(out, name + "-boot.txt")
    # Now and then the emulator doesn't start on GitHub's Windows, or stops with a "Cache error" while both
    # cores are idle. A bare Arduino sketch does the same there: 5 of 30 starts, against 6 of 30 for this
    # firmware (2026-12-25). Only those are tried again, from the same flash. A real fault fails every time.
    flashed = open(image, "rb").read()
    for attempt in range(5):
        with open(image, "wb") as f:
            f.write(flashed)
        if os.path.exists(log):
            os.remove(log)
        started = board(image, "file:" + os.path.basename(log), False)
        said = ""
        for _ in range(60):
            time.sleep(1)
            said = open(log, errors="replace").read() if os.path.exists(log) else ""
            if "Ready." in said or "ELF file SHA256" in said:
                break
        started.kill()
        started.wait(10)
        crashed = "Cache error" in said
        if "Ready." in said or (said.strip() and not crashed):
            break
        print("%s: the emulator %s: once more" % (name, "stopped with a cache error" if crashed else "didn't start"), flush=True)
    if "Ready." not in said:
        print("----- %s printed\n%s\n-----" % (name, said[-3000:]))
    version = firmware[0x10130:0x10140].split(b"\0")[0].decode()
    need(re.search(r"Human Detector " + re.escape(version), said) and "Ready." in said, name + ": Human Detector %s starts" % version)
    need("Settings from the flasher loaded" in said and "ignored" not in said, name + ": it takes the battery over")
    need(open(image, "rb").read()[NOTE:NOTE + 4096] == b"\xFF" * 4096, name + ": and wipes it, so it's only used once")

# Erasing a board wipes all of it
image = os.path.join(out, "wipe.bin")
with open(image, "wb") as f:
    f.write(b"\x5A" * FLASH)
port = free_port()
qemu_run = board(image, "tcp:127.0.0.1:%d,server=on,wait=off" % port, True)
time.sleep(3)
log = os.path.join(out, "wipe.log")
code = subprocess.run([exe, "--port", "socket://127.0.0.1:%d" % port, "--emulated", "--erase-only", "--log", log,
                       "--folder", os.path.join(out, "downloads-erase")], timeout=300).returncode
time.sleep(1)
qemu_run.kill()
qemu_run.wait(10)
print(open(log, encoding="utf-8", errors="replace").read())
need(code == 0 and open(image, "rb").read() == b"\xFF" * FLASH, "erase the board: all of it is empty")

# The lists in the window stay open while boards come and go
log = os.path.join(out, "lists.log")
code = subprocess.run([exe, "--test-lists", log], timeout=120).returncode
print(open(log, encoding="utf-8").read())
need(code == 0, "the lists stay open while choosing")

# A battery that would put too much voltage on the pin is refused before anything is written
log = os.path.join(out, "unsafe.log")
code = subprocess.run([exe, "--port", "COM77", "--battery", "custom:25.2,19.8,10,10", "--log", log], timeout=60).returncode
need(code == 1, "an unsafe battery is refused")

# Without a board on the port, it says so and doesn't pretend
log = os.path.join(out, "nothing.log")
code = subprocess.run([exe, "--port", "COM77", "--log", log, "--folder", os.path.join(out, "downloads-erase")], timeout=300).returncode
text = open(log, encoding="utf-8").read()
print(text)
need(code == 1 and "The board disconnected from USB" in text and "Trying again" not in text, "no such port: says so, and doesn't try it again")

# What esptool says when things go wrong, and what the window makes of it
for name, said, wanted in (
        ("dropped off USB", "Connecting...\nERROR: A serial exception error occurred: Cannot configure port, something went wrong. "
         "Original message: OSError(22, 'A device which does not exist was specified.', None, 433)", "disconnected from USB"),
        ("unplugged halfway", "ClearCommError failed (PermissionError(13, 'The device does not recognize the command.', None, 22))", "disconnected from USB"),
        ("in use", "Could not open COM7, the port is busy or doesn't exist.\n(could not open port 'COM7': PermissionError(13, 'Access is denied.', None, 5))", "Another program"),
        ("silent", "Failed to connect to ESP32: No serial data received.", "BOOT button"),
        ("another chip", "This chip is ESP32-S3, not ESP32. Wrong chip argument?", "another kind of board")):
    with open(os.path.join(out, "said.txt"), "w") as f:
        f.write(said)
    subprocess.run([exe, "--test-explain", os.path.join(out, "said.txt"), os.path.join(out, "means.txt")], timeout=60)
    need(wanted in open(os.path.join(out, "means.txt"), encoding="utf-8").read(), "explains a board that's " + name)

# Which ports are offered: a sensor, a board with its own USB in bootloader mode, and one that Windows
# hasn't described yet, but not Bluetooth
with open(os.path.join(out, "devices.txt"), "w") as f:
    f.write("\n".join(["USB\\VID_303A&PID_1001&MI_00\\7&1|USB Serial Device (COM9)|0", "USB\\VID_303A&PID_1001&MI_02\\7&1|USB JTAG/serial debug unit|28",
                       "USB\\VID_1A86&PID_7523\\5&2|USB-SERIAL CH340 (COM12)|0", "BTHENUM\\{00001101}|Standard Serial over Bluetooth link (COM3)|0",
                       "COM3", "COM9", "COM12", "COM14"]))
subprocess.run([exe, "--test-boards", os.path.join(out, "devices.txt"), os.path.join(out, "boards.txt")], timeout=60)
listed = open(os.path.join(out, "boards.txt"), encoding="utf-8").read()
print(listed)
need(listed.splitlines() == ["COM12  -  CH340 USB chip [likely]", "COM9  -  Espressif chip with its own USB [built in]", "COM14  -  Serial port", "missing: "],
     "lists boards in bootloader mode too")

log = os.path.join(out, "ports.log")
subprocess.run([exe, "--log", log], timeout=60)
text = open(log, encoding="utf-8").read()
print(text)
need("Found: " in text, "can list the USB ports")

if problems:
    sys.exit("%d problem(s):\n  %s" % (len(problems), "\n  ".join(problems)))
print("All good")

#!/usr/bin/env python3
"""A stand-in for the detector's web server, for working on web/index.html without the board.

    python3 tools/mock_server.py        then open http://localhost:8080

Serves the page and fakes the API: settings, status, a live stream of people walking about,
Wi-Fi scan and join, firmware upload (checked like the board does) and the log.
"""
import json
import math
import os
import struct
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
START = time.time()
RUNNING = {"version": "2.4.2"}  # an upload changes it

SETTINGS = {
    "units": "ft", "range": "26.2 ft", "field_of_view": "60", "sensitivity": "normal", "smoothing": "medium",
    "hold_time": "1.5", "ghost_filter": "on", "clutter_filter": "off", "clutter_seconds": "60",
    "still_targets": "on", "mirror": "off", "steady_filter": "off", "filter": "medium", "field_filter": "strict, normal", "use_field_map": "on", "show_raw": "off", "field_map": "0" * 40 + "00060006", "distance_offset": "0", "distance_scale": "100", "alert_distance": "15 ft", "clear_seconds": "3", "beeps": "2",
    "beep_hz": "2600", "volume": "high", "led": "alert", "led_color": "red", "led_brightness": "100",
    "led_invert": "off", "log": "on", "debug_log": "off", "quiet_hours": "off", "quiet_from": "22:00", "quiet_to": "07:00", "brightness": "100", "dim_after": "0", "dim_brightness": "10",
    "theme": "green", "trails": "on", "rotation": "1", "invert_colors": "off", "wifi": "hotspot",
    "wifi_ssid": "", "hostname": "humandetector", "timezone": "pacific", "web_lock": "off", "mqtt": "off", "mqtt_host": "", "mqtt_port": "1883", "mqtt_user": "", "battery": "on",
    "battery_type": "lipo", "battery_full": "8.4", "battery_empty": "6.6", "battery_divider": "11", "battery_cells": "auto", "battery_offset": "0", "zone1": "ignore, 120, 180, 220, 280", "zone2": "off",
    "zone3": "off", "zone4": "off",
}
SECRETS = {"wifi_password": "", "web_password": "", "mqtt_password": "", "hotspot_password": "k7mvq2xa"}
FILTER_KEYS = ("sensitivity", "steady_filter", "ghost_filter", "clutter_filter", "still_targets", "use_field_map")
LEVELS = {
    "off": ("instant", "off", "off", "off", "on", "off"), "low": ("fast", "off", "on", "off", "on", "on"),
    "medium": ("normal", "off", "on", "off", "on", "on"), "high": ("strict", "normal", "on", "on", "on", "on"),
    "max": ("strictest", "strong", "on", "on", "off", "on"), "field": ("strict", "normal", "on", "off", "on", "on"),
}
TIMEZONES = ["pacific", "mountain", "arizona", "central", "eastern", "alaska", "hawaii", "atlantic", "uk",
             "central-europe", "india", "japan", "australia-east", "utc"]
WIFI = {"state": "hotspot", "ip": "", "joining_since": 0}
HISTORY = [
    {"time": "2026-12-23 21:05", "ago": 60, "duration": 0, "closest": 130, "people": 2, "ongoing": True},
    {"time": "2026-12-23 17:55", "ago": 11000, "duration": 102, "closest": 220, "people": 1, "ongoing": False},
]
lock = threading.Lock()


def people(t):
    """Two people walking loops, one beyond the alert distance."""
    out = []
    a = t * 0.35
    out.append([4, int(1500 * math.sin(a)), int(2800 + 900 * math.cos(a * 0.7)), 0, 1])
    b = t * 0.22 + 2
    out.append([5, int(-2500 + 800 * math.sin(b)), int(5600 + 500 * math.cos(b)), 0, 0])
    return out


def status():
    with lock:
        w = dict(WIFI)
        if w["state"] == "connecting" and time.time() - w["joining_since"] > 4:
            WIFI.update(state="connected", ip="192.168.1.57")
            w = dict(WIFI)
    return {
        "version": RUNNING["version"], "built": "2026-12-23 21:05 UTC", "board": "ESP32-2432S028R",
        "uptime": int(time.time() - START) + 3600, "heap": 142, "time": time.strftime("%Y-%m-%d %H:%M:%S"),
        "radar": {"ok": True, "rate": 10.0, "frames": 12345, "bad": 0, "drops": 0},
        "wifi": {"mode": SETTINGS["wifi"], "state": w["state"], "ssid": SETTINGS["wifi_ssid"], "ip": w["ip"],
                 "rssi": -58, "hotspot": w["state"] != "connected", "hotspotName": "HumanDetector-3F2A",
                 "clients": 1, "host": SETTINGS["hostname"], "passwordSet": bool(SECRETS["wifi_password"]),
                 "webPasswordSet": bool(SECRETS["web_password"])},
        "battery": {"on": SETTINGS["battery"] == "on", "valid": True, "volts": 23.52, "percent": 74, "problem": ""},
        "sd": {"card": True, "logging": True, "update": ""},
        "visits": 2, "present": True, "history": HISTORY,
    }


def check_image(data):
    off = 0
    if data[:1] == b"\xff":
        if len(data) < 0x10200 or data[0x1000] != 0xE9:
            return None, "That file isn't ESP32 firmware"
        off = 0x10000
    if len(data) < off + 0x200 or data[off] != 0xE9:
        return None, "That file isn't ESP32 firmware"
    if struct.unpack_from("<H", data, off + 12)[0] != 0:
        return None, "That firmware is for a different ESP32 chip"
    if struct.unpack_from("<I", data, off + 0x20)[0] != 0xABCD5432:
        return None, "That file isn't ESP32 firmware"
    if data[off + 0x120:off + 0x12E] != b"CYDHD-FIRMWARE":
        return None, "That's not Human Detector firmware"
    return data[off + 0x130:off + 0x140].split(b"\0")[0].decode(), None


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        if "--quiet" not in sys.argv:
            sys.stderr.write("%s\n" % (fmt % args))

    def send(self, code, body, ctype="application/json"):
        if isinstance(body, (dict, list)):
            body = json.dumps(body)
        if isinstance(body, str):
            body = body.encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def form(self):
        n = int(self.headers.get("Content-Length", 0))
        return {k: v[0] for k, v in parse_qs(self.rfile.read(n).decode(), keep_blank_values=True).items()}

    def do_GET(self):
        url = urlparse(self.path)
        if url.path == "/":
            with open(os.path.join(ROOT, "web", "index.html"), "rb") as f:
                self.send(200, f.read(), "text/html")
        elif url.path == "/api/settings":
            with lock:
                s = dict(SETTINGS)
            s["wifi_password_set"] = bool(SECRETS["wifi_password"])
            s["web_password_set"] = bool(SECRETS["web_password"])
            s["mqtt_password_set"] = bool(SECRETS["mqtt_password"])
            s["timezones"] = TIMEZONES
            self.send(200, s)
        elif url.path == "/api/status":
            self.send(200, status())
        elif url.path == "/api/wifi":
            st = status()["wifi"]
            self.send(200, {"state": st["state"], "ssid": st["ssid"], "ip": st["ip"], "host": st["host"],
                            "hotspot": st["hotspot"]})
        elif url.path == "/api/scan":
            if "refresh" in url.query:
                self.send(200, {"scanning": True})
            else:
                self.send(200, {"scanning": False, "networks": [
                    {"ssid": "Home", "rssi": -48, "open": False}, {"ssid": "Neighbor 5G", "rssi": -71, "open": False},
                    {"ssid": "Coffee Shop", "rssi": -80, "open": True}]})
        elif url.path == "/api/log.csv":
            self.send(200, "time,uptime_s,event,people,distance_cm,closest_cm,duration_s,zone\n", "text/csv")
        elif url.path == "/api/debug.txt":
            self.send(200, "==== Human Detector\n", "text/plain")
        elif url.path == "/api/config.txt":
            self.send(200, "\n".join("%s = %s" % kv for kv in SETTINGS.items()) + "\n", "text/plain")
        elif url.path == "/events":
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-cache")
            self.end_headers()
            try:
                while True:
                    t = time.time() - START
                    p = people(t)
                    msg = {"t": int(t * 1000), "c": 1, "p": p,
                           "r": [[q[1] + 40, q[2] - 60, 0] for q in p] + [[1700, 2300, 2]],
                           "k": [], "pr": 1, "n": 130, "v": 2, "vs": int(t) % 300, "b": 74}
                    self.wfile.write(("data: %s\n\n" % json.dumps(msg)).encode())
                    self.wfile.flush()
                    time.sleep(0.1)
            except (BrokenPipeError, ConnectionResetError):
                pass
        else:
            self.send(404, "Not found", "text/plain")

    def do_POST(self):
        url = urlparse(self.path)
        if url.path == "/api/settings":
            errors = {}
            for k, v in self.form().items():
                if k in SECRETS:
                    SECRETS[k] = v
                elif k in SETTINGS:
                    with lock:
                        SETTINGS[k] = v
                        if k == "filter" and v in LEVELS:
                            SETTINGS.update(zip(FILTER_KEYS, LEVELS[v]))
                        elif k == "battery_type":
                            SETTINGS["battery_divider"] = {"lipo": "11", "cell": "2"}.get(v, SETTINGS["battery_divider"])
                        elif k in FILTER_KEYS:
                            SETTINGS["filter"] = "custom"
                else:
                    errors[k] = "unknown setting"
            self.send(400 if errors else 200, {"ok": not errors, "saved": 1, "errors": errors})
        elif url.path == "/api/wifi":
            f = self.form()
            if not f.get("ssid"):
                self.send(400, {"ok": False, "error": "Pick a network"})
                return
            if 0 < len(f.get("password", "")) < 8:
                self.send(400, {"ok": False, "error": "wifi_password: 8 to 63 characters (or empty for an open network)"})
                return
            with lock:
                SETTINGS.update(wifi_ssid=f["ssid"], wifi="home")
                WIFI.update(state="connecting", joining_since=time.time())
            self.send(200, {"ok": True})
        elif url.path == "/api/action":
            self.send(200, {"ok": True})
        elif url.path == "/api/update":
            n = int(self.headers.get("Content-Length", 0))
            body = self.rfile.read(n)
            start = body.find(b"\r\n\r\n") + 4
            end = body.rfind(b"\r\n--")
            version, err = check_image(body[start:end])
            if err:
                self.send(400, {"ok": False, "error": err})
            else:
                RUNNING["version"] = version
                self.send(200, {"ok": True, "version": version})
        else:
            self.send(404, "Not found", "text/plain")


if __name__ == "__main__":
    port = 8080
    for a in sys.argv[1:]:
        if a.isdigit():
            port = int(a)
    print("Mock detector on http://localhost:%d" % port)
    ThreadingHTTPServer(("", port), Handler).serve_forever()

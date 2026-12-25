#!/usr/bin/env python3
"""Tests the firmware's own Wi-Fi and web server code, running on this computer (tools/device_sim).

    python3 tools/device_test.py

Checks what's hard to see in a browser: idle connections don't hold anything up, joining and losing
the home network, that only the web app can change things, passwords, uploads that are wrong or cut
off, slow or vanished live viewers, and junk requests. Built with the address and undefined-behavior
sanitizers, so memory mistakes fail it too.
"""
import atexit
import base64
import http.client
import json
import os
import re
import random
import socket
import subprocess
import sys
import tempfile
import time
import urllib.parse

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT = 8098
FAILED = []


def check(ok, what):
    print(("ok    " if ok else "FAIL  ") + what)
    if not ok:
        FAILED.append(what)


class Sim:
    always = {}  # headers for every request

    def __init__(self, exe, *settings):
        with socket.socket() as s:
            if s.connect_ex(("127.0.0.1", PORT)) == 0:
                raise SystemExit("something else is already using port %d" % PORT)
        self.err = tempfile.NamedTemporaryFile(delete=False).name
        with open(self.err, "w") as err:
            self.p = subprocess.Popen([exe, *settings], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=err, text=True)
        atexit.register(self.p.kill)  # never leave one behind to answer the next run's requests
        for _ in range(50):
            try:
                self.get("/api/wifi")
                return
            except OSError:
                time.sleep(0.1)
        raise SystemExit("the simulator didn't start")

    def request(self, method, path, body=None, headers=None, timeout=12, source=None):
        c = http.client.HTTPConnection("127.0.0.1", PORT, timeout=timeout, source_address=(source, 0) if source else None)
        c.request(method, path, body, {**self.always, **(headers or {})})
        r = c.getresponse()
        data = r.read()
        c.close()
        return r.status, data, dict(r.getheaders())

    def get(self, path, **headers):
        return self.request("GET", path, headers=headers)

    def json(self, path):
        return json.loads(self.get(path)[1])

    def post(self, path, form, app=True, **headers):
        h = {"Content-Type": "application/x-www-form-urlencoded", **headers}
        if app:
            h["X-Detector"] = "1"
        status, data, _ = self.request("POST", path, urllib.parse.urlencode(form), h)
        return status, json.loads(data) if data[:1] == b"{" else data

    def upload(self, data, app=True, cut=None):
        b = "----x"
        head = ("--%s\r\nContent-Disposition: form-data; name=\"firmware\"; filename=\"f.bin\"\r\n"
                "Content-Type: application/octet-stream\r\n\r\n" % b).encode()
        body = head + data + ("\r\n--%s--\r\n" % b).encode()
        h = {"Content-Type": "multipart/form-data; boundary=" + b}
        if app:
            h["X-Detector"] = "1"
        if cut:
            s = socket.create_connection(("127.0.0.1", PORT))
            s.sendall(("POST /api/update HTTP/1.1\r\nHost: 127.0.0.1\r\n%s\r\nContent-Length: %d\r\n\r\n" % (
                "\r\n".join("%s: %s" % kv for kv in h.items()), len(body))).encode() + body[:cut])
            time.sleep(0.3)
            s.close()
            return None
        status, data, _ = self.request("POST", "/api/update", body, h, 30)
        return status, json.loads(data) if data[:1] == b"{" else {}

    def say(self, command):
        self.p.stdin.write(command + "\n")
        self.p.stdin.flush()

    def ask(self, command, end="\n"):
        self.say(command)
        return self.p.stdout.readline().strip()

    def settings(self):
        self.say("settings")
        out = {}
        for line in iter(self.p.stdout.readline, "(end)\n"):
            k, _, v = line.strip().partition(" = ")
            out[k] = v
        return out

    def log(self):
        with open(self.err, errors="replace") as f:
            return f.read()


def wait(f, seconds):
    end = time.time() + seconds
    while time.time() < end:
        if f():
            return True
        time.sleep(0.2)
    return False


def timed(f):
    t = time.time()
    f()
    return time.time() - t


def firmware():
    for p in (".pio/build/cyd/firmware.bin", "prebuilt/cyd-human-detector-update.bin"):
        p = os.path.join(ROOT, p)
        if os.path.exists(p):
            with open(p, "rb") as f:
                return f.read()


def main():
    exe = "/tmp/device_sim_test"
    subprocess.check_call([sys.executable, os.path.join(ROOT, "tools", "device_sim", "build.py"), str(PORT), exe])
    sim = Sim(exe)

    # --- connections
    idle = [socket.create_connection(("127.0.0.1", PORT)) for _ in range(4)]
    time.sleep(0.1)
    check(timed(lambda: sim.get("/api/status")) < 0.5, "4 idle connections don't hold up a request")
    idle[0].sendall(b"GET /api/wifi HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")
    idle[0].settimeout(2)
    check(b"200 OK" in idle[0].recv(400), "an idle connection still works when it's finally used")
    idle += [socket.create_connection(("127.0.0.1", PORT)) for _ in range(8)]
    check(timed(lambda: sim.get("/api/status")) < 0.5, "a dozen of them don't either")
    for s in idle:
        s.close()

    # --- live view
    live = [socket.create_connection(("127.0.0.1", PORT)) for _ in range(3)]
    for s in live:
        s.sendall(b"GET /events HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")
    time.sleep(1.5)
    live[0].settimeout(2)
    text = live[0].recv(65536).decode()
    frames = [l for l in text.split("\n") if l.startswith("data: ")]
    check(len(frames) > 8 and all(json.loads(f[6:]) for f in frames[:-1]), "live view: about 10 updates a second, all valid")
    live[1].close()  # one viewer vanishes, one stops reading; the others and the server carry on
    time.sleep(3)
    live[0].recv(1 << 20)
    time.sleep(0.5)
    check(len(live[0].recv(65536)) > 300, "live view carries on when another viewer vanishes")
    check(timed(lambda: sim.get("/api/status")) < 0.5, "a viewer that stopped reading doesn't slow the server down")

    # --- only the web app can change things
    before = sim.json("/api/settings")["brightness"]
    status, reply = sim.post("/api/settings", {"brightness": "20"}, app=False, Origin="http://evil.example")
    time.sleep(0.3)
    check(status == 403 and sim.json("/api/settings")["brightness"] == before, "another web site can't change settings")
    check(sim.post("/api/action", {"do": "factory_reset"}, app=False)[0] == 403, "... or reset it")
    check(sim.post("/api/wifi", {"ssid": "x", "password": "12345678"}, app=False)[0] == 403, "... or its Wi-Fi")
    check(sim.upload(firmware(), app=False)[0] == 403 and "restart" not in sim.log(), "... or install firmware")
    status, reply = sim.post("/api/settings", {"brightness": "20", "theme": "blue", "beeps": "99", "nonsense": "1"})
    time.sleep(0.3)
    s = sim.json("/api/settings")
    check(status == 400 and set(reply["errors"]) == {"beeps", "nonsense"} and s["brightness"] == "20" and s["theme"] == "blue",
          "good settings are saved and bad ones explained, in one request")
    check(sim.post("/api/settings", {"filter": "max"})[0] == 200 and wait(lambda: sim.json("/api/settings")["sensitivity"] == "strictest", 2),
          "a filter level sets its filters")
    check("secret" not in sim.get("/api/settings")[1].decode() and sim.settings()["hotspot_password"] not in sim.get("/api/settings")[1].decode(),
          "passwords are never sent out")

    # --- junk
    rng = random.Random(5)
    for i in range(150):
        s = socket.create_connection(("127.0.0.1", PORT))
        kind = i % 5
        if kind == 0:
            s.sendall(bytes(rng.randrange(256) for _ in range(rng.randrange(1, 600))) + b"\r\n\r\n")
        elif kind == 1:
            s.sendall(b"GET /" + b"a" * rng.randrange(3000) + b" HTTP/1.1\r\n\r\n")
        elif kind == 2:
            s.sendall(b"POST /api/settings HTTP/1.1\r\nX-Detector: 1\r\nContent-Length: 5\r\n\r\n%%%=&")
        elif kind == 3:
            s.sendall(b"POST /api/settings HTTP/1.1\r\nX-Detector: 1\r\nContent-Type: application/x-www-form-urlencoded\r\n"
                      b"Content-Length: 40\r\n\r\n" + bytes(rng.choice(b"abz=&%+1;,#\"\\") for _ in range(40)))
        else:
            s.sendall(b"GET / HTTP/1.1\r\nAuthorization: Basic " + b"A" * rng.randrange(400) + b"\r\n\r\n")
        s.close()
    check(sim.get("/api/status")[0] == 200, "still fine after 150 junk requests")

    # --- a web site that points its own name at the detector
    evil = {"Host": "humandetector.evil.example"}
    check(sim.get("/api/status", **evil)[0] == 403 and sim.get("/api/config.txt", **evil)[0] == 403 and sim.get("/", **evil)[0] in (302, 403),
          "another site's name for it is refused")
    check(all(sim.get("/api/status", Host=h)[0] == 403 for h in ("humandetector-x.local", "humandetector-2.evil.example", "humandetector-.local", "humandetector2.local")),
          "... also one that looks like its own")
    check(sim.post("/api/action", {"do": "restart"}, **evil)[0] == 403, "... also with the web app's header")
    check(all(sim.get("/api/status", Host=h)[0] == 200 for h in ("192.168.1.77", "192.168.4.1:80", "HumanDetector.local", "humandetector", "humandetector.lan", "humandetector-2.local")),
          "its own names and addresses work")

    # --- long bodies
    def rss():
        return int(re.search(r"VmHWM:\s+(\d+)", open("/proc/%d/status" % sim.p.pid).read())[1])
    before = rss()
    big = b"units=ft&x=" + b"a" * (40 << 20)
    results = []
    for path in ("/api/settings", "/api/nothing", "/api/action"):
        try:
            results.append(sim.request("POST", path, big, {"Content-Type": "application/x-www-form-urlencoded"}, 60)[0])
        except OSError:
            results.append(None)
    check(results == [413] * 3, "a 40 MB form is refused (%s)" % results)
    check(rss() - before < 4000, "... without keeping it in memory (%d KB more)" % (rss() - before))
    check(sim.post("/api/settings", {"units": "ft"})[0] == 200, "ordinary ones still work")

    # --- the log
    status, data, _ = sim.get("/api/log.csv")
    check(status == 200 and data.count(b"\n") == 4001, "the whole log downloads")
    status, data, _ = sim.get("/api/debug.txt")
    check(status == 200 and data.startswith(b"==== debug") and data.endswith(b"hotspot\n"), "so does the debug log")

    # --- wrong and broken uploads
    fw = firmware()
    check("isn't ESP32" in sim.upload(b"hello" * 2000)[1].get("error", ""), "a file that isn't firmware is refused")
    check("different ESP32" in sim.upload(fw[:12] + b"\x09" + fw[13:60000])[1].get("error", ""), "firmware for another chip is refused")
    sim.upload(fw, cut=200000)
    check(wait(lambda: "update aborted" in sim.log(), 8), "an upload that's cut off is cancelled")
    check(wait(lambda: sim.log().count("updating: 0") >= 1, 3), "... and the screen stops showing it")
    check(sim.get("/api/status")[0] == 200, "... and the server is still there")

    # --- web password
    sim.post("/api/settings", {"web_password": "hunter22"})
    auth = {"Authorization": "Basic " + base64.b64encode(b"admin:hunter22").decode()}
    check(wait(lambda: sim.get("/api/status")[0] == 401, 2) and sim.get("/")[0] == 401 and sim.get("/api/log.csv")[0] == 401 and sim.get("/api/debug.txt")[0] == 401 and
          sim.get("/events")[0] == 401, "with a web password, everything asks for it")
    check(sim.get("/api/status", **auth)[0] == 200 and sim.upload(fw)[0] == 401, "... and it's accepted, and uploads need it")
    sim.request("POST", "/api/settings", "web_password=", {"Content-Type": "application/x-www-form-urlencoded", "X-Detector": "1", **auth})
    check(wait(lambda: sim.get("/api/status")[0] == 200, 2), "... and can be removed")

    # --- the detector's own password: for home Wi-Fi, not for its hotspot
    pw = sim.ask("password").split()[-1]
    sim.post("/api/settings", {"web_lock": "on"})
    time.sleep(0.5)
    status, _, headers = sim.request("GET", "/")
    cookie = headers.get("Set-Cookie", "").split(";")[0]
    check(status == 200 and sim.get("/api/status")[0] == 200 and cookie.startswith("login=") and pw not in cookie,
          "with the lock on, the hotspot stays open and hands out a login for later")
    sim.always = {"Cookie": cookie}  # the browser keeps it, so it can see how joining goes

    # --- joining the home network from the hotspot
    sim.post("/api/wifi", {"ssid": "Home", "password": "wrong-one"})
    check(wait(lambda: sim.json("/api/wifi")["state"] == "connecting", 2), "joining starts")
    check(wait(lambda: sim.json("/api/wifi")["state"] == "failed", 24), "a wrong password is reported")
    check("on=1 stops=0 autoreconnect=0" in sim.ask("ap"), "... with the hotspot on all along, and the radio not hunting")
    sim.post("/api/wifi", {"ssid": "Home", "password": "wrong-one"})
    check(wait(lambda: sim.json("/api/wifi")["state"] == "connecting", 2), "the same password again: tries again")
    sim.post("/api/wifi", {"ssid": "Home", "password": "secret123"})
    check(wait(lambda: sim.json("/api/wifi")["state"] == "connected", 6), "the right password connects")
    check(sim.log().count("Can't join") == 1, "... at the first try")
    check("on=1 stops=0" in sim.ask("ap"), "... without ever dropping the phone from the hotspot")
    sim.say("home down")
    check(wait(lambda: sim.json("/api/wifi")["state"] == "failed", 66), "home network gone for a minute: hotspot on")
    sim.say("home up")
    sim.say("stations 0")  # the phone has left the hotspot
    check(wait(lambda: sim.json("/api/wifi")["state"] == "connected", 66), "... and it finds its way back by itself")

    # --- a good upload, last: it restarts
    status, reply = sim.upload(fw)
    check(status == 200 and reply["ok"], "a good update installs (version %s)" % reply.get("version"))
    check(wait(lambda: "restart after update (%d bytes)" % len(fw) in sim.log(), 5), "... every byte of it, and it restarts")
    time.sleep(1)
    sim.say("quit")
    sim.p.wait(5)
    log = sim.log()

    # --- the lock on home Wi-Fi
    sim = Sim(exe, "wifi_ssid=Home", "wifi_password=secret123", "wifi=home", "web_lock=on")
    pw = sim.ask("password").split()[-1]
    check(wait(lambda: sim.get("/api/status")[0] == 401, 6), "on home Wi-Fi it asks for the password")
    page = sim.get("/")
    check(page[0] == 401 and b"/api/login" in page[1] and pw.encode() not in page[1] and all(
        sim.get(p)[0] == 401 for p in ("/api/settings", "/api/config.txt", "/api/log.csv", "/api/wifi", "/events")), "... for everything, with a login page")
    check(sim.post("/api/action", {"do": "restart"})[0] == 401 and sim.upload(fw)[0] == 401, "... also for changes and updates")
    form = {"Content-Type": "application/x-www-form-urlencoded"}
    status, _, h = sim.request("POST", "/api/login", "password=" + pw, form)
    cookie = h.get("Set-Cookie", "").split(";")[0]
    check(status == 303 and "HttpOnly" in h["Set-Cookie"] and sim.get("/api/status", Cookie=cookie)[0] == 200 and
          sim.get("/", Cookie="a=b; " + cookie)[0] == 200, "the right password lets you in")
    status, _, h = sim.request("GET", "/?key=" + pw)
    check(status == 303 and h["Location"] == "/" and h.get("Set-Cookie", "").split(";")[0] == cookie, "so does the code on the screen")
    check(sim.get("/api/status", Cookie="login=" + "0" * 40)[0] == 401 and sim.get("/api/status", Cookie="login=")[0] == 401, "a made-up login doesn't")
    old = {"Authorization": "Basic " + base64.b64encode(b"admin:the-old-one").decode()}
    check(all(sim.get("/api/status", **old)[0] == 401 for _ in range(12)) and sim.request("POST", "/api/login", "password=" + pw, form)[0] == 303,
          "a script that keeps using an old password doesn't lock anyone out")
    check(sim.request("GET", "/?key=an-old-code", headers={"Cookie": cookie})[0] == 303, "an old code doesn't matter when logged in")
    codes = [sim.request("POST", "/api/login", "password=guess%d" % i, form)[0] for i in range(7)]
    check(codes == [401] * 4 + [429] * 3, "guessing is stopped after 5 tries (%s)" % codes)
    check(sim.request("POST", "/api/login", "password=" + pw, form, source="127.0.0.2")[0] == 303, "... only for whoever is guessing")
    basic = {"Authorization": "Basic " + base64.b64encode(b"admin:" + pw.encode()).decode()}
    check(sim.request("POST", "/api/login", "password=" + pw, form)[0] == 429 and sim.get("/api/status", **basic)[0] == 401 and
          sim.get("/api/status", Cookie=cookie)[0] == 200, "... while whoever is logged in goes on")
    time.sleep(30.5)
    check(sim.get("/api/status", **basic)[0] == 200, "... for 30 seconds")
    sim.say("quit")
    sim.p.wait(5)
    log += sim.log()

    # --- switched on with a home network already saved
    sim = Sim(exe, "wifi_ssid=Home", "wifi_password=secret123", "wifi=home")
    check(wait(lambda: sim.json("/api/wifi")["state"] == "connected", 6), "switched on at home: joins by itself")
    check("Can't join" not in sim.log() and "Hotspot" not in sim.log(), "... at the first try, without the hotspot")
    sim.say("quit")
    sim.p.wait(5)
    log += sim.log()
    check("Sanitizer" not in log and "runtime error" not in log, "no memory errors")
    if FAILED:
        print(log[-3000:])
        sys.exit("%d device checks failed" % len(FAILED))
    print("All device checks passed")


if __name__ == "__main__":
    main()

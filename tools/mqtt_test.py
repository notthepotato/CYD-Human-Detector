#!/usr/bin/env python3
"""Tests the firmware's own MQTT code (src/mqtt_link.cpp) against a real broker, on this computer.

    sudo apt install mosquitto mosquitto-clients && python3 tools/mqtt_test.py

Checks what Home Assistant would get: the messages that make the detector show up, people coming
and going, "offline" when it's turned off or vanishes, and that it finds its way back when the broker
or the Wi-Fi comes back. Also a wrong password, and something that isn't a broker.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time

import device_test
from device_test import FAILED, ROOT, Sim, check, wait

device_test.PORT = 8097
PORT = 18883
LOGIN = ["-u", "detector", "-P", "s3cret#pw"]


class Broker:
    def __init__(self):
        self.dir = tempfile.mkdtemp()
        os.chmod(self.dir, 0o755)
        passwords, conf = os.path.join(self.dir, "pw"), os.path.join(self.dir, "conf")
        subprocess.check_call(["mosquitto_passwd", "-b", "-c", passwords, LOGIN[1], LOGIN[3]], stderr=subprocess.DEVNULL)
        os.chmod(passwords, 0o644)
        with open(conf, "w") as f:
            f.write("listener %d 127.0.0.1\nallow_anonymous false\npassword_file %s\n" % (PORT, passwords))
        self.conf = conf
        # A copy: some systems (AppArmor) only let the installed one read /etc/mosquitto.
        self.program = shutil.copy(shutil.which("mosquitto") or "/usr/sbin/mosquitto", self.dir)
        self.start()

    def start(self):
        self.p = subprocess.Popen([self.program, "-c", self.conf], stdout=subprocess.DEVNULL,
                                  stderr=open(os.path.join(self.dir, "log"), "w"))
        self.topics, self.seen = {}, []
        for _ in range(50):
            with socket.socket() as s:
                if s.connect_ex(("127.0.0.1", PORT)) == 0:
                    break
            time.sleep(0.1)
        else:
            with open(os.path.join(self.dir, "log")) as f:
                sys.exit("mosquitto didn't start:\n" + f.read())
        self.sub = subprocess.Popen(["mosquitto_sub", "-p", str(PORT), *LOGIN, "-t", "#", "-F", "%t %p"],
                                    stdout=subprocess.PIPE, text=True)
        threading.Thread(target=self.listen, args=(self.sub,), daemon=True).start()

    def listen(self, sub):
        for line in sub.stdout:
            topic, _, payload = line.rstrip("\n").partition(" ")
            self.topics[topic] = payload
            self.seen.append((topic, payload))

    def stop(self):
        self.sub.kill()
        self.p.kill()
        self.p.wait()

    def ending(self, end):
        return next((p for t, p in self.topics.items() if t.endswith(end)), "")

    def state(self):
        return json.loads(self.ending("/state") or "{}")


def main():
    exe = os.path.join(tempfile.gettempdir(), "device_sim_mqtt")
    subprocess.check_call([sys.executable, os.path.join(ROOT, "tools", "device_sim", "build.py"), str(device_test.PORT), exe])
    broker = Broker()
    sim = Sim(exe, "wifi_ssid=Home", "wifi_password=secret123", "wifi=home", "clear_seconds=1")
    says = lambda text, t=8: wait(lambda: sim.json("/api/status")["mqtt"] == text, t)

    check(sim.json("/api/status")["mqtt"] == "Off", "off until it's turned on")
    status, _ = sim.post("/api/settings", {"mqtt_host": "http://broker"})
    check(status == 400, "an address with http:// is refused")
    sim.post("/api/settings", {"mqtt_host": "broker.local", "mqtt_port": PORT, "mqtt_user": LOGIN[1], "mqtt_password": "wrong", "mqtt": "on"})
    check(says("Wrong user name or password"), "says so when the login is wrong")
    sim.post("/api/settings", {"mqtt_password": LOGIN[3]})
    check(says("Connected"), "connects at once when the login is put right")
    settings = sim.json("/api/settings")
    check(settings["mqtt_password_set"] and "mqtt_password" not in settings, "the password isn't sent to the web app")

    configs = lambda: {t: json.loads(p) for t, p in broker.topics.items() if t.startswith("homeassistant/") and p}
    check(wait(lambda: len(configs()) == 6, 3), "6 entities for Home Assistant")
    check(len({c["unique_id"] for c in configs().values()}) == 6, "... each with its own id")
    state = broker.state()
    check(all(c["value_template"] == "{{ value_json.%s }}" % k for k in state for t, c in configs().items() if t.endswith("_%s/config" % k))
          and len(state) == 6, "... each for a value in the state message")
    check(all(broker.topics.get(c["availability_topic"]) == "online" and c["state_topic"] in broker.topics for c in configs().values()),
          "... on topics that exist, and online")
    check(wait(lambda: broker.state().get("present") == "ON" and broker.state()["people"] >= 1 and broker.state()["nearest_cm"] > 0, 15),
          "someone's here: ON, how many and how near")
    n = len(broker.seen)
    time.sleep(5)
    check(len(broker.seen) - n <= 6, "about one message a second at most")

    sim.say("radar off")
    check(wait(lambda: broker.state()["radar"] == "OFF" and broker.state()["present"] is None, 3), "no radar: unknown, not nobody")
    sim.say("radar on")
    check(wait(lambda: broker.state()["radar"] == "ON", 3), "... and back")
    sim.post("/api/settings", {"battery": "off"})
    check(wait(lambda: len(configs()) == 5, 3), "battery gauge off: its entity goes")

    broker.stop()
    check(says("Lost the broker", 5) or says("Can't reach the broker", 8), "notices the broker going away")
    broker.start()
    check(says("Connected", 25) and wait(lambda: len(configs()) == 5, 3), "... and comes back with everything")

    sim.say("home down")
    check(wait(lambda: sim.json("/api/status")["mqtt"] == "Waiting for home Wi-Fi", 70), "no Wi-Fi: waits for it")
    check(wait(lambda: broker.ending("/status") == "offline", 3), "... and the broker says offline")
    sim.say("home up")
    sim.say("stations 0")
    check(says("Connected", 70), "... and comes back with it")

    sim.post("/api/settings", {"mqtt": "off"})
    check(says("Off", 3) and wait(lambda: broker.ending("/status") == "offline", 3), "turned off: offline")
    sim.post("/api/settings", {"mqtt": "on"})
    check(says("Connected") and wait(lambda: broker.ending("/status") == "online", 3), "turned on again: online")
    sim.p.kill()
    check(wait(lambda: broker.ending("/status") == "offline", 5), "vanishes: the broker says offline")
    sim.p.wait()
    log = sim.log()

    sim = Sim(exe, "wifi_ssid=Home", "wifi_password=secret123", "wifi=home", "mqtt=on", "mqtt_host=127.0.0.1",
              "mqtt_port=%d" % device_test.PORT)
    check(wait(lambda: sim.json("/api/status")["mqtt"] in ("That's not an MQTT broker", "The broker didn't answer"), 20),
          "says so when it isn't a broker")
    sim.say("quit")
    sim.p.wait(5)
    log += sim.log()
    broker.stop()
    check("Sanitizer" not in log and "runtime error" not in log, "no memory errors")
    if FAILED:
        print(log[-3000:])
        sys.exit("%d MQTT checks failed" % len(FAILED))
    print("All MQTT checks passed")


if __name__ == "__main__":
    main()

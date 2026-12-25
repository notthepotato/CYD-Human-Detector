#!/usr/bin/env python3
"""Tests the web app (web/index.html) in a real browser against tools/mock_server.py.

    pip install playwright && playwright install chromium
    python3 tools/web_test.py                 # run the checks
    python3 tools/web_test.py --screenshots   # and save docs/images/web-*.png
    python3 tools/web_test.py --device        # against the firmware's own web server (tools/device_sim)

Goes through what a phone user does: watches the live view, changes settings, draws a zone,
joins a home network, checks and uploads a firmware file. Fails on any script error.
"""
import json
import os
import signal
import subprocess
import sys
import time
import urllib.request

from playwright.sync_api import sync_playwright

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT = 8099
BASE = "http://localhost:%d" % PORT
SHOTS = "--screenshots" in sys.argv
DEVICE = "--device" in sys.argv


def settings():
    return json.load(urllib.request.urlopen(BASE + "/api/settings"))


def wait_setting(key, ok, seconds=3):
    """The board applies a change a moment after it says it got it."""
    end = time.time() + seconds
    while not ok(settings()[key]):
        assert time.time() < end, "%s is still %s" % (key, settings()[key])
        time.sleep(0.1)


def shot(page, name, height=760):
    if not SHOTS:
        return
    from PIL import Image

    path = os.path.join(ROOT, "docs", "images", "web-%s.png" % name)
    page.screenshot(path=path, full_page=True)
    img = Image.open(path).convert("RGB")
    img = img.crop((0, 0, img.width, min(img.height, height * 2)))
    img.quantize(colors=128, method=Image.Quantize.MEDIANCUT).save(path, optimize=True)


def find_firmware():
    for path in (os.path.join(ROOT, ".pio", "build", "cyd", "firmware.bin"),
                 os.path.join(ROOT, "prebuilt", "cyd-human-detector-update.bin")):
        if os.path.exists(path):
            return path
    sys.exit("No firmware .bin to upload: build it first (pio run)")


def main():
    if DEVICE:  # the firmware's own web server code, running on this computer
        subprocess.check_call([sys.executable, os.path.join(ROOT, "tools", "device_sim", "build.py"), str(PORT), "/tmp/device_sim"])
        server = subprocess.Popen(["/tmp/device_sim"], stdin=subprocess.PIPE, stderr=open("/tmp/device_sim.log", "w"))
    else:
        server = subprocess.Popen([sys.executable, os.path.join(ROOT, "tools", "mock_server.py"), str(PORT), "--quiet"])
    time.sleep(1)
    problems = []
    try:
        with sync_playwright() as pw:
            chrome = "/usr/bin/google-chrome"
            browser = pw.chromium.launch(executable_path=chrome if os.path.exists(chrome) else None,
                                         args=["--no-sandbox"])
            ctx = browser.new_context(viewport={"width": 390, "height": 844}, device_scale_factor=2, is_mobile=True,
                                      has_touch=True, timezone_id="America/New_York")
            page = ctx.new_page()
            # 400s are the board refusing bad input, which the test does on purpose
            page.on("console", lambda m: m.type == "error" and "status of 400" not in m.text and
                    problems.append("console: " + m.text))
            page.on("pageerror", lambda e: problems.append("script error: " + str(e)))

            page.goto(BASE)
            page.wait_for_function("document.querySelector('#sub').textContent.includes('v2.')", timeout=8000)
            time.sleep(1.5)
            assert page.text_content("#pill") in ("PERSON", "2 HERE"), page.text_content("#pill")
            shot(page, "live")

            page.click("nav button[data-s=settings]")
            time.sleep(0.3)
            shot(page, "settings")
            # Things about the SD card are only there with a card in
            assert page.locator("input[data-k=debug_log]").count() == 1
            answer = page.request.get(BASE + "/api/status").json()
            answer["sd"]["card"] = False
            page.route("**/api/status", lambda r: r.fulfill(json=answer))
            page.evaluate("refreshStatus()")
            assert page.locator("input[data-k=log], input[data-k=debug_log]").count() == 0
            assert page.evaluate("[...document.querySelectorAll('.card-in')].every(e => e.style.display == 'none')")
            page.unroute("**/api/status")
            page.evaluate("refreshStatus()")
            assert page.locator("input[data-k=log], input[data-k=debug_log]").count() == 2
            page.select_option("select[data-k=sensitivity]", "strict")
            page.wait_for_selector("#toast.on", timeout=3000)
            wait_setting("sensitivity", lambda v: v == "strict")
            page.eval_on_selector("input[data-k=alert_distance]",
                                  "e=>{e.value=12;e.dispatchEvent(new Event('input'));e.dispatchEvent(new Event('change'))}")
            wait_setting("alert_distance", lambda v: v == "12 ft")
            page.click("input[data-k=clutter_filter] + i")
            wait_setting("clutter_filter", lambda v: v == "on")  # tapping a switch

            page.select_option("select[data-k=filter]", "max")
            page.wait_for_function("document.querySelector('select[data-k=sensitivity]').value=='strictest'", timeout=4000)
            page.select_option("select[data-k=steady_filter]", "off")
            page.wait_for_function("document.querySelector('select[data-k=filter]').value=='custom'", timeout=4000)
            page.locator("select[data-k=filter]").scroll_into_view_if_needed()
            page.select_option("select[data-k=filter]", "medium")
            # The page gets the settings again half a second later. A slider that's being dragged meanwhile stays.
            page.evaluate("""() => {const e = window.slider = document.querySelector('input[data-k=brightness]');
                             e.focus(); e.value = 55; e.dispatchEvent(new Event('input'))}""")
            page.wait_for_function("document.querySelector('select[data-k=sensitivity]').value=='normal'", timeout=4000)
            assert page.evaluate("slider.isConnected && slider.value == 55"), "the slider was taken away while it was dragged"
            page.evaluate("slider.dispatchEvent(new Event('change'))")
            wait_setting("brightness", lambda v: v == "55")
            page.evaluate("slider.blur()")
            page.click("input[data-k=quiet_hours] + i")
            wait_setting("quiet_hours", lambda v: v == "on")
            page.fill("input[data-k=quiet_from]", "21:30")
            page.locator("input[data-k=quiet_from]").dispatch_event("change")
            wait_setting("quiet_from", lambda v: v == "21:30")

            # Another battery: its own rows and divider, and a loud no to what would burn the pin.
            assert not page.query_selector("[data-k=battery_full]")
            if settings()["battery"] != "on":
                page.click("input[data-k=battery] + i")
            page.select_option("select[data-k=battery_type]", "cell")
            wait_setting("battery_divider", lambda v: v == "2")
            page.wait_for_selector("[data-k=battery_cells]", state="detached", timeout=4000)
            page.select_option("select[data-k=battery_type]", "custom")
            page.fill("[data-k=battery_full]", "14.6")
            page.locator("[data-k=battery_full]").dispatch_event("change")
            wait_setting("battery_full", lambda v: v == "14.6")
            if DEVICE:
                page.wait_for_function("document.querySelector('#battState').textContent.includes('IO35')", timeout=5000)
            page.locator("select[data-k=battery_type]").scroll_into_view_if_needed()
            time.sleep(0.4)
            shot(page, "battery")
            page.select_option("select[data-k=battery_type]", "lipo")
            wait_setting("battery_divider", lambda v: v == "11")

            page.click("nav button[data-s=zones]")
            time.sleep(0.5)
            box = page.locator("#zcanvas").bounding_box()
            k = box["width"] / 320
            page.mouse.move(box["x"] + 90 * k, box["y"] + 110 * k)
            page.mouse.down()
            for i in range(1, 11):
                page.mouse.move(box["x"] + (90 + 4 * i) * k, box["y"] + (110 + 3 * i) * k)
            page.mouse.up()
            time.sleep(0.3)
            assert "Zone 2" in page.text_content("#zlist"), page.text_content("#zlist")
            page.select_option("select[data-zt='1']", "alert")
            page.click("#zsave")
            wait_setting("zone2", lambda v: v.startswith("alert,"))
            time.sleep(2)
            shot(page, "zones")

            page.click("nav button[data-s=wifi]")
            page.click("#scan")
            page.wait_for_selector(".net", timeout=6000)
            page.click(".net[data-ssid=Home]")
            page.fill("#joinPw", "short")
            page.click("#joinGo")
            page.wait_for_selector("#joinMsg .err", timeout=3000)  # too short a password
            assert not page.is_visible("#joinSsid")
            page.click(".net[data-other]")  # a hidden network: type its name
            page.click("#joinGo")
            page.wait_for_selector("#joinMsg .err", timeout=3000)
            page.fill("#joinSsid", "Hidden & <b>")
            page.fill("#joinPw", "secret123")
            with page.expect_request("**/api/wifi") as sent:
                page.click("#joinGo")
            assert "Hidden" in sent.value.post_data, sent.value.post_data
            wait_setting("wifi_ssid", lambda v: v == "Hidden & <b>")
            page.click(".net[data-ssid=Home]")
            assert not page.is_visible("#joinSsid")
            page.fill("#joinPw", "secret123")
            page.click("#joinGo")
            page.wait_for_selector("#joinMsg .ok", timeout=15000)
            wait_setting("timezone", lambda v: v == "eastern")  # the phone's
            shot(page, "wifi", 900)

            # The detector goes silent without closing its connections (out of range, power pulled).
            page.click("nav button[data-s=live]")
            server.send_signal(signal.SIGSTOP)
            page.wait_for_function("document.querySelector('#pill').textContent=='NO LINK'", timeout=8000)
            assert page.evaluate("Object.keys(dots).length") == 0, "people still shown without a connection"
            server.send_signal(signal.SIGCONT)
            page.wait_for_function("['PERSON','2 HERE','CLEAR'].includes(document.querySelector('#pill').textContent)", timeout=15000)

            page.click("nav button[data-s=update]")
            time.sleep(0.4)
            bad = os.path.join(ROOT, "web", "index.html")
            page.set_input_files("#file", bad)
            page.wait_for_selector("#fileInfo .err", timeout=3000)
            assert not page.is_enabled("#upGo")
            page.set_input_files("#file", find_firmware())
            page.wait_for_function("document.querySelector('#fileInfo').textContent.includes('Version')", timeout=3000)
            assert page.is_enabled("#upGo")
            page.evaluate("window.oldPage = true")
            page.click("#upGo")
            page.wait_for_function("document.querySelector('#fileInfo').textContent.includes('Installed')",
                                   timeout=10000)
            page.wait_for_function("document.querySelector('#banner').textContent.includes('Back up')", timeout=15000)
            shot(page, "update", 560)
            page.wait_for_function("!window.oldPage", timeout=8000)  # the page reloads: the new version may have a new one
            page.wait_for_function("document.querySelector('#sub').textContent.includes('v2.')", timeout=8000)

            page.click("nav button[data-s=log]")
            time.sleep(0.4)
            assert "here now" in page.text_content("#visits")

            if DEVICE:  # one at home that asks for its password
                ctx.close()
                server.terminate()
                server.wait()
                server = subprocess.Popen(["/tmp/device_sim", "wifi=home", "wifi_ssid=Home", "wifi_password=secret123", "web_lock=on",
                                           "hotspot_password=k7mvq2xa"], stdin=subprocess.PIPE, stderr=open("/tmp/device_sim.log", "w"))
                time.sleep(3)
                ctx = browser.new_context(viewport={"width": 390, "height": 844}, device_scale_factor=2, is_mobile=True, has_touch=True)
                page = ctx.new_page()
                page.on("pageerror", lambda e: problems.append("login: script error: " + str(e)))
                page.goto(BASE)
                shot(page, "login", 560)
                page.fill("#p", "wrong")
                page.click("button")
                assert "not it" in page.text_content("form"), page.text_content("form")
                page.fill("#p", "k7mvq2xa")
                page.click("button")
                page.wait_for_function("document.querySelector('#sub').textContent.includes('v2.')", timeout=8000)
                page.wait_for_function("['PERSON','2 HERE','CLEAR'].includes(document.querySelector('#pill').textContent)", timeout=8000)
                other = browser.new_context().new_page()  # the code on the screen
                other.goto(BASE + "/?key=k7mvq2xa")
                other.wait_for_function("document.querySelector('#sub').textContent.includes('v2.')", timeout=8000)
                assert "key=" not in other.url, other.url
                # The password changes: the open page notices and asks for the new one.
                page.evaluate("api('/api/settings',{web_password:'new-one-1'})")
                page.wait_for_selector("#p", timeout=9000)
            browser.close()
    finally:
        server.terminate()
    if problems:
        print("Web app test FAILED:\n  " + "\n  ".join(problems))
        sys.exit(1)
    print("Web app test passed")


if __name__ == "__main__":
    main()

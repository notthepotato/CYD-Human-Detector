#!/usr/bin/env python3
"""Uses the browser demo like someone on a phone would, and saves screenshots.

    pip install playwright
    python3 tools/demo/test_demo.py [demo.html] [screenshot folder]
"""
import os
import sys

from playwright.sync_api import sync_playwright

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PAGE = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "docs", "demo.html"))
SHOTS = sys.argv[2] if len(sys.argv) > 2 else None
passed = 0

# ui::Ui::Page, and where the buttons are on the 320x240 screen
RADAR, MENU, CALIBRATE, FIELD_CAL = 0, 1, 12, 14
START = KEEP = (240, 215)


def check(name, ok):
    global passed
    if not ok:
        sys.exit("FAILED: " + name)
    passed += 1
    print("ok  " + name)


def main():
    with sync_playwright() as p:
        chrome = next((c for c in ("/opt/pw-browsers/chromium", "/usr/bin/google-chrome") if os.path.exists(c)), None)
        browser = p.chromium.launch(executable_path=chrome, args=["--no-sandbox"])
        context = browser.new_context(**p.devices["Pixel 7"])
        page = context.new_page()
        problems = []
        page.on("pageerror", lambda e: problems.append(str(e)))
        page.on("console", lambda m: problems.append(m.text) if m.type == "error" else None)
        page.on("request", lambda r: None if r.url.startswith(("file:", "data:", "blob:")) else problems.append(r.url))
        page.goto("file://" + PAGE)
        page.wait_for_function("window.demo")

        def shot(name):
            if SHOTS:
                os.makedirs(SHOTS, exist_ok=True)
                page.screenshot(path=os.path.join(SHOTS, name + ".png"), full_page=True)

        def tap(x, y):  # in the screen's own 320x240 pixels
            page.locator("#screen").scroll_into_view_if_needed()
            box = page.locator("#screen").bounding_box()
            page.touchscreen.tap(box["x"] + (x + 0.5) * box["width"] / 320, box["y"] + (y + 0.5) * box["height"] / 240)
            page.wait_for_timeout(250)

        def call(js):
            return page.evaluate("demo.d." + js)

        def seconds(n):
            page.evaluate("n => { for (let i = 0; i < n * 10; i++) demo.frame(100); }", n)

        def corner():  # the color in the middle of the "Back" bar / top left box
            return page.evaluate("[...document.getElementById('screen').getContext('2d').getImageData(1, 60, 1, 1).data]")

        check("fits a phone's width", page.evaluate("document.documentElement.scrollWidth <= innerWidth"))
        page.wait_for_timeout(2500)
        shot("1-start")

        # Nobody, then you walk in.
        page.get_by_role("button", name="0 walking").tap()
        seconds(8)
        check("an empty room shows nobody", call("_demo_shown()") == 0 and call("_demo_led()") == 0)
        page.evaluate("demo.beeps = 0")
        page.locator("#room").tap(position={"x": 180, "y": 160})
        seconds(3)
        check("you show up", call("_demo_shown()") == 1 and call("_demo_you_in()") == 1)
        check("the LED lights and it beeps", call("_demo_led()") != 0 and page.evaluate("demo.beeps") == 2)
        page.wait_for_timeout(200)
        shot("2-you")

        # Unplugged radar.
        page.get_by_role("button", name="Radar plugged in").tap()
        seconds(1)
        check("an unplugged radar shows nobody", call("_demo_shown()") == 0)
        page.wait_for_timeout(200)
        shot("3-unplugged")
        page.get_by_role("button", name="Radar plugged in").tap()

        # The menus, by touch, and back with BOOT.
        tap(300, 18)
        check("the gear opens the settings", call("_demo_page()") == MENU)
        shot("4-settings")
        page.locator("#boot").tap()
        check("BOOT goes back to the radar", call("_demo_page()") == RADAR)
        page.wait_for_timeout(100)
        was = corner()
        page.locator("#boot").tap()
        page.wait_for_timeout(100)
        check("BOOT on the radar page inverts the colors", corner()[:3] == [255 - v for v in was[:3]])
        page.locator("#boot").tap()

        # Field calibration with a fan: it's a false person before, and gone after.
        page.get_by_role("button", name="You", exact=True).tap()
        page.get_by_role("button", name="Fan").tap()
        seconds(20)
        check("the fan shows up as a person", call("_demo_shown()") >= 1)
        tap(300, 18)
        tap(100, 133)
        check("the menu opens field calibration", call("_demo_page()") == FIELD_CAL)
        shot("5-field-calibration")
        tap(*START)
        check("walk 1 starts, with an empty room", call("_demo_calibrating()") == 1 and call("_demo_walking()") == 0)
        for _ in range(13):
            page.get_by_role("button", name="Skip 10 seconds").tap()
        page.wait_for_timeout(200)
        shot("6-walk-2")
        tap(*START)
        check("walk 2 starts, with a friend", call("_demo_calibrating()") == 2 and call("_demo_walking()") == 1)
        seconds(100)
        page.wait_for_timeout(200)
        shot("7-result")
        tap(*KEEP)
        page.locator("#boot").tap()
        page.locator("#boot").tap()
        seconds(5)
        shown = 0
        for _ in range(60):
            seconds(1)
            shown += call("_demo_shown()")
        check("the fan is gone afterwards (shown %d of 60 s)" % shown, shown <= 3)

        # Filter levels: stray echoes get through the lowest one and not the highest.
        page.get_by_role("button", name="Fan").tap()
        page.get_by_role("button", name="Stray echoes").tap()
        falsely = []
        for level in ("Off", "Maximum"):
            call("_demo_filter(%d)" % (0 if level == "Off" else 4))
            seconds(10)
            falsely.append(sum((seconds(1), call("_demo_shown()") > 0)[1] for _ in range(60)))
        check("stray echoes show without a filter (%d of 60 s), not with the strongest (%d)" % tuple(falsely),
              falsely[0] > 25 and falsely[1] < 5)

        # First start: the touch calibration's crosses, then the quick setup.
        page.get_by_role("button", name="First start").tap()
        seconds(3)
        check("a first start begins with the touch calibration", call("_demo_page()") == CALIBRATE)
        page.wait_for_timeout(200)
        shot("8-first-start")

        check("no errors, and nothing loaded from anywhere", not problems or print(problems))
        browser.close()
    print("PASS (%d checks)" % passed)


if __name__ == "__main__":
    main()

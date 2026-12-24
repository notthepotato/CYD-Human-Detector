#!/usr/bin/env python3
"""Prints docs/quick-start.html to docs/quick-start.pdf (one Letter page). Needs Playwright."""
import os

from playwright.sync_api import sync_playwright

DOCS = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "docs")
CHROME = "/usr/bin/google-chrome"

with sync_playwright() as pw:
    browser = pw.chromium.launch(executable_path=CHROME if os.path.exists(CHROME) else None, args=["--no-sandbox"])
    page = browser.new_page()
    page.goto("file://" + os.path.join(DOCS, "quick-start.html"))
    page.pdf(path=os.path.join(DOCS, "quick-start.pdf"), prefer_css_page_size=True, print_background=True)
    browser.close()
print("wrote docs/quick-start.pdf")

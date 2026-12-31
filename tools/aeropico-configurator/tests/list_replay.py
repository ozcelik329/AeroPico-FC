"""Guard against replacing a pilot's settings form on every unsolicited list."""
import os
from pathlib import Path
from playwright.sync_api import expect, sync_playwright
from nav_ui import HTML, SERIAL, records


def check(browser, source):
    page = browser.new_page(viewport={"width": 1450, "height": 940})
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.add_init_script(SERIAL)
    page.goto(HTML.as_uri())
    page.locator("#connectBtn").click()
    cursor = iter(records(source))
    packet = next(cursor)
    for end in (5000, 13000, 28000):
        buf = bytearray()
        while packet and packet[0] < end:
            buf.extend(packet[1])
            packet = next(cursor, None)
        assert buf
        # Time is frozen for the DOM identity check. The wall-clock replay
        # separately exercises session expiry, heartbeats and redraw timing.
        page.evaluate("data => serialIn.enqueue(new Uint8Array(data))", list(buf))
        expect(page.locator("#paramSummary")).to_have_text("56/56")
        page.wait_for_timeout(250)
        if end == 5000:
            page.evaluate("window.firstCard = document.querySelector('#settingsGrid .setting-card')")
            assert page.evaluate("Boolean(firstCard)")
        else:
            assert page.evaluate("firstCard === document.querySelector('#settingsGrid .setting-card')")
            expect(page.locator("#moduleSummary")).to_have_text("6/6")
        assert page.evaluate("commandFrames().length") == 0
    assert not errors, errors
    page.locator("#disconnectBtn").click()
    page.close()
    print("PASS", source.parent.name, "3 complete lists, settings card preserved")


if __name__ == "__main__":
    folder = Path(os.environ["OUT"])
    with sync_playwright() as pw:
        instance = pw.chromium.launch(executable_path=os.getenv("CHROMIUM_BIN"), headless=True)
        for profile in ("monitor", "bench", "active"):
            check(instance, folder / profile / "all-modules.bin")
        instance.close()

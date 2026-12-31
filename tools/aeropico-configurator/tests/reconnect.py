"""Reproduce a one-way USB stall and verify a read-only version request.

Use stall.bin from run-all.sh and the real controller's version response
from run-navigation.sh. Neither a port nor a hardware command is used.
"""
import os
import struct
from pathlib import Path

from playwright.sync_api import expect, sync_playwright
from nav_ui import HTML, SERIAL, records, captured_version


def response(source):
    # The GCS in nav_run requests message 148 at 2050 ms. The USB
    # records at the next transmission carry 148, FW_VERSION and ACK.
    block = b"".join(data for at, data in records(source) if 2070 <= at < 2100)
    ids = []
    offset = 0
    while offset < len(block):
        assert block[offset] == 0xfd
        ids.append(int.from_bytes(block[offset + 7:offset + 10], "little"))
        offset += block[offset + 1] + 12
    assert offset == len(block) and ids == [148, 253, 77], ids
    assert b"FW_VERSION" in block
    return block


def verify(page, stall, answer):
    page.add_init_script(SERIAL)
    page.goto(HTML.as_uri())
    page.locator("#connectBtn").click()
    stream = iter(records(stall))
    item = next(stream)

    def advance(end):
        nonlocal item
        chunks = []
        while item and item[0] <= end:
            at, data = item
            if not chunks or at - chunks[-1][0] >= 75:
                chunks.append([at, []])
            chunks[-1][1].extend(data)
            item = next(stream, None)
        page.evaluate("""async ([chunks, end]) => {
          for (const [stamp, bytes] of chunks) {
            replayMs = stamp;
            serialIn.enqueue(new Uint8Array(bytes));
            await new Promise(r => setTimeout(r, 0));
          }
          replayMs = end;
        }""", [chunks, end])

    expected = captured_version(stall)
    version = page.locator("#firmwareSummary")
    arm = page.locator("[data-arm-command=normal]")
    advance(15000)
    expect(version).to_have_text(expected)
    assert page.evaluate("commandFrames().length") == 0
    advance(23000)
    expect(page.locator("#armSummary")).to_have_text("Bilinmiyor")
    expect(version).to_have_text("Bilinmiyor")
    expect(arm).to_be_disabled()
    expect(page.locator("#firmwareName")).to_have_text("Sürüm bekleniyor")
    advance(30000)
    expect(page.locator("#heartbeatSummary")).to_have_text("Canlı")
    expect(version).to_have_text("Bilinmiyor")
    expect(page.locator("body")).to_have_attribute("data-commands", "1")
    request = bytes(page.evaluate("commandFrames()[0]"))
    assert request[7] == 76
    assert struct.unpack_from("<7fHBBB", request, 10) == (148, 0, 0, 0, 0, 0, 0, 512, 1, 1, 0)
    page.evaluate("bytes => serialIn.enqueue(new Uint8Array(bytes))", list(answer))
    expect(version).to_have_text(expected)
    advance(38000)
    page.wait_for_timeout(1300)
    expect(version).to_have_text(expected)
    expect(page.locator("#paramSummary")).to_have_text("56/56")
    assert page.evaluate("commandFrames().length") == 1
    assert not page.evaluate("written.some(p => p[7] === 23)")
    page.locator("#disconnectBtn").click()
    expect(version).to_have_text("Bilinmiyor")
    expect(page.locator("#firmwareName")).to_have_text("Kart bekleniyor")
    print("PASS stall=8s request=512/148 responses=148,253,77 list=56/56 mutations=0")


if __name__ == "__main__":
    base = Path(os.environ["OUT"])
    raw = Path(os.environ["STALL_CAPTURE"])
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=os.getenv("CHROMIUM_BIN"), headless=True)
        page = browser.new_page()
        errors = []
        page.on("pageerror", lambda error: errors.append(str(error)))
        verify(page, raw, response(base / "monitor" / "stale.bin"))
        assert not errors, errors
        browser.close()

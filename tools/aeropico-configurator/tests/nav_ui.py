"""Replay the three SIL stale.bin streams through the actual Configurator.

OUT must contain monitor, bench and active subdirectories. The serial transport
is memory-only. No message is synthesised or sent to a physical port.
"""

import os
import re
import struct
from pathlib import Path

from playwright.sync_api import expect, sync_playwright

ROOT = Path(__file__).resolve().parents[3]
HTML = ROOT / os.getenv("CONFIGURATOR_HTML", "tools/aeropico-configurator/src/renderer/index.html")
SERIAL = """(() => {
  window.written = [];
  // Drive freshness from the captured stream, independent of how long a
  // browser needs to scroll to a control under build or sanitizer load.
  const epoch = Date.now();
  window.replayMs = 0;
  Date.now = () => epoch + window.replayMs;
  const port = {
    getInfo() { return {}; },
    open: async () => {}, close: async () => {}, setSignals: async () => {},
    readable: new ReadableStream({ start(reader) { window.serialIn = reader; } }),
    writable: new WritableStream({ write(bytes) {
      written.push(Array.from(bytes));
      document.body.dataset.commands = String(commandFrames().length);
    } })
  };
  Object.defineProperty(navigator, "serial", {value: { requestPort: async () => port }});
  window.commandFrames = () => written.filter(bytes => [75, 76].includes(bytes[7]));
})();"""


def records(path):
    """USB read records produced by tools/simulation, also used by replay.cjs."""
    content = path.read_bytes()
    offset = 0
    while offset < len(content):
        time, count = struct.unpack_from("<IH", content, offset)
        offset += 6
        if not count or offset + count > len(content):
            raise ValueError(f"{path} has a disconnect or short USB record at {time} ms")
        yield time, content[offset:offset + count]
        offset += count


def captured_version(path, *, bench=False):
    """Use the complete version in this capture, independent of the app release."""
    header = bytearray()
    for at, data in records(path):
        if at > 5000:
            break
        header.extend(data)
    seen = set(re.findall(rb"FW_VERSION (v?\d+\.\d+\.\d+-rc\d+(?:-bench)?) RP2350", header))
    assert len(seen) == 1, (path, seen)
    version = seen.pop().decode("ascii")
    assert version.endswith("-bench") == bench, (path, version)
    if "AEROPICO_TEST_VERSION" in os.environ:
        assert version.removesuffix("-bench") == os.environ["AEROPICO_TEST_VERSION"]
    return version


def check_packet(frame, stage):
    assert len(frame) == 47 and frame[0] == 0xFD and frame[7] == 75
    assert frame[5:7] == bytes([255, 190])
    expected = (300.5, 0, 0, 0, -123456789, 1791234567, 0) if stage else (0,) * 7
    assert struct.unpack_from("<4fiif", frame, 10) == expected
    assert struct.unpack_from("<H5B", frame, 38) == (31011, 1, 1, 0, 0, 0)


def check_profile(browser, base, profile):
    stream = iter(records(base / profile / "stale.bin"))
    page = browser.new_page(viewport={"width": 1150, "height": 950})
    errors = []
    page.on("pageerror", lambda err: errors.append(str(err)))
    page.add_init_script(SERIAL)
    page.goto(HTML.as_uri())
    page.set_default_timeout(8000)
    page.locator("#connectBtn").click()
    page.locator("[data-tool-tab=gps]").click()
    next_record = next(stream)

    def advance(end_ms):
        nonlocal next_record
        chunks = []
        while next_record and next_record[0] <= end_ms:
            stamp, data = next_record
            if not chunks or stamp - chunks[-1][0] >= 50:
                chunks.append([stamp, []])
            chunks[-1][1].extend(data)
            next_record = next(stream, None)
        assert chunks, f"{profile} has no USB records up to {end_ms} ms"
        page.evaluate("""async ([chunks, end]) => {
          for (const [stamp, data] of chunks) {
            replayMs = stamp;
            serialIn.enqueue(new Uint8Array(data));
            await new Promise(resolve => setTimeout(resolve, 0));
          }
          replayMs = end;
        }""", [chunks, end_ms])

    # The stale scenario sends a list, firmware version and a NO_FIX report
    # before its first waypoint ACK at ~3.62 s. No UI action is automatic.
    advance(3590)
    bench = profile == "bench"
    version = captured_version(base / profile / "stale.bin", bench=bench)
    expect(page.locator("#firmwareSummary")).to_have_text(version)
    rc = version.split("-")[1].upper()
    expect(page.locator("#firmwareName")).to_have_text("AeroPico FC · " + rc + (" · Bench" if bench else ""))
    expect(page.locator("#deviceHeading")).to_contain_text(rc)
    gps_map = page.locator("#gpsMap")
    expect(gps_map).to_have_attribute("data-fix", "no")
    expect(gps_map).to_have_attribute("data-samples", "0")
    expect(page.locator("#gpsFix")).to_have_text("Konum yok")
    expect(page.locator("#gpsMode")).to_have_text("MANUAL")
    for selector in ["[data-arm-command=normal]", "[data-arm-command=force]", "[data-command=SERVO_TEST]"]:
        assert page.locator(selector).is_disabled() == bench, selector
    expect(page.locator("[data-arm-command=disarm]")).to_be_enabled()
    page.locator("#pinMapperBtn").click()
    for pin in (11, 12):
        page.locator(f".pin-pad[data-pin='{pin}']").click()
        expect(page.locator("#pinDetail")).to_contain_text("GPS UART1")
    page.locator("[data-close-modal=pinMapperModal]").click()
    page.locator("#wpLat").fill("-12,3456789")
    page.locator("#wpLon").fill("179.1234567")
    page.locator("#wpRadius").fill("49")
    expect(page.locator("#wpStage")).to_be_disabled()
    page.locator("#wpRadius").fill("300.50")
    expect(page.locator("#wpStage")).to_be_enabled()
    assert page.evaluate("commandFrames().length") == 0
    page.locator("#wpStage").click()
    expect(page.locator("body")).to_have_attribute("data-commands", "1")
    check_packet(bytes(page.evaluate("commandFrames()[0]")), True)
    expect(page.locator("#wpStage")).to_be_disabled()

    # Display only the controller's W value. The stream includes delayed
    # ACKs, so matching 31011 alone is insufficient to attribute a response.
    advance(4100)
    expect(page.locator("#gpsWaypoint")).to_have_text("Yüklü")
    expect(page.locator("#commandSummary")).to_have_text("OK")
    expect(page.locator("#wpClear")).to_be_enabled()
    page.locator("#wpClear").click()
    expect(page.locator("body")).to_have_attribute("data-commands", "2")
    check_packet(bytes(page.evaluate("commandFrames()[1]")), False)
    advance(5100)
    expect(page.locator("#gpsSatellites")).to_have_text("9")
    expect(page.locator("#commandSummary")).to_have_text("Bekliyor")

    advance(8400)
    expect(page.locator("#gpsFix")).to_have_text("2D · GGA")
    expect(page.locator("#gpsMode")).to_have_text("MANUAL" if bench else "AUTO")
    expect(page.locator("#commandSummary")).to_have_text("Bekliyor" if bench else "Red")
    control = "çıkışı etkin" if profile == "active" else "Otomatik çıkış yok"
    expect(page.locator("#gpsControl")).to_contain_text(control)
    expect(page.locator("#wpStage")).to_be_disabled()
    assert page.evaluate("commandFrames().length") == 2

    expect(gps_map).to_have_attribute("data-fix", "yes")
    assert int(gps_map.get_attribute("data-samples")) >= 2
    # Open the same view in a modal. Expanding or clearing local history
    # never stages a target, clears the controller or sends a mode request.
    page.locator("#gpsExpand").click()
    expect(page.locator("#gpsDialog")).to_be_visible()
    expect(page.locator("#wpLat")).to_have_value("-12,3456789")
    page.wait_for_function("() => { const el = document.getElementById('gpsMap'); return el.width > 300 && el.height >= 300; }")
    reports = b"".join(data for at, data in records(base / profile / "stale.bin") if 5400 <= at <= 8400)
    for report, target in [(b"NAV_HOME ", "#gpsToHome"), (b"NAV_WP ", "#gpsToTarget")]:
        if report in reports:
            expect(page.locator(target)).to_contain_text("m")
        else:
            expect(page.locator(target)).to_have_text("—")
    if b"NAV_HOME " in reports and b" V=1" in reports:
        assert b"300.50 V=1" in reports
        expect(page.locator("#gpsHomeCoord")).to_contain_text("300.5 m")
        expect(page.locator("#gpsFence")).to_have_text("İhlal yok")
    zoom = page.locator("#gpsZoom")
    if b"NAV_WP " in reports:
        zoom.click()
        expect(zoom).to_have_attribute("aria-pressed", "true")
    else:
        expect(zoom).to_be_disabled()
    page.locator("#gpsClearTrace").click()
    expect(gps_map).to_have_attribute("data-samples", "1")
    page.keyboard.press("Escape")
    expect(page.locator("#gpsDialog")).to_be_hidden()
    assert page.evaluate("commandFrames().length") == 2

    # GGA stops while heartbeat continues. The last position must disappear.
    advance(11300)
    expect(page.locator("#gpsPosition")).to_have_text("—")
    expect(gps_map).to_have_attribute("data-fix", "no")
    expect(gps_map).to_have_attribute("data-samples", "0")
    expect(page.locator("#gpsToHome")).to_have_text("—")
    expect(page.locator("#gpsToTarget")).to_have_text("—")
    expect(page.locator("#gpsMode")).to_have_text("MANUAL")
    if not bench:
        expect(page.locator("#gpsReason")).to_contain_text("SWITCH_RESET")
    # Advance past the UI's heartbeat deadline without adding any bytes.
    page.evaluate('replayMs += 4000')
    expect(page.locator("#gpsMode")).to_have_text("—", timeout=6500)
    expect(page.locator("#gpsControl")).to_have_text("Çıkış bilgisi yok")
    expect(page.locator("#wpStage")).to_be_disabled()
    expect(page.locator("#wpClear")).to_be_disabled()
    assert page.evaluate("commandFrames().length") == 2
    page.locator("#disconnectBtn").click()
    expect(page.locator("#wpLat")).to_have_value("")
    expect(page.locator("#wpLon")).to_have_value("")
    assert not errors, errors
    page.close()
    print(f"PASS {profile}/stale.bin", flush=True)


if __name__ == "__main__":
    if not os.getenv("OUT"):
        raise SystemExit("Set OUT to the directory containing monitor, bench and active SIL logs.")
    with sync_playwright() as pw:
        chromium = pw.chromium.launch(executable_path=os.getenv("CHROMIUM_BIN"), headless=True)
        for name in ("monitor", "bench", "active"):
            check_profile(chromium, Path(os.environ["OUT"]), name)
        chromium.close()

"""Read-only, 1x Chromium replay of all-modules SIL captures through an in-memory port.

Uses real browser time and the production renderer. No device is opened. The
browser cannot write to a device or change any of the captured incoming bytes.
"""
import csv
from datetime import datetime
import json
import os
from pathlib import Path
import time
from playwright.sync_api import expect, sync_playwright
from nav_ui import HTML, records, captured_version

SERIAL = """(() => {
    window.commands = [];
    const port = {
        getInfo() {return {};},
        open: async () => {}, close: async () => {}, setSignals: async () => {},
        readable: new ReadableStream({start(stream) {window.stream = stream;}}),
        writable: new WritableStream({write(frame) {
            if ([75, 76, 23].includes(frame[7])) commands.push(frame[7]);
        }})
    };
    Object.defineProperty(navigator, "serial", {value: {requestPort: async () => port}});
})();"""
SUMMARY = """() => ['heartbeatSummary','paramSummary','moduleSummary','armSummary',
    'gpsFix','gpsMode','gpsControl','firmwareSummary'].map(id => document.getElementById(id).textContent)"""


def run(browser, base, output, profile):
    page = browser.new_page(viewport={"width": 1440, "height": 950})
    errors = []
    page.on("pageerror", lambda err: errors.append(str(err)))
    page.add_init_script(SERIAL)
    page.goto(HTML.as_uri())
    page.locator("#connectBtn").click()
    page.locator("[data-tool-tab=gps]").click()
    version = captured_version(base / profile / "all-modules.bin", bench=profile == "bench")
    stream = iter(records(base / profile / "all-modules.bin"))
    current = next(stream)
    count = 0
    anomalies = []
    deadline = 0
    stamp = datetime.now().astimezone().isoformat(timespec="seconds")
    start = time.monotonic()
    print(profile, "start", stamp, flush=True)
    max_lag = 0
    with (output / (profile + ".csv")).open("w") as log:
        writer = csv.writer(log)
        writer.writerow(("stream_ms", "elapsed_ms", "heartbeat", "list", "modules", "arm",
                         "fix", "mode", "output_policy", "version"))
        while current:
            tick = current[0]
            chunk = bytearray()
            while current and current[0] < tick + 25:
                chunk.extend(current[1])
                current = next(stream, None)
            target = start + tick / 1000
            time.sleep(max(0, target - time.monotonic()))
            max_lag = max(max_lag, round((time.monotonic() - target) * 1000))
            page.evaluate("data => stream.enqueue(new Uint8Array(data))", list(chunk))
            if tick >= deadline:
                row = page.evaluate(SUMMARY)
                elapsed_ms = round(1000 * (time.monotonic() - start))
                writer.writerow([tick, elapsed_ms, *row])
                if 8000 <= deadline <= 658000:
                    count += 1
                    expected = ["Canlı", "56/56", "6/6",
                                "Disarmed" if profile == "bench" else "Armed",
                                "2D · GGA", "MANUAL"]
                    expected += [
                        "Yönlendirme çıkışı etkin" if profile == "active" else
                        "Yalnızca izleme · Otomatik çıkış yok",
                        version
                    ]
                    if row != expected:
                        anomalies.append([tick, row])
                if deadline % 60000 == 0:
                    log.flush()
                    print(profile, tick, row, "anomalies", len(anomalies), flush=True)
                deadline += 1000
    seconds = round(time.monotonic() - start, 2)
    expect(page.locator("#gpsMode")).to_have_text("—", timeout=7500)
    expect(page.locator("#armSummary")).to_have_text("Bilinmiyor", timeout=7500)
    sent = page.evaluate("commands")
    page.locator("#disconnectBtn").click()
    result = {"profile": profile, "started": stamp, "elapsed_s": seconds, "observations": count,
              "max_dispatch_lag_ms": max_lag, "anomalies": len(anomalies),
              "first_anomalies": anomalies[:3], "unexpected_commands": sent, "errors": errors,
              "stale_state_cleared": True, "hardware": False}
    (output / (profile + ".json")).write_text(json.dumps(result, ensure_ascii=False, indent=2))
    print(result, flush=True)
    page.close()
    return not anomalies and not errors and not sent and count == 651 and 659 < seconds < 670


if __name__ == "__main__":
    folder = Path(os.environ["OUT"])
    results = folder / "browser-1x"
    results.mkdir(parents=True, exist_ok=True)
    with sync_playwright() as pw:
        instance = pw.chromium.launch(executable_path=os.getenv("CHROMIUM_BIN"), headless=True)
        ok = [run(instance, folder, results, p) for p in ("monitor", "bench", "active")]
        instance.close()
    if not all(ok):
        raise SystemExit("Review browser replay results")

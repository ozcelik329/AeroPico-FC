"""Offline browser smoke test using a simulated serial port and captured MAVLink frames."""

import os
import struct
from pathlib import Path

from playwright.sync_api import expect, sync_playwright

with sync_playwright() as pw:
    browser = pw.chromium.launch(
        executable_path=os.getenv("CHROMIUM_BIN"), headless=True
    )
    page = browser.new_page(viewport={"width": 1450, "height": 940})
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.on(
        "console", lambda msg: errors.append(msg.text) if msg.type == "error" else None
    )
    page.add_init_script("""(() => {
      window.written = [];
      const start = Date.now();
      window.timeShift = 0;
      Date.now = () => start + window.timeShift;
      const port = {
        getInfo() { return {usbVendorId: 0x2e8a, usbProductId: 0x000a}; },
        open: async () => {}, close: async () => {}, setSignals: async () => {},
        readable: new ReadableStream({start(c) {window.serialIn=c}}),
        writable: new WritableStream({write(bytes) {
          window.written.push(Array.from(bytes));
          document.body.dataset.commands = String(written.filter(p=>p[7]===76).length);
          document.body.dataset.writes = String(written.filter(p=>p[7]===23).length);
          document.body.dataset.reads = String(written.filter(p=>p[7]===21).length);
        }})
      };
      Object.defineProperty(navigator,'serial',{value:{requestPort: async () => port}});
      window.feed = hex => window.serialIn.enqueue(Uint8Array.from(hex.match(/../g).map(x=>parseInt(x,16))));
    })()""")
    root = Path(__file__).resolve().parents[2]
    html = os.getenv("CONFIGURATOR_HTML", "tools/aeropico-configurator/src/renderer/index.html")
    page.goto((root / html).as_uri())
    page.set_default_timeout(10000)
    expect(page.locator(".pin-pad")).to_have_count(40)
    print("INIT", errors)
    assert page.locator(".pin-pad").count() == 40
    labels = page.locator(".pin-pad").evaluate_all(
        "nodes=>nodes.map(x=>x.getAttribute('aria-label'))"
    )
    print("Header", labels[20:])
    assert labels[20:] == [
        "Pin " + str(40 - i) + " " + gp
        for i, gp in enumerate(
            [
                "VBUS",
                "VSYS",
                "GND",
                "3V3_EN",
                "3V3(OUT)",
                "ADC_VREF",
                "GP28",
                "AGND",
                "GP27",
                "GP26",
                "RUN",
                "GP22",
                "GND",
                "GP21",
                "GP20",
                "GP19",
                "GP18",
                "GND",
                "GP17",
                "GP16",
            ]
        )
    ]
    print(page.locator("#servoWiring").inner_text())
    page.locator("#connectBtn").click()
    page.locator('[data-tool-tab="bench"]').click()
    btn = page.locator("[data-command=SERVO_TEST]")
    assert btn.is_disabled()
    assert page.locator("#servoTestSurface").input_value() == "1"
    assert page.locator("#servoTestSurface option").count() == 4
    page.evaluate("feed('fd090000030101000000000000000100000303dfd0')")
    # A heartbeat alone cannot tell a diagnostic image from a control
    # image. These version packets were captured in the RC5 SIL stale case.
    control_version = "fd1d00001a0101fd00000646575f56455253494f4e2076312e302e302d72633520525032333530e12e"
    bench_version = "fd230000190101fd00000646575f56455253494f4e2076312e302e302d7263352d62656e6368205250323335309f55"
    expect(page.locator("#armSummary")).to_have_text("Disarmed")
    expect(btn).to_be_disabled()
    expect(page.locator("[data-arm-command=normal]")).to_be_disabled()
    expect(page.locator("[data-arm-command=disarm]")).to_be_enabled()
    page.evaluate("bytes => feed(bytes)", control_version)
    expect(btn).to_be_enabled()
    # A blank surface must not turn into "all", nor a blank duration into 100 ms.
    for invalid in ["", "700.5", "99", "1501"]:
        page.locator("#servoTestDuration").fill(invalid)
        btn.click()
    page.locator("#servoTestDuration").fill("700")
    page.locator("#servoTestSurface").evaluate("el => el.selectedIndex = -1")
    btn.click()
    assert not page.evaluate("window.written.some(p=>p[7]===76)")
    page.locator("#servoTestSurface").select_option("1")
    btn.click()
    expect(page.locator("body")).to_have_attribute("data-commands", "1")

    def check_servo(surface):
        packet = bytes(page.evaluate("window.written.filter(p=>p[7]===76).at(-1)"))
        assert packet[7] == 76 and struct.unpack_from("<H", packet, 38)[0] == 31010
        assert struct.unpack_from("<4f", packet, 10) == (4, surface, 1600, 700)
        print("SERVO_TEST", packet.hex())

    check_servo(1)
    # Targeted ACKs captured from MavlinkHandler. Action 6 cannot complete action 4.
    page.evaluate("feed('fd0a00001201014d00002279000006000000ffbe1bcf')")
    expect(btn).to_be_disabled()
    page.evaluate("feed('fd0a00001301014d00002279000004000000ffbeafe8')")
    expect(page.locator("#commandSummary")).to_have_text("OK")
    page.locator("#servoTestSurface").select_option("3")
    btn.click()
    expect(page.locator("body")).to_have_attribute("data-commands", "2")
    check_servo(3)
    page.evaluate("feed('fd0500000201014d0000227902000415d8')")
    expect(page.locator("#commandSummary")).to_have_text("Red")
    # Short MAVLink 2 frames emitted by the real C library in a firmware replay.
    live = (
        "fd1400009301011e0000bd380000125aef3d7f5264361bd917bb1aa8893e5bd7"
        "fd2900007b01014100005514000005064306dc05f0050000000000000000000000000000000000000000000000000000000004a979"
    )
    page.evaluate("bytes => feed(bytes)", live)
    expect(page.locator("#liveRoll")).to_have_text("6.7°")
    expect(page.locator("#liveYaw")).to_have_text("-0.1°")
    expect(page.locator("#liveThrottle")).to_have_text("1500 µs")
    expect(page.locator("#liveRudder")).to_have_text("1520 µs")
    # Replayed bytes produced by the firmware's MAVLink sender in a native
    # test, not a real board. A looped-back GCS packet must be ignored.
    page.evaluate("serialIn.enqueue(new window.AeroPicoMavlink.Encoder().heartbeat())")
    expect(page.locator("#armSummary")).to_have_text("Disarmed")
    voltage = (
        "fd1f00000301010100000000000000000000000000000000dc2dffff000000000000000000000000"
        "ffe080"
    )
    page.evaluate("bytes => feed(bytes)", voltage)
    expect(page.locator("#mavlinkInspectorList")).to_contain_text(
        "11.74 V · kalan bilinmiyor"
    )
    status = (
        "fd230000080101fd00000441524d5f44454e4945442052435f44495341424c4544204d41534b3d30"
        "78303038309ea9fd170000090101fd0000044932435f41434b203078363820307830442030783737"
        "fdcbfd1700000a0101fd0000044932435f5245472030783638203078304420307837371fa9fd1d00"
        "000b0101fd0000044932435f52454756414c2036383a37353d36382037373a44303d35355279fd2a"
        "00000c0101fd00000453454e534f525f4845414c544820494d553d5354414c45204241524f3d4f46"
        "46204d41473d4d49535313acfd0b00000d0101fd0000044e6f204750532066697825fdfd1e00000e"
        "0101fd00000446575f56455253494f4e2076312e302e302d74657374205250323335308062"
    )
    page.evaluate("bytes => feed(bytes)", status)
    expect(page.locator("#firmwareSummary")).to_have_text("v1.0.0-test")
    expect(page.locator("#armChecklist")).to_contain_text("ARM reddi · RC kapalı")
    expect(page.locator("#armChecklist")).not_to_contain_text("Firmware failsafe aktif")
    expect(page.locator("#i2cDiagnosticList")).to_contain_text("0x0D, 0x68, 0x77")
    expect(page.locator("#i2cDiagnosticList")).to_contain_text("STALE")
    baro = page.locator("#i2cDiagnosticList .diagnostic-row").filter(has_text="Runtime BARO")
    expect(baro).to_contain_text("Devre dışı")
    expect(baro).not_to_contain_text("identity-only")
    pins_and_armed = (
        "fd1900000401011600000000e0403800230050494e5f41494c000000000000000000092a2efd1900"
        "00050101160000000088413800240050494e5f454c45000000000000000000095729fd1900000601"
        "01160000000090413800250050494e5f52554400000000000000000009a068fd1900000701011600"
        "00000098413800260050494e5f54485200000000000000000009f2c4fd0900000101010000000000"
        "00000100810503e223"
    )
    page.evaluate("bytes => feed(bytes)", pins_and_armed)
    expect(btn).to_be_disabled()
    expect(page.locator("#servoWiring")).to_contain_text("GP7 (pin 10)")
    assert btn.is_disabled()
    assert "GP7 (pin 10)" in page.locator("#servoWiring").inner_text()
    page.evaluate("feed('fd090000030101000000000000000100000303dfd0')")
    expect(btn).to_be_enabled()
    page.locator("#pinMapperBtn").click()
    page.locator("#applyDefaultPinsBtn").click()
    page.locator('[data-close-modal="pinMapperModal"]').click()
    expect(page.locator("body")).to_have_attribute("data-writes", "8")
    packets = page.evaluate("window.written.filter(p=>p[7]===23)")
    pins = {
        bytes(p[16:32]).rstrip(b"\0").decode(): struct.unpack_from("<f", bytes(p), 10)[
            0
        ]
        for p in packets
    }
    assert pins == {
        "PIN_I2C_SDA": 4,
        "PIN_I2C_SCL": 5,
        "PIN_BUZZER": 22,
        "PIN_BATT_ADC": 26,
        "PIN_AIL": 16,
        "PIN_ELE": 17,
        "PIN_RUD": 18,
        "PIN_THR": 19,
    }
    print("DEFAULT_WIRING", pins)
    # The last index alone cannot complete a list with a missing middle entry.
    page.locator("#readParamsBtn").click()
    # Three indexed PARAM_VALUE messages from c_library_v2, source 1/1.
    parameters = [
        "fd1900000f01011600000000803f03000000414e474c455f50000000000000000000095273",
        "fd1900001001011600000000803f03000100414e474c455f49000000000000000000092e97",
        "fd1900001101011600000000803f03000200414e474c455f44000000000000000000096803",
    ]
    page.evaluate("bytes => feed(bytes)", parameters[0] + parameters[2] * 2)
    expect(page.locator("#paramSummary")).to_have_text("2/3")
    expect(page.locator("body")).to_have_attribute("data-reads", "2")
    page.evaluate("window.timeShift += 5000")
    expect(btn).to_be_disabled()
    assert btn.is_disabled(), "heartbeat timeout"
    expect(page.locator("#liveRoll")).to_have_text("—")
    expect(page.locator("#liveThrottle")).to_have_text("—")
    assert page.evaluate("written.filter(p=>p[7]===21).length===2")
    page.evaluate("feed('fd090000030101000000000000000100000303dfd0')")
    expect(page.locator("body")).to_have_attribute("data-reads", "3")
    # Do not combine a previous heartbeat session's stale list with one new index.
    page.evaluate("bytes => feed(bytes)", parameters[1])
    expect(page.locator("#paramSummary")).to_have_text("1/3")
    page.evaluate("bytes => feed(bytes)", parameters[0] + parameters[2])
    expect(page.locator("#paramSummary")).to_have_text("3/3")
    assert page.evaluate("written.filter(p=>p[7]===76).length===2")
    page.evaluate("bytes => feed(bytes)", live)
    expect(page.locator("#liveRoll")).to_have_text("6.7°")
    # A fresh heartbeat arriving before the periodic callback must also
    # invalidate the old list and disarm observation.
    page.evaluate("window.timeShift += 4000; feed('fd090000030101000000000000000100000303dfd0')")
    expect(page.locator("body")).to_have_attribute("data-reads", "4")
    expect(page.locator("#paramSummary")).to_have_text("Bekliyor")
    expect(page.locator("#saveParamsBtn")).to_be_disabled()
    # A still-open USB device may not detect that we lost its announcement.
    expect(btn).to_be_disabled()
    expect(page.locator("[data-arm-command=force]")).to_be_disabled()
    page.evaluate("window.timeShift += 2000; feed('fd090000030101000000000000000100000303dfd0')")
    page.wait_for_timeout(100)
    page.evaluate("window.timeShift += 1200")
    expect(page.locator("body")).to_have_attribute("data-commands", "3")
    packet = bytes(page.evaluate("written.filter(p=>p[7]===76).at(-1)"))
    assert struct.unpack_from("<7fHBBB", packet, 10) == (148, 0, 0, 0, 0, 0, 0, 512, 1, 1, 0)
    page.evaluate("bytes => feed(bytes)", bench_version)
    expect(page.locator("#firmwareSummary")).to_have_text("v1.0.0-rc5-bench")
    expect(btn).to_be_disabled()
    expect(page.locator("[data-arm-command=normal]")).to_be_disabled()
    expect(page.locator("[data-arm-command=disarm]")).to_be_enabled()
    page.locator("#disconnectBtn").click()
    expect(page.locator("#connectBtn")).to_be_enabled()
    expect(page.locator("#liveRoll")).to_have_text("—")
    expect(page.locator("#liveThrottle")).to_have_text("—")
    expect(page.locator("#paramSummary")).to_have_text("—")
    print("END", errors)
    assert not errors
    browser.close()
    print("PASS")

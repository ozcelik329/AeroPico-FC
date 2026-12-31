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
          document.body.dataset.reads = String(written.filter(p=>p[7]===21).length);
        }})
      };
      Object.defineProperty(navigator,'serial',{value:{requestPort: async () => port}});
      window.feed = hex => window.serialIn.enqueue(Uint8Array.from(hex.match(/../g).map(x=>parseInt(x,16))));
    })()""")
    root = Path(__file__).resolve().parents[2]
    page.goto((root / "tools/aeropico-configurator/src/renderer/index.html").as_uri())
    page.set_default_timeout(10000)
    page.wait_for_function("document.querySelectorAll('.pin-pad').length === 40")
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
    page.wait_for_function(
        "!document.querySelector('[data-command=SERVO_TEST]').disabled"
    )
    btn.click()
    page.wait_for_function("window.written.some(p=>p[7]===76)")

    def check_servo(surface):
        packet = bytes(page.evaluate("window.written.filter(p=>p[7]===76).at(-1)"))
        assert packet[7] == 76 and struct.unpack_from("<H", packet, 38)[0] == 31010
        assert struct.unpack_from("<4f", packet, 10) == (4, surface, 1600, 700)
        print("SERVO_TEST", packet.hex())

    check_servo(1)
    page.evaluate("feed('fd0500000001014d00002279000004d8e3')")
    page.wait_for_function(
        "document.querySelector('#commandSummary').textContent==='OK'"
    )
    page.locator("#servoTestSurface").select_option("3")
    btn.click()
    page.wait_for_function("window.written.filter(p=>p[7]===76).length===2")
    check_servo(3)
    page.evaluate("feed('fd0500000201014d0000227902000415d8')")
    page.wait_for_function(
        "document.querySelector('#commandSummary').textContent==='Red'"
    )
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
    page.evaluate("""() => {
        const status = new Uint8Array(31);
        new DataView(status.buffer).setUint16(14, 11740, true);
        status[30] = 255;
        serialIn.enqueue(new window.AeroPicoMavlink.Encoder().frame(1, status));
    }""")
    expect(page.locator("#mavlinkInspectorList")).to_contain_text(
        "11.74 V · kalan bilinmiyor"
    )
    page.evaluate("""() => {
        const enc=new window.AeroPicoMavlink.Encoder();
        const payload=new Uint8Array(25), dv=new DataView(payload.buffer);
        for(const [k,gpio] of Object.entries({PIN_AIL:7,PIN_ELE:17,PIN_RUD:18,PIN_THR:19})){
          payload.fill(0); dv.setFloat32(0,gpio,true); dv.setUint16(4,56,true); payload.set(new TextEncoder().encode(k),8); payload[24]=9;
          serialIn.enqueue(enc.frame(22,payload));
        }
        const hb=new Uint8Array([0,0,0,0,1,0,128,4,3]);
        serialIn.enqueue(enc.frame(0,hb));
    }""")
    page.wait_for_function(
        "document.querySelector('[data-command=SERVO_TEST]').disabled && document.querySelector('#servoWiring').textContent.includes('GP7 (pin 10)')"
    )
    assert btn.is_disabled()
    assert "GP7 (pin 10)" in page.locator("#servoWiring").inner_text()
    page.evaluate("feed('fd090000030101000000000000000100000303dfd0')")
    page.wait_for_function(
        "!document.querySelector('[data-command=SERVO_TEST]').disabled"
    )
    page.locator("#pinMapperBtn").click()
    page.locator("#applyDefaultPinsBtn").click()
    page.locator('[data-close-modal="pinMapperModal"]').click()
    page.wait_for_function("window.written.filter(p=>p[7]===23).length === 8")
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
    page.evaluate("""() => {
      const enc = new window.AeroPicoMavlink.Encoder();
      window.param = index => {
        const payload = new Uint8Array(25);
        const view = new DataView(payload.buffer);
        view.setFloat32(0, 1, true);
        view.setUint16(4, 3, true);
        view.setUint16(6, index, true);
        payload.set(new TextEncoder().encode(["ANGLE_P","ANGLE_I","ANGLE_D"][index]),8);
        payload[24] = 9;
        serialIn.enqueue(enc.frame(22, payload));
      };
      param(0); param(2); param(2);
    }""")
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
    page.evaluate("param(1)")
    expect(page.locator("#paramSummary")).to_have_text("3/3")
    assert page.evaluate("written.filter(p=>p[7]===76).length===2")
    page.evaluate("bytes => feed(bytes)", live)
    expect(page.locator("#liveRoll")).to_have_text("6.7°")
    page.locator("#disconnectBtn").click()
    expect(page.locator("#connectBtn")).to_be_enabled()
    expect(page.locator("#liveRoll")).to_have_text("—")
    expect(page.locator("#liveThrottle")).to_have_text("—")
    expect(page.locator("#paramSummary")).to_have_text("—")
    print("END", errors)
    assert not errors
    browser.close()
    print("PASS")

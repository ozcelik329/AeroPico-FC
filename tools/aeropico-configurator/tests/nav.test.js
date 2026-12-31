const assert = require("node:assert/strict");
const test = require("node:test");
global.window = {};
require("../src/renderer/nav.js");
require("../src/renderer/status.js");
require("../src/renderer/mavlink.js");

const { parseNav, waypointFields, waypointBlock, fresh, benchFirmware, gpsPin } = window.AeroPicoNav;
const { Encoder, Parser } = window.AeroPicoMavlink;
const { matchesAck } = window.AeroPicoStatus;

// Binary output of GpsProtocol::pack on GgaReplay / GpsManager from
// test/gps_replay.h. Empty receiver, record(1000, "123519"), then at
// 2050 ms frameGga("GPGGA,,,,,,0,00,99.99,,,,,,"). These are software
// replay bytes, not physical receiver data or evidence of vehicle health.
const raw = [
  "fd3200000001011800000000000000000000000000000000000000000000ffffffffffffffff00ff00000000ffffffffffffffffffffffffffffffff79ac",
  "fd32000001010118000040420f0000000000081eae1ccb4ddd06785208005a00ffffffffffff02ff00000000ffffffffffffffffffffffffffffffffc1d9",
  "fd320000020101180000d0471f0000000000000000000000000000000000ffffffffffffffff01ff00000000ffffffffffffffffffffffffffffffffa3c4"
];

function decode(...frames) {
  const out = [];
  const parser = new Parser(m => out.push(m));
  const buffer = Buffer.from(frames.join(""), "hex");
  for (let i = 0; i < buffer.length; i += 5) parser.pushBytes(buffer.subarray(i, i + 5));
  return out;
}

test("GPS_RAW_INT decodes native NMEA replay and drops position immediately on no fix", () => {
  const [off, gga, lost] = decode(...raw);
  assert.deepEqual(gga, {
    type: "gpsRawInt", sourceSystem: 1, sourceComponent: 1, timeUs: "1000000", fixType: 2,
    latitude: 48.1173, longitude: 11.5166667, altitudeM: 545.4, hdop: 0.9, courseDeg: null
  });
  assert.equal(off.fixType, 0);
  assert.equal(lost.fixType, 1);
  for (const sample of [off, lost]) {
    for (const name of ["latitude", "longitude", "altitudeM", "hdop", "courseDeg"]) {
      assert.equal(sample[name], null);
    }
  }
  assert.deepEqual(decode(raw[1].slice(0, -2) + "00", raw[2]), [lost]);
});

test("NAV is a complete report, not a GPS health or mode-switch command", () => {
  const idle = "NAV M=0 R=DISARMED H=0 W=0 F=0 S=255 O=0";
  assert.deepEqual(parseNav(idle), {
    mode: "MANUAL", reason: "DISARMED", home: false, waypoint: false,
    breach: false, satellites: null, output: false
  });
  assert.equal(parseNav(idle.replace("255", "0")).satellites, 0);
  for (const invalid of ["NO FIX", "NO " + idle, idle + "X", idle.slice(0, -1),
    idle.replace("255", "123"), idle.replace("DISARMED", "UNKNOWN"),
    idle.replace("M=0", "M=4"), idle.replace("W=0", "W=2")]) {
    assert.equal(parseNav(invalid), null);
  }
});

test("waypoint edits require a fresh paired report and a stable disarmed configuration", () => {
  const empty = decode(raw[0])[0];
  const nav = parseNav("NAV M=0 R=DISARMED H=0 W=0 F=0 S=255 O=0");
  const config = { online: true, enabled: 1, disarmed: true };
  // Staging only changes RAM. No location, home or autonomous mode is asserted.
  assert.equal(waypointBlock(config, empty, nav), "");
  for (const change of [{ online: false }, { enabled: 0 }, { enabled: null }, { disarmed: false },
    { conflict: true }, { reboot: true }, { busy: true }]) {
    assert.ok(waypointBlock({ ...config, ...change }, empty, nav));
  }
  for (const age of [-1, 3000, 8000]) {
    const stale = fresh({ at: 1000 }, 1000 + age);
    assert.equal(stale, null);
    assert.ok(waypointBlock(config, stale, nav));
    assert.ok(waypointBlock(config, empty, stale));
  }
  assert.ok(fresh({ at: 1000 }, 3999));
  assert.ok(waypointBlock(config, empty, { ...nav, reason: "OVERRIDE" }));
});

test("waypoint decimal entry preserves E7 and never clears on blank or out-of-range input", () => {
  assert.deepEqual(waypointFields("-12,3456789", "179.1234567", "300,5"), [-123456789, 1791234567, 300.5]);
  assert.deepEqual(waypointFields("0", "0", "50"), [0, 0, 50]);
  assert.deepEqual(waypointFields("90", "-180", "2000"), [900000000, -1800000000, 2000]);
  for (const [i, bad] of [[0, ""], [1, ""], [2, ""], [0, "90.0000001"], [1, "-180.0000001"],
    [1, "1.00000001"], [2, "49.99"], [2, "2000.01"], [0, "NaN"], [1, "1e1"], [2, "0"]]) {
    const fields = ["0", "0", "50"];
    fields[i] = bad;
    assert.equal(waypointFields(...fields), null);
  }
});

test("COMMAND_INT stage and clear match packets independently decoded by c_library_v2", () => {
  const encoder = new Encoder();
  // Fixed MAV_FRAME_GLOBAL, MAV_CMD_USER_2, receiver 1/1, otherwise zero.
  assert.equal(Buffer.from(encoder.waypoint(-123456789, 1791234567, 300.5)).toString("hex"),
    "fd23000000ffbe4b000000409643000000000000000000000000eb32a4f80712c46a00000000237901010000000e28");
  assert.equal(Buffer.from(encoder.clearWaypoint()).toString("hex"),
    "fd23000001ffbe4b000000000000000000000000000000000000000000000000000000000000237901010000003340");
  for (const bad of [[1.5, 0, 300], [900000001, 0, 300], [0, -1800000001, 300], [0, 0, 0],
    [0, 0, NaN], [0, 0, 49], [0, 0, 2001], [], ["", 0, 300]]) {
    assert.throws(() => encoder.waypoint(...bad), RangeError);
  }
});

test("waypoint ACK requires action and exact endpoints even for a delayed response", () => {
  const pending = { mavCommand: 31011, action: 2 };
  const ack = { sourceSystem: 1, sourceComponent: 1, targetSystem: 255, targetComponent: 190,
    command: 31011, resultParam2: 2 };
  assert.ok(matchesAck(ack, pending));
  for (const key of Object.keys(ack)) assert.equal(matchesAck({ ...ack, [key]: 0 }, pending), false);
  assert.equal(matchesAck({ ...ack, resultParam2: 1 }, pending), false);
  assert.equal(matchesAck({ ...ack, resultParam2: 3 }, { ...pending, action: 3 }), false);
});

test("diagnostic release blocks actuator commands and UART1 only reserves GP8/9", () => {
  for (const version of ["v1.0.0-rc5-bench", "1.0.0-rc5-bench", "v1.0.0-rc5-bench+42"]) {
    assert.equal(benchFirmware(version), true);
  }
  assert.equal(benchFirmware("v1.0.0-rc5"), false);
  assert.deepEqual(Array.from({ length: 30 }, (_, n) => n).filter(gpsPin), [8, 9]);
});

test("SIL output preserves monitor-only modes, override and invalidation on GPS loss", () => {
  // Recorded CDC frames of the monitor build from stale, rth, glide and
  // pilot replays, after the actual NAV status formatter and MAVLink CRC.
  const frames = [
    "fd230000d80101fd0000064e4156204d3d3120523d4155544f20483d3120573d3120463d3020533d39204f3d30bfe1",
    "fd2a0000d80101fd0000064e4156204d3d3220523d52455455524e5f484f4d4520483d3120573d3120463d3020533d39204f3d3092c6",
    "fd2e0000d80101fd0000064e4156204d3d3320523d454d455247454e43595f474c49444520483d3120573d3120463d3020533d39204f3d30d11f",
    "fd270000f70101fd0000064e4156204d3d3020523d4f5645525249444520483d3120573d3120463d3020533d39204f3d3077d1",
    "fd2d0000360101fd0000064e4156204d3d3020523d5357495443485f524553455420483d3120573d3120463d3020533d323535204f3d3049ae"
  ];
  const nav = decode(...frames).map(m => parseNav(m.text));
  assert.deepEqual(nav.map(n => n.mode), ["AUTO", "RETURN_HOME", "EMERGENCY_GLIDE", "MANUAL", "MANUAL"]);
  assert.equal(nav[3].reason, "OVERRIDE");
  assert.equal(nav[4].reason, "SWITCH_RESET");
  assert.equal(nav[4].satellites, null);
  assert.ok(nav.every(n => !n.output));
  for (const n of nav) assert.ok(waypointBlock({ online: true, disarmed: true, enabled: 1 }, decode(raw[0])[0], n));
});

test("SIL stage and clear ACKs cannot be swapped", () => {
  const [stage, clear] = decode("fd0a00004a01014d00002379000001000000ffbe8ff6", "fd0a00005201014d00002379000002000000ffbe78d6");
  for (const action of [1, 2]) {
    const pending = { mavCommand: 31011, action };
    assert.equal(matchesAck(stage, pending), action === 1);
    assert.equal(matchesAck(clear, pending), action === 2);
  }
});

test("30-byte GPS_RAW_INT has the same core fields as the earlier 50-byte record", () => {
  // Re-encoded by c_library_v2 from the same three replay packets, with
  // unavailable accuracy extensions omitted. Satellite visibility is 255.
  const base = [
    "fd1e00000001011800000000000000000000000000000000000000000000ffffffffffffffff00ff49b9",
    "fd1e000001010118000040420f0000000000081eae1ccb4ddd06785208005a00ffffffffffff02fff76f",
    "fd1e0000020101180000d0471f0000000000000000000000000000000000ffffffffffffffff01ffc38d"
  ];
  assert.deepEqual(decode(...base), decode(...raw));
});

test("fence clearance requires a matching evaluated report", () => {
  const { fenceText } = window.AeroPicoNav;
  const nav = { at: 100, home: true, reason: "MANUAL", breach: false };
  const home = { at: 101, fenceChecked: true };
  assert.equal(fenceText(nav, home, true), "İhlal yok");
  for (const reason of ["BENCH", "FAULT", "RC_LOSS", "IMU_LOSS", "NO_FIX", "WEAK_FIX"]) {
    assert.equal(fenceText({ ...nav, reason }, home, true), "Doğrulanmadı");
  }
  for (const point of [null, { ...home, at: 99 }, { ...home, fenceChecked: false }]) {
    assert.equal(fenceText(nav, point, true), "Doğrulanmadı");
  }
  assert.equal(fenceText(nav, home, false), "Doğrulanmadı");
  assert.equal(fenceText({ ...nav, breach: true }, null, false), "İhlal");
});

test("map reports are paired by MAVLink sequence, including wrap and packet loss", () => {
  require("../src/renderer/track.js");
  const panel = Object.create(window.AeroPicoNav.Panel.prototype);
  panel.render = () => {};
  const line = "NAV M=0 R=MANUAL H=1 W=1 F=0 S=9 O=0";
  const home = "NAV_HOME 557804972 235786872 300.50 V=1";
  const wp = "NAV_WP 557815525 235787688";
  panel.receiveStatus(line, 255);
  panel.receiveStatus(home, 0);
  panel.receiveStatus(wp, 1);
  assert.equal(panel.home.radius, 300.5);
  assert.equal(panel.target.latitude, 55.7815525);
  panel.receiveStatus(home, 22); // missing NAV
  assert.equal(panel.home, null);
  panel.receiveStatus(line, 30);
  assert.equal(panel.target, null);
  panel.receiveStatus(wp, 31); // HOME expected at +1
  assert.equal(panel.target, null);
  panel.receiveStatus(wp, 32);
  assert.ok(panel.target);
  panel.nav.at -= 501;
  panel.receiveStatus(home, 31);
  assert.equal(panel.home, null);
});

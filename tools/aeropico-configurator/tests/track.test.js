const assert = require("node:assert/strict");
const test = require("node:test");
global.window = {};
require("../src/renderer/track.js");
const { Track, parsePoint, leg, label } = window.AeroPicoTrack;

// Parser inputs and geometric reference points only. No simulated receiver,
// heartbeat or health status is added to the controller logs.
test("NAV coordinates require a known message, full E7 fields and an in-range home radius", () => {
  assert.deepEqual(parsePoint("NAV_HOME -123456789 +1791234567 300.50"),
    { latitude: -12.3456789, longitude: 179.1234567, radius: 300.5 });
  assert.deepEqual(parsePoint("NAV_WP 900000000 -1800000000"),
    { latitude: 90, longitude: -180, radius: null });
  assert.equal(parsePoint("NAV_HOME 0 0 50").radius, 50);
  assert.equal(parsePoint("NAV_HOME 0 0 50.50 V=0").radius, 50.5);
  assert.equal(parsePoint("NAV_HOME 0 0 50.50 V=0").fenceChecked, false);
  assert.equal(parsePoint("NAV_HOME 0 0 50.50 V=1").fenceChecked, true);
  assert.equal(parsePoint("NAV_HOME 0 0 50.50 V=2"), null);
  assert.equal(parsePoint("NAV_HOME 0 0 2000").radius, 2000);
  for (const bad of ["NAV_WP 0 0 50", "NAV_HOME 0 0", "NAV_HOME 0 0 49.99",
    "NAV_HOME 0 0 2000.01", "NAV_HOME 0 0 3e2", "NAV_HOME 0 0 -50",
    "NAV_HOME 900000001 0 300", "NAV_WP 0 -1800000001", "NAV_WP 1 1.2",
    "NAV_WP 0,0 1", "NAV_TARGET 0 0", "NAV_WP NaN 0", "NAV_WP 12 12x"]) {
    assert.equal(parsePoint(bad), null, bad);
  }
});

test("true bearings, cardinal directions and short dateline crossing", () => {
  const center = parsePoint("NAV_HOME 0 0 200");
  const north = leg(center, parsePoint("NAV_WP 10000 0"));
  assert.equal(label(north), "111 m · 0°");
  assert.ok(north.y < 0 && north.x === 0);
  const east = leg(parsePoint("NAV_WP 0 1799999000"), parsePoint("NAV_WP 0 -1799999000"));
  assert.ok(Math.abs(east.distance - 22.239) < 0.001);
  assert.equal(east.bearing, 90);
  assert.ok(east.x > 0);
  assert.equal(label(leg(center, center)), "0 m");
  assert.equal(label(leg(null, center)), "—");
  assert.equal(label(leg(center, null)), "—");
});

test("position history is bounded, rejects repeats and breaks across stale samples", () => {
  const history = { trail: [], draw() {} };
  const push = raw => Track.prototype.update.call(history, raw, null, null, false, "");
  for (let i = 0; i < 150; i++) push({ at: 1000 * i, timeUs: String(i) });
  assert.equal(history.trail.length, 120);
  push({ at: 149000, timeUs: "149" });
  assert.equal(history.trail.at(0).timeUs, "30");
  push({ at: 152000, timeUs: "152" });
  assert.equal(history.trail.length, 1);
  push(null);
  assert.equal(history.trail.length, 0);
});

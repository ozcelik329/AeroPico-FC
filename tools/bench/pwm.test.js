"use strict";
const test = require("node:test");
const assert = require("node:assert/strict");
const { analyzePwm } = require("./pwm.js");

// Synthetic edges stay in memory. No test capture is distributed as a measurement.
function capture({ before = 10, active = 35, after = 10, period = 20000,
                   from = -1000, to = Infinity, change } = {}) {
  const edges = [];
  const n = before + active + after;
  for (let k = 0; k < n; ++k) {
    for (let i = 0; i < 4; ++i) {
      const testing = i === 0 && k >= before && k < before + active;
      const pulse = { rise: k * period, width: testing ? 1600 : i === 3 ? 1000 : 1500 };
      if (change) change(pulse, k, i);
      if (pulse.omit) continue;
      edges.push([pulse.rise, i, 1], [pulse.rise + pulse.width, i, 0]);
    }
  }
  const lines = ["Time [s],GP16,GP17,GP18,GP19"];
  const levels = [0, 0, 0, 0];
  const push = t => lines.push([(t / 1e6).toFixed(9), ...levels].join(","));
  edges.sort((a,b) => a[0]-b[0]);
  let pos = 0;
  function advance(t) {
    while (pos < edges.length && edges[pos][0] <= t) {
      const [, i, v] = edges[pos++];
      levels[i] = v;
    }
  }
  advance(from);
  push(from);
  while (pos < edges.length && edges[pos][0] < to) {
    const t = edges[pos][0];
    advance(t);
    push(t);
  }
  if (Number.isFinite(to)) push(to);
  return lines.join("\n");
}

test("minimum lead and tail, nominal 700 ms, simultaneous edges", () => {
  const r = analyzePwm(capture());
  assert.deepEqual([r.before, r.active, r.after, r.maxSkew], [10, 35, 10, 0]);
  assert.deepEqual(r.channels[0].width.map(Math.round), [1500, 1600]);
  assert.deepEqual(r.channels[3].width.map(Math.round), [1000, 1000]);
});
test("inclusive pulse, period, alignment and count limits", () => {
  for (const s of [-1, 1]) {
    const csv = capture({active:35 + 2*s, period:20000 + 100*s, change(p,k,i) {
      p.width += 10*s;
      if (i === 3) p.rise += 100;
    }});
    const r = analyzePwm("\uFEFF" + csv.replace("Time","Zaman").replaceAll("\n","\r\n"));
    assert.equal(r.active, 35 + 2*s);
    assert.ok(Math.abs(r.maxSkew - 100) < 1e-5);
  }
});
test("cuts during high levels or through staggered leading and trailing edges", () => {
  for (const offset of [20, 500, 1200]) {
    const r = analyzePwm(capture({before:11,after:11,from:offset,to:56*20000+offset,
      change(p,k,i) { p.rise += i*20; }}));
    assert.deepEqual([r.before, r.active, r.after], [10,35,10]);
  }
});
test("partial edge does not count toward ten centered frames per side", () => {
  for (const settings of [{from:500}, {to:54*20000 + 1400}, {before:9}, {after:9}]) {
    assert.throws(() => analyzePwm(capture(settings)), /en az 10/);
  }
});
test("missing first or last test pulse and simultaneous whole-frame loss", () => {
  for (const k0 of [10,44]) for (const channel of [0,1,2,3,null]) {
    assert.throws(() => analyzePwm(capture({change(p,k,i) {
      if (k === k0 && (channel === null || i === channel)) p.omit = true;
    }})), /periyodu/);
  }
});
test("unaligned channel and missing edge at first or last captured frame", () => {
  for (const edge of [0,54]) {
    assert.throws(() => analyzePwm(capture({change(p,k,i) {
      if (k === edge && i === 3) p.omit = true;
    }})), /eksik/);
  }
  assert.throws(() => analyzePwm(capture({change(p,k,i) {
    if (i === 2) p.rise += 101;
  }})), /hizasız/);
});
test("whole missing periods cannot hide in idle capture boundaries", () => {
  assert.throws(() => analyzePwm(capture({from:-22000})), /kenar eksik/);
  assert.throws(() => analyzePwm(capture({to:56*20000})), /kenar eksik/);
});
test("missing center return, second test, wrong pulse counts and periods", () => {
  for (const opt of [{after:0}, {before:0}, {active:0}, {active:32}, {active:38},
                     {period:19899}, {period:20101}]) {
    assert.throws(() => analyzePwm(capture(opt)));
  }
  assert.throws(() => analyzePwm(capture({change(p,k,i) {
    if (k === 20 && i === 0) p.width = 1500;
  }})), /kesintili/);
});
test("all pulse bounds including first and last active samples and throttle", () => {
  for (const edge of [0,10,44,54]) for (const ch of [0,1,2,3]) for (const delta of [-11,11]) {
    assert.throws(() => analyzePwm(capture({change(p,k,i) {
      if (i === ch && k === edge) p.width += delta;
    }})), ch === 3 ? /GP19 gaz/ : /sınır dışında/);
  }
});
test("invalid CSV, shuffled channels, non-binary levels and timestamps", () => {
  const csv = capture();
  for (const [old, bad] of [["GP16,GP17","GP17,GP16"],["0,0,0,0","0,1,0"],["0,0,0,0","0,0,2,0"],
       ["0.000000000","-0.001000000"], ["0.000000000","-1"], ["0.000000000","NaN"],
       ["0.000000000",""], ["0.000000000","Infinity"]]) {
    assert.throws(() => analyzePwm(csv.replace(old,bad)));
  }
});

#!/usr/bin/env node
"use strict";

// node replay.cjs path/to/renderer/mavlink.js path/to/capture.bin
// Each USB read is stored as <uint32 ms, uint16 length, bytes...>, little endian.
const fs = require("node:fs");
const vm = require("node:vm");

// The Configurator intentionally decodes a subset of the Common dialect.
// Count CRC-valid frames separately to expose gaps between delivery and decoding.
const common = new Map([
  [0, ["heartbeat", 50]], [1, ["sysStatus", 124]], [22, ["param", 220]],
  [24, ["gpsRawInt", 24]], [30, ["attitude", 39]], [65, ["rc", 118]],
  [74, ["vfrHud", 20]], [77, ["commandAck", 143]],
  [148, ["autopilotVersion", 178]], [253, ["statusText", 83]]
]);

function validCrc(frame, end, extra) {
  let crc = 0xffff;
  for (let i = 1; i <= end; ++i) {
    let x = (i === end ? extra : frame[i]) ^ (crc & 255);
    x = (x ^ (x << 4)) & 255;
    crc = ((crc >>> 8) ^ (x << 8) ^ (x << 3) ^ (x >>> 4)) & 0xffff;
  }
  return crc === (frame[end] | (frame[end + 1] << 8));
}

function emptyStats() {
  return {count: 0, firstMs: null, lastMs: null, maxGapMs: 0, maxConnectedGapMs: 0};
}

function streams() {
  return Object.fromEntries(Array.from(common.values(), ([name]) => [name, emptyStats()]));
}

async function replay(parserPath, file) {
  const sandbox = {window: {}};
  vm.runInNewContext(fs.readFileSync(parserPath, "utf8"), sandbox, {filename: parserPath});
  const Parser = sandbox.window.AeroPicoMavlink?.Parser;
  if (typeof Parser !== "function") throw new Error("AeroPicoMavlink.Parser missing");

  const result = {
    records: 0, bytes: 0, firstMs: null, lastMs: null, durationMs: 0,
    sequenceGaps: 0, disconnects: 0, partialFrames: 0, badFrames: 0, unknownFrames: 0,
    wire: streams(), parser: streams(),
    acks: {accepted: 0, rejected: 0, inProgress: 0, events: []},
    paramLists: {complete: 0, incomplete: 0, invalid: 0, outsideLists: 0, lists: []}
  };
  let ms = 0, list;
  const priorSession = new WeakMap();
  function note(group, type) {
    const stats = group[type] ??= emptyStats();
    if (!stats.count) stats.firstMs = ms;
    else {
      const gap = (ms - stats.lastMs) >>> 0;
      stats.maxGapMs = Math.max(stats.maxGapMs, gap);
      if (priorSession.get(stats) === result.disconnects) {
        stats.maxConnectedGapMs = Math.max(stats.maxConnectedGapMs, gap);
      }
    }
    priorSession.set(stats, result.disconnects);
    stats.lastMs = ms;
    ++stats.count;
  }

  function finishList() {
    if (!list) return;
    const {firstMs, lastMs, expected, seen, names, duplicates} = list;
    const complete = seen.size === expected && names.size === expected;
    result.paramLists[complete ? "complete" : "incomplete"]++;
    result.paramLists.lists.push({
      firstMs, lastMs, expected, received: seen.size, uniqueNames: names.size, duplicates, complete
    });
    list = undefined;
  }
  function onMessage(m) {
    const type = m.type === "rcChannels" ? "rc" : m.type;
    note(result.parser, type);
    if (type === "commandAck") {
      const {command, result: code, resultParam2, progress} = m;
      result.acks[code === 0 ? "accepted" : code === 5 ? "inProgress" : "rejected"]++;
      result.acks.events.push({ms, command, result: code, resultParam2, progress});
    } else if (type === "param") {
      if (!m.count || m.index >= m.count || !m.name) {
        ++result.paramLists.invalid;
        return;
      }
      if (m.index === 0) {
        finishList();
        list = {firstMs: ms, expected: m.count, seen: new Set(), names: new Set(), duplicates: 0};
      }
      if (!list) {
        ++result.paramLists.outsideLists;
        return;
      }
      if (list.expected !== m.count) {
        ++result.paramLists.invalid;
        return;
      }
      list.lastMs = ms;
      if (list.seen.has(m.index)) ++list.duplicates;
      list.seen.add(m.index);
      list.names.add(m.name);
      if (list.seen.size === list.expected) finishList();
    }
  }

  // The first instance is the unmodified renderer parser. A second instance
  // uses its byte framing only, with explicit Common CRCs for wire statistics.
  class WireCounter extends Parser {
    consumeFrame(frame) {
      const v2 = frame[0] === 0xfd;
      const id = v2 ? frame[7] | (frame[8] << 8) | (frame[9] << 16) : frame[5];
      const spec = common.get(id);
      if (!spec) ++result.unknownFrames;
      else if ((v2 && (frame[2] & ~1)) || !validCrc(frame, frame[1] + (v2 ? 10 : 6), spec[1]))
        ++result.badFrames;
      else {
        const seq = frame[v2 ? 4 : 2];
        if (this.nextSeq !== undefined && this.nextSeq !== seq) ++result.sequenceGaps;
        this.nextSeq = (seq + 1) & 255;
        note(result.wire, spec[0]);
      }
    }
  }
  let parser = new Parser(onMessage), wire = new WireCounter(() => {});
  let rest = Buffer.alloc(0);
  for await (const chunk of fs.createReadStream(file, {highWaterMark: 256 * 1024})) {
    const buf = rest.length ? Buffer.concat([rest, chunk]) : chunk;
    let offset = 0;
    while (offset + 6 <= buf.length) {
      const n = buf.readUInt16LE(offset + 4);
      const end = offset + 6 + n;
      if (end > buf.length) break;
      ms = buf.readUInt32LE(offset);
      if (!result.records) result.firstMs = ms;
      else result.durationMs += (ms - result.lastMs) >>> 0;
      result.lastMs = ms;
      ++result.records;
      result.bytes += n;
      if (n === 0) {
        if (wire.index) ++result.partialFrames;
        ++result.disconnects;
        finishList();
        parser = new Parser(onMessage);
        wire = new WireCounter(() => {});
      } else {
        const bytes = buf.subarray(offset + 6, end);
        parser.pushBytes(bytes);
        wire.pushBytes(bytes);
      }
      offset = end;
    }
    rest = buf.subarray(offset);
  }
  if (rest.length) throw new Error("Truncated CDC record after " + result.records + " records");
  if (!result.bytes) throw new Error("Empty CDC capture");
  if (wire.index) ++result.partialFrames;
  finishList();
  return result;
}

if (process.argv.length !== 4) {
  console.error("Usage: node replay.cjs path/to/mavlink.js path/to/capture.bin");
  process.exitCode = 2;
} else {
  replay(process.argv[2], process.argv[3])
    .then(result => process.stdout.write(JSON.stringify(result, null, 2) + "\n"))
    .catch(err => {
      console.error(err.message);
      process.exitCode = 1;
    });
}

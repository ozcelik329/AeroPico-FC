const assert = require("node:assert/strict");
const test = require("node:test");
global.window = {};
require("../src/renderer/mavlink.js");
const { Encoder, Parser } = window.AeroPicoMavlink;

// Wire frames captured from common/c_library_v2 mavlink_msg_command_ack_pack,
// with target_system and target_component zero as in MavlinkHandler.
const servoAck = "fd0500000001014d00002279000004d8e3";
const armAck = "fd0200000101014d000090015d15";
const servoDenied = "fd0500000201014d0000227902000415d8";
// Real firmware output from the CDC simulation. Both packets are MAVLink 2
// frames with trailing zero bytes removed by the Common C library.
const attitude = "fd1400009301011e0000bd380000125aef3d7f5264361bd917bb1aa8893e5bd7";
const rc = "fd2900007b01014100005514000005064306dc05f0050000000000000000000000000000000000000000000000000000000004a979";
function readFrames(hex) {
  const events = [];
  const parser = new Parser(event => events.push(event));
  const bytes = Buffer.from(hex, "hex");
  for (let i = 0; i < bytes.length; i += 3) parser.pushBytes(bytes.subarray(i, i + 3));
  return events;
}
test("servo ACK keeps action 4 and its result across serial chunks", () => {
  const events = readFrames(servoAck + servoDenied);
  assert.deepEqual(events.map(x => [x.command, x.result, x.resultParam2]), [[31010, 0, 4], [31010, 2, 4]]);
});
test("a zero-result arm ACK can end immediately after its command ID", () => {
  const [ack] = readFrames(armAck);
  assert.equal(ack.command, 400);
  assert.equal(ack.result, 0);
});
test("a corrupt ACK is discarded without losing the next frame", () => {
  const events = readFrames(servoAck.slice(0, -2) + "00" + servoDenied);
  assert.equal(events.length, 1);
  assert.equal(events[0].result, 2);
});
test("encoder addresses only the selected servo through COMMAND_LONG", () => {
  const packet = Buffer.from(new Encoder().aeroPicoService(4, 1, 1600, 700));
  assert.equal(packet[0], 0xfd);
  assert.equal(packet[7], 76);
  assert.equal(packet.readUInt16LE(38), 31010);
  assert.deepEqual([0, 1, 2, 3].map(i => packet.readFloatLE(10 + i * 4)), [4, 1, 1600, 700]);
  assert.deepEqual([...packet.subarray(40, 42)], [1, 1]);
});

test("ATTITUDE and RC_CHANNELS survive USB logs, short payloads and fragmented reads", () => {
  const log = Buffer.from("[FC] hazir\r\n").toString("hex");
  const [a, r] = readFrames(log + attitude + log + rc);
  assert.equal(a.type, "attitude");
  assert.equal(a.timeBootMs, 14525);
  assert.equal((a.roll * 180 / Math.PI).toFixed(1), "6.7");
  assert.equal((a.yaw * 180 / Math.PI).toFixed(1), "-0.1");
  assert.equal(a.pitchSpeed, 0);
  assert.equal(a.yawSpeed, 0);
  assert.equal(r.type, "rcChannels");
  assert.equal(r.timeBootMs, 5205);
  assert.deepEqual(r.channels, [1541, 1603, 1500, 1520]);
  assert.equal(r.rssi, 0);
});

test("invalid CRC and non-finite attitude cannot replace a valid reading", () => {
  const data = Buffer.alloc(28);
  data.writeFloatLE(NaN, 4);
  const invalid = Buffer.from(new Encoder().frame(30, data)).toString("hex");
  const events = readFrames(rc.slice(0, -2) + "00" + invalid + attitude);
  assert.deepEqual(events.map(x => x.type), ["attitude"]);
});

test("RC unavailable channels are not displayed as pulse widths", () => {
  const payload = Buffer.alloc(42);
  payload[40] = 4;
  payload.writeUInt16LE(1000, 4);
  payload.writeUInt16LE(65535, 6);
  payload.writeUInt16LE(1700, 10);
  const [message] = readFrames(Buffer.from(new Encoder().frame(65, payload)).toString("hex"));
  assert.deepEqual(message.channels, [1000, null, null, 1700]);
});

test("SYS_STATUS preserves millivolts and the unknown remaining-capacity marker", () => {
  const payload = Buffer.alloc(31);
  payload.writeUInt16LE(11740, 14);
  payload.writeInt8(-1, 30);
  const [message] = readFrames(Buffer.from(new Encoder().frame(1, payload)).toString("hex"));
  assert.equal(message.voltageBatteryMv, 11740);
  assert.equal(message.batteryRemaining, -1);
});

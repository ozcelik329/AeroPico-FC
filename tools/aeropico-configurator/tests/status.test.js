const assert = require("node:assert/strict");
const test = require("node:test");
global.window = {};
require("../src/renderer/status.js");
require("../src/renderer/mavlink.js");
const { parseI2cDiagnostics, matchesAck, sensorState, armDenial } = window.AeroPicoStatus;

test("boot scans parse complete lines only, with distinct register and ACK lists", () => {
  const scan = parseI2cDiagnostics("I2C_ACK 0x0d 0x1E 0x68 0x77");
  assert.deepEqual([...scan.ack], ["0D", "1E", "68", "77"]);
  assert.deepEqual([...scan.reg], []);
  assert.equal(parseI2cDiagnostics("I2C_ACK none").ackNone, true);
  assert.deepEqual(parseI2cDiagnostics("I2C_REGVAL 68:75=68 77:D0=--00").ids, { mpu: "68" });
  assert.deepEqual(parseI2cDiagnostics("I2C_ID MPU=--00 BARO=0x55").ids, { baro: "55" });
  for (const line of ["NACK_68", "REG_DROPPED", "NO I2C_ACK 0x68", "I2C_REG 0x11BAD", "I2C_ACK 0xff"]) {
    assert.equal(parseI2cDiagnostics(line).hasI2c, false);
  }
});

test("an ACK has to match the actual source, recipient, command and action", () => {
  const pending = { mavCommand: 31010, action: 4 };
  const ack = { sourceSystem: 1, sourceComponent: 1, targetSystem: 255, targetComponent: 190,
    command: 31010, resultParam2: 4 };
  assert.equal(matchesAck(ack, pending), true);
  for (const key of Object.keys(ack)) assert.equal(matchesAck({ ...ack, [key]: 99 }, pending), false);
  const disarm = { command: "DISARM", mavCommand: 400 };
  for (const tag of [0, 1, 2, 3]) {
    assert.equal(matchesAck({ ...ack, command: 400, resultParam2: tag }, disarm), tag === 2);
  }
});

test("unavailable, disabled and partial sensors cannot pass the IMU checklist", () => {
  const status = { onboardControlSensorsPresent: 3, onboardControlSensorsEnabled: 3, onboardControlSensorsHealth: 0 };
  assert.equal(sensorState(status, 3), "bad");
  assert.equal(sensorState({ ...status, onboardControlSensorsHealth: 1 }, 3), "bad");
  assert.equal(sensorState({ ...status, onboardControlSensorsEnabled: 0 }, 3), "disabled");
  assert.equal(sensorState({ ...status, onboardControlSensorsPresent: 1 }, 3), "bad");
});

test("arm refusal masks are decoded independently of runtime failsafe events", () => {
  assert.match(armDenial("ARM_DENIED PREFLIGHT_STALE MASK=0X8040"), /watchdog, ön kontrol süresi doldu/);
  assert.equal(armDenial("FAILSAFE_ENTER TIMING MASK=0X08"), null);
});

test("real service ACK preserves vehicle source and zero-truncated broadcast targets", () => {
  const messages = [];
  new window.AeroPicoMavlink.Parser(m => messages.push(m)).pushBytes(Buffer.from("fd0500000001014d00002279000004d8e3", "hex"));
  const [ack] = messages;
  assert.deepEqual([ack.sourceSystem, ack.sourceComponent, ack.targetSystem, ack.targetComponent], [1, 1, 0, 0]);
  assert.equal(matchesAck(ack, { mavCommand: 31010, action: 4 }), true);
});

test("servo fields reject empty, fractional and unsafe values without substitution", () => {
  const { servoFields } = window.AeroPicoStatus;
  assert.deepEqual(servoFields("1", "1600", "700"), [1, 1600, 700]);
  assert.deepEqual(servoFields("0", "1000", "100"), [0, 1000, 100]);
  assert.deepEqual(servoFields("3", "2000", "1500"), [3, 2000, 1500]);
  for (const [index, bad] of [[0, "4"], [1, "2001"], [1, "999"], [2, "1501"], [2, "99"],
    [0, ""], [1, ""], [2, ""], [0, "1.5"], [1, "1600.4"], [2, "700.5"]]) {
    const fields = ["2", "1600", "700"];
    fields[index] = bad;
    assert.equal(servoFields(...fields), null);
  }
});

test("invalid wire fields cannot silently select all surfaces or another parameter", () => {
  const encoder = new window.AeroPicoMavlink.Encoder();
  for (const bad of ["", NaN, null, false, Infinity, 1e60]) {
    assert.throws(() => encoder.aeroPicoService(4, bad, 1500, 700), RangeError);
    assert.throws(() => encoder.paramSet("ANGLE_P", bad), RangeError);
  }
  assert.throws(() => encoder.paramSet("PARAM_SAVE\x00_EXCESS", 1), RangeError);
  assert.doesNotThrow(() => encoder.commandLong(512, [148]));
});

test("release names come from complete RP2350 announcements, including old bench labels", () => {
  const { parseFirmware, firmwareName } = window.AeroPicoStatus;
  for (const [value, label] of [
    ["v1.0.0-rc4-bench", "RC4 · Bench"], ["v1.0.0-rc5", "RC5"],
    ["v1.0.0-rc6-bench", "RC6 · Bench"], ["v2.0.3-rc17+debug", "RC17"], ["v2.0.3", "v2.0.3"]
  ]) {
    const announced = parseFirmware("FW_VERSION " + value + " RP2350");
    assert.equal(announced, value);
    assert.equal(firmwareName(announced), "AeroPico FC · " + label);
  }
  for (const text of ["v1.0.0-r", "FW_VERSION v1.0.0-rc4", "FW_VERSION v1.0.0-rc5 RP2040",
    "FW_VERSION v1.0.0-rc3 RP2350 x", "ERR FW_VERSION v1.0.0-rc6 RP2350"]) {
    assert.equal(firmwareName(parseFirmware(text)), null);
  }
});

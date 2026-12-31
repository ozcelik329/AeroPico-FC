(function () {
  const STX_V1 = 0xfe;
  const STX_V2 = 0xfd;
  const MAVLINK_V2_HEADER_LEN = 9;
  const MAVLINK_V2_SIGNATURE_LEN = 13;
  const MAVLINK_V2_INCOMPAT_SIGNED = 0x01;
  const SYS_ID = 255;
  const COMP_ID = 190;

  const MSG = {
    HEARTBEAT: 0,
    SYS_STATUS: 1,
    PARAM_REQUEST_LIST: 21,
    PARAM_VALUE: 22,
    PARAM_SET: 23,
    GPS_RAW_INT: 24,
    ATTITUDE: 30,
    RC_CHANNELS: 65,
    COMMAND_INT: 75,
    COMMAND_LONG: 76,
    COMMAND_ACK: 77,
    AUTOPILOT_VERSION: 148,
    STATUSTEXT: 253
  };

  const DECODE_LENGTH = { 0: 9, 1: 31, 22: 25, 24: 30, 30: 28, 65: 42, 77: 10, 148: 60 };

  const CRC_EXTRA = {
    0: 50,
    1: 124,
    21: 159,
    22: 220,
    23: 168,
    24: 24,
    30: 39,
    65: 118,
    75: 158,
    76: 152,
    77: 143,
    148: 178,
    253: 83
  };

  function crcAccumulate(byte, crc) {
    let tmp = byte ^ (crc & 0xff);
    tmp = (tmp ^ (tmp << 4)) & 0xff;
    return ((crc >> 8) ^ (tmp << 8) ^ (tmp << 3) ^ (tmp >> 4)) & 0xffff;
  }

  function x25(bytes, extra) {
    let crc = 0xffff;
    for (const byte of bytes) crc = crcAccumulate(byte, crc);
    crc = crcAccumulate(extra, crc);
    return crc;
  }

  function writeString(view, offset, length, value) {
    for (let i = 0; i < length; i++) {
      view.setUint8(offset + i, i < value.length ? value.charCodeAt(i) : 0);
    }
  }

  function readString(view, offset, length) {
    let out = "";
    for (let i = 0; i < length; i++) {
      const c = view.getUint8(offset + i);
      if (c === 0) break;
      out += String.fromCharCode(c);
    }
    return out;
  }

  class Encoder {
    constructor() {
      this.seq = 0;
    }

    frame(msgId, payload) {
      const header = new Uint8Array(MAVLINK_V2_HEADER_LEN);
      header[0] = payload.length;
      header[1] = 0; // incompat_flags: signing is intentionally disabled for now.
      header[2] = 0; // compat_flags
      header[3] = this.seq++ & 0xff;
      header[4] = SYS_ID;
      header[5] = COMP_ID;
      header[6] = msgId & 0xff;
      header[7] = (msgId >> 8) & 0xff;
      header[8] = (msgId >> 16) & 0xff;
      const crcBytes = new Uint8Array(header.length + payload.length);
      crcBytes.set(header, 0);
      crcBytes.set(payload, header.length);
      const crc = x25(crcBytes, CRC_EXTRA[msgId] || 0);
      const frame = new Uint8Array(1 + header.length + payload.length + 2);
      frame[0] = STX_V2;
      frame.set(header, 1);
      frame.set(payload, 1 + header.length);
      frame[frame.length - 2] = crc & 0xff;
      frame[frame.length - 1] = crc >> 8;
      return frame;
    }

    paramRequestList(targetSystem = 1, targetComponent = 1) {
      const payload = new Uint8Array(2);
      payload[0] = targetSystem;
      payload[1] = targetComponent;
      return this.frame(MSG.PARAM_REQUEST_LIST, payload);
    }

    heartbeat() {
      const payload = new Uint8Array(9);
      const view = new DataView(payload.buffer);
      view.setUint32(0, 0, true);
      view.setUint8(4, 6); // MAV_TYPE_GCS
      view.setUint8(5, 8); // MAV_AUTOPILOT_INVALID
      view.setUint8(6, 0);
      view.setUint8(7, 4); // MAV_STATE_ACTIVE
      view.setUint8(8, 3); // MAVLink version marker
      return this.frame(MSG.HEARTBEAT, payload);
    }

    paramSet(name, value, targetSystem = 1, targetComponent = 1) {
      const payload = new Uint8Array(23);
      const view = new DataView(payload.buffer);
      if (!/^[A-Z][A-Z0-9_]{0,15}$/.test(name) || !Number.isFinite(value) ||
          !Number.isFinite(Math.fround(value))) throw new RangeError("Invalid MAVLink parameter");
      view.setFloat32(0, value, true);
      view.setUint8(4, targetSystem);
      view.setUint8(5, targetComponent);
      writeString(view, 6, 16, name);
      view.setUint8(22, 9);
      return this.frame(MSG.PARAM_SET, payload);
    }

    commandLong(command, params = [], targetSystem = 1, targetComponent = 1) {
      const payload = new Uint8Array(33);
      const view = new DataView(payload.buffer);
      for (let i = 0; i < 7; i++) {
        const value = i < params.length ? params[i] : 0;
        if (!Number.isFinite(value) || !Number.isFinite(Math.fround(value))) {
          throw new RangeError("Invalid COMMAND_LONG parameter");
        }
        view.setFloat32(i * 4, value, true);
      }
      view.setUint16(28, command, true);
      view.setUint8(30, targetSystem);
      view.setUint8(31, targetComponent);
      view.setUint8(32, 0);
      return this.frame(MSG.COMMAND_LONG, payload);
    }

    aeroPicoService(action, p2 = 0, p3 = 0, p4 = 0) {
      return this.commandLong(31010, [action, p2, p3, p4, 0, 0, 0]);
    }

    // MAV_CMD_USER_2 with MAV_FRAME_GLOBAL. Clearing is explicit. Empty
    // fields must never be interpreted as either a real target or a clear.
    waypoint(latE7, lonE7, radiusM) {
      if (!Number.isInteger(latE7) || Math.abs(latE7) > 900000000 ||
          !Number.isInteger(lonE7) || Math.abs(lonE7) > 1800000000 ||
          !Number.isFinite(radiusM) || radiusM < 50 || radiusM > 2000) {
        throw new RangeError("Invalid waypoint");
      }
      return this.#waypointPacket(latE7, lonE7, radiusM);
    }

    clearWaypoint() {
      return this.#waypointPacket(0, 0, 0);
    }

    #waypointPacket(latE7, lonE7, radiusM) {
      const payload = new Uint8Array(35);
      const view = new DataView(payload.buffer);
      view.setFloat32(0, radiusM, true);
      view.setInt32(16, latE7, true);
      view.setInt32(20, lonE7, true);
      view.setUint16(28, 31011, true);
      payload[30] = payload[31] = 1;
      return this.frame(MSG.COMMAND_INT, payload);
    }

    arm(force = false) {
      return this.commandLong(400, [1, force ? 21196 : 0, 0, 0, 0, 0, 0]);
    }

    disarm(force = false) {
      return this.commandLong(400, [0, force ? 21196 : 0, 0, 0, 0, 0, 0]);
    }
  }

  class Parser {
    constructor(onMessage) {
      this.onMessage = onMessage;
      this.frame = new Uint8Array(255 + 12 + MAVLINK_V2_SIGNATURE_LEN);
      this.reset();
    }

    reset() {
      this.state = "stx";
      this.expected = 0;
      this.index = 0;
      this.protocol = 0;
    }

    pushBytes(bytes) {
      for (const byte of bytes) this.push(byte);
    }

    push(byte) {
      if (this.state === "stx") {
        if (byte === STX_V1 || byte === STX_V2) {
          this.protocol = byte === STX_V2 ? 2 : 1;
          this.frame[0] = byte;
          this.index = 1;
          this.state = "len";
        }
        return;
      }

      if (this.index >= this.frame.length) {
        this.reset();
        return;
      }

      this.frame[this.index++] = byte;
      if (this.state === "len") {
        this.expected = byte + (this.protocol === 2 ? 12 : 8);
        this.state = "body";
        return;
      }

      if (this.protocol === 2 && this.index === 3 && (byte & MAVLINK_V2_INCOMPAT_SIGNED)) {
        this.expected += MAVLINK_V2_SIGNATURE_LEN;
      }

      if (this.index >= this.expected) {
        this.consumeFrame(this.frame);
        this.reset();
      }
    }

    consumeFrame(frame) {
      const protocol = frame[0] === STX_V2 ? 2 : 1;
      const len = frame[1];
      const msgId = protocol === 2
        ? (frame[7] | (frame[8] << 8) | (frame[9] << 16))
        : frame[5];
      if (CRC_EXTRA[msgId] === undefined) return;
      if (protocol === 2 && (frame[2] & ~MAVLINK_V2_INCOMPAT_SIGNED)) return;
      const payloadStart = protocol === 2 ? 10 : 6;
      const payloadEnd = payloadStart + len;
      const crcIn = frame[payloadEnd] | (frame[payloadEnd + 1] << 8);
      const crcBytes = frame.subarray(1, payloadEnd);
      const crcCalc = x25(crcBytes, CRC_EXTRA[msgId] || 0);
      if (crcCalc !== crcIn) return;

      // MAVLink 2 strips trailing zero bytes, including zero ACK results
      // and the high bytes of our 32-bit service action. Verify CRC on
      // the transmitted bytes first, then restore zeros before decoding.
      let payload = frame.subarray(payloadStart, payloadEnd);
      if (protocol === 2 && len > 0 && len < DECODE_LENGTH[msgId]) {
        const padded = new Uint8Array(DECODE_LENGTH[msgId]);
        padded.set(payload);
        payload = padded;
      }
      const view = new DataView(payload.buffer, payload.byteOffset, payload.byteLength);
      const emit = message => this.onMessage({
        sourceSystem: frame[protocol === 2 ? 5 : 3],
        sourceComponent: frame[protocol === 2 ? 6 : 4],
        ...message
      });
      if (msgId === MSG.HEARTBEAT && payload.length >= 9) {
        if (view.getUint8(8) !== 3) return;
        emit({
          type: "heartbeat",
          vehicleType: view.getUint8(4),
          autopilot: view.getUint8(5),
          baseMode: view.getUint8(6),
          systemStatus: view.getUint8(7),
          mavlinkVersion: protocol
        });
        return;
      }

      if (msgId === MSG.ATTITUDE && payload.length >= 28) {
        const values = Array.from({ length: 6 }, (_, i) => view.getFloat32(4 + i * 4, true));
        if (!values.every(Number.isFinite)) return;
        const [roll, pitch, yaw, rollSpeed, pitchSpeed, yawSpeed] = values;
        emit({
          type: "attitude", timeBootMs: view.getUint32(0, true),
          roll, pitch, yaw, rollSpeed, pitchSpeed, yawSpeed
        });
        return;
      }

      if (msgId === MSG.RC_CHANNELS && payload.length >= 42) {
        const count = view.getUint8(40);
        const channels = Array.from({ length: Math.min(count, 18) }, (_, i) => {
          const pulse = view.getUint16(4 + i * 2, true);
          return pulse === 65535 || pulse === 0 ? null : pulse;
        });
        emit({
          type: "rcChannels", timeBootMs: view.getUint32(0, true),
          count, channels, rssi: view.getUint8(41)
        });
        return;
      }

      if (msgId === MSG.GPS_RAW_INT && payload.length >= 30) {
        const fixType = view.getUint8(28);
        const latE7 = view.getInt32(8, true);
        const lonE7 = view.getInt32(12, true);
        const hdop = view.getUint16(20, true);
        const cog = view.getUint16(26, true);
        // GGA from this board only supports the conservative 2D type.
        // Do not infer a usable solution from satellite count or a coordinate.
        const located = fixType === 2 && Math.abs(latE7) <= 900000000 &&
          Math.abs(lonE7) <= 1800000000;
        emit({
          type: "gpsRawInt", fixType, timeUs: view.getBigUint64(0, true).toString(),
          latitude: located ? latE7 / 1e7 : null,
          longitude: located ? lonE7 / 1e7 : null,
          altitudeM: located ? view.getInt32(16, true) / 1000 : null,
          hdop: located && hdop !== 65535 && hdop !== 0 ? hdop / 100 : null,
          courseDeg: located && cog < 36000 ? cog / 100 : null
        });
        return;
      }

      if (msgId === MSG.PARAM_VALUE && payload.length >= 25) {
        emit({
          type: "param",
          paramType: view.getUint8(24),
          name: readString(view, 8, 16),
          value: view.getFloat32(0, true),
          count: view.getUint16(4, true),
          index: view.getUint16(6, true)
        });
        return;
      }

      if (msgId === MSG.SYS_STATUS && payload.length >= 31) {
        emit({
          type: "sysStatus",
          onboardControlSensorsPresent: view.getUint32(0, true),
          onboardControlSensorsEnabled: view.getUint32(4, true),
          onboardControlSensorsHealth: view.getUint32(8, true),
          voltageBatteryMv: view.getUint16(14, true),
          currentBatteryCa: view.getInt16(16, true),
          batteryRemaining: view.getInt8(30)
        });
        return;
      }

      if (msgId === MSG.COMMAND_ACK && payload.length >= 3) {
        emit({
          type: "commandAck",
          command: view.getUint16(0, true),
          result: view.getUint8(2),
          progress: payload.length >= 4 ? view.getUint8(3) : 0,
          resultParam2: payload.length >= 8 ? view.getInt32(4, true) : 0,
          targetSystem: payload.length >= 9 ? view.getUint8(8) : 0,
          targetComponent: payload.length >= 10 ? view.getUint8(9) : 0
        });
        return;
      }

      if (msgId === MSG.AUTOPILOT_VERSION && payload.length >= 60) {
        emit({
          type: "autopilotVersion",
          flightSwVersion: view.getUint32(16, true),
          boardVersion: view.getUint32(28, true),
          flightCustomVersion: readString(view, 36, 8),
          vendorId: view.getUint16(32, true),
          productId: view.getUint16(34, true)
        });
        return;
      }

      if (msgId === MSG.STATUSTEXT && payload.length >= 2) {
        emit({
          type: "statusText",
          sequence: frame[protocol === 2 ? 4 : 2],
          severity: view.getUint8(0),
          text: readString(view, 1, Math.min(50, payload.length - 1))
        });
      }
    }
  }

  window.AeroPicoMavlink = { Encoder, Parser };
})();

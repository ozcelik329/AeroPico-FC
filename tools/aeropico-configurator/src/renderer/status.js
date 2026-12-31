(function () {
  "use strict";

  // These messages are a cached boot scan. Never use them as liveness.
  function parseI2cDiagnostics(line) {
    const text = line.trim().toUpperCase();
    const result = {
      hasI2c: false, hasUsefulScan: false, ackReportSeen: false, regReportSeen: false,
      idReportSeen: false, regValReportSeen: false, ackNone: false, regNone: false,
      ack: new Set(), reg: new Set(), ids: {}
    };
    const scan = text.match(/^I2C_(ACK|REG)\s+(NONE|0X[0-7][0-9A-F](?:\s+0X[0-7][0-9A-F])*)$/);
    const id = text.match(/^I2C_ID\s+MPU=(0X[0-9A-F]{2}|--(?:[0-9A-F]{2})?)\s+BARO=(0X[0-9A-F]{2}|--(?:[0-9A-F]{2})?)$/);
    const registers = text.match(/^I2C_REGVAL\s+68:75=((?:--)?[0-9A-F]{2})\s+77:D0=((?:--)?[0-9A-F]{2})$/);
    if (scan) {
      const key = scan[1].toLowerCase();
      result[key + "ReportSeen"] = true;
      if (scan[2] === "NONE") result[key + "None"] = true;
      else for (const token of scan[2].split(/\s+/)) result[key].add(token.slice(2));
    } else if (id || registers) {
      const match = id || registers;
      result.idReportSeen = Boolean(id);
      result.regValReportSeen = Boolean(registers);
      for (const [index, key] of [[1, "mpu"], [2, "baro"]]) {
        if (!match[index].startsWith("--")) result.ids[key] = match[index].replace(/^0X/, "");
      }
    } else return result;
    result.hasI2c = true;
    result.hasUsefulScan = Boolean(result.ack.size || result.reg.size || result.ids.mpu || result.ids.baro);
    return result;
  }

  function matchesAck(ack, pending) {
    if (!pending || ack.command !== pending.mavCommand ||
        ack.sourceSystem !== 1 || ack.sourceComponent !== 1 ||
        (ack.targetSystem && ack.targetSystem !== 255) ||
        (ack.targetComponent && ack.targetComponent !== 190)) return false;
    if (ack.command === 31010) return pending.action > 0 && ack.resultParam2 === pending.action;
    if (ack.command === 31011) {
      return ack.targetSystem === 255 && ack.targetComponent === 190 &&
        (pending.action === 1 || pending.action === 2) && ack.resultParam2 === pending.action;
    }
    if (ack.command === 400) {
      const tags = { ARM: 1, DISARM: 2, BENCH_FORCE_ARM: 3 };
      return ack.resultParam2 > 0 && ack.resultParam2 === tags[pending.command];
    }
    return true;
  }

  function sensorState(message, mask) {
    if ((message.onboardControlSensorsEnabled & mask) !== mask) return "disabled";
    if ((message.onboardControlSensorsPresent & mask) !== mask ||
        (message.onboardControlSensorsHealth & mask) !== mask) return "bad";
    return "ok";
  }

  const armBits = [
    "RC kaybı", "sensör", "kestirim", "zamanlama", "batarya", "çıkış", "watchdog",
    "RC kapalı", "eski örnek", "önce DISARM", "RC override", "jumper",
    "ön kontrol", "çıkış/servis meşgul", "gaz yüksek", "ön kontrol süresi doldu"
  ];

  function armDenial(text) {
    const denial = text.match(/^ARM_DENIED\s+([A-Z_]+)(?:\s+MASK=0X([0-9A-F]{1,4}))?$/);
    if (!denial) return null;
    const mask = Number.parseInt(denial[2] || "0", 16);
    const flags = armBits.filter((_, i) => mask & (1 << i));
    return flags.length ? `ARM reddi · ${flags.join(", ")} (0x${denial[2]})` : `ARM reddi · ${denial[1]}`;
  }

  function servoFields(surface, pulse, duration) {
    const raw = [surface, pulse, duration];
    if (!raw.every(value => typeof value === "string" && /^\d+$/.test(value))) return null;
    const fields = raw.map(Number);
    const [channel, us, ms] = fields;
    if (channel > 3 || us < 1000 || us > 2000 || ms < 100 || ms > 1500) return null;
    return fields;
  }

  // AUTOPILOT_VERSION stores the same RC type byte for all prereleases.
  // Its eight custom bytes truncate the RC number. Only the complete
  // RP2350 announcement identifies the release and output profile.
  function parseFirmware(text) {
    const match = /^FW_VERSION\s+(v?\d+\.\d+\.\d+(?:-[a-z0-9]+(?:[.-][a-z0-9]+)*)?(?:\+[a-z0-9.-]+)?)\s+RP2350\s*$/i.exec(text);
    return match ? match[1] : null;
  }

  function firmwareName(version) {
    if (!version) return null;
    const rc = /-rc(\d+)(?=$|[.+-])/i.exec(version);
    const profile = /-bench(?:$|[.+-])/i.test(version) ? " · Bench" : "";
    return "AeroPico FC · " + (rc ? "RC" + rc[1] + profile : version);
  }

  window.AeroPicoStatus = { parseFirmware, firmwareName, parseI2cDiagnostics, matchesAck, sensorState, armDenial, servoFields };
})();

(function () {
  "use strict";

  const modes = ["MANUAL", "AUTO", "RETURN_HOME", "EMERGENCY_GLIDE"];
  const reasons = {
    DISARMED: "Kart DISARM durumunda", MANUAL: "Pilot kontrolü", BENCH: "Tezgâh oturumu",
    FAULT: "Uçuş sistemi arızası", RC_LOSS: "RC bağlantısı yok", OVERRIDE: "Pilot devraldı",
    IMU_LOSS: "IMU ölçümü yok", SWITCH_RESET: "Önce manuel moda dönün",
    NO_FIX: "Konum yok", WEAK_FIX: "Konum kalitesi yetersiz", NO_HOME: "Ev noktası yok",
    NO_WAYPOINT: "Hedef yok", WP_OUTSIDE: "Hedef bölgesi sınır dışında",
    NO_HEADING: "Geçerli yer izi yok", AUTO: "Hedefe yönelim", RETURN_HOME: "Eve dönüş",
    FENCE_RETURN: "Sınır nedeniyle eve dönüş", ARRIVED: "Varış bölgesinde",
    EMERGENCY_GLIDE: "Acil süzülüş", BAD_REQUEST: "Geçersiz mod"
  };

  function parseNav(text) {
    const match = /^NAV M=([0-3]) R=([A-Z_]+) H=([01]) W=([01]) F=([01]) S=(\d{1,2}|255) O=([01])$/.exec(text);
    if (!match || !Object.hasOwn(reasons, match[2])) return null;
    return {
      mode: modes[match[1]], reason: match[2], home: match[3] === "1",
      waypoint: match[4] === "1", breach: match[5] === "1",
      satellites: match[6] === "255" ? null : Number(match[6]), output: match[7] === "1"
    };
  }

  // Parse decimal degrees with up to E7 precision. Accept the Turkish comma
  // as well as a dot. Empty strings, exponents and implicit rounding are unsafe.
  function waypointFields(lat, lon, radius) {
    const degree = /^[-+]?\d{1,3}(?:[.,]\d{1,7})?$/;
    if (![lat, lon].every(v => typeof v === "string" && degree.test(v)) ||
        typeof radius !== "string" || !/^\d{1,4}(?:[.,]\d{1,2})?$/.test(radius)) return null;
    const [latE7, lonE7] = [lat, lon].map(v => Math.round(Number(v.replace(",", ".")) * 1e7));
    const radiusM = Number(radius.replace(",", "."));
    if (Math.abs(latE7) > 900000000 || Math.abs(lonE7) > 1800000000 ||
        radiusM < 50 || radiusM > 2000) return null;
    return [latE7, lonE7, radiusM];
  }

  function fresh(sample, now) {
    return sample && now >= sample.at && now - sample.at < 3000 ? sample : null;
  }

  function fenceText(nav, home, usable) {
    if (!nav?.home) return null;
    if (nav.breach) return "İhlal";
    // Firmware can retain home across an inhibit. F=0 alone cannot prove
    // that a distance was evaluated for this specific report.
    if (!usable || !home?.fenceChecked || home.at < nav.at ||
        ["BENCH", "FAULT", "RC_LOSS", "IMU_LOSS", "NO_FIX", "WEAK_FIX"].includes(nav.reason)) {
      return "Doğrulanmadı";
    }
    return "İhlal yok";
  }

  function waypointBlock(ctx, raw, nav) {
    if (!ctx.online) return "Güncel heartbeat bekleniyor.";
    if (!ctx.disarmed) return "Hedef değişikliği için DISARM gerekli.";
    if (ctx.reboot) return "Ayarı flash’a kaydedip kartı yeniden başlatın.";
    if (ctx.enabled === null) return "EN_GPS bilgisi bekleniyor.";
    if (ctx.enabled !== 1) return "GPS kapalı. Modül ayarlarında etkinleştirin.";
    if (ctx.conflict) return "GP8 veya GP9 başka bir işleve atanmış.";
    if (ctx.busy) return "Önce bekleyen işlemi tamamlayın.";
    if (!raw || !nav || nav.reason !== "DISARMED" || nav.mode !== "MANUAL") {
      return "Güncel GPS ve DISARM durum raporu bekleniyor.";
    }
    return "";
  }

  function benchFirmware(version) {
    return typeof version === "string" && /-bench(?:$|[.+-])/i.test(version);
  }

  function gpsPin(gpio) {
    return gpio === 8 || gpio === 9;
  }

  class Panel {
    constructor(context, submit) {
      this.context = context;
      this.track = new window.AeroPicoTrack.Track();
      this.fields = ["wpLat", "wpLon", "wpRadius"].map(id => document.getElementById(id));
      this.stage = document.getElementById("wpStage");
      this.clear = document.getElementById("wpClear");
      for (const field of this.fields) field.addEventListener("input", () => this.render());
      this.stage.addEventListener("click", () => {
        const fields = this.values();
        if (fields && !this.block()) submit(fields);
      });
      this.clear.addEventListener("click", () => {
        if (!this.block()) submit(null);
      });
      this.reset();
    }

    reset() {
      this.raw = this.nav = this.home = this.target = null;
      this.track.update(null, null, null, false, "Konum bekleniyor");
      for (const field of this.fields) field.value = field.defaultValue;
    }

    receiveRaw(message) {
      const at = this.raw && this.raw.timeUs === message.timeUs && message.fixType === 2
        ? this.raw.at : Date.now();
      this.raw = { ...message, at };
      this.render();
    }

    receiveStatus(line, sequence) {
      const at = Date.now();
      if (line.startsWith("NAV ")) {
        const report = parseNav(line);
        this.nav = report && { ...report, at, sequence };
        this.home = this.target = null;
      } else {
        const point = window.AeroPicoTrack.parsePoint(line);
        const field = line.startsWith("NAV_HOME ") ? "home" : "target";
        // Each NAV report is followed immediately by HOME (when set),
        // then WP (when set). Do not mix coordinates across lost reports.
        const nav = this.nav;
        const offset = field === "target" && nav?.home ? 2 : 1;
        const expected = nav && ((nav.sequence + offset) & 255);
        const paired = nav && Number.isInteger(nav.sequence) && sequence === expected &&
          at >= nav.at && at - nav.at < 500 && (field === "home" ? nav.home : nav.waypoint);
        this[field] = point && paired ? { ...point, at } : null;
      }
      this.render();
    }

    values() {
      return waypointFields(...this.fields.map(field => field.value));
    }

    block(sending = false) {
      const now = Date.now();
      return waypointBlock(this.context(sending), fresh(this.raw, now), fresh(this.nav, now));
    }

    render() {
      const now = Date.now();
      const ctx = this.context(false);
      // Telemetry can arrive before the parameter list. Only explicit
      // EN_GPS=1 enables writes, regardless of the displayed data.
      const on = ctx.online && ctx.enabled !== 0 && !ctx.reboot;
      const raw = on ? fresh(this.raw, now) : null;
      const nav = on ? fresh(this.nav, now) : null;
      const located = raw && raw.latitude !== null && raw.longitude !== null;
      const home = nav?.home ? fresh(this.home, now) : null;
      const target = nav?.waypoint ? fresh(this.target, now) : null;
      const empty = !ctx.online ? "Bağlantı bekleniyor" : ctx.reboot ? "Yeniden başlatın" :
        ctx.enabled === 0 ? "GPS kapalı" : this.raw && !raw ? "GPS verisi güncel değil" : "Konum bekleniyor";
      this.track.update(located ? raw : null, home, target, Boolean(nav?.breach), empty);
      const text = (id, value) => {
        const el = document.getElementById(id);
        const display = value == null ? "—" : String(value);
        if (el.textContent !== display) el.textContent = display;
      };
      const { leg, label } = window.AeroPicoTrack;
      const coords = point => point.latitude.toFixed(7) + "°, " + point.longitude.toFixed(7) + "°";
      text("gpsAge", located ? ((now - raw.at) / 1000).toFixed(1) + " sn önce" : null);
      text("gpsToHome", located ? label(leg(raw, home)) : null);
      text("gpsToTarget", located ? label(leg(raw, target)) : null);
      text("gpsHomeCoord", home ? "Ev · " + coords(home) + " · Sınır " + home.radius + " m" :
        nav?.home ? "Ev koordinatı bildirilmedi." : "");
      text("gpsTargetCoord", target ? "Hedef · " + coords(target) :
        nav?.waypoint ? "Hedef koordinatı bildirilmedi." : "");
      text("gpsFix", !raw ? "Bekliyor" : located ? "2D · GGA" :
        raw.fixType === 0 ? "Veri yok" : raw.fixType === 1 ? "Konum yok" : "Geçersiz");
      text("gpsPosition", located ? coords(raw) : null);
      const weak = located && ((nav?.satellites != null && nav.satellites < 6) ||
        (raw.hdop != null && raw.hdop > 2.5));
      const usable = located && nav?.satellites != null && raw.hdop != null && !weak && ctx.healthy;
      text("gpsQuality", !located ? "Konum ölçümü bekleniyor." :
        weak ? "Zayıf konum · En az 6 uydu ve HDOP ≤ 2,50 gerekir." :
        usable ? "Kart konum kalitesini doğruladı." : "Konum kalitesi doğrulanmadı.");
      document.getElementById("gpsQuality").classList.toggle("gps-danger", Boolean(weak));
      text("gpsAltitude", located ? raw.altitudeM.toFixed(1) + " m" : null);
      text("gpsCourse", raw?.courseDeg != null ? raw.courseDeg.toFixed(2) + "°" : null);
      text("gpsHdop", raw?.hdop?.toFixed(2));
      text("gpsSatellites", nav?.satellites);
      text("gpsMode", nav?.mode);
      text("gpsReason", nav ? reasons[nav.reason] + " · " + nav.reason : "NAV raporu bekleniyor.");
      text("gpsControl", !nav ? "Çıkış bilgisi yok" :
        nav.output ? "Yönlendirme çıkışı etkin" : "Yalnızca izleme · Otomatik çıkış yok");
      text("gpsHome", nav ? nav.home ? "Var" : "Yok" : null);
      text("gpsWaypoint", nav ? nav.waypoint ? "Yüklü" : "Yok" : null);
      // F=0 without home or usable GPS does not prove we are inside.
      text("gpsFence", fenceText(nav, home, usable));
      document.getElementById("gpsFence").classList.toggle("gps-danger", Boolean(nav?.breach));
      const block = waypointBlock(ctx, raw, nav);
      const invalid = !this.values();
      this.stage.disabled = Boolean(block || invalid);
      this.clear.disabled = Boolean(block || !nav?.waypoint);
      text("wpStatus", block || (invalid ? "Enlem, boylam ve 50–2000 m yarıçap girin." :
        "Hedef geçicidir. DISARM sonrasında silinir."));
    }
  }

  window.AeroPicoNav = { Panel, parseNav, waypointFields, waypointBlock, fresh, benchFirmware, gpsPin, fenceText };
})();

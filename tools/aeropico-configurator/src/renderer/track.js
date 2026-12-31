(function () {
  "use strict";

  // The NAV flags indicate presence, never coordinates. Older releases
  // can still show a local track without guessing a home or a target.
  function parsePoint(line) {
    const home = /^NAV_HOME ([+-]?\d{1,10}) ([+-]?\d{1,10}) (\d{1,4}(?:\.\d{1,2})?)(?: V=([01]))?$/.exec(line);
    const point = home || /^NAV_WP ([+-]?\d{1,10}) ([+-]?\d{1,10})$/.exec(line);
    if (!point) return null;
    const latitude = Number(point[1]) / 1e7;
    const longitude = Number(point[2]) / 1e7;
    const radius = home ? Number(point[3]) : null;
    if (Math.abs(latitude) > 90 || Math.abs(longitude) > 180 ||
        (home && (radius < 50 || radius > 2000))) return null;
    const result = { latitude, longitude, radius };
    if (home && home[4] != null) result.fenceChecked = home[4] === "1";
    return result;
  }

  // Azimuthal equidistant projection centred at the current GPS measurement.
  // Bearings are from true north. No inference from course over ground.
  function leg(origin, point) {
    if (!origin || !point) return null;
    const rad = Math.PI / 180;
    const a = origin.latitude * rad, b = point.latitude * rad;
    const delta = (point.longitude - origin.longitude) * rad;
    const east = Math.cos(b) * Math.sin(delta);
    const north = Math.cos(a) * Math.sin(b) - Math.sin(a) * Math.cos(b) * Math.cos(delta);
    const dot = Math.sin(a) * Math.sin(b) + Math.cos(a) * Math.cos(b) * Math.cos(delta);
    const distance = 6371008.8 * Math.atan2(Math.hypot(east, north), dot);
    const angle = Math.atan2(east, north);
    const bearing = distance < 0.5 ? null : (angle / rad + 360) % 360;
    return { distance, bearing, x: distance * Math.sin(angle), y: -distance * Math.cos(angle) };
  }

  function range(m) {
    return m < 1000 ? Math.round(m) + " m" : (m / 1000).toFixed(2) + " km";
  }

  function label(vector) {
    if (!vector) return "—";
    return range(vector.distance) + (vector.bearing == null ? "" : " · " + Math.round(vector.bearing) % 360 + "°");
  }

  class Track {
    constructor() {
      this.canvas = document.getElementById("gpsMap");
      this.zoom = document.getElementById("gpsZoom");
      this.focusTrace = false;
      this.zoom.addEventListener("click", () => {
        this.focusTrace = !this.focusTrace;
        this.draw();
      });
      this.clear = document.getElementById("gpsClearTrace");
      this.clear.addEventListener("click", () => {
        this.trail = this.trail.slice(-1);
        this.draw();
      });
      this.trail = [];
      this.observer = new ResizeObserver(() => this.draw());
      this.observer.observe(this.canvas);
      const panel = document.querySelector(".gps-panel");
      const dock = panel.parentElement;
      const dialog = document.getElementById("gpsDialog");
      const expand = () => {
        document.getElementById("gpsDialogBody").append(panel);
        dialog.showModal();
      };
      for (const id of ["gpsExpand", "gpsOpen"]) document.getElementById(id).addEventListener("click", expand);
      document.getElementById("gpsClose").addEventListener("click", () => dialog.close());
      dialog.addEventListener("close", () => {
        this.focusTrace = false;
        dock.append(panel);
        this.draw();
      });
    }

    update(raw, home, target, breach, message) {
      const last = this.trail.at(-1);
      if (!raw || (last && (raw.at < last.at || raw.at - last.at >= 3000))) this.trail = [];
      if (raw && raw.timeUs !== last?.timeUs) {
        this.trail.push(raw);
        if (this.trail.length > 120) this.trail.shift();
      }
      const changed = this.raw !== raw || this.home !== home || this.target !== target ||
        this.breach !== breach || this.message !== message;
      Object.assign(this, { raw, home, target, breach, message });
      if (changed) this.draw();
    }

    draw() {
      const canvas = this.canvas;
      this.clear.disabled = this.trail.length < 2;
      this.zoom.disabled = !this.raw || !(this.home || this.target);
      if (this.zoom.disabled) this.focusTrace = false;
      this.zoom.setAttribute("aria-pressed", String(this.focusTrace));
      this.zoom.textContent = this.focusTrace ? "Tümünü göster" : "İze odaklan";
      canvas.dataset.fix = this.raw ? "yes" : "no";
      canvas.dataset.samples = String(this.trail.length);
      const width = canvas.clientWidth, height = canvas.clientHeight;
      if (!width || !height) return;
      const pixel = Math.min(3, window.devicePixelRatio || 1);
      canvas.width = Math.round(width * pixel);
      canvas.height = Math.round(height * pixel);
      const ctx = canvas.getContext("2d");
      ctx.scale(pixel, pixel);
      ctx.lineJoin = "round";
      ctx.lineCap = "round";
      const line = (points, color, size = 1, dash = []) => {
        ctx.strokeStyle = color;
        ctx.lineWidth = size;
        ctx.setLineDash(dash);
        ctx.beginPath();
        for (const [x, y] of points) ctx.lineTo(x, y);
        ctx.stroke();
        ctx.setLineDash([]);
      };
      const text = (str, x, y, color = "#dfecff") => {
        ctx.fillStyle = color;
        ctx.fillText(str, x, y);
      };
      const circle = (x, y, radius, color, stroke) => {
        ctx.beginPath();
        ctx.arc(x, y, radius, 0, Math.PI * 2);
        ctx.fillStyle = color;
        ctx.fill();
        ctx.strokeStyle = stroke;
        ctx.lineWidth = 1.5;
        ctx.stroke();
      };
      ctx.font = "600 11px system-ui";
      ctx.textAlign = "center";
      const cx = width / 2, cy = height / 2;
      const home = leg(this.raw, this.home), wp = leg(this.raw, this.target);
      const points = this.trail.map(p => leg(this.raw, p));
      const radius = this.home?.radius || 0;
      const extent = axis => Math.max(20, ...points.map(p => Math.abs(p[axis])),
        this.focusTrace ? 0 : Math.abs(wp?.[axis] || 0),
        this.focusTrace ? 0 : Math.abs(home?.[axis] || 0) + radius);
      const maxX = extent("x"), maxY = extent("y");
      const scale = Math.max(0.000001, Math.min((cx - 24) / maxX, (cy - 24) / maxY));
      const unit = Math.pow(10, Math.floor(Math.log10(50 / scale)));
      const step = [5, 2, 1].find(n => n * unit * scale <= 50) * unit;
      const gap = step * scale;
      const xy = p => [cx + scale * p.x, cy + scale * p.y];
      for (let x = cx % gap; x < width; x += gap) line([[x, 0], [x, height]], "#223b54");
      for (let y = cy % gap; y < height; y += gap) line([[0, y], [width, y]], "#223b54");
      text("K", width - 17, 17);
      line([[width - 21, 28], [width - 17, 22], [width - 13, 28]], "#dfecff", 2);
      if (!this.raw) {
        text(this.message || "Konum bekleniyor", cx, cy + 4);
        return;
      }
      const marker = (point, glyph, color) => {
        const [x, y] = xy(point);
        line([[cx, cy], [x, y]], color, 1.5, [4, 4]);
        // Keep the true anchor visible even when two positions coincide.
        if (x < 4 || y < 4 || x > width - 4 || y > height - 4) return;
        const tagX = Math.max(10, Math.min(width - 10, x + (glyph === "E" ? -15 : 15)));
        const tagY = Math.max(10, Math.min(height - 10, y + (y < cy ? -18 : 18)));
        line([[x, y], [tagX, tagY]], color, 1);
        circle(x, y, 2.5, color, "#0f2037");
        circle(tagX, tagY, 8, color, "#0f2037");
        text(glyph, tagX, tagY + 4, "#0f2037");
      };
      if (home) {
        const color = this.breach ? "#ff8989" : "#54e3bf";
        circle(...xy(home), scale * radius, color + "11", color);
        marker(home, "E", "#54e3bf");
      }
      if (wp) marker(wp, "H", "#ffd17e");
      line(points.map(xy), "#73b6ff", 2.5);
      circle(cx, cy, 6, "#2588ff", "white");
      if (this.raw.courseDeg != null) {
        ctx.save();
        ctx.translate(cx, cy);
        ctx.rotate(this.raw.courseDeg * Math.PI / 180);
        line([[-5, -10], [0, -16], [5, -10]], "#cceaff", 2);
        ctx.restore();
      }
      line([[12, height - 15], [12, height - 11], [12 + gap, height - 11], [12 + gap, height - 15]], "#cceaff", 1.5);
      ctx.textAlign = "left";
      text(range(step), 19 + gap, height - 8);
    }
  }

  window.AeroPicoTrack = { Track, parsePoint, leg, label };
})();

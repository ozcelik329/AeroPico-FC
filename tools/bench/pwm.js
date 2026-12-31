"use strict";

// Every CSV row is a simultaneous snapshot of all four logic levels.
function analyzePwm(csv) {
  const names = ["GP16", "GP17", "GP18", "GP19"];
  const maxWidth = [1610, 1510, 1510, 1010];
  const eps = 0.00001; // microseconds, for decimal-to-binary conversion
  const near = (value, target, tolerance) => Math.abs(value - target) <= tolerance + eps;
  const fail = message => { throw new Error(message); };
  const rows = csv.trim().split(/\r?\n/);
  const header = rows[0].split(",").map(s => s.trim());
  if (!["Time [s]", "Zaman [s]"].includes(header[0]) ||
      header.length !== 5 || !names.every((n, i) => header[i + 1] === n)) {
    fail("Başlık veya kanal sırası yanlış. Aşağıdaki CSV biçimini kullanın.");
  }
  if (rows.length < 3) fail("Kayıtta yeterli veri yok.");

  const channels = names.map(name => ({ name, pulses: [], periods: [], widths: [] }));
  let start, end, previous, initial;
  for (let row = 1; row < rows.length; row++) {
    const cells = rows[row].split(",").map(s => s.trim());
    if (cells.length !== 5 || !cells.slice(1).every(s => s === "0" || s === "1")) {
      fail(`Satır ${row + 1} geçersiz. Dört kanalın her biri 0 veya 1 olmalı.`);
    }
    const t = Number(cells[0]) * 1e6;
    if (!/^[+-]?(?:\d+\.?\d*|\.\d+)(?:e[+-]?\d+)?$/i.test(cells[0]) ||
        !Number.isFinite(t) || (previous && t <= end)) {
      fail(`Satır ${row + 1} için saniye değerini kontrol edin. Zaman kesin artmalı.`);
    }
    const levels = cells.slice(1);
    if (!previous) {
      start = t;
      initial = levels;
    } else {
      channels.forEach(({ name, pulses, periods, widths }, i) => {
        if (levels[i] === previous[i]) return;
        const last = pulses[pulses.length - 1];
        if (levels[i] === "1") {
          if (last) {
            const period = t - last.rise;
            if (!near(period, 20000, 100)) fail(`${name} periyodu ${period.toFixed(2)} µs. Satır ${row + 1} yakınında kayıp veya fazladan darbe olabilir.`);
            periods.push(period);
          }
          pulses.push({ rise: t });
        } else if (last) {
          // If the capture started high there is no rise for its first fall.
          const width = t - last.rise;
          const target = i === 3 ? 1000 : 1500;
          if (!near(width, target, 10) && !(i === 0 && near(width, 1600, 10))) {
            fail(`${name}${i === 3 ? " gaz" : ""} darbesi ${width.toFixed(2)} µs ile sınır dışında. Satır ${row + 1}.`);
          }
          last.width = width;
          widths.push(width);
        } else if (t - start > maxWidth[i] + eps) {
          fail(`${name} kaydın başında izin verilenden uzun süre yüksek kalmış.`);
        }
      });
    }
    previous = levels;
    end = t;
  }

  // Match by rising edge, never by array index. A cut through staggered
  // edges at the capture boundary may leave one channel with one fewer pulse.
  for (const { name, pulses } of channels) {
    if (!pulses.length || pulses[0].rise - start > 20100 + eps ||
        end - pulses[pulses.length - 1].rise > 20100 + eps) {
      fail(`${name} kaydın başında veya sonunda yükselen kenar eksik.`);
    }
  }
  const index = [0, 0, 0, 0];
  const states = [];
  let maxSkew = 0;
  for (;;) {
    const next = channels.map((c, i) => c.pulses[index[i]]);
    const first = Math.min(...next.map(p => p ? p.rise : Infinity));
    if (first === Infinity) break;
    let complete = true;
    for (let i = 0; i < 4; i++) {
      const p = next[i];
      if (!p || p.rise - first > 100 + eps) {
        const cutAtStart = first - start <= 100 + eps && initial[i] === "1" && index[i] === 0;
        const cutAtEnd = !p && end - first <= 100 + eps && previous[i] === "0";
        if (!cutAtStart && !cutAtEnd) {
          fail(`${names[i]} yükselen kenarı eksik veya hizasız. Kayıt başlangıcından ${((first - start) / 1000).toFixed(2)} ms sonra.`);
        }
        complete = false;
        continue;
      }
      index[i]++;
      if (p.width === undefined) {
        if (end - p.rise > maxWidth[i] + eps) fail(`${names[i]} son darbesi fazla uzun veya düşen kenarı eksik.`);
        complete = false;
      }
    }
    if (!complete) continue;
    maxSkew = Math.max(maxSkew, ...next.map(p => p.rise - first));
    states.push(near(next[0].width, 1600, 10));
  }

  const before = states.indexOf(true);
  if (before < 0) fail("Dört kanalda eşleşen tam GP16 test darbesi bulunamadı.");
  if (channels[0].widths.filter(w => near(w, 1600, 10)).length !== states.filter(Boolean).length) {
    fail("Kayıt sınırında diğer kanallarla eşleşmeyen GP16 test darbesi var.");
  }
  const last = states.lastIndexOf(true);
  const active = last - before + 1;
  const after = states.length - last - 1;
  if (before < 10 || after < 10) fail(`Test öncesi ${before}, sonrası ${after} tam merkez darbesi var. Her iki tarafta en az 10 gerekli.`);
  if (states.slice(before, last + 1).includes(false)) fail("GP16 test dizisi kesintili. Tek bir 1600 µs dizisi gerekli.");
  if (active < 33 || active > 37) fail(`GP16 testinde ${active} ardışık darbe var. 33–37 bekleniyor.`);

  function range(values) {
    return values.reduce(([lo, hi], v) => [Math.min(lo, v), Math.max(hi, v)], [Infinity, -Infinity]);
  }
  return {
    before, active, after, maxSkew,
    channels: channels.map(c => ({ name: c.name, width: range(c.widths), period: range(c.periods) }))
  };
}

if (typeof module !== "undefined") module.exports = { analyzePwm };

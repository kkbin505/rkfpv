// Vibration viewer for a blackbox log (fpv blackbox vibe -> bbvibe on the
// board): the gyro's spectrogram (time across, frequency up, colour =
// strength) under the DVR video it was recorded with, and on the video the
// vibration level of the moment, so you see when it shakes and at what
// frequency. Click the spectrogram to jump there in the video.
//
// .vibe file (src/bbvibe.c): "RKVIBE1\n", u32 LE length, that much JSON,
// then cols x channels x bins bytes (spectrum) and cols x channels bytes
// (band level); a byte is 0 for no data, else 1..255 for db_min..db_max.

import * as board from "./board.js";
import { t } from "./i18n.js";

// colour scale in dB re 1 deg/s: fixed, so two flights compare
const SHOW_MIN = -20, SHOW_MAX = 40;
const AXES = ["roll", "pitch", "yaw"];
const TRACE_S = 5;

// inferno (perceptually uniform, dark to bright), polynomial fit
const LUT = (() => {
  const c = [[0.000218940369, 0.001651004631, -0.019480898437], [0.106513419486, 0.563956436788, 3.932712388889],
    [11.602493082472, -3.972853965666, -15.942394106291], [-41.703996131395, 17.436398882053, 44.354145198728],
    [77.162935699427, -33.402358942101, -81.807309257390], [-71.319428244992, 32.626064263977, 73.209519858032],
    [25.131126224773, -12.242668952386, -23.070325002872]];
  const lut = new Uint8ClampedArray(256 * 3);
  for (let i = 0; i < 256; i++) {
    const x = i / 255;
    for (let ch = 0; ch < 3; ch++) {
      let v = 0;
      for (let k = 6; k >= 0; k--) v = v * x + c[k][ch];
      lut[i * 3 + ch] = Math.round(Math.min(1, Math.max(0, v)) * 255);
    }
  }
  return lut;
})();
const lutIndex = (db) => Math.round(Math.min(1, Math.max(0, (db - SHOW_MIN) / (SHOW_MAX - SHOW_MIN))) * 255);
const lutCss = (db) => { const i = lutIndex(db) * 3; return `rgb(${LUT[i]},${LUT[i + 1]},${LUT[i + 2]})`; };

export function parseVibe(bytes) {
  if (new TextDecoder().decode(bytes.subarray(0, 8)) !== "RKVIBE1\n") throw new Error("not a .vibe file");
  const n = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength).getUint32(8, true);
  const h = JSON.parse(new TextDecoder().decode(bytes.subarray(12, 12 + n)));
  const nch = h.channels.length, cells = h.cols * nch, off = 12 + n;
  if (bytes.length < off + cells * (h.bins + 1)) throw new Error(".vibe file cut short");
  return { h, nch, spec: bytes.subarray(off, off + cells * h.bins),
    level: bytes.subarray(off + cells * h.bins, off + cells * (h.bins + 1)) };
}

const fmtT = (s) => {
  const neg = s < 0;
  s = Math.abs(s);
  const m = Math.floor(s / 60);
  return `${neg ? "-" : ""}${m}:${(s - 60 * m).toFixed(1).padStart(4, "0")}`;
};
const esc = (s) => String(s).replace(/[&<>"']/g, (c) => `&#${c.charCodeAt(0)};`);

// the viewer for one .bbl; `files` is the DVR list (to find its video)
export async function openVibe(bbl, files, toast) {
  const dlg = document.createElement("dialog");
  dlg.className = "vibe";
  dlg.innerHTML = `
    <header><h3></h3><select class="vlog" hidden></select><span class="vinfo sub"></span>
      <button class="ghost vclose">${esc(t("vibe.close"))}</button></header>
    <div class="vbody"><p class="vwait">${esc(t("vibe.analysing"))}</p></div>`;
  dlg.querySelector("h3").textContent = t("vibe.title", { name: bbl });
  document.body.appendChild(dlg);
  const state = { video: null, raf: 0 };
  const close = () => {
    cancelAnimationFrame(state.raf);
    if (state.video) { state.video.pause(); state.video.removeAttribute("src"); state.video.load(); }
    dlg.remove();
  };
  dlg.querySelector(".vclose").onclick = () => dlg.close();
  dlg.addEventListener("close", close);
  dlg.showModal();

  const load = async (log) => {
    cancelAnimationFrame(state.raf);
    if (state.video) { state.video.pause(); state.video.removeAttribute("src"); state.video.load(); state.video = null; }
    const body = dlg.querySelector(".vbody");
    body.innerHTML = `<p class="vwait">${esc(t("vibe.analysing"))}</p>`;
    const r = await board.fpv("blackbox", "vibe", bbl, String(log));
    if (!dlg.isConnected) return;
    if (!r.ok) { body.innerHTML = `<p class="vwarn"></p>`; body.firstChild.textContent = r.error; return; }
    const sel = dlg.querySelector(".vlog");
    if (r.logs > 1) {
      sel.hidden = false;
      sel.innerHTML = Array.from({ length: r.logs }, (_, i) =>
        `<option value="${i + 1}">${esc(t("vibe.log", { n: i + 1, total: r.logs }))}</option>`).join("");
      sel.value = String(r.log);
      sel.onchange = () => load(+sel.value);
    }
    dlg.querySelector(".vinfo").textContent = t("vibe.info", {
      fs: Math.round(r.fs), dur: fmtT(r.duration_s), nyq: Math.round(r.nyquist_hz) });
    let v = null, why = "";
    try {
      const bytes = r.vibe ? await board.dvrBytes(r.vibe) : null;
      if (bytes) v = parseVibe(bytes);
      else why = t("vibe.noSpectro");
    } catch (e) {
      why = `${t("vibe.noSpectro")} (${e.message || e})`;
    }
    if (!dlg.isConnected) return;
    render(body, r, v, why);
  };

  const render = (body, r, v, why) => {
    const mp4 = bbl.replace(/\.bbl$/, ".mp4");
    const hasVideo = v && board.kind === "hotspot" && files.some((f) => f.name === mp4);
    const raw = r.raw;
    body.innerHTML = `
      ${(r.warning_ids || []).map((id, i) => `<p class="vwarn">${esc(hintText("vibe.warn.", id, r.warnings[i]))}</p>`).join("")}
      ${v ? `
      <div class="vstage">
        <div class="vvideo">${hasVideo ? `<video controls playsinline preload="metadata"></video>` : `<p class="sub vnovid"></p>`}
          <div class="vov" title="${esc(t("vibe.ovDrag"))}">
            <div class="vov-top"><span class="vov-db">–</span><span class="vov-unit">dB</span><span class="vov-axis"></span></div>
            <div class="vov-bar"><i></i></div>
            <div class="vov-peak"></div>
            <canvas class="vov-trace" width="180" height="40"></canvas>
          </div>
        </div>
        <div class="vctl">
          <div class="seg vaxis">${["all", ...AXES].map((a) => `<button data-a="${a}">${esc(t(`vibe.axis.${a}`))}</button>`).join("")}</div>
          ${raw ? `<select class="vraw"><option value="1">${esc(t("vibe.raw"))}</option><option value="0">${esc(t("vibe.filt"))}</option></select>` : ""}
          <label class="chk"><input type="checkbox" class="vovon" checked> ${esc(t("vibe.overlay"))}</label>
          <label class="voff" title="${esc(t("vibe.offsetTitle"))}">${esc(t("vibe.offset"))}
            <input type="number" step="10" class="voffms"></label>
        </div>
        <div class="vplot"><canvas class="vspec"></canvas><div class="vtip" hidden></div></div>
        <p class="sub">${esc(t("vibe.help"))}</p>
        <div class="vfft">
          <div class="vctl"><h4>${esc(t("vibe.fft"))}</h4>
            <div class="seg vfftmode"><button data-m="avg">${esc(t("vibe.fftAvg"))}</button><button data-m="now">${esc(t("vibe.fftNow"))}</button></div>
            <span class="vlegend">${AXES.map((a, i) => `<button class="ghost on" data-i="${i}"><i style="background:var(--vibe-s${i + 1})"></i>${esc(t(`vibe.axis.${a}`))}</button>`).join("")}</span>
          </div>
          <div class="vplot"><canvas class="vfftc"></canvas><div class="vtip" hidden></div></div>
        </div>
      </div>` : `<p class="sub">${esc(why)}</p>`}
      <div class="vlists">
        <div><h4>${esc(t("vibe.peaks"))}</h4>${peaksTable(r)}</div>
        <div><h4>${esc(t("vibe.hints"))}</h4><ul class="vhints">${(r.hint_ids || []).map((id, i) =>
          `<li>${esc(hintText("vibe.hint.", id, r.hints[i]))}</li>`).join("")}</ul></div>
      </div>`;
    if (!v) { bindPeaks(body, r, null); return; }
    viewer(body, r, v, hasVideo ? mp4 : null);
  };

  const viewer = (body, r, v, mp4) => {
    const { h, nch } = v;
    const st = { axis: "all", raw: !!r.raw, cursor: 0, hover: null, off: (r.offset_ms ?? 0) / 1000 };
    const video = body.querySelector("video");
    state.video = video;
    const nov = body.querySelector(".vnovid");
    if (nov) nov.textContent = board.kind === "hotspot" ? t("vibe.noVideo") : t("vibe.videoDirect");
    if (video) {
      const hevc = video.canPlayType('video/mp4; codecs="hvc1.1.6.L93.B0"') || video.canPlayType('video/mp4; codecs="hev1.1.6.L93.B0"');
      const noHevc = () => {
        const p = document.createElement("p");
        p.className = "vwarn";
        p.textContent = t("vibe.noHevc");
        body.querySelector(".vvideo").prepend(p);
        video.hidden = true;
      };
      video.addEventListener("error", noHevc, { once: true });
      if (!hevc) noHevc();
      else video.src = board.dvrFileUrl(mp4, false);
    }
    const offIn = body.querySelector(".voffms");
    offIn.value = Math.round(st.off * 1000);
    if (r.offset_ms == null) offIn.title = t("vibe.noSync");
    offIn.oninput = () => { st.off = (+offIn.value || 0) / 1000; draw(); };

    const chan = (a, raw) => h.channels.findIndex((c) => c.axis === AXES[a] && c.raw === raw);
    const chans = () => (st.axis === "all" ? [0, 1, 2] : [AXES.indexOf(st.axis)])
      .map((a) => [a, chan(a, st.raw)]).filter(([, c]) => c >= 0);
    const dbOf = (q) => (q ? h.db_min + (q - 1) * (h.db_max - h.db_min) / 254 : null);
    const colAt = (tl) => Math.round((tl - h.t0) / h.col_dt);
    const logNow = () => (video && !video.hidden && video.readyState ? video.currentTime - st.off : st.cursor);

    // the spectrogram as an image, cols x bins, rebuilt when axis / raw change
    const img = document.createElement("canvas");
    const buildImage = () => {
      img.width = h.cols;
      img.height = h.bins;
      const id = new ImageData(h.cols, h.bins);
      const cs = chans().map(([, c]) => c);
      for (let col = 0; col < h.cols; col++) {
        for (let k = 0; k < h.bins; k++) {
          let q = 0;
          for (const c of cs) q = Math.max(q, v.spec[(col * nch + c) * h.bins + k]);
          const p = ((h.bins - 1 - k) * h.cols + col) * 4;
          if (!q) continue;                      // no data: transparent
          const i = lutIndex(dbOf(q)) * 3;
          id.data[p] = LUT[i]; id.data[p + 1] = LUT[i + 1]; id.data[p + 2] = LUT[i + 2]; id.data[p + 3] = 255;
        }
      }
      img.getContext("2d").putImageData(id, 0, 0);
    };

    // level and strongest frequency at a column, over the chosen axes
    const at = (col) => {
      if (col < 0 || col >= h.cols) return null;
      let lv = null, best = null;
      const k0 = Math.ceil(20 * h.nfft / h.fs);
      for (const [a, c] of chans()) {
        const l = dbOf(v.level[col * nch + c]);
        if (l != null && (lv == null || l > lv)) lv = l;
        for (let k = k0; k < h.bins; k++) {
          const q = v.spec[(col * nch + c) * h.bins + k];
          if (q && (!best || q > best.q)) best = { q, k, a };
        }
      }
      return { lv, hz: best && best.k * h.fs / h.nfft, db: best && dbOf(best.q), axis: best && AXES[best.a] };
    };

    const cv = body.querySelector(".vspec");
    const tip = body.querySelector(".vtip");
    const M = { l: 44, r: 62, t: 8, b: 22 };
    const geom = () => {
      const w = cv.clientWidth, ht = cv.clientHeight;
      return { w, ht, x0: M.l, y0: M.t, pw: w - M.l - M.r, ph: ht - M.t - M.b };
    };
    const tToX = (g, tl) => g.x0 + (tl / h.duration_s) * g.pw;
    const xToT = (g, x) => Math.min(h.duration_s, Math.max(0, ((x - g.x0) / g.pw) * h.duration_s));
    const css = getComputedStyle(document.documentElement);
    const ink = css.getPropertyValue("--muted").trim() || "#777";
    const line = css.getPropertyValue("--line").trim() || "#ccc";

    const draw = () => {
      const dpr = window.devicePixelRatio || 1;
      const g = geom();
      if (cv.width !== Math.round(g.w * dpr) || cv.height !== Math.round(g.ht * dpr)) {
        cv.width = Math.round(g.w * dpr);
        cv.height = Math.round(g.ht * dpr);
      }
      const x = cv.getContext("2d");
      x.setTransform(dpr, 0, 0, dpr, 0, 0);
      x.clearRect(0, 0, g.w, g.ht);
      x.fillStyle = "#000";
      x.fillRect(g.x0, g.y0, g.pw, g.ph);
      // columns span t0 - col_dt/2 .. t0 + (cols - 0.5) col_dt
      x.imageSmoothingEnabled = true;
      const xa = tToX(g, h.t0 - h.col_dt / 2), xb = tToX(g, h.t0 + (h.cols - 0.5) * h.col_dt);
      x.drawImage(img, xa, g.y0, xb - xa, g.ph);
      // axes
      x.font = "11px system-ui, sans-serif";
      x.fillStyle = ink;
      x.strokeStyle = line;
      x.lineWidth = 1;
      const nyq = h.fs / 2;
      const fstep = nyq > 300 ? 100 : nyq > 120 ? 50 : 20;
      x.textAlign = "right";
      x.textBaseline = "middle";
      for (let f = 0; f <= nyq; f += fstep) {
        const y = g.y0 + g.ph - (f / nyq) * g.ph;
        x.fillText(f === 0 ? "0" : `${f}`, g.x0 - 6, y);
      }
      x.save();
      x.translate(10, g.y0 + g.ph / 2);
      x.rotate(-Math.PI / 2);
      x.textAlign = "center";
      x.fillText("Hz", 0, 0);
      x.restore();
      const tstep = [1, 2, 5, 10, 15, 30, 60, 120, 300].find((s) => h.duration_s / s <= g.pw / 70) || 600;
      x.textAlign = "center";
      x.textBaseline = "top";
      for (let s = 0; s <= h.duration_s; s += tstep) x.fillText(fmtT(s).replace(/\.0$/, ""), tToX(g, s), g.y0 + g.ph + 5);
      // legend: colour bar, dB
      const lx = g.x0 + g.pw + 14, lw = 10;
      for (let i = 0; i < g.ph; i++) {
        x.fillStyle = lutCss(SHOW_MIN + (1 - i / g.ph) * (SHOW_MAX - SHOW_MIN));
        x.fillRect(lx, g.y0 + i, lw, 1.5);
      }
      x.fillStyle = ink;
      x.textAlign = "left";
      x.textBaseline = "middle";
      for (let d = SHOW_MIN; d <= SHOW_MAX; d += 20) x.fillText(`${d}`, lx + lw + 4, g.y0 + g.ph * (1 - (d - SHOW_MIN) / (SHOW_MAX - SHOW_MIN)));
      x.textBaseline = "top";
      x.fillText("dB", lx, g.y0 + g.ph + 5);
      // peaks of the shown axes: ticks on the left edge
      for (const p of r.peaks) {
        if (st.axis !== "all" && p.axis !== st.axis) continue;
        const y = g.y0 + g.ph - (p.hz / nyq) * g.ph;
        x.fillStyle = "#fff";
        x.beginPath();
        x.moveTo(g.x0, y - 4); x.lineTo(g.x0 + 6, y); x.lineTo(g.x0, y + 4);
        x.fill();
      }
      // now: playhead
      const tl = logNow();
      if (tl >= 0 && tl <= h.duration_s) {
        const px = tToX(g, tl);
        x.strokeStyle = "#fff";
        x.lineWidth = 1.5;
        x.beginPath(); x.moveTo(px, g.y0); x.lineTo(px, g.y0 + g.ph); x.stroke();
      }
      overlay(tl);
      if (fft.mode === "now") fft.draw();
    };

    // the box on the video: level now, strongest frequency, the last seconds
    const ov = body.querySelector(".vov");
    const ovDb = ov.querySelector(".vov-db"), ovAxis = ov.querySelector(".vov-axis");
    const ovBar = ov.querySelector(".vov-bar i"), ovPeak = ov.querySelector(".vov-peak");
    const tr = ov.querySelector(".vov-trace");
    const overlay = (tl) => {
      const a = tl >= 0 && tl <= h.duration_s ? at(colAt(tl)) : null;
      ovAxis.textContent = t(`vibe.axis.${st.axis}`);
      if (!a || a.lv == null) {
        ovDb.textContent = "–";
        ovBar.style.width = "0";
        ovPeak.textContent = tl < 0 ? t("vibe.beforeLog") : tl > h.duration_s ? t("vibe.afterLog") : "";
      } else {
        ovDb.textContent = a.lv.toFixed(0);
        ovBar.style.width = `${(lutIndex(a.lv) / 255) * 100}%`;
        ovBar.style.background = lutCss(a.lv);
        ovPeak.textContent = a.hz != null ? t("vibe.peakNow", { hz: Math.round(a.hz), axis: t(`vibe.axis.${a.axis}`) }) : "";
      }
      // trace: the level over the last TRACE_S seconds
      const x = tr.getContext("2d");
      x.clearRect(0, 0, tr.width, tr.height);
      x.strokeStyle = "rgba(255,255,255,0.25)";
      x.beginPath(); x.moveTo(0, tr.height - 0.5); x.lineTo(tr.width, tr.height - 0.5); x.stroke();
      const c1 = colAt(tl), c0 = colAt(tl - TRACE_S);
      x.lineWidth = 2;
      let prev = null;
      for (let c = Math.max(0, c0); c <= Math.min(h.cols - 1, c1); c++) {
        const l = at(c)?.lv;
        if (l == null) { prev = null; continue; }
        const px = ((c - c0) / (c1 - c0 || 1)) * tr.width;
        const py = tr.height - 2 - (lutIndex(l) / 255) * (tr.height - 4);
        if (prev) {
          x.strokeStyle = lutCss(l);
          x.beginPath(); x.moveTo(prev[0], prev[1]); x.lineTo(px, py); x.stroke();
        }
        prev = [px, py];
      }
    };

    // dragging the box, the place kept for next time
    try {
      const pos = JSON.parse(localStorage.getItem("rkfpv.vibeOv") || "null");
      if (pos) { ov.style.left = `${pos[0]}%`; ov.style.top = `${pos[1]}%`; }
    } catch (e) { /* private mode */ }
    ov.addEventListener("pointerdown", (e) => {
      const box = ov.parentElement.getBoundingClientRect(), r0 = ov.getBoundingClientRect();
      const dx = e.clientX - r0.left, dy = e.clientY - r0.top;
      ov.setPointerCapture(e.pointerId);
      const move = (m) => {
        const lx = Math.min(Math.max(0, m.clientX - dx - box.left), box.width - r0.width);
        const ly = Math.min(Math.max(0, m.clientY - dy - box.top), box.height - r0.height);
        ov.style.left = `${(lx / box.width) * 100}%`;
        ov.style.top = `${(ly / box.height) * 100}%`;
      };
      const up = () => {
        ov.removeEventListener("pointermove", move);
        try { localStorage.setItem("rkfpv.vibeOv", JSON.stringify([parseFloat(ov.style.left) || 0, parseFloat(ov.style.top) || 0])); } catch (e) { /* */ }
      };
      ov.addEventListener("pointermove", move);
      ov.addEventListener("pointerup", up, { once: true });
    });
    body.querySelector(".vovon").onchange = (e) => { ov.hidden = !e.target.checked; };

    // controls
    const segBtns = body.querySelectorAll(".vaxis button");
    const setAxis = (a) => {
      st.axis = a;
      segBtns.forEach((b) => b.classList.toggle("on", b.dataset.a === a));
      buildImage();
      draw();
    };
    segBtns.forEach((b) => { b.onclick = () => setAxis(b.dataset.a); });
    const rawSel = body.querySelector(".vraw");
    if (rawSel) rawSel.onchange = () => { st.raw = rawSel.value === "1"; fft.avg = null; buildImage(); draw(); fft.draw(); };

    const seek = (tl) => {
      st.cursor = Math.min(h.duration_s, Math.max(0, tl));
      if (video && !video.hidden && video.readyState) video.currentTime = Math.max(0, st.cursor + st.off);
      draw();
    };
    cv.addEventListener("click", (e) => {
      const g = geom(), b = cv.getBoundingClientRect();
      if (e.clientX - b.left >= g.x0 && e.clientX - b.left <= g.x0 + g.pw) seek(xToT(g, e.clientX - b.left));
    });
    cv.addEventListener("mousemove", (e) => {
      const g = geom(), b = cv.getBoundingClientRect();
      const mx = e.clientX - b.left, my = e.clientY - b.top;
      if (mx < g.x0 || mx > g.x0 + g.pw || my < g.y0 || my > g.y0 + g.ph) { tip.hidden = true; return; }
      const tl = xToT(g, mx), col = colAt(tl);
      const hz = (1 - (my - g.y0) / g.ph) * h.fs / 2;
      const k = Math.round(hz * h.nfft / h.fs);
      let q = 0;
      if (col >= 0 && col < h.cols) for (const [, c] of chans()) q = Math.max(q, v.spec[(col * nch + c) * h.bins + k]);
      tip.textContent = t("vibe.tip", { t: fmtT(tl), hz: Math.round(hz), db: q ? dbOf(q).toFixed(0) : "–" });
      tip.hidden = false;
      tip.style.left = `${Math.min(mx + 12, g.w - tip.offsetWidth - 4)}px`;
      tip.style.top = `${Math.max(0, my - 28)}px`;
    });
    cv.addEventListener("mouseleave", () => { tip.hidden = true; });

    if (video) {
      const loop = () => { draw(); if (!video.paused) state.raf = requestAnimationFrame(loop); };
      video.addEventListener("play", () => { cancelAnimationFrame(state.raf); state.raf = requestAnimationFrame(loop); });
      video.addEventListener("seeked", draw);
      video.addEventListener("loadedmetadata", draw);
    }
    // the spectrum per axis as lines: the whole flight (take-off and landing
    // left out, as the peaks), or the 2 s around the playhead (follows the video)
    const fc = body.querySelector(".vfftc"), ftip = body.querySelector(".vfft .vtip");
    const fft = { mode: "avg", avg: null, show: [true, true, true], cur: null };
    const meanDb = (c0, c1) => {
      // power mean of the columns c0..c1 per axis and bin; null without data
      const out = [];
      for (let a = 0; a < 3; a++) {
        const c = chan(a, st.raw);
        if (c < 0) { out.push(null); continue; }
        const sum = new Float64Array(h.bins), n = new Uint32Array(h.bins);
        for (let col = Math.max(0, c0); col <= Math.min(h.cols - 1, c1); col++) {
          for (let k = 0; k < h.bins; k++) {
            const q = v.spec[(col * nch + c) * h.bins + k];
            if (q) { sum[k] += 10 ** (dbOf(q) / 10); n[k]++; }
          }
        }
        out.push(Array.from(sum, (x, k) => (n[k] ? 10 * Math.log10(x / n[k]) : null)));
      }
      return out;
    };
    const fgeom = () => {
      const w = fc.clientWidth, ht = fc.clientHeight;
      return { w, ht, x0: M.l, y0: 10, pw: w - M.l - M.r, ph: ht - 10 - M.b };
    };
    const seriesColors = () => [1, 2, 3].map((i) => getComputedStyle(fc).getPropertyValue(`--vibe-s${i}`).trim());
    fft.draw = () => {
      if (fft.mode === "avg") {
        if (!fft.avg) {
          const skip = h.duration_s > 2 * 3 + 4 ? 3 : 0;
          fft.avg = meanDb(colAt(skip), colAt(h.duration_s - skip));
        }
        fft.cur = fft.avg;
      } else {
        const tl = logNow();
        fft.cur = meanDb(colAt(tl - 1), colAt(tl + 1));
      }
      const dpr = window.devicePixelRatio || 1, g = fgeom();
      if (fc.width !== Math.round(g.w * dpr) || fc.height !== Math.round(g.ht * dpr)) {
        fc.width = Math.round(g.w * dpr);
        fc.height = Math.round(g.ht * dpr);
      }
      const x = fc.getContext("2d");
      x.setTransform(dpr, 0, 0, dpr, 0, 0);
      x.clearRect(0, 0, g.w, g.ht);
      const nyq = h.fs / 2, yMin = h.db_min, yMax = h.db_max;
      const fx = (f) => g.x0 + (f / nyq) * g.pw;
      const fy = (d) => g.y0 + g.ph * (1 - (Math.min(yMax, Math.max(yMin, d)) - yMin) / (yMax - yMin));
      // grid and axes: recessive
      x.font = "11px system-ui, sans-serif";
      x.lineWidth = 1;
      x.strokeStyle = line;
      x.fillStyle = ink;
      x.textAlign = "right";
      x.textBaseline = "middle";
      for (let d = yMin; d <= yMax; d += 10) {
        x.beginPath(); x.moveTo(g.x0, fy(d) + 0.5); x.lineTo(g.x0 + g.pw, fy(d) + 0.5); x.stroke();
        x.fillText(`${d}`, g.x0 - 6, fy(d));
      }
      x.save(); x.translate(10, g.y0 + g.ph / 2); x.rotate(-Math.PI / 2); x.textAlign = "center"; x.fillText("dB", 0, 0); x.restore();
      x.textAlign = "center";
      x.textBaseline = "top";
      const fstep = nyq > 300 ? 50 : nyq > 120 ? 25 : 10;
      for (let f = 0; f <= nyq; f += fstep) x.fillText(`${f}`, fx(f), g.y0 + g.ph + 5);
      x.textAlign = "left";
      x.fillText("Hz", g.x0 + g.pw + 8, g.y0 + g.ph + 5);
      // lines, then each axis named at its own strongest bin above 20 Hz
      const cols = seriesColors(), k0 = Math.ceil(20 * h.nfft / h.fs), labels = [];
      x.lineWidth = 2;
      x.lineJoin = "round";
      fft.cur.forEach((ys, a) => {
        if (!ys || !fft.show[a]) return;
        x.strokeStyle = cols[a];
        x.beginPath();
        let pen = false, best = null;
        ys.forEach((d, k) => {
          if (d == null) { pen = false; return; }
          const px = fx(k * h.fs / h.nfft), py = fy(d);
          pen ? x.lineTo(px, py) : x.moveTo(px, py);
          pen = true;
          if (k >= k0 && (!best || d > best.d)) best = { d, k };
        });
        x.stroke();
        if (best) labels.push({ a, x: fx(best.k * h.fs / h.nfft), y: fy(best.d), hz: Math.round(best.k * h.fs / h.nfft) });
      });
      x.font = "600 12px system-ui, sans-serif";
      x.textBaseline = "bottom";
      labels.sort((p, q) => p.y - q.y);
      const used = [];
      for (const l of labels) {
        const text = `${t(`vibe.axis.${AXES[l.a]}`)} ${l.hz} Hz`, tw = x.measureText(text).width;
        let lx = Math.min(Math.max(g.x0 + 2, l.x - tw / 2), g.x0 + g.pw - tw - 2), ly = Math.max(g.y0 + 14, l.y - 4);
        while (used.some((u) => Math.abs(u.y - ly) < 14 && lx < u.x + u.w && u.x < lx + tw)) ly += 14;
        used.push({ x: lx, y: ly, w: tw });
        x.fillStyle = getComputedStyle(fc).getPropertyValue("--vibe-bg").trim() || "#fff";
        x.globalAlpha = 0.85;
        x.fillRect(lx - 2, ly - 14, tw + 4, 14);
        x.globalAlpha = 1;
        x.fillStyle = css.getPropertyValue("--text").trim() || "#222";   // text ink; the line carries the colour
        x.fillText(text, lx, ly);
        x.fillStyle = cols[l.a];
        x.fillRect(lx - 2, ly - 1, tw + 4, 2);
      }
      if (fft.hoverK != null) {
        const hx = fx(fft.hoverK * h.fs / h.nfft);
        x.strokeStyle = ink;
        x.lineWidth = 1;
        x.beginPath(); x.moveTo(hx + 0.5, g.y0); x.lineTo(hx + 0.5, g.y0 + g.ph); x.stroke();
      }
    };
    body.querySelectorAll(".vfftmode button").forEach((b) => {
      b.onclick = () => {
        fft.mode = b.dataset.m;
        body.querySelectorAll(".vfftmode button").forEach((o) => o.classList.toggle("on", o === b));
        fft.draw();
      };
    });
    body.querySelector('.vfftmode button[data-m="avg"]').classList.add("on");
    body.querySelectorAll(".vlegend button").forEach((b) => {
      b.disabled = chan(+b.dataset.i, st.raw) < 0;
      b.onclick = () => { fft.show[+b.dataset.i] = !fft.show[+b.dataset.i]; b.classList.toggle("on"); fft.draw(); };
    });
    fc.addEventListener("mousemove", (e) => {
      const g = fgeom(), b = fc.getBoundingClientRect(), mx = e.clientX - b.left;
      if (mx < g.x0 || mx > g.x0 + g.pw || !fft.cur) { ftip.hidden = true; fft.hoverK = null; fft.draw(); return; }
      const k = Math.round(((mx - g.x0) / g.pw) * (h.fs / 2) * h.nfft / h.fs);
      fft.hoverK = k;
      fft.draw();
      ftip.textContent = `${Math.round(k * h.fs / h.nfft)} Hz · ` + AXES.map((a, i) => {
        const d = fft.cur[i]?.[k];
        return fft.show[i] && d != null ? `${t(`vibe.axis.${a}`)} ${d.toFixed(0)} dB` : null;
      }).filter(Boolean).join(" · ");
      ftip.hidden = false;
      ftip.style.left = `${Math.min(mx + 12, g.w - ftip.offsetWidth - 4)}px`;
      ftip.style.top = `${g.y0}px`;
    });
    fc.addEventListener("mouseleave", () => { ftip.hidden = true; fft.hoverK = null; fft.draw(); });
    new ResizeObserver(() => fft.draw()).observe(fc);

    new ResizeObserver(() => draw()).observe(cv);
    bindPeaks(body, r, (p) => { setAxis(p.axis); seek(p.at_s); });
    setAxis("all");
  };

  try {
    await load(1);
  } catch (e) {
    toast(String(e.message || e), "err");
    dlg.close();
  }
}

function hintText(prefix, id, fallback) {
  const s = t(prefix + id);
  return s === prefix + id ? fallback : s;
}

function peaksTable(r) {
  if (!r.peaks.length) return `<p class="sub">${esc(t("vibe.nopeaks"))}</p>`;
  return `<table class="vpeaks"><thead><tr><th>${esc(t("vibe.col.freq"))}</th><th>${esc(t("vibe.col.axis"))}</th>
    <th>${esc(t("vibe.col.strength"))}</th>${r.raw ? `<th>${esc(t("vibe.col.filt"))}</th>` : ""}<th>${esc(t("vibe.col.at"))}</th></tr></thead><tbody>
    ${r.peaks.map((p, i) => `<tr data-i="${i}"><td class="mono">${Math.round(p.hz)} Hz</td><td>${esc(t(`vibe.axis.${p.axis}`))}</td>
      <td><span class="vdot" style="background:${lutCss(p.db)}"></span>${esc(t(`vibe.strength.${p.strength}`))} ${p.db.toFixed(0)} dB</td>
      ${r.raw ? `<td class="mono">${p.filtered_db == null ? "" : `${p.db.toFixed(0)} → ${p.filtered_db.toFixed(0)} dB`}</td>` : ""}
      <td><a href="#" class="vseek mono">${fmtT(p.at_s)}</a></td></tr>`).join("")}
    </tbody></table>`;
}

function bindPeaks(body, r, onPick) {
  body.querySelectorAll(".vpeaks tr[data-i]").forEach((tr) => {
    const a = tr.querySelector(".vseek");
    if (!onPick) { a.replaceWith(document.createTextNode(a.textContent)); return; }
    a.onclick = (e) => { e.preventDefault(); onPick(r.peaks[+tr.dataset.i]); };
  });
}

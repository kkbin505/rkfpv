// Live preview without WebCodecs: the board's H.265 access units packed
// into fragmented MP4 and played by a <video> through Media Source
// Extensions. WebCodecs only exists on secure pages (HTTPS, localhost); the
// page the board serves itself (http://10.0.0.1/) is not one, MSE works
// there. The browser still needs an H.265 decoder (same as with WebCodecs).
//
// One init segment (ftyp + moov, the hvcC built from the stream's VPS / SPS
// / PPS), then one moof + mdat per access unit. Timestamps follow the
// arrival rate; the player keeps the video at the live edge.

export const MSE_HEVC_PROBE = 'video/mp4; codecs="hvc1.1.6.L123.B0"';

export function mseHevcSupported() {
  return typeof MediaSource !== "undefined" && MediaSource.isTypeSupported(MSE_HEVC_PROBE);
}

const TIMESCALE = 90000;
const VPS = 32, SPS = 33, PPS = 34, AUD = 35;

// NAL units of an Annex-B access unit (start codes removed)
export function nals(au) {
  const out = [];
  let start = -1;
  for (let i = 0; i + 2 < au.length; i++) {
    if (au[i] === 0 && au[i + 1] === 0 && au[i + 2] === 1) {
      if (start >= 0) out.push(au.subarray(start, i > 0 && au[i - 1] === 0 ? i - 1 : i));
      start = i + 3;
      i += 2;
    }
  }
  if (start >= 0 && start < au.length) out.push(au.subarray(start));
  return out;
}

export const nalType = (n) => (n[0] >> 1) & 0x3f;

// RBSP: the NAL payload without emulation prevention bytes (00 00 03)
function rbsp(n) {
  const out = [];
  for (let i = 0, z = 0; i < n.length; i++) {
    if (z >= 2 && n[i] === 3) { z = 0; continue; }
    z = n[i] === 0 ? z + 1 : 0;
    out.push(n[i]);
  }
  return Uint8Array.from(out);
}

class Bits {
  constructor(b) { this.b = b; this.p = 0; }
  u(n) {
    let v = 0;
    for (let i = 0; i < n; i++, this.p++) v = v * 2 + ((this.b[this.p >> 3] >> (7 - (this.p & 7))) & 1);
    return v;
  }
  ue() {
    let z = 0;
    while (this.u(1) === 0 && z < 32) z++;
    return 2 ** z - 1 + this.u(z);
  }
}

// what the MP4 headers need from the SPS
export function parseSps(nal) {
  const r = rbsp(nal.subarray(2));            // after the 2-byte NAL header
  const b = new Bits(r);
  b.u(4);                                     // sps_video_parameter_set_id
  const maxSub = b.u(3);
  const nested = b.u(1);
  const ptl = r.slice(1, 13);                 // general profile/tier/level: 12 bytes
  b.p = 8 + 96;
  const sp = [], sl = [];
  for (let i = 0; i < maxSub; i++) { sp.push(b.u(1)); sl.push(b.u(1)); }
  if (maxSub > 0) for (let i = maxSub; i < 8; i++) b.u(2);
  for (let i = 0; i < maxSub; i++) { if (sp[i]) b.p += 88; if (sl[i]) b.p += 8; }
  b.ue();                                     // sps_seq_parameter_set_id
  const chroma = b.ue();
  if (chroma === 3) b.u(1);
  let width = b.ue(), height = b.ue();
  if (b.u(1)) {                               // conformance window
    const sw = chroma === 1 || chroma === 2 ? 2 : 1, sh = chroma === 1 ? 2 : 1;
    const l = b.ue(), rr = b.ue(), t = b.ue(), bo = b.ue();
    width -= sw * (l + rr);
    height -= sh * (t + bo);
  }
  const depthLuma = b.ue() + 8, depthChroma = b.ue() + 8;
  return { ptl, maxSub, nested, chroma, width, height, depthLuma, depthChroma };
}

// RFC 6381 codec string, e.g. hvc1.1.6.L123.B0
export function codecString(ptl) {
  const space = ptl[0] >> 6, tier = (ptl[0] >> 5) & 1, profile = ptl[0] & 31;
  let compat = ((ptl[1] << 24) | (ptl[2] << 16) | (ptl[3] << 8) | ptl[4]) >>> 0, rev = 0;
  for (let i = 0; i < 32; i++) { rev = (rev << 1) | (compat & 1); compat >>>= 1; }
  const cons = Array.from(ptl.slice(5, 11));
  while (cons.length && !cons[cons.length - 1]) cons.pop();
  return `hvc1.${["", "A", "B", "C"][space]}${profile}.${(rev >>> 0).toString(16).toUpperCase()}.` +
    `${tier ? "H" : "L"}${ptl[11]}` + cons.map((c) => "." + c.toString(16).toUpperCase()).join("");
}

// ---- boxes

function cat(parts) {
  let n = 0;
  for (const p of parts) n += p.length;
  const o = new Uint8Array(n);
  let off = 0;
  for (const p of parts) { o.set(p, off); off += p.length; }
  return o;
}
const u8 = (...a) => Uint8Array.from(a);
const u16 = (v) => u8((v >> 8) & 255, v & 255);
const u32 = (v) => u8((v >>> 24) & 255, (v >>> 16) & 255, (v >>> 8) & 255, v & 255);
const u64 = (v) => cat([u32(Math.floor(v / 2 ** 32)), u32(v >>> 0)]);
const zeros = (n) => new Uint8Array(n);
const str = (s) => Uint8Array.from(s, (c) => c.charCodeAt(0));

function box(type, ...parts) {
  const body = cat(parts);
  return cat([u32(body.length + 8), str(type), body]);
}
const full = (type, ver, flags, ...parts) => box(type, u8(ver, (flags >> 16) & 255, (flags >> 8) & 255, flags & 255), ...parts);
const MATRIX = cat([0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000].map(u32));

function hvcC(s, vps, sps, pps) {
  const arr = (type, n) => cat([u8(0x80 | type), u16(1), u16(n.length), n]);
  return box("hvcC",
    u8(1), s.ptl.slice(0, 1), s.ptl.slice(1, 5), s.ptl.slice(5, 11), s.ptl.slice(11, 12),
    u16(0xf000), u8(0xfc, 0xfc | s.chroma, 0xf8 | (s.depthLuma - 8), 0xf8 | (s.depthChroma - 8)),
    u16(0), u8((((s.maxSub + 1) & 7) << 3) | ((s.nested & 1) << 2) | 3),
    u8(3), arr(VPS, vps), arr(SPS, sps), arr(PPS, pps));
}

export function initSegment(s, vps, sps, pps) {
  const entry = box("hvc1",
    zeros(6), u16(1), zeros(16), u16(s.width), u16(s.height),
    u32(0x00480000), u32(0x00480000), u32(0), u16(1), zeros(32), u16(0x18), u16(0xffff),
    hvcC(s, vps, sps, pps));
  const stbl = box("stbl",
    full("stsd", 0, 0, u32(1), entry),
    full("stts", 0, 0, u32(0)), full("stsc", 0, 0, u32(0)),
    full("stsz", 0, 0, u32(0), u32(0)), full("stco", 0, 0, u32(0)));
  const minf = box("minf",
    full("vmhd", 0, 1, zeros(8)),
    box("dinf", full("dref", 0, 0, u32(1), full("url ", 0, 1))),
    stbl);
  const mdia = box("mdia",
    full("mdhd", 0, 0, u32(0), u32(0), u32(TIMESCALE), u32(0), u16(0x55c4), u16(0)),
    full("hdlr", 0, 0, u32(0), str("vide"), zeros(12), str("VideoHandler\0")),
    minf);
  const trak = box("trak",
    full("tkhd", 0, 3, u32(0), u32(0), u32(1), u32(0), u32(0), zeros(8), u16(0), u16(0), u16(0), u16(0),
      MATRIX, u32(s.width << 16), u32(s.height << 16)),
    mdia);
  const moov = box("moov",
    full("mvhd", 0, 0, u32(0), u32(0), u32(1000), u32(0), u32(0x00010000), u16(0x0100), zeros(10),
      MATRIX, zeros(24), u32(2)),
    trak,
    box("mvex", full("trex", 0, 0, u32(1), u32(1), u32(0), u32(0), u32(0))));
  return cat([box("ftyp", str("iso5"), u32(0x200), str("iso5"), str("iso6"), str("mp41")), moov]);
}

// one access unit -> moof + mdat (NALs length-prefixed; parameter sets and
// access unit delimiters left out, they are in the init segment)
export function mediaSegment(seq, dts, dur, list, key) {
  const parts = [];
  for (const n of list) {
    const t = nalType(n);
    if (t === VPS || t === SPS || t === PPS || t === AUD) continue;
    parts.push(u32(n.length), n);
  }
  const data = cat(parts);
  const flags = key ? 0x02000000 : 0x01010000;
  const moof = (off) => box("moof",
    full("mfhd", 0, 0, u32(seq)),
    box("traf",
      full("tfhd", 0, 0x020000, u32(1)),
      full("tfdt", 1, 0, u64(dts)),
      full("trun", 0, 0x000701, u32(1), u32(off), u32(dur), u32(data.length), u32(flags))));
  const size = moof(0).length;
  return cat([moof(size + 8), box("mdat", data)]);
}

const same = (a, b) => a && b && a.length === b.length && a.every((x, i) => x === b[i]);

// ---- player

export class MsePlayer {
  // onFrame(video) for every new picture; onError(text)
  constructor({ onFrame = () => {}, onError = () => {} } = {}) {
    this.onFrame = onFrame;
    this.onError = onError;
    const v = document.createElement("video");
    v.muted = true;
    v.playsInline = true;
    v.autoplay = true;
    // in the page (some browsers stop off-document video), but invisible:
    // the picture goes to the preview canvas like the WebCodecs one
    v.style.cssText = "position:fixed;left:0;top:0;width:2px;height:2px;opacity:0;pointer-events:none";
    v.onerror = () => this.onError(v.error ? v.error.message || `media error ${v.error.code}` : "media error");
    document.body.appendChild(v);
    this.video = v;
    this.ms = null;
    this.sb = null;
    this.url = "";
    this.q = [];
    this.sps = null;
    this.seq = 1;
    this.dts = 0;
    this.last = 0;
    this.step = TIMESCALE / 30;
    this.waitKey = false;
    this.closed = false;
    this._loop();
  }

  // feed one access unit; false while waiting for the first key frame
  push(au, key) {
    const list = nals(au);
    if (key) {
      const get = (t) => list.find((n) => nalType(n) === t);
      const vps = get(VPS), sps = get(SPS), pps = get(PPS);
      if (vps && sps && pps && !same(sps, this.sps)) this._open(vps, sps, pps);
    }
    if (!this.ms) return false;
    // the decoder cannot keep up (or the tab is hidden): drop the backlog
    // (not the init segment, if it is still waiting) and start again at the
    // next key frame; a P frame without its references is garbage
    if (this.q.length > 30) {
      this.q = this.sb ? [] : this.q.slice(0, 1);
      this.waitKey = true;
    }
    if (this.waitKey) {
      if (!key) return true;
      this.waitKey = false;
    }
    const now = performance.now();
    if (this.last) {
      const d = Math.min(Math.max((now - this.last) * 90, TIMESCALE / 240), TIMESCALE / 5);
      this.step = this.step * 0.9 + d * 0.1;
    }
    this.last = now;
    const dur = Math.round(this.step);
    this._append(mediaSegment(this.seq++, this.dts, dur, list, key));
    this.dts += dur;
    return true;
  }

  // seconds between the newest picture received and the one on screen
  delay() {
    const b = this.video.buffered;
    return b.length ? Math.max(0, b.end(b.length - 1) - this.video.currentTime) : 0;
  }

  close() {
    this.closed = true;
    if (this.ms && this.ms.readyState === "open") { try { this.ms.endOfStream(); } catch (e) { /* closing */ } }
    if (this.url) URL.revokeObjectURL(this.url);
    this.video.removeAttribute("src");
    this.video.load();
    this.video.remove();
  }

  // a new stream (first key frame, or the SPS changed: new resolution)
  _open(vps, sps, pps) {
    let s, codec;
    try {
      s = parseSps(sps);
      codec = `video/mp4; codecs="${codecString(s.ptl)}"`;
    } catch (e) {
      return this.onError("SPS: " + e.message);
    }
    if (!MediaSource.isTypeSupported(codec)) codec = MSE_HEVC_PROBE;
    if (this.url) URL.revokeObjectURL(this.url);
    this.sps = sps;
    this.seq = 1;
    this.dts = 0;
    this.q = [initSegment(s, vps, sps, pps)];
    this.sb = null;
    const ms = new MediaSource();
    this.ms = ms;
    this.url = URL.createObjectURL(ms);
    ms.addEventListener("sourceopen", () => {
      if (ms !== this.ms || this.closed) return;
      try {
        this.sb = ms.addSourceBuffer(codec);
      } catch (e) {
        return this.onError(e.message);
      }
      this.sb.addEventListener("updateend", () => this._pump());
      this._pump();
    }, { once: true });
    this.video.src = this.url;
  }

  _append(seg) {
    this.q.push(seg);
    this._pump();
  }

  _pump() {
    const sb = this.sb, v = this.video;
    if (!sb || sb.updating || this.closed) return;
    const b = v.buffered;
    // keep a few seconds behind the playhead, not the whole session
    if (b.length && v.currentTime - b.start(0) > 10) {
      try { sb.remove(0, v.currentTime - 4); return; } catch (e) { /* try later */ }
    }
    if (!this.q.length) return;
    try {
      sb.appendBuffer(this.q.shift());
    } catch (e) {
      if (e.name === "QuotaExceededError") this.q = [];
      else this.onError(e.message);
    }
  }

  // draw every new picture; stay at the live edge
  _loop() {
    const v = this.video;
    const chase = () => {
      const b = v.buffered;
      if (!b.length) return;
      const end = b.end(b.length - 1);
      if (v.currentTime < b.start(0) || end - v.currentTime > 0.4) v.currentTime = Math.max(b.start(0), end - 0.05);
      if (v.paused) v.play().catch(() => {});
    };
    if ("requestVideoFrameCallback" in v) {
      const cb = () => {
        if (this.closed) return;
        this.onFrame(v);
        v.requestVideoFrameCallback(cb);
      };
      v.requestVideoFrameCallback(cb);
      const tick = () => { if (!this.closed) { chase(); setTimeout(tick, 200); } };
      tick();
    } else {
      let t = -1;
      const raf = () => {
        if (this.closed) return;
        chase();
        if (v.currentTime !== t && v.readyState >= 2) { t = v.currentTime; this.onFrame(v); }
        requestAnimationFrame(raf);
      };
      requestAnimationFrame(raf);
    }
  }
}

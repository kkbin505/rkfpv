// rkfpv configurator UI, one page for the PC (wide layout) and phones
// (portrait). Every board action is an `fpv ... --json` call; board.js
// sends it through the PC configurator (rkfpvconf.py), straight to the
// board over its WiFi hotspot, or over USB from the browser (WebUSB).
import * as board from "./board.js";
import { Preview } from "./preview.js";
import { t, tf, applyDom, setLang, initialLang, LANGS, lang } from "./i18n.js";

await setLang(initialLang());   // the words come from i18n/<lang>.json

const $ = (s) => document.querySelector(s);
const $$ = (s) => Array.from(document.querySelectorAll(s));

const state = {
  connected: false,
  schema: [],        // from `fpv schema`
  values: {},        // last values read from the board
  edits: {},         // key -> pending value
  tab: "status",
  log: "rkfpv",
  pollTimer: null,
  txpowerKey: "",    // txpower_<card> of the adapter in use (from status)
  overHotspot: false, // connected over the WiFi hotspot (status mode): no always-FPV, no card format
};

const NON_FORM_TABS = ["status", "live", "osd", "image", "dvr", "presets", "logs", "cli"];
// the Live tab's quick controls: what you tune while watching (all apply live)
const LIVE_KEYS = ["bitrate", "isp_exp_max", "isp_brightness", "isp_contrast", "isp_saturation",
  "isp_sharpness", "isp_nr_temporal", "isp_nr_spatial"];
// apply modes that change the picture at once; edited while the preview runs,
// these are written right away (no Save needed)
const LIVE_APPLY = ["venc"];
const IMAGE_GROUPS = [["Picture", "#imgPicture"], ["Exposure", "#imgExposure"], ["Noise & detail", "#imgNoise"]];

// apply mode -> [tag style, i18n key of its label]
const APPLY_TAG = {
  venc: ["live", "apply.live"], radio: ["live", "apply.live"], fec: ["live", "apply.live"], txpower: ["live", "apply.live"],
  video: ["restart", "apply.restart"], link: ["link", "apply.link"], boot: ["restart", "apply.nextBoot"],
  hotspot: ["restart", "apply.nextHotspot"],
};
const applyTag = (p) => {
  const [cls, key] = APPLY_TAG[p.apply] || ["restart", ""];
  return [cls, key ? t(key) : String(p.apply)];
};
// <span class="tag cls">text</span> with the text as text (it may come from the board)
function tagSpan(cls, text) {
  const s = document.createElement("span");
  s.className = `tag ${cls}`;
  s.textContent = text;
  return s;
}

// ---------------------------------------------------------------- transport

function conn() {
  return {
    transport: $("#transport").value,
    device: $("#device").value,
    host: $("#host").value.trim(),
  };
}
board.setConnection(conn);

const post = board.post;
const fpv = board.fpv;
// wired preview through the PC configurator needs ADB; on the hotspot and over WebUSB it always works
const previewPossible = () => board.kind !== "local" || conn().transport === "adb";

// ---------------------------------------------------------------- ui helpers

let toastTimer;
function toast(msg, kind = "", actions = []) {
  const el = $("#toast");
  el.className = kind;
  el.textContent = msg;
  for (const [label, fn] of actions) {
    const b = document.createElement("button");
    b.textContent = label;
    b.className = "primary";
    b.style.marginRight = "6px";
    b.onclick = () => { el.hidden = true; fn(); };
    el.appendChild(document.createElement("br"));
    el.appendChild(b);
  }
  el.hidden = false;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => (el.hidden = true), actions.length ? 15000 : 5000);
}

function setBadge(mode) {
  const b = $("#modeBadge");
  b.className = "badge " + (mode || "off");
  b.textContent = mode ? tf(`badge.${mode}`, mode) : t("badge.off");
}

function showTab(tab) {
  if (!state.connected && tab !== "status") return;
  state.tab = tab;
  $$("#tabs a").forEach((a) => a.classList.toggle("active", a.dataset.tab === tab));
  $("#notConnected").hidden = state.connected;
  $$(".tab").forEach((s) => (s.hidden = true));
  if (!state.connected) return;
  placeCanvas();
  if (tab === "status") { $("#tab-status").hidden = false; refreshStatus(); renderForm("Board", $("#nameSettings")); renderForm("Hotspot", $("#hsSettings")); loadHotspot(); }
  else if (tab === "live") { $("#tab-live").hidden = false; renderLive(); if (!pv.on && previewPossible()) previewStart(); }
  else if (tab === "osd") { $("#tab-osd").hidden = false; renderOsd(); renderForm("OSD", $("#osdSettings")); }
  else if (tab === "logs") { $("#tab-logs").hidden = false; loadLog(); }
  else if (tab === "cli") { $("#tab-cli").hidden = false; $("#cliIn").focus(); }
  else if (tab === "presets") { $("#tab-presets").hidden = false; loadPresets(); }
  else if (tab === "image") { $("#tab-image").hidden = false; renderImage(); loadIq(); }
  else if (tab === "dvr") { $("#tab-dvr").hidden = false; renderForm("DVR", $("#dvrSettings")); refreshDvr(); loadDvrFiles(); }
  else { $("#tab-form").hidden = false; renderForm(tab); }
}

// ---------------------------------------------------------------- connect

async function loadDevices() {
  if (board.kind !== "local") return;
  const r = await fetch("/api/devices", { headers: { "X-Token": window.FPV_TOKEN } }).then((x) => x.json());
  const sel = $("#device");
  const prev = sel.value;
  sel.innerHTML = "";
  if (!r.ok) {
    sel.add(new Option(r.error, ""));
    return;
  }
  if (!r.devices.length) sel.add(new Option(t("conn.noDevice"), ""));
  for (const d of r.devices) {
    const o = document.createElement("option");
    o.value = d.serial;
    o.textContent = `${d.serial}${d.model ? " · " + d.model : ""}${d.state !== "device" ? " (" + d.state + ")" : ""}`;
    sel.appendChild(o);
  }
  if ([...sel.options].some((o) => o.value === prev)) sel.value = prev;
}

async function connect() {
  if (state.connected) return disconnect();
  if (!board.hotspotSupported()) return toast($("#browserNote").textContent.trim(), "err");
  $("#connect").disabled = true;
  $("#connect").textContent = t("conn.connecting");
  try {
    if (board.kind === "usb" && !board.usbConnected()) {
      // the browser's device chooser: has to start from this click
      try {
        if (!(await board.usbConnect())) return;          // chooser cancelled
      } catch (e) {
        toast(board.usbExplain(e) || t("err.usb", { e: e.message || e }), "err");
        return;
      }
    }
    const r = await fpv("schema");
    if (!r.ok) {
      if (r.missing_fpv && board.caps.install) {
        toast(t("toast.noFpv"), "err", [[t("toast.installNow"), async () => {
          if (await installScripts(false)) connect();
        }]]);
      } else toast(r.error, "err");
      return;
    }
    state.schema = r.params;
    state.values = Object.fromEntries(r.params.map((p) => [p.key, p.value]));
    state.edits = {};
    state.connected = true;
    showCraftName(state.values.name);
    $("#connect").textContent = t("conn.disconnect");
    $("#tabs").classList.remove("disabled");
    $("#previewBtn").disabled = !previewPossible();
    showTab(state.tab);
    if (state.tab !== "status") refreshStatus();   // mode badge
    state.pollTimer = setInterval(() => {
      if (state.tab === "status") { refreshStatus(); loadHotspot(); }
      if (state.tab === "dvr") refreshDvr();
    }, 2000);
  } catch (e) {
    toast(t(board.kind === "local" ? "toast.serverUnreachable" : "toast.boardUnreachable", { e }), "err");
  } finally {
    $("#connect").disabled = false;
    if (!state.connected) {
      $("#connect").textContent = t("conn.connect");
      // free the device for adb / another tab when the board did not answer
      if (board.kind === "usb") board.usbDisconnect();
    }
  }
}

// the board's craft name (fpv set name ...) in the header and the window title,
// so several aircraft can be told apart
function showCraftName(name) {
  name = state.connected ? (name || "") : "";
  $("#craftName").textContent = name;
  $("#craftName").hidden = !name;
  document.title = name ? `${name} · ${t("page.title")}` : t("page.title");
}

function disconnect() {
  // over USB: stop the preview on the board, then let go of the device
  if (board.kind === "usb" && board.usbConnected()) {
    (pv.on ? previewStop() : Promise.resolve()).finally(() => board.usbDisconnect());
  } else if (pv.on) previewStop();
  $("#previewBtn").disabled = true;
  state.connected = false;
  showCraftName("");
  clearInterval(state.pollTimer);
  $("#connect").textContent = t("conn.connect");
  $("#tabs").classList.add("disabled");
  $("#saveBar").hidden = true;
  setBadge(null);
  showTab("status");
}

// ---------------------------------------------------------------- status

function fmtUptime(s) {
  s = +s;
  if (!s) return "?";
  const h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60);
  return h ? t("fmt.hm", { h, m }) : t("fmt.ms", { m, s: s % 60 });
}

function kv(str) {
  return Object.fromEntries((str || "").trim().split(/\s+/).filter(Boolean).map((x) => x.split("=")));
}

async function refreshStatus() {
  let s;
  try { s = await fpv("status"); } catch { return; }
  if (!s.ok) {
    if (s.transport_error) { toast(s.error, "err"); disconnect(); }
    return;
  }
  setBadge(s.mode);
  if (s.name !== undefined) showCraftName(s.name);
  // over the WiFi hotspot the board refuses always-FPV and formatting the
  // card (only over the USB cable): do not offer them there
  state.overHotspot = s.mode === "hotspot";
  hotspotLimits();
  if ((s.txpower_key || "") !== state.txpowerKey) {
    state.txpowerKey = s.txpower_key || "";
    if (state.tab === "Radio") renderForm("Radio");   // move the "in use" tag
  }
  $("#stMode").textContent = tf(`mode.${s.mode}`, s.mode);
  $("#stModeSub").textContent = t("status.modeSub", { role: s.usb_role || "?", override: s.override });

  if (s.rkfpv_pid) {
    $("#stStream").textContent = s.fps ? `${s.fps} fps · ${(s.kbps / 1000).toFixed(2)} Mbps` : t("status.starting");
    $("#stStreamSub").textContent = `rkfpv pid ${s.rkfpv_pid}\n${s.last_stats || ""}`;
  } else {
    $("#stStream").textContent = t("status.off");
    $("#stStreamSub").textContent = s.last_stats ? t("status.lastRun") + "\n" + s.last_stats : t("status.noRkfpv");
  }

  if (s.wfb_tx_pid) {
    const r = kv(s.radio), f = kv(s.fec);
    $("#stRadio").textContent = `MCS ${r.mcs_index ?? "?"} · FEC ${f.k ?? "?"}/${f.n ?? "?"}`;
    $("#stRadioSub").textContent = `${s.driver || "?"} · ${r.bandwidth ?? "?"} MHz · STBC ${r.stbc ?? "?"} · LDPC ${r.ldpc ?? "?"}` +
      (s.txpower_key ? "\n" + t("status.txpower", { p: s.txpower, card: s.txpower_key.replace("txpower_", "") }) +
        (s.txpower_iw_dbm ? t("status.iwDbm", { dbm: s.txpower_iw_dbm }) : "") : "");
  } else {
    $("#stRadio").textContent = t("status.off");
    $("#stRadioSub").textContent = s.driver ? t("status.driverLoaded", { d: s.driver }) : t("status.noDriver");
  }

  $("#stBoard").textContent = s.temp_c ? `${s.temp_c} °C` : "–";
  const mem = s.mem_avail_kb ? t("status.memFree", { mb: (s.mem_avail_kb / 1024).toFixed(1) }) : "";
  $("#stBoardSub").textContent = `${mem}\n` + t("status.up", { t: fmtUptime(s.uptime_s) }) +
    (s.version ? "\n" + t("status.version", { v: s.version }) : "");

  $$("#bootMode button").forEach((b) => b.classList.toggle("on", b.dataset.mode === s.override));
}

function hotspotLimits() {
  const fpvBtn = $('#bootMode button[data-mode="fpv"]');
  fpvBtn.disabled = !!state.overHotspot;
  fpvBtn.title = state.overHotspot ? t("hs.usbOnly") : "";
  const fmt = $("#dvrFormat");
  fmt.disabled = !!state.overHotspot;
  fmt.title = state.overHotspot ? t("hs.usbOnly") : "";
}

async function setBootMode(mode) {
  if (mode === "fpv" && !confirm(t("boot.confirmFpv"))) return;
  const r = await fpv("mode", mode);
  r.ok ? toast(t("toast.bootMode", { mode: r.mode }) + (r.note ? "\n" + r.note : ""), "ok") : toast(r.error, "err");
  refreshStatus();
}

// ---------------------------------------------------------------- settings forms

function control(p, value, slider = false) {
  const wrap = document.createElement("div");
  const onChange = (v) => {
    if (String(v) === String(state.values[p.key])) delete state.edits[p.key];
    else state.edits[p.key] = String(v);
    wrap.closest(".param").classList.toggle("changed", p.key in state.edits);
    updateSaveBar();
    if (pv.on && LIVE_APPLY.includes(p.apply)) scheduleLiveApply();
  };

  if (p.type === "bool") {
    wrap.innerHTML = `<label class="switch"><input type="checkbox"><span></span></label>`;
    const cb = wrap.querySelector("input");
    cb.checked = value === "1";
    cb.onchange = () => onChange(cb.checked ? "1" : "0");
  } else if (p.type === "str") {
    const inp = document.createElement("input");
    inp.type = "text";
    inp.maxLength = p.max;
    inp.spellcheck = false;
    inp.autocomplete = "off";
    inp.value = value;
    inp.oninput = () => {
      const ok = validValue(p, inp.value);
      inp.classList.toggle("invalid", !ok);
      ok ? onChange(inp.value) : (state.edits[p.key] = null, updateSaveBar());
    };
    wrap.appendChild(inp);
  } else if (p.type === "enum") {
    const sel = document.createElement("select");
    for (const c of p.choices) sel.add(new Option(c, c));
    sel.value = value;
    sel.onchange = () => onChange(sel.value);
    wrap.appendChild(sel);
  } else {
    const num = document.createElement("input");
    num.type = "number";
    num.min = p.min;
    num.max = p.max;
    const validate = () => {
      const v = num.value;
      const bad = !validValue({ ...p, specials: [] }, v);
      num.classList.toggle("invalid", bad);
      return !bad;
    };
    if (p.specials && p.specials.length) {
      // words like auto / iq / off, or a number
      wrap.className = "auto";
      const sel = document.createElement("select");
      for (const w of p.specials) sel.add(new Option(w, w));
      sel.add(new Option(t("form.value"), ""));
      wrap.append(sel, num);
      const special = p.specials.includes(value);
      sel.value = special ? value : "";
      num.disabled = special;
      num.value = special ? "" : value;
      sel.onchange = () => {
        num.disabled = sel.value !== "";
        if (sel.value) { num.classList.remove("invalid"); onChange(sel.value); }
        else { if (!num.value) num.value = p.min <= 0 && p.max >= 0 ? 0 : p.min; validate() && onChange(num.value); }
      };
      num.oninput = () => validate() ? onChange(num.value) : (state.edits[p.key] = null, updateSaveBar());
    } else {
      num.value = value;
      num.oninput = () => validate() ? onChange(num.value) : (state.edits[p.key] = null, updateSaveBar());
      wrap.appendChild(num);
    }
    if (slider) {
      const outer = document.createElement("div");
      outer.appendChild(wrap);
      addSlider(p, outer, wrap, num, validate, onChange);
      return outer;
    }
  }
  return wrap;
}

// A slider under the number field (Live tab): drag it and the picture follows.
// Moving it while a word (iq / auto / off) is selected switches to "value".
function addSlider(p, outer, wrap, num, validate, onChange) {
  const box = document.createElement("div");
  box.className = "slider";
  const r = document.createElement("input");
  r.type = "range";
  r.min = p.min;
  r.max = p.max;
  r.step = p.max - p.min > 2000 ? 50 : 1;
  r.value = num.value === "" ? p.min : num.value;
  box.appendChild(r);
  outer.appendChild(box);
  const sel = wrap.querySelector("select");
  box.classList.toggle("off", num.disabled);
  r.oninput = () => {
    if (sel && sel.value !== "") { sel.value = ""; num.disabled = false; box.classList.remove("off"); }
    num.value = r.value;
    if (validate()) onChange(num.value);
  };
  num.addEventListener("input", () => { if (num.value !== "") r.value = num.value; });
  if (sel) sel.addEventListener("change", () => {
    box.classList.toggle("off", sel.value !== "");
    if (sel.value === "") r.value = num.value || p.min;
  });
}

function renderForm(group, body = $("#formBody")) {
  // osd_layout (type layout) has its own editor on the OSD tab
  renderParams(tf(`group.${group}`, group), state.schema.filter((p) => p.group === group && p.type !== "layout"), body);
  if (group === "Radio" || group === "Telemetry") radioNotes(group, body);
}

// the Live tab: a few picture settings under the video
function renderLive() {
  const params = LIVE_KEYS.map((k) => state.schema.find((p) => p.key === k)).filter(Boolean);
  renderParams(t("live.tune"), params, $("#liveControls"), true);
  const note = document.createElement("p");
  note.className = "sub";
  note.textContent = t("live.tuneNote");
  $("#liveControls").appendChild(note);
}

function renderParams(title, params, body, sliders = false) {
  body.innerHTML = "";
  const box = document.createElement("div");
  box.className = "box";
  box.innerHTML = "<h3></h3>";
  box.firstChild.textContent = title;
  for (const p of params) {
    const row = document.createElement("div");
    row.className = "param" + (p.key in state.edits ? " changed" : "");
    row.dataset.key = p.key;
    const [cls, label] = applyTag(p);
    const range = p.type === "int" ? ` · ${p.min}–${p.max}` : "";
    // key and apply mode come from the board: text only, never markup
    const name = document.createElement("div");
    name.className = "name";
    name.append(p.key, tagSpan(cls, label));
    if (p.key === state.txpowerKey) name.append(tagSpan("inuse", t("form.inUse")));
    row.appendChild(name);
    const value = p.key in state.edits && state.edits[p.key] !== null ? state.edits[p.key] : state.values[p.key];
    row.appendChild(control(p, value, sliders));
    const help = document.createElement("div");
    help.className = "help";
    // setting help: the language file's text, else the board's own (English)
    const h = tf(`param.${p.key}`, p.help);
    help.textContent = p.default === "" ? h : h + t("form.default", { d: p.default, range });
    row.appendChild(help);
    box.appendChild(row);
  }
  body.appendChild(box);
}

function radioNotes(group, body) {
  if (group === "Radio") {
    const note = document.createElement("div");
    note.className = "box note";
    note.innerHTML = `<h3>${t("radio.txTitle")}</h3>` + t("radio.txNote.html");
    body.appendChild(note);
  }
  if (group === "Radio" || group === "Telemetry") {
    const note = document.createElement("p");
    note.className = "muted";
    note.innerHTML = t("radio.linkNote.html");
    body.appendChild(note);
  }
}

function updateSaveBar() {
  const keys = Object.keys(state.edits);
  const invalid = keys.filter((k) => state.edits[k] === null);
  $("#saveBar").hidden = keys.length === 0;
  $("#save").disabled = invalid.length > 0;
  $("#saveInfo").textContent = invalid.length
    ? t("save.fix", { keys: invalid.join(", ") })
    : t(keys.length > 1 ? "save.unsavedN" : "save.unsaved1", { n: keys.length }) + " " +
      keys.map((k) => `${k}=${state.edits[k]}`).join("  ");
}

// `fpv set` for a {key: value} object (form Save, presets, restore). A
// restore can hold every setting: one command line that long is too much
// for the hotspot / radio path, so the pairs go in calls of at most
// SET_CHUNK. fpv validates every pair of one call before it writes any;
// when a later call fails the earlier ones are saved, and the toast says
// which settings were saved and which were not.
const SET_CHUNK = 12;
// keys fpv checks against each other in one call: keep them together
const SET_TOGETHER = [["fec_k", "fec_n"], ["video_mode", "sensor", "size", "fps"]];

function setChunks(values) {
  const entries = Object.entries(values);
  const groups = [];
  const done = new Set();
  for (const [k] of entries) {
    if (done.has(k)) continue;
    const tie = SET_TOGETHER.find((g) => g.includes(k));
    const keys = tie ? tie.filter((x) => x in values) : [k];
    keys.forEach((x) => done.add(x));
    groups.push(keys.map((x) => [x, values[x]]));
  }
  const chunks = [];
  for (const g of groups) {
    const last = chunks[chunks.length - 1];
    if (last && last.length + g.length <= SET_CHUNK) last.push(...g);
    else chunks.push([...g]);
  }
  return chunks;
}

async function applyValues(values) {
  const chunks = setChunks(values);
  if (!chunks.length) return null;
  const all = { ok: true, results: [], warnings: [], fpv_running: true };
  let failed = null;
  for (let i = 0; i < chunks.length; i++) {
    const args = ["set"];
    for (const [k, v] of chunks[i]) args.push(k, String(v));
    let r;
    try { r = await fpv(...args); } catch (e) { r = { ok: false, error: String(e && e.message || e) }; }
    if (!r.ok) { failed = { i, error: r.error }; break; }
    all.results.push(...r.results);
    if (r.warning && !all.warnings.includes(r.warning)) all.warnings.push(r.warning);
    if (!r.fpv_running) all.fpv_running = false;
  }
  const r = all;
  r.warning = all.warnings.join("\n");

  for (const res of r.results) state.values[res.key] = res.value;
  if (r.results.some((x) => x.key === "name")) showCraftName(state.values.name);
  state.schema.forEach((p) => (p.value = state.values[p.key]));

  if (failed) {
    r.ok = false;
    r.error = failed.error;
    const notSaved = chunks.slice(failed.i).flat().map(([k]) => k);
    if (!r.results.length) { toast(failed.error, "err"); return r; }
    // some calls went through: say exactly what is on the board now
    toast(t("save.partial", {
      saved: r.results.map((x) => `${x.key} = ${x.value}`).join(", "),
      notSaved: notSaved.join(", "), e: failed.error,
    }), "err");
    return r;
  }

  const lines = r.results.map((x) => `${x.key} = ${x.value}  → ${x.result}`);
  if (r.warning) lines.push("", "⚠ " + r.warning);
  if (!r.fpv_running) lines.push("", t("toast.savedOff"));
  // radio commands turned on: the board's warning (public key etc.) must not
  // vanish in a toast
  if (String(values.remote_enabled) === "true" && r.warning) alert(t("save.remoteWarning", { w: r.warning }));
  const needs = new Set(r.results.filter((x) => x.result === "restart-needed").map((x) => x.apply));
  const actions = [];
  if (needs.size) {
    const what = needs.has("video") && needs.has("link") ? "all" : needs.has("link") ? "link" : "video";
    actions.push([t(`restart.${what}`), async () => {
      const rr = await fpv("restart", what);
      rr.ok ? toast(rr.restarted ? t(`restarted.${what}`) : rr.message, "ok") : toast(rr.error, "err");
    }]);
  }
  toast(lines.join("\n"), "ok", actions);
  return r;
}

// While the preview shows, picture settings are written as you move them
// (one `fpv set` ~300 ms after the last change): you see the result at once.
let liveTimer = null, liveBusy = false;
function scheduleLiveApply() {
  clearTimeout(liveTimer);
  liveTimer = setTimeout(liveApply, 300);
}

async function liveApply() {
  if (liveBusy) return scheduleLiveApply();
  const vals = {};
  for (const [k, v] of Object.entries(state.edits)) {
    const p = state.schema.find((x) => x.key === k);
    if (v !== null && p && LIVE_APPLY.includes(p.apply)) vals[k] = v;
  }
  if (!Object.keys(vals).length) return;
  liveBusy = true;
  const args = ["set"];
  for (const [k, v] of Object.entries(vals)) args.push(k, v);
  const r = await fpv(...args);
  liveBusy = false;
  if (!r.ok) return toast(r.error, "err");
  for (const res of r.results) {
    state.values[res.key] = res.value;
    if (state.edits[res.key] === vals[res.key]) delete state.edits[res.key];
  }
  state.schema.forEach((p) => (p.value = state.values[p.key]));
  $$(".param.changed").forEach((row) => {
    if (!(row.dataset.key in state.edits)) row.classList.remove("changed");
  });
  updateSaveBar();
}

async function save() {
  $("#save").disabled = true;
  const r = await applyValues(state.edits);
  $("#save").disabled = false;
  if (!r) return;
  if (!r.ok) {
    // keep the edits that did not reach the board
    for (const res of r.results) delete state.edits[res.key];
    updateSaveBar();
    rerenderForms();
    return;
  }
  state.edits = {};
  updateSaveBar();
  rerenderForms();
}

// redraw the settings form(s) of the current tab after values changed
function rerenderForms() {
  if (!NON_FORM_TABS.includes(state.tab)) renderForm(state.tab);
  else if (state.tab === "dvr") renderForm("DVR", $("#dvrSettings"));
  else if (state.tab === "image") renderImage();
  else if (state.tab === "status") { renderForm("Board", $("#nameSettings")); renderForm("Hotspot", $("#hsSettings")); }
  else if (state.tab === "live") renderLive();
  else if (state.tab === "osd") { renderOsd(); renderForm("OSD", $("#osdSettings")); }
}

function revert() {
  state.edits = {};
  updateSaveBar();
  rerenderForms();
}

// ---------------------------------------------------------------- install

// "Install / update on board": the scripts (fpv, S99fpv, wfb.sh) have to match
// the binaries in the image (rkfpv, fpvd, dvrhttpd, ...). Say which firmware
// the board runs and which one this page's files come from; when they differ,
// the user must type a word to go on. A NAND board (Mini B, Pro) that no longer
// boots cannot be fixed by pulling a card: it needs reflashing.
async function installScripts(haveFpv) {
  const [bv, fv] = await Promise.all([
    haveFpv ? fpv("version") : Promise.resolve({ ok: false }),
    board.filesVersion(),
  ]);
  const boardVer = bv.ok ? `${bv.version || "unknown"} (${bv.rkfpv_commit || "?"})` : t("install.unknown");
  const filesVer = fv.ok ? `${fv.version} (${fv.commit || "?"})` : t("install.unknown");
  const short = (c) => String(c || "").slice(0, 9);
  const same = bv.ok && fv.ok && bv.version && bv.version === fv.version &&
    short(bv.rkfpv_commit) === short(fv.commit) && !/unknown|dirty/.test(bv.version + fv.version);
  const vars = { board: boardVer, files: filesVer, kind: bv.board || "?" };
  if (same) {
    if (!confirm(t("install.confirmSame", vars))) return false;
  } else {
    const word = t("install.word");
    const a = prompt(t("install.confirmDiff", { ...vars, word }));
    if (a === null) return false;
    if (a.trim().toLowerCase() !== word.toLowerCase()) { toast(t("install.cancelled"), "err"); return false; }
  }
  const r = await board.install();
  r.ok ? toast(t("toast.installed", { files: r.installed.join(", ") }), "ok") : toast(r.error, "err");
  return r.ok;
}

// ---------------------------------------------------------------- hotspot

async function loadHotspot() {
  const r = await fpv("hotspot", "status");
  const box = $("#hsState");
  box.innerHTML = "";
  if (!r.ok) { box.textContent = r.error; return; }
  const b = document.createElement("span");
  b.className = "recbadge" + (r.mode === "hotspot" ? " rec" : "");
  b.textContent = t(r.mode === "hotspot" ? "hs.on" : r.mode === "switching" ? "hs.switching" : "hs.off");
  const sub = document.createElement("span");
  sub.className = "sub";
  sub.textContent = t("hs.info", { sw: r.switch, ssid: r.ssid || t("hs.ssidLater"), pass: r.pass || "-", ch: r.channel }) +
    (r.mode === "hotspot" ? t("hs.clients", { n: r.clients, addr: r.address }) : "");
  box.append(b, sub);
}

// ---------------------------------------------------------------- image + IQ

function renderImage() {
  for (const [g, sel] of IMAGE_GROUPS) renderForm(g, $(sel));
}

const IQ_STOCK = "/oem/usr/share/iqfiles", IQ_CUSTOM = "/userdata/iq";
let iqInfo = null;

async function loadIq() {
  const [r, h] = await Promise.all([fpv("iq", "status"), fpv("iq", "history")]);
  if (!r.ok) { $("#iqState").textContent = r.error; return; }
  iqInfo = r;
  const custom = r.configured === IQ_CUSTOM;
  $("#iqState").innerHTML = "";
  const b = document.createElement("span");
  b.className = "recbadge" + (r.fallback ? " warn" : "");
  b.textContent = t(r.fallback ? "iq.fallback" : custom ? "iq.custom" : "iq.stock");
  const sub = document.createElement("span");
  sub.className = "sub";
  sub.textContent = (r.fallback ? " " + t("iq.fallbackNote", { note: r.note }) : "") +
    (r.sensor ? "  " + t("iq.sensor", { s: r.sensor }) : "") + (+r.tries ? "  · " + t("iq.tries", { n: r.tries }) : "");
  $("#iqState").append(b, sub);
  $("#iqUseStock").disabled = !custom;
  $("#iqUseCustom").disabled = custom || !r.custom.length;

  const adb = board.caps.iqFiles && (board.kind === "usb" || conn().transport === "adb");
  const tb = $("#iqFiles");
  tb.innerHTML = "";
  const rows = [...r.custom.map((f) => ({ ...f, where: "custom" })), ...r.stock.map((f) => ({ ...f, where: "stock" }))];
  for (const f of rows) {
    const tr = document.createElement("tr");
    tr.innerHTML = `<td></td><td class="mono"></td><td></td><td></td>`;
    const active = (f.where === "custom") === custom;
    tr.children[0].textContent = t(`iq.where.${f.where}`) + (active ? " ●" : "");
    tr.children[1].textContent = f.name;
    tr.children[2].textContent = fmtMB(f.size);
    const dl = document.createElement("button");
    dl.textContent = t("btn.download");
    dl.disabled = !adb;
    dl.onclick = () => iqDownload(f.name, f.where);
    tr.children[3].append(dl);
    tb.appendChild(tr);
  }
  $("#iqHint").textContent = adb ? "" : t(board.kind === "local" ? "iq.needAdb" : "iq.needUsb");
  $("#iqUpload").disabled = !adb;

  const hb = $("#iqHistory");
  hb.innerHTML = "";
  const hist = h.ok ? h.history.sort((a, b2) => b2.version - a.version) : [];
  $("#iqHistBox").hidden = !hist.length;
  for (const v of hist) {
    const tr = document.createElement("tr");
    tr.innerHTML = `<td class="mono"></td><td></td><td></td><td></td>`;
    tr.children[0].textContent = v.name;
    tr.children[1].textContent = t("iq.version", { v: v.version });
    tr.children[2].textContent = fmtMB(v.size);
    const rb = document.createElement("button");
    rb.textContent = t("iq.rollback");
    rb.onclick = async () => {
      if (!confirm(t("iq.rollbackConfirm", { name: v.name, v: v.version }))) return;
      const x = await fpv("iq", "rollback", v.name, String(v.version));
      x.ok ? (toast(t("iq.restored", { name: v.name, v: v.version }), "ok",
                    [[t("restart.video"), restartVideo]]), loadIq()) : toast(x.error, "err");
    };
    tr.children[3].append(rb);
    hb.appendChild(tr);
  }
}

async function restartVideo() {
  const r = await fpv("restart", "video");
  r.ok ? toast(r.restarted ? t("toast.videoRestarted") : r.message, "ok") : toast(r.error, "err");
  setTimeout(loadIq, 4000);
}

async function useIq(dir) {
  const r = await applyValues({ iq_dir: dir });
  if (r && r.ok) loadIq();
}

async function iqDownload(name, where) {
  const r = await board.iqPull(name, where);
  if (!r.ok) return toast(r.error, "err");
  const a = document.createElement("a");
  a.href = URL.createObjectURL(new Blob([r.bytes], { type: "application/json" }));
  a.download = name;
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 5000);
}

async function iqUpload(file) {
  const buf = new Uint8Array(await file.arrayBuffer());
  toast(t("iq.uploading", { name: file.name }));
  const r = await board.iqPush(file.name, buf);
  if (!r.ok) return toast(r.error, "err");
  const custom = iqInfo && iqInfo.configured === IQ_CUSTOM;
  toast(t("iq.uploaded", { name: file.name, dir: IQ_CUSTOM }) + " " + t(custom ? "iq.thenRestart" : "iq.thenSwitch"), "ok",
        custom ? [[t("restart.video"), restartVideo]] : [[t("iq.useCustomIq"), () => useIq(IQ_CUSTOM)]]);
  loadIq();
}

// ---------------------------------------------------------------- OSD layout
// Betaflight-style editor for osd_layout ("name:on:x:y,...", x/y in 1/1000
// of the picture). Box sizes and the alignment rule mirror rkfpv
// (src/osd_layout.c, osd_elem_chars in src/config.c): the box is as wide as
// the element's longest text; text is left / centred / right in the box by
// the third of the picture the box is in.

const OSD_ELEMS = [
  // name, longest text (sets the box width), sample shown on the wallpaper;
  // the label is the language file's osd.el.<name>
  ["mode", "GUIDED NOGPS", "ACRO"],
  ["armed", "DISARMED", "ARMED"],
  ["rec", "CARD FULL", "REC"],
  ["timer", "T 00:00", "T 03:12"],
  ["temp", "CPU 100C", "CPU 52C"],
  ["battery", "25.2V 123.4A 100%", "16.4V 12.3A 78%"],
  ["mah", "12345 mAh", "1234 mAh"],
  ["video", "2304x1296 120fps", "1280x720 30fps"],
  ["uplink", "UL -100dBm 100%", "UL -48dBm 98%"],
  ["lq", "LQ 100%", "LQ 99%"],
  ["cross", "+", "+"],
];
const osdLabel = (n) => t(`osd.el.${n}`);
const osd = { pos: {}, drag: null };

function osdParse(s) {
  const pos = {};
  for (const it of String(s || "").split(",")) {
    const m = /^([a-z]+):([01]):(\d+):(\d+)$/.exec(it);
    if (m) pos[m[1]] = { on: m[2] === "1", x: +m[3], y: +m[4] };
  }
  return pos;
}

function osdDefault() {
  const p = state.schema.find((x) => x.key === "osd_layout");
  const pos = osdParse(p ? p.default : "");
  for (const [n] of OSD_ELEMS) if (!pos[n]) pos[n] = { on: false, x: 500, y: 500 };
  return pos;
}

function osdString() {
  return OSD_ELEMS.map(([n]) => { const p = osd.pos[n]; return `${n}:${p.on ? 1 : 0}:${p.x}:${p.y}`; }).join(",");
}

// picture size and font metrics as rkfpv uses them (osd.c: 30 px font from 1000 lines)
function osdGeom() {
  const [sw, sh] = String(state.values.size || "1280x720").split("x").map(Number);
  const w = sw & ~15, h = sh & ~15;          // the OSD region, as osd_create rounds it
  const big = h >= 1000;
  return { w, h, adv: big ? 18 : 12, lh: big ? 38 : 26 };
}

// stage look: the live picture (placeCanvas put it here) or the wallpaper
function osdBg(here) {
  const stage = $("#osdStage");
  stage.classList.toggle("live", here);
  $("#osdBgNote").textContent = t(here ? "osd.bgLive" : "osd.bgWallpaper");
}

function renderOsd() {
  // firmware from before osd_layout: nothing to edit
  const old = !state.schema.some((x) => x.key === "osd_layout");
  $("#osdOld").hidden = !old;
  $(".osdWrap").hidden = old;
  if (old) return;
  osd.pos = { ...osdDefault(), ...osdParse(state.values.osd_layout) };
  $("#osdOff").hidden = state.values.osd === "1";
  const list = $("#osdItems");
  list.innerHTML = "";
  for (const [n] of OSD_ELEMS) {
    const label = osdLabel(n);
    const l = document.createElement("label");
    const cb = document.createElement("input");
    cb.type = "checkbox";
    cb.checked = osd.pos[n].on;
    cb.onchange = () => { osd.pos[n].on = cb.checked; osdDraw(); osdApply(); };
    const span = document.createElement("span");
    span.textContent = label;
    l.append(cb, span);
    list.appendChild(l);
  }
  placeCanvas();
  osdDraw();
}

function osdDraw() {
  const g = osdGeom(), stage = $("#osdStage"), boxes = $("#osdBoxes");
  const sw = stage.clientWidth, s = sw / g.w;
  if (!sw) return;
  boxes.innerHTML = "";
  for (const [n, longest, sample] of OSD_ELEMS) {
    const label = osdLabel(n);
    const p = osd.pos[n];
    if (!p.on) continue;
    const b = document.createElement("div");
    b.className = "osdBox";
    b.dataset.name = n;
    if (n === "cross") {
      const size = Math.round(g.h / 40) * 2 + 1;
      b.classList.add("osdCross");
      Object.assign(b.style, { left: `${(p.x * g.w / 1000 - size / 2) * s}px`, top: `${(p.y * g.h / 1000 - size / 2) * s}px`,
        width: `${size * s}px`, height: `${size * s}px` });
    } else {
      const bw = longest.length * g.adv + 2;
      let x = Math.floor(p.x * g.w / 1000), y = Math.floor(p.y * g.h / 1000);
      x = Math.max(0, Math.min(x, g.w - bw));
      y = Math.max(0, Math.min(y, g.h - g.lh));
      const mid = x + bw / 2;
      Object.assign(b.style, {
        left: `${x * s}px`, top: `${y * s}px`, width: `${bw * s}px`, height: `${g.lh * s}px`,
        lineHeight: `${g.lh * s}px`, fontSize: `${g.adv * s / 0.6}px`,
        textAlign: mid > 2 * g.w / 3 ? "right" : mid >= g.w / 3 ? "center" : "left",
      });
      b.textContent = sample;
    }
    const tag = document.createElement("span");
    tag.className = "tag";
    tag.textContent = label;
    b.appendChild(tag);
    b.onpointerdown = (e) => osdDragStart(e, n);
    boxes.appendChild(b);
  }
}

// drag: the boxes are redrawn while moving, so the stage holds the pointer
function osdDragStart(e, n) {
  e.preventDefault();
  const stage = $("#osdStage");
  stage.setPointerCapture(e.pointerId);
  const p = osd.pos[n];
  osd.drag = { n, sx: e.clientX, sy: e.clientY, x0: p.x, y0: p.y, moved: false };
  osdMark();
}

function osdMark() {
  const d = osd.drag;
  $$("#osdBoxes .osdBox").forEach((b) => b.classList.toggle("drag", !!d && b.dataset.name === d.n));
}

function osdDragMove(e) {
  const d = osd.drag;
  if (!d) return;
  const g = osdGeom(), s = $("#osdStage").clientWidth / g.w;
  // move in picture pixels, snapped to the character grid like Betaflight
  let px = d.x0 * g.w / 1000 + (e.clientX - d.sx) / s;
  let py = d.y0 * g.h / 1000 + (e.clientY - d.sy) / s;
  if (d.n !== "cross") {
    px = Math.round(px / g.adv) * g.adv;
    py = Math.round(py / (g.lh / 2)) * (g.lh / 2);
  }
  const x = Math.max(0, Math.min(1000, Math.round(px * 1000 / g.w)));
  const y = Math.max(0, Math.min(1000, Math.round(py * 1000 / g.h)));
  if (x === osd.pos[d.n].x && y === osd.pos[d.n].y) return;
  osd.pos[d.n].x = x;
  osd.pos[d.n].y = y;
  d.moved = true;
  osdDraw();
  osdMark();
}

function osdDragEnd() {
  const d = osd.drag;
  osd.drag = null;
  osdMark();
  if (d && d.moved) osdApply();
}

let osdBusy = false, osdAgain = false;
async function osdApply() {
  if (osdBusy) { osdAgain = true; return; }   // one fpv call at a time, the last state wins
  osdBusy = true;
  const v = osdString();
  let r;
  try {
    r = await fpv("set", "osd_layout", v);
  } catch (e) {
    r = { ok: false, error: String(e && e.message || e) };
  } finally {
    osdBusy = false;
  }
  if (!r.ok) {
    toast(r.error, "err");
    if (osdAgain) { osdAgain = false; osdApply(); }
    return;
  }
  state.values.osd_layout = v;
  state.schema.forEach((p) => { if (p.key === "osd_layout") p.value = v; });
  $("#osdInfo").textContent = t(r.fpv_running || pv.on ? "osd.savedLive" : "osd.savedOff");
  if (osdAgain) { osdAgain = false; osdApply(); }
}

$("#osdStage").onpointermove = osdDragMove;
$("#osdStage").onpointerup = $("#osdStage").onpointercancel = osdDragEnd;
$("#osdReset").onclick = () => {
  if (!confirm(t("osd.resetConfirm"))) return;
  osd.pos = osdDefault();
  state.values.osd_layout = osdString();
  renderOsd();
  osdApply();
};
$("#osdOn").onclick = async () => {
  const r = await applyValues({ osd: "1" });
  if (r && r.ok) { $("#osdOff").hidden = true; if (pv.on) restartVideo(); }
};
window.addEventListener("resize", () => { if (state.tab === "osd") osdDraw(); });

// ---------------------------------------------------------------- DVR

const fmtMB = (b) => (b / 1048576).toFixed(b < 10485760 ? 1 : 0) + " MB";
let dvrState = "";

async function refreshDvr() {
  const r = await fpv("dvr", "status");
  if (!r.ok) return;
  dvrState = r.state;
  const badge = $("#dvrBadge"), btn = $("#dvrToggle");
  const label = tf(`dvr.state.${r.state}`, r.state);
  badge.textContent = label;
  badge.className = "recbadge" + (r.state === "recording" || r.state === "waiting" ? " rec"
    : ["full", "error", "no-card", "unformatted"].includes(r.state) ? " warn" : "");
  $("#dvrFormat").hidden = r.state !== "unformatted";
  hotspotLimits();
  const rec = r.state === "recording" || r.state === "waiting";
  btn.textContent = t(rec ? "dvr.stop" : "dvr.start");
  btn.disabled = !r.fpv_running || r.state === "no-card" || r.state === "unformatted";
  $("#dvrFile").textContent = rec && r.file !== "-" ? r.file : "";
  $("#dvrSub").textContent = r.state === "unformatted" ? t("dvr.unformatted") + (state.overHotspot ? " " + t("hs.usbOnly") : "")
    : !r.fpv_running ? t("dvr.fpvOff")
    : rec ? t("dvr.written", { mb: fmtMB(+r.bytes) }) + (+r.drops ? t("dvr.drops", { n: r.drops }) : "") +
      (r.mem_avail_kb ? t("dvr.ram", { mb: (r.mem_avail_kb / 1024).toFixed(1) }) : "")
    : r.error ? t("dvr.error", { e: r.error.replace(/_/g, " ") }) : "";
  const total = +r.total_mb, free = +r.free_mb;
  $("#dvrBar").style.width = total ? `${Math.round(100 * (total - free) / total)}%` : "0";
  $("#dvrSpace").textContent = total ? t("dvr.space", { free: (free / 1024).toFixed(1), total: (total / 1024).toFixed(1) }) : "";
}

async function toggleDvr() {
  const start = !(dvrState === "recording" || dvrState === "waiting");
  const r = await fpv("dvr", start ? "start" : "stop");
  if (!r.ok) return toast(r.error, "err");
  toast(t(start ? "dvr.started" : "dvr.stopped"), "ok");
  setTimeout(() => { refreshDvr(); loadDvrFiles(); }, 1200);
}

let dvrFiles = [];
// ticked recordings (names); cleared on every reload of the list
const dvrSel = new Set();
let dvrSelLast = -1;     // index of the last clicked box, for shift-click ranges

function dvrSelectable() { return dvrFiles.filter((f) => !f.recording); }

function updateDelSel() {
  const b = $("#dvrDelSel");
  b.textContent = t("dvr.delSel", { n: dvrSel.size });
  b.disabled = dvrSel.size === 0;
  const all = $("#dvrSelAll"), n = dvrSelectable().length;
  all.disabled = n === 0;
  all.checked = n > 0 && dvrSel.size === n;
  all.indeterminate = dvrSel.size > 0 && dvrSel.size < n;
}

function setDvrSel(name, on) {
  on ? dvrSel.add(name) : dvrSel.delete(name);
  const cb = $(`#dvrFiles input[data-name="${CSS.escape(name)}"]`);
  if (cb) cb.checked = on;
}

// several at once: fpv checks every name of a call before it deletes any;
// chunks of 20 stay under fpvd's / the hotspot server's 32 arguments
async function deleteSelected() {
  const names = [...dvrSel];
  if (!names.length) return;
  const bytes = dvrFiles.filter((f) => dvrSel.has(f.name)).reduce((s, f) => s + (+f.size || 0), 0);
  if (!confirm(t("dvr.delSelConfirm", { n: names.length, mb: fmtMB(bytes) }))) return;
  let done = 0;
  for (let i = 0; i < names.length; i += 20) {
    const r = await fpv("dvr", "delete", ...names.slice(i, i + 20));
    if (!r.ok) { toast(r.error, "err"); break; }
    done += r.deleted;
  }
  if (done) toast(t("dvr.deleted", { n: done }), "ok");
  loadDvrFiles();
}

async function loadDvrFiles() {
  const tb = $("#dvrFiles");
  const r = await fpv("dvr", "list");
  tb.innerHTML = "";
  dvrSel.clear();
  dvrSelLast = -1;
  if (!r.ok) { $("#dvrHint").textContent = r.error; dvrFiles = []; updateDelSel(); return; }
  dvrFiles = r.files;
  const direct = board.kind === "hotspot";
  const adb = direct || board.kind === "usb" || ["adb", "hotspot"].includes(conn().transport);
  $("#dvrHint").textContent = t(!r.files.length ? "dvr.none" : direct ? "dvr.hintHotspot"
    : board.kind === "usb" ? "dvr.hintUsb" : adb ? "dvr.hintLocal" : "dvr.hintNeed");
  r.files.forEach((f, idx) => {
    const tr = document.createElement("tr");
    tr.innerHTML = `<td class="dvrsel"><input type="checkbox"></td><td class="mono"></td><td></td><td></td>`;
    const sel = tr.querySelector("input");
    sel.dataset.name = f.name;
    sel.disabled = f.recording;
    sel.onclick = (e) => {
      // shift-click: the whole range from the last clicked box gets this state
      if (e.shiftKey && dvrSelLast >= 0) {
        const [a, b] = [Math.min(dvrSelLast, idx), Math.max(dvrSelLast, idx)];
        for (const g of dvrFiles.slice(a, b + 1)) if (!g.recording) setDvrSel(g.name, sel.checked);
      } else setDvrSel(f.name, sel.checked);
      dvrSelLast = idx;
      updateDelSel();
    };
    const bbl = f.name.endsWith(".bbl");   // flight controller blackbox log (bblog), for Gyroflow
    const sync = f.name.endsWith(".sync"); // where each .bbl log starts in the video (offset_ms)
    tr.children[1].textContent = f.name + (bbl ? "  " + t("dvr.blackbox") : sync ? "  " + t("dvr.sync") : "")
      + (f.recording ? "  " + t("dvr.recording") : "");
    tr.children[2].textContent = fmtMB(f.size);
    const dl = document.createElement("button");
    dl.textContent = t("btn.download");
    dl.disabled = !adb || f.recording;
    dl.onclick = () => pull(f.name, dl);
    const play = document.createElement("a");
    play.textContent = t("dvr.play");
    play.className = "btn ghost";
    play.target = "_blank";
    play.rel = "noopener";
    play.href = board.dvrFileUrl(f.name, false);
    play.hidden = !direct || f.recording || bbl || sync;
    const del = document.createElement("button");
    del.textContent = t("btn.delete");
    del.className = "ghost danger";
    del.disabled = f.recording;
    del.onclick = async () => {
      if (!confirm(t("dvr.delConfirm", { name: f.name }))) return;
      const d = await fpv("dvr", "delete", f.name);
      d.ok ? loadDvrFiles() : toast(d.error, "err");
    };
    tr.children[3].append(play, dl, del);
    tb.appendChild(tr);
  });
  updateDelSel();
}

async function pull(name, btn, folder = null) {
  if (board.kind === "hotspot") {
    // the board sends it as an attachment: the browser saves it, the page stays
    const a = document.createElement("a");
    a.href = board.dvrFileUrl(name, true);
    a.rel = "noopener";
    document.body.appendChild(a);
    a.click();
    a.remove();
    toast(t("dvr.downloading", { name }), "ok");
    return true;
  }
  const old = btn ? btn.textContent : "";
  if (btn) { btn.disabled = true; btn.textContent = t("dvr.busy"); }
  const total = (dvrFiles.find((f) => f.name === name) || {}).size || 0;
  const onBytes = (n) => {
    if (btn && total) btn.textContent = `${Math.floor(100 * n / total)} %`;
  };
  const r = await board.dvrSave(name, { folder, onBytes });
  if (btn) { btn.disabled = false; btn.textContent = old; }
  if (r.cancelled) return false;
  if (!r.ok) { toast(r.error, "err"); return false; }
  toast(t("dvr.done", { name, mb: fmtMB(r.size), s: r.seconds, rate: r.mbps }) + "\n" + r.path, "ok",
        board.caps.savesOnPc ? [[t("dvr.open"), () => post("/api/dvr/open", {})]] : []);
  return true;
}

async function pullAll() {
  const todo = dvrFiles.filter((f) => !f.recording);
  // over USB: one folder for all of them (asked once) instead of a dialog per file
  let folder = null;
  if (todo.length && board.kind === "usb") {
    try { folder = await board.pickDvrFolder(); } catch (e) { if (e.name === "AbortError") return; toast(String(e), "err"); return; }
  }
  for (let i = 0; i < todo.length; i++) {
    toast(t("dvr.allProgress", { i: i + 1, n: todo.length, name: todo[i].name }));
    if (!(await pull(todo[i].name, null, folder))) return;
  }
  if (todo.length) toast(t("dvr.allDone", { n: todo.length }), "ok",
    board.caps.savesOnPc ? [[t("dvr.open"), () => post("/api/dvr/open", {})]] : []);
}

// ---------------------------------------------------------------- presets + backup

// same rules as files/fpv validate(), per schema type; fpv checks again on save.
// Used by the forms, backup / restore, presets and factory defaults.
const OSD_COORD = "([0-9]|[1-9][0-9]|[1-9][0-9][0-9]|1000)";
function validValue(p, v) {
  v = String(v);
  if (p.specials && p.specials.includes(v)) return true;
  switch (p.type) {
    case "str":
      return /^[A-Za-z0-9_.-]*$/.test(v) && v.length >= p.min && v.length <= p.max;
    case "enum":
      return p.choices.includes(v);
    case "layout": {
      // name:on:x:y items, single commas, names the board knows, x y 0..1000
      if (!v || v.length > p.max || /[^a-z0-9:,]/.test(v)) return false;
      const item = new RegExp(`^(${OSD_ELEMS.map(([n]) => n).join("|")}):[01]:${OSD_COORD}:${OSD_COORD}$`);
      return v.split(",").every((it) => item.test(it));
    }
    default:   // int, bool: a whole number, negative ones too (isp_ev -30)
      return /^-?\d+$/.test(v) && +v >= p.min && +v <= p.max;
  }
}

function factoryPreset() {
  return {
    file: "", name: t("presets.factory"),
    description: t("presets.factoryDesc"),
    // the craft name stays: it says which aircraft this is (fpv reset keeps it too)
    values: Object.fromEntries(state.schema.filter((p) => p.key !== "name").map((p) => [p.key, p.default])),
  };
}

async function loadPresets() {
  const list = $("#presetList");
  list.textContent = t("misc.loading");
  let presets = [];
  try {
    const r = await board.presets();
    if (r.ok) presets = r.presets;
    else toast(r.error, "err");
  } catch (e) { toast(t("presets.err", { e }), "err"); }
  presets.unshift(factoryPreset());
  list.innerHTML = "";
  for (const pr of presets) {
    const card = document.createElement("div");
    card.className = "preset";
    const keys = Object.keys(pr.values);
    card.innerHTML = `<div class="pname"></div><div class="pdesc"></div><div class="pkeys"></div>`;
    // preset files carry English; the language file may translate them by file name
    const name = pr.file ? tf(`preset.${pr.file}.name`, pr.name) : pr.name;
    const desc = pr.file ? tf(`preset.${pr.file}.desc`, pr.description || "") : pr.description || "";
    card.querySelector(".pname").textContent = name;
    card.querySelector(".pdesc").textContent = desc;
    card.querySelector(".pkeys").textContent =
      keys.length > 8 ? t("presets.nSettings", { n: keys.length }) : keys.join(" · ");
    const b = document.createElement("button");
    b.textContent = t("presets.compare");
    b.onclick = () => showDiff(t("presets.diffTitle", { name }), desc, pr.values);
    card.appendChild(b);
    list.appendChild(card);
  }
}

async function backup() {
  const r = await fpv("get");
  if (!r.ok) return toast(r.error, "err");
  const now = new Date();
  const doc = { format: "rkfpv-backup", version: 1, created: now.toISOString(), values: r.values };
  const pad = (n) => String(n).padStart(2, "0");
  const name = `rkfpv-backup-${r.values.name ? r.values.name + "-" : ""}${now.getFullYear()}${pad(now.getMonth() + 1)}${pad(now.getDate())}` +
    `-${pad(now.getHours())}${pad(now.getMinutes())}.json`;
  const a = document.createElement("a");
  a.href = URL.createObjectURL(new Blob([JSON.stringify(doc, null, 2) + "\n"], { type: "application/json" }));
  a.download = name;
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 5000);
  toast(t("backup.saved", { name, n: Object.keys(r.values).length }), "ok");
}

async function restoreFile(file) {
  let doc;
  try { doc = JSON.parse(await file.text()); } catch (e) { return toast(t("backup.notJson", { name: file.name, e: e.message }), "err"); }
  const values = doc && typeof doc.values === "object" && !Array.isArray(doc.values) && doc.values;
  if (!values) return toast(t("backup.noValues", { name: file.name }), "err");
  const when = doc.created ? t("backup.when", { d: new Date(doc.created).toLocaleString(lang === "zh" ? "zh-CN" : undefined) }) : "";
  showDiff(t("backup.diffTitle", { name: file.name }), (doc.description || t("backup.backup")) + when, values);
}

// Compare `values` with the board and tick what to apply. Link settings
// start unticked: changing them without the ground station loses the link.
let diffRows = [];
function showDiff(title, desc, values) {
  if (Object.keys(state.edits).length &&
      !confirm(t("diff.discard"))) return;
  revert();
  const box = $("#diffBox");
  $("#diffTitle").textContent = title;
  $("#diffDesc").textContent = desc;
  const tb = $("#diffTable tbody");
  tb.innerHTML = "";
  diffRows = [];
  const same = [], skipped = [];
  for (const [key, raw] of Object.entries(values)) {
    const p = state.schema.find((x) => x.key === key);
    const v = String(raw);
    if (!p) { skipped.push(t("diff.unknown", { key })); continue; }
    if (v === state.values[key]) { same.push(key); continue; }
    const ok = validValue(p, v);
    const link = p.apply === "link";
    const tr = document.createElement("tr");
    tr.innerHTML = `<td><input type="checkbox"></td><td class="mono"></td><td class="old"></td><td>→</td><td class="new"></td><td class="note"></td>`;
    const cb = tr.querySelector("input");
    cb.checked = ok && !link;
    cb.disabled = !ok;
    tr.children[1].textContent = key;
    tr.children[2].textContent = state.values[key];
    tr.children[4].textContent = v;
    const [cls, label] = applyTag(p);
    const note = tr.children[5];
    if (!ok) note.append(tagSpan("link", t("diff.invalid")));
    else if (link) note.append(tagSpan("link", t("apply.link")), " " + t("diff.gsMatch"));
    else note.append(tagSpan(cls, label));
    if (!ok) tr.className = "bad";
    cb.onchange = updateDiffButton;
    tb.appendChild(tr);
    diffRows.push({ key, value: v, cb });
  }
  const extra = [];
  if (same.length) extra.push(t("diff.same", { n: same.length, keys: same.join(", ") }));
  if (skipped.length) extra.push(t("diff.skipped", { keys: skipped.join(", ") }));
  $("#diffExtra").textContent = extra.join("\n");
  $("#diffEmpty").hidden = diffRows.length > 0;
  $("#diffTable").hidden = diffRows.length === 0;
  box.hidden = false;
  updateDiffButton();
  box.scrollIntoView({ behavior: "smooth", block: "start" });
}

function updateDiffButton() {
  const n = diffRows.filter((r) => r.cb.checked).length;
  $("#diffApply").disabled = n === 0;
  $("#diffApply").textContent = n ? t(n > 1 ? "diff.applyN" : "diff.apply1", { n }) : t("diff.nothing");
}

async function applyDiff() {
  const sel = Object.fromEntries(diffRows.filter((r) => r.cb.checked).map((r) => [r.key, r.value]));
  $("#diffApply").disabled = true;
  const r = await applyValues(sel);
  if (r && r.ok) $("#diffBox").hidden = true;
  else updateDiffButton();
}

// ---------------------------------------------------------------- logs + cli

async function loadLog() {
  $("#logText").textContent = t("misc.loading");
  const r = await fpv("log", state.log, "300");
  $("#logText").textContent = r.ok ? r.text || t("logs.empty") : r.error;
  $("#logText").scrollTop = 1e9;
}

const cliHistory = [];
let histPos = 0;
async function cliSend(e) {
  e.preventDefault();
  const line = $("#cliIn").value.trim();
  if (!line) return;
  cliHistory.push(line);
  histPos = cliHistory.length;
  $("#cliIn").value = "";
  const out = $("#cliOut");
  out.textContent += `# ${line}\n`;
  const r = await board.cli(line);
  out.textContent += (r.ok ? r.output : t("cli.error", { e: r.error })) + "\n";
  out.scrollTop = 1e9;
  // a `fpv set` typed here changes values the forms show
  if (/^fpv\s+(set|reset)\b/.test(line)) {
    const s = await fpv("schema");
    if (s.ok) {
      state.schema = s.params;
      state.values = Object.fromEntries(s.params.map((p) => [p.key, p.value]));
      showCraftName(state.values.name);
    }
  }
}

// ---------------------------------------------------------------- wiring

// ---------------------------------------------------------------- live preview
// One decoder, one canvas. The canvas sits in the preview dock (right side on
// a wide screen, top on a phone) and moves into the Live tab while that is open.

const pv = new Preview($("#pvCanvas"), {
  onMsg: (text, ffplay = false) => {
    $("#pvMsg").textContent = text;
    $("#liveMsg").textContent = text;
    $("#pvFfplay").hidden = !ffplay;
  },
  onInfo: (text) => {
    $("#pvInfo").textContent = text;
    $("#liveInfo").textContent = text;
  },
});

function placeCanvas() {
  const cv = $("#pvCanvas");
  const live = state.tab === "live" && state.connected;
  // on the OSD tab the running preview is the stage background
  const osdHere = state.tab === "osd" && state.connected && pv.on;
  const slot = live ? $("#liveStage") : osdHere ? $("#osdStage") : $("#pvSlot");
  if (cv.parentElement !== slot) {
    if (osdHere) slot.insertBefore(cv, $("#osdBoxes"));
    else slot.appendChild(cv);
  }
  // the dock is not needed while the Live or OSD tab shows the picture itself
  $("#previewDock").hidden = !(pv.on || pvStarting) || live || osdHere;
  osdBg(osdHere);
}

let pvStarting = false;
async function previewStart() {
  if (!previewPossible()) return toast(t("preview.needs"), "err");
  if (pv.on || pvStarting) return;
  $("#previewBtn").classList.add("on");
  pvStarting = true;          // dock visible with "Starting video…" meanwhile
  placeCanvas();
  const r = await pv.start();
  pvStarting = false;
  if (!r.ok) $("#previewBtn").classList.remove("on");
  placeCanvas();
  if (state.connected) refreshStatus();   // mode badge: preview
}

async function previewStop() {
  const r = await pv.stop();
  $("#previewBtn").classList.remove("on");
  placeCanvas();
  if (r && !r.ok && state.connected) toast(r.error, "err");
  if (state.connected) refreshStatus();
}

async function previewFfplay() {
  // only one reader at a time: the browser lets go of the stream
  pv.detach();
  const r = await board.previewFfplay();
  r.ok ? pv.onMsg(t("preview.inFfplay"))
       : pv.onMsg(r.error, true);
}

function liveFullscreen() {
  const el = $("#liveStage");
  if (document.fullscreenElement) return document.exitFullscreen();
  if (!el.requestFullscreen) return;
  el.requestFullscreen().then(() => {
    // phones: turn to landscape while full screen (not every browser allows it)
    if (screen.orientation && screen.orientation.lock) screen.orientation.lock("landscape").catch(() => {});
  }).catch(() => {});
}

const DEFAULT_HOST = { fpvd: "10.0.0.1", hotspot: "10.0.0.1" };
$("#transport").onchange = () => {
  const tr = $("#transport").value;
  if (board.hosted) return hostedTransport(tr);
  const net = tr !== "adb";
  $("#host").hidden = !net;
  $("#device").hidden = net;
  $("#refresh").hidden = net;
  if (net && Object.values(DEFAULT_HOST).includes($("#host").value)) $("#host").value = DEFAULT_HOST[tr];
};
$("#refresh").onclick = loadDevices;
$("#previewBtn").onclick = () => (pv.on ? previewStop() : previewStart());
$("#pvStop").onclick = () => previewStop();
$("#pvSize").onclick = () => $("#previewDock").classList.toggle("big");
$("#pvFfplay").onclick = previewFfplay;
$("#connect").onclick = connect;
$$("#tabs a").forEach((a) => (a.onclick = () => showTab(a.dataset.tab)));
$$("#bootMode button").forEach((b) => (b.onclick = () => setBootMode(b.dataset.mode)));
$("#install").onclick = () => installScripts(true);
$$("#logSel button").forEach((b) => (b.onclick = () => {
  state.log = b.dataset.log;
  $$("#logSel button").forEach((x) => x.classList.toggle("on", x === b));
  loadLog();
}));
$("#logReload").onclick = loadLog;
$("#cliForm").onsubmit = cliSend;
$("#cliIn").onkeydown = (e) => {
  if (e.key === "ArrowUp" && histPos > 0) { $("#cliIn").value = cliHistory[--histPos]; e.preventDefault(); }
  if (e.key === "ArrowDown") { histPos = Math.min(cliHistory.length, histPos + 1); $("#cliIn").value = cliHistory[histPos] || ""; }
};
$("#save").onclick = save;
$("#dvrToggle").onclick = toggleDvr;
$("#iqUseStock").onclick = () => useIq(IQ_STOCK);
$("#iqUseCustom").onclick = () => useIq(IQ_CUSTOM);
$("#iqCopy").onclick = async () => {
  const r = await fpv("iq", "copy-stock");
  r.ok ? (toast(t("iq.copied", { n: r.copied, dir: IQ_CUSTOM }), "ok"), loadIq())
       : toast(r.error, "err");
};
$("#iqUpload").onclick = () => $("#iqFile").click();
$("#iqFile").onchange = (e) => { const f = e.target.files[0]; e.target.value = ""; if (f) iqUpload(f); };
$("#dvrRefresh").onclick = () => { refreshDvr(); loadDvrFiles(); };
$("#dvrAll").onclick = pullAll;
$("#dvrOpen").onclick = async () => { const r = await post("/api/dvr/open", {}); if (!r.ok) toast(r.error, "err"); };
$("#dvrDelSel").onclick = deleteSelected;
$("#dvrSelAll").onclick = () => {
  const on = $("#dvrSelAll").checked;
  for (const f of dvrSelectable()) setDvrSel(f.name, on);
  dvrSelLast = -1;
  updateDelSel();
};
$("#dvrDelAll").onclick = async () => {
  if (!confirm(t("dvr.delAllConfirm"))) return;
  const r = await fpv("dvr", "delete-all");
  r.ok ? (toast(t("dvr.deleted", { n: r.deleted }), "ok"), loadDvrFiles()) : toast(r.error, "err");
};
$("#dvrFormat").onclick = async () => {
  if (!confirm(t("dvr.formatConfirm"))) return;
  if (!confirm(t("dvr.formatConfirm2"))) return;
  const r = await fpv("dvr", "format", "--yes");
  r.ok ? (toast(t("dvr.formatted", { dev: r.device }), "ok"), refreshDvr(), loadDvrFiles()) : toast(r.error, "err");
};
$("#backup").onclick = backup;
$("#restore").onclick = () => $("#restoreFile").click();
$("#restoreFile").onchange = (e) => { const f = e.target.files[0]; e.target.value = ""; if (f) restoreFile(f); };
$("#diffApply").onclick = applyDiff;
$("#diffCancel").onclick = () => ($("#diffBox").hidden = true);
$$("#diffAll, #diffNone").forEach((b) => (b.onclick = () => {
  diffRows.forEach((r) => { if (!r.cb.disabled) r.cb.checked = b.id === "diffAll"; });
  updateDiffButton();
}));
$("#revert").onclick = revert;
window.onbeforeunload = () => (Object.keys(state.edits).length ? t("save.unsavedWarn") : undefined);

// light / dark: follows the system until the button picks one (kept per browser)
const darkQuery = window.matchMedia("(prefers-color-scheme: dark)");
const isDark = () => {
  const th = document.documentElement.dataset.theme;
  return th ? th === "dark" : darkQuery.matches;
};
function showThemeBtn() {
  $("#themeBtn").textContent = isDark() ? "☀" : "☾";
  $("#themeBtn").title = t(isDark() ? "theme.light" : "theme.dark");
}
$("#themeBtn").onclick = () => {
  const th = isDark() ? "light" : "dark";
  document.documentElement.dataset.theme = th;
  try { localStorage.setItem("rkfpv.theme", th); } catch (e) { /* private mode */ }
  showThemeBtn();
};
darkQuery.addEventListener("change", showThemeBtn);
showThemeBtn();

$("#liveFull").onclick = liveFullscreen;
$("#liveStage").ondblclick = liveFullscreen;

// hosted page: USB (WebUSB) or the board's hotspot; no PC-only tools
function hostedTransport(tr) {
  if (state.connected) disconnect();
  board.setTransport(tr);
  try { localStorage.setItem("rkfpv.transport", tr); } catch (e) { /* private mode */ }
  const usb = board.kind === "usb";
  $("#host").hidden = usb;
  $("#ncUsb").hidden = !usb;
  $("#ncHotspot").hidden = usb;
  $("#browserNote").hidden = board.hotspotSupported();
  $("#browserNote").innerHTML = t(usb ? "note.usb.html" : "note.hotspot.html");
  $("#installBox").hidden = !board.caps.install;
  $("#dvrOpen").hidden = !board.caps.savesOnPc;
}

if (board.hosted) {
  document.body.classList.add("hosted");
  $("#device").hidden = $("#refresh").hidden = true;
  for (const o of [...$("#transport").options]) if (!["usb", "hotspot"].includes(o.value)) o.remove();
  try { $("#host").value = localStorage.getItem("rkfpv.host") || "10.0.0.1"; } catch (e) { $("#host").value = "10.0.0.1"; }
  $("#host").onchange = () => { try { localStorage.setItem("rkfpv.host", $("#host").value.trim()); } catch (e) { /* private mode */ } };
  $("#ncLocal").hidden = true;
  let tr = board.kind;
  try { tr = localStorage.getItem("rkfpv.transport") || tr; } catch (e) { /* private mode */ }
  if (tr === "usb" && !board.usbSupported()) tr = "hotspot";
  if (board.onBoard) {
    // served by the board itself: this board, nothing to pick
    tr = "hotspot";
    $("#transport").hidden = true;
    $("#host").value = location.host;
  }
  $("#transport").value = tr;
  hostedTransport(tr);
  if (board.onBoard) $("#host").hidden = true;
  // unplugged, or the board rebooted
  board.onUsbGone(() => {
    if (!state.connected) return;
    disconnect();
    toast(t("usb.gone"), "err");
  });
  // a phone puts the page in the background: free the board's encoder for nobody
  document.addEventListener("visibilitychange", () => {
    if (document.hidden && pv.on) previewStop();
  });
  window.addEventListener("pagehide", () => {
    if (pv.on) board.previewStop();
    if (board.kind === "usb") board.usbDisconnect();
  });
  // offline copy for use without internet (hotspot, or the USB cable)
  if ("serviceWorker" in navigator && location.protocol === "https:") {
    navigator.serviceWorker.register("sw.js").catch(() => {});
  }
}
if (!board.hosted) $("#transport").querySelector('option[value="usb"]').remove();   // the PC server has its own ADB
$("#installBox").hidden = !board.caps.install;
$("#dvrOpen").hidden = !board.caps.savesOnPc;

// language: every text comes from i18n/<lang>.json; switching redraws in place
for (const [code, label] of Object.entries(LANGS)) $("#langSel").add(new Option(label, code));
$("#langSel").value = lang;
function applyLang() {
  applyDom();
  showCraftName(state.values && state.values.name);
  showThemeBtn();
  $("#connect").textContent = t(state.connected ? "conn.disconnect" : "conn.connect");
  $("#previewBtn").textContent = "▶ " + t("preview.title");
  $("#browserNote").innerHTML = t(board.kind === "usb" ? "note.usb.html" : "note.hotspot.html");
}
$("#langSel").onchange = async () => {
  await setLang($("#langSel").value);
  applyLang();
  if (state.connected) { showTab(state.tab); refreshStatus(); } else setBadge(null);
  if (state.connected && !$("#saveBar").hidden) updateSaveBar();
};
applyLang();
setBadge(null);

$("#tabs").classList.add("disabled");
showTab("status");
// ?connect[&tab=Video]: connect on load (bookmarkable; the first ADB device locally)
const qs = new URLSearchParams(location.search);
loadDevices().then(() => {
  if (!qs.has("connect") && !board.onBoard) return;
  if (qs.get("tab")) state.tab = qs.get("tab");
  connect();
});

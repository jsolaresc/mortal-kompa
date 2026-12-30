// =====================================================================
// shim.js — lo mínimo de un navegador que necesita el juego de web/js,
// apoyado en las funciones N.* del programa (retropie/src/main.c).
// =====================================================================
"use strict";
globalThis.window = globalThis;
globalThis.self = globalThis;

const fmtLog = (a) => a.map((x) => (x instanceof Error ? `${x.message}\n${x.stack}` : String(x))).join(" ");
globalThis.console = { log: (...a) => N.log(fmtLog(a)), warn: (...a) => N.log(fmtLog(a)), error: (...a) => N.log(fmtLog(a)), info() {}, debug() {} };
globalThis.performance = { now: () => N.now() };
globalThis.location = { search: "", href: "", pathname: "/", origin: "", hostname: "" };
globalThis.navigator = { userAgent: "MortalKompaPi", maxTouchPoints: 0, getGamepads: () => [] };
globalThis.screen = {};
globalThis.devicePixelRatio = 1;
globalThis.innerWidth = N.W;
globalThis.innerHeight = N.H;
globalThis.matchMedia = () => ({ matches: false, addEventListener() {} });

globalThis.URLSearchParams = class {
  constructor(s = "") { this.m = new Map(String(s).replace(/^\?/, "").split("&").filter(Boolean).map((p) => p.split("=").map(decodeURIComponent))); }
  get(k) { return this.m.has(k) ? this.m.get(k) : null; }
};

// ---- eventos ---------------------------------------------------------
class Target {
  addEventListener(t, fn, o) { ((this._ev ??= {})[t] ??= []).push({ fn, once: !!(o && o.once) }); }
  removeEventListener(t, fn) { if (this._ev && this._ev[t]) this._ev[t] = this._ev[t].filter((l) => l.fn !== fn); }
  dispatchEvent(e) {
    e.target ??= this;
    if (typeof this["on" + e.type] === "function") this["on" + e.type](e);
    const l = this._ev && this._ev[e.type];
    if (l) { this._ev[e.type] = l.filter((x) => !x.once); for (const x of l) x.fn(e); }
    return true;
  }
}
const winTarget = new Target();
globalThis.addEventListener = (...a) => winTarget.addEventListener(...a);
globalThis.removeEventListener = (...a) => winTarget.removeEventListener(...a);
globalThis.dispatchEvent = (e) => winTarget.dispatchEvent(e);
globalThis.KeyboardEvent = class { constructor(type, o = {}) { this.type = type; this.repeat = false; Object.assign(this, o); } preventDefault() {} };
globalThis.__mkKey = (code, down) => {
  // ESC hace de botón "atrás": en el menú principal cierra el juego
  if (code === "Escape") { if (down) globalThis.__androidBack?.(); return; }
  dispatchEvent(new KeyboardEvent(down ? "keydown" : "keyup", { code, key: code }));
};

// ---- tiempo ----------------------------------------------------------
let rafs = [], timers = new Map(), timerSeq = 0;
globalThis.requestAnimationFrame = (fn) => { N.raf(); rafs.push(fn); return rafs.length; };
globalThis.setTimeout = (fn, ms = 0) => { timers.set(++timerSeq, { fn, at: N.now() + (+ms || 0) }); return timerSeq; };
globalThis.setInterval = (fn, ms = 0) => { timers.set(++timerSeq, { fn, at: N.now() + ms, every: Math.max(1, ms) }); return timerSeq; };
globalThis.clearTimeout = globalThis.clearInterval = (id) => { timers.delete(id); };
globalThis.__mkFrame = (now) => {
  for (const [id, t] of [...timers]) {
    if (t.at > now || !timers.has(id)) continue;
    if (t.every) t.at = now + t.every; else timers.delete(id);
    t.fn();
  }
  for (const v of videos) v._tick();
  const r = rafs; rafs = [];
  for (const fn of r) fn(now);
};

// ---- archivos --------------------------------------------------------
globalThis.fetch = async (u) => {
  if (/^https?:/.test(u)) throw new Error("sin internet");
  const path = decodeURI(u);
  const ok = N.exists(path);
  return { ok, status: ok ? 200 : 404, text: async () => N.read(path), json: async () => JSON.parse(N.read(path)), arrayBuffer: async () => ({ path }) };
};
let store = {};
try { store = JSON.parse(N.storeLoad() || "{}"); } catch (e) { store = {}; }
globalThis.localStorage = {
  getItem: (k) => (k in store ? store[k] : null),
  setItem: (k, v) => { v = String(v); if (store[k] === v) return; store[k] = v; N.storeSave(JSON.stringify(store)); },
  removeItem: (k) => { delete store[k]; N.storeSave(JSON.stringify(store)); },
};
// Primera vez en la Pi: arrancar en 720p (la calidad automática baja a 540p
// si hace falta; en Opciones > Resolución se puede fijar a mano)
if (!store.mkp_settings_v1) store.mkp_settings_v1 = JSON.stringify({ tvQuality: 1 });

const loading = [new Map(), new Map()];   // [imágenes, sonidos]: id -> aviso
globalThis.__mkLoaded = (kind, id, ok, a, b) => { const m = loading[kind], fn = m.get(id); m.delete(id); if (fn) fn(ok, a, b); };

globalThis.Image = class extends Target {
  constructor() { super(); this._id = -1; this.width = this.height = this.naturalWidth = this.naturalHeight = 0; }
  set src(u) { this._path = decodeURI(u); this._load(); }
  get src() { return this._path; }
  _load(done) {
    this._live = true;
    this._id = N.loadImg(this._path, this._id);
    loading[0].set(this._id, (ok, w, h) => {
      if (ok) { this.width = this.naturalWidth = w; this.height = this.naturalHeight = h; }
      if (done) done(); else this.dispatchEvent({ type: ok ? "load" : "error" });
    });
  }
};
// La placa de video de la Pi tiene poca memoria: antes de cada pelea se
// sueltan las imágenes de los luchadores que ya no pelean y se vuelven a
// cargar las que falten. La llama prepareFight (web/js/flow.js).
const fighterSets = new Set();
globalThis.__mkOnlyFighters = async (sets) => {
  const list = (s) => [...Object.values(s.anims).flat(), ...s.projectile.flat()];
  const keep = new Set(sets.flatMap(list));
  for (const s of fighterSets) if (!sets.includes(s)) { for (const i of list(s)) if (i._live && !keep.has(i)) { N.unload(i._id); i._live = false; } fighterSets.delete(s); }
  await Promise.all([...keep].map((i) => (i._live ? null : new Promise((r) => i._load(r)))));
  for (const s of sets) fighterSets.add(s);
};

// ---- lienzo ----------------------------------------------------------
const colors = new Map(Object.entries({ black: 0x000000ff, white: 0xffffffff, transparent: 0 }));
function hsl(h, s, l) {
  h = ((h % 360) + 360) % 360; s /= 100; l /= 100;
  const a = s * Math.min(l, 1 - l), f = (n) => { const k = (n + h / 30) % 12; return Math.round(255 * (l - a * Math.max(-1, Math.min(k - 3, 9 - k, 1)))); };
  return [f(0), f(8), f(4)];
}
function color(s) {
  let c = colors.get(s);
  if (c !== undefined) return c;
  let r = 0, g = 0, b = 0, a = 1, m;
  if (s[0] === "#") {
    const h = s.length < 7 ? [...s.slice(1)].map((x) => x + x).join("") : s.slice(1);
    [r, g, b] = [0, 2, 4].map((i) => parseInt(h.slice(i, i + 2), 16));
    if (h.length === 8) a = parseInt(h.slice(6), 16) / 255;
  } else if ((m = s.match(/^(rgb|hsl)a?\((.*)\)$/))) {
    const p = m[2].split(/[\s,/]+/).filter(Boolean).map(parseFloat);
    [r, g, b] = m[1] === "rgb" ? p.map(Math.round) : hsl(...p);
    if (p.length > 3) a = p[3];
  } else N.log(`[AVISO] color desconocido: ${s}`);
  c = ((r * 256 + g) * 256 + b) * 256 + Math.round(a * 255);
  if (colors.size > 1500) colors.clear();
  colors.set(s, c);
  return c;
}
class Gradient { constructor(p) { this.p = p; this.c = []; } addColorStop(t, c) { this.c.push(color(c)); } }
const ALIGN = { left: 0, start: 0, center: 1, right: 2, end: 2 }, BASE = { alphabetic: 0, middle: 1, top: 2, hanging: 2 };
const SAVED = ["fillStyle", "strokeStyle", "lineWidth", "globalAlpha", "font", "textAlign", "textBaseline"];
class Ctx {
  constructor(canvas) {
    this.canvas = canvas; this._st = []; this.fillStyle = "#000"; this.strokeStyle = "#000"; this.lineWidth = 1; this.globalAlpha = 1;
    this.textAlign = "left"; this.textBaseline = "alphabetic"; this._font = ""; this._size = 10;
  }
  get font() { return this._font; }
  set font(f) { if (f === this._font) return; this._font = f; const m = f.match(/([\d.]+)px/); if (m) this._size = +m[1]; }
  save() { N.save(); this._st.push([this.fillStyle, this.strokeStyle, this.lineWidth, this.globalAlpha, this._font, this.textAlign, this.textBaseline]); }
  restore() { const s = this._st.pop(); if (!s) return; N.restore(); for (let i = 0; i < 7; i++) this[SAVED[i]] = s[i]; }
  setTransform(a, b, c, d, e, f) { N.setT(a, b, c, d, e, f); }
  getTransform() { return { a: N.scaleX() }; }
  translate(x, y) { N.mulT(1, 0, 0, 1, x, y); }
  scale(x, y) { N.mulT(x, 0, 0, y, 0, 0); }
  rotate(r) { const c = Math.cos(r), s = Math.sin(r); N.mulT(c, s, -s, c, 0, 0); }
  beginPath() { N.begin(); }
  moveTo(x, y) { N.move(x, y); }
  lineTo(x, y) { N.line(x, y); }
  arc(x, y, r, a, b, ccw) { N.arc(x, y, r, a, b, ccw ? 1 : 0); }
  arcTo(a, b, c, d, r) { N.arcTo(a, b, c, d, r); }
  closePath() { N.close(); }
  rect(x, y, w, h) { N.rect(x, y, w, h); }
  clip() { N.clip(); }
  _paint(s) { if (typeof s === "string") return color(s); N.grad(s.p[0], s.p[1], s.p[2], s.p[3], s.c[0], s.c[s.c.length - 1]); return 0; }
  fill() { N.fill(this._paint(this.fillStyle), this.globalAlpha); }
  stroke() { N.stroke(this._paint(this.strokeStyle), this.globalAlpha, this.lineWidth); }
  fillRect(x, y, w, h) { N.fillRect(x, y, w, h, this._paint(this.fillStyle), this.globalAlpha); }
  createLinearGradient(a, b, c, d) { return new Gradient([a, b, c, d]); }
  measureText(s) { return { width: N.measure(String(s), this._size) }; }
  fillText(s, x, y) { N.text(String(s), x, y, this._size, ALIGN[this.textAlign], BASE[this.textBaseline], 0, color(this.fillStyle), this.globalAlpha); }
  strokeText(s, x, y) { N.text(String(s), x, y, this._size, ALIGN[this.textAlign], BASE[this.textBaseline], this.lineWidth, color(this.strokeStyle), this.globalAlpha); }
  drawImage(img, a, b, c, d, e, f, g, h) {
    if (!img) return;
    if (e === undefined) {
      const w = img.naturalWidth || img.videoWidth || img.width, hh = img.naturalHeight || img.videoHeight || img.height;
      e = a; f = b; g = c ?? w; h = d ?? hh; a = 0; b = 0; c = w; d = hh;
    }
    if (img._vid) { N.video(img._vid, a, b, c, d, e, f, g, h); return; }
    let black = 0;
    if (img._copy) { // lienzo auxiliar: copia (silueta o escenario) de una imagen
      const s = img._copy, kx = s.naturalWidth / img.width, ky = s.naturalHeight / img.height;
      a *= kx; c *= kx; b *= ky; d *= ky; black = img._black ? 1 : 0; img = s;
    }
    N.image(img._id, a, b, c, d, e, f, g, h, this.globalAlpha, black);
  }
}
// Lienzos auxiliares: el juego solo los usa para copiar UNA imagen entera
// (achicada o pintada de negro), así que alcanza con recordar cuál.
class CopyCtx { constructor(c) { this.c = c; } drawImage(img) { this.c._copy = img; } fillRect() { if (this.globalCompositeOperation === "source-atop") this.c._black = true; } }

class El extends Target {
  constructor(tag) { super(); this.tagName = tag.toUpperCase(); this.style = {}; this.dataset = {}; this.classList = { add() {}, remove() {}, contains: () => true, toggle() {} }; this.value = ""; }
  setAttribute() {} focus() {} blur() {} click() {} select() {}
}
class MainCanvas extends El {
  constructor() { super("canvas"); this._w = 960; this._h = 540; this._ctx = new Ctx(this); }
  get width() { return this._w; } set width(v) { this._w = v; N.canvas(this._w, this._h); }
  get height() { return this._h; } set height(v) { this._h = v; N.canvas(this._w, this._h); }
  getContext() { return this._ctx; }
}
class CopyCanvas extends El { constructor() { super("canvas"); this.width = this.height = 0; this._c = new CopyCtx(this); } getContext() { return this._c; } }

// ---- música y sonido -------------------------------------------------
let musicOwner = null;
globalThis.Audio = class extends Target {
  constructor() { super(); this.paused = true; this.ended = false; this._loop = false; this._vol = 1; }
  set src(u) { this._path = decodeURI(u); this.paused = true; this.ended = false; this._ok = N.music(this._path); musicOwner = this; }
  get src() { return this._path; }
  set loop(v) { this._loop = !!v; this._sync(); } get loop() { return this._loop; }
  set volume(v) { this._vol = v; this._sync(); } get volume() { return this._vol; }
  _sync() { if (musicOwner === this) N.musicSet(this.paused ? 0 : 1, this._vol, this._loop ? 1 : 0); }
  play() { if (musicOwner !== this || !this._ok) return Promise.reject(new Error("sin música")); if (this.ended) { N.music(this._path); this.ended = false; } this.paused = false; this._sync(); return Promise.resolve(); }
  pause() { this.paused = true; this._sync(); }
};
globalThis.__mkMusicEnd = () => { const m = musicOwner; if (m) { m.ended = true; m.paused = true; m.dispatchEvent({ type: "ended" }); } };

const voices = new Map();
globalThis.__mkVoiceEnd = (id) => { const s = voices.get(id); voices.delete(id); if (s && s.onended) s.onended(); };
globalThis.AudioContext = class {
  constructor() { this.state = "running"; this.destination = {}; }
  createGain() { return { gain: { value: 1 }, connect(x) { return x; } }; }
  createBufferSource() {
    const s = { buffer: null, loop: false, onended: null, connect(g) { s._g = g; return g; },
      start() { s._v = s.buffer ? N.voice(s.buffer._id, s._g.gain.value, s.loop ? 1 : 0) : 0; if (s._v) voices.set(s._v, s); else if (s.onended) s.onended(); },
      stop() { if (s._v) { N.voiceStop(s._v); voices.delete(s._v); s._v = 0; if (s.onended) s.onended(); } } };
    return s;
  }
  decodeAudioData(ab, res, rej) { const id = N.loadSnd(ab.path); loading[1].set(id, (ok, dur) => (ok ? res({ _id: id, duration: dur }) : rej(new Error("audio")))); }
  suspend() { this.state = "suspended"; N.sfxPause(1); return Promise.resolve(); }
  resume() { this.state = "running"; N.sfxPause(0); return Promise.resolve(); }
};

// ---- video (convertido a MPEG-1 por retropie/preparar_medios.py) ------
const videos = new Set();
const introAudio = new Audio();
class Video extends El {
  constructor() { super("video"); this._vid = 0; this.paused = true; this.loop = false; this.volume = 1; this.videoWidth = this.videoHeight = 0; this.readyState = 0; }
  set src(u) {
    this._shut();
    if (!u) return;
    const base = decodeURI(u).replace(/\.\w+$/, "");
    this._path = base;
    // los escenarios son de 8 cuadros por segundo; MPEG-1 no tiene esa
    // velocidad: se guardan a 24 y se pasan a un tercio
    this._vid = N.vidOpen(base + ".mpg", /stages\//.test(base) ? 1 / 3 : 1, /stages\//.test(base) ? 1 : 0);
    this._hasAudio = N.exists(base + ".mp3") && !/stages\//.test(base);
    if (!this._vid) { setTimeout(() => this.dispatchEvent({ type: "error" }), 0); return; }
    this.videoWidth = N.vidGet(this._vid, 0); this.videoHeight = N.vidGet(this._vid, 1);
    videos.add(this);
  }
  get currentTime() { return this._vid ? N.vidGet(this._vid, 2) : 0; }
  _tick() {
    if (this.readyState < 2 && N.vidGet(this._vid, 4)) { this.readyState = 4; this.dispatchEvent({ type: "loadeddata" }); }
    if (!this._done && N.vidGet(this._vid, 3)) { this._done = true; this.paused = true; this.dispatchEvent({ type: "ended" }); }
  }
  play() {
    if (!this._vid) return Promise.reject(new Error("sin video"));
    this.paused = false; N.vidPlay(this._vid, 1);
    if (this._hasAudio) { if (musicOwner !== introAudio || introAudio._path !== this._path + ".mp3") introAudio.src = encodeURI(this._path + ".mp3"); introAudio.volume = this.volume; introAudio.play().catch(() => {}); }
    return Promise.resolve();
  }
  pause() { this.paused = true; if (this._vid) N.vidPlay(this._vid, 0); if (this._hasAudio && musicOwner === introAudio) introAudio.pause(); }
  removeAttribute(a) { if (a === "src") this._shut(); }
  load() {}
  _shut() { if (this._vid) { if (this._hasAudio && musicOwner === introAudio) introAudio.pause(); N.vidClose(this._vid); videos.delete(this); this._vid = 0; this.readyState = 0; this._done = false; } }
}

// ---- documento -------------------------------------------------------
const els = { game: new MainCanvas() };
globalThis.document = Object.assign(new Target(), {
  getElementById: (id) => (els[id] ??= new El("div")),
  createElement: (t) => (t === "canvas" ? new CopyCanvas() : t === "video" ? new Video() : new El(t)),
  documentElement: new El("html"), body: new El("body"), fonts: { load: async () => [] },
  fullscreenElement: null, fullscreenEnabled: false, hidden: false, execCommand: () => false,
});

// Mismo puente que la app de Android, pero de tipo "pi"
globalThis.MKAndroid = { flavor: () => "pi", exit: () => N.quit() };

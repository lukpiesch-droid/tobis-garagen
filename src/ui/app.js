// Garage Tobi – Web-App (läuft direkt auf den ESP32)
(function () {
  "use strict";

  // ------------------------------------------------------------ Speicher
  var store = (function () {
    var m = {}, ls = null;
    try { ls = window.localStorage; ls.setItem("tg.t", "1"); ls.removeItem("tg.t"); } catch (e) { ls = null; }
    return {
      get: function (k) { if (ls) try { return ls.getItem(k); } catch (e) {} return k in m ? m[k] : null; },
      set: function (k, v) { if (ls) try { ls.setItem(k, String(v)); return; } catch (e) {} m[k] = String(v); },
      del: function (k) { if (ls) try { ls.removeItem(k); } catch (e) {} delete m[k]; }
    };
  })();
  var api = new TGClient("", store);
  var S = { hello: null, st: null, conn: true, fail: 0, timer: 0, fast: 0, flash: {}, pending: {}, helloAt: 0, apPass: null };
  var prefs = { hold: true, vib: true };
  try { Object.assign(prefs, JSON.parse(store.get("tg.prefs") || "{}")); } catch (e) {}
  function savePrefs() { store.set("tg.prefs", JSON.stringify(prefs)); }

  // ------------------------------------------------------------ DOM
  var app = document.getElementById("app");
  function h(tag, a) {
    var e = document.createElement(tag);
    if (a) for (var k in a) {
      var v = a[k];
      if (v == null || v === false) continue;
      if (k === "class") e.className = v;
      else if (k === "html") e.innerHTML = v;
      else if (k === "style") e.style.cssText = v;
      else if (k.slice(0, 2) === "on") e.addEventListener(k.slice(2), v);
      else if (k === "value") e.value = v;
      else if (k === "checked") e.checked = !!v;
      else e.setAttribute(k, v === true ? "" : v);
    }
    for (var i = 2; i < arguments.length; i++) add(e, arguments[i]);
    return e;
  }
  function add(e, c) {
    if (c == null || c === false) return;
    if (Array.isArray(c)) { c.forEach(function (x) { add(e, x); }); return; }
    e.append(c.nodeType ? c : document.createTextNode(String(c)));
  }
  function fill(el) { el.replaceChildren(); for (var i = 1; i < arguments.length; i++) add(el, arguments[i]); return el; }
  function vib(p) { if (prefs.vib && navigator.vibrate) try { navigator.vibrate(p); } catch (e) {} }
  function nextFrame() { return new Promise(function (r) { requestAnimationFrame(function () { setTimeout(r, 30); }); }); }

  var IC = {
    house: '<svg class="house" viewBox="0 0 64 64" fill="none" stroke="currentColor" stroke-width="4.6" stroke-linejoin="round" stroke-linecap="round"><path d="M9 27.5 32 10l23 17.5V54a2 2 0 0 1-2 2H11a2 2 0 0 1-2-2z"/><path d="M19 56V35h26v21M19 42h26M19 49h26"/></svg>',
    gear: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round"><circle cx="12" cy="12" r="6.6"/><circle cx="12" cy="12" r="1.9" fill="currentColor" stroke="none"/><path d="M12 2.6v2.8M12 18.6v2.8M2.6 12h2.8M18.6 12h2.8"/></svg>',
    back: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.6" stroke-linecap="round" stroke-linejoin="round"><path d="M15 5l-7 7 7 7"/></svg>',
    chev: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"><path d="M9 5l7 7-7 7"/></svg>',
    clock: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="round"><circle cx="12" cy="12" r="8.5"/><path d="M12 7.5V12h4"/></svg>',
    timer: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round"><circle cx="12" cy="13.5" r="7.5"/><path d="M12 9.5v4l2.5 1.5M9.5 2.8h5M19 6.5l1.5-1.5"/></svg>',
    phones: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round" stroke-linejoin="round"><rect x="3.5" y="5.5" width="9" height="15" rx="2"/><path d="M15 3.5h3.5a2 2 0 0 1 2 2V16a2 2 0 0 1-2 2H16"/><path d="M7 17.5h2"/></svg>',
    spark: '<svg viewBox="0 0 24 24" fill="currentColor"><path d="M12 2.5c.6 4.6 2.9 6.9 9.5 9.5-6.6 2.6-8.9 4.9-9.5 9.5-.6-4.6-2.9-6.9-9.5-9.5 6.6-2.6 8.9-4.9 9.5-9.5z"/></svg>',
    key: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round" stroke-linejoin="round"><circle cx="8" cy="15" r="4.5"/><path d="M11.3 11.7 20 3M16.5 6.5l2.5 2.5M14.5 8.5 16 10"/></svg>',
    sliders: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round"><path d="M4 7h10M18 7h2M4 17h4M12 17h8"/><circle cx="16" cy="7" r="2.2"/><circle cx="10" cy="17" r="2.2"/></svg>',
    hand: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"><path d="M8 13V5.5a1.5 1.5 0 0 1 3 0V11m0-1V4a1.5 1.5 0 0 1 3 0v7m0-5.5a1.5 1.5 0 0 1 3 0V12m0-3.5a1.5 1.5 0 0 1 3 0V15a6.5 6.5 0 0 1-6.5 6.5h-1.3a6 6 0 0 1-4.6-2.2L4.6 15.6a1.6 1.6 0 0 1 2.5-2L8 14.5"/></svg>',
    wifi: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round"><path d="M2.5 9a14 14 0 0 1 19 0M5.5 12.5a9.5 9.5 0 0 1 13 0M8.6 16a5 5 0 0 1 6.8 0"/><circle cx="12" cy="19.3" r="1.3" fill="currentColor" stroke="none"/></svg>',
    ap: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round" stroke-linejoin="round"><path d="M12 13v8M8.5 21h7"/><path d="M8.2 9.2a5.4 5.4 0 0 1 7.6 0M5.3 6.3a9.5 9.5 0 0 1 13.4 0"/><circle cx="12" cy="12" r="1.4" fill="currentColor" stroke="none"/></svg>',
    radio: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round"><path d="M4.9 19.1a10 10 0 0 1 0-14.2M19.1 4.9a10 10 0 0 1 0 14.2M7.8 16.2a6 6 0 0 1 0-8.4M16.2 7.8a6 6 0 0 1 0 8.4"/><circle cx="12" cy="12" r="2" fill="currentColor" stroke="none"/></svg>',
    cloud: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round" stroke-linejoin="round"><path d="M7 18.5h10.5a4 4 0 0 0 .4-8 6 6 0 0 0-11.6 1.5A3.3 3.3 0 0 0 7 18.5z"/><path d="M12 10.5v6m-2.5-2.5L12 16.5l2.5-2.5"/></svg>',
    list: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round"><path d="M9 6.5h11M9 12h11M9 17.5h11"/><circle cx="4.5" cy="6.5" r="1.2" fill="currentColor"/><circle cx="4.5" cy="12" r="1.2" fill="currentColor"/><circle cx="4.5" cy="17.5" r="1.2" fill="currentColor"/></svg>',
    power: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="round"><path d="M12 3v8.5"/><path d="M6.6 6.6a7.5 7.5 0 1 0 10.8 0"/></svg>',
    info: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round"><circle cx="12" cy="12" r="8.8"/><path d="M12 11v5.5"/><circle cx="12" cy="7.8" r="1.3" fill="currentColor" stroke="none"/></svg>',
    user: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round"><circle cx="12" cy="8.5" r="4"/><path d="M4.5 20.5a7.5 7.5 0 0 1 15 0"/></svg>',
    share: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round" stroke-linejoin="round"><path d="M12 15V3.5M8 7.5l4-4 4 4"/><path d="M5 12v6.5a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V12"/></svg>',
    trash: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round" stroke-linejoin="round"><path d="M4 6.5h16M9.5 6.5V4.5h5v2M6.5 6.5l1 13.5h9l1-13.5"/></svg>',
    plus: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.6" stroke-linecap="round"><path d="M12 5v14M5 12h14"/></svg>',
    x: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.6" stroke-linecap="round"><path d="M6.5 6.5l11 11M17.5 6.5l-11 11"/></svg>',
    check: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.6" stroke-linecap="round" stroke-linejoin="round"><path d="M5 12.5l4.5 4.5L19 7.5"/></svg>',
    lock: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round"><rect x="5" y="10.5" width="14" height="10" rx="2.5"/><path d="M8.5 10.5V8a3.5 3.5 0 0 1 7 0v2.5"/></svg>',
    warn: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round" stroke-linejoin="round"><path d="M12 3.5 21.5 20h-19z"/><path d="M12 10v4.5"/><circle cx="12" cy="17.2" r="1.1" fill="currentColor" stroke="none"/></svg>',
    door: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linejoin="round"><path d="M3.5 10 12 3.8l8.5 6.2V20h-17z"/><path d="M7.5 20v-7h9v7M7.5 16.5h9"/></svg>',
    copy: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linejoin="round"><rect x="8.5" y="8.5" width="11" height="12" rx="2"/><path d="M15.5 8.5v-3a2 2 0 0 0-2-2h-7a2 2 0 0 0-2 2v9a2 2 0 0 0 2 2h2"/></svg>',
    qr: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2"><rect x="3.5" y="3.5" width="7" height="7" rx="1"/><rect x="13.5" y="3.5" width="7" height="7" rx="1"/><rect x="3.5" y="13.5" width="7" height="7" rx="1"/><path d="M14 14h2.5v2.5H14zM18 18h2.5v2.5H18zM14 19.5h1.5M19.5 14v1.5"/></svg>'
  };
  function ic(n) { return h("span", { html: IC[n], style: "display:contents" }); }

  var GATE_COLORS = ["c0", "c1", "c2", "c3"];
  var DAYS = ["Mo", "Di", "Mi", "Do", "Fr", "Sa", "So"];

  // ------------------------------------------------------------ Formate
  function pad(n) { return (n < 10 ? "0" : "") + n; }
  function fmtCount(s) { s = Math.max(0, s | 0); var hh = Math.floor(s / 3600), m = Math.floor(s % 3600 / 60), x = s % 60; return hh ? hh + ":" + pad(m) + ":" + pad(x) : m + ":" + pad(x); }
  function fmtDur(s) {
    if (s < 0) return "Standard";
    if (s === 0) return "Aus";
    if (s < 60) return s + " s";
    if (s < 3600) return (s % 60 ? (s / 60).toFixed(1).replace(".", ",") : s / 60) + " min";
    if (s < 86400 || s % 86400) return (s % 3600 ? (s / 3600).toFixed(1).replace(".", ",") : s / 3600) + " h";
    return s / 86400 + (s === 86400 ? " Tag" : " Tage");
  }
  function fmtDT(t) { var d = new Date(t * 1000); return pad(d.getDate()) + "." + pad(d.getMonth() + 1) + "." + d.getFullYear() + " " + pad(d.getHours()) + ":" + pad(d.getMinutes()); }
  function fmtDate(t) { var d = new Date(t * 1000); return pad(d.getDate()) + "." + pad(d.getMonth() + 1) + "." + d.getFullYear(); }
  function fmtTime(t) { var d = new Date(t * 1000); return pad(d.getHours()) + ":" + pad(d.getMinutes()); }
  function fmtAgo(s) {
    if (s < 0) return "noch nie";
    if (s < 45) return "gerade eben";
    if (s < 3600) return "vor " + Math.round(s / 60) + " min";
    if (s < 86400) return "vor " + Math.round(s / 3600) + " h";
    var d = Math.round(s / 86400);
    return "vor " + d + (d === 1 ? " Tag" : " Tagen");
  }
  function fmtCode(c) { return c.slice(0, 3) + " " + c.slice(3, 6) + " " + c.slice(6); }
  function minToStr(m) { if (m >= 1440) return "24:00"; return pad(Math.floor(m / 60)) + ":" + pad(m % 60); }
  function strToMin(s, isEnd) { var p = (s || "0:0").split(":"); var m = (+p[0]) * 60 + (+p[1] || 0); return isEnd && m === 0 ? 1440 : m; }
  function gateName(i) {
    var g = S.st && S.st.g.find(function (x) { return x.i === i; });
    if (g) return g.n;
    var hg = S.hello && S.hello.gates.find(function (x) { return x.i === i; });
    return hg ? hg.n : ["Haupttor", "Werkzeuggarage", "Magazin", "Garage Manuela"][i];
  }
  var ALL_GATES = [0, 1, 2, 3];
  var gateNames = ["Haupttor", "Werkzeuggarage", "Magazin", "Garage Manuela"];

  // ------------------------------------------------------------ Toast & Sheets
  var toastT = 0;
  function toast(msg, kind) {
    var old = document.querySelector(".toast");
    if (old) old.remove();
    var t = h("div", { class: "toast " + (kind || "") }, msg);
    document.body.append(t);
    clearTimeout(toastT);
    toastT = setTimeout(function () { t.remove(); }, kind === "bad" ? 4200 : 2600);
  }
  var sheetEl = null;
  function openSheet(content, onClose) {
    closeSheet();
    var sh = h("div", { class: "sheet", role: "dialog", "aria-modal": "true" }, h("div", { class: "grab" }), content);
    var bg = h("div", { class: "sheet-bg", onclick: function (e) { if (e.target === bg) closeSheet(); } }, sh);
    bg._onClose = onClose;
    document.body.append(bg);
    sheetEl = bg;
    var f = sh.querySelector("input:not([type=hidden])");
    if (f && !("ontouchstart" in window)) setTimeout(function () { f.focus(); }, 60);
    return sh;
  }
  function closeSheet() {
    if (sheetEl) { var c = sheetEl._onClose; sheetEl.remove(); sheetEl = null; if (c) c(); }
  }
  function confirmSheet(title, text, okLabel, danger) {
    return new Promise(function (res) {
      var done = false;
      function fin(v) { if (done) return; done = true; closeSheet(); res(v); }
      openSheet(h("div", null,
        h("h2", null, title), h("p", { class: "lead" }, text),
        h("div", { class: "actions" },
          h("button", { class: "btn " + (danger ? "dng" : "pri"), onclick: function () { fin(true); } }, okLabel || "OK"),
          h("button", { class: "btn", onclick: function () { fin(false); } }, "Abbrechen"))), function () { fin(false); });
    });
  }
  function field(label, input, hint) { return h("label", { class: "f" }, h("span", null, label), input, hint ? h("div", { class: "hint" }, hint) : null); }
  function toggle(title, sub, on, onChange, disabled) {
    var sw = h("i", { class: "sw" + (on ? " on" : "") });
    var el = h("div", { class: "tog" + (disabled ? " dis" : ""), role: "switch", "aria-checked": on ? "true" : "false", tabindex: "0" },
      h("div", { class: "tl" }, h("b", null, title), sub ? h("small", null, sub) : null), sw);
    el.value = !!on;
    function flip() { el.value = !el.value; sw.classList.toggle("on", el.value); el.setAttribute("aria-checked", el.value); if (onChange) onChange(el.value); }
    el.addEventListener("click", flip);
    el.addEventListener("keydown", function (e) { if (e.key === " " || e.key === "Enter") { e.preventDefault(); flip(); } });
    el.set = function (v) { el.value = !!v; sw.classList.toggle("on", el.value); };
    return el;
  }
  function chips(items, selected, multi, onChange) {
    var box = h("div", { class: "chips" });
    var sel = multi ? selected.slice() : selected;
    items.forEach(function (it) {
      var c = h("button", { class: "chip" + ((multi ? sel.indexOf(it.v) >= 0 : sel === it.v) ? " on" : ""), type: "button" }, it.t);
      c.addEventListener("click", function () {
        if (multi) {
          var i = sel.indexOf(it.v);
          if (i >= 0) sel.splice(i, 1); else sel.push(it.v);
          c.classList.toggle("on", i < 0);
        } else {
          sel = it.v;
          box.querySelectorAll(".chip").forEach(function (x) { x.classList.remove("on"); });
          c.classList.add("on");
        }
        box.value = sel;
        if (onChange) onChange(sel);
      });
      box.append(c);
    });
    box.value = sel;
    return box;
  }
  // Dauer-Auswahl: Zahl + Einheit (Minuten / Stunden / Tage), optional "ohne"
  var DUR_U = { min: [60, "Minuten"], h: [3600, "Stunden"], d: [86400, "Tage"] };
  function durPicker(defSecs, units, zeroLabel, maxSecs) {
    var unit = units[0];
    for (var i = units.length - 1; i >= 0; i--) if (defSecs > 0 && defSecs % DUR_U[units[i]][0] === 0) { unit = units[i]; break; }
    var off = defSecs === 0 && !!zeroLabel;
    var num = h("input", { class: "in", type: "number", inputmode: "numeric", min: "1", step: "1", value: String(defSecs > 0 ? defSecs / DUR_U[unit][0] : 1), style: "width:96px;flex:none;text-align:center" });
    var us = chips(units.map(function (u) { return { t: DUR_U[u][1], v: u }; }), unit, false, function (v) { unit = v; setOff(false); });
    var zero = zeroLabel ? chips([{ t: zeroLabel, v: 1 }], off ? [1] : [], true, function (v) { setOff(v.length > 0); }) : null;
    var box = h("div", null, h("div", { style: "display:flex;gap:10px;align-items:center;flex-wrap:wrap" }, num, us), zero ? h("div", { style: "margin-top:8px" }, zero) : null);
    function setOff(v) {
      off = v;
      num.style.opacity = us.style.opacity = v ? ".4" : "";
      if (zero) zero.querySelectorAll(".chip").forEach(function (c) { c.classList.toggle("on", v); });
    }
    num.addEventListener("input", function () { if (off) setOff(false); });
    setOff(off);
    Object.defineProperty(box, "value", { get: function () {
      if (off) return 0;
      var n = Math.max(1, Math.round(+num.value || 1)), sec = n * DUR_U[unit][0];
      return maxSecs ? Math.min(sec, maxSecs) : sec;
    } });
    return box;
  }
  function selectEl(opts, val) {
    var s = h("select", { class: "in" });
    opts.forEach(function (o) { var op = h("option", { value: String(o.v) }, o.t); if (String(o.v) === String(val)) op.selected = true; s.append(op); });
    return s;
  }
  async function busy(btn, fn) {
    if (btn.disabled) return;
    var old = Array.from(btn.childNodes);
    btn.disabled = true;
    btn.replaceChildren(h("span", { class: "spin" }));
    await nextFrame();
    try { return await fn(); } finally { btn.disabled = false; btn.replaceChildren.apply(btn, old); }
  }
  function header(title, sub, opts) {
    opts = opts || {};
    var hd = h("div", { class: "hdr" + (opts.page ? " page" : "") });
    if (opts.back) hd.append(h("button", { class: "rbtn l", "aria-label": "Zurück", onclick: function () { if (history.length > 1) history.back(); else go(""); }, html: IC.back }));
    hd.append(h("h1", null, title));
    if (sub) hd.append(h("div", { class: "sub" }, sub));
    if (opts.right) hd.append(opts.right);
    return hd;
  }

  // ------------------------------------------------------------ Router
  var routeTok = 0;
  function go(p) { location.hash = "#/" + p; }
  function route() {
    var p = (location.hash || "").replace(/^#\/?/, "").split("/");
    return { name: p[0] || "", arg: decodeURIComponent(p[1] || "") };
  }
  function alive(t) { return t === routeTok; }
  function render() {
    var r = route(), tok = ++routeTok;
    closeSheet();
    app.replaceChildren();
    if (!S.hello) { app.append(h("div", { class: "hdr" }, h("h1", null, "Garage"), h("div", { class: "sub" }, S.conn ? "Verbinde …" : "Keine Verbindung"))); return; }
    var fn = PAGES[r.name] || pageHome;
    if (S.hello.setup && !api.creds() && r.name !== "info") fn = pageSetup;
    var adminOnly = ["devices", "device", "autoclose", "codes", "pins", "gates", "wifi", "ap", "link", "time", "ota", "log", "system"];
    if (adminOnly.indexOf(r.name) >= 0 && !isAdmin()) fn = pageHome;
    fn(r.arg, tok);
    window.scrollTo(0, 0);
  }
  function isAdmin() { var c = api.creds(); return !!(c && ((S.st && S.st.me.role === 2) || (!S.st && c.role === 2))); }
  function connBar() { return S.conn ? null : h("div", { class: "conn" }, "Keine Verbindung zum ESP32 – versuche erneut …"); }

  // ------------------------------------------------------------ Abfrage
  async function poll() {
    clearTimeout(S.timer);
    if (document.hidden) return;
    var c = api.creds();
    if (!S.hello || Date.now() - S.helloAt > 30000 || !c) {
      var hh = await api.getHello();
      if (hh && hh.p) { var first = !S.hello; S.hello = hh; S.helloAt = Date.now(); setConn(true); if (hh.bss && window.TobiApp && TobiApp.setBss) { try { TobiApp.setBss(JSON.stringify(hh.bss)); } catch (e) {} } if (first) render(); }
      else setConn(false);
    }
    if (c && S.hello) {
      var r = await api.call("/api/state");
      if (r.ok) { S.st = r; setConn(true); onState(); autoSaveRemote(); }
      else if (r.err === "net" || r.status === 0) setConn(false);
      else if (r.err === "unknown" || r.err === "nocred") { S.st = null; toast("Dieses Gerät ist nicht mehr angemeldet. Bitte neu anmelden.", "bad"); render(); }
    }
    S.timer = setTimeout(poll, Date.now() < S.fast ? 350 : 1500);
  }
  function fastPoll() { S.fast = Date.now() + 4000; clearTimeout(S.timer); S.timer = setTimeout(poll, 250); }
  function setConn(on) {
    if (on) S.fail = 0; else S.fail++;
    var c = on || S.fail < (window.TG_REMOTE && !window.TG_REMOTE.none ? 3 : 2);
    if (c !== S.conn) {
      S.conn = c;
      var bar = document.querySelector(".conn");
      if (!c && !bar && app.firstChild) app.prepend(connBar());
      if (c && bar) bar.remove();
    }
  }
  document.addEventListener("visibilitychange", function () { if (!document.hidden) { S.helloAt = 0; poll(); } });

  function onState() {
    var st = S.st;
    // Ergebnisse von Befehlen über Funk
    if (st.cmd) {
      var g = st.cmd.g, p = S.pending[g];
      if (p && p.q === st.cmd.q && st.cmd.st >= 2) {
        var own = (st.g.find(function (x) { return x.i === g; }) || {}).own || 2;
        if (st.cmd.st === 2) { flash(g, "Ausgelöst ✓", "good", 1800); vib(30); }
        else if (st.cmd.st === 3) flash(g, "Tor ist beschäftigt – nochmal", "warn", 2500);
        else if (st.cmd.st === 5) flash(g, "Keine Antwort von Nr. " + own, "bad", 3000);
        else if (st.cmd.st === 6) flash(g, "Tor ist schon offen", "warn", 2500);
        else flash(g, "Fehler bei Nr. " + own, "bad", 3000);
        delete S.pending[g];
      }
    }
    if (route().name === "" && homeRefs) updateHome();
    if (route().name === "settings" && S.setNoSt && !document.querySelector(".sheet-bg")) render();
  }

  // ------------------------------------------------------------ Startseite
  var homeRefs = null;
  function flash(g, txt, kind, ms) { S.flash[g] = { txt: txt, kind: kind, until: Date.now() + ms }; if (homeRefs) updateHome(); setTimeout(function () { if (homeRefs) updateHome(); }, ms + 50); }

  function pageHome() {
    homeRefs = { cards: {}, tok: routeTok };
    var c = api.creds(), st = S.st;
    var title = h("h1"), sub = h("div", { class: "sub" });
    var hd = h("div", { class: "hdr" }, title, sub,
      h("button", { class: "rbtn r", "aria-label": "Einstellungen", onclick: function () { go("settings"); }, html: IC.gear }));
    homeRefs.title = title; homeRefs.sub = sub;
    var via = h("div", { class: "via" });
    homeRefs.via = via;
    var banners = h("div");
    homeRefs.banners = banners;
    var grid = h("div", { class: "gates" });
    homeRefs.grid = grid;
    var status = h("div", { class: "status", onclick: function () { if (isAdmin()) go("link"); } });
    homeRefs.status = status;
    var actions = h("div", { class: "actions" });
    homeRefs.actions = actions;
    var hints = h("div", { class: "hints" });
    homeRefs.hints = hints;
    app.append(connBar() || "", hd, via, banners, grid, status, actions, hints);
    homeRefs.layoutKey = "";
    updateHome();
    if (!c) actions.append(
      h("button", { class: "btn pri", onclick: sheetLogin }, ic("user"), "Anmelden"),
      h("button", { class: "btn", onclick: sheetCode }, ic("spark"), "Besucher-Code eingeben"));
  }

  function visibleGates() {
    if (S.st) return S.st.g;
    return (S.hello.gates || []).map(function (g) { return { i: g.i, n: g.n, on: false, ok: false, why: "", s: "", sen: -1, ac: -1, own: g.i === 0 ? 1 : 2, nolog: true }; });
  }

  function buildGates() {
    var gs = visibleGates(), grid = homeRefs.grid;
    grid.replaceChildren();
    homeRefs.cards = {};
    // gerade Anzahl (z. B. alle 4 Tore): gleich große Kacheln im Raster; sonst Haupttor groß
    var even = gs.length > 1 && gs.length % 2 === 0;
    var bigIdx = even ? -1 : gs.findIndex(function (g) { return g.i === 0; });
    if (bigIdx < 0 && gs.length === 1) bigIdx = 0;
    grid.classList.toggle("even", even);
    var small = gs.filter(function (_, k) { return k !== bigIdx; });
    gs.forEach(function (g, k) {
      var cls = "gate " + GATE_COLORS[g.i];
      if (k === bigIdx) cls += " big";
      else if (!even && small.length % 2 === 1 && small[small.length - 1] === g) cls += " wide";
      var ring = '<svg class="ring" viewBox="0 0 118 118"><circle cx="59" cy="59" r="54"/></svg>';
      var el = h("div", { class: cls, tabindex: "0", role: "button", "aria-label": g.n },
        h("div", { class: "ic", html: ring + IC.house }),
        h("div", { class: "txt" }, h("div", { class: "nm" }, g.n), h("div", { class: "st" }), h("div", { class: "pillbox" })));
      el.style.setProperty("--hold", prefs.hold ? ".55s" : "0s");
      bindHold(el, g.i);
      grid.append(el);
      homeRefs.cards[g.i] = el;
    });
    requestAnimationFrame(fitNames);
  }
  function fitNames() {
    document.querySelectorAll(".gate .nm").forEach(function (n) {
      if (!n.dataset.t) n.dataset.t = n.textContent;
      var t = n.dataset.t;
      n.textContent = t;
      n.classList.remove("wrap");
      n.style.fontSize = "";
      var fs = parseFloat(getComputedStyle(n).fontSize);
      if (n.scrollWidth > n.clientWidth + 1) {
        // Zusammengesetzte Wörter lieber trennen als winzig schreiben
        var m = /^(.{3,}?)(garage|tor|halle|haus|lager|keller|schuppen|hütte|stall|werkstatt)$/i.exec(t);
        if (m || t.indexOf(" ") > 0) { n.textContent = m ? m[1] + "\u00ad" + m[2] : t; n.classList.add("wrap"); }
      }
      while (n.scrollWidth > n.clientWidth + 1 && fs > 12) { fs -= 0.5; n.style.fontSize = fs + "px"; }
    });
  }
  window.addEventListener("resize", function () { if (homeRefs) fitNames(); });

  function bindHold(el, gi) {
    var t = null, down = false;
    function can() { var g = curGate(gi); return g && g.ok && !g.busy && !S.pending[gi]; }
    function start(e) {
      if (e.button > 0 || !can()) return;
      down = true;
      if (!prefs.hold) return;
      el.classList.add("pressing");
      vib(8);
      t = setTimeout(function () { t = null; if (down) fire(); }, 550);
    }
    function stop() { down = false; el.classList.remove("pressing"); if (t) { clearTimeout(t); t = null; } }
    function fire() {
      down = false;
      el.classList.remove("pressing");
      el.classList.add("fired");
      setTimeout(function () { el.classList.remove("fired"); }, 900);
      vib(35);
      trigger(gi);
    }
    el.addEventListener("pointerdown", start);
    el.addEventListener("pointerup", function () { var wasDown = down; stop(); if (!prefs.hold && wasDown && can()) fire(); });
    el.addEventListener("pointerleave", stop);
    el.addEventListener("pointercancel", stop);
    el.addEventListener("contextmenu", function (e) { e.preventDefault(); });
    el.addEventListener("keydown", function (e) { if ((e.key === "Enter" || e.key === " ") && can()) { e.preventDefault(); fire(); } });
    el.addEventListener("click", function () {
      var g = curGate(gi);
      if (!api.creds()) sheetLogin();
      else if (g && !g.ok && g.why) toast(g.why, "bad");
    });
  }
  function curGate(i) { return S.st ? S.st.g.find(function (x) { return x.i === i; }) : null; }

  async function trigger(gi) {
    var r = await api.call("/api/gate", { g: gi });
    if (r.ok) {
      if (r.st === "wait") { S.pending[gi] = { q: r.q, t: Date.now() }; flash(gi, "Sende an Nr. " + ((curGate(gi) || {}).own || 2) + " …", "warn", 3500); }
      else flash(gi, "Ausgelöst ✓", "good", 1800);
      fastPoll();
    } else {
      flash(gi, r.msg || "Fehler", "bad", 2800);
      vib([60, 40, 60]);
    }
  }

  function gateStatus(g) {
    var f = S.flash[g.i];
    if (f && f.until > Date.now()) return { t: f.txt, k: f.kind };
    if (g.nolog) return { t: "Nicht verfügbar", k: "" };
    if (!g.on) return { t: "Nicht erreichbar", k: "bad" };
    if (!g.ok) return { t: g.why || "Nicht verfügbar", k: "warn" };
    if (g.busy) return { t: "Bitte warten …", k: "" };
    var map = { zu: "Geschlossen", oeffnet: "Öffnet …", offen: "Offen", schliesst: "Schließt …", gestoppt: "Angehalten", unbekannt: "Bereit" };
    var t = map[g.s] || "Bereit";
    if (g.sen === 1 && g.s !== "oeffnet") t = "Geschlossen";
    if (g.sen === 0 && g.s === "zu") t = "Offen";
    return { t: t, k: g.s === "offen" || g.sen === 0 ? "warn" : "" };
  }

  function updateHome() {
    if (!homeRefs || homeRefs.tok !== routeTok) return;
    var c = api.creds(), st = S.st;
    var role = st ? (st.me.role === 2 ? "Admin" : "Gast") : (c ? (c.role === 2 ? "Admin" : "Gast") : "Gast");
    var nm = st ? st.name : S.hello.name;
    homeRefs.title.textContent = nm + " · " + role;
    homeRefs.title.classList.toggle("long", homeRefs.title.textContent.length > 15);
    homeRefs.sub.textContent = c ? (st ? st.me.name : c.name) : "Nicht angemeldet";
    var key = visibleGates().map(function (g) { return g.i + ":" + g.n; }).join(",") + "|" + !!st;
    if (key !== homeRefs.layoutKey) { homeRefs.layoutKey = key; buildGates(); }
    visibleGates().forEach(function (g) {
      var el = homeRefs.cards[g.i];
      if (!el) return;
      var s = gateStatus(g);
      el.classList.toggle("ok", !!g.ok && !g.nolog);
      el.classList.toggle("off", !g.ok);
      var stEl = el.querySelector(".st");
      stEl.textContent = s.t;
      stEl.className = "st " + (s.k || "");
      var pb = el.querySelector(".pillbox");
      pb.replaceChildren();
      if (g.ac >= 0 && g.on) {
        pb.append(h("div", { class: "pill" }, "Auto-Zu " + fmtCount(g.ac),
          h("button", { "aria-label": "Auto-Zu abbrechen", html: IC.x, onclick: function (e) { e.stopPropagation(); cancelAc(g.i); }, onpointerdown: function (e) { e.stopPropagation(); } })));
      }
      var sen = el.querySelector(".sen");
      if (g.sen >= 0 && g.on) {
        if (!sen) { sen = h("div", { class: "sen" }); el.append(sen); }
        sen.className = "sen " + (g.sen === 1 ? "zu" : "auf");
        sen.textContent = g.sen === 1 ? "ZU ✓" : "OFFEN";
      } else if (sen) sen.remove();
    });
    updateStatus();
    updateBanners();
  }

  async function cancelAc(gi) {
    var r = await api.call("/api/gate", { g: gi, a: "cancel" });
    if (r.ok) { toast("Auto-Zu abgebrochen"); fastPoll(); } else toast(r.msg || "Fehler", "bad");
  }

  function updateStatus() {
    var st = S.st, el = homeRefs.status;
    var nodes = st ? st.nodes : [{ n: 1, on: S.hello.node === 1 || S.hello.peer, me: S.hello.node === 1 }, { n: 2, on: S.hello.node === 2 || S.hello.peer, me: S.hello.node === 2 }];
    var online = 0;
    el.replaceChildren();
    nodes.forEach(function (n, i) {
      if (n.on && S.conn) online++;
      var line = !S.conn || !n.on ? "–" : !st ? "online" : n.sta && n.rssi ? n.rssi + " dBm" : n.me ? "verbunden" : (n.rssi ? n.rssi + " dBm" : "online");
      if (st && !n.me && !n.paired) line = "nicht gekoppelt";
      if (n.me && S.conn) line = "hier";
      el.append(h("div", { class: "nd tap" + (n.me && S.conn ? " me" : ""), onclick: function () { sheetEspSwitch(n.n); } }, h("b", null, h("i", { class: n.on && S.conn ? "on" : "" }), n.n === 1 ? "Haupttor" : "3 Tore"), h("span", null, line)));
      el.append(h("div", { class: "sep" }));
    });
    el.append(h("div", { class: "cnt" }, h("b", { class: online === 2 ? "g" : online === 1 ? "a" : "" }, String(online)), h("span", null, "online")));    var my = (S.st && S.st.node) || (S.hello && S.hello.node);
    if (homeRefs.via) {
      homeRefs.via.replaceChildren();
      if (window.TG_REMOTE && S.conn) homeRefs.via.append(h("i", { html: IC.cloud }), h("span", null, "Fernzugriff ", h("b", null, "übers Internet")));
      else if (my && S.conn) homeRefs.via.append(h("i", { html: IC.wifi }), h("span", null, "Verbunden mit ", h("b", null, my === 1 ? "ESP Haupttor" : "ESP 3 Tore"), my === 1 ? "" : " (Werkzeug · Magazin · Manuela)"));
      homeRefs.via.className = "via" + (my === 1 ? " n1" : my === 2 ? " n2" : "");
    }
  }

  // Unten auf der Startseite: auf Haupttor / 3 Tore tippen = Handy mit diesem ESP32 verbinden (nur App)
  function sheetEspSwitch(want) {
    var my = (S.st && S.st.node) || (S.hello && S.hello.node);
    var inApp = !!(window.TobiApp && TobiApp.connectTo);
    var name = function (n) { return n === 1 ? "ESP Haupttor" : "ESP 3 Tore"; };
    var box = h("div", null, h("h2", null, "Verbunden mit"), h("p", null, window.TG_REMOTE ? "Fernzugriff übers Internet" : my ? name(my) : "–"));
    if (window.TG_REMOTE) {
      box.append(h("p", { class: "hint" }, "Über den Fernzugriff läuft alles über ESP Haupttor ins Internet – hier gibt es nichts umzuschalten."));
    } else if (!inApp) {
      box.append(h("p", { class: "hint" }, "Umschalten geht nur in der Android-App „Garage Tobi“. Im Browser entscheidet das Handy selbst, mit welchem ESP32 es verbunden ist."));
    } else {
      var pin = TobiApp.pinned ? String(TobiApp.pinned()) : "0";
      function go(v) {
        closeSheet();
        toast(v === "0" ? "Verbinde automatisch mit dem stärkeren ESP32 …" : "Verbinde mit " + name(+v) + " …");
        try { TobiApp.connectTo(v); } catch (e) {}
      }
      [1, 2].forEach(function (n) {
        var cur = my === n;
        box.append(h("button", { class: "btn" + (n === want && !cur ? " pri" : ""), disabled: cur && pin === String(n) ? true : null, onclick: function () { go(String(n)); } },
          ic("wifi"), (cur ? "✓ " : "") + name(n) + (n === 1 ? "" : " (Werkzeug · Magazin · Manuela)")));
      });
      box.append(h("button", { class: "btn", onclick: function () { go("0"); } }, "Automatisch (stärkeres Signal)" + (pin === "0" ? " ✓" : "")));
      box.append(h("p", { class: "hint" }, "Eine feste Wahl bleibt, bis du wieder „Automatisch“ wählst. Das Handy bleibt dabei mit 5G im Internet."));
    }
    box.append(h("button", { class: "btn", onclick: closeSheet }, "Schließen"));
    openSheet(box);
  }

  function banner(kind, icon, title, sub, onclick) {
    return h("div", { class: "banner " + kind, onclick: onclick }, h("div", { class: "bi", html: IC[icon] }), h("div", null, title, sub ? h("small", null, sub) : null));
  }
  function updateBanners() {
    var st = S.st, b = homeRefs.banners, out = [], low = [];
    if (S.hello.maint && !st) out.push(banner("warn", "key", "Wartungsmodus aktiv", "Admin-PIN kann jetzt neu gesetzt werden", sheetResetAdmin));
    if (st) {
      if (st.me.st === "pending") out.push(banner("warn", "clock", "Wartet auf Freigabe", "Der Admin muss dieses Gerät erst freigeben."));
      if (st.me.st === "blocked") out.push(banner("bad", "lock", "Dieses Gerät ist gesperrt", "Bitte den Admin fragen."));
      if (st.me.st === "expired") out.push(banner("bad", "clock", "Zugang abgelaufen", "Bitte den Admin um Verlängerung fragen."));
      var a = st.adm;
      if (a) {
        if (a.pend) out.push(banner("warn", "phones", a.pend === 1 ? "1 neues Gerät wartet auf Freigabe" : a.pend + " neue Geräte warten auf Freigabe", "Tippen zum Freigeben", function () { go("devices"); }));
        if (!a.paired) out.push(banner("warn", "radio", "ESP32 Nr. " + (st.node === 1 ? 2 : 1) + " noch nicht gekoppelt", "Tippen zum Koppeln", function () { go("link"); }));
        if (!st.t) out.push(banner("warn", "clock", "Uhr nicht gestellt", "Tippen: Uhrzeit vom Handy übernehmen", setClock));
        if (a.upd) out.push(banner("good", "cloud", "Update " + a.upd + " verfügbar", "Tippen zum Installieren", function () { go("ota"); }));
        if (a.maint) out.push(banner("warn", "key", "Wartungsmodus aktiv", "Kopplung und PIN-Reset sind 10 min freigegeben"));
        if (!a.sta) low.push(banner("", "wifi", "Heimnetz einrichten", "Damit beide ESP32 im Router-WLAN sind", function () { go("wifi"); }));
      }
    }
    var standalone = window.matchMedia && matchMedia("(display-mode: standalone)").matches || navigator.standalone;
    if (!standalone && api.creds() && !store.get("tg.hideA2hs")) {
      var ios = /iPhone|iPad|iPod/.test(navigator.userAgent);
      low.push(banner("", "plus", "Als App auf den Home-Bildschirm", (ios ? "Safari: Teilen → „Zum Home-Bildschirm“" : "Chrome: ⋮ → „Zum Startbildschirm hinzufügen“") + " · tippen zum Ausblenden", function () { store.set("tg.hideA2hs", "1"); updateBanners(); }));
    }
    var key = out.map(function (x) { return x.textContent; }).join("|");
    if (key !== b._key) { b._key = key; fill(b, out); }
    var lk = low.map(function (x) { return x.textContent; }).join("|"), hb = homeRefs.hints;
    if (lk !== hb._key) { hb._key = lk; fill(hb, low); }
  }

  async function setClock() {
    var r = await api.call("/api/adm/time", { t: Math.floor(Date.now() / 1000) });
    if (r.ok) { toast("Uhr gestellt", "good"); fastPoll(); } else toast(r.msg || "Fehler", "bad");
  }

  // ------------------------------------------------------------ Anmeldung, Codes, Wartung
  function sheetLogin() {
    var name = h("input", { class: "in", placeholder: "z. B. Lukas iPhone", autocomplete: "nickname", maxlength: "23", value: store.get("tg.lastname") || "" });
    var pin = h("input", { class: "in pin", type: "password", inputmode: "numeric", pattern: "[0-9]*", autocomplete: "current-password", maxlength: "12", placeholder: "••••" });
    var err = h("div", { class: "err" });
    var btn = h("button", { class: "btn pri" }, "Anmelden");
    async function submit() {
      err.textContent = "";
      var n = name.value.trim(), p = pin.value.trim();
      if (!n) { err.textContent = "Bitte einen Namen für dieses Gerät eingeben."; return; }
      if (!/^\d{4,12}$/.test(p)) { err.textContent = "Die PIN hat 4 bis 12 Ziffern."; return; }
      await busy(btn, async function () {
        var r = await api.login(n, p);
        if (r.ok) {
          store.set("tg.lastname", n);
          closeSheet();
          toast(r.role === 2 ? "Angemeldet als Admin" : r.pending ? "Angemeldet – wartet auf Freigabe" : "Angemeldet als Gast", "good");
          S.st = null; await poll(); render();
        } else { err.textContent = r.msg || "Anmeldung fehlgeschlagen"; pin.value = ""; vib([60, 40, 60]); }
      });
    }
    btn.addEventListener("click", submit);
    pin.addEventListener("keydown", function (e) { if (e.key === "Enter") submit(); });
    openSheet(h("div", null, h("h2", null, "Anmelden"),
      h("p", { class: "lead" }, "Gib diesem Gerät einen Namen und tippe die Admin- oder Gast-PIN ein. Die PIN wird nie im Klartext übertragen."),
      field("Name des Geräts", name), field("PIN", pin), err, btn,
      h("button", { class: "btn mt", onclick: sheetCode }, ic("spark"), "Ich habe einen Besucher-Code"),
      S.hello && S.hello.maint ? h("button", { class: "btn mt", onclick: sheetResetAdmin }, ic("key"), "Admin-PIN neu setzen (Wartung)") : null));
  }

  function codeInput() {
    var inp = h("input", { class: "in code", inputmode: "numeric", pattern: "[0-9 ]*", autocomplete: "one-time-code", maxlength: "12", placeholder: "000 000 0000", style: "text-align:center" });
    inp.addEventListener("input", function () {
      var d = inp.value.replace(/\D/g, "").slice(0, 10);
      inp.value = d.length > 6 ? d.slice(0, 3) + " " + d.slice(3, 6) + " " + d.slice(6) : d.length > 3 ? d.slice(0, 3) + " " + d.slice(3) : d;
    });
    return inp;
  }
  function sheetCode() {
    var inp = codeInput(), err = h("div", { class: "err" }), btn = h("button", { class: "btn grn" }, "Code einlösen");
    async function submit() {
      err.textContent = "";
      var code = inp.value.replace(/\D/g, "");
      if (code.length !== 10) { err.textContent = "Der Code hat 10 Ziffern."; return; }
      await busy(btn, async function () {
        var r = await api.useCode(code);
        if (r.ok && r.guest) return sheetGuestName(code);
        if (r.ok) {
          vib(40);
          openSheet(h("div", { class: "center" }, h("div", { class: "wiz" }, h("div", { class: "big-ic", html: IC.house })),
            h("h2", null, r.n + " öffnet"),
            h("p", { class: "lead" }, r.ac ? "Das Tor schließt automatisch nach " + fmtDur(r.ac) + ". Der Code ist jetzt verbraucht." : "Der Code ist jetzt verbraucht."),
            h("button", { class: "btn pri", onclick: closeSheet }, "Fertig")));
        } else { err.textContent = r.msg || "Code ungültig"; vib([60, 40, 60]); }
      });
    }
    btn.addEventListener("click", submit);
    inp.addEventListener("keydown", function (e) { if (e.key === "Enter") submit(); });
    openSheet(h("div", null, h("h2", null, "Besucher-Code"),
      h("p", { class: "lead" }, "Gib den 10-stelligen Code ein, den du bekommen hast. Jeder Code funktioniert nur einmal."),
      field("Code", inp), err, btn));
  }
  function sheetGuestName(code) {
    var name = h("input", { class: "in", placeholder: "Dein Name", maxlength: "23", autocomplete: "name" });
    var err = h("div", { class: "err" }), btn = h("button", { class: "btn pri" }, "Zugang anlegen");
    btn.addEventListener("click", function () {
      var n = name.value.trim();
      if (!n) { err.textContent = "Bitte deinen Namen eingeben."; return; }
      busy(btn, async function () {
        var r = await api.login(n, null, code);
        if (r.ok) { closeSheet(); toast("Gast-Zugang angelegt", "good"); S.st = null; await poll(); render(); }
        else err.textContent = r.msg || "Fehler";
      });
    });
    openSheet(h("div", null, h("h2", null, "Gast-Zugang"),
      h("p", { class: "lead" }, "Mit diesem Code bekommst du einen eigenen Zugang auf diesem Handy. Wie sollst du heißen?"),
      field("Name", name), err, btn));
  }
  function sheetResetAdmin() {
    var p1 = h("input", { class: "in pin", type: "password", inputmode: "numeric", maxlength: "12" });
    var p2 = h("input", { class: "in pin", type: "password", inputmode: "numeric", maxlength: "12" });
    var err = h("div", { class: "err" }), btn = h("button", { class: "btn pri" }, "Admin-PIN setzen");
    btn.addEventListener("click", function () {
      if (!/^\d{6,12}$/.test(p1.value)) { err.textContent = "Admin-PIN: 6 bis 12 Ziffern"; return; }
      if (p1.value !== p2.value) { err.textContent = "Die PINs stimmen nicht überein."; return; }
      busy(btn, async function () {
        var r = await api.resetAdmin(p1.value);
        if (r.ok) { closeSheet(); toast("Neue Admin-PIN gesetzt – jetzt anmelden", "good"); S.helloAt = 0; poll(); }
        else err.textContent = r.msg || "Fehler";
      });
    });
    openSheet(h("div", null, h("h2", null, "Admin-PIN neu setzen"),
      h("p", { class: "lead" }, "Geht nur im Wartungsmodus (BOOT-Taste am ESP32 3 Sekunden gedrückt). Geräte und Einstellungen bleiben erhalten."),
      field("Neue Admin-PIN", p1), field("Wiederholen", p2), err, btn));
  }

  // ------------------------------------------------------------ Ersteinrichtung
  function pageSetup() {
    var d = { step: 0, name: store.get("tg.lastname") || "", ap: "", sys: "Garage" };
    function draw() {
      app.replaceChildren(connBar() || "");
      var w = h("div", { class: "wiz" });
      var steps = h("div", { class: "steps" });
      for (var i = 0; i < 4; i++) steps.append(h("i", { class: i <= d.step ? "on" : "" }));
      var err = h("div", { class: "err" });
      if (d.step === 0) {
        w.append(h("div", { class: "big-ic", html: IC.house }), h("h2", null, "Willkommen"),
          h("p", null, "Ersteinrichtung von ESP32 Nr. " + S.hello.node + " (" + (S.hello.node === 1 ? "Haupttor" : "Nebentore") + "). Richte nur einen ESP32 ein – der andere übernimmt alles beim Koppeln."),
          h("button", { class: "btn pri", onclick: function () { d.step = 1; draw(); } }, "Los geht's"));
      } else if (d.step === 1) {
        var nm = h("input", { class: "in", value: d.name, maxlength: "23", placeholder: "z. B. Lukas iPhone" });
        var p1 = h("input", { class: "in pin", type: "password", inputmode: "numeric", maxlength: "12", placeholder: "••••••" });
        var p2 = h("input", { class: "in pin", type: "password", inputmode: "numeric", maxlength: "12", placeholder: "••••••" });
        if (d.a) { p1.value = d.a; p2.value = d.a; }
        w.append(steps, h("h2", null, "Dein Admin-Zugang"), h("p", null, "Mit der Admin-PIN darfst du alles einstellen. Mindestens 6 Ziffern."),
          h("div", { style: "text-align:left" }, field("Name dieses Handys", nm), field("Admin-PIN", p1), field("Admin-PIN wiederholen", p2)), err,
          h("button", { class: "btn pri", onclick: function () {
            if (!nm.value.trim()) { err.textContent = "Bitte einen Namen eingeben."; return; }
            if (!/^\d{6,12}$/.test(p1.value)) { err.textContent = "Die Admin-PIN braucht 6 bis 12 Ziffern."; return; }
            if (p1.value !== p2.value) { err.textContent = "Die PINs stimmen nicht überein."; return; }
            d.name = nm.value.trim(); d.a = p1.value; d.step = 2; draw();
          } }, "Weiter"));
      } else if (d.step === 2) {
        var g1 = h("input", { class: "in pin", type: "password", inputmode: "numeric", maxlength: "12", placeholder: "••••" });
        var g2 = h("input", { class: "in pin", type: "password", inputmode: "numeric", maxlength: "12", placeholder: "••••" });
        if (d.g) { g1.value = d.g; g2.value = d.g; }
        w.append(steps, h("h2", null, "Gast-PIN"), h("p", null, "Mit der Gast-PIN melden sich Familie und Freunde an. Was sie dürfen, stellst du danach pro Handy ein."),
          h("div", { style: "text-align:left" }, field("Gast-PIN (4–12 Ziffern)", g1), field("Gast-PIN wiederholen", g2)), err,
          h("div", { class: "row" }, h("button", { class: "btn", onclick: function () { d.step = 1; draw(); } }, "Zurück"),
            h("button", { class: "btn pri", onclick: function () {
              if (!/^\d{4,12}$/.test(g1.value)) { err.textContent = "Die Gast-PIN braucht 4 bis 12 Ziffern."; return; }
              if (g1.value !== g2.value) { err.textContent = "Die PINs stimmen nicht überein."; return; }
              if (g1.value === d.a) { err.textContent = "Gast- und Admin-PIN müssen verschieden sein."; return; }
              d.g = g1.value; d.step = 3; draw();
            } }, "Weiter")));
      } else if (d.step === 3) {
        var ap = h("input", { class: "in", value: d.ap, maxlength: "63", autocapitalize: "off", autocomplete: "off", spellcheck: "false", placeholder: "mind. 8 Zeichen" });
        var gen = h("button", { class: "btn sm", type: "button", onclick: function () { ap.value = randomPass(); } }, "Vorschlag");
        var btn = h("button", { class: "btn grn" }, "Einrichtung abschließen");
        w.append(steps, h("h2", null, "WLAN „Tobias“"), h("p", null, "Der ESP32 hat ein eigenes WLAN als Notweg – falls das Heimnetz einmal ausfällt. Lege das Passwort fest. Du kannst auch das bisherige Passwort nehmen."),
          h("div", { style: "text-align:left" }, field("WLAN-Passwort für „Tobias“", h("div", { class: "row" }, ap, gen))), err,
          h("div", { class: "row" }, h("button", { class: "btn", onclick: function () { d.ap = ap.value; d.step = 2; draw(); } }, "Zurück"), btn));
        btn.addEventListener("click", function () {
          var v = ap.value;
          if (v.length < 8 || v.length > 63 || /[^\x20-\x7e]/.test(v)) { err.textContent = "8 bis 63 Zeichen, keine Umlaute."; return; }
          d.ap = v;
          busy(btn, async function () {
            var r = await api.setup(d.name, d.a, d.g, d.ap, d.sys);
            if (r.ok) {
              store.set("tg.lastname", d.name);
              S.helloAt = 0; S.st = null;
              toast("Fertig eingerichtet!", "good");
              await poll();
              go("");
              render();
              if (S.hello.ap) toast("Das WLAN „Tobias“ startet gleich mit dem neuen Passwort neu.", "good");
            } else err.textContent = r.msg || "Fehler bei der Einrichtung";
          });
        });
      }
      app.append(w);
    }
    draw();
  }
  function randomPass() {
    var a = "abcdefghjkmnpqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789", b = TGC.rand(14), s = "";
    for (var i = 0; i < 14; i++) s += a[b[i] % a.length];
    return s.slice(0, 4) + "-" + s.slice(4, 9) + "-" + s.slice(9);
  }

  // ------------------------------------------------------------ Einstellungen
  function item(icon, tone, title, sub, onclick, badge) {
    return h("div", { class: "item", tabindex: "0", role: "button", onclick: onclick, onkeydown: function (e) { if (e.key === "Enter") onclick(); } },
      h("div", { class: "ti " + (tone || ""), html: icon === "dot" ? '<i class="dot"></i>' : IC[icon] }),
      h("div", { class: "tx" }, h("b", null, title, badge ? h("span", { class: "badge" }, badge) : null), sub ? h("span", null, sub) : null),
      h("div", { class: "ch", html: IC.chev }));
  }
  function pageSettings() {
    var c = api.creds(), st = S.st;
    app.append(connBar() || "", header("Einstellungen", null, { back: true, right: h("button", { class: "rbtn r plain", "aria-hidden": "true", tabindex: "-1", html: IC.gear }) }));
    if (!c) {
      app.append(h("div", { class: "sec" }, "Zugang"),
        item("user", "", "Anmelden", "Mit Admin- oder Gast-PIN", sheetLogin),
        item("spark", "g", "Besucher-Code", "Einmal-Code für ein Tor oder einen Gast-Zugang", sheetCode),
        S.hello.maint ? item("key", "a", "Admin-PIN neu setzen", "Wartungsmodus ist aktiv", sheetResetAdmin) : "",
        h("div", { class: "sec" }, "System"), appItem(), item("info", "", "Info", "Version und Netzwerk", function () { go("info"); }));
      return;
    }
    var admin = isAdmin(), a = st && st.adm, me = st ? st.me : { name: c.name, role: c.role };
    S.setNoSt = !st;
    app.append(h("div", { class: "sec" }, "Benutzer"),
      item("dot", "g", admin ? "Administrator angemeldet" : "Als Gast angemeldet", (admin ? "Admin" : "Gast") + " · " + me.name, function () { go("me"); }));
    if (!st) app.append(h("div", { class: "banner warn" }, h("span", { class: "bi" }, h("span", { class: "spin" })), h("div", null, "Einstellungen werden vom ESP32 geladen …", h("small", null, "Erscheinen automatisch, sobald der ESP32 antwortet."))));
    if (admin && a) {
      app.append(
        item("clock", "", "Benutzerrechte & Zeiten", "Pro Handy: Zeiten, Auto-Zu und Auto-Auf", function () { go("devices/rights"); }),
        item("timer", "", "Auto-Zu (Standard)", a.acOn ? "Ein · " + fmtDur(a.acS) : "Aus", function () { go("autoclose"); }),
        item("phones", "", "Angemeldete Geräte", a.devs + " gespeichert · Namen ändern oder Geräte entfernen", function () { go("devices"); }, a.pend || null),
        item("spark", "g", "Einmal-Codes für Besucher", "Tor-Codes (5 / 3 / 1 min) und Gast-Codes · teilen oder neu erzeugen" + (a.codes ? " · " + a.codes + " aktiv" : ""), function () { go("codes"); }),
        item("key", "p", "PINs & neue Gäste", "Admin- und Gast-PIN ändern · " + (a.ga ? "neue Gäste nur nach Freigabe" : "neue Gäste sofort aktiv"), function () { go("pins"); }),
        h("div", { class: "sec" }, "Tore"),
        item("sliders", "", "Tore & Hardware", "Namen, Impulsdauer, Laufzeit, Endlagen-Sensoren", function () { go("gates"); }),
        item("hand", "", "Bedienung", (prefs.hold ? "Zum Auslösen gedrückt halten" : "Antippen löst sofort aus") + " · auf diesem Handy", function () { go("prefs"); }),
        h("div", { class: "sec" }, "Netzwerk"));
      var mine = st.nodes.find(function (n) { return n.me; }) || {}, peer = st.nodes.find(function (n) { return !n.me; }) || {};
      app.append(
        item("wifi", "", "WLAN & Heimnetz", mine.sta ? "Verbunden · " + mine.ip : a.sta ? "Eingerichtet, aber nicht verbunden" : "Noch nicht eingerichtet", function () { go("wifi"); }),
        item("ap", "", "WLAN „Tobias“ (Notweg)", "Passwort ändern · QR-Code zum Teilen", function () { go("ap"); }),
        item("cloud", "", "Fernzugriff übers Internet", "Broker, Ein/Aus · freigeben pro Gerät unter Benutzerrechte", function () { go("remote"); }),
        item("radio", peer.on ? "g" : "a", "ESP32 Nr. " + peer.n + " · Funk", !a.paired ? "Nicht gekoppelt – jetzt koppeln" : peer.on ? "Verbunden · " + peer.rssi + " dBm" : "Gekoppelt, aber nicht erreichbar", function () { go("link"); }),
        item("clock", st.t ? "" : "a", "Uhrzeit", st.t ? fmtDT(st.t) : "Nicht gestellt – wichtig für Zeitfenster", function () { go("time"); }),
        h("div", { class: "sec" }, "System"),
        item("cloud", a.upd ? "g" : "", "Firmware-Update", "V" + st.v + (a.upd ? " · Update " + a.upd + " verfügbar" : " · über Internet oder Datei"), function () { go("ota"); }),
        st.me.rem && !window.TG_REMOTE ? item("cloud", "g", "Fernzugriff auf diesem Handy", "Link für unterwegs öffnen oder speichern", sheetRemoteLink) : "",
        appItem(),
        item("share", "g", "App weitergeben", "Download-Link für Android · Anleitung fürs iPhone", sheetShareApp),
        item("list", "", "Protokoll", "Wer hat wann welches Tor bedient", function () { go("log"); }),
        item("power", "r", "Neustart & Werkseinstellungen", "Einzeln oder beide ESP32", function () { go("system"); }),
        item("info", "", "Info", "Version, Adressen, Laufzeit", function () { go("info"); }));
    } else {
      app.append(
        item("door", "", "Meine Tore", st ? st.g.map(function (g) { return g.n; }).join(" · ") : "", function () { go(""); }),
        item("hand", "", "Bedienung", prefs.hold ? "Zum Auslösen gedrückt halten" : "Antippen löst sofort aus", function () { go("prefs"); }),
        st && st.me.rem && !window.TG_REMOTE ? item("cloud", "g", "Fernzugriff auf diesem Handy", "Link für unterwegs öffnen oder speichern", sheetRemoteLink) : "",
        appItem(),
        item("share", "g", "App weitergeben", "Download-Link für Android", sheetShareApp),
        item("info", "", "Info", "Version und Verbindung", function () { go("info"); }));
    }
  }

  function pageMe(_, tok) {
    var c = api.creds(), st = S.st;
    if (!c) return go("");
    var name = h("input", { class: "in", value: st ? st.me.name : c.name, maxlength: "23" });
    var save = h("button", { class: "btn pri" }, "Namen speichern");
    save.addEventListener("click", function () {
      busy(save, async function () {
        var r = await api.call("/api/me", { name: name.value.trim() });
        if (r.ok) { var cc = api.creds(); cc.name = name.value.trim(); api.saveCreds(cc); toast("Gespeichert", "good"); fastPoll(); } else toast(r.msg || "Fehler", "bad");
      });
    });
    var peer = st && st.nodes.find(function (n) { return !n.me && n.on && n.ip; });
    app.append(header("Mein Gerät", st ? (st.me.role === 2 ? "Admin" : "Gast") : "", { back: true, page: true }),
      h("div", { class: "card" }, field("Name", name), save),
      st && st.me.vu ? h("div", { class: "card" }, h("p", null, "Dein Zugang gilt bis " + fmtDT(st.me.vu) + ".")) : null,
      peer ? h("div", { class: "card" }, h("h3", null, "ESP32 Nr. " + peer.n + " direkt öffnen"),
        h("p", null, "Falls dieser ESP32 einmal nicht erreichbar ist: Über Nr. " + peer.n + " kommst du an alle Tore. Der Link nimmt deine Anmeldung mit."),
        h("a", { class: "btn", href: "http://" + peer.ip + "/#tg=" + encodeURIComponent(btoa(JSON.stringify(c))) }, ic("radio"), "Nr. " + peer.n + " öffnen (" + peer.ip + ")")) : null,
      h("div", { class: "actions" }, h("button", { class: "btn dng", onclick: async function () {
        if (!(await confirmSheet("Abmelden?", "Dieses Gerät wird entfernt. Zum erneuten Anmelden brauchst du wieder eine PIN.", "Abmelden", true))) return;
        var r = await api.call("/api/logout", {});
        if (r.ok || r.err === "unknown") { api.clearCreds(); S.st = null; toast("Abgemeldet"); go(""); render(); } else toast(r.msg || "Fehler", "bad");
      } }, "Abmelden")));
  }

  function pagePrefs() {
    app.append(header("Bedienung", "Gilt nur auf diesem Handy", { back: true, page: true }),
      h("div", { class: "card" },
        toggle("Zum Auslösen gedrückt halten", "Schützt vor versehentlichem Antippen in der Tasche (½ Sekunde halten).", prefs.hold, function (v) { prefs.hold = v; savePrefs(); }),
        toggle("Vibration", "Kurzes Feedback beim Auslösen (nur Android).", prefs.vib, function (v) { prefs.vib = v; savePrefs(); })));
  }

  // ------------------------------------------------------------ Geräte
  async function loadDevs() { var r = await api.call("/api/adm/devs"); if (!r.ok) toast(r.msg || "Fehler", "bad"); return r.ok ? r.devs : []; }
  function initials(n) { var p = n.trim().split(/\s+/); return ((p[0] || "?")[0] + (p[1] ? p[1][0] : "")).toUpperCase(); }
  function rightsSummary(d) {
    if (d.r === 2) return "Admin · alle Tore";
    var parts = [];
    var gs = ALL_GATES.filter(function (i) { return d.g & (1 << i); }).map(gateName);
    parts.push(gs.length === 4 ? "alle Tore" : gs.length ? gs.join(", ") : "keine Tore");
    if (d.fl & 4) parts.push("Zeitfenster");
    if (d.vu) parts.push("bis " + fmtDate(d.vu));
    if (d.fl & 8) parts.push("Auto-Auf");
    return parts.join(" · ");
  }
  async function pageDevices(mode, tok) {
    var rights = mode === "rights";
    var listBox = h("div", { class: "card list" }, h("div", { class: "center" }, h("span", { class: "spin" })));
    app.append(connBar() || "", header(rights ? "Rechte & Zeiten" : "Geräte", null, { back: true, page: true }), listBox,
      h("p", { class: "hint" }, rights ? "Tippe auf ein Handy, um Tore, Zeiten, Auto-Zu und Auto-Auf festzulegen." : "Neue Geräte melden sich selbst mit der PIN an. Hier kannst du sie umbenennen, sperren, freigeben oder entfernen."));
    var devs = await loadDevs();
    if (!alive(tok)) return;
    devs.sort(function (a, b) { return ((b.fl & 2) - (a.fl & 2)) || (b.r - a.r) || a.n.localeCompare(b.n); });
    listBox.replaceChildren();
    app.querySelector(".hdr .sub") || app.querySelector(".hdr").append(h("div", { class: "sub" }, devs.length + " von 40"));
    devs.forEach(function (d) {
      var st = d.fl & 1 ? h("span", { class: "tag r" }, "gesperrt") : d.fl & 2 ? h("span", { class: "tag a" }, "wartet") : null;
      var avc = "av" + (d.fl & 1 ? " blk" : d.fl & 2 ? " pend" : d.r === 2 ? " adm" : "");
      listBox.append(h("div", { class: "li", onclick: function () { go("device/" + d.id); } },
        h("div", { class: avc }, initials(d.n)),
        h("div", { class: "tx" }, h("b", null, d.n, d.me ? h("span", { class: "tag g" }, "du") : null, st),
          h("span", null, rights ? rightsSummary(d) : (d.r === 2 ? "Admin" : "Gast") + (d.seen >= 0 ? " · aktiv " + fmtAgo(d.seen) : d.cr ? " · seit " + fmtDate(d.cr) : ""))),
        h("div", { class: "ch", html: IC.chev, style: "color:#6f7e92;width:22px" })));
    });
    if (!devs.length) listBox.append(h("p", null, "Noch keine Geräte."));
  }

  async function pageDevice(id, tok) {
    app.append(connBar() || "", header("Gerät", null, { back: true, page: true }));
    var devs = await loadDevs();
    if (!alive(tok)) return;
    var d = devs.find(function (x) { return x.id === id; });
    if (!d) { app.append(h("div", { class: "card" }, h("p", null, "Gerät nicht gefunden."))); return; }
    app.querySelector(".hdr h1").textContent = d.n;
    app.querySelector(".hdr").append(h("div", { class: "sub" }, (d.r === 2 ? "Admin" : "Gast") + (d.seen >= 0 ? " · aktiv " + fmtAgo(d.seen) : "")));
    var m = { r: d.r, g: d.g, times: !!(d.fl & 4), blk: !!(d.fl & 1), aoOn: !!(d.fl & 8), rem: !!(d.fl & 16), aoG: d.ao.g || 1, aoR: d.ao.r, aoA: d.ao.a, ac: d.ac.slice() };
    var name = h("input", { class: "in", value: d.n, maxlength: "23" });
    var roleSeg = h("div", { class: "seg" });
    ["Gast", "Admin"].forEach(function (t, k) {
      var b = h("button", { class: m.r === k + 1 ? "on" : "", type: "button" }, t);
      b.addEventListener("click", function () { m.r = k + 1; roleSeg.querySelectorAll("button").forEach(function (x, j) { x.classList.toggle("on", j === k); }); gatesBox.classList.toggle("dis", m.r === 2); });
      roleSeg.append(b);
    });
    var top = h("div", { class: "card" }, field("Name", name), h("label", { class: "f" }, h("span", null, "Rolle"), roleSeg),
      toggle("Gesperrt", "Gesperrte Geräte können nichts mehr auslösen.", m.blk, function (v) { m.blk = v; }, d.me),
      toggle("Fernzugriff übers Internet", "Darf die Tore auch von unterwegs bedienen (über ESP Haupttor im Heim-WLAN).", m.rem, function (v) { m.rem = v; }));
    if (d.fl & 2) top.append(h("button", { class: "btn grn mt", onclick: function (e) { saveDev(e.currentTarget, { appr: 1 }, "Freigegeben"); } }, ic("check"), "Gerät freigeben"));
    // Tore
    var gatesBox = h("div", { class: m.r === 2 ? "dis" : "" });
    ALL_GATES.forEach(function (i) {
      gatesBox.append(toggle(gateName(i), i === 3 ? "Standardmäßig nur für Admins" : null, m.r === 2 || !!(m.g & (1 << i)), function (v) { if (v) m.g |= 1 << i; else m.g &= ~(1 << i); }));
    });
    var gatesCard = h("div", { class: "card" }, h("h3", null, "Erlaubte Tore"), gatesBox, h("p", { class: "hint" }, "Admins dürfen immer alle Tore."));
    // Zeiten
    var winBox = h("div");
    var wins = d.w.map(function (w) { return { d: w[0], f: w[1], t: w[2] }; });
    wins.forEach(function (w, k) {
      var from = h("input", { class: "in", type: "time", value: minToStr(w.f === w.t && w.d === 0 ? 420 : w.f) });
      var to = h("input", { class: "in", type: "time", value: minToStr(w.f === w.t && w.d === 0 ? 1200 : w.t).replace("24:00", "00:00") });
      var dayItems = DAYS.map(function (t, j) { return { t: t, v: j }; });
      var sel = DAYS.map(function (_, j) { return j; }).filter(function (j) { return w.d & (1 << j); });
      var ch = chips(dayItems, sel, true, null);
      w.ui = { from: from, to: to, ch: ch };
      winBox.append(h("div", { style: k ? "margin-top:18px;padding-top:16px;border-top:1px solid var(--line)" : "" },
        h("b", { style: "display:block;margin:0 0 10px 4px" }, "Zeitfenster " + (k + 1)), ch,
        h("div", { class: "row mt" }, field("von", from), field("bis", to))));
    });
    var tTog = toggle("Nur zu bestimmten Zeiten", "Außerhalb der Fenster sind die Tore gesperrt. Braucht eine gestellte Uhr.", m.times, function (v) { m.times = v; winBox.style.display = v ? "" : "none"; });
    winBox.style.display = m.times ? "" : "none";
    var vu = h("input", { class: "in", type: "date", value: d.vu ? new Date(d.vu * 1000 - new Date().getTimezoneOffset() * 60000).toISOString().slice(0, 10) : "" });
    var timeCard = h("div", { class: "card" }, h("h3", null, "Zeiten"), tTog, winBox,
      h("div", { class: "mt" }, field("Gültig bis (leer = unbegrenzt)", vu)));
    // Auto-Zu
    var acOpts = [{ v: -1, t: "Standard" + (S.st && S.st.adm && S.st.adm.acOn ? " · " + fmtDur(S.st.adm.acS) : "") }, { v: 0, t: "Aus" }]
      .concat([10, 30, 60, 120, 180, 300, 600, 900, 1800, 3600, 7200, 14400].map(function (s) { return { v: s, t: fmtDur(s) }; }));
    var acCard = h("div", { class: "card" }, h("h3", null, "Auto-Zu nach dem Öffnen"));
    var acSel = [];
    ALL_GATES.forEach(function (i) {
      var s = selectEl(acOpts, m.ac[i]);
      acSel[i] = s;
      s.style.flex = "1.35";
      acCard.append(h("div", { class: "row", style: "margin-bottom:10px" }, h("span", { style: "flex:1;font-weight:700;min-width:0" }, gateName(i)), s));
    });
    if (S.st && S.st.adm && !S.st.adm.sens) acCard.append(h("p", { class: "hint" }, "Hinweis: Ohne Endlagen-Sensor wird der Torzustand nur geschätzt. Wurde das Tor inzwischen von Hand geschlossen, kann Auto-Zu es wieder öffnen."));
    // Auto-Auf
    var aoBox = h("div");
    var aoG = chips(ALL_GATES.map(function (i) { return { t: gateName(i), v: i }; }), ALL_GATES.filter(function (i) { return m.aoG & (1 << i); }), true, null);
    var rssiLbl = h("b"), rssi = h("input", { class: "slider", type: "range", min: "-90", max: "-45", step: "1", value: String(m.aoR) });
    function rl() { var v = +rssi.value; rssiLbl.textContent = v + " dBm · " + (v >= -55 ? "sehr nah (wenige Meter)" : v >= -65 ? "nah (≈ 5–10 m)" : v >= -75 ? "mittel (≈ 10–25 m)" : "weit (> 25 m)"); }
    rssi.addEventListener("input", rl); rl();
    var away = selectEl([2, 5, 10, 15, 20, 30, 45, 60].map(function (x) { return { v: x, t: x + " min" }; }), m.aoA);
    var live = d.ao.ago >= 0 ? "Zuletzt gesehen " + fmtAgo(d.ao.ago) + " mit " + d.ao.rssi + " dBm" : "Noch kein Funksignal empfangen";
    aoBox.append(h("label", { class: "f mt" }, h("span", null, "Diese Tore öffnen"), aoG),
      h("label", { class: "f" }, h("span", null, "Auslösen ab Signalstärke"), rssiLbl, rssi),
      field("Vorher mindestens weg", away),
      h("p", { class: "hint" }, live + ". WLAN-Adressen: " + (d.mL || "–") + " (Heimnetz), " + (d.mA || "–") + " („Tobias“)."),
      h("button", { class: "btn sm", type: "button", onclick: function (e) { saveDev(e.currentTarget, { macReset: 1 }, "WLAN-Adressen zurückgesetzt"); } }, "WLAN-Adressen neu lernen"));
    var aoTog = toggle("Auto-Auf bei Annäherung", "Der ESP32 erkennt dieses Handy am WLAN-Funk, wenn es nach Abwesenheit näher kommt.", m.aoOn, function (v) { m.aoOn = v; aoBox.style.display = v ? "" : "none"; });
    aoBox.style.display = m.aoOn ? "" : "none";
    var aoCard = h("div", { class: "card" }, h("h3", null, "Auto-Auf"), aoTog, aoBox,
      h("p", { class: "hint" }, "Sicherheitsregeln: öffnet nur, wenn das Tor als zu gilt, das Handy vorher weg war und sich nähert (erst schwaches, dann starkes Signal). iPhone: Einstellungen → WLAN → (i) → „Private WLAN-Adresse“ auf „Fest“ stellen. Das Handy muss dafür einmal die Web-App benutzt haben."));
    var save = h("button", { class: "btn pri" }, ic("check"), "Speichern");
    save.addEventListener("click", function () {
      var w = wins.map(function (x) {
        var days = x.ui.ch.value.reduce(function (a, j) { return a | (1 << j); }, 0);
        return [days, strToMin(x.ui.from.value, false), strToMin(x.ui.to.value, true)];
      });
      var vuv = 0;
      if (vu.value) { var dt = new Date(vu.value + "T23:59:59"); vuv = Math.floor(dt.getTime() / 1000); }
      var body = { n: name.value.trim(), r: m.r, blk: m.blk ? 1 : 0, g: m.g, times: m.times ? 1 : 0, w: w, vu: vuv,
        ac: acSel.map(function (s) { return +s.value; }), aoOn: m.aoOn ? 1 : 0, rem: m.rem ? 1 : 0,
        aoG: aoG.value.reduce(function (a, j) { return a | (1 << j); }, 0), aoR: +rssi.value, aoA: +away.value };
      if (m.times && !w.some(function (x) { return x[0]; })) { toast("Bitte bei mindestens einem Zeitfenster Tage auswählen", "bad"); return; }
      saveDev(save, body, "Gespeichert");
    });
    async function saveDev(btn, body, msg) {
      body.id = d.id;
      await busy(btn, async function () {
        var r = await api.call("/api/adm/dev-set", body);
        if (r.ok) { toast(msg, "good"); history.back(); } else toast(r.msg || "Fehler", "bad");
      });
    }
    app.append(top, gatesCard, timeCard, acCard, aoCard, h("div", { class: "actions" }, save,
      d.me ? null : h("button", { class: "btn dng", onclick: async function () {
        if (!(await confirmSheet(d.n + " entfernen?", "Das Gerät muss sich danach neu mit PIN anmelden.", "Entfernen", true))) return;
        var r = await api.call("/api/adm/dev-del", { id: d.id });
        if (r.ok) { toast("Entfernt"); history.back(); } else toast(r.msg || "Fehler", "bad");
      } }, ic("trash"), "Gerät entfernen")));
  }

  // ------------------------------------------------------------ Auto-Zu Standard
  async function pageAutoClose(_, tok) {
    app.append(header("Auto-Zu", "Standard für alle Handys", { back: true, page: true }));
    var r = await api.call("/api/adm/cfg");
    if (!alive(tok) || !r.ok) return;
    var on = toggle("Auto-Zu einschalten", "Gilt für alle Handys, bei denen „Standard“ eingestellt ist.", r.acOn, null);
    var sel = selectEl([10, 30, 60, 120, 180, 300, 600, 900, 1200, 1800, 3600, 7200, 14400].map(function (s) { return { v: s, t: fmtDur(s) + " nach „Auf“" }; }), r.acS);
    var sens = r.gates.some(function (g) { return g.sp >= 0; });
    var save = h("button", { class: "btn pri" }, "Speichern");
    save.addEventListener("click", function () {
      busy(save, async function () {
        var x = await api.call("/api/adm/cfg-set", { acOn: on.value ? 1 : 0, acS: +sel.value });
        if (x.ok) { toast("Gespeichert", "good"); fastPoll(); history.back(); } else toast(x.msg || "Fehler", "bad");
      });
    });
    app.append(h("div", { class: "card" }, on, h("div", { class: "mt" }, field("Schließen nach", sel))),
      h("div", { class: "card" }, h("p", null, sens ? "Mit Endlagen-Sensor schließt Auto-Zu nur, wenn das Tor wirklich offen ist." : "Ohne Endlagen-Sensor wird nur geschätzt, ob das Tor offen ist. Wurde es inzwischen von Hand (Taster, Fernbedienung) geschlossen, kann Auto-Zu es wieder öffnen. Ein Reed-Kontakt „Tor zu“ macht Auto-Zu sicher (Einstellungen → Tore & Hardware)."),
        h("p", null, "Einzelne Handys können abweichende Zeiten bekommen: Benutzerrechte & Zeiten → Handy → Auto-Zu.")), save);
  }

  // ------------------------------------------------------------ Einmal-Codes
  async function getApPass() {
    if (S.apPass) return S.apPass;
    var r = await api.sealed("/api/adm/ap-get");
    if (r.ok) S.apPass = r.p;
    return S.apPass;
  }
  async function pageCodes(_, tok) {
    var mode = store.get("tg.codeMode") || "gate";
    var listBox = h("div");
    var formBox = h("div");
    app.append(connBar() || "", header("Einmal-Codes", "Für Besucher · jeder Code gilt nur einmal", { back: true, page: true }));
    var seg = h("div", { class: "seg" });
    [["gate", "Tor-Codes"], ["guest", "Gast-Codes"]].forEach(function (x) {
      var b = h("button", { class: mode === x[0] ? "on" : "", type: "button" }, x[1]);
      b.addEventListener("click", function () { mode = x[0]; store.set("tg.codeMode", mode); seg.querySelectorAll("button").forEach(function (y) { y.classList.toggle("on", y === b); }); drawForm(); drawList(); });
      seg.append(b);
    });
    app.append(seg, formBox, listBox);
    var codes = [];
    function drawForm() {
      formBox.replaceChildren();
      var gatesAvail = S.st ? S.st.g.map(function (g) { return g.i; }) : ALL_GATES;
      var note = h("input", { class: "in", maxlength: "19", placeholder: "Notiz, z. B. Paketbote" });
      var cnt = chips([1, 2, 3, 5].map(function (n) { return { t: n + "×", v: n }; }), 1, false);
      var btn = h("button", { class: "btn grn" }, ic("plus"), "Codes erzeugen");
      if (mode === "gate") {
        var gate = chips(gatesAvail.map(function (i) { return { t: gateName(i), v: i }; }), gatesAvail[0], false);
        var ac = durPicker(300, ["min", "h"], "ohne Auto-Zu", 65535);
        var val = durPicker(86400, ["min", "h", "d"], "unbegrenzt", 366 * 86400);
        formBox.append(h("div", { class: "card" }, h("h3", null, "Neuer Tor-Code"),
          h("p", null, "Öffnet das Tor einmal und schließt es danach automatisch."),
          h("label", { class: "f" }, h("span", null, "Tor"), gate), h("div", { class: "f" }, h("span", null, "Tor schließt nach dem Öffnen nach"), ac),
          h("div", { class: "f" }, h("span", null, "Einlösezeit – Code gültig für"), val), h("label", { class: "f" }, h("span", null, "Anzahl"), cnt), field("Notiz", note), btn));
        btn.addEventListener("click", function () { create({ t: 1, g: gate.value, ac: ac.value, vs: val.value, k: cnt.value, n: note.value.trim() }, btn); });
      } else {
        var gs = chips(gatesAvail.map(function (i) { return { t: gateName(i), v: i }; }), [0].filter(function (i) { return gatesAvail.indexOf(i) >= 0; }), true);
        var days = durPicker(86400, ["min", "h", "d"], "unbegrenzt", 3650 * 86400);
        var val2 = durPicker(86400, ["min", "h", "d"], "unbegrenzt", 366 * 86400);
        formBox.append(h("div", { class: "card" }, h("h3", null, "Neuer Gast-Code"),
          h("p", null, "Damit legt sich ein Besucher einmalig einen eigenen Gast-Zugang an (mit Name)."),
          h("label", { class: "f" }, h("span", null, "Erlaubte Tore"), gs), h("div", { class: "f" }, h("span", null, "Dauer – Gast-Zugang gilt ab Einlösen"), days),
          h("div", { class: "f" }, h("span", null, "Einlösezeit – Code einlösbar für"), val2), h("label", { class: "f" }, h("span", null, "Anzahl"), cnt), field("Notiz", note), btn));
        btn.addEventListener("click", function () {
          var mask = gs.value.reduce(function (a, j) { return a | (1 << j); }, 0);
          if (!mask) { toast("Bitte mindestens ein Tor wählen", "bad"); return; }
          create({ t: 2, gs: mask, ds: days.value, vs: val2.value, k: cnt.value, n: note.value.trim() }, btn);
        });
      }
    }
    async function create(p, btn) {
      await busy(btn, async function () {
        var r = api.unbox("/api/adm/code-new", await api.call("/api/adm/code-new", p));
        if (r.ok) { codes = r.codes; drawList(r["new"] || []); toast(p.k > 1 ? p.k + " Codes erzeugt" : "Code erzeugt", "good"); }
        else toast(r.msg || "Fehler", "bad");
      });
    }
    function drawList(fresh) {
      fresh = fresh || [];
      listBox.replaceChildren();
      var mine = codes.filter(function (c) { return mode === "gate" ? c.t === 1 : c.t === 2; });
      var card = h("div", { class: "card" }, h("h3", null, mine.length ? "Aktive Codes" : "Keine aktiven Codes"));
      mine.sort(function (a, b) { return b.cr - a.cr; }).forEach(function (c) {
        var info = c.t === 1 ? gateName(c.g) + " · " + (c.ac ? "schließt nach " + fmtDur(c.ac) : "ohne Auto-Zu")
          : ALL_GATES.filter(function (i) { return c.gs & (1 << i); }).map(gateName).join(", ") + " · " + ((c.ds != null ? c.ds : c.d * 86400) ? "Zugang " + fmtDur(c.ds != null ? c.ds : c.d * 86400) : "Zugang unbegrenzt");
        card.append(h("div", { style: "padding:14px 0;border-bottom:1px solid var(--line)" },
          h("div", { class: "row", style: "align-items:center" },
            h("div", { style: "flex:1;min-width:0" }, h("div", { class: "code", style: "font-size:22px;letter-spacing:1px;white-space:nowrap" + (fresh.indexOf(c.id) >= 0 ? ";color:#86efac" : "") }, fmtCode(c.c)),
              h("div", { class: "hint", style: "margin:4px 0 0" }, info + (c.n ? " · " + c.n : "") + (c.vu ? " · einlösbar bis " + fmtDT(c.vu) : " · ohne Ablauf"))),
            h("div", { style: "flex:none;display:flex;flex-direction:column;gap:8px" },
              h("button", { class: "btn sm", "aria-label": "Teilen", onclick: function () { shareCode(c); } }, ic("share")),
              h("button", { class: "btn sm dng", "aria-label": "Löschen", onclick: async function () {
                if (!(await confirmSheet("Code löschen?", fmtCode(c.c) + " kann danach nicht mehr benutzt werden.", "Löschen", true))) return;
                var r = await api.call("/api/adm/code-del", { id: c.id });
                if (r.ok) { codes = codes.filter(function (x) { return x.id !== c.id; }); drawList(); toast("Gelöscht"); } else toast(r.msg || "Fehler", "bad");
              } }, ic("trash"))))));
      });
      listBox.append(card);
    }
    drawForm();
    var r = await api.sealed("/api/adm/codes");
    if (!alive(tok)) return;
    if (r.ok) { codes = r.codes; drawList(); } else toast(r.msg || "Fehler", "bad");
  }

  // Teilen: in der Android-App über das System-Teilen-Menü, im Browser über navigator.share
  function canShare() { return !!(window.TobiApp && TobiApp.share) || !!navigator.share; }
  function doShare(text) {
    if (window.TobiApp && TobiApp.share) { try { TobiApp.share(text); return; } catch (e) {} }
    if (navigator.share) navigator.share({ text: text }).catch(function () {});
  }

  var APP_URL = "https://lukpiesch-droid.github.io/tobis-garagen/app/GarageTobi.apk";
  async function sheetShareApp() {
    var admin = isAdmin();
    var pw = admin ? await getApPass() : null;
    var withPw = !!pw;
    var ta = h("textarea", { class: "in", style: "min-height:230px;padding:14px;line-height:1.45", readonly: true });
    function text() {
      var l = ["Garage Tobi – Torsteuerung", ""];
      l.push("Android: App hier laden und installieren:");
      l.push(APP_URL);
      l.push("(Beim Installieren „Aus dieser Quelle zulassen“ erlauben.)");
      l.push("");
      l.push("iPhone: Mit dem WLAN „Tobias“ verbinden, http://192.168.4.1 in Safari öffnen, dann Teilen → „Zum Home-Bildschirm“.");
      l.push("");
      l.push("WLAN: Tobias" + (withPw && pw ? " · Passwort: " + pw : ""));
      l.push("Anmelden mit der PIN, die du vom Admin bekommst, oder mit einem Besucher-Code.");
      return l.join("\n");
    }
    ta.value = text();
    var qrBox = h("div", { class: "center", style: "margin:4px 0 12px" });
    if (window.TGQR) qrBox.append(h("div", { class: "qr" }, TGQR.canvas(APP_URL, 200)), h("div", { class: "hint" }, "QR-Code: App-Download für Android"));
    var pwTog = admin && pw ? toggle("WLAN-Passwort mitsenden", "Ohne Passwort kommt die Person nicht ins WLAN „Tobias“.", true, function (v) { withPw = v; ta.value = text(); }) : null;
    function open(u) { window.location.href = u; }
    openSheet(h("div", null, h("h2", null, "App weitergeben"), qrBox, pwTog, h("div", { class: "mt" }, ta),
      h("div", { class: "actions" },
        canShare() ? h("button", { class: "btn pri", onclick: function () { doShare(ta.value); } }, ic("share"), "Teilen …") : null,
        h("div", { class: "row" },
          h("button", { class: "btn", onclick: function () { open("https://wa.me/?text=" + encodeURIComponent(ta.value)); } }, "WhatsApp"),
          h("button", { class: "btn", onclick: function () { open("sms:?&body=" + encodeURIComponent(ta.value)); } }, "SMS")),
        h("div", { class: "row" },
          h("button", { class: "btn", onclick: function () { open("mailto:?subject=" + encodeURIComponent("Garage Tobi – App") + "&body=" + encodeURIComponent(ta.value)); } }, "E-Mail"),
          h("button", { class: "btn", onclick: function () { copyText(ta.value, ta); } }, ic("copy"), "Kopieren")))));
  }

  async function shareCode(c) {
    var pw = await getApPass();
    var withPw = true;
    var ta = h("textarea", { class: "in", style: "min-height:190px;padding:14px;line-height:1.45", readonly: true });
    function text() {
      var lines = [];
      if (c.t === 1) {
        lines.push("Besucher-Code für " + gateName(c.g) + ": " + fmtCode(c.c));
        lines.push("Gilt nur einmal" + (c.vu ? ", bis " + fmtDT(c.vu) : "") + "." + (c.ac ? " Das Tor schließt " + fmtDur(c.ac) + " nach dem Öffnen von selbst." : ""));
      } else {
        lines.push("Gast-Zugang für die Garage: " + fmtCode(c.c));
        lines.push("Damit legst du dir einmalig einen eigenen Zugang an" + (c.vu ? " (einlösbar bis " + fmtDT(c.vu) + ")" : "") + ".");
      }
      lines.push("");
      lines.push("So geht's:");
      lines.push("1. Mit dem WLAN „Tobias“ verbinden" + (withPw && pw ? " (Passwort: " + pw + ")" : ""));
      lines.push("2. http://192.168.4.1 im Browser öffnen");
      lines.push("3. „Besucher-Code eingeben“ tippen und den Code eingeben");
      return lines.join("\n");
    }
    var pwTog = toggle("WLAN-Passwort mitsenden", "Ohne Passwort kommt der Besucher nicht ins WLAN „Tobias“.", true, function (v) { withPw = v; ta.value = text(); });
    ta.value = text();
    function open(u) { window.location.href = u; }
    openSheet(h("div", null, h("h2", null, "Code teilen"), h("div", { class: "code center", style: "margin:6px 0 14px" }, fmtCode(c.c)),
      pwTog, h("div", { class: "mt" }, ta),
      h("div", { class: "actions" },
        canShare() ? h("button", { class: "btn pri", onclick: function () { doShare(ta.value); } }, ic("share"), "Teilen …") : null,
        h("div", { class: "row" },
          h("button", { class: "btn", onclick: function () { open("https://wa.me/?text=" + encodeURIComponent(ta.value)); } }, "WhatsApp"),
          h("button", { class: "btn", onclick: function () { open("sms:?&body=" + encodeURIComponent(ta.value)); } }, "SMS")),
        h("div", { class: "row" },
          h("button", { class: "btn", onclick: function () { open("mailto:?subject=" + encodeURIComponent("Garage – Besucher-Code") + "&body=" + encodeURIComponent(ta.value)); } }, "E-Mail"),
          h("button", { class: "btn", onclick: function () { copyText(ta.value, ta); } }, ic("copy"), "Kopieren")))));
  }
  function copyText(t, el) {
    if (navigator.clipboard && window.isSecureContext) { navigator.clipboard.writeText(t).then(function () { toast("Kopiert", "good"); }); return; }
    var x = el || h("textarea");
    if (!el) { x.value = t; document.body.append(x); }
    x.removeAttribute("readonly");
    x.select();
    x.setSelectionRange(0, 99999);
    var ok = false;
    try { ok = document.execCommand("copy"); } catch (e) {}
    x.setAttribute("readonly", "");
    if (!el) x.remove();
    toast(ok ? "Kopiert" : "Bitte Text markieren und kopieren", ok ? "good" : "");
  }

  // ------------------------------------------------------------ PINs
  async function pagePins(_, tok) {
    app.append(header("PINs & neue Gäste", null, { back: true, page: true }));
    var cfg = await api.call("/api/adm/cfg");
    if (!alive(tok)) return;
    var a1 = h("input", { class: "in pin", type: "password", inputmode: "numeric", maxlength: "12", placeholder: "neu" });
    var a2 = h("input", { class: "in pin", type: "password", inputmode: "numeric", maxlength: "12", placeholder: "wiederholen" });
    var g1 = h("input", { class: "in pin", type: "password", inputmode: "numeric", maxlength: "12", placeholder: "neu" });
    var g2 = h("input", { class: "in pin", type: "password", inputmode: "numeric", maxlength: "12", placeholder: "wiederholen" });
    var lo = toggle("Alle anderen Geräte abmelden", "Sinnvoll, wenn eine PIN in falsche Hände geraten ist.", false, null);
    var err = h("div", { class: "err" }), save = h("button", { class: "btn pri" }, "PIN ändern");
    save.addEventListener("click", function () {
      err.textContent = "";
      var body = {};
      if (a1.value || a2.value) {
        if (!/^\d{6,12}$/.test(a1.value)) { err.textContent = "Admin-PIN: 6 bis 12 Ziffern"; return; }
        if (a1.value !== a2.value) { err.textContent = "Admin-PINs stimmen nicht überein"; return; }
      }
      if (g1.value || g2.value) {
        if (!/^\d{4,12}$/.test(g1.value)) { err.textContent = "Gast-PIN: 4 bis 12 Ziffern"; return; }
        if (g1.value !== g2.value) { err.textContent = "Gast-PINs stimmen nicht überein"; return; }
      }
      if (!a1.value && !g1.value) { err.textContent = "Bitte eine neue PIN eingeben"; return; }
      if (a1.value && a1.value === g1.value) { err.textContent = "Admin- und Gast-PIN müssen verschieden sein"; return; }
      busy(save, async function () {
        var it = S.hello.it;
        if (a1.value) { var v = api.verifier(a1.value, it); body.as = v.s; body.av = v.v; }
        if (g1.value) { var w = api.verifier(g1.value, it); body.gs = w.s; body.gv = w.v; }
        var path = "/api/adm/pins", c = api.creds();
        var r = await api.call(path, { box: TGC.hex(TGC.seal(TGC.unhex(c.key), JSON.stringify(body), path)), lo: lo.value ? 1 : 0 });
        if (r.ok) { toast("PIN geändert" + (r.removed ? " · " + r.removed + " Geräte abgemeldet" : ""), "good"); S.helloAt = 0; history.back(); }
        else err.textContent = r.msg || "Fehler";
      });
    });
    var ga = toggle("Neue Gäste erst nach Freigabe", "Wer sich mit der Gast-PIN anmeldet, wartet, bis du ihn freigibst.", cfg.ga, async function (v) {
      var r = await api.call("/api/adm/cfg-set", { ga: v ? 1 : 0 });
      toast(r.ok ? "Gespeichert" : (r.msg || "Fehler"), r.ok ? "good" : "bad");
    });
    app.append(h("div", { class: "card" }, ga),
      h("div", { class: "card" }, h("h3", null, "Admin-PIN"), h("div", { class: "row" }, a1, a2)),
      h("div", { class: "card" }, h("h3", null, "Gast-PIN"), h("div", { class: "row" }, g1, g2)),
      h("div", { class: "card" }, lo, h("p", { class: "hint" }, "Bereits angemeldete Geräte bleiben sonst angemeldet – sie brauchen die PIN nicht mehr.")),
      err, save);
  }

  // ------------------------------------------------------------ Tore & Hardware
  async function pageGates(_, tok) {
    app.append(header("Tore & Hardware", null, { back: true, page: true }));
    var r = await api.call("/api/adm/cfg");
    if (!alive(tok) || !r.ok) return;
    var ui = [];
    r.gates.forEach(function (g) {
      var nm = h("input", { class: "in", value: g.n, maxlength: "19" });
      var pulse = selectEl([300, 500, 800, 1000, 1500, 2000].map(function (x) { return { v: x, t: x + " ms" }; }).concat(
        [300, 500, 800, 1000, 1500, 2000].indexOf(g.p) < 0 ? [{ v: g.p, t: g.p + " ms" }] : []), g.p);
      var run = selectEl([5, 10, 15, 20, 25, 30, 40, 60, 90].map(function (x) { return { v: x, t: x + " s" }; }).concat(
        [5, 10, 15, 20, 25, 30, 40, 60, 90].indexOf(g.r) < 0 ? [{ v: g.r, t: g.r + " s" }] : []), g.r);
      var sp = selectEl([{ v: -1, t: "Kein Sensor" }].concat(r.pins.map(function (p) { return { v: p, t: "GPIO " + p }; })), g.sp);
      var si = toggle("Kontakt invertiert", "Normal: Kontakt geschlossen (gegen GND) = Tor zu.", g.si, null);
      var en = toggle("Tor aktiv", "Deaktivierte Tore werden nirgends angezeigt.", g.en, null);
      ui.push({ i: g.i, nm: nm, pulse: pulse, run: run, sp: sp, si: si, en: en });
      // Geschätzten Zustand korrigieren (offen <-> zu)
      var stBox = h("div", { class: "row", style: "align-items:center;gap:10px;margin:2px 0 14px" });
      function stNow() { var x = S.st && S.st.g.find(function (y) { return y.i === g.i; }); return x ? x.s : ""; }
      function stLabel(v) { return { zu: "Geschlossen", offen: "Offen", oeffnet: "Öffnet", schliesst: "Schließt", gestoppt: "Angehalten" }[v] || "Unbekannt"; }
      function drawSt() {
        var cur = stNow(), isOpen = cur === "offen" || cur === "oeffnet" || cur === "gestoppt";
        var to = isOpen ? "closed" : "open";
        var b = h("button", { class: "btn sm", type: "button", style: "flex:none" }, isOpen ? "→ auf Geschlossen setzen" : "→ auf Offen setzen");
        b.addEventListener("click", function () {
          busy(b, async function () {
            var x = await api.call("/api/gate", { g: g.i, a: "mark", to: to });
            if (x.ok) { toast("Zustand korrigiert", "good"); fastPoll(); setTimeout(drawSt, 1200); } else toast(x.msg || "Fehler", "bad");
          });
        });
        fill(stBox, h("div", { style: "flex:1;min-width:0" }, h("div", { class: "hint", style: "margin:0" }, "Angezeigter Zustand"), h("b", null, stLabel(cur))), b);
      }
      drawSt();
      app.append(h("div", { class: "card" },
        h("h3", null, g.n, h("span", { class: "tag" }, "Nr. " + g.own + " · GPIO " + g.pin)),
        field("Name", nm), stBox, h("div", { class: "row" }, field("Impulsdauer", pulse), field("Laufzeit Tor", run)),
        field("Endlagen-Sensor „Tor zu“ (Nr. " + g.own + ")", sp, g.sp >= 0 ? "Aktuell: " + (g.sen === 1 ? "Tor zu" : g.sen === 0 ? "Tor offen" : "–") : null), si, en));
    });
    var save = h("button", { class: "btn pri" }, "Speichern");
    save.addEventListener("click", function () {
      busy(save, async function () {
        var x = await api.call("/api/adm/cfg-set", { gates: ui.map(function (u) { return { i: u.i, n: u.nm.value.trim(), p: +u.pulse.value, r: +u.run.value, sp: +u.sp.value, si: u.si.value ? 1 : 0, en: u.en.value ? 1 : 0 }; }) });
        if (x.ok) { toast("Gespeichert", "good"); fastPoll(); history.back(); } else toast(x.msg || "Fehler", "bad");
      });
    });
    app.append(h("p", { class: "hint" }, "Ausgänge sind low-aktiv (Relais/Optokoppler). Nach jedem Impuls sind 0,9 s Sperre gegen Doppelauslösung. Die Laufzeit braucht der ESP32, um den Torzustand zu schätzen."), save);
  }

  // ------------------------------------------------------------ WLAN
  function sigBars(r) { var n = r >= -55 ? 4 : r >= -65 ? 3 : r >= -75 ? 2 : 1, s = h("span", { class: "sig" }); for (var i = 1; i <= 4; i++) s.append(h("i", { class: i <= n ? "on" : "", style: "height:" + (i * 4) + "px" })); return s; }
  async function pageWifi(_, tok) {
    app.append(connBar() || "", header("WLAN & Heimnetz", "Beide ESP32 wechseln gemeinsam", { back: true, page: true }));
    var statusCard = h("div", { class: "card" }), netsCard = h("div", { class: "card" }), testCard = h("div");
    app.append(statusCard, testCard, netsCard);
    var w = null, scanning = false, testing = false;
    async function load() {
      var r = await api.call("/api/adm/wifi");
      if (!alive(tok)) return false;
      if (r.ok) { w = r; draw(); }
      return r.ok;
    }
    function draw() {
      fill(statusCard, h("h3", null, "Heimnetz (Router-WLAN)"),
        kv("Status", w.sta.conn ? "Verbunden" : w.sta.cfg ? "Nicht verbunden" : "Nicht eingerichtet"),
        w.sta.cfg ? kv("Netz", w.sta.ssid) : null,
        w.sta.conn ? kv("Adresse", w.sta.ip) : null, w.sta.conn ? kv("Name im Netz", w.host) : null,
        w.sta.conn ? kv("Signal", w.sta.rssi + " dBm · Kanal " + w.sta.ch) : null,
        w.sta.conn ? kv("Internet-Uhr", w.ntp ? "ok" : "noch nicht") : null,
        kv("WLAN „" + w.ap.ssid + "“", w.ap.cl + " verbunden"),
        w.sta.cfg ? h("button", { class: "btn dng mt", onclick: async function () {
          if (!(await confirmSheet("Heimnetz trennen?", "Beide ESP32 verlassen das Router-WLAN. Erreichbar bleiben sie über das WLAN „Tobias“ (192.168.4.1).", "Trennen", true))) return;
          var r = await api.call("/api/adm/wifi-forget", {});
          if (r.ok) { toast("Getrennt"); load(); } else toast(r.msg || "Fehler", "bad");
        } }, "Heimnetz trennen") : null);
      testCard.replaceChildren();
      if (w.test.st === 1 || testing) {
        testCard.append(h("div", { class: "banner warn" }, h("div", { class: "bi", html: '<span class="spin"></span>' }), h("div", null, "Verbinde mit „" + (w.test.ssid || "…") + "“ …", h("small", null, "Bis zu 75 Sekunden. Klappt es nicht, bleibt das alte WLAN aktiv."))));
      } else if (w.test.st === 2 && w.test.msg) testCard.append(h("div", { class: "banner good" }, h("div", { class: "bi", html: IC.check }), h("div", null, w.test.msg, h("small", null, "Nr. 2 übernimmt das neue WLAN automatisch."))));
      else if (w.test.st === 3) testCard.append(h("div", { class: "banner bad" }, h("div", { class: "bi", html: IC.x }), h("div", null, w.test.msg || "Fehlgeschlagen", h("small", null, "Das bisherige WLAN bleibt aktiv."))));
      fill(netsCard, h("h3", null, "Netz wechseln"));
      if (w.scan.busy || scanning) netsCard.append(h("p", null, h("span", { class: "spin", style: "vertical-align:middle;margin-right:10px" }), "Suche Netze …"));
      else if (w.scan.res.length) {
        w.scan.res.sort(function (a, b) { return b.r - a.r; }).forEach(function (n) {
          netsCard.append(h("div", { class: "net", onclick: function () { askPass(n); } }, sigBars(n.r), h("b", null, n.s || "(versteckt)"), n.e ? h("span", { html: IC.lock, style: "width:18px;color:var(--muted)" }) : null, h("span", { style: "color:var(--muted);font-size:13px" }, n.r + " dBm")));
        });
      } else netsCard.append(h("p", null, "Tippe auf „Netze suchen“."));
      netsCard.append(h("div", { class: "row mt" },
        h("button", { class: "btn", onclick: startScan }, ic("wifi"), "Netze suchen"),
        h("button", { class: "btn", onclick: function () { askPass(null); } }, "Manuell")));
    }
    function kv(k, v) { return h("div", { class: "kv" }, h("span", null, k), h("b", null, v)); }
    async function startScan() {
      scanning = true; draw();
      await api.call("/api/adm/wifi-scan", {});
      for (var i = 0; i < 20 && alive(tok); i++) { await new Promise(function (r) { setTimeout(r, 1000); }); await load(); if (!w.scan.busy) break; }
      scanning = false; if (alive(tok)) draw();
    }
    function askPass(n) {
      var ss = h("input", { class: "in", value: n ? n.s : "", maxlength: "32", autocapitalize: "off" });
      var pw = h("input", { class: "in", type: "password", maxlength: "63", autocapitalize: "off", autocomplete: "off" });
      var err = h("div", { class: "err" }), btn = h("button", { class: "btn pri" }, "Verbinden & testen");
      btn.addEventListener("click", function () {
        if (!ss.value) { err.textContent = "WLAN-Name fehlt"; return; }
        if (pw.value && (pw.value.length < 8 || pw.value.length > 63)) { err.textContent = "Passwort: 8–63 Zeichen"; return; }
        busy(btn, async function () {
          var r = await api.sealed("/api/adm/wifi-set", { s: ss.value, p: pw.value });
          if (!r.ok) { err.textContent = r.msg || "Fehler"; return; }
          closeSheet();
          testing = true;
          for (var i = 0; i < 70 && alive(tok); i++) {
            await new Promise(function (res) { setTimeout(res, 1500); });
            var ok = await load();
            if (ok && w.test.st !== 1) break;
          }
          testing = false;
          if (alive(tok)) draw();
        });
      });
      openSheet(h("div", null, h("h2", null, n ? n.s : "WLAN manuell"),
        h("p", { class: "lead" }, "Der ESP32 testet das neue WLAN. Erst wenn es klappt, wird es für beide ESP32 übernommen."),
        n ? null : field("WLAN-Name (SSID)", ss), n && !n.e ? h("p", { class: "lead" }, "Offenes Netz – kein Passwort nötig.") : field("Passwort", pw), err, btn));
    }
    await load();
  }

  // ------------------------------------------------------------ Zugangspunkt
  async function pageAp(_, tok) {
    app.append(header("WLAN „Tobias“", "Notweg ohne Heimnetz · 192.168.4.1", { back: true, page: true }));
    var pw = await getApPass();
    if (!alive(tok)) return;
    var shown = false, pwEl = h("b", { class: "code", style: "font-size:20px" }, "••••••••");
    var qrBox = h("div", { class: "center mt" });
    function wifiQr() {
      qrBox.replaceChildren();
      if (!window.TGQR || !pw) return;
      var esc = function (s) { return s.replace(/([\\;,:"])/g, "\\$1"); };
      qrBox.append(h("div", { class: "qr" }, TGQR.canvas("WIFI:T:WPA;S:" + esc("Tobias") + ";P:" + esc(pw) + ";;", 220)),
        h("p", { class: "hint" }, "Mit der Handy-Kamera scannen, um sich mit „Tobias“ zu verbinden."));
    }
    var p1 = h("input", { class: "in", maxlength: "63", autocapitalize: "off", autocomplete: "off", spellcheck: "false" });
    var err = h("div", { class: "err" }), save = h("button", { class: "btn pri" }, "Passwort ändern");
    save.addEventListener("click", async function () {
      var v = p1.value;
      if (v.length < 8 || v.length > 63 || /[^\x20-\x7e]/.test(v)) { err.textContent = "8 bis 63 Zeichen, keine Umlaute."; return; }
      if (!(await confirmSheet("Passwort ändern?", "Beide ESP32 starten ihr WLAN „Tobias“ mit dem neuen Passwort neu. Alle Handys, die darüber verbunden sind, müssen das neue Passwort eingeben.", "Ändern", false))) return;
      busy(save, async function () {
        var r = await api.sealed("/api/adm/ap-set", { p: v });
        if (r.ok) { S.apPass = v; pw = v; toast("Neues Passwort aktiv", "good"); p1.value = ""; if (shown) { pwEl.textContent = v; wifiQr(); } }
        else err.textContent = r.msg || "Fehler";
      });
    });
    app.append(h("div", { class: "card" }, h("div", { class: "kv" }, h("span", null, "WLAN-Name"), h("b", null, "Tobias")),
      h("div", { class: "kv" }, h("span", null, "Passwort"), pwEl),
      h("button", { class: "btn mt", onclick: function () { shown = !shown; pwEl.textContent = shown ? pw : "••••••••"; if (shown) wifiQr(); else qrBox.replaceChildren(); } }, ic("qr"), "Passwort & QR-Code zeigen"), qrBox),
      h("div", { class: "card" }, h("h3", null, "Neues Passwort"), h("div", { class: "row" }, p1, h("button", { class: "btn sm", style: "flex:none", onclick: function () { p1.value = randomPass(); } }, "Vorschlag")), err, save),
      h("p", { class: "hint" }, "Das WLAN „Tobias“ ist immer an – auch wenn das Heimnetz ausfällt. Beide ESP32 senden es mit demselben Namen und Passwort; das Handy nimmt automatisch den stärkeren."));
  }

  // ------------------------------------------------------------ Funk / Kopplung
  async function pageLink(_, tok) {
    app.append(connBar() || "", header("Funk & Kopplung", "ESP-NOW zwischen Nr. 1 und Nr. 2", { back: true, page: true }));
    var box = h("div");
    app.append(box);
    var l = null, pairing = false;
    async function load() { var r = await api.call("/api/adm/link"); if (alive(tok) && r.ok) { l = r; draw(); } return r; }
    function kv(k, v) { return h("div", { class: "kv" }, h("span", null, k), h("b", null, v)); }
    function draw() {
      var p = l.node;
      var st = l.pair.act ? (l.pair.st === 2 ? "Gekoppelt – übertrage Einstellungen …" : "Suche ESP32 Nr. " + p + " … noch " + l.pair.rem + " s") : null;
      fill(box,
        st ? h("div", { class: "banner warn" }, h("div", { class: "bi", html: '<span class="spin"></span>' }), h("div", null, st, h("small", null, "Nr. " + p + " muss eingeschaltet sein (frisch geflasht oder im Wartungsmodus)."))) : null,
        !l.pair.act && l.pair.st === 3 ? h("div", { class: "banner bad" }, h("div", { class: "bi", html: IC.x }), h("div", null, "Kein Partner gefunden", h("small", null, "Ist Nr. " + p + " an? Bereits gekoppelt? Dann dort BOOT-Taste 3 s drücken und nochmal versuchen."))) : null,
        h("div", { class: "card" }, h("h3", null, "ESP32 Nr. " + p),
          kv("Kopplung", l.paired ? "gekoppelt" : "nicht gekoppelt"),
          l.paired ? kv("Verbindung", l.on ? "verbunden" : "nicht erreichbar") : null,
          l.paired && l.on ? kv("Signal", l.rssi + " dBm · " + (l.rssi >= -70 ? "gut" : l.rssi >= -82 ? "mittel" : "schwach")) : null,
          l.paired && l.on && l.lr !== undefined ? kv("Funkmodus", l.lr ? "Long Range (250 kbit/s)" : "Normal (1 Mbit/s)") : null,
          l.paired ? kv("Prüfcode", l.code) : null,
          l.paired ? kv("MAC Nr. " + p, l.mac) : null,
          kv("MAC Nr. " + l.me + " (dieser)", l.myMac),
          kv("Funkkanal", String(l.ch)),
          l.on ? kv("Firmware Nr. " + p, "V" + l.v) : null,
          l.paired ? kv("Einstellungen", !l.on ? "–" : l.sync ? "abgeglichen" : "gleiche ab …") : null),
        h("div", { class: "actions" },
          h("button", { class: "btn " + (l.paired ? "" : "pri"), disabled: l.pair.act || null, onclick: startPair }, ic("radio"), l.paired ? "Neu koppeln" : "Jetzt koppeln"),
          l.paired ? h("button", { class: "btn dng", onclick: async function () {
            if (!(await confirmSheet("Kopplung lösen?", "Die Tore von Nr. " + p + " sind dann über diesen ESP32 nicht mehr bedienbar, bis du neu koppelst.", "Lösen", true))) return;
            var r = await api.call("/api/adm/unpair", {});
            if (r.ok) { toast("Kopplung gelöst"); load(); }
          } }, "Kopplung lösen") : null),
        h("p", { class: "hint" }, "Der Prüfcode muss auf beiden ESP32 gleich sein. Die Funkverbindung ist verschlüsselt und gegen Wiederholung geschützt. Ein frisch geflashter ESP32 übernimmt beim Koppeln alle Einstellungen – Geräte, PINs, WLAN."));
    }
    async function startPair() {
      var r = await api.call("/api/adm/pair", {});
      if (!r.ok) { toast(r.msg || "Fehler", "bad"); return; }
      pairing = true;
      var told = false;
      for (var i = 0; i < 150 && alive(tok); i++) {
        await load();
        if (l && l.paired && l.on && l.pair.st === 2 && !told) { told = true; toast("Gekoppelt mit Nr. " + l.node + " · Prüfcode " + l.code, "good"); }
        if (l && !l.pair.act && (told || l.pair.st === 3)) break;
        await new Promise(function (res) { setTimeout(res, 1000); });
      }
      pairing = false;
      fastPoll();
    }
    await load();
    (async function refresh() {
      while (alive(tok)) { await new Promise(function (r) { setTimeout(r, 3000); }); if (!pairing && alive(tok)) await load(); }
    })();
  }

  // ------------------------------------------------------------ Uhrzeit
  function pageTime(_, tok) {
    var esp = h("b"), phone = h("b");
    function upd() {
      if (!alive(tok)) return;
      esp.textContent = S.st && S.st.t ? fmtDT(S.st.t) : "nicht gestellt";
      phone.textContent = fmtDT(Date.now() / 1000);
      setTimeout(upd, 1000);
    }
    app.append(header("Uhrzeit", null, { back: true, page: true }),
      h("div", { class: "card" }, h("div", { class: "kv" }, h("span", null, "ESP32"), esp), h("div", { class: "kv" }, h("span", null, "Dieses Handy"), phone)),
      h("button", { class: "btn pri", onclick: function (e) { busy(e.currentTarget, setClock); } }, ic("clock"), "Uhr vom Handy übernehmen"),
      h("p", { class: "hint" }, "Mit Heimnetz holt sich der ESP32 die Zeit selbst aus dem Internet (Sommer-/Winterzeit automatisch). Nr. 2 übernimmt die Uhrzeit von Nr. 1 über Funk. Ohne gültige Uhr sind Handys mit Zeitfenster oder Ablaufdatum gesperrt."));
    upd();
  }

  // ------------------------------------------------------------ Update
  // ---------------------------------------------------- Fernzugriff übers Internet
  var REMOTE_URL = "https://lukpiesch-droid.github.io/tobis-garagen/fern/";
  function b64url(str) {
    var u = new TextEncoder().encode(str), bin = "";
    for (var i = 0; i < u.length; i++) bin += String.fromCharCode(u[i]);
    return btoa(bin).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
  }
  // In der Android-App: Fernzugriff-Link still speichern, sobald dieses Handy freigegeben ist –
  // dann wechselt die App unterwegs von selbst übers Internet.
  async function autoSaveRemote() {
    if (S.remSaved || window.TG_REMOTE || !(window.TobiApp && TobiApp.saveRemote) || !S.st || !S.st.me || !S.st.me.rem) return;
    if (S.st.node !== 1) return;
    S.remSaved = true;
    var r = await api.call("/api/remote-link", {});
    if (!r.ok) { S.remSaved = false; return; }
    var c = api.creds();
    try { TobiApp.saveRemote(REMOTE_URL + "#" + b64url(JSON.stringify({ h: r.h, port: r.port, u: r.u, pw: r.pw, s: r.s, n: r.n, cred: c }))); } catch (e) {}
  }
  async function sheetRemoteLink() {
    var r = await api.call("/api/remote-link", {});
    if (!r.ok) { toast(r.msg || "Fehler", "bad"); return; }
    var c = api.creds();
    var link = REMOTE_URL + "#" + b64url(JSON.stringify({ h: r.h, port: r.port, u: r.u, pw: r.pw, s: r.s, n: r.n, cred: c }));
    var qr = window.TGQR ? h("div", { class: "qr center" }, TGQR.canvas(link, 230)) : null;
    var savedInApp = false;
    if (window.TobiApp && TobiApp.saveRemote) { try { TobiApp.saveRemote(link); savedInApp = true; } catch (e) {} }
    function open(u) { if (window.TobiApp && TobiApp.openUrl) TobiApp.openUrl(u); else window.open(u, "_blank"); }
    openSheet(h("div", null, h("h2", null, "Fernzugriff auf diesem Handy"),
      h("p", null, "Dieser Link enthält deine Anmeldung von diesem Handy. Öffne ihn im Browser (Chrome/Safari) und leg ihn auf den Startbildschirm – dann schaltest du die Tore auch von unterwegs."),
      savedInApp ? h("p", { style: "color:#86efac" }, "In der App gespeichert: Ist „Tobias“ nicht in Reichweite, bietet die App „Über Internet öffnen“ an.") : null,
      h("p", { class: "hint" }, "Nicht weitergeben: wer den Link hat, ist als „" + (c ? c.name : "") + "“ angemeldet. Für andere Personen: deren Handy freigeben, sie öffnen den Link auf ihrem eigenen Handy."),
      qr,
      h("div", { class: "actions" },
        h("button", { class: "btn pri", onclick: function () { open(link); } }, ic("cloud"), "Im Browser öffnen"),
        h("button", { class: "btn", onclick: function () { copyText(link); } }, ic("copy"), "Link kopieren"))));
  }
  async function pageRemote(_, tok) {
    app.append(connBar() || "", header("Fernzugriff", "Tore übers Internet bedienen", { back: true, page: true }));
    var stBox = h("div"), formBox = h("div");
    app.append(stBox, formBox);
    var cfg = null, formNode = 0;
    var stTxt = ["Aus", "Verbindet …", "Verbunden", "Fehler"];
    async function load() { var r = await api.call("/api/adm/remote"); if (alive(tok) && r.ok) { cfg = r; drawStatus(); if (formNode !== cfg.node) drawForm(); } return r; }
    function drawStatus() {
      if (cfg.node !== 1) {
        var inApp = !!(window.TobiApp && TobiApp.connectTo);
        fill(stBox, h("div", { class: "card" }, h("h3", null, "Mit ESP Haupttor verbinden"),
          h("p", null, "Der Fernzugriff wird auf ESP Haupttor (Nr. 1) eingerichtet. Du bist gerade mit ESP 3 Tore verbunden."),
          inApp ? h("button", { class: "btn pri", onclick: function () { toast("Verbinde mit ESP Haupttor …"); try { TobiApp.connectTo("1"); } catch (e) {} } }, ic("wifi"), "Mit ESP Haupttor verbinden")
            : h("p", { class: "hint" }, "Im Browser geht der gezielte Wechsel nicht – näher zu ESP Haupttor gehen oder die Android-App benutzen.")));
        return;
      }
      fill(stBox, h("div", { class: "card" }, h("h3", null, "Status"),
        h("div", { class: "kv" }, h("span", null, "Verbunden mit"), h("b", null, "ESP Haupttor")),
        h("div", { class: "kv" }, h("span", null, "Heim-WLAN"), h("b", null, cfg.sta ? "verbunden" : "nicht verbunden")),
        h("div", { class: "kv" }, h("span", null, "Broker"), h("b", { style: cfg.st === 2 ? "color:#86efac" : cfg.st === 3 ? "color:#fca5a5" : "" }, cfg.on ? stTxt[cfg.st] || "–" : "Aus")),
        cfg.msg ? h("p", { class: "hint" }, cfg.msg) : null,
        !cfg.sta ? h("p", { class: "hint" }, "Ohne Heim-WLAN kein Internet: zuerst unter „WLAN & Heimnetz“ dein Router-WLAN eintragen.") : null));
    }
    function drawForm() {
      formNode = cfg.node;
      if (cfg.node !== 1) { formBox.replaceChildren(); return; }
      var on = toggle("Fernzugriff einschalten", "ESP Haupttor verbindet sich über dein Heim-WLAN mit dem Broker.", cfg.on, null);
      var user = h("input", { class: "in", value: cfg.user || "garage", autocapitalize: "off", autocomplete: "off", spellcheck: "false" });
      var pass = h("input", { class: "in", type: "password", placeholder: cfg.hasPass ? "gespeichert – leer lassen = unverändert" : "Passwort", autocomplete: "new-password" });
      var save = h("button", { class: "btn pri" }, "Speichern");
      save.addEventListener("click", function () {
        busy(save, async function () {
          var x = await api.call("/api/adm/remote-set", { on: on.value ? 1 : 0, user: user.value.trim(), pass: pass.value });
          if (x.ok) { cfg = x; pass.value = ""; pass.placeholder = cfg.hasPass ? "gespeichert – leer lassen = unverändert" : "Passwort"; on.set(cfg.on); toast(cfg.on ? "Gespeichert – Fernzugriff ist eingeschaltet" : "Gespeichert – Fernzugriff ist aus", "good"); drawStatus(); }
          else toast(x.msg || "Fehler", "bad");
        });
      });
      fill(formBox,
        h("div", { class: "card" }, h("h3", null, "Einstellungen"), on,
          field("Broker-Benutzer", user), field("Broker-Passwort", pass),
          h("p", { class: "hint" }, "Erst Schalter einschalten, Passwort eintragen, dann „Speichern“. Broker: " + cfg.host + " (EMQX, verschlüsselt)." + (cfg.sys ? " Anlagen-ID " + cfg.sys + "." : "")), save),
        h("div", { class: "card" }, h("h3", null, "Wer darf?"),
          h("p", null, "Freigabe pro Gerät unter „Benutzerrechte & Zeiten“ → Schalter „Fernzugriff übers Internet“. Freigegebene Geräte finden dann in den Einstellungen „Fernzugriff auf diesem Handy“ mit ihrem persönlichen Link."),
          h("button", { class: "btn", onclick: function () { go("devices/rights"); } }, "Benutzerrechte öffnen")));
    }
    await load();
    var iv = setInterval(function () { if (!alive(tok)) { clearInterval(iv); return; } load(); }, 5000);
  }


  // ---------------------------------------------------- Android-App: Version & Update
  function inApp() { return !!(window.TobiApp && TobiApp.version); }
  function appVer() { try { return TobiApp.version(); } catch (e) { return "?"; } }
  function appItem() {
    if (!inApp()) return null;
    return item("phones", "", "App „Garage Tobi“", "Version " + appVer() + " · nach Update suchen", sheetAppUpdate);
  }
  function sheetAppUpdate() {
    var res = h("div", { class: "mt" }, h("p", { class: "hint" }, "Suche nach Update …"));
    var dl = h("button", { class: "btn pri", style: "display:none", onclick: function () { try { TobiApp.openUpdate(); } catch (e) {} } }, ic("cloud"), "Update herunterladen");
    var again = h("button", { class: "btn", onclick: check }, "Erneut suchen");
    openSheet(h("div", null, h("h2", null, "App „Garage Tobi“"),
      h("div", { class: "kv" }, h("span", null, "Installiert"), h("b", null, "Version " + appVer())), res,
      h("div", { class: "actions" }, dl, again),
      h("p", { class: "hint" }, "Das Update wird im Browser über dein normales Internet (5G oder Heim-WLAN) geladen. Danach die Datei antippen und installieren – Einstellungen und Anmeldung bleiben erhalten.")));
    function check() {
      fill(res, h("p", { class: "hint" }, "Suche nach Update …"));
      dl.style.display = "none";
      window.tobiAppUpdate = function (r) {
        if (!r || !r.ok) { fill(res, h("p", null, r && r.noNet ? "Kein Internet – bitte mobile Daten oder Heim-WLAN einschalten." : "Update-Suche fehlgeschlagen.")); dl.style.display = ""; return; }
        var newer = r.latestCode > r.curCode;
        fill(res, h("div", { class: "kv" }, h("span", null, "Neueste Version"), h("b", { style: newer ? "color:#86efac" : "" }, r.latest || "–")),
          h("p", null, newer ? "Ein Update ist verfügbar." : "Die App ist aktuell."));
        dl.style.display = newer ? "" : "none";
      };
      try { TobiApp.checkUpdate(); } catch (e) { fill(res, h("p", null, "Update-Suche nicht möglich.")); }
    }
    check();
  }

  // Auswahl, mit welchem ESP32 das Handy verbunden ist (nur in der Android-App umschaltbar)
  function espPicker() {
    var my = (S.st && S.st.node) || (S.hello && S.hello.node);
    var inApp = !!(window.TobiApp && TobiApp.connectTo);
    var pin = inApp && TobiApp.pinned ? String(TobiApp.pinned()) : "0";
    var card = h("div", { class: "card" }, h("h3", null, "Verbunden mit"),
      h("p", null, my === 1 ? "ESP Haupttor (Nr. 1)" : my === 2 ? "ESP 3 Tore (Nr. 2)" : "–"));
    if (!inApp) {
      card.append(h("p", { class: "hint" }, "Gezielt wählen geht nur in der Android-App „Garage Tobi“. Im Browser entscheidet das Handy selbst. Ein Update über Internet erreicht beide ESP32 von hier aus."));
      return card;
    }
    var ch = chips([{ t: "Automatisch", v: "0" }, { t: "ESP Haupttor", v: "1" }, { t: "ESP 3 Tore", v: "2" }], pin, false, function (v) {
      toast(v === "0" ? "Verbinde automatisch …" : "Verbinde mit " + (v === "1" ? "ESP Haupttor" : "ESP 3 Tore") + " …");
      try { TobiApp.connectTo(v); } catch (e) {}
    });
    card.append(ch, h("p", { class: "hint" }, "Für ein Update per Datei verbindest du dich mit dem ESP32, der das Update bekommen soll. Danach am besten wieder „Automatisch“ wählen."));
    return card;
  }

  async function pageOta(_, tok) {
    app.append(connBar() || "", header("Firmware-Update", null, { back: true, page: true }));
    app.append(espPicker());
    var box = h("div");
    app.append(box);
    var o = null, watching = false;
    async function load() { var r = await api.call("/api/adm/ota"); if (alive(tok) && r.ok) { o = r; draw(); } return r; }
    var stTxt = ["bereit", "prüft …", "lädt …", "fertig – startet neu", "Fehler"];
    function nodeCard(n, label) {
      var newer = o.man.ok && vnum(o.man.v) > vnum(n.v);
      return h("div", { class: "card" }, h("h3", null, "ESP32 Nr. " + n.n + " " + label),
        h("div", { class: "kv" }, h("span", null, "Installiert"), h("b", null, n.v ? "V" + n.v : "–")),
        n.on === false ? h("p", null, "Nicht erreichbar.") : h("div", { class: "kv" }, h("span", null, "Status"), h("b", null, (stTxt[n.st] || "") + (n.msg && n.st === 4 ? " · " + n.msg : ""))),
        n.st === 2 ? h("div", { class: "bar" }, h("i", { style: "width:" + n.pct + "%" })) : null,
        newer && n.on !== false && n.st !== 2 ? h("button", { class: "btn grn mt", onclick: function () { start(n.n); } }, ic("cloud"), "V" + o.man.v + " installieren") : null);
    }
    function draw() {
      var me = o.me, pr = o.peer;
      fill(box,
        h("div", { class: "card" }, h("h3", null, "Neueste Version"),
          o.man.ok ? [h("div", { class: "kv" }, h("span", null, "Version"), h("b", null, "V" + o.man.v + (o.man.date ? " · " + o.man.date : ""))), o.man.notes ? h("p", { class: "mt" }, o.man.notes) : null]
            : h("p", null, me.st === 1 ? "Prüfe GitHub …" : me.st === 4 ? me.msg : "Noch nicht geprüft."),
          h("button", { class: "btn mt", onclick: function (e) { busy(e.currentTarget, async function () { await api.call("/api/adm/ota-check", {}); watch(); }); } }, ic("cloud"), "Nach Updates suchen"),
          o.man.ok && pr.on && vnum(o.man.v) > vnum(me.v) && vnum(o.man.v) > vnum(pr.v) ? h("button", { class: "btn pri mt", onclick: function () { start(0); } }, "Beide aktualisieren") : null),
        nodeCard({ n: me.n, v: me.v, st: me.st, pct: me.pct, msg: me.msg }, "(dieser)"),
        nodeCard({ n: pr.n, v: pr.v, st: pr.st, pct: pr.pct, on: pr.on }, ""),
        h("div", { class: "card" }, h("h3", null, "Update per Datei"),
          h("p", null, "Nur für diesen ESP32 (Nr. " + me.n + "). Datei: tobi-garage-nr" + me.n + "-….bin"),
          fileBtn()),
        h("p", { class: "hint" }, "Updates kommen von github.com/lukpiesch-droid/tobis-garagen über HTTPS und werden per Prüfsumme kontrolliert. Startet die neue Firmware nicht sauber, springt der ESP32 automatisch auf die alte zurück."));
    }
    function fileBtn() {
      var inp = h("input", { type: "file", accept: ".bin", style: "display:none" });
      var bar = h("div", { class: "bar", style: "display:none" }, h("i"));
      inp.addEventListener("change", async function () {
        var f = inp.files[0];
        if (!f) return;
        if (!(await confirmSheet("Datei installieren?", f.name + " (" + Math.round(f.size / 1024) + " KB) auf ESP32 Nr. " + o.me.n + " installieren? Er startet danach neu.", "Installieren"))) return;
        var buf = new Uint8Array(await f.arrayBuffer());
        bar.style.display = "";
        var r = await api.upload(buf, function (p) { bar.firstChild.style.width = Math.round(p * 100) + "%"; });
        if (r.ok) toast("Installiert – ESP32 startet neu", "good"); else toast(r.msg || "Update fehlgeschlagen", "bad");
      });
      // Neueste Datei von GitHub: in der App direkt laden & aufspielen, im Browser Link zum Herunterladen
      var gh = null, url = "https://lukpiesch-droid.github.io/tobis-garagen/firmware/" + (o.man.ok && o.man.v ? "tobi-garage-nr" + o.me.n + "-" + o.man.v + ".bin" : "");
      if (window.TobiApp && TobiApp.fetchFirmware) {
        gh = h("button", { class: "btn grn" }, ic("cloud"), "Neueste von GitHub laden und aufspielen");
        gh.addEventListener("click", function () {
          gh.disabled = true;
          var old = gh.textContent;
          gh.textContent = "Lade von GitHub …";
          window.tobiFw = async function (r) {
            gh.disabled = false;
            gh.textContent = old;
            if (!r || !r.ok) { toast(r && r.noNet ? "Kein Internet – mobile Daten oder Heim-WLAN einschalten" : "Download fehlgeschlagen" + (r && r.msg ? ": " + r.msg : ""), "bad"); return; }
            if (!(await confirmSheet("V" + r.v + " installieren?", r.name + " von GitHub (Prüfsumme ok) auf ESP32 Nr. " + o.me.n + " installieren? Er startet danach neu." + (r.notes ? "\n\nNeu: " + r.notes : ""), "Installieren"))) return;
            var bin = atob(r.b64), buf = new Uint8Array(bin.length);
            for (var i = 0; i < bin.length; i++) buf[i] = bin.charCodeAt(i);
            bar.style.display = "";
            var x = await api.upload(buf, function (p) { bar.firstChild.style.width = Math.round(p * 100) + "%"; });
            if (x.ok) toast("Installiert – ESP32 startet neu", "good"); else toast(x.msg || "Update fehlgeschlagen", "bad");
          };
          try { TobiApp.fetchFirmware(String(o.me.n)); } catch (e) { gh.disabled = false; gh.textContent = old; }
        });
      } else {
        gh = o.man.ok && o.man.v ? h("a", { class: "btn", href: url, target: "_blank", rel: "noopener" }, ic("cloud"), "Neueste Datei bei GitHub (V" + o.man.v + ")")
          : h("a", { class: "btn", href: "https://lukpiesch-droid.github.io/tobis-garagen/#files", target: "_blank", rel: "noopener" }, ic("cloud"), "Neueste Datei bei GitHub");
      }
      return h("div", null, inp, gh ? h("div", { style: "margin-bottom:10px" }, gh) : null,
        h("button", { class: "btn", onclick: function () { inp.click(); } }, "Datei wählen …"),
        !window.TobiApp && gh ? h("p", { class: "hint" }, "Erst mit Internet herunterladen, dann hier „Datei wählen …“ – die Datei liegt im Download-Ordner.") : null, bar);
    }
    function vnum(v) { var p = String(v || "0").split("."); return (+p[0] || 0) * 1e6 + (+p[1] || 0) * 1e3 + (+p[2] || 0); }
    async function start(node) {
      var txt = node === 0 ? "Beide ESP32 laden V" + o.man.v + " und starten neu. Die Tore sind dabei ca. 1 Minute nicht bedienbar." : "ESP32 Nr. " + node + " lädt V" + o.man.v + " und startet neu.";
      if (!(await confirmSheet("Update installieren?", txt, "Installieren"))) return;
      var r = await api.call("/api/adm/ota-go", { node: node });
      if (r.ok) { toast("Update läuft …", "good"); watch(); } else toast(r.msg || "Fehler", "bad");
    }
    async function watch() {
      if (watching) return;
      watching = true;
      for (var i = 0; i < 200 && alive(tok); i++) {
        await new Promise(function (r) { setTimeout(r, 1500); });
        var r = await load();
        if (r.ok && o.me.st !== 1 && o.me.st !== 2 && o.peer.st !== 2) break;
      }
      watching = false;
    }
    await load();
  }

  // ------------------------------------------------------------ Protokoll
  async function pageLog(_, tok) {
    app.append(header("Protokoll", null, { back: true, page: true }));
    var filter = "all", items = [], total = 0;
    var listBox = h("div", { class: "card", style: "padding-top:6px" });
    var more = h("button", { class: "btn mt" }, "Ältere laden");
    var fc = chips([{ t: "Alle", v: "all" }, { t: "Tore", v: "gate" }, { t: "Anmeldungen", v: "login" }, { t: "System", v: "sys" }], "all", false, function (v) { filter = v; draw(); });
    app.append(fc, h("div", { class: "mt" }), listBox, more);
    var icMap = { 1: ["door", "g"], 2: ["timer", ""], 3: ["radio", "p"], 4: ["spark", "g"], 5: ["user", ""], 6: ["lock", "r"], 7: ["phones", ""], 8: ["gear", ""], 9: ["power", "a"], 10: ["timer", "a"] };
    function cls(t) { return t === 1 || t === 2 || t === 3 || t === 4 || t === 10 ? "gate" : t === 5 || t === 6 ? "login" : "sys"; }
    function draw() {
      listBox.replaceChildren();
      var day = "";
      var shown = items.filter(function (e) { return filter === "all" || cls(e.ty) === filter; });
      shown.forEach(function (e) {
        var d = e.t ? fmtDate(e.t) : "Ohne Uhrzeit";
        if (d !== day) { day = d; listBox.append(h("div", { class: "day" }, d)); }
        var im = icMap[e.ty] || ["info", ""];
        var what = e.g >= 0 ? gateName(e.g) + " " + e.x : e.x;
        listBox.append(h("div", { class: "ev" }, h("div", { class: "ei " + im[1], html: IC[im[0]] }),
          h("div", { class: "et" }, h("b", null, e.w || "–"), " · ", what,
            h("small", null, (e.t ? fmtTime(e.t) : "nach " + fmtDur(e.up) + " Laufzeit") + " · Nr. " + e.nd))));
      });
      if (!shown.length) listBox.append(h("p", null, "Keine Einträge."));
      more.style.display = items.length < total ? "" : "none";
    }
    async function load() {
      var r = await api.call("/api/adm/log", { off: items.length, n: window.TG_REMOTE ? 20 : 60 });
      if (!alive(tok)) return;
      if (r.ok) { items = items.concat(r.items); total = r.total; draw(); } else toast(r.msg || "Fehler (" + (r.err || "?") + (r.status ? ", " + r.status : "") + ")", "bad");
    }
    more.addEventListener("click", function () { busy(more, load); });
    await load();
  }

  // ------------------------------------------------------------ System & Info
  function pageSystem() {
    var st = S.st;
    async function reboot(node, btn) {
      if (!(await confirmSheet("Neustart?", node === 0 ? "Beide ESP32 starten neu (ca. 15 s)." : "ESP32 Nr. " + node + " startet neu (ca. 15 s).", "Neustart"))) return;
      var r = await api.call("/api/adm/reboot", { node: node });
      toast(r.ok ? "Neustart …" : (r.msg || "Fehler"), r.ok ? "good" : "bad");
    }
    var conf = h("input", { class: "in", placeholder: "RESET eintippen", autocapitalize: "characters" });
    app.append(header("Neustart & Reset", null, { back: true, page: true }),
      h("div", { class: "card" }, h("h3", null, "Neustart"),
        h("div", { class: "actions" },
          h("button", { class: "btn", onclick: function () { reboot(1); } }, "ESP32 Nr. 1 neu starten"),
          h("button", { class: "btn", onclick: function () { reboot(2); } }, "ESP32 Nr. 2 neu starten"),
          h("button", { class: "btn", onclick: function () { reboot(0); } }, "Beide neu starten"))),
      h("div", { class: "card" }, h("h3", null, "BOOT-Taste am ESP32"),
        h("p", null, "3 Sekunden halten: Wartungsmodus für 10 Minuten – Admin-PIN neu setzen und neu koppeln sind dann ohne Anmeldung möglich."),
        h("p", null, "10 Sekunden halten: Werkseinstellungen (alles gelöscht).")),
      h("div", { class: "card" }, h("h3", null, "Werkseinstellungen (Nr. " + (st ? st.node : "") + ")"),
        h("p", null, "Löscht auf diesem ESP32 alle Geräte, PINs, Codes, WLAN und die Kopplung. Danach Ersteinrichtung oder neu koppeln."),
        conf, h("button", { class: "btn dng mt", onclick: async function () {
          if (conf.value.trim() !== "RESET") { toast("Bitte RESET eintippen", "bad"); return; }
          var r = await api.call("/api/adm/factory", { confirm: "RESET" });
          if (r.ok) { api.clearCreds(); S.st = null; toast("Zurückgesetzt – startet neu", "good"); setTimeout(function () { location.hash = ""; location.reload(); }, 4000); }
          else toast(r.msg || "Fehler", "bad");
        } }, "Auf Werkseinstellungen zurücksetzen")));
  }
  function pageInfo() {
    var st = S.st, hh = S.hello;
    function kv(k, v) { return h("div", { class: "kv" }, h("span", null, k), h("b", null, v)); }
    var nodes = st ? st.nodes : [];
    app.append(header("Info", null, { back: true, page: true }),
      h("div", { class: "card" }, h("h3", null, "Garage Tobi"),
        kv("Verbunden mit", "ESP32 Nr. " + hh.node), kv("Firmware", "V" + hh.v), inApp() ? kv("App", appVer()) : null, kv("Adresse", location.host),
        kv("Uhr", hh.t ? fmtDT(hh.t) : "nicht gestellt")),
      nodes.map(function (n) {
        return h("div", { class: "card" }, h("h3", null, "ESP32 Nr. " + n.n + (n.me ? " (dieser)" : "")),
          kv("Status", n.on ? "online" : "nicht erreichbar"), n.on ? kv("Firmware", "V" + n.v) : null,
          n.on ? kv("Laufzeit", fmtDur(n.up)) : null, n.ip ? kv("Heimnetz", n.ip) : null);
      }),
      h("div", { class: "card" }, h("p", null, "Updates, Installation per USB und Anleitung: lukpiesch-droid.github.io/tobis-garagen"),
        h("a", { class: "btn", href: "https://lukpiesch-droid.github.io/tobis-garagen/", target: "_blank", rel: "noopener" }, "Projektseite öffnen")));
  }

  var PAGES = { "": pageHome, settings: pageSettings, me: pageMe, prefs: pagePrefs, devices: pageDevices, device: pageDevice,
    autoclose: pageAutoClose, remote: pageRemote, codes: pageCodes, pins: pagePins, gates: pageGates, wifi: pageWifi, ap: pageAp, link: pageLink,
    time: pageTime, ota: pageOta, log: pageLog, system: pageSystem, info: pageInfo };

  // ------------------------------------------------------------ Start
  (function importCreds() {
    var m = /[#&]tg=([^&]+)/.exec(location.hash);
    if (!m) return;
    try {
      var c = JSON.parse(atob(decodeURIComponent(m[1])));
      if (c && c.id && c.key) { api.saveCreds(c); store.set("tg.lastname", c.name || ""); }
    } catch (e) {}
    history.replaceState(null, "", location.pathname + "#/");
  })();
  window.addEventListener("hashchange", render);
  render();
  poll();
})();

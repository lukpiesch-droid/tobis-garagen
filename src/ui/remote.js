// Garage Tobi – Fernzugriff: gleiche Oberfläche, Anfragen laufen über MQTT (EMQX) statt HTTP.
// Nur in fern/index.html (GitHub Pages) enthalten. Der persönliche Link (#...) bringt
// Broker-Zugang und die Anmeldung dieses Handys mit; danach liegt beides im Browser-Speicher.
(function () {
  "use strict";
  var ls = null;
  try { ls = window.localStorage; } catch (e) {}
  function b64dec(s) {
    s = s.replace(/-/g, "+").replace(/_/g, "/");
    while (s.length % 4) s += "=";
    var bin = atob(s), u = new Uint8Array(bin.length);
    for (var i = 0; i < bin.length; i++) u[i] = bin.charCodeAt(i);
    return new TextDecoder().decode(u);
  }
  if (ls && location.hash.length > 8) {
    try {
      var d = JSON.parse(b64dec(location.hash.slice(1)));
      if (d && d.s && d.cred) {
        ls.setItem("tg.remote", JSON.stringify({ h: d.h, port: d.port, u: d.u, pw: d.pw, s: d.s, n: d.n }));
        ls.setItem("tg.cred", JSON.stringify(d.cred));
      }
    } catch (e) {}
    try { history.replaceState(null, "", location.pathname + location.search); } catch (e) {}
  }
  var R = null;
  try { R = JSON.parse((ls && ls.getItem("tg.remote")) || "null"); } catch (e) {}
  window.TG_REMOTE = R || { none: true };

  var P = TGClient.prototype;
  if (!R) {
    P.raw = async function () { return { ok: 0, err: "net", msg: "Bitte den persönlichen Fernzugriff-Link aus der App öffnen (Einstellungen → Fernzugriff auf diesem Handy)", status: 0 }; };
    return;
  }
  var cid = ls.getItem("tg.cid");
  if (!cid) { cid = "p" + Math.random().toString(36).slice(2, 12); ls.setItem("tg.cid", cid); }
  // Jede offene Seite (Tab, Startbildschirm, App) bekommt eine eigene Kennung beim Broker.
  // Gleiche Kennung in zwei Fenstern -> der Broker wirft sie abwechselnd raus (kurze Aussetzer).
  cid = cid + Math.random().toString(36).slice(2, 6);
  var cli = null, ready = null, seq = 1, wait = {};
  var tq = "tobigarage/" + R.s + "/q", ta = "tobigarage/" + R.s + "/a/" + cid;
  // Kurz getrennt (Handy wechselt Netz, Broker-Neustart): bis zu 6 s auf die Wiederverbindung warten
  function whenConnected(ms) {
    if (cli && cli.connected) return Promise.resolve(true);
    return new Promise(function (r) {
      var done = false, t = setTimeout(function () { if (!done) { done = true; r(false); } }, ms);
      cli.once("connect", function () { if (!done) { done = true; clearTimeout(t); setTimeout(function () { r(true); }, 150); } });
    });
  }

  function connect() {
    if (ready) return ready;
    ready = new Promise(function (res) {
      cli = mqtt.connect("wss://" + R.h + ":" + R.port + "/mqtt", {
        username: R.u, password: R.pw, clientId: "tobigarage-" + R.s + "-" + cid,
        reconnectPeriod: 3000, connectTimeout: 8000, clean: true, keepalive: 30
      });
      cli.on("connect", function () { cli.subscribe(ta, { qos: 0 }, function () { res(true); }); });
      cli.on("message", function (t, m) {
        try {
          var a = JSON.parse(new TextDecoder().decode(m));
          var w = wait[a.i];
          if (w) { delete wait[a.i]; w(a); }
        } catch (e) {}
      });
      cli.on("error", function () {});
    });
    return ready;
  }
  function timeout(ms) { return new Promise(function (r) { setTimeout(function () { r(false); }, ms); }); }

  // Ohne Internet (z. B. direkt im WLAN „Tobias“): Knopf zur lokalen Seite anbieten
  var localBtn = null;
  function showLocal(on) {
    if (window.TobiApp) return;  // die App schaltet selbst um
    if (on && !localBtn) {
      localBtn = document.createElement("a");
      localBtn.href = "http://192.168.4.1/";
      localBtn.className = "btn pri";
      localBtn.style.cssText = "position:fixed;left:50%;transform:translateX(-50%);bottom:calc(20px + env(safe-area-inset-bottom));width:min(92vw,480px);z-index:90;box-shadow:0 14px 40px rgba(0,0,0,.6)";
      localBtn.innerHTML = '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"><path d="M2 8.5a15 15 0 0 1 20 0M5 12a10 10 0 0 1 14 0M8.5 15.5a5 5 0 0 1 7 0"/><circle cx="12" cy="19" r="1.2" fill="currentColor"/></svg><span>Direkt über WLAN „Tobias“ öffnen</span>';
      document.body.appendChild(localBtn);
    } else if (!on && localBtn) { localBtn.remove(); localBtn = null; }
  }
  var netFail = 0;
  function noNet(msg) { if (++netFail >= 2) showLocal(true); return { ok: 0, err: "net", msg: msg, status: 0 }; }
  P.raw = async function (path, body, headers) {
    if (typeof mqtt === "undefined") return noNet("Keine Internetverbindung");
    var ok = await Promise.race([connect(), timeout(9000)]);
    if (ok && !cli.connected) ok = await whenConnected(6000);
    if (!ok || !cli.connected) return noNet("Keine Verbindung zum Internet-Broker");
    netFail = 0; showLocal(false);
    var i = seq++;
    headers = headers || {};
    var msg = {
      c: cid, i: i, m: body === undefined ? "GET" : "POST", p: path,
      b: body === undefined ? "" : typeof body === "string" ? body : JSON.stringify(body),
      h: { id: headers["X-Tg-Id"], ctr: headers["X-Tg-Ctr"], mac: headers["X-Tg-Mac"], boot: headers["X-Tg-Boot"] }
    };
    var a = await new Promise(function (res) {
      wait[i] = res;
      cli.publish(tq, JSON.stringify(msg), { qos: 0 });
      setTimeout(function () { if (wait[i]) { delete wait[i]; res(null); } }, 9000);
    });
    if (!a) return { ok: 0, err: "net", msg: "ESP Haupttor antwortet nicht – ist er im Heim-WLAN und online?", status: 0 };
    var j;
    try { j = JSON.parse(a.b); } catch (e) { j = { ok: 0, err: "bad", msg: "Ungültige Antwort" }; }
    j.status = a.s;
    return j;
  };
  P.upload = async function () { return { ok: 0, msg: "Update per Datei geht nur im WLAN „Tobias“" }; };
})();
// Seite auch ohne Internet öffnen können (dann mit Knopf zur lokalen Seite)
if ("serviceWorker" in navigator && location.protocol === "https:" && !window.TobiApp) {
  try { navigator.serviceWorker.register("sw.js"); } catch (e) {}
}

// Garage Tobi – Protokoll-Client (Browser und Node-Tests)
var TGClient = (function () {
  "use strict";
  function memStore() {
    var m = {};
    return { get: function (k) { return k in m ? m[k] : null; }, set: function (k, v) { m[k] = String(v); }, del: function (k) { delete m[k]; } };
  }
  function C(base, store) {
    this.base = base || "";
    this.store = store || memStore();
    this.hello = null;
  }
  C.memStore = memStore;
  C.prototype.raw = async function (path, body, headers) {
    var opt = { method: body === undefined ? "GET" : "POST", cache: "no-store", headers: headers || {} };
    if (body !== undefined) { opt.body = typeof body === "string" ? body : JSON.stringify(body); opt.headers["Content-Type"] = "application/json"; }
    var r;
    try { r = await fetch(this.base + path, opt); }
    catch (e) { return { ok: 0, err: "net", msg: "Keine Verbindung zum ESP32", status: 0 }; }
    var j;
    try { j = await r.json(); } catch (e) { j = { ok: 0, err: "bad", msg: "Ungültige Antwort (" + r.status + ")" }; }
    j.status = r.status;
    return j;
  };
  C.prototype.getHello = async function () {
    var h = await this.raw("/api/hello");
    if (h && h.p) this.hello = h;
    return h;
  };
  C.prototype.creds = function () {
    var c = this.store.get("tg.cred");
    try { return c ? JSON.parse(c) : null; } catch (e) { return null; }
  };
  C.prototype.saveCreds = function (c) { this.store.set("tg.cred", JSON.stringify(c)); };
  C.prototype.clearCreds = function () { this.store.del("tg.cred"); };
  C.prototype.nextCtr = function () {
    var last = Number(this.store.get("tg.ctr") || 0);
    var c = Math.max(last + 1, Date.now());
    this.store.set("tg.ctr", String(c));
    return c;
  };
  C.prototype.call = async function (path, body) {
    var c = this.creds();
    if (!c) return { ok: 0, err: "nocred", msg: "Nicht angemeldet", status: 401 };
    if (!this.hello) { var h = await this.getHello(); if (!h.p) return h; }
    var txt = JSON.stringify(body || {}), key = TGC.unhex(c.key), j;
    for (var i = 0; i < 3; i++) {
      var ctr = String(this.nextCtr());
      var mac = TGC.hex(TGC.hmac(key, this.hello.boot + "|" + c.id + "|" + ctr + "|" + path + "|" + txt).subarray(0, 16));
      j = await this.raw(path, txt, { "X-Tg-Id": c.id, "X-Tg-Ctr": ctr, "X-Tg-Mac": mac, "X-Tg-Boot": this.hello.boot });
      if (j.status === 401 && j.err === "boot") { this.hello.boot = j.boot; continue; }
      if (j.status === 401 && j.err === "replay") continue;
      if (j.status === 401 && j.err === "unknown") this.clearCreds();
      break;
    }
    return j;
  };
  // Versiegelte Admin-Anfrage/-Antwort
  C.prototype.sealed = async function (path, obj) {
    var c = this.creds();
    if (!c) return { ok: 0, err: "nocred", msg: "Nicht angemeldet" };
    var key = TGC.unhex(c.key), body = {};
    if (obj) body.box = TGC.hex(TGC.seal(key, JSON.stringify(obj), path));
    var j = await this.call(path, body);
    if (j.ok && j.box) {
      var pt = TGC.open(key, TGC.unhex(j.box), "r:" + path);
      if (!pt) return { ok: 0, err: "box", msg: "Antwort beschädigt" };
      var inner = JSON.parse(new TextDecoder().decode(pt));
      inner.ok = 1;
      return inner;
    }
    return j;
  };
  // Versiegelte Antwort einer normalen Anfrage öffnen
  C.prototype.unbox = function (path, j) {
    if (!j || !j.ok || !j.box) return j;
    var c = this.creds();
    var pt = c && TGC.open(TGC.unhex(c.key), TGC.unhex(j.box), "r:" + path);
    if (!pt) return { ok: 0, err: "box", msg: "Antwort beschädigt" };
    var inner = JSON.parse(new TextDecoder().decode(pt));
    inner.ok = 1;
    return inner;
  };
  function finishLogin(self, r, S, name) {
    if (!r.ok) return r;
    var key = TGC.hmac(S, "tg-dev|" + r.id);
    var sp = TGC.hex(TGC.hmac(key, "tg-ok|" + r.id).subarray(0, 16));
    if (sp !== r.sp) return { ok: 0, err: "spoof", msg: "Antwort des ESP32 nicht echt – Anmeldung abgebrochen" };
    self.saveCreds({ id: r.id, key: TGC.hex(key), name: name, role: r.role });
    return r;
  }
  C.prototype.login = async function (name, pin, code) {
    var h = await this.getHello();
    if (!h.p) return h;
    var kp = TGC.keypair(), S = TGC.x25519(kp.priv, TGC.unhex(h.pub)), cpub = TGC.hex(kp.pub);
    var tr = "login|" + h.boot + "|" + name + "|" + cpub + "|" + h.pub;
    function proof(V) { return TGC.hex(TGC.hmac(TGC.hmac(V, S), tr).subarray(0, 16)); }
    var body = { name: name, cpub: cpub };
    if (code) body.pc = proof(TGC.sha256(TGC.utf8("tg-code|" + code)));
    else {
      body.pa = proof(TGC.pbkdf2(pin, TGC.unhex(h.as), h.it, 32));
      body.pg = proof(TGC.pbkdf2(pin, TGC.unhex(h.gs), h.it, 32));
    }
    var r = await this.raw("/api/login", body);
    return finishLogin(this, r, S, name);
  };
  C.prototype.verifier = function (pin, it) {
    var salt = TGC.rand(16);
    return { s: TGC.hex(salt), v: TGC.hex(TGC.pbkdf2(pin, salt, it, 32)) };
  };
  C.prototype.setup = async function (name, adminPin, guestPin, apPass, sysName) {
    var h = await this.getHello();
    if (!h.p) return h;
    var kp = TGC.keypair(), S = TGC.x25519(kp.priv, TGC.unhex(h.pub)), k = TGC.hmac(S, "tg-setup");
    var a = this.verifier(adminPin, h.it), g = this.verifier(guestPin, h.it);
    var box = TGC.hex(TGC.seal(k, JSON.stringify({ as: a.s, av: a.v, gs: g.s, gv: g.v, ap: apPass, sys: sysName || "Garage" }), "setup"));
    var r = await this.raw("/api/setup", { name: name, cpub: TGC.hex(kp.pub), box: box });
    return finishLogin(this, r, S, name);
  };
  C.prototype.resetAdmin = async function (pin) {
    var h = await this.getHello();
    var kp = TGC.keypair(), S = TGC.x25519(kp.priv, TGC.unhex(h.pub)), k = TGC.hmac(S, "tg-reset");
    var a = this.verifier(pin, h.it);
    var box = TGC.hex(TGC.seal(k, JSON.stringify({ as: a.s, av: a.v }), "reset"));
    return this.raw("/api/reset-admin", { cpub: TGC.hex(kp.pub), box: box });
  };
  C.prototype.useCode = function (code) { return this.raw("/api/code", { code: code }); };
  // Update per Datei: body = Uint8Array
  C.prototype.upload = async function (bytes, onProgress) {
    var c = this.creds();
    if (!this.hello) await this.getHello();
    var sha = TGC.hex(TGC.sha256(bytes)), ctr = String(this.nextCtr()), path = "/api/adm/ota-up";
    var mac = TGC.hex(TGC.hmac(TGC.unhex(c.key), this.hello.boot + "|" + c.id + "|" + ctr + "|" + path + "|" + sha).subarray(0, 16));
    var self = this;
    return new Promise(function (res) {
      var x = new XMLHttpRequest();
      x.open("POST", self.base + path);
      x.setRequestHeader("Content-Type", "application/octet-stream");
      x.setRequestHeader("X-Tg-Id", c.id);
      x.setRequestHeader("X-Tg-Ctr", ctr);
      x.setRequestHeader("X-Tg-Mac", mac);
      x.setRequestHeader("X-Tg-Boot", self.hello.boot);
      x.setRequestHeader("X-Tg-Sha", sha);
      x.upload.onprogress = function (e) { if (onProgress && e.lengthComputable) onProgress(e.loaded / e.total); };
      x.onload = function () { var j; try { j = JSON.parse(x.responseText); } catch (e) { j = { ok: 0, msg: "Antwort " + x.status }; } res(j); };
      x.onerror = function () { res({ ok: 0, err: "net", msg: "Verbindung abgebrochen" }); };
      x.send(bytes);
    });
  };
  return C;
})();
if (typeof module !== "undefined") module.exports = TGClient;

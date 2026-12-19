#line 1 "/home/claude/tobi/firmware/TobiGarage/tg_api.cpp"
// Garage Tobi – HTTP-API (JSON). Statische Dateien liefert die Plattform.
#include "tg_core.h"

// Gast-Code: Dauer des Zugangs in Sekunden (Einheit in _r: 0 Tage, 1 Minuten, 2 Stunden)
static uint32_t codeGuestSecs(const TgCode& c) {
  uint32_t u = c._r == 1 ? 60u : c._r == 2 ? 3600u : 86400u;
  return (uint32_t)c.guestDays * u;
}
#include "tg_crypto.h"
#include "cJSON.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// ---------------------------------------------------------------- JSON-Hilfen
static std::string dump(cJSON* j) {
  char* s = cJSON_PrintUnformatted(j);
  std::string r(s ? s : "{}");
  if (s) cJSON_free(s);
  cJSON_Delete(j);
  return r;
}
static const char* jstr(cJSON* o, const char* k) {
  cJSON* i = cJSON_GetObjectItemCaseSensitive(o, k);
  return cJSON_IsString(i) ? i->valuestring : nullptr;
}
static bool jhas(cJSON* o, const char* k) { return cJSON_GetObjectItemCaseSensitive(o, k) != nullptr; }
static double jnum(cJSON* o, const char* k, double def) {
  cJSON* i = cJSON_GetObjectItemCaseSensitive(o, k);
  if (cJSON_IsNumber(i)) return i->valuedouble;
  if (cJSON_IsBool(i)) return cJSON_IsTrue(i) ? 1 : 0;
  return def;
}
static void scpy(char* d, const char* s, size_t n) {
  if (!s) s = "";
  size_t l = strlen(s);
  if (l >= n) {
    l = n - 1;
    while (l > 0 && ((uint8_t)s[l] & 0xC0) == 0x80) l--;
  }
  memcpy(d, s, l);
  d[l] = 0;
}
static void hex32(uint32_t v, char out[9]) { snprintf(out, 9, "%08x", (unsigned)v); }
static bool parseHex32(const char* s, uint32_t* v) {
  if (!s || strlen(s) != 8) return false;
  char* e;
  unsigned long x = strtoul(s, &e, 16);
  if (*e) return false;
  *v = (uint32_t)x;
  return true;
}
static void macStr(const uint8_t* m, char out[18]) {
  snprintf(out, 18, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
}
static bool macIsZero(const uint8_t* m) {
  for (int i = 0; i < 6; i++)
    if (m[i]) return false;
  return true;
}
// Namen säubern: Steuerzeichen raus, trimmen
static bool cleanName(const char* in, char* out, size_t n) {
  if (!in) return false;
  std::string s;
  for (const char* p = in; *p; p++)
    if ((uint8_t)*p >= 0x20 && *p != 0x7f) s += *p;
  size_t a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
  if (a == std::string::npos) return false;
  s = s.substr(a, b - a + 1);
  scpy(out, s.c_str(), n);
  return out[0] != 0;
}
static bool validWifiPass(const char* p, bool allowEmpty) {
  if (!p) return false;
  size_t l = strlen(p);
  if (l == 0) return allowEmpty;
  if (l < 8 || l > 63) return false;
  for (const char* c = p; *c; c++)
    if ((uint8_t)*c < 0x20 || (uint8_t)*c > 0x7e) return false;
  return true;
}

// {"box": hex} mit Schlüssel öffnen und als JSON liefern
static cJSON* openBox(const uint8_t key[32], cJSON* body, const char* aad) {
  const char* bx = jstr(body, "box");
  if (!bx) return nullptr;
  size_t L = strlen(bx) / 2;
  if (L < 28 || L > 3000 || strlen(bx) != 2 * L) return nullptr;
  uint8_t* b = (uint8_t*)malloc(L);
  uint8_t* pt = (uint8_t*)malloc(L - 28 + 1);
  cJSON* j = nullptr;
  if (b && pt && tgc::fromHex(bx, b, L) && tgc::open(key, (const uint8_t*)aad, strlen(aad), b, L, pt)) {
    pt[L - 28] = 0;
    j = cJSON_ParseWithLength((const char*)pt, L - 28);
    tgc::wipe(pt, L - 28);
  }
  free(b);
  free(pt);
  return j;
}
static std::string sealJson(const uint8_t key[32], cJSON* j, const char* aad) {
  std::string pt = dump(j);
  std::string box(pt.size() + 28, '\0');
  size_t L = tgc::seal(key, (const uint8_t*)aad, strlen(aad), (const uint8_t*)pt.data(), pt.size(), (uint8_t*)&box[0]);
  std::string hx(L * 2 + 1, '\0');
  tgc::toHex((const uint8_t*)box.data(), L, &hx[0]);
  hx.resize(L * 2);
  tgc::wipe(&pt[0], pt.size());
  return std::string("{\"ok\":1,\"box\":\"") + hx + "\"}";
}
static bool readHexField(cJSON* j, const char* k, uint8_t* out, size_t n) {
  return tgc::fromHex(jstr(j, k), out, n);
}
static void proofHex(const uint8_t V[32], const uint8_t S[32], const std::string& tr, char out[33]) {
  uint8_t k[32], m[32];
  tgc::hmac(V, 32, S, 32, k);
  tgc::hmac(k, 32, tr.data(), tr.size(), m);
  tgc::toHex(m, 16, out);
  tgc::wipe(k, 32);
}
static bool hexEq(const char* a, const char* b, size_t n) {
  if (!a || !b || strlen(a) != n || strlen(b) != n) return false;
  return tgc::equal((const uint8_t*)a, (const uint8_t*)b, n);
}
static bool isZero(const uint8_t* b, size_t n) {
  uint8_t a = 0;
  for (size_t i = 0; i < n; i++) a |= b[i];
  return a == 0;
}
static void deriveDevKey(const uint8_t S[32], uint32_t id, uint8_t key[32]) {
  char tag[24];
  char ih[9];
  hex32(id, ih);
  snprintf(tag, sizeof tag, "tg-dev|%s", ih);
  tgc::hmac(S, 32, tag, strlen(tag), key);
}
static void serverProof(const uint8_t key[32], uint32_t id, char out[33]) {
  char tag[24], ih[9];
  hex32(id, ih);
  snprintf(tag, sizeof tag, "tg-ok|%s", ih);
  uint8_t m[32];
  tgc::hmac(key, 32, tag, strlen(tag), m);
  tgc::toHex(m, 16, out);
}
static const char* stName(uint8_t s) {
  switch (s) {
    case GS_CLOSED: return "zu";
    case GS_OPENING: return "oeffnet";
    case GS_OPEN: return "offen";
    case GS_CLOSING: return "schliesst";
    case GS_STOPPED: return "gestoppt";
  }
  return "unbekannt";
}

void TgCore::err(TgRes& res, int status, const char* code, const char* msg) {
  res.status = status;
  cJSON* j = cJSON_CreateObject();
  cJSON_AddNumberToObject(j, "ok", 0);
  cJSON_AddStringToObject(j, "err", code);
  cJSON_AddStringToObject(j, "msg", msg);
  res.body = dump(j);
}

// ---------------------------------------------------------------- Fehlversuche
bool TgCore::checkRate(uint32_t ip, TgRes& res) {
  uint32_t ms = p_->ms();
  char m[64];
  if (gLockUntil_ && (int32_t)(gLockUntil_ - ms) > 0) {
    snprintf(m, sizeof m, "Zu viele Fehlversuche. Bitte %u s warten.", (unsigned)((gLockUntil_ - ms) / 1000 + 1));
    err(res, 429, "wait", m);
    return false;
  }
  for (auto& f : fails_)
    if (f.ip == ip && f.until && (int32_t)(f.until - ms) > 0) {
      snprintf(m, sizeof m, "Zu viele Fehlversuche. Bitte %u s warten.", (unsigned)((f.until - ms) / 1000 + 1));
      err(res, 429, "wait", m);
      return false;
    }
  return true;
}
void TgCore::noteFail(uint32_t ip) {
  uint32_t ms = p_->ms();
  Fail* f = nullptr;
  for (auto& x : fails_)
    if (x.ip == ip) f = &x;
  if (!f) {
    f = &fails_[0];
    for (auto& x : fails_)
      if (x.last < f->last || !x.ip) f = &x;
    *f = {ip, 0, 0, 0};
  }
  f->n++;
  f->last = ms;
  if (f->n >= 5) {
    uint32_t sec = 30u << (f->n - 5 > 5 ? 5 : f->n - 5);
    if (sec > 900) sec = 900;
    f->until = ms + sec * 1000;
  }
  if (ms - gFailWin_ > 600000) { gFailWin_ = ms; gFailN_ = 0; }
  if (++gFailN_ >= 20) { gLockUntil_ = ms + 300000; gFailN_ = 0; gFailWin_ = ms; }
}
void TgCore::noteOk(uint32_t ip) {
  for (auto& x : fails_)
    if (x.ip == ip) x = {0, 0, 0, 0};
}

// ---------------------------------------------------------------- Authentisierung
int TgCore::authReq(const TgReq& q, TgRes& res, bool allowPending) {
  if (!q.hId || !q.hCtr || !q.hMac || !q.hBoot) { err(res, 401, "auth", "Nicht angemeldet"); return -1; }
  if (strcmp(q.hBoot, bootHex_)) {
    res.status = 401;
    res.body = std::string("{\"ok\":0,\"err\":\"boot\",\"boot\":\"") + bootHex_ + "\"}";
    return -1;
  }
  uint32_t id;
  if (!parseHex32(q.hId, &id)) { err(res, 401, "auth", "Nicht angemeldet"); return -1; }
  int s = findDev(id);
  if (s < 0) { err(res, 401, "unknown", "Dieses Gerät ist nicht mehr angemeldet"); return -1; }
  char* e;
  unsigned long long ctr = strtoull(q.hCtr, &e, 10);
  if (*e || !ctr) { err(res, 401, "auth", "Ungültige Anfrage"); return -1; }
  TgDevRt& r = rt(s);
  if (ctr <= r.lastCtr) { err(res, 401, "replay", "Anfrage wiederholt"); return -1; }
  tgc::Hmac h;
  h.begin(dev_[s].key, 32);
  h.update(bootHex_);
  h.update("|");
  h.update(q.hId);
  h.update("|");
  h.update(q.hCtr);
  h.update("|");
  h.update(q.path);
  h.update("|");
  h.update(q.body, q.bodyLen);
  uint8_t m[32];
  h.finish(m);
  char mh[33];
  tgc::toHex(m, 16, mh);
  if (!hexEq(mh, q.hMac, 32)) { err(res, 401, "auth", "Signatur ungültig"); return -1; }
  r.lastCtr = ctr;
  r.lastSeen = p_->ms();
  if (!r.lastSeen) r.lastSeen = 1;
  // WLAN-Adresse lernen (für Auto-Auf)
  if (q.hasMac && !macIsZero(q.mac)) {
    uint8_t* dst = q.viaAp ? dev_[s].macAp : dev_[s].macLan;
    if (memcmp(dst, q.mac, 6)) {
      memcpy(dst, q.mac, 6);
      touchDev(s);
      changed();
    }
  }
  if (!allowPending && (dev_[s].flags & F_BLOCKED)) { err(res, 403, "blocked", "Dieses Gerät ist gesperrt"); return -1; }
  if (!allowPending && (dev_[s].flags & F_PENDING)) { err(res, 403, "pending", "Wartet auf Freigabe durch den Admin"); return -1; }
  return s;
}

bool TgCore::authAdminUpload(const TgReq& q, const char* shaHex, std::string& e) {
  TgReq r = q;
  r.path = "/api/adm/ota-up";
  r.body = shaHex;
  r.bodyLen = strlen(shaHex);
  r.hasMac = false;
  TgRes res;
  int s = authReq(r, res, false);
  if (s < 0) { e = res.body; return false; }
  if (dev_[s].role != ROLE_ADMIN) { e = "{\"ok\":0,\"err\":\"admin\",\"msg\":\"Nur für Administratoren\"}"; return false; }
  logEvent(LOG_SYSTEM, 0xFF, SRC_APP, dev_[s].id, dev_[s].name, "Update per Datei");
  return true;
}

// ---------------------------------------------------------------- Verteiler
void TgCore::handle(const TgReq& q, TgRes& res) {
  res.status = 200;
  const char* p = q.path;
  bool get = !strcmp(q.method, "GET"), post = !strcmp(q.method, "POST");
  if (get && !strcmp(p, "/api/hello")) return apiHello(res);
  if (!post) return err(res, 405, "method", "Methode nicht erlaubt");
  // Übers Internet nur angemeldete, freigegebene Geräte – keine Anmeldung, Einrichtung oder Codes
  if (q.remote && (!strcmp(p, "/api/setup") || !strcmp(p, "/api/login") || !strcmp(p, "/api/code") || !strcmp(p, "/api/reset-admin") || !strcmp(p, "/api/adm/ota-up")))
    return err(res, 403, "remote", "Übers Internet nicht möglich");
  if (q.bodyLen > 6000) return err(res, 413, "size", "Anfrage zu groß");
  if (!strcmp(p, "/api/setup")) return apiSetup(q, res);
  if (!strcmp(p, "/api/login")) return apiLogin(q, res);
  if (!strcmp(p, "/api/code")) return apiCode(q, res);
  if (!strcmp(p, "/api/reset-admin")) return apiResetAdmin(q, res);
  bool lenient = !strcmp(p, "/api/state") || !strcmp(p, "/api/logout") || !strcmp(p, "/api/me");
  int s = authReq(q, res, lenient);
  if (s < 0) return;
  if (q.remote && !(dev_[s].flags & F_REMOTE)) return err(res, 403, "remote", "Internet-Zugriff für dieses Gerät ist nicht freigegeben – Admin fragen");
  if (!strcmp(p, "/api/state")) return apiState(s, res);
  if (!strcmp(p, "/api/gate")) return apiGate(s, q, res);
  if (!strcmp(p, "/api/me")) return apiMe(s, q, res);
  if (!strcmp(p, "/api/logout")) return apiLogout(s, res);
  if (!strcmp(p, "/api/remote-link")) return apiRemoteLink(s, q, res);
  if (!strncmp(p, "/api/adm/", 9)) {
    if (dev_[s].role != ROLE_ADMIN) return err(res, 403, "admin", "Nur für Administratoren");
    return apiAdmin(s, q, res);
  }
  err(res, 404, "notfound", "Unbekannte Funktion");
}

// ---------------------------------------------------------------- Öffentlich
void TgCore::apiHello(TgRes& res) {
  cJSON* j = cJSON_CreateObject();
  char h[33];
  cJSON_AddStringToObject(j, "p", TG_PRODUCT);
  cJSON_AddStringToObject(j, "v", TG_VERSION);
  cJSON_AddNumberToObject(j, "node", node_);
  cJSON_AddStringToObject(j, "boot", bootHex_);
  cJSON_AddStringToObject(j, "pub", srvPubHex_);
  tgc::toHex(set_.adminSalt, 16, h);
  cJSON_AddStringToObject(j, "as", h);
  tgc::toHex(set_.guestSalt, 16, h);
  cJSON_AddStringToObject(j, "gs", h);
  cJSON_AddNumberToObject(j, "it", set_.pbkdfIter);
  cJSON_AddBoolToObject(j, "setup", !set_.setupDone);
  cJSON_AddStringToObject(j, "name", set_.sysName);
  cJSON_AddBoolToObject(j, "maint", maintenance());
  bool tv;
  uint32_t t = now(&tv);
  cJSON_AddNumberToObject(j, "t", tv ? t : 0);
  cJSON_AddBoolToObject(j, "paired", link_.paired);
  cJSON_AddBoolToObject(j, "peer", peer_.online);
  cJSON_AddBoolToObject(j, "peerSetup", peer_.online && peer_.setupDone);
  {
    // WLAN-Kennung (BSSID) beider "Tobias"-Zugangspunkte: AP-MAC = Basis-MAC + 1
    uint8_t m[6];
    char b[18];
    cJSON* bs = cJSON_AddObjectToObject(j, "bss");
    p_->myMac(m);
    m[5]++;
    snprintf(b, sizeof b, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
    cJSON_AddStringToObject(bs, node_ == 1 ? "1" : "2", b);
    if (link_.paired) {
      memcpy(m, link_.peerMac, 6);
      m[5]++;
      snprintf(b, sizeof b, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
      cJSON_AddStringToObject(bs, node_ == 1 ? "2" : "1", b);
    }
  }
  cJSON_AddStringToObject(j, "ap", TG_AP_SSID);
  cJSON* ga = cJSON_AddArrayToObject(j, "gates");
  for (int g = 0; g < TG_GATES; g++) {
    if (!set_.gates[g].enabled || !(TG_GUEST_DEFAULT_GATES & (1 << g))) continue;
    cJSON* o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "i", g);
    cJSON_AddStringToObject(o, "n", set_.gates[g].name);
    cJSON_AddItemToArray(ga, o);
  }
  res.body = dump(j);
}

void TgCore::apiSetup(const TgReq& q, TgRes& res) {
  if (set_.setupDone) return err(res, 409, "done", "Bereits eingerichtet");
  if (!checkRate(q.ip, res)) return;
  cJSON* b = cJSON_ParseWithLength(q.body, q.bodyLen);
  if (!b) return err(res, 400, "json", "Ungültige Anfrage");
  char name[24];
  uint8_t cpub[32], S[32], k[32];
  if (!cleanName(jstr(b, "name"), name, sizeof name) || !readHexField(b, "cpub", cpub, 32) ||
      !tgc::x25519(srvPriv_, cpub, S)) {
    cJSON_Delete(b);
    return err(res, 400, "input", "Name fehlt");
  }
  tgc::hmac(S, 32, "tg-setup", 8, k);
  cJSON* in = openBox(k, b, "setup");
  cJSON_Delete(b);
  if (!in) return err(res, 400, "box", "Daten beschädigt");
  TgSettings ns = set_;
  const char* ap = jstr(in, "ap");
  bool ok = readHexField(in, "as", ns.adminSalt, 16) && readHexField(in, "av", ns.adminV, 32) &&
            readHexField(in, "gs", ns.guestSalt, 16) && readHexField(in, "gv", ns.guestV, 32) && validWifiPass(ap, false);
  if (ok) scpy(ns.apPass, ap, sizeof ns.apPass);
  const char* sn = jstr(in, "sys");
  if (ok && sn) cleanName(sn, ns.sysName, sizeof ns.sysName);
  cJSON_Delete(in);
  if (!ok || tgc::equal(ns.adminV, ns.guestV, 32)) return err(res, 400, "input", "Ungültige Eingaben");
  TgSettings old = set_;
  ns.setupDone = 1;
  set_ = ns;
  int s = freeDevSlot();
  TgDevice& d = dev_[s];
  memset(&d, 0, sizeof d);
  do { d.id = tgc::random32(); } while (!d.id || findDev(d.id) != s);
  scpy(d.name, name, sizeof d.name);
  d.role = ROLE_ADMIN;
  d.gates = TG_ALL_GATES;
  for (int g = 0; g < TG_GATES; g++) d.autoClose[g] = AC_DEFAULT;
  d.aoRssi = -67;
  d.aoAway = 10;
  bool tv;
  uint32_t t = now(&tv);
  d.created = tv ? t : 0;
  deriveDevKey(S, d.id, d.key);
  rt(s);
  touchSet();
  touchDev(s);
  changed();
  applyPlatformCfg(old);
  logEvent(LOG_SETTINGS, 0xFF, SRC_APP, d.id, d.name, "Ersteinrichtung");
  char ih[9], sp[33];
  hex32(d.id, ih);
  serverProof(d.key, d.id, sp);
  cJSON* j = cJSON_CreateObject();
  cJSON_AddNumberToObject(j, "ok", 1);
  cJSON_AddStringToObject(j, "id", ih);
  cJSON_AddNumberToObject(j, "role", ROLE_ADMIN);
  cJSON_AddStringToObject(j, "sp", sp);
  res.body = dump(j);
  tgc::wipe(S, 32);
}

void TgCore::apiLogin(const TgReq& q, TgRes& res) {
  if (!set_.setupDone) return err(res, 409, "setup", "Noch nicht eingerichtet");
  if (!checkRate(q.ip, res)) return;
  cJSON* b = cJSON_ParseWithLength(q.body, q.bodyLen);
  if (!b) return err(res, 400, "json", "Ungültige Anfrage");
  char name[24];
  uint8_t cpub[32], S[32];
  if (!cleanName(jstr(b, "name"), name, sizeof name)) { cJSON_Delete(b); return err(res, 400, "name", "Bitte einen Namen eingeben"); }
  if (!readHexField(b, "cpub", cpub, 32) || !tgc::x25519(srvPriv_, cpub, S)) { cJSON_Delete(b); return err(res, 400, "input", "Ungültige Anfrage"); }
  std::string tr = std::string("login|") + bootHex_ + "|" + jstr(b, "name") + "|" + jstr(b, "cpub") + "|" + srvPubHex_;
  char pr[33];
  int role = 0, usedCode = -1;
  const char* pa = jstr(b, "pa");
  const char* pg = jstr(b, "pg");
  const char* pc = jstr(b, "pc");
  if (pa && !isZero(set_.adminV, 32)) {
    proofHex(set_.adminV, S, tr, pr);
    if (hexEq(pr, pa, 32)) role = ROLE_ADMIN;
  }
  if (!role && pg && !isZero(set_.guestV, 32)) {
    proofHex(set_.guestV, S, tr, pr);
    if (hexEq(pr, pg, 32)) role = ROLE_GUEST;
  }
  bool tv;
  uint32_t t = now(&tv);
  if (!role && pc) {
    for (int i = 0; i < TG_MAX_CODES; i++) {
      TgCode& c = code_[i];
      if (!c.id || c.type != CODE_GUEST) continue;
      if (c.validUntil && (!tv || t > c.validUntil)) continue;
      uint8_t V[32];
      std::string cs = std::string("tg-code|") + c.code;
      tgc::sha256(cs.data(), cs.size(), V);
      proofHex(V, S, tr, pr);
      if (hexEq(pr, pc, 32)) { role = ROLE_GUEST; usedCode = i; break; }
    }
  }
  cJSON_Delete(b);
  if (!role) {
    noteFail(q.ip);
    logEvent(LOG_LOGINFAIL, 0xFF, SRC_APP, 0, name, pc ? "Code falsch" : "PIN falsch");
    return err(res, 401, "pin", pc ? "Code ungültig" : "PIN falsch");
  }
  int s = freeDevSlot();
  if (s < 0) return err(res, 409, "full", "Maximal 40 Geräte. Bitte alte Geräte entfernen.");
  if (usedCode >= 0 && code_[usedCode].guestDays && !tv) return err(res, 409, "clock", "Uhr nicht gestellt – Gast-Code geht gerade nicht");
  TgDevice& d = dev_[s];
  memset(&d, 0, sizeof d);
  do { d.id = tgc::random32(); } while (!d.id || findDev(d.id) != s);
  scpy(d.name, name, sizeof d.name);
  d.role = role;
  d.gates = role == ROLE_ADMIN ? TG_ALL_GATES : TG_GUEST_DEFAULT_GATES;
  for (int g = 0; g < TG_GATES; g++) d.autoClose[g] = AC_DEFAULT;
  d.aoRssi = -67;
  d.aoAway = 10;
  d.created = tv ? t : 0;
  if (role == ROLE_GUEST && set_.guestApproval && usedCode < 0) d.flags |= F_PENDING;
  if (usedCode >= 0) {
    TgCode& c = code_[usedCode];
    d.gates = c.gates ? c.gates : TG_GUEST_DEFAULT_GATES;
    if (c.guestDays) d.validUntil = t + codeGuestSecs(c);
    char tx[24];
    snprintf(tx, sizeof tx, "Gast-Code %.4s…", c.code);
    logEvent(LOG_CODE, 0xFF, SRC_CODE, d.id, name, tx);
    delCode(usedCode);
  }
  deriveDevKey(S, d.id, d.key);
  rt(s);
  noteOk(q.ip);
  touchDev(s);
  changed();
  logEvent(LOG_LOGIN, 0xFF, SRC_APP, d.id, d.name,
           role == ROLE_ADMIN ? "Anmeldung Admin" : (d.flags & F_PENDING) ? "wartet auf Freigabe" : "Anmeldung Gast");
  char ih[9], sp[33];
  hex32(d.id, ih);
  serverProof(d.key, d.id, sp);
  cJSON* j = cJSON_CreateObject();
  cJSON_AddNumberToObject(j, "ok", 1);
  cJSON_AddStringToObject(j, "id", ih);
  cJSON_AddNumberToObject(j, "role", role);
  cJSON_AddBoolToObject(j, "pending", (d.flags & F_PENDING) != 0);
  cJSON_AddStringToObject(j, "sp", sp);
  res.body = dump(j);
  tgc::wipe(S, 32);
}

void TgCore::apiCode(const TgReq& q, TgRes& res) {
  if (!checkRate(q.ip, res)) return;
  cJSON* b = cJSON_ParseWithLength(q.body, q.bodyLen);
  if (!b) return err(res, 400, "json", "Ungültige Anfrage");
  char digits[16];
  int n = 0;
  const char* c = jstr(b, "code");
  for (; c && *c && n < 15; c++)
    if (*c >= '0' && *c <= '9') digits[n++] = *c;
  digits[n] = 0;
  cJSON_Delete(b);
  bool tv;
  uint32_t t = now(&tv);
  int found = -1;
  if (n == 10) {
    for (int i = 0; i < TG_MAX_CODES; i++) {
      TgCode& k = code_[i];
      if (!k.id) continue;
      if (k.validUntil && (!tv || t > k.validUntil)) continue;
      if (strlen(k.code) == 10 && tgc::equal((const uint8_t*)k.code, (const uint8_t*)digits, 10)) found = i;
    }
  }
  if (found < 0) {
    noteFail(q.ip);
    logEvent(LOG_LOGINFAIL, 0xFF, SRC_CODE, 0, "Besucher", "Code ungültig");
    return err(res, 404, "code", "Code ungültig oder abgelaufen");
  }
  noteOk(q.ip);
  TgCode& k = code_[found];
  cJSON* j = cJSON_CreateObject();
  if (k.type == CODE_GUEST) {
    cJSON_AddNumberToObject(j, "ok", 1);
    cJSON_AddBoolToObject(j, "guest", true);
    res.body = dump(j);
    return;
  }
  int g = k.gate;
  if (g >= TG_GATES || !set_.gates[g].enabled) { cJSON_Delete(j); return err(res, 409, "gate", "Tor ist deaktiviert"); }
  if (!gateOnline(g)) { cJSON_Delete(j); return err(res, 503, "offline", "Das Tor ist gerade nicht erreichbar"); }
  char who[24];
  snprintf(who, sizeof who, "%s", k.note[0] ? k.note : "Besucher-Code");
  uint16_t qid = 0;
  int r = requestGate(-1, g, ACT_OPEN, SRC_CODE, who, k.closeAfter, &qid);
  if (r == 1) { cJSON_Delete(j); return err(res, 409, "busy", "Tor ist gerade beschäftigt – bitte gleich nochmal"); }
  if (r == 5) { cJSON_Delete(j); return err(res, 409, "open", "Das Tor ist schon offen oder fährt gerade – Code bleibt gültig"); }
  if (r != 0 && r != 100) { cJSON_Delete(j); return err(res, 503, "offline", "Das Tor ist gerade nicht erreichbar"); }
  uint16_t ac = k.closeAfter;
  delCode(found);
  changed();
  cJSON_AddNumberToObject(j, "ok", 1);
  cJSON_AddNumberToObject(j, "gate", g);
  cJSON_AddStringToObject(j, "n", set_.gates[g].name);
  cJSON_AddNumberToObject(j, "ac", ac);
  res.body = dump(j);
}

void TgCore::apiResetAdmin(const TgReq& q, TgRes& res) {
  if (!maintenance()) return err(res, 403, "maint", "Nur im Wartungsmodus (BOOT-Taste 3 s drücken)");
  cJSON* b = cJSON_ParseWithLength(q.body, q.bodyLen);
  if (!b) return err(res, 400, "json", "Ungültige Anfrage");
  uint8_t cpub[32], S[32], k[32];
  if (!readHexField(b, "cpub", cpub, 32) || !tgc::x25519(srvPriv_, cpub, S)) { cJSON_Delete(b); return err(res, 400, "input", "Ungültige Anfrage"); }
  tgc::hmac(S, 32, "tg-reset", 8, k);
  cJSON* in = openBox(k, b, "reset");
  cJSON_Delete(b);
  if (!in) return err(res, 400, "box", "Daten beschädigt");
  uint8_t salt[16], v[32];
  bool ok = readHexField(in, "as", salt, 16) && readHexField(in, "av", v, 32);
  cJSON_Delete(in);
  if (!ok) return err(res, 400, "input", "Ungültige Eingaben");
  memcpy(set_.adminSalt, salt, 16);
  memcpy(set_.adminV, v, 32);
  if (!set_.setupDone) set_.setupDone = 1;
  maintUntil_ = 0;
  touchSet();
  changed();
  logEvent(LOG_SETTINGS, 0xFF, SRC_SYSTEM, 0, "Wartung", "Admin-PIN neu gesetzt");
  res.body = "{\"ok\":1}";
}

// ---------------------------------------------------------------- Angemeldet
void TgCore::apiState(int s, TgRes& res) {
  TgDevice& d = dev_[s];
  TgDevRt& r = rt(s);
  uint32_t ms = p_->ms();
  cJSON* j = cJSON_CreateObject();
  cJSON_AddNumberToObject(j, "ok", 1);
  cJSON_AddStringToObject(j, "boot", bootHex_);
  cJSON_AddNumberToObject(j, "node", node_);
  cJSON_AddStringToObject(j, "v", TG_VERSION);
  bool tv;
  uint32_t t = now(&tv);
  cJSON_AddNumberToObject(j, "t", tv ? t : 0);
  cJSON_AddStringToObject(j, "name", set_.sysName);
  cJSON* me = cJSON_AddObjectToObject(j, "me");
  char ih[9];
  hex32(d.id, ih);
  cJSON_AddStringToObject(me, "id", ih);
  cJSON_AddStringToObject(me, "name", d.name);
  cJSON_AddNumberToObject(me, "role", d.role);
  const char* st = (d.flags & F_BLOCKED) ? "blocked" : (d.flags & F_PENDING) ? "pending"
                   : (d.validUntil && tv && t > d.validUntil) ? "expired" : "ok";
  cJSON_AddStringToObject(me, "st", st);
  cJSON_AddNumberToObject(me, "vu", d.validUntil);
  cJSON_AddBoolToObject(me, "times", (d.flags & F_TIMES) != 0);
  cJSON_AddBoolToObject(me, "rem", (d.flags & F_REMOTE) != 0);
  cJSON* ga = cJSON_AddArrayToObject(j, "g");
  for (int g = 0; g < TG_GATES; g++) {
    if (!gateVisible(s, g)) continue;
    cJSON* o = cJSON_CreateObject();
    const char* why = "";
    bool ok = canUse(s, g, &why);
    bool on = gateOnline(g);
    int8_t sen = -1;
    int32_t acr = -1;
    uint8_t busy = 0;
    uint8_t gs = gateState(g, &sen, &acr, &busy);
    cJSON_AddNumberToObject(o, "i", g);
    cJSON_AddStringToObject(o, "n", set_.gates[g].name);
    cJSON_AddNumberToObject(o, "own", TG_GATE_DEF[g].node);
    cJSON_AddBoolToObject(o, "on", on);
    cJSON_AddBoolToObject(o, "ok", ok && on);
    cJSON_AddStringToObject(o, "why", !on ? "Nicht erreichbar" : why);
    cJSON_AddStringToObject(o, "s", stName(gs));
    cJSON_AddNumberToObject(o, "sen", sen);
    cJSON_AddNumberToObject(o, "ac", acr);
    cJSON_AddBoolToObject(o, "busy", busy);
    cJSON_AddNumberToObject(o, "acm", autoCloseFor(s, g));
    cJSON_AddItemToArray(ga, o);
  }
  // Knoten
  TgWifiStatus ws;
  p_->wifiStatus(ws);
  TgOta ot;
  p_->otaStatus(ot);
  cJSON* na = cJSON_AddArrayToObject(j, "nodes");
  for (int n = 1; n <= 2; n++) {
    cJSON* o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "n", n);
    if (n == node_) {
      cJSON_AddBoolToObject(o, "on", true);
      cJSON_AddBoolToObject(o, "me", true);
      cJSON_AddStringToObject(o, "v", TG_VERSION);
      cJSON_AddNumberToObject(o, "up", ms / 1000);
      cJSON_AddStringToObject(o, "ip", ws.ip);
      cJSON_AddBoolToObject(o, "sta", ws.staConnected);
      cJSON_AddNumberToObject(o, "rssi", ws.staConnected ? ws.rssi : 0);
      cJSON_AddNumberToObject(o, "ota", ot.st);
      cJSON_AddNumberToObject(o, "pct", ot.pct);
    } else {
      bool on = link_.paired && peer_.online;
      cJSON_AddBoolToObject(o, "on", on);
      cJSON_AddBoolToObject(o, "paired", link_.paired);
      cJSON_AddStringToObject(o, "v", on ? peer_.ver : "");
      cJSON_AddNumberToObject(o, "up", on ? peer_.uptime : 0);
      char ip[16] = "";
      if (on && peer_.ip)
        snprintf(ip, sizeof ip, "%u.%u.%u.%u", (unsigned)(peer_.ip & 255), (unsigned)((peer_.ip >> 8) & 255),
                 (unsigned)((peer_.ip >> 16) & 255), (unsigned)(peer_.ip >> 24));
      cJSON_AddStringToObject(o, "ip", ip);
      cJSON_AddBoolToObject(o, "sta", on && (peer_.flags & HF_STA));
      cJSON_AddNumberToObject(o, "rssi", on ? peer_.rssi : 0);
      cJSON_AddNumberToObject(o, "ota", on ? peer_.otaSt : 0);
      cJSON_AddNumberToObject(o, "pct", on ? peer_.otaPct : 0);
    }
    cJSON_AddItemToArray(na, o);
  }
  if (r.cmdSt) {
    cJSON* c = cJSON_AddObjectToObject(j, "cmd");
    cJSON_AddNumberToObject(c, "q", r.cmdQ);
    cJSON_AddNumberToObject(c, "st", r.cmdSt);
    cJSON_AddNumberToObject(c, "g", r.cmdGate);
    if (r.cmdSt >= 2 && ms - r.cmdAt > 15000) r.cmdSt = 0;
  }
  if (d.role == ROLE_ADMIN && !(d.flags & (F_BLOCKED | F_PENDING))) {
    cJSON* a = cJSON_AddObjectToObject(j, "adm");
    int pend = 0, nd = 0, nc = 0;
    for (auto& x : dev_)
      if (x.id) { nd++; if (x.flags & F_PENDING) pend++; }
    for (auto& c : code_)
      if (c.id) nc++;
    cJSON_AddNumberToObject(a, "pend", pend);
    cJSON_AddNumberToObject(a, "devs", nd);
    cJSON_AddNumberToObject(a, "codes", nc);
    cJSON_AddBoolToObject(a, "paired", link_.paired);
    cJSON_AddBoolToObject(a, "maint", maintenance());
    cJSON_AddBoolToObject(a, "acOn", set_.acDefaultOn);
    cJSON_AddNumberToObject(a, "acS", set_.acDefaultS);
    cJSON_AddBoolToObject(a, "ga", set_.guestApproval);
    cJSON_AddStringToObject(a, "upd", (ot.manOk && tgParseVersion(ot.manVer) > tgParseVersion(TG_VERSION)) ? ot.manVer : "");
    cJSON_AddBoolToObject(a, "sta", ws.staConfigured);
    bool sens = false;
    for (auto& gc : set_.gates)
      if (gc.sensorPin >= 0) sens = true;
    cJSON_AddBoolToObject(a, "sens", sens);
  }
  res.body = dump(j);
}

void TgCore::apiGate(int s, const TgReq& q, TgRes& res) {
  cJSON* b = cJSON_ParseWithLength(q.body, q.bodyLen);
  if (!b) return err(res, 400, "json", "Ungültige Anfrage");
  int g = (int)jnum(b, "g", -1);
  const char* a = jstr(b, "a");
  bool cancel = a && !strcmp(a, "cancel");
  bool mark = a && !strcmp(a, "mark");
  const char* to = jstr(b, "to");
  uint16_t markTo = to && !strcmp(to, "open") ? GS_OPEN : GS_CLOSED;
  cJSON_Delete(b);
  if (mark && dev_[s].role != ROLE_ADMIN) return err(res, 403, "admin", "Nur für Admins");
  if (g < 0 || g >= TG_GATES || !gateVisible(s, g)) return err(res, 404, "gate", "Unbekanntes Tor");
  const char* why = "";
  if (!canUse(s, g, &why)) return err(res, 403, "denied", why);
  if (!gateOnline(g)) return err(res, 503, "offline", "Das Tor ist gerade nicht erreichbar");
  TgDevice& d = dev_[s];
  uint16_t qid = 0;
  int r = requestGate(s, g, mark ? ACT_MARK : cancel ? ACT_CANCEL : ACT_PULSE, SRC_APP, d.name, mark ? markTo : cancel ? 0 : autoCloseFor(s, g), &qid);
  if (r == 1) return err(res, 409, "busy", "Bitte einen Moment warten");
  if (r == 4) return err(res, 503, "offline", "Das Tor ist gerade nicht erreichbar");
  if (r != 0 && r != 100) return err(res, 500, "fail", "Fehler beim Auslösen");
  cJSON* j = cJSON_CreateObject();
  cJSON_AddNumberToObject(j, "ok", 1);
  if (r == 100) {
    TgDevRt& t = rt(s);
    t.cmdQ = qid;
    t.cmdSt = 1;
    t.cmdGate = g;
    t.cmdAt = p_->ms();
    cJSON_AddStringToObject(j, "st", "wait");
    cJSON_AddNumberToObject(j, "q", qid);
  } else {
    cJSON_AddStringToObject(j, "st", "ok");
    cJSON_AddStringToObject(j, "s", stName(gateState(g, nullptr, nullptr, nullptr)));
  }
  res.body = dump(j);
}

// Zugangsdaten für die Fernzugriff-Seite (nur lokal, nur freigegebene Geräte)
void TgCore::apiRemoteLink(int s, const TgReq& q, TgRes& res) {
  if (q.remote) return err(res, 403, "remote", "Nur im WLAN „Tobias“ oder im Heimnetz");
  if (!(dev_[s].flags & F_REMOTE)) return err(res, 403, "remote", "Internet-Zugriff für dieses Gerät ist nicht freigegeben – Admin fragen");
  if (node_ != 1 || !remote_.on || !remote_.sys[0]) return err(res, 409, "off", node_ != 1 ? "Bitte mit ESP Haupttor verbinden" : "Fernzugriff ist noch nicht eingerichtet (Admin)");
  cJSON* j = cJSON_CreateObject();
  cJSON_AddNumberToObject(j, "ok", 1);
  cJSON_AddStringToObject(j, "h", TG_MQTT_HOST);
  cJSON_AddNumberToObject(j, "port", TG_MQTT_WSS_PORT);
  cJSON_AddStringToObject(j, "u", remote_.user);
  cJSON_AddStringToObject(j, "pw", remote_.pass);
  cJSON_AddStringToObject(j, "s", remote_.sys);
  cJSON_AddStringToObject(j, "n", set_.sysName);
  res.body = dump(j);
}

void TgCore::apiMe(int s, const TgReq& q, TgRes& res) {
  cJSON* b = cJSON_ParseWithLength(q.body, q.bodyLen);
  if (!b) return err(res, 400, "json", "Ungültige Anfrage");
  char name[24];
  bool ok = cleanName(jstr(b, "name"), name, sizeof name);
  cJSON_Delete(b);
  if (!ok) return err(res, 400, "name", "Bitte einen Namen eingeben");
  scpy(dev_[s].name, name, sizeof dev_[s].name);
  touchDev(s);
  changed();
  res.body = "{\"ok\":1}";
}

void TgCore::apiLogout(int s, TgRes& res) {
  TgDevice& d = dev_[s];
  if (d.role == ROLE_ADMIN) {
    int admins = 0;
    for (auto& x : dev_)
      if (x.id && x.role == ROLE_ADMIN && !(x.flags & F_BLOCKED)) admins++;
    if (admins <= 1) return err(res, 409, "lastadmin", "Du bist der einzige Admin – erst einen anderen Admin anlegen");
  }
  logEvent(LOG_DEVICE, 0xFF, SRC_APP, d.id, d.name, "abgemeldet");
  delDev(s);
  rt(s);
  changed();
  res.body = "{\"ok\":1}";
}

// ---------------------------------------------------------------- Admin
void TgCore::appendLogJson(void* arrv, const TgLogRec& r) {
  cJSON* o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "t", r.t);
  cJSON_AddNumberToObject(o, "up", r.up);
  cJSON_AddNumberToObject(o, "ty", r.type);
  cJSON_AddNumberToObject(o, "nd", r.node);
  cJSON_AddNumberToObject(o, "g", r.gate == 0xFF ? -1 : r.gate);
  cJSON_AddNumberToObject(o, "s", r.src);
  char ih[9];
  hex32(r.dev, ih);
  cJSON_AddStringToObject(o, "d", r.dev ? ih : "");
  cJSON_AddStringToObject(o, "w", r.who);
  cJSON_AddStringToObject(o, "x", r.txt);
  cJSON_AddItemToArray((cJSON*)arrv, o);
}

static cJSON* devJson(const TgDevice& d, const TgDevRt& r, uint32_t ms, bool isMe) {
  cJSON* o = cJSON_CreateObject();
  char ih[9], m[18];
  hex32(d.id, ih);
  cJSON_AddStringToObject(o, "id", ih);
  cJSON_AddStringToObject(o, "n", d.name);
  cJSON_AddNumberToObject(o, "r", d.role);
  cJSON_AddNumberToObject(o, "fl", d.flags);
  cJSON_AddNumberToObject(o, "g", d.gates);
  cJSON_AddNumberToObject(o, "vu", d.validUntil);
  cJSON_AddNumberToObject(o, "cr", d.created);
  cJSON* w = cJSON_AddArrayToObject(o, "w");
  for (int i = 0; i < 2; i++) {
    cJSON* x = cJSON_CreateArray();
    cJSON_AddItemToArray(x, cJSON_CreateNumber(d.win[i].days));
    cJSON_AddItemToArray(x, cJSON_CreateNumber(d.win[i].from));
    cJSON_AddItemToArray(x, cJSON_CreateNumber(d.win[i].to));
    cJSON_AddItemToArray(w, x);
  }
  cJSON* ac = cJSON_AddArrayToObject(o, "ac");
  for (int g = 0; g < TG_GATES; g++) cJSON_AddItemToArray(ac, cJSON_CreateNumber(d.autoClose[g] == AC_DEFAULT ? -1 : d.autoClose[g]));
  cJSON* ao = cJSON_AddObjectToObject(o, "ao");
  cJSON_AddNumberToObject(ao, "g", d.aoGates);
  cJSON_AddNumberToObject(ao, "r", d.aoRssi);
  cJSON_AddNumberToObject(ao, "a", d.aoAway);
  cJSON_AddNumberToObject(ao, "st", r.aoState);
  cJSON_AddNumberToObject(ao, "ago", r.presSeen ? (int)((ms - r.presSeen) / 1000) : -1);
  cJSON_AddNumberToObject(ao, "rssi", r.presRssi);
  macStr(d.macAp, m);
  cJSON_AddStringToObject(o, "mA", macIsZero(d.macAp) ? "" : m);
  macStr(d.macLan, m);
  cJSON_AddStringToObject(o, "mL", macIsZero(d.macLan) ? "" : m);
  cJSON_AddNumberToObject(o, "seen", r.lastSeen ? (int)((ms - r.lastSeen) / 1000) : -1);
  cJSON_AddBoolToObject(o, "me", isMe);
  return o;
}

void TgCore::apiAdmin(int s, const TgReq& q, TgRes& res) {
  const char* a = q.path + 9;
  TgDevice& me = dev_[s];
  uint32_t ms = p_->ms();
  bool tv;
  uint32_t t = now(&tv);
  cJSON* b = cJSON_ParseWithLength(q.body, q.bodyLen);
  if (!b) b = cJSON_CreateObject();
  std::string aad = std::string(q.path);
  std::string raad = std::string("r:") + q.path;
  cJSON* j = cJSON_CreateObject();
  cJSON_AddNumberToObject(j, "ok", 1);

  if (!strcmp(a, "devs")) {
    cJSON* arr = cJSON_AddArrayToObject(j, "devs");
    for (int i = 0; i < TG_MAX_DEVICES; i++)
      if (dev_[i].id) cJSON_AddItemToArray(arr, devJson(dev_[i], rt(i), ms, i == s));
    cJSON_AddNumberToObject(j, "max", TG_MAX_DEVICES);
  } else if (!strcmp(a, "dev-set") || !strcmp(a, "dev-del")) {
    uint32_t id;
    int i = parseHex32(jstr(b, "id"), &id) ? findDev(id) : -1;
    if (i < 0) { cJSON_Delete(b); cJSON_Delete(j); return err(res, 404, "dev", "Gerät nicht gefunden"); }
    TgDevice& d = dev_[i];
    TgDevice nd = d;
    bool del = !strcmp(a, "dev-del");
    char nm[24];
    if (!del) {
      if (jhas(b, "n")) { if (!cleanName(jstr(b, "n"), nm, sizeof nm)) { cJSON_Delete(b); cJSON_Delete(j); return err(res, 400, "name", "Name fehlt"); } scpy(nd.name, nm, sizeof nd.name); }
      if (jhas(b, "r")) { int r = (int)jnum(b, "r", 1); nd.role = r == 2 ? ROLE_ADMIN : ROLE_GUEST; }
      if (jhas(b, "blk")) { if (jnum(b, "blk", 0)) nd.flags |= F_BLOCKED; else nd.flags &= ~F_BLOCKED; }
      if (jhas(b, "appr") && jnum(b, "appr", 0)) nd.flags &= ~F_PENDING;
      if (jhas(b, "g")) nd.gates = ((int)jnum(b, "g", 0)) & TG_ALL_GATES;
      if (jhas(b, "times")) { if (jnum(b, "times", 0)) nd.flags |= F_TIMES; else nd.flags &= ~F_TIMES; }
      cJSON* w = cJSON_GetObjectItemCaseSensitive(b, "w");
      if (cJSON_IsArray(w)) {
        for (int k = 0; k < 2 && k < cJSON_GetArraySize(w); k++) {
          cJSON* x = cJSON_GetArrayItem(w, k);
          if (!cJSON_IsArray(x) || cJSON_GetArraySize(x) != 3) continue;
          int dy = cJSON_GetArrayItem(x, 0)->valueint, fr = cJSON_GetArrayItem(x, 1)->valueint, to = cJSON_GetArrayItem(x, 2)->valueint;
          if (fr < 0 || fr > 1439 || to < 0 || to > 1440) continue;
          nd.win[k].days = dy & 0x7F;
          nd.win[k].from = fr;
          nd.win[k].to = to;
        }
      }
      if (jhas(b, "vu")) { double v = jnum(b, "vu", 0); nd.validUntil = v > 0 ? (uint32_t)v : 0; }
      cJSON* ac = cJSON_GetObjectItemCaseSensitive(b, "ac");
      if (cJSON_IsArray(ac)) {
        for (int g = 0; g < TG_GATES && g < cJSON_GetArraySize(ac); g++) {
          int v = cJSON_GetArrayItem(ac, g)->valueint;
          nd.autoClose[g] = v < 0 ? AC_DEFAULT : v == 0 ? 0 : (uint16_t)(v < 10 ? 10 : v > 14400 ? 14400 : v);
        }
      }
      if (jhas(b, "aoOn")) { if (jnum(b, "aoOn", 0)) nd.flags |= F_AUTOOPEN; else nd.flags &= ~F_AUTOOPEN; }
      if (jhas(b, "rem")) { if (jnum(b, "rem", 0)) nd.flags |= F_REMOTE; else nd.flags &= ~F_REMOTE; }
      if (jhas(b, "aoG")) nd.aoGates = ((int)jnum(b, "aoG", 0)) & TG_ALL_GATES;
      if (jhas(b, "aoR")) { int v = (int)jnum(b, "aoR", -67); nd.aoRssi = v < -95 ? -95 : v > -30 ? -30 : v; }
      if (jhas(b, "aoA")) { int v = (int)jnum(b, "aoA", 10); nd.aoAway = v < 2 ? 2 : v > 120 ? 120 : v; }
      if (jhas(b, "macReset") && jnum(b, "macReset", 0)) { memset(nd.macAp, 0, 6); memset(nd.macLan, 0, 6); }
    }
    // Letzten Admin schützen
    bool losesAdmin = d.role == ROLE_ADMIN && !(d.flags & F_BLOCKED) && (del || nd.role != ROLE_ADMIN || (nd.flags & F_BLOCKED));
    if (losesAdmin) {
      int admins = 0;
      for (auto& x : dev_)
        if (x.id && x.role == ROLE_ADMIN && !(x.flags & (F_BLOCKED | F_PENDING))) admins++;
      if (admins <= 1) { cJSON_Delete(b); cJSON_Delete(j); return err(res, 409, "lastadmin", "Es muss mindestens ein Admin bleiben"); }
    }
    if (del) {
      char t[24];
      snprintf(t, sizeof t, "entfernt: %s", d.name);
      logEvent(LOG_DEVICE, 0xFF, SRC_APP, me.id, me.name, t);
      delDev(i);
    } else {
      bool appr = (d.flags & F_PENDING) && !(nd.flags & F_PENDING);
      d = nd;
      touchDev(i);
      char t[24];
      snprintf(t, sizeof t, "%s%s", appr ? "frei: " : "geändert: ", d.name);
      logEvent(LOG_DEVICE, 0xFF, SRC_APP, me.id, me.name, t);
    }
    rt(i);
    changed();
  } else if (!strcmp(a, "cfg")) {
    cJSON_AddStringToObject(j, "name", set_.sysName);
    cJSON_AddBoolToObject(j, "ga", set_.guestApproval);
    cJSON_AddBoolToObject(j, "acOn", set_.acDefaultOn);
    cJSON_AddNumberToObject(j, "acS", set_.acDefaultS);
    cJSON_AddNumberToObject(j, "ver", set_.ver);
    cJSON* ga = cJSON_AddArrayToObject(j, "gates");
    for (int g = 0; g < TG_GATES; g++) {
      const TgGateCfg& c = set_.gates[g];
      cJSON* o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "i", g);
      cJSON_AddStringToObject(o, "n", c.name);
      cJSON_AddNumberToObject(o, "p", c.pulseMs);
      cJSON_AddNumberToObject(o, "r", c.runS);
      cJSON_AddNumberToObject(o, "sp", c.sensorPin);
      cJSON_AddBoolToObject(o, "si", c.sensorInv);
      cJSON_AddBoolToObject(o, "en", c.enabled);
      cJSON_AddNumberToObject(o, "own", TG_GATE_DEF[g].node);
      cJSON_AddNumberToObject(o, "pin", TG_GATE_DEF[g].pin);
      int8_t sen = -1;
      gateState(g, &sen, nullptr, nullptr);
      cJSON_AddNumberToObject(o, "sen", sen);
      cJSON_AddItemToArray(ga, o);
    }
    cJSON* sp = cJSON_AddArrayToObject(j, "pins");
    for (int8_t p : TG_SENSOR_PINS) cJSON_AddItemToArray(sp, cJSON_CreateNumber(p));
  } else if (!strcmp(a, "cfg-set")) {
    TgSettings old = set_;
    if (jhas(b, "name")) { char nm[24]; if (cleanName(jstr(b, "name"), nm, sizeof nm)) scpy(set_.sysName, nm, sizeof set_.sysName); }
    if (jhas(b, "ga")) set_.guestApproval = jnum(b, "ga", 0) ? 1 : 0;
    if (jhas(b, "acOn")) set_.acDefaultOn = jnum(b, "acOn", 0) ? 1 : 0;
    if (jhas(b, "acS")) { int v = (int)jnum(b, "acS", 300); set_.acDefaultS = v < 10 ? 10 : v > 14400 ? 14400 : v; }
    cJSON* ga = cJSON_GetObjectItemCaseSensitive(b, "gates");
    if (cJSON_IsArray(ga)) {
      for (int k = 0; k < cJSON_GetArraySize(ga); k++) {
        cJSON* o = cJSON_GetArrayItem(ga, k);
        int g = (int)jnum(o, "i", -1);
        if (g < 0 || g >= TG_GATES) continue;
        TgGateCfg& c = set_.gates[g];
        char nm[20];
        if (jhas(o, "n") && cleanName(jstr(o, "n"), nm, sizeof nm)) scpy(c.name, nm, sizeof c.name);
        if (jhas(o, "p")) { int v = (int)jnum(o, "p", 800); c.pulseMs = v < 200 ? 200 : v > 3000 ? 3000 : v; }
        if (jhas(o, "r")) { int v = (int)jnum(o, "r", 20); c.runS = v < 3 ? 3 : v > 120 ? 120 : v; }
        if (jhas(o, "si")) c.sensorInv = jnum(o, "si", 0) ? 1 : 0;
        if (jhas(o, "en")) c.enabled = jnum(o, "en", 1) ? 1 : 0;
        if (jhas(o, "sp")) {
          int v = (int)jnum(o, "sp", -1);
          bool okp = v == -1;
          for (int8_t p : TG_SENSOR_PINS)
            if (p == v) okp = true;
          if (okp) c.sensorPin = v;
        }
      }
    }
    touchSet();
    changed();
    applyPlatformCfg(old);
    logEvent(LOG_SETTINGS, 0xFF, SRC_APP, me.id, me.name, "Einstellungen");
  } else if (!strcmp(a, "pins")) {
    cJSON* in = openBox(me.key, b, aad.c_str());
    if (!in) { cJSON_Delete(b); cJSON_Delete(j); return err(res, 400, "box", "Daten beschädigt"); }
    TgSettings ns = set_;
    bool ok = true, any = false;
    if (jhas(in, "av")) { ok = ok && readHexField(in, "as", ns.adminSalt, 16) && readHexField(in, "av", ns.adminV, 32); any = true; }
    if (jhas(in, "gv")) { ok = ok && readHexField(in, "gs", ns.guestSalt, 16) && readHexField(in, "gv", ns.guestV, 32); any = true; }
    cJSON_Delete(in);
    if (!ok || !any || tgc::equal(ns.adminV, ns.guestV, 32)) { cJSON_Delete(b); cJSON_Delete(j); return err(res, 400, "input", "Ungültige PIN (Admin- und Gast-PIN müssen verschieden sein)"); }
    set_ = ns;
    touchSet();
    int removed = 0;
    if (jnum(b, "lo", 0)) {
      for (int i = 0; i < TG_MAX_DEVICES; i++)
        if (i != s && dev_[i].id) { delDev(i); rt(i); removed++; }
    }
    changed();
    logEvent(LOG_SETTINGS, 0xFF, SRC_APP, me.id, me.name, removed ? "PIN geändert, Geräte ab" : "PIN geändert");
    cJSON_AddNumberToObject(j, "removed", removed);
  } else if (!strcmp(a, "codes") || !strcmp(a, "code-new")) {
    cJSON* made = nullptr;
    if (!strcmp(a, "code-new")) {
      int type = (int)jnum(b, "t", 1), k = (int)jnum(b, "k", 1);
      // Einlösefrist in Sekunden ("vs", 0 = unbegrenzt); älteres "h" (Stunden) geht weiter
      double vsd = jhas(b, "vs") ? jnum(b, "vs", 86400) : jnum(b, "h", 24) * 3600.0;
      uint32_t vs = vsd <= 0 ? 0 : vsd < 60 ? 60 : vsd > 366.0 * 86400 ? 366u * 86400u : (uint32_t)vsd;
      if (type != CODE_GATE && type != CODE_GUEST) type = CODE_GATE;
      k = k < 1 ? 1 : k > 5 ? 5 : k;
      if (vs > 0 && !tv) { cJSON_Delete(b); cJSON_Delete(j); return err(res, 409, "clock", "Bitte zuerst die Uhr stellen (Einstellungen → Uhrzeit)"); }
      int freeN = 0;
      for (auto& c : code_)
        if (!c.id) freeN++;
      if (freeN < k) { cJSON_Delete(b); cJSON_Delete(j); return err(res, 409, "full", "Maximal 20 Codes – bitte alte löschen"); }
      made = cJSON_CreateArray();
      for (int n = 0; n < k; n++) {
        int i = 0;
        while (code_[i].id) i++;
        TgCode& c = code_[i];
        memset(&c, 0, sizeof c);
        do { c.id = tgc::random32(); } while (!c.id);
        c.type = type;
        int g = (int)jnum(b, "g", 0);
        c.gate = g < 0 || g >= TG_GATES ? 0 : g;
        double ac = jnum(b, "ac", 300);
        c.closeAfter = ac <= 0 ? 0 : ac < 10 ? 10 : ac > 65535 ? 65535 : (uint16_t)ac;
        c.gates = ((int)jnum(b, "gs", TG_GUEST_DEFAULT_GATES)) & TG_ALL_GATES;
        // Gast-Zugang: Dauer in Sekunden ("ds", 0 = unbegrenzt), gespeichert als Zahl + Einheit
        double ds = jhas(b, "ds") ? jnum(b, "ds", 86400) : jnum(b, "d", 1) * 86400.0;
        if (ds <= 0) { c.guestDays = 0; c._r = 0; }
        else {
          if (ds > 3650.0 * 86400) ds = 3650.0 * 86400;
          uint32_t sec = (uint32_t)ds;
          if (sec % 86400 == 0) { c._r = 0; c.guestDays = sec / 86400; }
          else if (sec % 3600 == 0 && sec / 3600 <= 65535) { c._r = 2; c.guestDays = sec / 3600; }
          else { uint32_t m = (sec + 59) / 60; if (m > 65535) { c._r = 2; c.guestDays = (sec + 3599) / 3600; } else { c._r = 1; c.guestDays = m; } }
        }
        char nt[20];
        if (cleanName(jstr(b, "n"), nt, sizeof nt)) scpy(c.note, nt, sizeof c.note);
        c.created = tv ? t : 0;
        c.validUntil = vs > 0 ? t + vs : 0;
        // 10 Ziffern, eindeutig
        bool uniq;
        do {
          uint64_t r = ((uint64_t)tgc::random32() << 32) | tgc::random32();
          snprintf(c.code, sizeof c.code, "%010llu", (unsigned long long)(r % 10000000000ULL));
          uniq = true;
          for (int x = 0; x < TG_MAX_CODES; x++)
            if (x != i && code_[x].id && !strcmp(code_[x].code, c.code)) uniq = false;
        } while (!uniq);
        touchCode(i);
        char idh[9];
        hex32(c.id, idh);
        cJSON_AddItemToArray(made, cJSON_CreateString(idh));
      }
      changed();
      logEvent(LOG_SETTINGS, 0xFF, SRC_APP, me.id, me.name, type == CODE_GATE ? "Tor-Codes erzeugt" : "Gast-Codes erzeugt");
    }
    cJSON* inner = cJSON_CreateObject();
    cJSON* arr = cJSON_AddArrayToObject(inner, "codes");
    for (auto& c : code_) {
      if (!c.id) continue;
      cJSON* o = cJSON_CreateObject();
      char idh[9];
      hex32(c.id, idh);
      cJSON_AddStringToObject(o, "id", idh);
      cJSON_AddNumberToObject(o, "t", c.type);
      cJSON_AddNumberToObject(o, "g", c.gate);
      cJSON_AddNumberToObject(o, "ac", c.closeAfter);
      cJSON_AddNumberToObject(o, "gs", c.gates);
      cJSON_AddNumberToObject(o, "d", c.guestDays);
      cJSON_AddNumberToObject(o, "ds", (double)codeGuestSecs(c));
      cJSON_AddStringToObject(o, "c", c.code);
      cJSON_AddStringToObject(o, "n", c.note);
      cJSON_AddNumberToObject(o, "cr", c.created);
      cJSON_AddNumberToObject(o, "vu", c.validUntil);
      cJSON_AddItemToArray(arr, o);
    }
    if (made) cJSON_AddItemToObject(inner, "new", made);
    cJSON_Delete(j);
    cJSON_Delete(b);
    res.body = sealJson(me.key, inner, raad.c_str());
    return;
  } else if (!strcmp(a, "code-del")) {
    uint32_t id;
    bool found = false;
    if (parseHex32(jstr(b, "id"), &id))
      for (int i = 0; i < TG_MAX_CODES; i++)
        if (code_[i].id == id) { delCode(i); found = true; }
    if (!found) { cJSON_Delete(b); cJSON_Delete(j); return err(res, 404, "code", "Code nicht gefunden"); }
    changed();
  } else if (!strcmp(a, "remote") || !strcmp(a, "remote-set")) {
    if (!strcmp(a, "remote-set")) {
      if (node_ != 1) { cJSON_Delete(b); cJSON_Delete(j); return err(res, 409, "node", "Fernzugriff läuft über ESP Haupttor (Nr. 1) – bitte damit verbinden"); }
      TgRemoteCfg r = remote_;
      r.magic = TG_REMOTE_MAGIC;
      if (jhas(b, "on")) r.on = jnum(b, "on", 0) ? 1 : 0;
      const char* u = jstr(b, "user");
      const char* pw = jstr(b, "pass");
      if (u) scpy(r.user, u, sizeof r.user);
      if (pw && pw[0]) scpy(r.pass, pw, sizeof r.pass);
      if (!r.sys[0] || jnum(b, "newsys", 0)) {
        char h1[9], h2[9];
        hex32(tgc::random32(), h1);
        hex32(tgc::random32(), h2);
        snprintf(r.sys, sizeof r.sys, "%s%s", h1, h2);
      }
      if (r.on && (!r.user[0] || !r.pass[0])) { cJSON_Delete(b); cJSON_Delete(j); return err(res, 400, "input", "Bitte Benutzer und Passwort für den Broker eintragen"); }
      r.ver++;
      remote_ = r;
      p_->save("remote", &remote_, sizeof remote_);
      logEvent(LOG_SETTINGS, 0xFF, SRC_APP, me.id, me.name, r.on ? "Fernzugriff ein" : "Fernzugriff aus");
    }
    char msg[64];
    int st = p_->remoteState(msg, sizeof msg);
    cJSON_AddNumberToObject(j, "node", node_);
    cJSON_AddBoolToObject(j, "on", remote_.on != 0);
    cJSON_AddStringToObject(j, "user", remote_.user);
    cJSON_AddBoolToObject(j, "hasPass", remote_.pass[0] != 0);
    cJSON_AddStringToObject(j, "sys", remote_.sys);
    cJSON_AddStringToObject(j, "host", TG_MQTT_HOST);
    cJSON_AddNumberToObject(j, "st", st);
    cJSON_AddStringToObject(j, "msg", msg);
    TgWifiStatus ws;
    p_->wifiStatus(ws);
    cJSON_AddBoolToObject(j, "sta", ws.staConnected);
  } else if (!strcmp(a, "wifi")) {
    TgWifiStatus ws;
    p_->wifiStatus(ws);
    cJSON* sta = cJSON_AddObjectToObject(j, "sta");
    cJSON_AddBoolToObject(sta, "cfg", set_.staSsid[0] != 0);
    cJSON_AddStringToObject(sta, "ssid", set_.staSsid);
    cJSON_AddBoolToObject(sta, "conn", ws.staConnected);
    cJSON_AddStringToObject(sta, "ip", ws.ip);
    cJSON_AddStringToObject(sta, "gw", ws.gw);
    cJSON_AddNumberToObject(sta, "rssi", ws.rssi);
    cJSON_AddNumberToObject(sta, "ch", ws.channel);
    cJSON* ap = cJSON_AddObjectToObject(j, "ap");
    cJSON_AddStringToObject(ap, "ssid", TG_AP_SSID);
    cJSON_AddNumberToObject(ap, "cl", ws.apClients);
    cJSON_AddStringToObject(j, "host", ws.host);
    cJSON_AddBoolToObject(j, "ntp", ws.ntpOk);
    TgScan sc[24];
    bool busy = false;
    int n = p_->wifiScanResults(sc, 24, &busy);
    cJSON* so = cJSON_AddObjectToObject(j, "scan");
    cJSON_AddBoolToObject(so, "busy", busy);
    cJSON* sr = cJSON_AddArrayToObject(so, "res");
    for (int i = 0; i < n; i++) {
      cJSON* o = cJSON_CreateObject();
      cJSON_AddStringToObject(o, "s", sc[i].ssid);
      cJSON_AddNumberToObject(o, "r", sc[i].rssi);
      cJSON_AddNumberToObject(o, "c", sc[i].ch);
      cJSON_AddBoolToObject(o, "e", sc[i].secure);
      cJSON_AddItemToArray(sr, o);
    }
    cJSON* te = cJSON_AddObjectToObject(j, "test");
    cJSON_AddNumberToObject(te, "st", wifiTesting_ ? 1 : wifiResult_);
    cJSON_AddStringToObject(te, "msg", wifiMsg_);
    cJSON_AddStringToObject(te, "ssid", wifiTesting_ ? wifiNewSsid_ : "");
  } else if (!strcmp(a, "wifi-scan")) {
    p_->wifiScanStart();
  } else if (!strcmp(a, "wifi-set")) {
    cJSON* in = openBox(me.key, b, aad.c_str());
    const char* ss = in ? jstr(in, "s") : nullptr;
    const char* pw = in ? jstr(in, "p") : nullptr;
    bool ok = ss && strlen(ss) >= 1 && strlen(ss) <= 32 && validWifiPass(pw ? pw : "", true);
    if (ok && !wifiTesting_) {
      scpy(wifiNewSsid_, ss, sizeof wifiNewSsid_);
      scpy(wifiNewPass_, pw ? pw : "", sizeof wifiNewPass_);
      wifiTesting_ = true;
      wifiResult_ = 0;
      wifiMsg_[0] = 0;
      p_->wifiTestStart(wifiNewSsid_, wifiNewPass_);
    }
    if (in) cJSON_Delete(in);
    if (!ok) { cJSON_Delete(b); cJSON_Delete(j); return err(res, 400, "input", "WLAN-Name oder Passwort ungültig (8–63 Zeichen)"); }
  } else if (!strcmp(a, "wifi-forget")) {
    TgSettings old = set_;
    set_.staSsid[0] = 0;
    set_.staPass[0] = 0;
    touchSet();
    changed();
    applyPlatformCfg(old);
    logEvent(LOG_SETTINGS, 0xFF, SRC_APP, me.id, me.name, "Heimnetz getrennt");
  } else if (!strcmp(a, "ap-get")) {
    cJSON* inner = cJSON_CreateObject();
    cJSON_AddStringToObject(inner, "s", TG_AP_SSID);
    cJSON_AddStringToObject(inner, "p", set_.apPass);
    cJSON_Delete(j);
    cJSON_Delete(b);
    res.body = sealJson(me.key, inner, raad.c_str());
    return;
  } else if (!strcmp(a, "ap-set")) {
    cJSON* in = openBox(me.key, b, aad.c_str());
    const char* pw = in ? jstr(in, "p") : nullptr;
    bool ok = validWifiPass(pw, false);
    if (ok) {
      TgSettings old = set_;
      scpy(set_.apPass, pw, sizeof set_.apPass);
      touchSet();
      changed();
      applyPlatformCfg(old);
      logEvent(LOG_SETTINGS, 0xFF, SRC_APP, me.id, me.name, "WLAN-Passwort Tobias");
    }
    if (in) cJSON_Delete(in);
    if (!ok) { cJSON_Delete(b); cJSON_Delete(j); return err(res, 400, "input", "Passwort: 8–63 Zeichen"); }
  } else if (!strcmp(a, "time")) {
    double v = jnum(b, "t", 0);
    if (v < 1700000000.0 || v > 4000000000.0) { cJSON_Delete(b); cJSON_Delete(j); return err(res, 400, "input", "Ungültige Zeit"); }
    uint8_t rank = 0;
    p_->unixTime(&rank);
    if (rank < 2) p_->setUnixTime((uint32_t)v, 1);
    logEvent(LOG_SETTINGS, 0xFF, SRC_APP, me.id, me.name, rank < 2 ? "Uhr gestellt" : "Uhr: Internet hat Vorrang");
    sendHelloNow();
  } else if (!strcmp(a, "log")) {
    int off = (int)jnum(b, "off", 0), n = (int)jnum(b, "n", 50);
    n = n < 1 ? 1 : n > 100 ? 100 : n;
    cJSON* arr = cJSON_AddArrayToObject(j, "items");
    for (int i = off; i < off + n && i < logCount_; i++) {
      int idx = (logHead_ - 1 - i + 2 * TG_LOG_RAM) % TG_LOG_RAM;
      appendLogJson(arr, log_[idx]);
    }
    cJSON_AddNumberToObject(j, "total", logCount_);
  } else if (!strcmp(a, "ota")) {
    TgOta o;
    p_->otaStatus(o);
    cJSON* m = cJSON_AddObjectToObject(j, "me");
    cJSON_AddNumberToObject(m, "n", node_);
    cJSON_AddStringToObject(m, "v", TG_VERSION);
    cJSON_AddNumberToObject(m, "st", o.st);
    cJSON_AddNumberToObject(m, "pct", o.pct);
    cJSON_AddStringToObject(m, "msg", o.msg);
    cJSON* pr = cJSON_AddObjectToObject(j, "peer");
    cJSON_AddNumberToObject(pr, "n", link_.paired ? link_.peerNode : (node_ == 1 ? 2 : 1));
    cJSON_AddBoolToObject(pr, "on", peer_.online);
    cJSON_AddStringToObject(pr, "v", peer_.online ? peer_.ver : "");
    cJSON_AddNumberToObject(pr, "st", peer_.online ? peer_.otaSt : 0);
    cJSON_AddNumberToObject(pr, "pct", peer_.online ? peer_.otaPct : 0);
    cJSON* mf = cJSON_AddObjectToObject(j, "man");
    cJSON_AddBoolToObject(mf, "ok", o.manOk);
    cJSON_AddStringToObject(mf, "v", o.manVer);
    cJSON_AddStringToObject(mf, "date", o.manDate);
    cJSON_AddStringToObject(mf, "notes", o.manNotes);
  } else if (!strcmp(a, "ota-check")) {
    p_->otaCheck();
  } else if (!strcmp(a, "ota-go") || !strcmp(a, "reboot")) {
    bool ota = !strcmp(a, "ota-go");
    int n = (int)jnum(b, "node", node_);
    bool peerToo = (n == 0 || (link_.paired && n == link_.peerNode));
    if (peerToo) {
      if (!peer_.online) { cJSON_Delete(b); cJSON_Delete(j); return err(res, 503, "offline", "Der andere ESP32 ist nicht erreichbar"); }
      sendPeerCmd(ota ? ACT_OTA : ACT_REBOOT, me.id, me.name);
    }
    if (n == 0 || n == node_) {
      if (ota) p_->otaStart();
      else { logEvent(LOG_SYSTEM, 0xFF, SRC_APP, me.id, me.name, "Neustart"); p_->reboot(1500); }
    }
  } else if (!strcmp(a, "pair")) {
    tgc::x25519Keypair(pairPriv_, pairPub_);
    tgc::random(pairNonce_, 8);
    pairState_ = 1;
    pairUntil_ = ms + 120000;
    if (!pairUntil_) pairUntil_ = 1;
    pairLastTx_ = 0;
    tentValid_ = false;
    logEvent(LOG_SYSTEM, 0xFF, SRC_APP, me.id, me.name, "Kopplung gestartet");
  } else if (!strcmp(a, "link")) {
    char m[18];
    macStr(link_.peerMac, m);
    cJSON_AddBoolToObject(j, "paired", link_.paired);
    cJSON_AddBoolToObject(j, "on", peer_.online);
    cJSON_AddNumberToObject(j, "node", link_.paired ? link_.peerNode : (node_ == 1 ? 2 : 1));
    cJSON_AddNumberToObject(j, "me", node_);
    cJSON_AddStringToObject(j, "mac", link_.paired ? m : "");
    uint8_t mm[6];
    p_->myMac(mm);
    macStr(mm, m);
    cJSON_AddStringToObject(j, "myMac", m);
    cJSON_AddNumberToObject(j, "rssi", peer_.online ? peer_.rssi : 0);
    cJSON_AddNumberToObject(j, "ch", p_->linkChannel());
    cJSON_AddStringToObject(j, "v", peer_.online ? peer_.ver : "");
    cJSON_AddBoolToObject(j, "sync", peer_.online && peer_.cfgHash == cfgHash());
    cJSON_AddNumberToObject(j, "ver", set_.clock);
    if (link_.paired) {
      uint8_t h[32];
      tgc::sha256(link_.key, 32, h);
      char code[8];
      snprintf(code, sizeof code, "%04u", (unsigned)(((h[0] << 8) | h[1]) % 10000));
      cJSON_AddStringToObject(j, "code", code);
    }
    cJSON* pa = cJSON_AddObjectToObject(j, "pair");
    cJSON_AddBoolToObject(pa, "act", pairingActive());
    cJSON_AddNumberToObject(pa, "st", pairState_);
    cJSON_AddNumberToObject(pa, "rem", pairingActive() ? (int)((pairUntil_ - ms) / 1000) : 0);
  } else if (!strcmp(a, "unpair")) {
    memset(&link_, 0, sizeof link_);
    dirtyLink_ = true;
    flush();
    peer_ = TgPeer();
    pairState_ = 0;
    logEvent(LOG_SYSTEM, 0xFF, SRC_APP, me.id, me.name, "Kopplung gelöst");
  } else if (!strcmp(a, "factory")) {
    const char* c = jstr(b, "confirm");
    if (!c || strcmp(c, "RESET")) { cJSON_Delete(b); cJSON_Delete(j); return err(res, 400, "confirm", "Bitte RESET eingeben"); }
    p_->eraseAll();
    p_->reboot(1500);
  } else {
    cJSON_Delete(b);
    cJSON_Delete(j);
    return err(res, 404, "notfound", "Unbekannte Funktion");
  }
  cJSON_Delete(b);
  res.body = dump(j);
}

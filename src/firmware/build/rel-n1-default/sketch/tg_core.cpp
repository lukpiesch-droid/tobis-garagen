#line 1 "/home/claude/tobi/firmware/TobiGarage/tg_core.cpp"
// Garage Tobi – Kern: Daten, Rechte, Tore, Auto-Zu/Auto-Auf, Funkverbindung, Abgleich
#include "tg_core.h"
#include "tg_crypto.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// ---------------------------------------------------------------- Hilfen
static void scpy(char* d, const char* s, size_t n) {
  if (!s) s = "";
  size_t l = strlen(s);
  if (l >= n) {
    l = n - 1;
    while (l > 0 && ((uint8_t)s[l] & 0xC0) == 0x80) l--;  // UTF-8 nicht zerschneiden
  }
  memcpy(d, s, l);
  d[l] = 0;
}
static bool macZero(const uint8_t* m) {
  for (int i = 0; i < 6; i++)
    if (m[i]) return false;
  return true;
}
static void putU32(uint8_t* p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static uint32_t getU32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static void putU16(uint8_t* p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
static uint16_t getU16(const uint8_t* p) { return p[0] | (p[1] << 8); }

// "13.2.1" -> vergleichbare Zahl (ohne sscanf, spart Flash)
static const char* readNum(const char* p, unsigned* out) {
  unsigned v = 0;
  while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0');
  *out = v;
  return p;
}
uint32_t tgParseVersion(const char* v) {
  unsigned a = 0, b = 0, c = 0;
  if (!v) return 0;
  v = readNum(v, &a);
  if (*v == '.') v = readNum(v + 1, &b);
  if (*v == '.') readNum(v + 1, &c);
  return (a << 20) | (b << 10) | c;
}
static bool parseIp4(const char* s, uint32_t* out) {
  unsigned p[4];
  for (int i = 0; i < 4; i++) {
    const char* e = readNum(s, &p[i]);
    if (e == s || p[i] > 255 || (i < 3 && *e != '.')) return false;
    s = e + (i < 3 ? 1 : 0);
  }
  *out = p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
  return true;
}


#define CHUNK 200
#define BLOB_MAGIC 0x32424754u  // "TGB2"

// ---------------------------------------------------------------- Aufbau
TgCore::TgCore(TgPlatform* p, uint8_t node) : p_(p), node_(node) {
  memset(&set_, 0, sizeof set_);
  memset(dev_, 0, sizeof dev_);
  memset(code_, 0, sizeof code_);
  memset(&link_, 0, sizeof link_);
  memset(tomb_, 0, sizeof tomb_);
  memset(log_, 0, sizeof log_);
  memset(fails_, 0, sizeof fails_);
  memset(pend_, 0, sizeof pend_);
  memset(rxMap_, 0, sizeof rxMap_);
}

void TgCore::defaults() {
  memset(&set_, 0, sizeof set_);
  set_.magic = TG_SET_MAGIC;
  set_.format = TG_SET_FORMAT;
  set_.acDefaultS = 300;
  set_.pbkdfIter = TG_PBKDF_ITER;
  tgc::random(set_.adminSalt, 16);
  tgc::random(set_.guestSalt, 16);
  scpy(set_.apPass, TG_AP_DEFAULT_PASS, sizeof set_.apPass);
  scpy(set_.sysName, "Garage", sizeof set_.sysName);
  for (int g = 0; g < TG_GATES; g++) {
    TgGateCfg& c = set_.gates[g];
    scpy(c.name, TG_GATE_DEF[g].name, sizeof c.name);
    c.pulseMs = TG_PULSE_DEFAULT_MS;
    c.runS = TG_RUN_DEFAULT_S;
    c.sensorPin = -1;
    c.enabled = 1;
  }
}

void TgCore::loadAll() {
  TgSettings s;
  if (p_->load("set", &s, sizeof s) && s.magic == TG_SET_MAGIC && s.format == TG_SET_FORMAT) set_ = s;
  else defaults();
  if (!p_->load("dev", dev_, sizeof dev_)) memset(dev_, 0, sizeof dev_);
  if (!p_->load("code", code_, sizeof code_)) memset(code_, 0, sizeof code_);
  if (!p_->load("tomb", tomb_, sizeof tomb_)) memset(tomb_, 0, sizeof tomb_);
  if (!p_->load("remote", &remote_, sizeof remote_) || remote_.magic != TG_REMOTE_MAGIC) memset(&remote_, 0, sizeof remote_);
  TgLinkCfg l;
  if (p_->load("link", &l, sizeof l) && l.magic == TG_LINK_MAGIC) link_ = l;
  else memset(&link_, 0, sizeof link_);
}

void TgCore::begin() {
  do { boot_ = tgc::random32(); } while (!boot_);
  snprintf(bootHex_, sizeof bootHex_, "%08x", (unsigned)boot_);
  tgc::x25519Keypair(srvPriv_, srvPub_);
  tgc::toHex(srvPub_, 32, srvPubHex_);
  myChal_ = tgc::random32();
  loadAll();
  for (int i = 0; i < TG_MAX_DEVICES; i++) drt_[i].id = dev_[i].id;
  int n = p_->logLoad(log_, TG_LOG_RAM);
  if (n < 0) n = 0;
  if (n > TG_LOG_RAM) n = TG_LOG_RAM;
  logCount_ = n;
  logHead_ = n % TG_LOG_RAM;
  for (int g = 0; g < TG_GATES; g++)
    if (TG_GATE_DEF[g].node == node_ && set_.gates[g].sensorPin >= 0) p_->sensorSetup(set_.gates[g].sensorPin);
  updateWatchList();
  char t[24];
  snprintf(t, sizeof t, "Start V%s", TG_VERSION);
  logEvent(LOG_SYSTEM, 0xFF, SRC_SYSTEM, 0, "System", t);
}

uint32_t TgCore::now(bool* valid) {
  uint8_t rank = 0;
  uint32_t t = p_->unixTime(&rank);
  if (valid) *valid = rank > 0 && t > 1700000000u;
  return t;
}

void TgCore::flush() {
  if (dirtySet_) p_->save("set", &set_, sizeof set_);
  if (dirtyDev_) p_->save("dev", dev_, sizeof dev_);
  if (dirtyCode_) p_->save("code", code_, sizeof code_);
  if (dirtyLink_) p_->save("link", &link_, sizeof link_);
  if (dirtyTomb_) p_->save("tomb", tomb_, sizeof tomb_);
  dirtySet_ = dirtyDev_ = dirtyCode_ = dirtyLink_ = dirtyTomb_ = false;
}

// ---- Änderungsstände (für den Abgleich zwischen Nr. 1 und Nr. 2)
uint32_t TgCore::nextVer() {
  set_.clock++;
  dirtySet_ = true;
  return set_.clock;
}
void TgCore::touchSet() { set_.ver = nextVer(); dirtySet_ = true; }
void TgCore::touchDev(int s) { dev_[s].ver = nextVer(); dirtyDev_ = true; }
void TgCore::touchCode(int i) { code_[i].ver = nextVer(); dirtyCode_ = true; }
void TgCore::delDev(int s) {
  if (dev_[s].id) addTomb(dev_[s].id, nextVer(), 1);
  memset(&dev_[s], 0, sizeof dev_[s]);
  dirtyDev_ = true;
}
void TgCore::delCode(int i) {
  if (code_[i].id) addTomb(code_[i].id, nextVer(), 2);
  memset(&code_[i], 0, sizeof code_[i]);
  dirtyCode_ = true;
}
int TgCore::findTomb(uint32_t id, uint8_t kind) const {
  for (int i = 0; i < TG_MAX_TOMBS; i++)
    if (tomb_[i].id == id && tomb_[i].kind == kind) return i;
  return -1;
}
void TgCore::addTomb(uint32_t id, uint32_t ver, uint8_t kind) {
  int i = findTomb(id, kind);
  if (i >= 0) {
    if (ver > tomb_[i].ver) { tomb_[i].ver = ver; dirtyTomb_ = true; }
    return;
  }
  int best = 0;
  for (int k = 0; k < TG_MAX_TOMBS; k++) {
    if (!tomb_[k].id) { best = k; break; }
    if (tomb_[k].ver < tomb_[best].ver) best = k;
  }
  memset(&tomb_[best], 0, sizeof tomb_[best]);
  tomb_[best].id = id;
  tomb_[best].ver = ver;
  tomb_[best].kind = kind;
  dirtyTomb_ = true;
}
void TgCore::changed() {
  flush();
  updateWatchList();
  hashDirty_ = true;
  if (peer_.online) {
    if (txBlob_) pushAgain_ = true;
    else startPush();
  }
}

int TgCore::findDev(uint32_t id) const {
  if (!id) return -1;
  for (int i = 0; i < TG_MAX_DEVICES; i++)
    if (dev_[i].id == id) return i;
  return -1;
}
int TgCore::freeDevSlot() const {
  for (int i = 0; i < TG_MAX_DEVICES; i++)
    if (!dev_[i].id) return i;
  return -1;
}
TgDevRt& TgCore::rt(int s) {
  if (drt_[s].id != dev_[s].id) {
    drt_[s] = TgDevRt();
    drt_[s].id = dev_[s].id;
  }
  return drt_[s];
}

bool TgCore::maintenance() const { return maintUntil_ && (int32_t)(maintUntil_ - p_->ms()) > 0; }
bool TgCore::pairingActive() const { return pairUntil_ && (int32_t)(pairUntil_ - p_->ms()) > 0; }
int TgCore::ledPattern() const {
  if (pairingActive()) return 2;
  if (maintenance()) return 1;
  if (!set_.setupDone) return 3;
  return 0;
}

void TgCore::logEvent(uint8_t type, uint8_t gate, uint8_t src, uint32_t dev, const char* who, const char* txt) {
  TgLogRec r;
  memset(&r, 0, sizeof r);
  bool tv;
  uint32_t t = now(&tv);
  r.t = tv ? t : 0;
  r.up = p_->ms() / 1000;
  r.type = type;
  r.node = node_;
  r.gate = gate;
  r.src = src;
  r.dev = dev;
  scpy(r.who, who, sizeof r.who);
  scpy(r.txt, txt, sizeof r.txt);
  log_[logHead_] = r;
  logHead_ = (logHead_ + 1) % TG_LOG_RAM;
  if (logCount_ < TG_LOG_RAM) logCount_++;
  p_->logAppend(r);
  forwardLog(r);
}

// ---------------------------------------------------------------- Rechte
bool TgCore::canUse(int s, int g, const char** why) {
  static const char* dummy;
  if (!why) why = &dummy;
  *why = "";
  const TgDevice& d = dev_[s];
  if (g < 0 || g >= TG_GATES || !set_.gates[g].enabled) { *why = "Tor ist deaktiviert"; return false; }
  if (d.flags & F_BLOCKED) { *why = "Gerät gesperrt"; return false; }
  if (d.flags & F_PENDING) { *why = "Wartet auf Freigabe"; return false; }
  if (d.role == ROLE_ADMIN) return true;
  if (!(d.gates & (1 << g))) { *why = "Keine Berechtigung"; return false; }
  bool tv;
  uint32_t t = now(&tv);
  if (d.validUntil) {
    if (!tv) { *why = "Uhr nicht gestellt"; return false; }
    if (t > d.validUntil) { *why = "Zugang abgelaufen"; return false; }
  }
  if (d.flags & F_TIMES) {
    if (!tv) { *why = "Uhr nicht gestellt"; return false; }
    int wd = 0, mn = 0;
    p_->localTime(t, &wd, &mn);
    bool ok = false;
    for (int i = 0; i < 2 && !ok; i++) {
      const TgWin& w = d.win[i];
      if (!w.days || w.from == w.to) continue;
      if (w.from < w.to) ok = (w.days & (1 << wd)) && mn >= w.from && mn < w.to;
      else if (mn >= w.from) ok = w.days & (1 << wd);
      else if (mn < w.to) ok = w.days & (1 << ((wd + 6) % 7));
    }
    if (!ok) { *why = "Außerhalb der Zeiten"; return false; }
  }
  return true;
}

bool TgCore::gateVisible(int s, int g) {
  if (!set_.gates[g].enabled) return false;
  if (dev_[s].role == ROLE_ADMIN) return true;
  return dev_[s].gates & (1 << g);
}

uint16_t TgCore::autoCloseFor(int s, int g) {
  uint16_t v = dev_[s].autoClose[g];
  if (v == AC_DEFAULT) return set_.acDefaultOn ? set_.acDefaultS : 0;
  return v;
}

// ---------------------------------------------------------------- Tore
bool TgCore::gateOnline(int g) const { return TG_GATE_DEF[g].node == node_ || peer_.online; }

int8_t TgCore::readSensor(int g) {
  const TgGateCfg& c = set_.gates[g];
  if (c.sensorPin < 0 || TG_GATE_DEF[g].node != node_) return -1;
  int raw = p_->sensorRaw(c.sensorPin);
  if (raw < 0) return -1;
  bool closed = raw == 0;
  if (c.sensorInv) closed = !closed;
  return closed ? 1 : 0;
}

uint8_t TgCore::gateState(int g, int8_t* sensor, int32_t* acRemain, uint8_t* busy) {
  uint32_t ms = p_->ms();
  if (TG_GATE_DEF[g].node == node_) {
    TgGateRt& r = grt_[g];
    if (sensor) *sensor = r.sensor;
    if (acRemain) *acRemain = r.acAt ? (int32_t)((int32_t)(r.acAt - ms) + 999) / 1000 : -1;
    if (acRemain && *acRemain < 0 && r.acAt) *acRemain = 0;
    if (busy) *busy = (int32_t)(r.lockUntil - ms) > 0;
    return r.est;
  }
  const TgRemoteGate& r = rg_[g];
  if (sensor) *sensor = r.sensor;
  if (acRemain) *acRemain = r.acRemain;
  if (busy) *busy = r.busy;
  return peer_.online ? r.est : GS_UNKNOWN;
}

int TgCore::execGate(int g, uint8_t act, uint8_t src, uint32_t devId, const char* who, uint16_t ac) {
  if (g < 0 || g >= TG_GATES || TG_GATE_DEF[g].node != node_) return 2;
  TgGateRt& r = grt_[g];
  uint32_t ms = p_->ms();
  if (act == ACT_CANCEL) {
    if (r.acAt) {
      r.acAt = 0;
      logEvent(LOG_ACCANCEL, g, src, devId, who, "Auto-Zu abgebrochen");
    }
    return 0;
  }
  if (act == ACT_MARK) {
    // Geschätzten Zustand von Hand korrigieren (ohne Sensor kann die Schätzung danebenliegen)
    uint8_t to = ac == GS_OPEN ? GS_OPEN : GS_CLOSED;
    r.est = to;
    r.estSince = ms;
    r.lastDir = to == GS_OPEN ? 1 : 2;
    if (to == GS_CLOSED) r.acAt = 0;
    logEvent(LOG_GATE, g, src, devId, who, to == GS_OPEN ? "Zustand korrigiert: offen" : "Zustand korrigiert: zu");
    sendHelloNow();
    return 0;
  }
  if (act != ACT_PULSE && act != ACT_OPEN) return 3;
  if ((int32_t)(r.lockUntil - ms) > 0) return 1;
  const TgGateCfg& c = set_.gates[g];
  // Richtung abschätzen (Impulsfolge Auf – Stopp – Zu – Stopp – Auf)
  uint8_t next;
  if (r.sensor == 1) next = GS_OPENING;
  else if (r.sensor == 0 && (r.est == GS_OPEN || r.est == GS_UNKNOWN || r.est == GS_CLOSED)) next = GS_CLOSING;
  else {
    switch (r.est) {
      case GS_OPEN: next = GS_CLOSING; break;
      case GS_OPENING:
      case GS_CLOSING: next = GS_STOPPED; break;
      case GS_STOPPED: next = r.lastDir == 1 ? GS_CLOSING : GS_OPENING; break;
      default: next = GS_OPENING;
    }
  }
  // "Öffnen"-Absicht (Besucher-Code, Auto-Auf): nie ein offenes/fahrendes Tor anstoßen
  if (act == ACT_OPEN && next != GS_OPENING) return 5;
  p_->relayPulse(TG_GATE_DEF[g].pin, c.pulseMs);
  r.pulseUntil = ms + c.pulseMs;
  r.lockUntil = r.pulseUntil + TG_LOCKOUT_MS;
  if (next == GS_STOPPED) r.lastDir = r.est == GS_OPENING ? 1 : 2;
  if (next == GS_OPENING) r.lastDir = 1;
  if (next == GS_CLOSING) r.lastDir = 2;
  r.est = next;
  r.estSince = ms;
  const char* what = next == GS_OPENING ? "öffnet" : next == GS_CLOSING ? "schließt" : "Stopp";
  if (next == GS_OPENING && ac > 0) {
    uint32_t minMs = (uint32_t)c.runS * 1000 + 1500;
    uint32_t want = (uint32_t)ac * 1000;
    r.acAt = ms + (want > minMs ? want : minMs);
    if (!r.acAt) r.acAt = 1;
    r.acBy = devId;
    scpy(r.acWho, who, sizeof r.acWho);
  } else if (next != GS_OPENING) {
    r.acAt = 0;
  }
  uint8_t lt = src == SRC_AUTOCLOSE ? LOG_AUTOCLOSE : src == SRC_AUTOOPEN ? LOG_AUTOOPEN : src == SRC_CODE ? LOG_CODE : LOG_GATE;
  char txt[24];
  if (next == GS_OPENING && ac > 0) snprintf(txt, sizeof txt, "%s · Auto-Zu %u s", what, (unsigned)ac);
  else scpy(txt, what, sizeof txt);
  logEvent(lt, g, src, devId, who, txt);
  return 0;
}

void TgCore::gateTick() {
  uint32_t ms = p_->ms();
  bool poll = (int32_t)(ms - lastSensorPoll_) >= 100;
  if (poll) lastSensorPoll_ = ms;
  for (int g = 0; g < TG_GATES; g++) {
    if (TG_GATE_DEF[g].node != node_) continue;
    TgGateRt& r = grt_[g];
    const TgGateCfg& c = set_.gates[g];
    uint32_t runMs = (uint32_t)c.runS * 1000;
    if (poll) {
      int8_t raw = readSensor(g);
      if (raw != r.sensorPrev) { r.sensorPrev = raw; r.sensorChange = ms; }
      if (raw != r.sensor && (ms - r.sensorChange) >= 300) {
        int8_t old = r.sensor;
        r.sensor = raw;
        if (raw == 1) {
          if (r.est != GS_CLOSED) {
            r.est = GS_CLOSED; r.estSince = ms;
            if (r.acAt) r.acAt = 0;
          }
        } else if (raw == 0 && old == 1) {
          if (r.est != GS_OPENING) { r.est = GS_OPENING; r.estSince = ms; r.lastDir = 1; }
        }
      }
    }
    uint32_t el = ms - r.estSince;
    if (r.est == GS_OPENING && el > runMs) { r.est = GS_OPEN; r.estSince = ms; }
    if (r.est == GS_CLOSING && el > runMs + (r.sensor >= 0 ? 5000 : 0)) {
      r.est = r.sensor == 0 ? GS_OPEN : GS_CLOSED;
      r.estSince = ms;
    }
    if (r.acAt && (int32_t)(ms - r.acAt) >= 0) {
      if ((int32_t)(r.lockUntil - ms) > 0) continue;
      if (r.est == GS_OPENING) { r.acAt = r.estSince + runMs + 1000; if (!r.acAt) r.acAt = 1; continue; }
      bool open = r.sensor >= 0 ? r.sensor == 0 : (r.est == GS_OPEN);
      uint32_t by = r.acBy;
      char who[24];
      scpy(who, r.acWho, sizeof who);
      r.acAt = 0;
      if (open) {
        char w2[24];
        snprintf(w2, sizeof w2, "Auto-Zu");
        execGate(g, ACT_PULSE, SRC_AUTOCLOSE, by, w2, 0);
      }
    }
  }
}

int TgCore::requestGate(int slot, int g, uint8_t act, uint8_t src, const char* who, uint16_t ac, uint16_t* qOut) {
  uint32_t devId = slot >= 0 ? dev_[slot].id : 0;
  if (TG_GATE_DEF[g].node == node_) return execGate(g, act, src, devId, who, ac);
  if (!peer_.online) return 4;
  uint16_t q = nextQ_++;
  if (!nextQ_) nextQ_ = 1;
  uint8_t pt[40];
  memset(pt, 0, sizeof pt);
  putU16(pt, q);
  pt[2] = act;
  pt[3] = g;
  putU32(pt + 4, devId);
  putU16(pt + 8, ac);
  pt[10] = src;
  scpy((char*)pt + 11, who, 24);
  sendSealed(FT_CMD, pt, 35);
  // Merken für die Antwort
  int best = 0;
  for (int i = 0; i < 6; i++) {
    if (!pend_[i].used) { best = i; break; }
    if ((int32_t)(pend_[i].at - pend_[best].at) < 0) best = i;
  }
  pend_[best] = {q, (uint8_t)(slot < 0 ? 0xFF : slot), (uint8_t)g, devId, p_->ms(), true};
  if (qOut) *qOut = q;
  return 100;
}

// ---------------------------------------------------------------- Auto-Auf
void TgCore::updateWatchList() {
  static uint8_t macs[TG_MAX_DEVICES * 2][6];
  int n = 0;
  for (int i = 0; i < TG_MAX_DEVICES; i++) {
    const TgDevice& d = dev_[i];
    if (!d.id || !(d.flags & F_AUTOOPEN) || !d.aoGates) continue;
    if (!macZero(d.macAp)) memcpy(macs[n++], d.macAp, 6);
    if (!macZero(d.macLan)) memcpy(macs[n++], d.macLan, 6);
  }
  p_->setWatchList(macs, n);
}

void TgCore::onPresence(const uint8_t mac[6], int8_t rssi) {
  uint32_t ms = p_->ms();
  for (int s = 0; s < TG_MAX_DEVICES; s++) {
    TgDevice& d = dev_[s];
    if (!d.id || !(d.flags & F_AUTOOPEN)) continue;
    if (memcmp(d.macAp, mac, 6) && memcmp(d.macLan, mac, 6)) continue;
    TgDevRt& r = rt(s);
    r.presSeen = ms;
    r.presRssi = rssi;
    if (r.aoState == 1) {
      r.aoState = 2;
      r.aoSince = ms;
      r.aoFirst = rssi;
      r.aoStrong = 0;
      if (rssi >= d.aoRssi) {
        r.aoState = 0;
        char t[24];
        snprintf(t, sizeof t, "direkt nah %d dBm", rssi);
        logEvent(LOG_AUTOOPEN, 0xFF, SRC_AUTOOPEN, d.id, d.name, t);
      }
    } else if (r.aoState == 2 && rssi >= d.aoRssi) {
      if (++r.aoStrong >= 2) {
        r.aoState = 0;
        for (int g = 0; g < TG_GATES; g++) {
          if (!(d.aoGates & (1 << g))) continue;
          const char* why;
          if (!canUse(s, g, &why)) { logEvent(LOG_AUTOOPEN, g, SRC_AUTOOPEN, d.id, d.name, why); continue; }
          int8_t sen;
          uint8_t st = gateState(g, &sen, nullptr, nullptr);
          bool closed = sen >= 0 ? sen == 1 : (st == GS_CLOSED || st == GS_UNKNOWN);
          if (!gateOnline(g)) { logEvent(LOG_AUTOOPEN, g, SRC_AUTOOPEN, d.id, d.name, "Tor nicht erreichbar"); continue; }
          if (!closed) { logEvent(LOG_AUTOOPEN, g, SRC_AUTOOPEN, d.id, d.name, "Tor nicht zu"); continue; }
          char who[24];
          scpy(who, d.name, sizeof who);
          requestGate(s, g, ACT_OPEN, SRC_AUTOOPEN, who, autoCloseFor(s, g), nullptr);
        }
      }
    }
  }
}

void TgCore::aoTick() {
  uint32_t ms = p_->ms();
  for (int s = 0; s < TG_MAX_DEVICES; s++) {
    TgDevice& d = dev_[s];
    if (!d.id || !(d.flags & F_AUTOOPEN)) continue;
    TgDevRt& r = rt(s);
    uint32_t away = (uint32_t)(d.aoAway < 2 ? 2 : d.aoAway) * 60000u;
    if (r.aoState == 0) {
      uint32_t ref = r.presSeen ? r.presSeen : 0;
      if (ms - ref >= away && ms >= away) r.aoState = 1;
    } else if (r.aoState == 2 && ms - r.aoSince > 180000) {
      r.aoState = 0;
    }
  }
}

// ---------------------------------------------------------------- Abgleich (Serialisierung + Zusammenführen)
// Kanonische Form: Einstellungen, dann Geräte/Codes/Grabsteine nach ID sortiert –
// so haben beide ESP32 bei gleichem Inhalt exakt denselben Hash.
template <typename T>
static int sortedIdx(const T* arr, int n, int* out) {
  int k = 0;
  for (int i = 0; i < n; i++) {
    if (!arr[i].id) continue;
    int j = k++;
    while (j > 0 && arr[out[j - 1]].id > arr[i].id) { out[j] = out[j - 1]; j--; }
    out[j] = i;
  }
  return k;
}

void TgCore::serialize(std::string& out) {
  int di[TG_MAX_DEVICES], ci[TG_MAX_CODES], ti[TG_MAX_TOMBS];
  int nd = sortedIdx(dev_, TG_MAX_DEVICES, di), nc = sortedIdx(code_, TG_MAX_CODES, ci), nt = sortedIdx(tomb_, TG_MAX_TOMBS, ti);
  uint8_t hdr[16];
  memset(hdr, 0, sizeof hdr);
  putU32(hdr, BLOB_MAGIC);
  putU16(hdr + 4, sizeof(TgSettings));
  putU16(hdr + 6, sizeof(TgDevice));
  putU16(hdr + 8, sizeof(TgCode));
  putU16(hdr + 10, sizeof(TgTomb));
  hdr[12] = nd;
  hdr[13] = nc;
  hdr[14] = nt;
  out.assign((const char*)hdr, 16);
  out.append((const char*)&set_, sizeof set_);
  for (int i = 0; i < nd; i++) out.append((const char*)&dev_[di[i]], sizeof(TgDevice));
  for (int i = 0; i < nc; i++) out.append((const char*)&code_[ci[i]], sizeof(TgCode));
  for (int i = 0; i < nt; i++) out.append((const char*)&tomb_[ti[i]], sizeof(TgTomb));
}

bool TgCore::merge(const uint8_t* d, size_t n) {
  if (n < 16 || getU32(d) != BLOB_MAGIC) return false;
  if (getU16(d + 4) != sizeof(TgSettings) || getU16(d + 6) != sizeof(TgDevice) || getU16(d + 8) != sizeof(TgCode) ||
      getU16(d + 10) != sizeof(TgTomb))
    return false;
  int nd = d[12], nc = d[13], nt = d[14];
  if (nd > TG_MAX_DEVICES || nc > TG_MAX_CODES || nt > TG_MAX_TOMBS) return false;
  if (n != 16 + sizeof(TgSettings) + nd * sizeof(TgDevice) + nc * sizeof(TgCode) + nt * sizeof(TgTomb)) return false;
  const uint8_t* p = d + 16;
  TgSettings rs;
  memcpy(&rs, p, sizeof rs);
  p += sizeof rs;
  if (rs.magic != TG_SET_MAGIC || rs.format != TG_SET_FORMAT) return false;
  const uint8_t* pd = p;
  const uint8_t* pc = pd + nd * sizeof(TgDevice);
  const uint8_t* pt = pc + nc * sizeof(TgCode);
  bool peerWins = link_.peerNode == 1;  // bei Gleichstand gewinnt Nr. 1
  uint32_t clk = rs.clock > set_.clock ? rs.clock : set_.clock;
  // Einstellungen: neuerer Stand gewinnt
  TgSettings a = set_, b = rs;
  a.clock = b.clock = 0;
  if (memcmp(&a, &b, sizeof a) && (rs.ver > set_.ver || (rs.ver == set_.ver && peerWins))) {
    TgSettings old = set_;
    set_ = rs;
    dirtySet_ = true;
    applyPlatformCfg(old);
  }
  if (set_.clock != clk) { set_.clock = clk; dirtySet_ = true; }
  // Grabsteine vereinen
  for (int i = 0; i < nt; i++) {
    TgTomb t;
    memcpy(&t, pt + i * sizeof t, sizeof t);
    if (t.id && (t.kind == 1 || t.kind == 2)) addTomb(t.id, t.ver, t.kind);
  }
  // Geräte: pro Gerät gewinnt der neuere Stand
  for (int i = 0; i < nd; i++) {
    TgDevice rd;
    memcpy(&rd, pd + i * sizeof rd, sizeof rd);
    if (!rd.id) continue;
    int t = findTomb(rd.id, 1);
    if (t >= 0 && tomb_[t].ver >= rd.ver) continue;
    int m = findDev(rd.id);
    if (m < 0) {
      int f = freeDevSlot();
      if (f >= 0) { dev_[f] = rd; dirtyDev_ = true; }
    } else if (memcmp(&dev_[m], &rd, sizeof rd) && (rd.ver > dev_[m].ver || (rd.ver == dev_[m].ver && peerWins))) {
      dev_[m] = rd;
      dirtyDev_ = true;
    }
  }
  for (int s = 0; s < TG_MAX_DEVICES; s++) {
    if (!dev_[s].id) continue;
    int t = findTomb(dev_[s].id, 1);
    if (t >= 0 && tomb_[t].ver >= dev_[s].ver) { memset(&dev_[s], 0, sizeof dev_[s]); dirtyDev_ = true; }
  }
  // Codes genauso
  for (int i = 0; i < nc; i++) {
    TgCode rc;
    memcpy(&rc, pc + i * sizeof rc, sizeof rc);
    if (!rc.id) continue;
    int t = findTomb(rc.id, 2);
    if (t >= 0 && tomb_[t].ver >= rc.ver) continue;
    int m = -1;
    for (int k = 0; k < TG_MAX_CODES; k++)
      if (code_[k].id == rc.id) m = k;
    if (m < 0) {
      for (int k = 0; k < TG_MAX_CODES && m < 0; k++)
        if (!code_[k].id) { code_[k] = rc; dirtyCode_ = true; m = k; }
    } else if (memcmp(&code_[m], &rc, sizeof rc) && (rc.ver > code_[m].ver || (rc.ver == code_[m].ver && peerWins))) {
      code_[m] = rc;
      dirtyCode_ = true;
    }
  }
  for (int k = 0; k < TG_MAX_CODES; k++) {
    if (!code_[k].id) continue;
    int t = findTomb(code_[k].id, 2);
    if (t >= 0 && tomb_[t].ver >= code_[k].ver) { memset(&code_[k], 0, sizeof code_[k]); dirtyCode_ = true; }
  }
  flush();
  updateWatchList();
  hashDirty_ = true;
  return true;
}

uint32_t TgCore::cfgHash() {
  if (!hashDirty_) return hash_;
  std::string b;
  serialize(b);
  uint8_t h[32];
  tgc::sha256(b.data(), b.size(), h);
  hash_ = getU32(h);
  hashDirty_ = false;
  return hash_;
}

void TgCore::applyPlatformCfg(const TgSettings& old) {
  if (strcmp(old.apPass, set_.apPass)) p_->applyAp(set_.apPass);
  if (strcmp(old.staSsid, set_.staSsid) || strcmp(old.staPass, set_.staPass)) p_->applySta(set_.staSsid, set_.staPass);
  for (int g = 0; g < TG_GATES; g++)
    if (TG_GATE_DEF[g].node == node_ && set_.gates[g].sensorPin >= 0 && set_.gates[g].sensorPin != old.gates[g].sensorPin)
      p_->sensorSetup(set_.gates[g].sensorPin);
}

// ---------------------------------------------------------------- Funk: Senden
void TgCore::sendSealed(uint8_t type, const uint8_t* pt, size_t n) {
  if (!link_.paired || n > 221) return;
  uint8_t f[250], tmp[280], nonce[12];
  f[0] = 'T'; f[1] = 'G'; f[2] = 1; f[3] = type; f[4] = node_;
  putU32(f + 5, boot_);
  putU32(f + 9, ++myCtr_);
  memcpy(nonce, f + 4, 9);
  nonce[9] = nonce[10] = nonce[11] = 0;
  size_t L = tgc::seal(link_.key, f, 13, pt, n, tmp, nonce);
  memcpy(f + 13, tmp + 12, L - 12);
  // Partner nicht erreichbar: als Broadcast senden. Broadcast wird nur einmal ausgestrahlt,
  // ein Unicast ohne Empfänger dagegen vielfach wiederholt – im langsamen Long-Range-Funk
  // blockiert das sonst den Funk, und das WLAN für Handys kommt kaum noch durch.
  p_->linkSend(peer_.online ? link_.peerMac : nullptr, f, 13 + L - 12);
}

void TgCore::sendHello(bool asap) {
  uint8_t pt[120];
  memset(pt, 0, sizeof pt);
  TgWifiStatus ws;
  p_->wifiStatus(ws);
  uint8_t rank = 0;
  uint32_t t = p_->unixTime(&rank);
  putU32(pt, myChal_);
  putU32(pt + 4, peer_.chal);
  uint8_t fl = 0;
  if (ws.staConnected) fl |= HF_STA;
  if (set_.setupDone) fl |= HF_SETUP;
  if (rank && t > 1700000000u) fl |= HF_TIME;
  if (pairingActive()) fl |= HF_PAIRING;
  if (asap) fl |= HF_ASAP;
  pt[8] = fl;
  pt[9] = (uint8_t)p_->linkChannel();
  putU32(pt + 10, p_->ms() / 1000);
  putU32(pt + 14, set_.ver);
  putU32(pt + 18, cfgHash());
  putU32(pt + 22, (fl & HF_TIME) ? t : 0);
  pt[26] = rank;
  uint32_t ip4 = 0;
  if (parseIp4(ws.ip, &ip4)) putU32(pt + 27, ip4);
  scpy((char*)pt + 31, TG_VERSION, 12);
  TgOta o;
  p_->otaStatus(o);
  pt[43] = o.st;
  pt[44] = o.pct;
  int k = 0;
  for (int g = 0; g < TG_GATES; g++) {
    if (TG_GATE_DEF[g].node != node_) continue;
    uint8_t* q = pt + 46 + 6 * k;
    int8_t sen;
    int32_t acr;
    uint8_t busy;
    q[0] = g;
    q[1] = gateState(g, &sen, &acr, &busy);
    q[2] = (uint8_t)sen;
    q[3] = busy;
    putU16(q + 4, acr < 0 ? 0xFFFF : (acr > 0xFFFE ? 0xFFFE : acr));
    k++;
  }
  pt[45] = k;
  sendSealed(FT_HELLO, pt, 46 + 6 * k);
  lastHello_ = p_->ms();
  if (asap) lastAsap_ = lastHello_;
}

void TgCore::sendPeerCmd(uint8_t act, uint32_t devId, const char* who) {
  uint8_t pt[40];
  memset(pt, 0, sizeof pt);
  uint16_t q = nextQ_++;
  if (!nextQ_) nextQ_ = 1;
  putU16(pt, q);
  pt[2] = act;
  pt[3] = 0xFF;
  putU32(pt + 4, devId);
  pt[10] = SRC_APP;
  scpy((char*)pt + 11, who, 24);
  sendSealed(FT_CMD, pt, 35);
}

void TgCore::sendSteer(const uint8_t* d, size_t n) {
  if (link_.paired && peer_.online && peer_.verified && n <= 200) sendSealed(FT_STEER, d, n);
}

void TgCore::sendHelloNow() {
  if (link_.paired) sendHello(true);
}

void TgCore::forwardLog(const TgLogRec& r) {
  if (!link_.paired || !peer_.online || r.node != node_) return;
  sendSealed(FT_LOG, (const uint8_t*)&r, sizeof r);
}

void TgCore::startPush() {
  if (!link_.paired) return;
  std::string b;
  serialize(b);
  free(txBlob_);
  txBlob_ = (uint8_t*)malloc(b.size());
  if (!txBlob_) return;
  memcpy(txBlob_, b.data(), b.size());
  txLen_ = b.size();
  txOff_ = 0;
  do { txId_ = tgc::random32(); } while (!txId_);
  pushAgain_ = false;
  lastPush_ = p_->ms();
  uint8_t h[32], pt[28];
  tgc::sha256(txBlob_, txLen_, h);
  putU32(pt, txId_);
  putU32(pt + 4, txLen_);
  memcpy(pt + 8, h, 16);
  sendSealed(FT_META, pt, 24);
  txNext_ = p_->ms() + 20;
  txBackoff_ = p_->ms() + 4000;
}

void TgCore::pushTick() {
  if (!txBlob_) return;
  uint32_t ms = p_->ms();
  if ((int32_t)(ms - txNext_) < 0) return;
  if (txOff_ >= txLen_) {
    if ((int32_t)(ms - txBackoff_) > 0) {
      free(txBlob_);
      txBlob_ = nullptr;
      if (pushAgain_ && peer_.online) startPush();
    }
    return;
  }
  uint8_t pt[CHUNK + 8];
  uint32_t m = txLen_ - txOff_ < CHUNK ? txLen_ - txOff_ : CHUNK;
  putU32(pt, txId_);
  putU16(pt + 4, (uint16_t)txOff_);
  memcpy(pt + 6, txBlob_ + txOff_, m);
  sendSealed(FT_CHUNK, pt, 6 + m);
  txOff_ += m;
  txNext_ = ms + 25;  // Funk nicht überfahren (Long Range: ~8 ms pro Rahmen)
}

// ---------------------------------------------------------------- Funk: Empfang
void TgCore::onLinkFrame(const uint8_t* mac, const uint8_t* d, size_t n, int8_t rssi) {
  if (n < 5 || d[0] != 'T' || d[1] != 'G' || d[2] != 1) return;
  uint8_t type = d[3];
  if (type & 0x80) { handlePair(mac, type, d, n); return; }
  if (!link_.paired || memcmp(mac, link_.peerMac, 6) || n < 13 + 16 || n > 250) return;
  if (d[4] != link_.peerNode) return;
  uint8_t box[260], pt[240], nonce[12];
  memcpy(nonce, d + 4, 9);
  nonce[9] = nonce[10] = nonce[11] = 0;
  memcpy(box, nonce, 12);
  memcpy(box + 12, d + 13, n - 13);
  size_t bl = 12 + n - 13;
  if (!tgc::open(link_.key, d, 13, box, bl, pt)) return;
  size_t pn = bl - 28;
  uint32_t boot = getU32(d + 5), ctr = getU32(d + 9);
  uint32_t ms = p_->ms();
  if (peer_.verified && boot == peer_.boot) {
    if (ctr <= peer_.ctrMax) return;  // Wiederholung
    peer_.ctrMax = ctr;
  } else {
    if (type != FT_HELLO || pn < 46) return;
    uint32_t chal = getU32(pt), echo = getU32(pt + 4);
    if (echo == myChal_) {
      // Partner hat unsere aktuelle Herausforderung gesehen -> lebendige Sitzung
      peer_.verified = true;
      peer_.boot = boot;
      peer_.ctrMax = ctr;
      myChal_ = tgc::random32();  // alte Rahmen können danach nie wieder gültig werden
    } else {
      peer_.chal = chal;
      if ((int32_t)(ms - lastAsap_) > 150) sendHello(true);
      return;
    }
  }
  bool wasOnline = peer_.online;
  peer_.lastRx = ms;
  peer_.rssi = rssi;
  peer_.online = true;
  if (!wasOnline) {
    char t[24];
    snprintf(t, sizeof t, "Nr. %u verbunden", link_.peerNode);
    logEvent(LOG_SYSTEM, 0xFF, SRC_SYSTEM, 0, "Funk", t);
  }
  handleSealed(mac, type, d, pt, pn);
}

void TgCore::handleSealed(const uint8_t*, uint8_t type, const uint8_t*, const uint8_t* pt, size_t n) {
  uint32_t ms = p_->ms();
  switch (type) {
    case FT_HELLO: {
      if (n < 46) return;
      peer_.chal = getU32(pt);
      uint8_t fl = pt[8];
      peer_.flags = fl;
      peer_.ch = pt[9];
      peer_.uptime = getU32(pt + 10);
      peer_.rev = getU32(pt + 14);  // Stand der allgemeinen Einstellungen (Info)
      peer_.cfgHash = getU32(pt + 18);
      uint32_t pt_time = getU32(pt + 22);
      uint8_t prank = pt[26];
      peer_.ip = getU32(pt + 27);
      scpy(peer_.ver, (const char*)pt + 31, 12);
      peer_.otaSt = pt[43];
      peer_.otaPct = pt[44];
      peer_.setupDone = (fl & HF_SETUP) ? 1 : 0;
      int k = pt[45];
      for (int i = 0; i < k && 46 + 6 * i + 6 <= (int)n; i++) {
        const uint8_t* q = pt + 46 + 6 * i;
        if (q[0] >= TG_GATES || TG_GATE_DEF[q[0]].node == node_) continue;
        TgRemoteGate& r = rg_[q[0]];
        r.est = q[1];
        r.sensor = (int8_t)q[2];
        r.busy = q[3];
        uint16_t a = getU16(q + 4);
        r.acRemain = a == 0xFFFF ? -1 : a;
      }
      // Uhrzeit übernehmen
      uint8_t myRank = 0;
      uint32_t myT = p_->unixTime(&myRank);
      bool myValid = myRank && myT > 1700000000u;
      if ((fl & HF_TIME) && pt_time > 1700000000u && (prank > myRank || !myValid)) {
        p_->setUnixTime(pt_time, 1);
      }
      // Einstellungen abgleichen: unterschiedlicher Inhalt -> eigenen Stand schicken,
      // der Partner führt zusammen (pro Gerät/Code gewinnt der neuere Stand).
      if (peer_.cfgHash != cfgHash() && !txBlob_ && (int32_t)(ms - lastPush_) > (node_ == 1 ? 2500 : 3200)) startPush();
      if ((fl & HF_ASAP) && (int32_t)(ms - lastAsap_) > 150) sendHello(false);
      break;
    }
    case FT_CMD: {
      if (n < 35) return;
      uint16_t q = getU16(pt);
      uint8_t act = pt[2], g = pt[3];
      uint32_t devId = getU32(pt + 4);
      uint16_t ac = getU16(pt + 8);
      uint8_t src = pt[10];
      char who[25];
      memcpy(who, pt + 11, 24);
      who[24] = 0;
      int res = 3;
      if (act == ACT_PULSE || act == ACT_CANCEL || act == ACT_OPEN || act == ACT_MARK) res = execGate(g, act, src, devId, who, ac);
      else if (act == ACT_REBOOT) { logEvent(LOG_SYSTEM, 0xFF, SRC_SYSTEM, devId, who, "Neustart"); p_->reboot(800); res = 0; }
      else if (act == ACT_OTA) { p_->otaStart(); res = 0; }
      else if (act == ACT_OTACHECK) { p_->otaCheck(); res = 0; }
      uint8_t a[8];
      putU16(a, q);
      a[2] = res;
      a[3] = g;
      a[4] = g < TG_GATES ? gateState(g, nullptr, nullptr, nullptr) : 0;
      sendSealed(FT_ACK, a, 5);
      sendHello(false);
      break;
    }
    case FT_ACK: {
      if (n < 5) return;
      uint16_t q = getU16(pt);
      for (int i = 0; i < 6; i++) {
        Pending& p = pend_[i];
        if (!p.used || p.q != q) continue;
        p.used = false;
        if (p.gate < TG_GATES) rg_[p.gate].est = pt[4];
        if (p.slot < TG_MAX_DEVICES && dev_[p.slot].id == p.devId) {
          TgDevRt& r = rt(p.slot);
          if (r.cmdQ == q) r.cmdSt = pt[2] == 0 ? 2 : pt[2] == 1 ? 3 : pt[2] == 5 ? 6 : 4;
        }
      }
      break;
    }
    case FT_META: {
      if (n < 24) return;
      uint32_t id = getU32(pt), len = getU32(pt + 4);
      if (len > 48 * CHUNK || len < 64) return;
      free(rxBlob_);
      rxBlob_ = (uint8_t*)malloc(len);
      if (!rxBlob_) return;
      rxId_ = id;
      rxLen_ = len;
      rxGot_ = 0;
      rxLast_ = ms;
      memcpy(rxSha_, pt + 8, 16);
      memset(rxMap_, 0, sizeof rxMap_);
      break;
    }
    case FT_CHUNK: {
      if (!rxBlob_ || n < 7) return;
      uint32_t id = getU32(pt);
      uint16_t off = getU16(pt + 4);
      size_t m = n - 6;
      if (id != rxId_ || off % CHUNK || off + m > rxLen_) return;
      int idx = off / CHUNK;
      if (!rxMap_[idx]) { rxMap_[idx] = 1; rxGot_ += m; memcpy(rxBlob_ + off, pt + 6, m); }
      rxLast_ = ms;
      if (rxGot_ == rxLen_) {
        uint8_t h[32];
        tgc::sha256(rxBlob_, rxLen_, h);
        bool ok = tgc::equal(h, rxSha_, 16) && merge(rxBlob_, rxLen_);
        free(rxBlob_);
        rxBlob_ = nullptr;
        uint8_t a[5];
        putU32(a, rxId_);
        a[4] = ok;
        sendSealed(FT_SYNCACK, a, 5);
        if (ok) {
          for (int i = 0; i < TG_MAX_DEVICES; i++) rt(i);
        } else {
          logEvent(LOG_SYSTEM, 0xFF, SRC_SYSTEM, 0, "Abgleich", "andere Firmware?");
        }
        sendHello(false);
      }
      break;
    }
    case FT_SYNCACK: {
      if (n >= 5 && getU32(pt) == txId_) {
        free(txBlob_);
        txBlob_ = nullptr;
        if (pushAgain_) startPush();
      }
      break;
    }
    case FT_LOG: {
      if (n < sizeof(TgLogRec)) return;
      TgLogRec r;
      memcpy(&r, pt, sizeof r);
      r.who[23] = 0;
      r.txt[23] = 0;
      log_[logHead_] = r;
      logHead_ = (logHead_ + 1) % TG_LOG_RAM;
      if (logCount_ < TG_LOG_RAM) logCount_++;
      p_->logAppend(r);
      break;
    }
    case FT_STEER:
      p_->onSteer(pt, n);
      break;
  }
}

// ---------------------------------------------------------------- Kopplung
void TgCore::handlePair(const uint8_t* mac, uint8_t type, const uint8_t* d, size_t n) {
  uint8_t from = d[4];
  if (from == node_ || from < 1 || from > 2) return;
  uint32_t ms = p_->ms();
  if (type == FT_OFFER) {
    if (n < 5 + 32 + 8 + 6) return;
    if (pairingActive() && pairState_ == 1) {
      if (node_ == 1) return;  // beide bieten an: Nr. 2 gibt nach
      pairState_ = 4;
    }
    bool accept = !link_.paired || maintenance() || !set_.setupDone || pairUntil_ != 0;
    if (!accept) return;
    const uint8_t* opub = d + 5;
    const uint8_t* onon = d + 37;
    uint8_t f[5 + 32 + 8 + 8];
    f[0] = 'T'; f[1] = 'G'; f[2] = 1; f[3] = FT_REPLY; f[4] = node_;
    if (tentValid_ && memcmp(tentMac_, mac, 6) == 0 && memcmp(tentOffer_, onon, 8) == 0) {
      memcpy(f + 5, tentPub_, 32);  // gleiche Anfrage: gleiche Antwort
      memcpy(f + 37, tentNonce_, 8);
      memcpy(f + 45, onon, 8);
      p_->linkSend(mac, f, sizeof f);
      return;
    }
    uint8_t priv[32], pub[32], nonce[8], S[32];
    if (!tgc::x25519Keypair(priv, pub)) return;
    tgc::random(nonce, 8);
    if (!tgc::x25519(priv, opub, S)) return;
    tgc::Hmac h;
    h.begin(S, 32);
    h.update("tg-link|");
    h.update(opub, 32);
    h.update(pub, 32);
    h.update(onon, 8);
    h.update(nonce, 8);
    h.finish(tentKey_);
    memcpy(tentMac_, mac, 6);
    memcpy(tentPub_, pub, 32);
    memcpy(tentNonce_, nonce, 8);
    memcpy(tentOffer_, onon, 8);
    tentValid_ = true;
    tentAt_ = ms;
    memcpy(f + 5, pub, 32);
    memcpy(f + 37, nonce, 8);
    memcpy(f + 45, onon, 8);
    p_->linkSend(mac, f, sizeof f);
    tgc::wipe(priv, 32);
    tgc::wipe(S, 32);
    return;
  }
  if (type == FT_REPLY) {
    if (!pairingActive() || pairState_ != 1 || n < 53) return;
    if (memcmp(d + 45, pairNonce_, 8)) return;
    uint8_t S[32], key[32];
    if (!tgc::x25519(pairPriv_, d + 5, S)) return;
    tgc::Hmac h;
    h.begin(S, 32);
    h.update("tg-link|");
    h.update(pairPub_, 32);
    h.update(d + 5, 32);
    h.update(pairNonce_, 8);
    h.update(d + 37, 8);
    h.finish(key);
    link_.magic = TG_LINK_MAGIC;
    link_.paired = 1;
    link_.peerNode = from;
    memcpy(link_.peerMac, mac, 6);
    memcpy(link_.key, key, 32);
    dirtyLink_ = true;
    flush();
    peer_ = TgPeer();
    myChal_ = tgc::random32();
    lastPush_ = 0;
    pairState_ = 2;
    pairUntil_ = ms + 15000;  // noch kurz Bestätigungen senden
    tgc::wipe(S, 32);
    char t[24];
    snprintf(t, sizeof t, "Gekoppelt mit Nr. %u", from);
    logEvent(LOG_SYSTEM, 0xFF, SRC_SYSTEM, 0, "Kopplung", t);
    pairLastTx_ = 0;
    return;
  }
  if (type == FT_CONFIRM || type == FT_DONE) {
    if (n < 5 + 28 + 4) return;
    uint8_t pt[64];
    const uint8_t* key = type == FT_CONFIRM ? tentKey_ : link_.key;
    if (type == FT_CONFIRM && (!tentValid_ || memcmp(mac, tentMac_, 6))) return;
    if (n - 5 > 28 + 40 || !tgc::open(key, d, 5, d + 5, n - 5, pt)) return;
    if (type == FT_CONFIRM) {
      if (memcmp(pt, "TGOK", 4)) return;
      bool fresh = !(link_.paired && memcmp(link_.key, tentKey_, 32) == 0);
      link_.magic = TG_LINK_MAGIC;
      link_.paired = 1;
      link_.peerNode = from;
      memcpy(link_.peerMac, mac, 6);
      memcpy(link_.key, tentKey_, 32);
      dirtyLink_ = true;
      flush();
      if (fresh) {
        peer_ = TgPeer();
        myChal_ = tgc::random32();
        char t[24];
        snprintf(t, sizeof t, "Gekoppelt mit Nr. %u", from);
        logEvent(LOG_SYSTEM, 0xFF, SRC_SYSTEM, 0, "Kopplung", t);
      }
      if (pairUntil_) pairState_ = 2;
      uint8_t f[5 + 28 + 4], ptd[4] = {'T', 'G', 'D', 'N'};
      f[0] = 'T'; f[1] = 'G'; f[2] = 1; f[3] = FT_DONE; f[4] = node_;
      tgc::seal(link_.key, f, 5, ptd, 4, f + 5);
      p_->linkSend(mac, f, sizeof f);
      sendHello(true);
    } else {
      if (memcmp(pt, "TGDN", 4)) return;
      if (pairState_ == 2) pairUntil_ = ms + 1500;  // fertig
    }
  }
}

// ---------------------------------------------------------------- Takt
void TgCore::linkTick() {
  uint32_t ms = p_->ms();
  // Kopplungsangebote
  if (pairingActive()) {
    if (pairState_ == 1 && (int32_t)(ms - pairLastTx_) >= 700) {
      pairLastTx_ = ms;
      uint8_t f[5 + 32 + 8 + 6];
      f[0] = 'T'; f[1] = 'G'; f[2] = 1; f[3] = FT_OFFER; f[4] = node_;
      memcpy(f + 5, pairPub_, 32);
      memcpy(f + 37, pairNonce_, 8);
      f[45] = (uint8_t)p_->linkChannel();
      f[46] = set_.setupDone;
      putU32(f + 47, set_.ver);
      p_->linkSend(nullptr, f, sizeof f);
    } else if (pairState_ == 2 && (int32_t)(ms - pairLastTx_) >= 600 && link_.paired) {
      pairLastTx_ = ms;
      uint8_t f[5 + 28 + 4], pt[4] = {'T', 'G', 'O', 'K'};
      f[0] = 'T'; f[1] = 'G'; f[2] = 1; f[3] = FT_CONFIRM; f[4] = node_;
      tgc::seal(link_.key, f, 5, pt, 4, f + 5);
      p_->linkSend(link_.peerMac, f, sizeof f);
    }
  } else if (pairUntil_) {
    if (pairState_ == 1) {
      pairState_ = 3;
      logEvent(LOG_SYSTEM, 0xFF, SRC_SYSTEM, 0, "Kopplung", "kein Partner gefunden");
    }
    pairUntil_ = 0;
  }
  if (!link_.paired) return;
  // Verbindung verloren?
  if (peer_.online && (int32_t)(ms - peer_.lastRx) > 7000) {
    peer_.online = false;
    peer_.verified = false;
    myChal_ = tgc::random32();
    char t[24];
    snprintf(t, sizeof t, "Nr. %u getrennt", link_.peerNode);
    logEvent(LOG_SYSTEM, 0xFF, SRC_SYSTEM, 0, "Funk", t);
  }
  // ohne Partner: die ersten 20 s jede Sekunde rufen, danach nur noch alle 3 s
  uint32_t iv = peer_.online ? 2000 : ((int32_t)(ms - peer_.lastRx) < 27000 ? 1000 : 3000);
  if ((int32_t)(ms - lastHello_) >= (int32_t)iv) sendHello(!peer_.online);
  // Offene Befehle ohne Antwort
  for (int i = 0; i < 6; i++) {
    Pending& p = pend_[i];
    if (!p.used || ms - p.at < 3000) continue;
    p.used = false;
    if (p.slot < TG_MAX_DEVICES && dev_[p.slot].id == p.devId) {
      TgDevRt& r = rt(p.slot);
      if (r.cmdQ == p.q && r.cmdSt == 1) r.cmdSt = 5;
    }
  }
  // Abgebrochener Empfang
  if (rxBlob_ && ms - rxLast_ > 3000) { free(rxBlob_); rxBlob_ = nullptr; }
  pushTick();
}

void TgCore::onButton(uint32_t heldMs, bool released) {
  if (!released) return;
  if (heldMs >= 10000) {
    logEvent(LOG_SYSTEM, 0xFF, SRC_SYSTEM, 0, "Taster", "Werkseinstellungen");
    p_->eraseAll();
    p_->reboot(500);
  } else if (heldMs >= 3000) {
    maintUntil_ = p_->ms() + 600000;
    if (!maintUntil_) maintUntil_ = 1;
    logEvent(LOG_SYSTEM, 0xFF, SRC_SYSTEM, 0, "Taster", "Wartungsmodus 10 min");
  }
}

void TgCore::tick() {
  uint32_t ms = p_->ms();
  gateTick();
  linkTick();
  if ((int32_t)(ms - lastAoEval_) >= 250) { lastAoEval_ = ms; aoTick(); }
  // WLAN-Wechsel auswerten
  if (wifiTesting_) {
    char msg[64];
    int st = p_->wifiTestState(msg, sizeof msg);
    if (st == 2 || st == 3) {
      wifiTesting_ = false;
      wifiResult_ = st;
      scpy(wifiMsg_, msg, sizeof wifiMsg_);
      if (st == 2) {
        scpy(set_.staSsid, wifiNewSsid_, sizeof set_.staSsid);
        scpy(set_.staPass, wifiNewPass_, sizeof set_.staPass);
        touchSet();
        changed();
        logEvent(LOG_SETTINGS, 0xFF, SRC_SYSTEM, 0, "WLAN", set_.staSsid);
      } else {
        logEvent(LOG_SYSTEM, 0xFF, SRC_SYSTEM, 0, "WLAN", "Wechsel fehlgeschlagen");
      }
      tgc::wipe(wifiNewPass_, sizeof wifiNewPass_);
    }
  }
  if (maintUntil_ && !maintenance()) maintUntil_ = 0;
  // Abgelaufene Einmal-Codes entfernen (einmal pro Minute)
  if (ms - lastPersistCheck_ > 60000) {
    lastPersistCheck_ = ms;
    bool tv;
    uint32_t t = now(&tv);
    bool ch = false;
    if (tv && set_.setupDone) {
      for (int i = 0; i < TG_MAX_CODES; i++)
        if (code_[i].id && code_[i].validUntil && t > code_[i].validUntil) { delCode(i); ch = true; }
    }
    if (ch) changed();
  }
  flush();
  lastTick_ = ms;
}

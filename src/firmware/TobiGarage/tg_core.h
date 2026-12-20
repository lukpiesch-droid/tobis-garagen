// Garage Tobi – portabler Kern (ESP32 und PC-Simulation)
// Enthält die komplette Logik: Geräte & Rechte, Anmeldung, Tore, Auto-Zu/Auto-Auf,
// Einmal-Codes, Protokoll, ESP-NOW-Protokoll (Kopplung, Abgleich, Befehle) und die HTTP-API.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string>
#include "tg_config.h"

// ---------------------------------------------------------------- gespeicherte Daten
#pragma pack(push, 4)
struct TgWin {
  uint8_t days;   // Bit 0 = Mo … Bit 6 = So
  uint8_t _r;
  uint16_t from;  // Minuten 0..1439
  uint16_t to;    // Minuten 1..1440 (to < from = über Mitternacht)
};

enum : uint8_t { F_BLOCKED = 1, F_PENDING = 2, F_TIMES = 4, F_AUTOOPEN = 8, F_REMOTE = 16 };  // F_REMOTE: darf übers Internet
enum : uint8_t { ROLE_GUEST = 1, ROLE_ADMIN = 2 };
#define AC_DEFAULT 0xFFFF

struct TgDevice {
  uint32_t id;  // 0 = freier Platz
  char name[24];
  uint8_t role;
  uint8_t flags;
  uint8_t gates;    // erlaubte Tore
  uint8_t aoGates;  // Auto-Auf: diese Tore
  uint8_t key[32];
  uint32_t created;
  uint32_t validUntil;  // 0 = unbegrenzt
  TgWin win[2];
  uint16_t autoClose[TG_GATES];  // AC_DEFAULT, 0 = aus, sonst Sekunden
  int8_t aoRssi;                 // Auto-Auf-Schwelle (dBm)
  uint8_t aoAway;                // Minuten Abwesenheit, bevor Auto-Auf scharf wird
  uint8_t macAp[6];
  uint8_t macLan[6];
  uint8_t _r[2];
  uint32_t ver;  // Änderungsstand (Lamport-Uhr) für den Abgleich
};

enum : uint8_t { CODE_GATE = 1, CODE_GUEST = 2 };
struct TgCode {
  uint32_t id;
  uint8_t type;
  uint8_t gate;
  uint8_t gates;
  uint8_t _r;
  uint16_t closeAfter;  // Tor-Code: Auto-Zu in Sekunden (0 = keins)
  uint16_t guestDays;   // Gast-Code: Zugang gilt so viele Tage (0 = unbegrenzt)
  char code[12];
  char note[20];
  uint32_t created;
  uint32_t validUntil;
  uint32_t ver;
};

// Gelöschte Einträge merken, damit sie beim Abgleich nicht zurückkommen
struct TgTomb {
  uint32_t id;
  uint32_t ver;
  uint8_t kind;  // 1 Gerät, 2 Code
  uint8_t _r[3];
};
#define TG_MAX_TOMBS 32

struct TgGateCfg {
  char name[20];
  uint16_t pulseMs;
  uint8_t runS;
  int8_t sensorPin;   // -1 = kein Sensor
  uint8_t sensorInv;  // 0: Kontakt geschlossen (LOW) = Tor zu
  uint8_t enabled;
  uint8_t _r[2];
};

#define TG_SET_MAGIC 0x31434754u  // "TGC1"
#define TG_SET_FORMAT 2
struct TgSettings {
  uint32_t magic;
  uint16_t format;
  uint16_t _r0;
  uint32_t ver;    // Änderungsstand der allgemeinen Einstellungen
  uint32_t clock;  // Lamport-Uhr für alle Änderungsstände
  uint8_t setupDone;
  uint8_t guestApproval;
  uint8_t acDefaultOn;
  uint8_t _r1;
  uint16_t acDefaultS;
  uint16_t pbkdfIter;  // PBKDF2-Iterationen für PINs
  uint8_t adminSalt[16];
  uint8_t adminV[32];
  uint8_t guestSalt[16];
  uint8_t guestV[32];
  char apPass[64];
  char staSsid[33];
  char staPass[65];
  char sysName[24];
  uint8_t _r2[2];
  TgGateCfg gates[TG_GATES];
};

#define TG_LINK_MAGIC 0x314b4c54u  // "TLK1"
struct TgLinkCfg {
  uint32_t magic;
  uint8_t paired;
  uint8_t peerNode;
  uint8_t peerMac[6];
  uint8_t key[32];
};

struct TgLogRec {
  uint32_t t;   // Unix-Zeit (0 = Uhr nicht gestellt)
  uint32_t up;  // Sekunden seit Start
  uint8_t type;
  uint8_t node;
  uint8_t gate;  // 0xFF = keins
  uint8_t src;
  uint32_t dev;
  char who[24];
  char txt[24];
};
#pragma pack(pop)

enum : uint8_t {
  LOG_GATE = 1, LOG_AUTOCLOSE = 2, LOG_AUTOOPEN = 3, LOG_CODE = 4, LOG_LOGIN = 5, LOG_LOGINFAIL = 6,
  LOG_DEVICE = 7, LOG_SETTINGS = 8, LOG_SYSTEM = 9, LOG_ACCANCEL = 10
};

// Funkrahmen-Typen, Befehle, Statusbits
enum : uint8_t {
  FT_HELLO = 1, FT_CMD = 2, FT_ACK = 3, FT_META = 4, FT_CHUNK = 5, FT_SYNCACK = 6, FT_LOG = 7, FT_STEER = 8,
  FT_OFFER = 0x81, FT_REPLY = 0x82, FT_CONFIRM = 0x83, FT_DONE = 0x84
};
enum : uint8_t { ACT_PULSE = 1, ACT_CANCEL = 2, ACT_REBOOT = 3, ACT_OTA = 4, ACT_OTACHECK = 5, ACT_OPEN = 6, ACT_MARK = 7 };  // ACT_MARK: Zustand korrigieren (ac = GS_OPEN/GS_CLOSED)
enum : uint8_t { HF_STA = 1, HF_SETUP = 2, HF_TIME = 4, HF_PAIRING = 8, HF_ASAP = 16 };

// ---------------------------------------------------------------- Plattform
struct TgWifiStatus {
  bool staConfigured = false, staConnected = false, ntpOk = false;
  char ssid[33] = "";
  char ip[16] = "";
  char gw[16] = "";
  int rssi = 0, channel = 0, apClients = 0;
  char host[32] = "";
};
struct TgScan {
  char ssid[33];
  int8_t rssi;
  uint8_t ch;
  uint8_t secure;
};
struct TgOta {
  uint8_t st = 0;  // 0 bereit, 1 prüft, 2 lädt, 3 fertig/Neustart, 4 Fehler
  uint8_t pct = 0;
  char msg[64] = "";
  bool manOk = false;
  char manVer[16] = "";
  char manDate[16] = "";
  char manNotes[200] = "";
};

class TgPlatform {
 public:
  virtual ~TgPlatform() {}
  virtual uint32_t ms() = 0;
  virtual uint32_t unixTime(uint8_t* rank) = 0;  // 0 = unbekannt; rank 1 = Handy/Nr. 2, 2 = Internet
  virtual void setUnixTime(uint32_t t, uint8_t rank) = 0;
  virtual void localTime(uint32_t t, int* wday0Mon, int* minuteOfDay) = 0;
  virtual bool load(const char* key, void* buf, size_t len) = 0;
  virtual bool save(const char* key, const void* buf, size_t len) = 0;
  virtual void eraseAll() = 0;
  virtual void relayPulse(int pin, uint16_t ms) = 0;
  virtual void sensorSetup(int pin) = 0;
  virtual int sensorRaw(int pin) = 0;  // 0/1, -1 = nicht verfügbar
  virtual void linkSend(const uint8_t* mac, const uint8_t* d, size_t n) = 0;  // mac == nullptr: Broadcast
  virtual void logAppend(const TgLogRec& r) = 0;
  virtual int logLoad(TgLogRec* out, int max) = 0;
  virtual void logClear() = 0;
  virtual void reboot(uint32_t delayMs) = 0;
  virtual void applyAp(const char* pass) = 0;
  virtual void applySta(const char* ssid, const char* pass) = 0;
  virtual void wifiStatus(TgWifiStatus& s) = 0;
  virtual void wifiScanStart() = 0;
  virtual int wifiScanResults(TgScan* r, int max, bool* busy) = 0;
  virtual void wifiTestStart(const char* ssid, const char* pass) = 0;
  virtual int wifiTestState(char* msg, size_t n) = 0;  // 0 nichts, 1 läuft, 2 ok, 3 fehlgeschlagen
  virtual void otaCheck() = 0;
  virtual void otaStart() = 0;
  virtual void otaStatus(TgOta& s) = 0;
  virtual void setWatchList(const uint8_t (*macs)[6], int n) = 0;
  virtual void myMac(uint8_t mac[6]) = 0;
  virtual uint32_t freeHeap() = 0;
  virtual int linkChannel() = 0;
  // WLAN-Umschaltung zwischen den beiden "Tobias"-Zugangspunkten (Daten vom Partner)
  virtual void onSteer(const uint8_t*, size_t) {}
  // Fernzugriff: 0 aus, 1 verbindet, 2 verbunden, 3 Fehler (Text in msg)
  virtual int remoteState(char* msg, size_t n) { if (n) msg[0] = 0; return 0; }
  virtual bool linkLongRange() { return true; }  // Funkstrecke gerade im Long-Range-Modus?
};

// ---------------------------------------------------------------- Fernzugriff (MQTT, nur Nr. 1)
struct TgRemoteCfg {
  uint32_t magic;
  uint8_t on;
  uint8_t _r[3];
  char user[33];
  char pass[65];
  char sys[17];  // zufällige Anlagen-ID (Teil der MQTT-Themen)
  uint8_t _r2[1];
  uint32_t ver;  // zählt bei jeder Änderung hoch (Platform verbindet neu)
};
#define TG_REMOTE_MAGIC 0x52454D31u

// ---------------------------------------------------------------- HTTP
struct TgReq {
  const char* method = "";
  const char* path = "";
  const char* body = "";
  size_t bodyLen = 0;
  const char* hId = nullptr;
  const char* hCtr = nullptr;
  const char* hMac = nullptr;
  const char* hBoot = nullptr;
  uint32_t ip = 0;
  bool viaAp = false;
  bool remote = false;  // kam über den Internet-Tunnel (MQTT)
  bool hasMac = false;
  uint8_t mac[6] = {0};
};
struct TgRes {
  int status = 200;
  std::string body;
};

// ---------------------------------------------------------------- Laufzeitdaten
enum : uint8_t { GS_UNKNOWN = 0, GS_CLOSED = 1, GS_OPENING = 2, GS_OPEN = 3, GS_CLOSING = 4, GS_STOPPED = 5 };
enum : uint8_t { SRC_APP = 1, SRC_CODE = 2, SRC_AUTOOPEN = 3, SRC_AUTOCLOSE = 4, SRC_SYSTEM = 5 };

struct TgGateRt {
  uint8_t est = GS_UNKNOWN;
  uint8_t lastDir = 0;  // 1 = auf, 2 = zu
  int8_t sensor = -1;   // -1 kein, 0 offen, 1 zu
  uint32_t estSince = 0;
  uint32_t pulseUntil = 0;
  uint32_t lockUntil = 0;
  uint32_t acAt = 0;  // 0 = kein Auto-Zu geplant
  uint32_t acBy = 0;
  char acWho[24] = "";
  uint32_t sensorChange = 0;
  int8_t sensorPrev = -1;
};
struct TgRemoteGate {
  uint8_t est = GS_UNKNOWN;
  int8_t sensor = -1;
  uint8_t busy = 0;
  int32_t acRemain = -1;
};
struct TgDevRt {
  uint32_t id = 0;
  uint64_t lastCtr = 0;
  uint32_t lastSeen = 0;  // ms, 0 = nie
  // Auto-Auf
  uint32_t presSeen = 0;   // ms letzter Rahmen
  int8_t presRssi = 0;
  uint8_t aoState = 0;     // 0 nicht scharf, 1 scharf (abwesend), 2 Annäherung
  uint8_t aoStrong = 0;
  uint32_t aoSince = 0;
  int8_t aoFirst = 0;
  uint16_t cmdQ = 0;       // letzter Befehl (für Statusanzeige)
  uint8_t cmdSt = 0;       // 0 keiner, 1 wartet, 2 ok, 3 belegt, 4 Fehler, 5 keine Antwort
  uint8_t cmdGate = 0;
  uint32_t cmdAt = 0;
};
struct TgPeer {
  bool online = false;
  uint32_t lastRx = 0;     // ms letzter gültiger Rahmen
  uint32_t boot = 0;
  uint64_t ctrMax = 0;
  bool verified = false;
  uint32_t chal = 0;       // Herausforderung des Partners (zum Zurückschicken)
  int8_t rssi = 0;
  uint32_t uptime = 0;
  uint32_t rev = 0;
  uint32_t cfgHash = 0;
  uint8_t flags = 0;
  uint8_t ch = 0;
  uint32_t ip = 0;
  char ver[16] = "";
  uint8_t otaSt = 0, otaPct = 0;
  uint8_t setupDone = 0;
};

// ---------------------------------------------------------------- Kern
class TgCore {
 public:
  explicit TgCore(TgPlatform* p, uint8_t node);
  void begin();
  void tick();  // regelmäßig aufrufen (alle 10–50 ms)
  void handle(const TgReq& req, TgRes& res);
  void onLinkFrame(const uint8_t* mac, const uint8_t* d, size_t n, int8_t rssi);
  void onPresence(const uint8_t mac[6], int8_t rssi);
  void onButton(uint32_t heldMs, bool released);  // BOOT-Taster
  // Für Datei-Update: Authentisierung prüfen (Admin)
  bool authAdminUpload(const TgReq& req, const char* shaHex, std::string& err);
  void logEvent(uint8_t type, uint8_t gate, uint8_t src, uint32_t dev, const char* who, const char* txt);

  // Zustand für die Plattform
  bool paired() const { return link_.paired; }
  bool linkOnline() const { return peer_.online; }
  bool pairingActive() const;
  bool setupDone() const { return set_.setupDone; }
  bool maintenance() const;
  const TgSettings& settings() const { return set_; }
  void sendHelloNow();
  void sendSteer(const uint8_t* d, size_t n);
  const TgRemoteCfg& remoteCfg() const { return remote_; }
  uint8_t node() const { return node_; }
  int ledPattern() const;  // 0 normal, 1 Wartung, 2 Kopplung, 3 Einrichtung

 private:
  TgPlatform* p_;
  uint8_t node_;
  TgSettings set_;
  TgDevice dev_[TG_MAX_DEVICES];
  TgCode code_[TG_MAX_CODES];
  TgRemoteCfg remote_ = {};
  void apiRemoteLink(int s, const TgReq& q, TgRes& res);
  TgTomb tomb_[TG_MAX_TOMBS];
  TgLinkCfg link_;
  TgDevRt drt_[TG_MAX_DEVICES];
  TgGateRt grt_[TG_GATES];
  TgRemoteGate rg_[TG_GATES];
  TgPeer peer_;
  TgLogRec log_[TG_LOG_RAM];
  int logHead_ = 0, logCount_ = 0;

  uint32_t boot_ = 0;
  uint8_t srvPriv_[32], srvPub_[32];
  char bootHex_[9];
  char srvPubHex_[65];
  bool dirtySet_ = false, dirtyDev_ = false, dirtyCode_ = false, dirtyLink_ = false, dirtyTomb_ = false;
  bool hashDirty_ = true, pushAgain_ = false;
  uint32_t hash_ = 0, lastPush_ = 0;
  uint32_t maintUntil_ = 0;
  uint32_t lastTick_ = 0;

  // Fehlversuche
  struct Fail { uint32_t ip; uint8_t n; uint32_t until; uint32_t last; };
  Fail fails_[8];
  uint32_t gFailWin_ = 0;
  uint8_t gFailN_ = 0;
  uint32_t gLockUntil_ = 0;

  // Funkverbindung
  uint32_t myCtr_ = 0;
  uint32_t myChal_ = 0;
  uint32_t lastHello_ = 0, lastAsap_ = 0;
  uint16_t nextQ_ = 1;
  struct Pending { uint16_t q; uint8_t slot; uint8_t gate; uint32_t devId; uint32_t at; bool used; };
  Pending pend_[6];
  // Abgleich
  uint8_t* rxBlob_ = nullptr;
  uint32_t rxId_ = 0, rxLen_ = 0, rxGot_ = 0, rxLast_ = 0;
  uint8_t rxSha_[16];
  uint8_t rxMap_[48];
  uint8_t* txBlob_ = nullptr;
  uint32_t txLen_ = 0, txOff_ = 0, txId_ = 0, txNext_ = 0, txBackoff_ = 0;
  // Kopplung
  uint32_t pairUntil_ = 0, pairLastTx_ = 0;
  uint8_t pairPriv_[32], pairPub_[32], pairNonce_[8];
  uint8_t pairState_ = 0;  // 0 aus, 1 sende Angebote, 2 erfolgreich, 3 fehlgeschlagen, 4 wartet auf Partner
  uint8_t tentMac_[6], tentKey_[32], tentPub_[32], tentNonce_[8], tentOffer_[8];
  bool tentValid_ = false;
  uint32_t tentAt_ = 0;
  // WLAN-Wechsel
  bool wifiTesting_ = false;
  char wifiNewSsid_[33], wifiNewPass_[65];
  char wifiMsg_[64] = "";
  uint8_t wifiResult_ = 0;
  // Gespeichertes Ergebnis eines Partner-Updates etc.
  uint32_t lastSensorPoll_ = 0;
  uint32_t lastAoEval_ = 0;
  uint32_t lastPersistCheck_ = 0;

  // ---- Hilfen
  void defaults();
  void loadAll();
  void flush();
  void changed();
  uint32_t nextVer();
  void touchSet();
  void touchDev(int s);
  void delDev(int s);
  void touchCode(int i);
  void delCode(int i);
  void addTomb(uint32_t id, uint32_t ver, uint8_t kind);
  int findTomb(uint32_t id, uint8_t kind) const;
  uint32_t now(bool* valid = nullptr);
  int findDev(uint32_t id) const;
  int freeDevSlot() const;
  TgDevRt& rt(int slot);
  bool canUse(int slot, int gate, const char** why);
  uint16_t autoCloseFor(int slot, int gate);
  bool gateVisible(int slot, int gate);
  void serialize(std::string& out);
  bool merge(const uint8_t* d, size_t n);
  uint32_t cfgHash();
  void applyPlatformCfg(const TgSettings& old);
  void updateWatchList();

  // ---- Tore
  int execGate(int gate, uint8_t act, uint8_t src, uint32_t devId, const char* who, uint16_t ac);
  void gateTick();
  int8_t readSensor(int gate);
  uint8_t gateState(int gate, int8_t* sensor, int32_t* acRemain, uint8_t* busy);
  bool gateOnline(int gate) const;
  int requestGate(int slot, int gate, uint8_t act, uint8_t src, const char* who, uint16_t ac, uint16_t* qOut);

  // ---- Auto-Auf
  void aoTick();

  // ---- Funk
  void sendSealed(uint8_t type, const uint8_t* pt, size_t n);
  void sendHello(bool asap);
  void linkTick();
  void handleSealed(const uint8_t* mac, uint8_t type, const uint8_t* hdr, const uint8_t* pt, size_t n);
  void handlePair(const uint8_t* mac, uint8_t type, const uint8_t* d, size_t n);
  void startPush();
  void pushTick();
  void forwardLog(const TgLogRec& r);
  void sendPeerCmd(uint8_t act, uint32_t devId, const char* who);

  // ---- HTTP
  bool checkRate(uint32_t ip, TgRes& res);
  void noteFail(uint32_t ip);
  void noteOk(uint32_t ip);
  int authReq(const TgReq& req, TgRes& res, bool allowPending);
  void apiHello(TgRes& res);
  void apiSetup(const TgReq& req, TgRes& res);
  void apiLogin(const TgReq& req, TgRes& res);
  void apiCode(const TgReq& req, TgRes& res);
  void apiResetAdmin(const TgReq& req, TgRes& res);
  void apiState(int slot, TgRes& res);
  void apiGate(int slot, const TgReq& req, TgRes& res);
  void apiMe(int slot, const TgReq& req, TgRes& res);
  void apiLogout(int slot, TgRes& res);
  void apiAdmin(int slot, const TgReq& req, TgRes& res);
  void appendLogJson(void* arr, const TgLogRec& r);
  void err(TgRes& res, int status, const char* code, const char* msg);
};

uint32_t tgParseVersion(const char* v);

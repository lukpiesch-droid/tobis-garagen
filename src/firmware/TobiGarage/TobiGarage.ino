// =====================================================================================
//  Garage Tobi – Firmware für ESP32 Nr. 1 (Haupttor) und Nr. 2 (Nebentore)
//  Version siehe tg_config.h · Bauen: TG_NODE=1 oder TG_NODE=2
//  Diese Datei enthält nur die ESP32-spezifische Schicht (WLAN, HTTP, ESP-NOW, Speicher,
//  Relais, Update). Die eigentliche Logik steckt im Kern (tg_core.cpp / tg_api.cpp).
// =====================================================================================
#include <Arduino.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include "mqtt_client.h"
#include "tg_mqtt_ca.h"
#include <esp_wifi.h>
#include <esp_now.h>
#include <esp_netif.h>
#include <esp_netif_net_stack.h>
#include <esp_http_server.h>
#include <esp_http_client.h>
#include "mbedtls/x509_crt.h"
#include "mbedtls/ssl.h"
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_timer.h>
#include <esp_task_wdt.h>
#include <esp_random.h>
#include <esp_sntp.h>
#include <esp_mac.h>
#include <nvs_flash.h>
#include <nvs.h>
#include <driver/gpio.h>
#include <lwip/etharp.h>
#include <lwip/tcpip.h>
#include <lwip/sockets.h>
#include <sys/time.h>
#include <time.h>
#include "cJSON.h"
#include "tg_config.h"
#include "tg_core.h"
#include "tg_crypto.h"
#include "tg_ui.h"
#include "tg_roots.h"

#define STR2(x) #x
#define STR(x) STR2(x)
// Kennung im Binärbild – wird beim Update geprüft (falsche Datei = Abbruch)
__attribute__((used)) static const char TG_FW_ID[] = TG_FW_MARKER "nr" STR(TG_NODE) ":" TG_VERSION;

#define PIN_LED 2
#define PIN_BOOT 0
#define LOG_SECTORS 16
#define LOG_MAGIC 0x314c4754u  // "TGL1"

namespace tgc {
void random(uint8_t* out, size_t n) { esp_fill_random(out, n); }
}  // namespace tgc

// Neue Firmware erst nach erfolgreichem Selbsttest als gültig markieren (sonst Rückfall)
extern "C" bool verifyRollbackLater() { return true; }

static SemaphoreHandle_t g_lock;
static TgCore* core = nullptr;
static httpd_handle_t g_httpd = nullptr;
struct LinkMsg {
  uint8_t mac[6];
  int8_t rssi;
  uint8_t len;
  uint8_t data[250];
};
static QueueHandle_t g_linkQ;

// Notweg-WLAN wie bei der Villa: normales DHCP (Router = ESP32), feste Adresse je Knoten.
static void apConfig() {
  WiFi.softAPConfig(IPAddress(TG_AP_IP), IPAddress(TG_AP_IP), IPAddress(255, 255, 255, 0), IPAddress(TG_AP_LEASE));
}

// Fernzugriff (MQTT) – Status für die Web-Oberfläche
static volatile int g_mqState = 0;  // 0 aus, 1 verbindet, 2 verbunden, 3 Fehler
static char g_mqMsg[64] = "";
static esp_mqtt_client_handle_t g_mq = nullptr;
static void mqStop();
static volatile bool g_mqPause = false;
static volatile int g_mqFail = 0;          // Verbindungsfehler in Folge
static volatile bool g_needRestart = false; // Speicher zu knapp: sauber neu starten  // während Update-Download: MQTT-TLS pausieren (Speicher)
static char g_httpErr[96] = "";
static inline void lock() { xSemaphoreTakeRecursive(g_lock, portMAX_DELAY); }
static inline void unlock() { xSemaphoreGiveRecursive(g_lock); }

// Auto-Auf: beobachtete WLAN-Adressen (vom Kern gesetzt, im Funk-Callback gelesen)
struct Watch {
  uint8_t mac[6];
  volatile int8_t rssi;
  volatile uint8_t fresh;
  volatile uint32_t at;
};
static Watch g_watch[TG_MAX_DEVICES * 2];
static volatile int g_watchN = 0;
static portMUX_TYPE g_watchMux = portMUX_INITIALIZER_UNLOCKED;
// Handys, die gerade beim anderen ESP32 im WLAN sind (dort mitgehört, für die Umschaltung)
struct SteerHeard {
  uint8_t mac[6];
  int8_t rssi;
  uint32_t at;
};
static SteerHeard g_sh[8];
static volatile int g_shN = 0;
static void steerOnSteer(const uint8_t* d, size_t n);

// Nur die Wurzelzertifikate, die für GitHub Pages in Frage kommen (spart ~60 KB gegenüber dem Komplettpaket)
static mbedtls_x509_crt g_roots;
static bool g_rootsOk = false;
static esp_err_t rootsAttach(void* conf) {
  if (!g_rootsOk) {
    mbedtls_x509_crt_init(&g_roots);
    for (int i = 0; i < TG_ROOT_COUNT; i++) mbedtls_x509_crt_parse_der(&g_roots, TG_ROOTS[i].der, TG_ROOTS[i].len);
    g_rootsOk = true;
  }
  mbedtls_ssl_conf_ca_chain((mbedtls_ssl_config*)conf, &g_roots, nullptr);
  return ESP_OK;
}

// ======================================================================= Plattform
class EspPlatform : public TgPlatform {
 public:
  nvs_handle_t nvs = 0;
  const esp_partition_t* logPart = nullptr;
  int logSec = 0, logSlot = 1;
  uint32_t logSeq = 0;
  uint8_t timeRank = 0;
  bool ntpOk = false, ntpStarted = false;
  esp_timer_handle_t relayTimer[TG_GATES] = {};
  int relayPin[TG_GATES] = {};
  // WLAN
  String staSsid, staPass;
  bool staWant = false, staConn = false, staConnecting = false;
  uint32_t staAttemptAt = 0, staNextAt = 0, staBackoff = 5000;
  bool testing = false;
  int testState = 0, testAuthFails = 0;
  uint32_t testStart = 0, testRetryAt = 0;
  String testSsid, testPass, oldSsid, oldPass;
  char testMsg[64] = "";
  bool apPending = false;
  uint32_t apAt = 0;
  String apPass;
  uint8_t homeCh = 1;
  bool scanBusy = false;
  TgScan scanRes[24];
  int scanN = 0;
  // Kanal-Suche
  bool hopping = false;
  uint32_t hopAt = 0, hopPhaseAt = 0;
  uint8_t hopCh = 1, hopCount = 0;
  uint32_t lastLinkRx = 0;
  // Update
  TgOta ota;
  char manUrl[200] = "";
  char manSha[65] = "";
  uint32_t manSize = 0;
  volatile bool otaBusy = false;
  bool otaWantInstall = false;
  // Neustart
  uint32_t rebootAt = 0;
  bool doErase = false;
  char gwStr[16] = "";

  // ---------------------------------------------------- Speicher
  void begin() {
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
      nvs_flash_erase();
      nvs_flash_init();
    }
    nvs_open("tg13", NVS_READWRITE, &nvs);
    uint8_t init = 0;
    if (nvs_get_u8(nvs, "init", &init) != ESP_OK) {
      // Erster Start dieser Firmware: alte Daten früherer Versionen komplett entfernen
      nvs_close(nvs);
      nvs_flash_erase();
      nvs_flash_init();
      nvs_open("tg13", NVS_READWRITE, &nvs);
      nvs_set_u8(nvs, "init", 1);
      nvs_commit(nvs);
      logPart = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr);
      if (logPart) esp_partition_erase_range(logPart, 0, LOG_SECTORS * 4096);
    }
    uint8_t ob = 0;
    if (nvs_get_u8(nvs, "otab", &ob) == ESP_OK && ob) {
      nvs_erase_key(nvs, "otab");  // nur einmal versuchen
      nvs_commit(nvs);
      bootOta = true;
      g_mqPause = true;
    }
    uint8_t ch = 1;
    if (nvs_get_u8(nvs, "ch", &ch) == ESP_OK && ch >= 1 && ch <= 13) homeCh = ch;
    logPart = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr);
    if (logPart && logPart->size < LOG_SECTORS * 4096) logPart = nullptr;
    logFindHead();
    for (int g = 0; g < TG_GATES; g++) {
      relayPin[g] = TG_GATE_DEF[g].pin;
      esp_timer_create_args_t a = {};
      a.callback = [](void* arg) { gpio_set_level((gpio_num_t)(intptr_t)arg, 1); };
      a.arg = (void*)(intptr_t)relayPin[g];
      a.name = "relais";
      esp_timer_create(&a, &relayTimer[g]);
    }
  }
  void saveChannel(uint8_t ch) {
    if (ch < 1 || ch > 13 || ch == homeCh) return;
    homeCh = ch;
    nvs_set_u8(nvs, "ch", ch);
    nvs_commit(nvs);
  }
  // Große Blöcke (Geräteliste, Codes) in 256-Byte-Stücken speichern und nur geänderte
  // Stücke schreiben – schont den Flash und den knappen NVS-Platz.
  struct Shadow {
    char key[8];
    uint8_t* data;
    size_t len;
    bool synced;  // Flash-Inhalt entspricht genau der Kopie
  };
  bool frozen = false;  // nach Werkseinstellungen bis zum Neustart nichts mehr schreiben
  Shadow shadows[4] = {};
  Shadow* shadowFor(const char* key, size_t len) {
    for (auto& s : shadows)
      if (s.data && !strcmp(s.key, key) && s.len == len) return &s;
    for (auto& s : shadows)
      if (!s.data) {
        s.data = (uint8_t*)malloc(len);
        if (!s.data) return nullptr;
        memset(s.data, 0, len);
        snprintf(s.key, sizeof s.key, "%s", key);
        s.len = len;
        return &s;
      }
    return nullptr;
  }
  bool load(const char* key, void* buf, size_t len) override {
    if (len <= 512) {
      size_t l = len;
      return nvs_get_blob(nvs, key, buf, &l) == ESP_OK && l == len;
    }
    Shadow* sh = shadowFor(key, len);
    bool ok = true;
    for (size_t off = 0, i = 0; off < len; off += 256, i++) {
      char k[16];
      snprintf(k, sizeof k, "%s.%u", key, (unsigned)i);
      size_t want = len - off < 256 ? len - off : 256, l = want;
      if (nvs_get_blob(nvs, k, (uint8_t*)buf + off, &l) != ESP_OK || l != want) ok = false;
    }
    if (!ok) {
      if (sh) sh->synced = false;
      return false;
    }
    if (sh) { memcpy(sh->data, buf, len); sh->synced = true; }
    return true;
  }
  bool save(const char* key, const void* buf, size_t len) override {
    if (frozen) return true;
    if (len <= 512) {
      if (nvs_set_blob(nvs, key, buf, len) != ESP_OK) return false;
      return nvs_commit(nvs) == ESP_OK;
    }
    Shadow* sh = shadowFor(key, len);
    bool any = false, ok = true;
    for (size_t off = 0, i = 0; off < len; off += 256, i++) {
      size_t n = len - off < 256 ? len - off : 256;
      if (sh && sh->synced && memcmp(sh->data + off, (const uint8_t*)buf + off, n) == 0) continue;
      char k[16];
      snprintf(k, sizeof k, "%s.%u", key, (unsigned)i);
      if (nvs_set_blob(nvs, k, (const uint8_t*)buf + off, n) != ESP_OK) ok = false;
      any = true;
    }
    if (any && nvs_commit(nvs) != ESP_OK) ok = false;
    if (sh && ok) { memcpy(sh->data, buf, len); sh->synced = true; }
    return ok;
  }
  void eraseAll() override { doErase = true; }
  void reallyErase() {
    nvs_erase_all(nvs);
    frozen = true;
    for (auto& sh : shadows) sh.synced = false;
    nvs_set_u8(nvs, "init", 1);
    nvs_commit(nvs);
    logClear();
  }

  // ---------------------------------------------------- Protokoll im Flash (Ringpuffer)
  uint32_t secHeader(int s) {
    uint32_t h[2] = {0, 0};
    esp_partition_read(logPart, s * 4096, h, 8);
    return h[0] == LOG_MAGIC ? h[1] : 0;
  }
  void logFindHead() {
    if (!logPart) return;
    uint32_t best = 0;
    int bs = -1;
    for (int s = 0; s < LOG_SECTORS; s++) {
      uint32_t q = secHeader(s);
      if (q && q >= best) { best = q; bs = s; }
    }
    if (bs < 0) { newSector(0, 1); return; }
    logSec = bs;
    logSeq = best;
    logSlot = 64;
    for (int i = 1; i < 64; i++) {
      uint32_t w[2];
      esp_partition_read(logPart, logSec * 4096 + i * 64, w, 8);
      if (w[0] == 0xFFFFFFFF && w[1] == 0xFFFFFFFF) { logSlot = i; break; }
    }
  }
  void newSector(int s, uint32_t seq) {
    esp_partition_erase_range(logPart, s * 4096, 4096);
    uint32_t h[2] = {LOG_MAGIC, seq};
    esp_partition_write(logPart, s * 4096, h, 8);
    logSec = s;
    logSeq = seq;
    logSlot = 1;
  }
  void logAppend(const TgLogRec& r) override {
    if (!logPart || frozen) return;
    if (logSlot >= 64) newSector((logSec + 1) % LOG_SECTORS, logSeq + 1);
    esp_partition_write(logPart, logSec * 4096 + logSlot * 64, &r, sizeof r);
    logSlot++;
  }
  int logLoad(TgLogRec* out, int max) override {
    if (!logPart) return 0;
    // Sektoren nach Folge sortiert (älteste zuerst), nur die neuesten "max" Einträge behalten
    int order[LOG_SECTORS], n = 0;
    uint32_t seqs[LOG_SECTORS];
    for (int s = 0; s < LOG_SECTORS; s++) {
      uint32_t q = secHeader(s);
      if (!q) continue;
      int j = n++;
      while (j > 0 && seqs[j - 1] > q) { seqs[j] = seqs[j - 1]; order[j] = order[j - 1]; j--; }
      seqs[j] = q;
      order[j] = s;
    }
    int total = 0;
    TgLogRec r;
    for (int k = 0; k < n; k++)
      for (int i = 1; i < 64; i++) {
        esp_partition_read(logPart, order[k] * 4096 + i * 64, &r, 8);
        if (r.t == 0xFFFFFFFF && r.up == 0xFFFFFFFF) break;
        total++;
      }
    int skip = total > max ? total - max : 0, got = 0;
    for (int k = 0; k < n && got < max; k++)
      for (int i = 1; i < 64 && got < max; i++) {
        esp_partition_read(logPart, order[k] * 4096 + i * 64, &r, sizeof r);
        if (r.t == 0xFFFFFFFF && r.up == 0xFFFFFFFF) break;
        if (skip > 0) { skip--; continue; }
        r.who[23] = 0;
        r.txt[23] = 0;
        out[got++] = r;
      }
    return got;
  }
  void logClear() override {
    if (!logPart) return;
    esp_partition_erase_range(logPart, 0, LOG_SECTORS * 4096);
    newSector(0, 1);
  }

  // ---------------------------------------------------- Zeit
  uint32_t ms() override { return (uint32_t)(esp_timer_get_time() / 1000); }
  uint32_t unixTime(uint8_t* rank) override {
    time_t t = time(nullptr);
    uint8_t r = t > 1700000000 ? timeRank : 0;
    if (rank) *rank = r;
    return (uint32_t)t;
  }
  void setUnixTime(uint32_t t, uint8_t rank) override {
    struct timeval tv = {(time_t)t, 0};
    settimeofday(&tv, nullptr);
    timeRank = rank;
  }
  void localTime(uint32_t t, int* wd, int* mn) override {
    time_t tt = t;
    struct tm lt;
    localtime_r(&tt, &lt);
    *wd = (lt.tm_wday + 6) % 7;
    *mn = lt.tm_hour * 60 + lt.tm_min;
  }

  // ---------------------------------------------------- Relais & Sensoren
  void relayPulse(int pin, uint16_t ms) override {
    for (int g = 0; g < TG_GATES; g++) {
      if (relayPin[g] != pin) continue;
      esp_timer_stop(relayTimer[g]);
      gpio_set_level((gpio_num_t)pin, 0);
      esp_timer_start_once(relayTimer[g], (uint64_t)ms * 1000);
      ledFlashUntil = this->ms() + ms;
    }
  }
  void sensorSetup(int pin) override {
    gpio_config_t c = {};
    c.pin_bit_mask = 1ULL << pin;
    c.mode = GPIO_MODE_INPUT;
    c.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&c);
  }
  int sensorRaw(int pin) override { return pin >= 0 ? gpio_get_level((gpio_num_t)pin) : -1; }
  uint32_t ledFlashUntil = 0;

  // ---------------------------------------------------- ESP-NOW
  bool ensurePeer(const uint8_t* mac) {
    if (esp_now_is_peer_exist(mac)) return true;
    esp_now_peer_info_t p = {};
    memcpy(p.peer_addr, mac, 6);
    p.channel = 0;
    p.ifidx = WIFI_IF_STA;
    p.encrypt = false;
    if (esp_now_add_peer(&p) != ESP_OK) {
      // Liste voll: alles außer Broadcast entfernen
      esp_now_peer_info_t it;
      uint8_t del[20][6];
      int nd = 0;
      bool first = true;
      while (nd < 20 && esp_now_fetch_peer(first, &it) == ESP_OK) {
        first = false;
        if (it.peer_addr[0] != 0xFF) memcpy(del[nd++], it.peer_addr, 6);
      }
      for (int i = 0; i < nd; i++) esp_now_del_peer(del[i]);
      if (esp_now_add_peer(&p) != ESP_OK) return false;
    }
    applyRate(mac);
    return true;
  }
  // Funkrate: Long Range (250 kbit/s, größere Reichweite). Kommt keine Verbindung zustande,
  // wird abwechselnd auch die normale Rate (1 Mbit/s) probiert – Empfangen klappt immer beides.
  bool lrMode = true;
  uint32_t rateToggleAt = 30000;
  void applyRate(const uint8_t* mac) {
    esp_now_rate_config_t rc = {};
    if (lrMode) { rc.phymode = WIFI_PHY_MODE_LR; rc.rate = WIFI_PHY_RATE_LORA_250K; }
    else { rc.phymode = WIFI_PHY_MODE_11B; rc.rate = WIFI_PHY_RATE_1M_L; }
    esp_now_set_peer_rate_config(mac, &rc);
  }
  void rateLoop() {
    uint32_t t = ms();
    bool need = core->paired() ? !core->linkOnline() : (core->pairingActive() || !core->setupDone());
    if (!need) {
      rateToggleAt = t + (core->paired() ? 25000 : 12000);
      // Verbindung kam mit der normalen Rate zustande: nach 1 Minute wieder auf Long Range zurück.
      // Reißt die Verbindung dadurch ab, wird oben wieder abwechselnd probiert.
      if (!lrMode && core->paired()) {
        if (!lrBackAt) lrBackAt = t + 60000;
        else if ((int32_t)(t - lrBackAt) >= 0) { lrBackAt = 0; lrMode = true; applyAll(); Serial.println("Funk: zurueck auf Long Range"); }
      }
      return;
    }
    lrBackAt = 0;
    if ((int32_t)(t - rateToggleAt) < 0) return;
    rateToggleAt = t + (core->paired() ? 25000 : 12000);
    lrMode = !lrMode;
    applyAll();
  }
  uint32_t lrBackAt = 0;
  bool linkLongRange() override { return lrMode; }
  void applyAll() {
    esp_now_peer_info_t it;
    bool first = true;
    while (esp_now_fetch_peer(first, &it) == ESP_OK) {
      first = false;
      applyRate(it.peer_addr);
    }
  }
  void linkSend(const uint8_t* mac, const uint8_t* d, size_t n) override {
    static const uint8_t bc[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const uint8_t* to = mac ? mac : bc;
    if (!ensurePeer(to)) return;
    esp_now_send(to, d, n);
  }
  int linkChannel() override {
    uint8_t ch = 0;
    wifi_second_chan_t sc;
    esp_wifi_get_channel(&ch, &sc);
    return ch;
  }
  void myMac(uint8_t m[6]) override { esp_wifi_get_mac(WIFI_IF_STA, m); }
  uint32_t freeHeap() override { return esp_get_free_heap_size(); }
  void reboot(uint32_t d) override { rebootAt = ms() + d; if (!rebootAt) rebootAt = 1; }

  // ---------------------------------------------------- Auto-Auf: Beobachtungsliste
  void onSteer(const uint8_t* d, size_t n) override { steerOnSteer(d, n); }
  int remoteState(char* msg, size_t n) override {
    if (n) snprintf(msg, n, "%s", g_mqMsg);
    return g_mqState;
  }
  void setWatchList(const uint8_t (*m)[6], int n) override {
    if (n > TG_MAX_DEVICES * 2) n = TG_MAX_DEVICES * 2;
    portENTER_CRITICAL(&g_watchMux);
    for (int i = 0; i < n; i++) {
      memcpy(g_watch[i].mac, m[i], 6);
      g_watch[i].fresh = 0;
    }
    g_watchN = n;
    portEXIT_CRITICAL(&g_watchMux);
    if (wifiStarted) esp_wifi_set_promiscuous(n > 0 || g_shN > 0);
  }
  bool wifiStarted = false;

  // ---------------------------------------------------- WLAN
  void applyAp(const char* pass) override {
    apPass = pass;
    apPending = true;
    apAt = ms() + 3000;  // Antwort noch rausschicken lassen
  }
  void applySta(const char* ssid, const char* pass) override {
    staSsid = ssid;
    staPass = pass;
    staWant = ssid[0] != 0;
    if (testing) return;
    WiFi.disconnect(false, false);
    staConn = staConnecting = false;
    staBackoff = 5000;
    staNextAt = ms() + 500;
  }
  void wifiStatus(TgWifiStatus& s) override {
    s.staConfigured = staWant;
    s.staConnected = staConn;
    snprintf(s.ssid, sizeof s.ssid, "%s", staSsid.c_str());
    if (staConn) {
      snprintf(s.ip, sizeof s.ip, "%s", WiFi.localIP().toString().c_str());
      snprintf(s.gw, sizeof s.gw, "%s", WiFi.gatewayIP().toString().c_str());
      s.rssi = WiFi.RSSI();
    }
    s.channel = linkChannel();
    s.apClients = WiFi.softAPgetStationNum();
    s.ntpOk = ntpOk;
    snprintf(s.host, sizeof s.host, "garage-nr%d.local", TG_NODE);
  }
  void wifiScanStart() override {
    if (scanBusy || testing) return;
    scanBusy = true;
    WiFi.scanNetworks(true, false, false, 300);
  }
  int wifiScanResults(TgScan* r, int max, bool* busy) override {
    if (scanBusy) {
      int n = WiFi.scanComplete();
      if (n >= 0) {
        scanN = 0;
        for (int i = 0; i < n && scanN < 24; i++) {
          String s = WiFi.SSID(i);
          if (!s.length()) continue;
          int dup = -1;
          for (int k = 0; k < scanN; k++)
            if (s == scanRes[k].ssid) dup = k;
          if (dup >= 0) { if (WiFi.RSSI(i) > scanRes[dup].rssi) scanRes[dup].rssi = WiFi.RSSI(i); continue; }
          snprintf(scanRes[scanN].ssid, 33, "%s", s.c_str());
          scanRes[scanN].rssi = WiFi.RSSI(i);
          scanRes[scanN].ch = WiFi.channel(i);
          scanRes[scanN].secure = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
          scanN++;
        }
        WiFi.scanDelete();
        scanBusy = false;
      } else if (n == WIFI_SCAN_FAILED) {
        scanBusy = false;
      }
    }
    *busy = scanBusy;
    int k = scanN < max ? scanN : max;
    memcpy(r, scanRes, k * sizeof(TgScan));
    return k;
  }
  void wifiTestStart(const char* ssid, const char* pass) override {
    oldSsid = staSsid;
    oldPass = staPass;
    testSsid = ssid;
    testPass = pass;
    testing = true;
    testState = 1;
    testStart = ms();
    testRetryAt = 0;
    testAuthFails = 0;
    testMsg[0] = 0;
    WiFi.disconnect(false, false);
    staConn = false;
    staConnecting = true;
    staAttemptAt = ms();
    WiFi.begin(testSsid.c_str(), testPass.length() ? testPass.c_str() : nullptr);
  }
  int wifiTestState(char* msg, size_t n) override {
    snprintf(msg, n, "%s", testMsg);
    int s = testState;
    if (s >= 2) testState = 0;
    return s;
  }
  void onGotIp() {
    staConn = true;
    staConnecting = false;
    staBackoff = 5000;
    saveChannel(linkChannel());
    snprintf(gwStr, sizeof gwStr, "%s", WiFi.gatewayIP().toString().c_str());
    if (testing) {
      testing = false;
      staSsid = testSsid;
      staPass = testPass;
      staWant = true;
      testState = 2;
      snprintf(testMsg, sizeof testMsg, "Verbunden mit %s", staSsid.c_str());
    }
    if (!ntpStarted) {
      ntpStarted = true;
      sntp_set_time_sync_notification_cb([](struct timeval*) {
        extern EspPlatform plat;
        plat.ntpOk = true;
        plat.timeRank = 2;
      });
      configTzTime(TG_TZ, "pool.ntp.org", "time.cloudflare.com", gwStr);
    }
  }
  void onDisconnected(uint8_t reason) {
    staConn = false;
    if (testing) {
      bool auth = reason == WIFI_REASON_AUTH_FAIL || reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                  reason == WIFI_REASON_HANDSHAKE_TIMEOUT || reason == WIFI_REASON_MIC_FAILURE;
      if (auth && ++testAuthFails >= 2) {
        testFail("Passwort falsch");
        return;
      }
      testRetryAt = ms() + 2500;
      if (reason == WIFI_REASON_NO_AP_FOUND) snprintf(testMsg, sizeof testMsg, "Netz nicht gefunden – versuche weiter …");
      return;
    }
    if (staConnecting) {
      staConnecting = false;
      staNextAt = ms() + staBackoff;
      staBackoff = staBackoff * 2 > 120000 ? 120000 : staBackoff * 2;
    }
  }
  void wifiLoop() {
    uint32_t t = ms();
    if (apPending && (int32_t)(t - apAt) >= 0) {
      apPending = false;
      apConfig();
      WiFi.softAP(TG_AP_SSID, apPass.c_str(), linkChannel() ? linkChannel() : homeCh, 0, 8);
      WiFi.setTxPower(WIFI_POWER_19_5dBm);
    }
    if (testing) {
      if (t - testStart > 75000) {
        char m[64];
        snprintf(m, sizeof m, "„%s“ nicht erreichbar", testSsid.c_str());
        testFail(m);
      } else if (testRetryAt && (int32_t)(t - testRetryAt) >= 0) {
        testRetryAt = 0;
        WiFi.begin(testSsid.c_str(), testPass.length() ? testPass.c_str() : nullptr);
      }
      return;
    }
    if (staWant && !staConn) {
      if (staConnecting && t - staAttemptAt > 20000) {
        WiFi.disconnect(false, false);
        staConnecting = false;
        staNextAt = t + staBackoff;
        staBackoff = staBackoff * 2 > 120000 ? 120000 : staBackoff * 2;
      }
      if (!staConnecting && !hopping && !scanBusy && (int32_t)(t - staNextAt) >= 0) {
        staConnecting = true;
        staAttemptAt = t;
        WiFi.begin(staSsid.c_str(), staPass.length() ? staPass.c_str() : nullptr);
      }
    }
    if (!staWant && (staConn || staConnecting)) {
      WiFi.disconnect(false, false);
      staConn = staConnecting = false;
    }
  }
  void testFail(const char* m) {
    testing = false;
    testState = 3;
    snprintf(testMsg, sizeof testMsg, "%s", m);
    WiFi.disconnect(false, false);
    staSsid = oldSsid;
    staPass = oldPass;
    staConnecting = false;
    staNextAt = ms() + 1000;
    staBackoff = 5000;
  }
  void onPairRx() {
    // Kopplungsverkehr: auf diesem Kanal bleiben
    if (hopping) { hopping = false; saveChannel(linkChannel()); }
    hopPhaseAt = ms() + 15000;
  }
  // Partner auf anderem Kanal suchen (nur wenn kein Router-WLAN den Kanal vorgibt)
  void hopLoop() {
    uint32_t t = ms();
    bool staIdle = !staWant || (!staConn && !staConnecting);
    bool want = false;
    if (staIdle && !testing && !scanBusy && WiFi.softAPgetStationNum() == 0 && !core->pairingActive()) {
      if (!core->paired() && !core->setupDone()) want = true;  // frischer ESP32 sucht Kopplungsangebote
      if (core->paired() && !core->linkOnline() && TG_NODE == 2 && t - lastLinkRx > 20000 && t > 20000) want = true;
    }
    if (!want) {
      if (hopping) { hopping = false; esp_wifi_set_channel(homeCh, WIFI_SECOND_CHAN_NONE); }
      return;
    }
    if (!hopping) {
      if ((int32_t)(t - hopPhaseAt) < 0) return;  // Ruhephase auf dem Heimkanal
      hopping = true;
      hopCount = 0;
      hopCh = homeCh;
      hopAt = 0;
    }
    if ((int32_t)(t - hopAt) < 0) return;
    if (hopCount >= 13) {  // eine Runde fertig: 10 s auf dem Heimkanal bleiben
      hopping = false;
      esp_wifi_set_channel(homeCh, WIFI_SECOND_CHAN_NONE);
      hopPhaseAt = t + 10000;
      return;
    }
    hopCh = hopCh % 13 + 1;
    hopCount++;
    esp_wifi_set_channel(hopCh, WIFI_SECOND_CHAN_NONE);
    hopAt = t + 900;
    lock();
    core->sendHelloNow();
    unlock();
  }
  void onLinkRx() {
    lastLinkRx = ms();
    if (hopping) {
      hopping = false;
      saveChannel(linkChannel());
    }
  }

  // ---------------------------------------------------- Update
  void otaCheck() override {
    if (otaBusy) return;
    otaBusy = true;
    otaWantInstall = false;
    ota.st = 1;
    ota.pct = 0;
    snprintf(ota.msg, sizeof ota.msg, "Prüfe GitHub …");
    xTaskCreatePinnedToCore(otaTask, "ota", 10240, this, 3, nullptr, 0);
  }
  bool bootOta = false;  // nach Neustart Update laden, bevor der Broker verbindet
  void otaStart() override {
    if (otaBusy) return;
#if TG_NODE == 1
    // Broker-Verbindung belegt viel Speicher: erst neu starten, dann mit vollem Speicher laden
    if (g_mq && !bootOta) {
      nvs_set_u8(nvs, "otab", 1);
      nvs_commit(nvs);
      otaBusy = true;
      ota.st = 2;
      ota.pct = 0;
      snprintf(ota.msg, sizeof ota.msg, "Startet neu und lädt dann das Update …");
      Serial.println("Update: Neustart, danach Download ohne Broker");
      g_needRestart = true;
      return;
    }
#endif
    otaBusy = true;
    otaWantInstall = true;
    ota.st = 2;
    ota.pct = 0;
    snprintf(ota.msg, sizeof ota.msg, "Lade …");
    xTaskCreatePinnedToCore(otaTask, "ota", 10240, this, 3, nullptr, 0);
  }
  void otaStatus(TgOta& s) override { s = ota; }
  void otaFail(const char* m) {
    ota.st = 4;
    snprintf(ota.msg, sizeof ota.msg, "%s", m);
  }
  static void otaTask(void* arg) {
    EspPlatform* p = (EspPlatform*)arg;
    // Zwei TLS-Verbindungen gleichzeitig (Broker + GitHub) brauchen viel Speicher: Broker kurz trennen
    bool hadMq = g_mq != nullptr;
    g_mqPause = true;
    if (hadMq) { mqStop(); vTaskDelay(pdMS_TO_TICKS(300)); }
    if (!p->staConn) p->otaFail("Kein Internet (Heimnetz nicht verbunden)");
    else if (p->fetchManifest()) {
      if (p->otaWantInstall) p->download();
      else {
        p->ota.st = 0;
        snprintf(p->ota.msg, sizeof p->ota.msg, "%s",
                 tgParseVersion(p->ota.manVer) > tgParseVersion(TG_VERSION) ? "Update verfügbar" : "Aktuell");
      }
    }
    // Nach der Verbindung zu GitHub ist der Speicher oft zerstückelt – reicht der größte Block
    // nicht mehr für die Broker-Verbindung, startet der ESP32 kurz neu (dauert ~5 s).
    if (hadMq && heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < 45000) g_needRestart = true;
    g_mqPause = false;
    p->otaBusy = false;
    vTaskDelete(nullptr);
  }
  esp_http_client_handle_t httpOpen(const char* url, int64_t* len) {
    esp_http_client_config_t c = {};
    c.url = url;
    c.timeout_ms = 15000;
    c.crt_bundle_attach = rootsAttach;
    c.buffer_size = 2048;
    c.buffer_size_tx = 1024;
    c.user_agent = "TobiGarage/" TG_VERSION;
    c.keep_alive_enable = false;
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return nullptr;
    g_httpErr[0] = 0;
    for (int i = 0; i < 4; i++) {
      esp_err_t e = esp_http_client_open(h, 0);
      if (e != ESP_OK) {
        snprintf(g_httpErr, sizeof g_httpErr, "%s, frei %u KB", esp_err_to_name(e), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) / 1024));
        break;
      }
      *len = esp_http_client_fetch_headers(h);
      int st = esp_http_client_get_status_code(h);
      if (st != 200 && !(st >= 300 && st < 400)) snprintf(g_httpErr, sizeof g_httpErr, "HTTP %d", st);
      if (st == 200) return h;
      if (st >= 300 && st < 400) {
        esp_http_client_set_redirection(h);
        esp_http_client_close(h);
        continue;
      }
      break;
    }
    esp_http_client_cleanup(h);
    return nullptr;
  }
  bool fetchManifest() {
    char url[160];
    snprintf(url, sizeof url, "%s?n=%08lx", TG_MANIFEST_URL, (unsigned long)esp_random());
    int64_t len = 0;
    esp_http_client_handle_t h = httpOpen(url, &len);
    if (!h) {
      char m[140];
      snprintf(m, sizeof m, "GitHub nicht erreichbar%s%s%s", g_httpErr[0] ? " (" : "", g_httpErr, g_httpErr[0] ? ")" : "");
      otaFail(m);
      return false;
    }
    std::string body;
    char buf[512];
    int r;
    while ((r = esp_http_client_read(h, buf, sizeof buf)) > 0 && body.size() < 8192) body.append(buf, r);
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    cJSON* j = cJSON_ParseWithLength(body.data(), body.size());
    if (!j) { otaFail("Update-Liste ungültig"); return false; }
    cJSON* prod = cJSON_GetObjectItem(j, "product");
    cJSON* ver = cJSON_GetObjectItem(j, "version");
    cJSON* nodes = cJSON_GetObjectItem(j, "nodes");
    cJSON* me = nodes ? cJSON_GetObjectItem(nodes, STR(TG_NODE)) : nullptr;
    cJSON* u = me ? cJSON_GetObjectItem(me, "url") : nullptr;
    cJSON* sz = me ? cJSON_GetObjectItem(me, "size") : nullptr;
    cJSON* sh = me ? cJSON_GetObjectItem(me, "sha256") : nullptr;
    bool ok = cJSON_IsString(prod) && !strcmp(prod->valuestring, TG_PRODUCT) && cJSON_IsString(ver) && cJSON_IsString(u) &&
              cJSON_IsNumber(sz) && cJSON_IsString(sh) && strlen(sh->valuestring) == 64 && !strncmp(u->valuestring, "https://", 8);
    if (ok) {
      snprintf(ota.manVer, sizeof ota.manVer, "%s", ver->valuestring);
      cJSON* d = cJSON_GetObjectItem(j, "date");
      cJSON* n = cJSON_GetObjectItem(j, "notes");
      snprintf(ota.manDate, sizeof ota.manDate, "%s", cJSON_IsString(d) ? d->valuestring : "");
      snprintf(ota.manNotes, sizeof ota.manNotes, "%s", cJSON_IsString(n) ? n->valuestring : "");
      snprintf(manUrl, sizeof manUrl, "%s", u->valuestring);
      snprintf(manSha, sizeof manSha, "%s", sh->valuestring);
      manSize = (uint32_t)sz->valuedouble;
      ota.manOk = true;
    } else {
      otaFail("Update-Liste passt nicht");
    }
    cJSON_Delete(j);
    return ok;
  }
  void download() {
    const esp_partition_t* part = esp_ota_get_next_update_partition(nullptr);
    if (!part || manSize > part->size) { otaFail("Kein Platz für Update"); return; }
    int64_t len = 0;
    esp_http_client_handle_t h = httpOpen(manUrl, &len);
    if (!h) { otaFail("Download nicht möglich"); return; }
    esp_ota_handle_t oh;
    if (esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &oh) != ESP_OK) {
      esp_http_client_cleanup(h);
      otaFail("Update-Speicher Fehler");
      return;
    }
    Verifier v;
    uint8_t* buf = (uint8_t*)malloc(4096);
    uint32_t got = 0;
    int r;
    bool ok = buf != nullptr;
    while (ok && (r = esp_http_client_read(h, (char*)buf, 4096)) > 0) {
      v.feed(buf, r);
      if (esp_ota_write(oh, buf, r) != ESP_OK) ok = false;
      got += r;
      ota.pct = manSize ? (uint8_t)(got * 100ull / manSize) : 0;
    }
    free(buf);
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    char shaHex[65];
    v.finish(shaHex);
    if (!ok || got != manSize) { esp_ota_abort(oh); otaFail("Download abgebrochen"); return; }
    if (strcasecmp(shaHex, manSha)) { esp_ota_abort(oh); otaFail("Prüfsumme falsch"); return; }
    if (v.node != TG_NODE) { esp_ota_abort(oh); otaFail("Falsche Datei für diesen ESP32"); return; }
    if (esp_ota_end(oh) != ESP_OK || esp_ota_set_boot_partition(part) != ESP_OK) { otaFail("Firmware ungültig"); return; }
    ota.st = 3;
    ota.pct = 100;
    snprintf(ota.msg, sizeof ota.msg, "Installiert – Neustart");
    lock();
    core->logEvent(LOG_SYSTEM, 0xFF, SRC_SYSTEM, 0, "Update", ota.manVer);
    unlock();
    reboot(2500);
  }
  // Prüft beim Update: SHA-256 der Datei und die Firmware-Kennung (welcher ESP32)
  struct Verifier {
    tgc::Sha256 sha;
    char tail[40];
    int tl = 0;
    int node = 0;
    Verifier() { sha.begin(); }
    void feed(const uint8_t* d, size_t n) {
      sha.update(d, n);
      static const char* mk = TG_FW_MARKER "nr";
      size_t ml = strlen(mk);
      // Übergänge zwischen Blöcken mit abdecken
      char win[80];
      size_t take = n < 40 ? n : 40;
      memcpy(win, tail, tl);
      memcpy(win + tl, d, take);
      scan(win, tl + take, mk, ml);
      scan((const char*)d, n, mk, ml);
      size_t keep = n < 39 ? n : 39;
      memcpy(tail, d + n - keep, keep);
      tl = keep;
    }
    void scan(const char* p, size_t n, const char* mk, size_t ml) {
      if (node || n <= ml) return;
      for (size_t i = 0; i + ml < n; i++)
        if (p[i] == 'T' && !memcmp(p + i, mk, ml)) {
          char c = p[i + ml];
          if (c >= '1' && c <= '9') { node = c - '0'; return; }
        }
    }
    void finish(char out[65]) {
      uint8_t h[32];
      sha.finish(h);
      tgc::toHex(h, 32, out);
    }
  };
};

EspPlatform plat;

// ======================================================================= ESP-NOW
static void onLinkRecv(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
  if (len <= 0 || len > 250) return;
  LinkMsg m;
  memcpy(m.mac, info->src_addr, 6);
  m.rssi = info->rx_ctrl ? info->rx_ctrl->rssi : 0;
  m.len = len;
  memcpy(m.data, data, len);
  xQueueSend(g_linkQ, &m, 0);
}

// ======================================================================= Auto-Auf-Sniffer
static void onSniff(void* buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_MGMT && type != WIFI_PKT_DATA) return;
  const wifi_promiscuous_pkt_t* p = (const wifi_promiscuous_pkt_t*)buf;
  if (p->rx_ctrl.sig_len < 24) return;
  const uint8_t* a2 = p->payload + 10;  // Sender-Adresse
  int sn = g_shN;
  for (int i = 0; i < sn; i++) {
    if (g_sh[i].mac[5] != a2[5] || memcmp(g_sh[i].mac, a2, 6)) continue;
    g_sh[i].rssi = p->rx_ctrl.rssi;
    g_sh[i].at = (uint32_t)(esp_timer_get_time() / 1000);
    break;
  }
  int n = g_watchN;
  for (int i = 0; i < n; i++) {
    if (g_watch[i].mac[5] != a2[5] || memcmp(g_watch[i].mac, a2, 6)) continue;
    g_watch[i].rssi = p->rx_ctrl.rssi;
    g_watch[i].at = (uint32_t)(esp_timer_get_time() / 1000);
    g_watch[i].fresh = 1;
    return;
  }
}

// ======================================================================= WLAN-Umschaltung
// Jeder ESP32 meldet dem anderen jede Sekunde:
//   A) seine eigenen WLAN-Gäste mit Signalstärke,  B) wie stark er die Gäste des anderen hört.
// Hört der andere ein Handy mindestens TG_STEER_DB stärker, wird es hier abgemeldet und
// verbindet sich neu – beim stärkeren ESP32. Kommt ein Handy dagegen ohne diesen Vorsprung
// vom anderen ESP32 herüber, wird es zurückgeschickt (höchstens 3x pro Minute).
struct SteerPeerCli {
  uint8_t mac[6];
  int8_t rssi;  // wie stark der andere sein eigenes Handy hört
  uint32_t at;
};
static SteerPeerCli g_spc[8];
static int g_spcN = 0;
struct SteerMine {
  uint8_t mac[6];
  int8_t peerRssi;  // wie stark der andere unser Handy hört
  uint32_t peerAt;
  uint8_t better;   // wie oft hintereinander der andere >= 20 dB besser war
  uint32_t kickUntil;
};
static SteerMine g_sm[10];
struct SteerReject {
  uint8_t mac[6];
  uint32_t winStart;
  uint8_t count;
};
static SteerReject g_srj[8];
static uint8_t g_newSta[6];
static volatile bool g_newStaPending = false;
static uint32_t g_steerAt = 0;

static SteerMine* steerMine(const uint8_t* mac, bool create) {
  SteerMine* freeSlot = nullptr;
  for (auto& m : g_sm) {
    if (!memcmp(m.mac, mac, 6)) return &m;
    if (!freeSlot && !m.mac[0] && !m.mac[1] && !m.mac[2] && !m.mac[3] && !m.mac[4] && !m.mac[5]) freeSlot = &m;
  }
  if (!create) return nullptr;
  if (!freeSlot) freeSlot = &g_sm[0];
  memset(freeSlot, 0, sizeof *freeSlot);
  memcpy(freeSlot->mac, mac, 6);
  return freeSlot;
}

static void steerKick(const uint8_t* mac) {
  uint16_t aid = 0;
  if (esp_wifi_ap_get_sta_aid(mac, &aid) == ESP_OK && aid) esp_wifi_deauth_sta(aid);
}

static void steerOnSteer(const uint8_t* d, size_t n) {
  if (TG_STEER_DB <= 0) return;
  uint32_t now = millis();
  if (n < 2) return;
  size_t o = 0;
  int ka = d[o++];
  if (o + ka * 7 + 1 > n) return;
  // A) Gäste des anderen -> mithören
  g_spcN = 0;
  portENTER_CRITICAL(&g_watchMux);
  int old = g_shN;
  SteerHeard keep[8];
  memcpy(keep, g_sh, sizeof keep);
  int sn = 0;
  for (int i = 0; i < ka && i < 8; i++) {
    const uint8_t* q = d + o + i * 7;
    memcpy(g_spc[g_spcN].mac, q, 6);
    g_spc[g_spcN].rssi = (int8_t)q[6];
    g_spc[g_spcN].at = now;
    g_spcN++;
    SteerHeard h = {};
    memcpy(h.mac, q, 6);
    h.rssi = -127;
    for (int j = 0; j < old; j++)
      if (!memcmp(keep[j].mac, q, 6)) h = keep[j];
    g_sh[sn++] = h;
  }
  g_shN = sn;
  portEXIT_CRITICAL(&g_watchMux);
  if ((old > 0) != (sn > 0)) esp_wifi_set_promiscuous(sn > 0 || g_watchN > 0);
  o += ka * 7;
  // B) wie stark der andere unsere Gäste hört
  int kb = d[o++];
  if (o + kb * 7 > n) return;
  for (int i = 0; i < kb; i++) {
    const uint8_t* q = d + o + i * 7;
    SteerMine* m = steerMine(q, true);
    m->peerRssi = (int8_t)q[6];
    m->peerAt = now;
  }
}

static void steerLoop() {
  if (TG_STEER_DB <= 0) return;
  uint32_t now = millis();
  // neu angemeldetes Handy: kommt es ohne 20-dB-Vorsprung vom anderen ESP32?
  if (g_newStaPending) {
    g_newStaPending = false;
    uint8_t mac[6];
    memcpy(mac, g_newSta, 6);
    bool online = false;
    lock();
    online = core->linkOnline();
    unlock();
    if (online) {
      for (int i = 0; i < g_spcN; i++) {
        if (memcmp(g_spc[i].mac, mac, 6) || now - g_spc[i].at > 10000) continue;
        int8_t mine = -127;
        portENTER_CRITICAL(&g_watchMux);
        for (int j = 0; j < g_shN; j++)
          if (!memcmp(g_sh[j].mac, mac, 6) && now - g_sh[j].at < 5000) mine = g_sh[j].rssi;
        portEXIT_CRITICAL(&g_watchMux);
        if (mine == -127 || mine >= g_spc[i].rssi + TG_STEER_DB) break;  // unbekannt oder klar besser: bleiben
        SteerReject* r = nullptr;
        for (auto& x : g_srj) if (!memcmp(x.mac, mac, 6)) r = &x;
        if (!r) { r = &g_srj[esp_random() % 8]; memset(r, 0, sizeof *r); memcpy(r->mac, mac, 6); }
        if (now - r->winStart > 60000) { r->winStart = now; r->count = 0; }
        if (r->count < 3) { r->count++; steerKick(mac); }
        break;
      }
    }
  }
  if (now - g_steerAt < 1000) return;
  g_steerAt = now;
  wifi_sta_list_t list = {};
  if (esp_wifi_ap_get_sta_list(&list) != ESP_OK) list.num = 0;
  uint8_t buf[2 + 16 * 7];
  size_t o = 0;
  int ka = list.num > 8 ? 8 : list.num;
  buf[o++] = (uint8_t)ka;
  for (int i = 0; i < ka; i++) {
    memcpy(buf + o, list.sta[i].mac, 6);
    buf[o + 6] = (uint8_t)list.sta[i].rssi;
    o += 7;
  }
  size_t cntAt = o++;
  int kb = 0;
  portENTER_CRITICAL(&g_watchMux);
  for (int j = 0; j < g_shN && kb < 8; j++) {
    if (now - g_sh[j].at > 3000) continue;
    memcpy(buf + o, g_sh[j].mac, 6);
    buf[o + 6] = (uint8_t)g_sh[j].rssi;
    o += 7;
    kb++;
  }
  portEXIT_CRITICAL(&g_watchMux);
  buf[cntAt] = (uint8_t)kb;
  bool online;
  lock();
  online = core->linkOnline();
  if (online) core->sendSteer(buf, o);
  unlock();
  if (!online) return;
  // eigene Gäste: hört der andere sie mindestens 20 dB stärker?
  for (int i = 0; i < ka; i++) {
    SteerMine* m = steerMine(list.sta[i].mac, false);
    if (!m) continue;
    if (now - m->peerAt > 2500) { m->better = 0; continue; }
    if (m->peerRssi >= list.sta[i].rssi + TG_STEER_DB) {
      if (++m->better >= 3 && (int32_t)(now - m->kickUntil) >= 0) {
        m->better = 0;
        m->kickUntil = now + 20000;  // nicht öfter als alle 20 s
        steerKick(list.sta[i].mac);
      }
    } else {
      m->better = 0;
    }
  }
}

// ======================================================================= HTTP
static const char* statusLine(int s) {
  switch (s) {
    case 200: return "200 OK";
    case 304: return "304 Not Modified";
    case 400: return "400 Bad Request";
    case 401: return "401 Unauthorized";
    case 403: return "403 Forbidden";
    case 404: return "404 Not Found";
    case 405: return "405 Method Not Allowed";
    case 409: return "409 Conflict";
    case 413: return "413 Payload Too Large";
    case 429: return "429 Too Many Requests";
    case 503: return "503 Service Unavailable";
  }
  return "500 Internal Server Error";
}

// Adresse und WLAN-Adresse (MAC) des Handys bestimmen
static void clientInfo(httpd_req_t* req, TgReq& q) {
  int fd = httpd_req_to_sockfd(req);
  struct sockaddr_storage ss;
  socklen_t sl = sizeof ss;
  if (getpeername(fd, (struct sockaddr*)&ss, &sl) != 0) return;
  uint32_t ip = 0;
  if (ss.ss_family == AF_INET) ip = ((struct sockaddr_in*)&ss)->sin_addr.s_addr;
  else if (ss.ss_family == AF_INET6) {
    struct sockaddr_in6* s6 = (struct sockaddr_in6*)&ss;
    memcpy(&ip, &s6->sin6_addr.un.u8_addr[12], 4);
  }
  q.ip = ip;
  bool viaAp = (ip & 0x00FFFFFF) == 0x0004A8C0;  // 192.168.4.x
  q.viaAp = viaAp;
  if (viaAp) {
    wifi_sta_list_t sl2;
    if (esp_wifi_ap_get_sta_list(&sl2) != ESP_OK) return;
    esp_netif_t* ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    for (int i = 0; i < sl2.num; i++) {
      esp_netif_pair_mac_ip_t pr = {};
      memcpy(pr.mac, sl2.sta[i].mac, 6);
      if (ap && esp_netif_dhcps_get_clients_by_mac(ap, 1, &pr) == ESP_OK && pr.ip.addr == ip) {
        memcpy(q.mac, pr.mac, 6);
        q.hasMac = true;
        return;
      }
    }
  } else {
    esp_netif_t* st = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    struct netif* nif = st ? (struct netif*)esp_netif_get_netif_impl(st) : nullptr;
    if (!nif) return;
    ip4_addr_t a;
    a.addr = ip;
    struct eth_addr* eth = nullptr;
    const ip4_addr_t* ipr = nullptr;
    LOCK_TCPIP_CORE();
    if (etharp_find_addr(nif, &a, &eth, &ipr) >= 0 && eth) {
      memcpy(q.mac, eth->addr, 6);
      q.hasMac = true;
    }
    UNLOCK_TCPIP_CORE();
  }
}

static esp_err_t sendJson(httpd_req_t* req, int status, const std::string& body) {
  httpd_resp_set_status(req, statusLine(status));
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, body.data(), body.size());
}

static esp_err_t apiHandler(httpd_req_t* req) {
  char path[96];
  size_t pl = strcspn(req->uri, "?");
  if (pl >= sizeof path) pl = sizeof path - 1;
  memcpy(path, req->uri, pl);
  path[pl] = 0;
  std::string body;
  if (req->method == HTTP_POST) {
    int total = req->content_len;
    if (total > 6000) return sendJson(req, 413, "{\"ok\":0,\"err\":\"size\",\"msg\":\"Anfrage zu groß\"}");
    body.resize(total);
    int got = 0;
    while (got < total) {
      int r = httpd_req_recv(req, &body[got], total - got);
      if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
      if (r <= 0) return ESP_FAIL;
      got += r;
    }
  }
  char hId[16] = "", hCtr[24] = "", hMac[40] = "", hBoot[16] = "";
  TgReq q;
  q.method = req->method == HTTP_POST ? "POST" : req->method == HTTP_GET ? "GET" : "OTHER";
  q.path = path;
  q.body = body.c_str();
  q.bodyLen = body.size();
  if (httpd_req_get_hdr_value_str(req, "X-Tg-Id", hId, sizeof hId) == ESP_OK) q.hId = hId;
  if (httpd_req_get_hdr_value_str(req, "X-Tg-Ctr", hCtr, sizeof hCtr) == ESP_OK) q.hCtr = hCtr;
  if (httpd_req_get_hdr_value_str(req, "X-Tg-Mac", hMac, sizeof hMac) == ESP_OK) q.hMac = hMac;
  if (httpd_req_get_hdr_value_str(req, "X-Tg-Boot", hBoot, sizeof hBoot) == ESP_OK) q.hBoot = hBoot;
  if (q.hId) clientInfo(req, q);
  else {
    TgReq tmp;
    clientInfo(req, tmp);
    q.ip = tmp.ip;
  }
  TgRes r;
  lock();
  core->handle(q, r);
  unlock();
  return sendJson(req, r.status, r.body);
}

// ======================================================================= Fernzugriff (MQTT-Tunnel)
// Nur ESP Haupttor (Nr. 1) im Heim-WLAN. Das Handy schickt dieselben signierten API-Anfragen
// wie im WLAN – verpackt in MQTT – an tobigarage/<id>/q; die Antwort geht an tobigarage/<id>/a/<handy>.
static uint32_t g_mqVer = 0;
static char g_mqSys[17] = "";
static char g_mqTopicQ[48] = "";
static uint32_t g_mqRetryAt = 0;

static void mqHandle(const char* data, int len) {
  cJSON* m = cJSON_ParseWithLength(data, len);
  if (!m) return;
  const cJSON* c = cJSON_GetObjectItem(m, "c");
  const cJSON* i = cJSON_GetObjectItem(m, "i");
  const cJSON* p = cJSON_GetObjectItem(m, "p");
  if (!cJSON_IsString(c) || !cJSON_IsString(p) || strlen(c->valuestring) > 24 || strlen(p->valuestring) > 90) { cJSON_Delete(m); return; }
  for (const char* x = c->valuestring; *x; x++)
    if (!isalnum((unsigned char)*x) && *x != '-' && *x != '_') { cJSON_Delete(m); return; }
  const cJSON* me = cJSON_GetObjectItem(m, "m");
  const cJSON* b = cJSON_GetObjectItem(m, "b");
  const cJSON* hh = cJSON_GetObjectItem(m, "h");
  TgReq q;
  q.remote = true;
  q.method = cJSON_IsString(me) && !strcmp(me->valuestring, "GET") ? "GET" : "POST";
  q.path = p->valuestring;
  q.body = cJSON_IsString(b) ? b->valuestring : "";
  q.bodyLen = strlen(q.body);
  if (cJSON_IsObject(hh)) {
    const cJSON* x;
    if (cJSON_IsString(x = cJSON_GetObjectItem(hh, "id"))) q.hId = x->valuestring;
    if (cJSON_IsString(x = cJSON_GetObjectItem(hh, "ctr"))) q.hCtr = x->valuestring;
    if (cJSON_IsString(x = cJSON_GetObjectItem(hh, "mac"))) q.hMac = x->valuestring;
    if (cJSON_IsString(x = cJSON_GetObjectItem(hh, "boot"))) q.hBoot = x->valuestring;
  }
  TgRes r;
  if (strncmp(q.path, "/api/", 5)) { r.status = 404; r.body = "{\"ok\":0,\"err\":\"notfound\",\"msg\":\"Unbekannte Anfrage\"}"; }
  else {
    lock();
    core->handle(q, r);
    unlock();
  }
  cJSON* a = cJSON_CreateObject();
  cJSON_AddNumberToObject(a, "i", cJSON_IsNumber(i) ? i->valuedouble : 0);
  cJSON_AddNumberToObject(a, "s", r.status);
  cJSON_AddStringToObject(a, "b", r.body.c_str());
  char* out = cJSON_PrintUnformatted(a);
  char topic[80];
  snprintf(topic, sizeof topic, "tobigarage/%s/a/%s", g_mqSys, c->valuestring);
  int pr = -1;
  if (out && g_mq) pr = esp_mqtt_client_publish(g_mq, topic, out, 0, 0, 0);
  if (pr < 0 && g_mq) {
    char e[160];
    snprintf(e, sizeof e, "{\"i\":%.0f,\"s\":500,\"b\":\"{\\\"ok\\\":0,\\\"err\\\":\\\"big\\\",\\\"msg\\\":\\\"Antwort zu groß für Fernzugriff (%u Bytes)\\\"}\"}", cJSON_IsNumber(i) ? i->valuedouble : 0.0, (unsigned)r.body.size());
    esp_mqtt_client_publish(g_mq, topic, e, 0, 0, 0);
  }
  cJSON_free(out);
  cJSON_Delete(a);
  cJSON_Delete(m);
}

static void mqEvent(void*, esp_event_base_t, int32_t id, void* data) {
  esp_mqtt_event_handle_t e = (esp_mqtt_event_handle_t)data;
  switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
      g_mqFail = 0;
      g_mqState = 2;
      g_mqMsg[0] = 0;
      esp_mqtt_client_subscribe(e->client, g_mqTopicQ, 0);
      break;
    case MQTT_EVENT_DISCONNECTED:
      if (g_mqState == 2) { g_mqState = 1; snprintf(g_mqMsg, sizeof g_mqMsg, "Verbindung getrennt – verbinde neu"); }
      break;
    case MQTT_EVENT_ERROR:
      g_mqFail++;
      g_mqState = 3;
      if (e->error_handle && e->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED)
        snprintf(g_mqMsg, sizeof g_mqMsg, "Broker lehnt ab – Benutzer/Passwort prüfen");
      else
        snprintf(g_mqMsg, sizeof g_mqMsg, "Keine Verbindung zum Broker");
      break;
    case MQTT_EVENT_DATA:
      if (e->current_data_offset == 0 && e->data_len == e->total_data_len) mqHandle(e->data, e->data_len);
      break;
    default:
      break;
  }
}

static void mqStop() {
  if (!g_mq) return;
  esp_mqtt_client_stop(g_mq);
  esp_mqtt_client_destroy(g_mq);
  g_mq = nullptr;
}

static void mqLoop() {
  static uint32_t hb = 0, restartAt = 0;
  if (millis() - hb > 60000) {
    hb = millis();
    Serial.printf("Heap frei %u, groesster Block %u, MQTT %d (Fehler %d)\n", (unsigned)esp_get_free_heap_size(),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), g_mqState, g_mqFail);
  }
  // Broker 5x hintereinander nicht erreichbar, obwohl Heimnetz da ist -> meist Speicher -> Neustart
  if (g_mqFail >= 5 && millis() > 180000 && !restartAt) { Serial.println("MQTT: zu viele Fehler, Neustart"); g_needRestart = true; }
  if (g_needRestart && !restartAt) restartAt = millis() + 2000;
  if (restartAt && (int32_t)(millis() - restartAt) >= 0) esp_restart();
  if (TG_NODE != 1 || g_mqPause) return;
  static uint32_t at = 0;
  uint32_t now = millis();
  if (now - at < 1000) return;
  at = now;
  TgRemoteCfg rc;
  lock();
  rc = core->remoteCfg();
  unlock();
  TgWifiStatus ws;
  plat.wifiStatus(ws);
  bool want = rc.on && rc.user[0] && rc.pass[0] && rc.sys[0] && ws.staConnected;
  if (!want) {
    if (g_mq) mqStop();
    g_mqState = 0;
    snprintf(g_mqMsg, sizeof g_mqMsg, "%s", !rc.on ? "" : !ws.staConnected ? "Wartet auf Heim-WLAN (Internet)" : "Zugangsdaten fehlen");
    return;
  }
  if (g_mq && rc.ver == g_mqVer) return;
  if (g_mq) mqStop();
  if ((int32_t)(now - g_mqRetryAt) < 0) return;
  g_mqRetryAt = now + 3000;
  g_mqVer = rc.ver;
  snprintf(g_mqSys, sizeof g_mqSys, "%s", rc.sys);
  snprintf(g_mqTopicQ, sizeof g_mqTopicQ, "tobigarage/%s/q", rc.sys);
  static char user[33], pass[65], cid[48];
  snprintf(user, sizeof user, "%s", rc.user);
  snprintf(pass, sizeof pass, "%s", rc.pass);
  snprintf(cid, sizeof cid, "tobigarage-%s-esp", rc.sys);
  esp_mqtt_client_config_t cfg = {};
  cfg.broker.address.hostname = TG_MQTT_HOST;
  cfg.broker.address.port = TG_MQTT_PORT;
  cfg.broker.address.transport = MQTT_TRANSPORT_OVER_SSL;
  cfg.broker.verification.certificate = TG_MQTT_CA;
  cfg.credentials.username = user;
  cfg.credentials.client_id = cid;
  cfg.credentials.authentication.password = pass;
  cfg.session.keepalive = 45;
  cfg.buffer.size = 4096;      // Anfragen sind klein
  cfg.buffer.out_size = 4096;  // größere Antworten sendet esp-mqtt in Stücken
  cfg.network.reconnect_timeout_ms = 5000;
  cfg.task.stack_size = 8192;
  g_mq = esp_mqtt_client_init(&cfg);
  if (!g_mq) { g_mqState = 3; snprintf(g_mqMsg, sizeof g_mqMsg, "Zu wenig Speicher"); return; }
  esp_mqtt_client_register_event(g_mq, MQTT_EVENT_ANY, mqEvent, nullptr);
  g_mqState = 1;
  snprintf(g_mqMsg, sizeof g_mqMsg, "Verbinde mit Broker …");
  esp_mqtt_client_start(g_mq);
}

// Internet-Prüfung der Handys beantworten: Sonst hält Android/iOS das WLAN "Tobias" für
// "ohne Internet" und schickt bei eingeschalteten mobilen Daten alles übers Mobilnetz –
// dann ist 192.168.4.1 nicht erreichbar.
static bool connCheck(httpd_req_t* req) {
  const char* u = req->uri;
  if (!strncmp(u, "/generate_204", 13) || !strncmp(u, "/gen_204", 8)) {
    httpd_resp_set_status(req, "204 No Content");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_send(req, nullptr, 0);
    return true;
  }
  const char* body = nullptr;
  if (!strncmp(u, "/hotspot-detect.html", 20) || !strncmp(u, "/library/test/success.html", 26))
    body = "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>";
  else if (!strncmp(u, "/connecttest.txt", 16)) body = "Microsoft Connect Test";
  else if (!strncmp(u, "/ncsi.txt", 9)) body = "Microsoft NCSI";
  else if (!strncmp(u, "/canonical.html", 15)) body = "<meta http-equiv=\"refresh\" content=\"0;url=https://support.mozilla.org/kb/captive-portal\"/>";
  else if (!strncmp(u, "/success.txt", 12)) body = "success\n";
  if (!body) return false;
  httpd_resp_set_type(req, strstr(u, ".txt") ? "text/plain" : "text/html");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
  return true;
}

static esp_err_t getHandler(httpd_req_t* req) {
  if (!strncmp(req->uri, "/api/", 5)) return apiHandler(req);
  if (connCheck(req)) return ESP_OK;
  char path[64];
  size_t pl = strcspn(req->uri, "?");
  if (pl >= sizeof path) pl = sizeof path - 1;
  memcpy(path, req->uri, pl);
  path[pl] = 0;
  if (!strcmp(path, "/index.html")) strcpy(path, "/");
  for (int i = 0; i < TG_UI_COUNT; i++) {
    const TgUiFile& f = TG_UI_FILES[i];
    if (strcmp(f.path, path)) continue;
    char inm[40];
    if (httpd_req_get_hdr_value_str(req, "If-None-Match", inm, sizeof inm) == ESP_OK && !strcmp(inm, TG_UI_ETAG)) {
      httpd_resp_set_status(req, "304 Not Modified");
      httpd_resp_set_hdr(req, "ETag", TG_UI_ETAG);
      return httpd_resp_send(req, nullptr, 0);
    }
    httpd_resp_set_type(req, f.type);
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(req, "ETag", TG_UI_ETAG);
    return httpd_resp_send(req, (const char*)f.data, f.len);
  }
  httpd_resp_set_status(req, "302 Found");
  httpd_resp_set_hdr(req, "Location", "/");
  return httpd_resp_send(req, nullptr, 0);
}

static esp_err_t postHandler(httpd_req_t* req) { return apiHandler(req); }

// Update per Datei (Admin): Datei wird beim Empfang geprüft und erst am Ende aktiviert
static esp_err_t uploadHandler(httpd_req_t* req) {
  char hId[16] = "", hCtr[24] = "", hMac[40] = "", hBoot[16] = "", hSha[70] = "";
  httpd_req_get_hdr_value_str(req, "X-Tg-Id", hId, sizeof hId);
  httpd_req_get_hdr_value_str(req, "X-Tg-Ctr", hCtr, sizeof hCtr);
  httpd_req_get_hdr_value_str(req, "X-Tg-Mac", hMac, sizeof hMac);
  httpd_req_get_hdr_value_str(req, "X-Tg-Boot", hBoot, sizeof hBoot);
  httpd_req_get_hdr_value_str(req, "X-Tg-Sha", hSha, sizeof hSha);
  TgReq q;
  q.method = "POST";
  q.path = "/api/adm/ota-up";
  q.hId = hId;
  q.hCtr = hCtr;
  q.hMac = hMac;
  q.hBoot = hBoot;
  clientInfo(req, q);
  std::string err;
  lock();
  bool ok = strlen(hSha) == 64 && core->authAdminUpload(q, hSha, err);
  unlock();
  if (!ok) return sendJson(req, 401, err.size() ? err : "{\"ok\":0,\"err\":\"auth\",\"msg\":\"Nicht erlaubt\"}");
  const esp_partition_t* part = esp_ota_get_next_update_partition(nullptr);
  int total = req->content_len;
  if (!part || total < 100000 || (uint32_t)total > part->size)
    return sendJson(req, 400, "{\"ok\":0,\"err\":\"size\",\"msg\":\"Datei passt nicht\"}");
  esp_ota_handle_t oh;
  if (esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &oh) != ESP_OK)
    return sendJson(req, 500, "{\"ok\":0,\"err\":\"ota\",\"msg\":\"Update-Speicher Fehler\"}");
  EspPlatform::Verifier v;
  uint8_t* buf = (uint8_t*)malloc(4096);
  int got = 0;
  bool good = buf != nullptr;
  while (good && got < total) {
    int r = httpd_req_recv(req, (char*)buf, total - got < 4096 ? total - got : 4096);
    if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
    if (r <= 0) { good = false; break; }
    v.feed(buf, r);
    if (esp_ota_write(oh, buf, r) != ESP_OK) good = false;
    got += r;
  }
  free(buf);
  char shaHex[65];
  v.finish(shaHex);
  const char* fail = nullptr;
  if (!good) fail = "Übertragung abgebrochen";
  else if (strcasecmp(shaHex, hSha)) fail = "Prüfsumme falsch";
  else if (v.node != TG_NODE) fail = v.node ? "Datei ist für den anderen ESP32" : "Keine Garage-Tobi-Firmware";
  if (fail) {
    esp_ota_abort(oh);
    return sendJson(req, 400, std::string("{\"ok\":0,\"err\":\"file\",\"msg\":\"") + fail + "\"}");
  }
  if (esp_ota_end(oh) != ESP_OK || esp_ota_set_boot_partition(part) != ESP_OK)
    return sendJson(req, 400, "{\"ok\":0,\"err\":\"file\",\"msg\":\"Firmware ungültig\"}");
  plat.reboot(1500);
  return sendJson(req, 200, "{\"ok\":1}");
}

static void startHttp() {
  httpd_config_t c = HTTPD_DEFAULT_CONFIG();
  c.stack_size = 12288;
  c.max_uri_handlers = 6;
  c.max_open_sockets = 9;
  c.lru_purge_enable = true;
  c.max_req_hdr_len = 4096;
  c.recv_wait_timeout = 10;
  c.send_wait_timeout = 10;
  c.uri_match_fn = httpd_uri_match_wildcard;
  if (httpd_start(&g_httpd, &c) != ESP_OK) { g_httpd = nullptr; return; }
  httpd_uri_t up = {};
  up.uri = "/api/adm/ota-up";
  up.method = HTTP_POST;
  up.handler = uploadHandler;
  httpd_register_uri_handler(g_httpd, &up);
  httpd_uri_t g = {};
  g.uri = "/*";
  g.method = HTTP_GET;
  g.handler = getHandler;
  httpd_register_uri_handler(g_httpd, &g);
  httpd_uri_t p = {};
  p.uri = "/*";
  p.method = HTTP_POST;
  p.handler = postHandler;
  httpd_register_uri_handler(g_httpd, &p);
}

// ======================================================================= WLAN-Ereignisse
static void onWifiEvent(arduino_event_id_t ev, arduino_event_info_t info) {
  switch (ev) {
    case ARDUINO_EVENT_WIFI_STA_GOT_IP: plat.onGotIp(); break;
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED: plat.onDisconnected(info.wifi_sta_disconnected.reason); break;
    case ARDUINO_EVENT_WIFI_AP_STACONNECTED:
      memcpy(g_newSta, info.wifi_ap_staconnected.mac, 6);
      g_newStaPending = true;
      break;
    default: break;
  }
}

static void startWifi() {
  const TgSettings& s = core->settings();
  char host[24];
  snprintf(host, sizeof host, "garage-nr%d", TG_NODE);
  WiFi.persistent(false);
  WiFi.setHostname(host);
  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(false);
  esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N | WIFI_PROTOCOL_LR);
  WiFi.onEvent(onWifiEvent);
  plat.apPass = s.apPass;
  apConfig();
  WiFi.softAP(TG_AP_SSID, s.apPass, plat.homeCh, 0, 8);
  WiFi.setTxPower(WIFI_POWER_19_5dBm);  // volle Sendeleistung
  plat.staSsid = s.staSsid;
  plat.staPass = s.staPass;
  plat.staWant = s.staSsid[0] != 0;
  plat.staNextAt = millis() + 300;
  esp_now_init();
  esp_now_register_recv_cb(onLinkRecv);
  esp_wifi_set_promiscuous_rx_cb(onSniff);
  wifi_promiscuous_filter_t f = {};
  f.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA;
  esp_wifi_set_promiscuous_filter(&f);
  plat.wifiStarted = true;
  esp_wifi_set_promiscuous(g_watchN > 0 || g_shN > 0);
  MDNS.begin(host);
  MDNS.addService("http", "tcp", 80);
}

// ======================================================================= LED & BOOT-Taste
static uint32_t g_btnDown = 0;
static void buttonAndLed() {
  uint32_t t = millis();
  bool pressed = digitalRead(PIN_BOOT) == LOW;
  uint32_t held = 0;
  if (pressed && !g_btnDown) g_btnDown = t ? t : 1;
  if (pressed) held = t - g_btnDown;
  if (!pressed && g_btnDown) {
    uint32_t h = t - g_btnDown;
    g_btnDown = 0;
    if (h > 50) {
      lock();
      core->onButton(h, true);
      unlock();
    }
  }
  bool on;
  if (pressed && held >= 10000) on = (t / 60) % 2;
  else if (pressed && held >= 3000) on = true;
  else if (plat.ledFlashUntil && (int32_t)(plat.ledFlashUntil - t) > 0) on = true;
  else {
    switch (core->ledPattern()) {
      case 1: on = (t / 150) % 2; break;                      // Wartung: schnell
      case 2: on = (t % 1000) < 120 || ((t % 1000) > 240 && (t % 1000) < 360); break;  // Kopplung
      case 3: on = (t / 1000) % 2; break;                     // Einrichtung: langsam
      default: on = (t % 3000) < 40;                          // Lebenszeichen
    }
  }
  digitalWrite(PIN_LED, on ? HIGH : LOW);
}

// ======================================================================= Arduino
void setup() {
  // Relais zuerst sicher auf "aus" (HIGH) – erst Pegel setzen, dann Ausgang einschalten
  for (int g = 0; g < TG_GATES; g++) {
    if (TG_GATE_DEF[g].node != TG_NODE) continue;
    gpio_num_t p = (gpio_num_t)TG_GATE_DEF[g].pin;
    gpio_reset_pin(p);            // GPIO-Funktion, Eingang mit Pull-up (Relais bleibt aus)
    gpio_set_level(p, 1);         // Ausgangspegel "aus" vorbelegen …
    gpio_set_direction(p, GPIO_MODE_OUTPUT);  // … und erst dann den Ausgang einschalten
    gpio_set_level(p, 1);
  }
  pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_BOOT, INPUT_PULLUP);
  Serial.begin(115200);
  Serial.printf("\n%s\n", TG_FW_ID);
  setenv("TZ", TG_TZ, 1);
  tzset();
  g_lock = xSemaphoreCreateRecursiveMutex();
  g_linkQ = xQueueCreate(24, sizeof(LinkMsg));
  plat.begin();
  core = new TgCore(&plat, TG_NODE);
  lock();
  core->begin();
  unlock();
  startWifi();
  startHttp();
  esp_task_wdt_config_t wc = {};
  wc.timeout_ms = 20000;
  wc.idle_core_mask = 1;
  wc.trigger_panic = true;
  esp_task_wdt_reconfigure(&wc);
  esp_task_wdt_add(nullptr);
  Serial.printf("Bereit: Nr. %d, Heap %u\n", TG_NODE, (unsigned)esp_get_free_heap_size());
}

static bool g_marked = false;
static uint32_t g_lastSniff = 0;

void loop() {
  esp_task_wdt_reset();
  LinkMsg m;
  for (int i = 0; i < 16 && xQueueReceive(g_linkQ, &m, 0) == pdTRUE; i++) {
    lock();
    core->onLinkFrame(m.mac, m.data, m.len, m.rssi);
    bool on = core->linkOnline();
    unlock();
    if (on) plat.onLinkRx();
    if (m.len > 4 && (m.data[3] & 0x80)) plat.onPairRx();
  }
  uint32_t t = millis();
  if (t - g_lastSniff >= 100) {
    g_lastSniff = t;
    for (int i = 0; i < g_watchN; i++) {
      if (!g_watch[i].fresh) continue;
      g_watch[i].fresh = 0;
      uint8_t mac[6];
      memcpy(mac, g_watch[i].mac, 6);
      lock();
      core->onPresence(mac, g_watch[i].rssi);
      unlock();
    }
  }
  lock();
  core->tick();
  unlock();
  plat.wifiLoop();
  steerLoop();
  // Vorgemerktes Update nach dem Neustart: sobald Internet da ist, laden (Broker wartet so lange)
  if (plat.bootOta) {
    TgWifiStatus ws;
    plat.wifiStatus(ws);
    if (ws.staConnected && t > 4000) {
      Serial.println("Update: Download nach Neustart");
      lock();
      plat.otaStart();
      unlock();
      plat.bootOta = false;
    } else if (t > 90000) {
      plat.bootOta = false;
      g_mqPause = false;
    }
  }
  mqLoop();
  plat.hopLoop();
  plat.rateLoop();
  buttonAndLed();
  // Selbsttest bestanden -> neue Firmware endgültig behalten
  if (!g_marked && t > 60000 && g_httpd) {
    g_marked = true;
    esp_ota_img_states_t st;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY)
      esp_ota_mark_app_valid_cancel_rollback();
  }
  if (!g_httpd && t > 90000) esp_restart();  // ohne Webserver lieber zurück zur alten Firmware
  if (plat.doErase) {
    plat.doErase = false;
    lock();
    plat.reallyErase();
    unlock();
  }
  if (plat.rebootAt && (int32_t)(plat.ms() - plat.rebootAt) >= 0) {
    Serial.println("Neustart");
    delay(100);
    esp_restart();
  }
  delay(4);
}

// Garage Tobi – PC-Simulation: zwei Knoten (Nr. 1 und Nr. 2) mit echtem Kern,
// simulierter Funkstrecke, Relais, Sensoren, WLAN und Update. HTTP auf Port 8081/8082.
#include "../firmware/TobiGarage/tg_core.h"
#include "../firmware/TobiGarage/tg_crypto.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <deque>
#include <map>
#include <string>
#include <vector>
#include <cstring>
#include <cstdio>
#include <cstdlib>

namespace tgc {
void random(uint8_t* o, size_t n) {
  while (n) {
    ssize_t r = getrandom(o, n, 0);
    if (r > 0) { o += r; n -= r; }
  }
}
}  // namespace tgc

static uint32_t msNow() {
  timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint32_t)(ts.tv_sec * 1000ull + ts.tv_nsec / 1000000);
}

struct Frame {
  int from;
  bool bcast;
  uint8_t to[6];
  std::vector<uint8_t> data;
};
static std::deque<Frame> g_air;
static bool g_linkUp = true;
static std::string g_dir = "/tmp/tgsim";
static std::string g_www = ".";

struct Pulse {
  int node, pin, ms;
  uint32_t at;
};
static std::vector<Pulse> g_pulses;

class HostPlatform : public TgPlatform {
 public:
  int node;
  uint8_t mac[6];
  int64_t timeOffset = 0;  // Unix = real + offset
  uint8_t timeRank = 0;
  std::map<int, int> sensor;  // pin -> raw
  std::string staSsid, apPass = TG_AP_DEFAULT_PASS;
  bool staConn = false;
  int testState = 0;
  uint32_t testUntil = 0;
  std::string testSsid, testPass;
  bool scanBusy = false;
  uint32_t scanUntil = 0;
  TgOta ota;
  uint32_t otaT = 0;
  bool wantReboot = false;
  uint32_t rebootAt = 0;
  bool wantErase = false;
  std::vector<std::vector<uint8_t>> watch;

  explicit HostPlatform(int n) : node(n) {
    uint8_t m[6] = {0x02, 0x7b, 0x6f, 0x62, 0x69, (uint8_t)n};
    memcpy(mac, m, 6);
  }
  std::string path(const char* k) { return g_dir + "/node" + std::to_string(node) + "/" + k + ".bin"; }
  uint32_t ms() override { return msNow(); }
  uint32_t unixTime(uint8_t* rank) override {
    if (rank) *rank = timeRank;
    return timeRank ? (uint32_t)(time(nullptr) + timeOffset) : (uint32_t)(msNow() / 1000);
  }
  void setUnixTime(uint32_t t, uint8_t rank) override {
    timeOffset = (int64_t)t - time(nullptr);
    timeRank = rank;
  }
  void localTime(uint32_t t, int* wd, int* mn) override {
    time_t tt = t;
    struct tm lt;
    localtime_r(&tt, &lt);
    *wd = (lt.tm_wday + 6) % 7;
    *mn = lt.tm_hour * 60 + lt.tm_min;
  }
  bool load(const char* k, void* buf, size_t len) override {
    FILE* f = fopen(path(k).c_str(), "rb");
    if (!f) return false;
    size_t n = fread(buf, 1, len, f);
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fclose(f);
    return n == len && (size_t)sz == len;
  }
  bool save(const char* k, const void* buf, size_t len) override {
    std::string p = path(k), tmp = p + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    fwrite(buf, 1, len, f);
    fclose(f);
    return rename(tmp.c_str(), p.c_str()) == 0;
  }
  void eraseAll() override {
    for (const char* k : {"set", "dev", "code", "link", "log", "tomb"}) unlink(path(k).c_str());
    wantErase = true;
  }
  void relayPulse(int pin, uint16_t ms) override {
    printf("[Nr.%d] RELAIS GPIO%d %u ms\n", node, pin, ms);
    fflush(stdout);
    g_pulses.push_back({node, pin, ms, msNow()});
  }
  void sensorSetup(int pin) override {
    if (!sensor.count(pin)) sensor[pin] = 0;
  }
  int sensorRaw(int pin) override { return sensor.count(pin) ? sensor[pin] : -1; }
  void linkSend(const uint8_t* m, const uint8_t* d, size_t n) override {
    Frame f;
    f.from = node;
    f.bcast = m == nullptr;
    if (m) memcpy(f.to, m, 6);
    f.data.assign(d, d + n);
    g_air.push_back(f);
  }
  void logAppend(const TgLogRec& r) override {
    FILE* f = fopen(path("log").c_str(), "ab");
    if (f) { fwrite(&r, sizeof r, 1, f); fclose(f); }
  }
  int logLoad(TgLogRec* out, int max) override {
    FILE* f = fopen(path("log").c_str(), "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f) / sizeof(TgLogRec);
    long start = n > max ? n - max : 0;
    fseek(f, start * sizeof(TgLogRec), SEEK_SET);
    int got = fread(out, sizeof(TgLogRec), n - start, f);
    fclose(f);
    return got;
  }
  void logClear() override { unlink(path("log").c_str()); }
  void reboot(uint32_t d) override {
    wantReboot = true;
    rebootAt = msNow() + d;
  }
  void applyAp(const char* p) override {
    apPass = p;
    printf("[Nr.%d] Zugangspunkt neu: Passwort geändert\n", node);
  }
  void applySta(const char* s, const char* p) override {
    staSsid = s;
    staConn = s[0] != 0;
    printf("[Nr.%d] Heimnetz: '%s'\n", node, s);
    (void)p;
  }
  void wifiStatus(TgWifiStatus& s) override {
    s.staConfigured = !staSsid.empty();
    s.staConnected = staConn;
    snprintf(s.ssid, sizeof s.ssid, "%s", staSsid.c_str());
    if (staConn) {
      snprintf(s.ip, sizeof s.ip, "192.168.1.%d", 50 + node);
      snprintf(s.gw, sizeof s.gw, "192.168.1.1");
      s.rssi = -58 - node * 3;
      s.channel = 6;
      s.ntpOk = timeRank == 2;
    }
    s.apClients = 0;
    snprintf(s.host, sizeof s.host, "garage-nr%d.local", node);
  }
  void wifiScanStart() override {
    scanBusy = true;
    scanUntil = msNow() + 1500;
  }
  int wifiScanResults(TgScan* r, int max, bool* busy) override {
    if (scanBusy && (int32_t)(msNow() - scanUntil) > 0) scanBusy = false;
    *busy = scanBusy;
    if (scanBusy) return 0;
    const char* names[] = {"FRITZ!Box Tobias", "Gast-WLAN", "Offen", "NETGEAR69"};
    int rs[] = {-52, -61, -70, -83};
    int n = 0;
    for (int i = 0; i < 4 && n < max; i++, n++) {
      snprintf(r[n].ssid, sizeof r[n].ssid, "%s", names[i]);
      r[n].rssi = rs[i];
      r[n].ch = 6;
      r[n].secure = i != 2;
    }
    return n;
  }
  void wifiTestStart(const char* s, const char* p) override {
    testSsid = s;
    testPass = p;
    testState = 1;
    testUntil = msNow() + 2500;
  }
  int wifiTestState(char* msg, size_t n) override {
    if (testState == 1 && (int32_t)(msNow() - testUntil) > 0) {
      bool ok = testPass == "richtig123" || (testSsid == "Offen" && testPass.empty());
      testState = ok ? 2 : 3;
      if (ok) { staSsid = testSsid; staConn = true; }
      snprintf(msg, n, ok ? "Verbunden mit %s" : "Passwort falsch oder Netz nicht erreichbar", testSsid.c_str());
      return testState;
    }
    if (testState >= 2) {
      int s = testState;
      testState = 0;
      return s;
    }
    return testState;
  }
  void otaCheck() override {
    ota.st = 1;
    otaT = msNow() + 800;
  }
  void otaStart() override {
    ota.st = 2;
    ota.pct = 0;
    otaT = msNow();
  }
  void otaStatus(TgOta& s) override {
    uint32_t n = msNow();
    if (ota.st == 1 && (int32_t)(n - otaT) > 0) {
      ota.st = 0;
      ota.manOk = true;
      snprintf(ota.manVer, sizeof ota.manVer, "13.0.1");
      snprintf(ota.manDate, sizeof ota.manDate, "2026-12-20");
      snprintf(ota.manNotes, sizeof ota.manNotes, "Testversion aus der Simulation");
      snprintf(ota.msg, sizeof ota.msg, "Update 13.0.1 verfügbar");
    }
    if (ota.st == 2) {
      uint32_t p = (n - otaT) / 60;
      ota.pct = p > 100 ? 100 : p;
      if (p >= 100) { ota.st = 3; snprintf(ota.msg, sizeof ota.msg, "Installiert – Neustart"); }
    }
    s = ota;
  }
  void setWatchList(const uint8_t (*m)[6], int n) override {
    watch.clear();
    for (int i = 0; i < n; i++) watch.push_back(std::vector<uint8_t>(m[i], m[i] + 6));
  }
  void myMac(uint8_t m[6]) override { memcpy(m, mac, 6); }
  uint32_t freeHeap() override { return 180000; }
  int linkChannel() override { return 6; }
};

struct Node {
  HostPlatform* p;
  TgCore* c;
  int listenFd;
};
static Node g_n[3];

static void startNode(int n) {
  if (!g_n[n].p) g_n[n].p = new HostPlatform(n);
  delete g_n[n].c;
  g_n[n].c = new TgCore(g_n[n].p, n);
  g_n[n].c->begin();
  g_n[n].p->wantReboot = false;
  g_n[n].p->wantErase = false;
}

static std::string readFile(const std::string& p, bool* ok) {
  FILE* f = fopen(p.c_str(), "rb");
  *ok = f != nullptr;
  if (!f) return "";
  std::string s;
  char buf[8192];
  size_t r;
  while ((r = fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, r);
  fclose(f);
  return s;
}

static std::string qparam(const std::string& q, const char* k) {
  std::string key = std::string(k) + "=";
  size_t p = q.find(key);
  if (p == std::string::npos) return "";
  size_t e = q.find('&', p);
  return q.substr(p + key.size(), e == std::string::npos ? std::string::npos : e - p - key.size());
}

static void sendAll(int fd, const std::string& s) {
  size_t off = 0;
  while (off < s.size()) {
    ssize_t w = write(fd, s.data() + off, s.size() - off);
    if (w <= 0) break;
    off += w;
  }
}

static void respond(int fd, int status, const char* ctype, const std::string& body) {
  char h[256];
  snprintf(h, sizeof h,
           "HTTP/1.1 %d X\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
           status, ctype, body.size());
  sendAll(fd, std::string(h) + body);
}

static void handleClient(int node, int fd, uint32_t peerIp) {
  std::string req;
  char buf[4096];
  size_t hdrEnd = std::string::npos;
  uint32_t t0 = msNow();
  while (hdrEnd == std::string::npos && msNow() - t0 < 3000) {
    ssize_t r = read(fd, buf, sizeof buf);
    if (r <= 0) { if (r < 0) usleep(1000); else break; continue; }
    req.append(buf, r);
    hdrEnd = req.find("\r\n\r\n");
  }
  if (hdrEnd == std::string::npos) return;
  std::string head = req.substr(0, hdrEnd);
  std::string body = req.substr(hdrEnd + 4);
  auto hdr = [&](const char* name) -> std::string {
    std::string lname = name;
    for (auto& ch : lname) ch = tolower(ch);
    size_t pos = 0;
    while ((pos = head.find("\r\n", pos)) != std::string::npos) {
      pos += 2;
      size_t c = head.find(':', pos), e = head.find("\r\n", pos);
      if (c == std::string::npos) break;
      std::string k = head.substr(pos, c - pos);
      for (auto& ch : k) ch = tolower(ch);
      if (k == lname) {
        std::string v = head.substr(c + 1, (e == std::string::npos ? head.size() : e) - c - 1);
        while (!v.empty() && v[0] == ' ') v.erase(0, 1);
        return v;
      }
    }
    return "";
  };
  size_t clen = atoi(hdr("content-length").c_str());
  while (body.size() < clen && msNow() - t0 < 5000) {
    ssize_t r = read(fd, buf, sizeof buf);
    if (r <= 0) { usleep(1000); continue; }
    body.append(buf, r);
  }
  size_t sp1 = head.find(' '), sp2 = head.find(' ', sp1 + 1);
  std::string method = head.substr(0, sp1), uri = head.substr(sp1 + 1, sp2 - sp1 - 1);
  std::string path = uri, query;
  size_t qm = uri.find('?');
  if (qm != std::string::npos) { path = uri.substr(0, qm); query = uri.substr(qm + 1); }
  Node& N = g_n[node];
  if (path.rfind("/api/", 0) == 0) {
    TgReq q;
    q.method = method.c_str();
    q.path = path.c_str();
    q.body = body.c_str();
    q.bodyLen = body.size();
    std::string hId = hdr("x-tg-id"), hCtr = hdr("x-tg-ctr"), hMac = hdr("x-tg-mac"), hBoot = hdr("x-tg-boot");
    q.hId = hId.empty() ? nullptr : hId.c_str();
    q.hCtr = hCtr.empty() ? nullptr : hCtr.c_str();
    q.hMac = hMac.empty() ? nullptr : hMac.c_str();
    q.hBoot = hBoot.empty() ? nullptr : hBoot.c_str();
    q.ip = peerIp;
    std::string sm = hdr("x-sim-mac");
    if (sm.size() == 17) {
      unsigned m[6];
      if (sscanf(sm.c_str(), "%x:%x:%x:%x:%x:%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6) {
        for (int i = 0; i < 6; i++) q.mac[i] = m[i];
        q.hasMac = true;
        q.viaAp = hdr("x-sim-ap") == "1";
      }
    }
    TgRes r;
    N.c->handle(q, r);
    respond(fd, r.status, "application/json", r.body);
    return;
  }
  if (path.rfind("/dbg/", 0) == 0) {
    std::string out = "{\"ok\":1}";
    int tn = atoi(qparam(query, "node").c_str());
    Node& T = g_n[tn == 1 || tn == 2 ? tn : node];
    if (path == "/dbg/pulses") {
      out = "[";
      for (size_t i = 0; i < g_pulses.size(); i++)
        out += (i ? "," : "") + std::string("{\"node\":") + std::to_string(g_pulses[i].node) + ",\"pin\":" +
               std::to_string(g_pulses[i].pin) + ",\"ms\":" + std::to_string(g_pulses[i].ms) + "}";
      out += "]";
    } else if (path == "/dbg/link") {
      g_linkUp = qparam(query, "on") != "0";
    } else if (path == "/dbg/sensor") {
      T.p->sensor[atoi(qparam(query, "pin").c_str())] = atoi(qparam(query, "v").c_str());
    } else if (path == "/dbg/presence") {
      unsigned m[6];
      std::string ms = qparam(query, "mac");
      for (auto& ch : ms) if (ch == '-') ch = ':';
      if (sscanf(ms.c_str(), "%x:%x:%x:%x:%x:%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6) {
        uint8_t mm[6];
        for (int i = 0; i < 6; i++) mm[i] = m[i];
        T.c->onPresence(mm, (int8_t)atoi(qparam(query, "rssi").c_str()));
      }
    } else if (path == "/dbg/button") {
      T.c->onButton(atoi(qparam(query, "ms").c_str()), true);
    } else if (path == "/dbg/time") {
      T.p->setUnixTime(strtoul(qparam(query, "t").c_str(), nullptr, 10), atoi(qparam(query, "rank").c_str()));
    } else if (path == "/dbg/reboot") {
      startNode(tn);
    }
    respond(fd, 200, "application/json", out);
    return;
  }
  if (path == "/") path = "/index.html";
  if (path.find("..") != std::string::npos) { respond(fd, 404, "text/plain", "nein"); return; }
  bool ok;
  std::string f = readFile(g_www + path, &ok);
  if (!ok) { respond(fd, 404, "text/plain", "Nicht gefunden"); return; }
  const char* ct = "text/html; charset=utf-8";
  if (path.size() > 4 && path.substr(path.size() - 4) == ".png") ct = "image/png";
  if (path.size() > 4 && path.substr(path.size() - 4) == ".svg") ct = "image/svg+xml";
  if (path.find(".webmanifest") != std::string::npos) ct = "application/manifest+json";
  if (path.size() > 3 && path.substr(path.size() - 3) == ".js") ct = "text/javascript";
  respond(fd, 200, ct, f);
}

static int listenOn(int port) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(fd, (sockaddr*)&a, sizeof a) < 0) { perror("bind"); exit(1); }
  listen(fd, 32);
  return fd;
}

int main(int argc, char** argv) {
  setenv("TZ", TG_TZ, 1);
  tzset();
  setvbuf(stdout, nullptr, _IOLBF, 0);
  int base = 8081;
  bool fresh = false;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--www") && i + 1 < argc) g_www = argv[++i];
    else if (!strcmp(argv[i], "--dir") && i + 1 < argc) g_dir = argv[++i];
    else if (!strcmp(argv[i], "--port") && i + 1 < argc) base = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--fresh")) fresh = true;
  }
  if (fresh) system((std::string("rm -rf ") + g_dir).c_str());
  mkdir(g_dir.c_str(), 0755);
  for (int n = 1; n <= 2; n++) {
    mkdir((g_dir + "/node" + std::to_string(n)).c_str(), 0755);
    g_n[n].p = new HostPlatform(n);
    if (n == 1) g_n[n].p->timeRank = 2;  // Nr. 1 hat Internetzeit
    startNode(n);
    g_n[n].listenFd = listenOn(base + n - 1);
  }
  printf("Simulation läuft: Nr. 1 http://localhost:%d  Nr. 2 http://localhost:%d\n", base, base + 1);
  for (;;) {
    pollfd pf[2] = {{g_n[1].listenFd, POLLIN, 0}, {g_n[2].listenFd, POLLIN, 0}};
    poll(pf, 2, 5);
    for (int i = 0; i < 2; i++) {
      if (!(pf[i].revents & POLLIN)) continue;
      sockaddr_in ca{};
      socklen_t cl = sizeof ca;
      int fd = accept(pf[i].fd, (sockaddr*)&ca, &cl);
      if (fd < 0) continue;
      handleClient(i + 1, fd, ntohl(ca.sin_addr.s_addr));
      close(fd);
    }
    // Funkstrecke
    while (!g_air.empty()) {
      Frame f = g_air.front();
      g_air.pop_front();
      if (!g_linkUp) continue;
      for (int n = 1; n <= 2; n++) {
        if (n == f.from) continue;
        if (!f.bcast && memcmp(f.to, g_n[n].p->mac, 6)) continue;
        g_n[n].c->onLinkFrame(g_n[f.from].p->mac, f.data.data(), f.data.size(), -61);
      }
    }
    for (int n = 1; n <= 2; n++) {
      g_n[n].c->tick();
      HostPlatform* p = g_n[n].p;
      if ((p->wantReboot && (int32_t)(msNow() - p->rebootAt) > 0) || p->wantErase) {
        printf("[Nr.%d] Neustart\n", n);
        startNode(n);
      }
    }
  }
}

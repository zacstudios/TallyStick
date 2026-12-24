#include "gostream.h"
#include <ArduinoJson.h>
#include <fcntl.h>
#include <lwip/sockets.h>

static uint16_t crc16(const uint8_t* d, size_t n) {
  uint16_t c = 0xFFFF;
  while (n--) {
    c ^= *d++;
    for (int b = 0; b < 8; b++) c = (c & 1) ? (c >> 1) ^ 0xA001 : c >> 1;
  }
  return c;
}

// Values arrive as numbers, booleans or numeric strings.
static bool toInt(JsonVariantConst v, int& out) {
  if (v.is<bool>()) { out = v.as<bool>(); return true; }
  if (v.is<int>()) { out = v.as<int>(); return true; }
  if (v.is<const char*>()) {
    const char* s = v.as<const char*>();
    char* e;
    long n = strtol(s, &e, 10);
    if (e == s) return false;
    out = n;
    return true;
  }
  return false;
}

bool GoStream::connect(IPAddress ip, int timeout) {
  WiFiClient c;
  stop();
  return c.connect(ip, PORT, timeout) && adopt(c);
}

bool GoStream::adopt(WiFiClient c) {
  stop();
  c_ = c;
  c_.setNoDelay(true);
  up_ = true;
  since_ = lastRx_ = millis();
  lastFast_ = lastSlow_ = 0;
  get("version");
  get("inputList");
  get("keyCount");
  get("dskCount");
  get("multiSourceWindowCount");
  return true;
}

void GoStream::stop() {
  c_.stop();
  up_ = false;
  pgm_ = pvw_ = -1;
  nUsk_ = nDsk_ = 1;
  nWin_ = 0;
  trans_ = legacy_ = known_ = false;
  ver_ = "";
  len_ = 0;
  slow_ = 0;
  for (auto& k : usk_) k = Key();
  for (auto& k : dsk_) k = Key();
  for (int i = 0; i < WIN; i++) { win_[i] = -1; winOn_[i] = false; }
  ms_[0] = ms_[1] = -1;
}

void GoStream::get(const char* id, int index) {
  uint8_t b[128];
  char* j = (char*)b + 5;
  int n = index < 0
      ? snprintf(j, 110, "{\"id\":\"%s\",\"type\":\"get\"}", id)
      : snprintf(j, 110, "{\"id\":\"%s\",\"type\":\"get\",\"value\":[%d]}", id, index);
  b[0] = 0xEB; b[1] = 0xA6; b[2] = 0;
  b[3] = (n + 2) & 0xFF; b[4] = (n + 2) >> 8;
  uint16_t c = crc16(b, n + 5);
  b[n + 5] = c & 0xFF; b[n + 6] = c >> 8;
  c_.write(b, n + 7);
}

// Keyers and MultiSource change rarely and are usually pushed; refresh them one
// request at a time so the switcher is never flooded.
void GoStream::pollSlow() {
  static const char* fills[] = {"lumaFillSource", "chromaFillSource", "patternFillSource", "pipFillSource"};
  const int perUsk = 6, a = nUsk_ * perUsk, b = a + nDsk_ * 2, w = b + 2;
  const int end = w + nWin_ * 2;
  if (slow_ >= end) slow_ = 0;
  int s = slow_++;
  if (s < a) {
    int k = s / perUsk, f = s % perUsk;
    if (f == 0) get("keyOnAir", k);
    else if (f == 1) get("keyType", k);
    else get(fills[f - 2], k);
  } else if (s < b) {
    s -= a;
    get(s & 1 ? "dskFillSource" : "dskOnAir", s / 2);
  } else if (s < w) {
    if (legacy_) get(s == b ? "superSourceSource1" : "superSourceSource2");
    else get(s == b ? "multiSourceFillSource" : "multiSourceKeySource");
  } else {
    s -= w;
    get(s & 1 ? "multiSourceWindowSource" : "multiSourceWindowEnable", s / 2);
  }
}

void GoStream::loop() {
  if (!up_) return;
  uint32_t now = millis();
  if (!c_.connected()) {
    Serial.printf("[osee] lost: connection closed, quiet for %lu ms\n", now - lastRx_);
    stop();
    return;
  }

  if (now - lastFast_ >= (eco_ ? 700 : 400)) {
    lastFast_ = now;
    get("pgmIndex");
    get("pvwIndex");
    get(legacy_ ? "autoTransition" : "transitionStatus");
  }
  if (now - lastSlow_ >= (eco_ ? 250 : 80)) { lastSlow_ = now; pollSlow(); }

  while (c_.available()) {
    if (len_ == sizeof(rx_)) len_ = 0;
    int n = c_.read(rx_ + len_, sizeof(rx_) - len_);
    if (n <= 0) break;
    len_ += n;
    size_t p = 0;
    while (true) {
      while (p + 1 < len_ && !(rx_[p] == 0xEB && rx_[p + 1] == 0xA6)) p++;
      if (p + 5 > len_) break;
      size_t body = rx_[p + 3] | rx_[p + 4] << 8, total = body + 5;
      if (body < 2 || total > sizeof(rx_)) { p += 2; continue; }
      if (p + total > len_) break;
      uint16_t c = rx_[p + total - 2] | rx_[p + total - 1] << 8;
      if (c == crc16(rx_ + p, total - 2)) {
        lastRx_ = millis();
        handle(rx_ + p + 5, body - 2);
        p += total;
      } else p += 2;
    }
    if (p) { memmove(rx_, rx_ + p, len_ - p); len_ -= p; }
  }
  // Silence means the tally can't be trusted any more.
  if (millis() - lastRx_ > 2500) {
    Serial.println("[osee] lost: no reply for 2.5 s");
    stop();
  }
}

void GoStream::handle(const uint8_t* p, size_t n) {
  JsonDocument d;
  if (deserializeJson(d, p, n)) return;
  if (!strcmp(d["type"] | "", "err")) return;
  const char* id = d["id"] | "";
  JsonVariantConst v = d["value"];
  bool arr = v.is<JsonArrayConst>();
  JsonVariantConst v0 = arr ? v[0] : v;
  if (v0.isNull()) return;
  auto is = [&](const char* s) { return !strcmp(id, s); };
  int x = -1;

  if (is("version")) {
    ver_ = v0.as<String>();
    int ma = 0, mi = 0;
    if (sscanf(ver_.c_str(), "%d.%d", &ma, &mi) == 2) {
      // Not proof on its own: the Duet 8 ISO says 2.1.0 but speaks the new
      // protocol. An inputList reply settles it, so old versions stay
      // tentative until that has had time to arrive.
      if (!known_) {
        legacy_ = ma < 2 || (ma == 2 && mi < 3);
        known_ = !legacy_;
      }
    }
    return;
  }
  if (is("inputList")) { legacy_ = false; known_ = true; return; }

  // keyType is a name on current firmware
  if (is("keyType") && arr && v.size() > 1 && toInt(v[0], x) && x >= 0 && x < USK) {
    const char* t = v[1] | "";
    int k = -1;
    if (*t) k = !strncasecmp(t, "Lum", 3) ? 0 : !strncasecmp(t, "Chr", 3) ? 1 : !strncasecmp(t, "Pat", 3) ? 2 : !strncasecmp(t, "PIP", 3) ? 3 : -1;
    if (k < 0) toInt(v[1], k);
    if (k >= 0 && k < 4) usk_[x].type = k;
    return;
  }
  if (!toInt(v0, x)) return;

#ifdef TEST_GAPS
  if (is("pgmIndex")) {
    static uint32_t last = 0, worst = 0, from = 0, n = 0;
    uint32_t t = millis();
    if (last && t - last > worst) worst = t - last;
    last = t;
    n++;
    if (t - from > 2000) {
      Serial.printf("[gap] %lu worst %lu ms, %lu readings, heap %u largest %u, least ever %u\n", t, worst, n, heap_caps_get_free_size(MALLOC_CAP_8BIT), heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT));
      from = t;
      worst = n = 0;
    }
  }
#endif
  if (is("pgmIndex")) { pgm_ = x; return; }
  if (is("pvwIndex")) { pvw_ = x; return; }
  if (is("transitionStatus") || (is("autoTransition") && legacy_)) { trans_ = x == 1; return; }
  if (is("keyCount")) { nUsk_ = constrain(x, 0, USK); return; }
  if (is("dskCount")) { nDsk_ = constrain(x, 0, DSK); return; }
  if (is("multiSourceWindowCount")) { nWin_ = constrain(x, 0, WIN); return; }
  if (is("superSourceSource1") || is("multiSourceFillSource")) { ms_[0] = x; return; }
  if (is("superSourceSource2") || is("multiSourceKeySource")) { ms_[1] = x; return; }

  // The rest are [index, value]
  int val;
  if (!arr || v.size() < 2 || x < 0 || !toInt(v[1], val)) return;
  if (x < nUsk_) {
    if (is("keyOnAir")) usk_[x].on = val == 1;
    else if (is("lumaFillSource")) usk_[x].fill[0] = val;
    else if (is("chromaFillSource")) usk_[x].fill[1] = val;
    else if (is("patternFillSource")) usk_[x].fill[2] = val;
    else if (is("pipFillSource")) usk_[x].fill[3] = val;
  }
  if (x < nDsk_) {
    if (is("dskOnAir")) dsk_[x].on = val == 1;
    else if (is("dskFillSource")) dsk_[x].fill[0] = val;
  }
  if (x < nWin_) {
    if (is("multiSourceWindowSource")) win_[x] = val;
    else if (is("multiSourceWindowEnable")) winOn_[x] = val == 1;
  }
}

// Inputs are 1..4 (5..8 arrive as AUX 4001..4004 on the Duet 8 ISO).
// Firmware before 2.3 numbers them from 0.
bool GoStream::isCam(int src, int cam, bool zero) const {
  if (src < 0) return false;
  if (zero) return src == cam - 1;
  return src == cam || (cam > 4 && src == 4000 + cam - 4);
}

bool GoStream::contains(int src, int cam, bool zero) const {
  if (isCam(src, cam, zero)) return true;
  if (src != (legacy_ ? 5 : 5001)) return false;
  if (nWin_ > 0) {
    for (int i = 0; i < nWin_; i++) if (winOn_[i] && isCam(win_[i], cam, zero)) return true;
    return false;
  }
  return isCam(ms_[0], cam, zero) || isCam(ms_[1], cam, zero);
}

Tally GoStream::tallyFor(int cam, uint8_t numbering, bool useKeys) const {
  if (!up_ || !gotState()) return Tally::Unknown;
  // Don't guess the numbering until the switcher has had time to identify itself.
  if (numbering == NUM_AUTO && !known_ && millis() - since_ < 2000) return Tally::Unknown;
  bool zero = zeroBased(numbering);
  auto hit = [&](int s) { return useKeys ? contains(s, cam, zero) : isCam(s, cam, zero); };
  if (hit(pgm_)) return Tally::Live;
  if (trans_ && hit(pvw_)) return Tally::Live;  // both sources are on air mid-transition
  if (useKeys) {
    for (auto& k : usk_) if (k.on && isCam(k.fill[k.type], cam, zero)) return Tally::Live;
    for (auto& k : dsk_) if (k.on && isCam(k.fill[0], cam, zero)) return Tally::Live;
  }
  return hit(pvw_) ? Tally::Preview : Tally::Off;
}

bool GoStream::findOnSubnet(IPAddress& found, volatile bool& abort) {
  int refused = 0, noSock = 0, connErr = 0;
  IPAddress me = WiFi.localIP();
  const int N = 6;
  for (int base = 1; base < 255; base += N) {
    int fd[N];
    int mx = -1;
    fd_set w;
    FD_ZERO(&w);
    for (int i = 0; i < N; i++) {
      fd[i] = -1;
      int h = base + i;
      if (h > 254 || h == me[3]) continue;
      int s = lwip_socket(AF_INET, SOCK_STREAM, 0);
      if (s < 0) { noSock++; continue; }
      lwip_fcntl(s, F_SETFL, O_NONBLOCK);
      sockaddr_in a = {};
      a.sin_family = AF_INET;
      a.sin_port = htons(PORT);
      a.sin_addr.s_addr = (uint32_t)IPAddress(me[0], me[1], me[2], h);
      if (lwip_connect(s, (sockaddr*)&a, sizeof(a)) && errno != EINPROGRESS) { connErr++; lwip_close(s); continue; }
      fd[i] = s;
      FD_SET(s, &w);
      mx = max(mx, s);
    }
    int hit = -1;
    uint32_t t0 = millis();
    while (mx >= 0 && hit < 0 && !abort && millis() - t0 < 600) {
      fd_set r = w;
      timeval tv = {0, 50000};
      if (lwip_select(mx + 1, nullptr, &r, nullptr, &tv) <= 0) continue;
      for (int i = 0; i < N; i++) {
        if (fd[i] < 0 || !FD_ISSET(fd[i], &r)) continue;
        int err = 0;
        socklen_t l = sizeof(err);
        lwip_getsockopt(fd[i], SOL_SOCKET, SO_ERROR, &err, &l);
        if (!err) { hit = base + i; break; }
        FD_CLR(fd[i], &w);
        refused++;
      }
    }
    for (int s : fd) if (s >= 0) lwip_close(s);
    if (hit > 0) { found = IPAddress(me[0], me[1], me[2], hit); return true; }
    if (abort || WiFi.status() != WL_CONNECTED) return false;
  }
  Serial.printf("[osee] scan of %d.%d.%d.x: no switcher (%d hosts refused, %d no socket, %d connect errors)\n", me[0], me[1], me[2], refused, noSock, connErr);
  return false;
}

#include "peers.h"
#include <WiFi.h>
#include <fcntl.h>
#include <lwip/sockets.h>

namespace peers {
static Peer tab[MAX];
static int count = 0, fd = -1;

#pragma pack(push, 1)
struct Cmd { char magic[4]; uint16_t id; uint8_t what, val; };  // TSC1 asks, TSA1 confirms
struct Msg { Cmd c; char text[TEXT]; };                      // a MESSAGE carries text
#pragma pack(pop)
static_assert(sizeof(Msg) < sizeof(Info), "told apart by size, and must fit the receive buffer");
constexpr int OUT = MAX + 4;
struct Out { Msg m; uint32_t ip, at; uint8_t left; };
static Out out[OUT] = {};
static Msg in;
static bool inNew = false;
static uint16_t doneId = 0;
static uint32_t doneIp = 0;

static void put(const void* p, size_t n, uint32_t ip) {
  sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_port = htons(PORT);
  a.sin_addr.s_addr = ip;
  lwip_sendto(fd, p, n, 0, (sockaddr*)&a, sizeof(a));
}

static void open() {
  fd = lwip_socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return;
  int on = 1;
  lwip_setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));
  lwip_setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
  lwip_fcntl(fd, F_SETFL, O_NONBLOCK);
  sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_port = htons(PORT);
  if (lwip_bind(fd, (sockaddr*)&a, sizeof(a)) < 0) { lwip_close(fd); fd = -1; }
}

static bool text(char* s, size_t n) {  // printable and ended inside its field
  s[n - 1] = 0;
  for (; *s; s++) if (*s < 32 || *s > 126) return false;
  return true;
}

static void heard(Info& i, uint32_t ip) {
  if (!text(i.host, sizeof(i.host)) || !text(i.name, sizeof(i.name)) || !text(i.fw, sizeof(i.fw))) return;
  if (!i.host[0] || i.cam < 1 || i.cam > 8 || i.tally > 3 || i.link > 3) return;
  int at = -1, old = 0;
  for (int k = 0; k < count; k++) {
    if (!strcmp(tab[k].i.host, i.host)) at = k;
    if (millis() - tab[k].seen > millis() - tab[old].seen) old = k;
  }
  if (at < 0) {
    if (count < MAX) at = count++;
    else if (millis() - tab[old].seen > 60000) at = old;  // only replace one that has gone
    else return;
  }
  tab[at].i = i;
  tab[at].ip = ip;
  tab[at].seen = millis();
}

void loop(const Info& me) {
  static uint32_t last = 0;
  static Info sent = {};
  if (WiFi.status() != WL_CONNECTED) return;
  if (fd < 0) {
    static uint32_t tried = 0;
    if (tried && millis() - tried < 5000) return;
    tried = millis() | 1;
    open();
    if (fd < 0) return;
  }
  bool changed = me.cam != sent.cam || me.tally != sent.tally || me.link != sent.link || me.flags != sent.flags || me.can != sent.can || strcmp(me.name, sent.name);
  uint32_t since = millis() - last;
  if (!last || since > 1500 || (changed && since > 50)) {
    last = millis() | 1;
    sent = me;
    put(&me, sizeof(me), (uint32_t)WiFi.broadcastIP());
  }
  for (auto& o : out) {
    if (!o.left || (o.at && millis() - o.at < 150)) continue;
    o.at = millis() | 1;
    o.left--;
    put(&o.m, o.m.c.what == MESSAGE ? sizeof(Msg) : sizeof(Cmd), o.ip);
  }
  for (int k = 0; k < 8; k++) {
    Info i;
    sockaddr_in a = {};
    socklen_t l = sizeof(a);
    int n = lwip_recvfrom(fd, &i, sizeof(i), 0, (sockaddr*)&a, &l);
    if (n < 0) break;
    uint32_t from = a.sin_addr.s_addr;
    if (n == sizeof(Cmd) || n == sizeof(Msg)) {
      Msg m = {};
      memcpy(&m, &i, n);
      Cmd& c = m.c;
      if ((c.what == MESSAGE) != (n == sizeof(Msg)) && !memcmp(c.magic, "TSC1", 4)) continue;
      if (!text(m.text, sizeof(m.text))) continue;
      if (!memcmp(c.magic, "TSA1", 4)) {
        for (auto& o : out) if (o.left && o.ip == from && o.m.c.id == c.id) o.left = 0;
      } else if (!memcmp(c.magic, "TSC1", 4) && ((from ^ (uint32_t)WiFi.localIP()) & (uint32_t)WiFi.subnetMask()) == 0) {
        bool repeat = c.id == doneId && from == doneIp;
        if (!repeat && inNew) continue;  // still busy with one: it will be sent again
        if (!repeat) { in = m; inNew = true; doneId = c.id; doneIp = from; }
        memcpy(c.magic, "TSA1", 4);
        put(&c, sizeof(c), from);
      }
      continue;
    }
    if (n != sizeof(i) || memcmp(i.magic, "TSP1", 4) || !strncmp(i.host, me.host, sizeof(i.host))) continue;
    heard(i, from);
  }
}

const Peer* list(int& n) { n = count; return tab; }

bool send(const String& host, uint8_t what, uint8_t val, const char* txt) {
  int k = 0;
  while (k < count && host != tab[k].i.host) k++;
  if (k == count || millis() - tab[k].seen > 8000) return false;
  int slot = -1;
  for (int j = 0; j < OUT; j++) {
    if (out[j].left && out[j].ip == tab[k].ip && out[j].m.c.what == what) { slot = j; break; }  // newest wins
    if (!out[j].left && slot < 0) slot = j;
  }
  if (slot < 0) return false;
  static uint16_t id = esp_random();
  Out& o = out[slot];
  o.m = {};
  memcpy(o.m.c.magic, "TSC1", 4);
  o.m.c.id = ++id;
  o.m.c.what = what;
  o.m.c.val = val;
  if (txt) strlcpy(o.m.text, txt, TEXT);
  o.ip = tab[k].ip;
  o.at = 0;
  o.left = 12;
  return true;
}

bool asked(uint8_t& what, uint8_t& val, char* txt) {
  if (!inNew) return false;
  inNew = false;
  what = in.c.what;
  val = in.c.val;
  strlcpy(txt, in.text, TEXT);
  return true;
}
}  // namespace peers

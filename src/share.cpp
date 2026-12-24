#include "share.h"
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <mbedtls/ecdh.h>
#include <mbedtls/gcm.h>
#include <mbedtls/sha256.h>

namespace share {
enum : uint8_t { HELLO = 1, OFFER, REVEAL, CREDS, DONE };
constexpr int PUB = 65, NON = 16;
#pragma pack(push, 1)
struct Msg { uint8_t magic[3]; uint8_t type; uint8_t body[200]; };
#pragma pack(pop)
struct Rx { uint8_t mac[6]; int len; Msg m; };

static QueueHandle_t q;
static State st = State::Off;
static bool giver = false, active = false, locked = false, got = false;
static uint8_t peer[6], myPub[PUB], myNon[NON], thPub[PUB], thNon[NON], commit[32], key[32];
static int digits = -1, chan = 0;
static uint32_t started = 0, lastTx = 0, lockAt = 0;
static uint8_t myCam = 1;
static Wifi in;
static mbedtls_ecp_group grp;
static mbedtls_mpi priv;
static mbedtls_ecp_point pubPt;
static const uint8_t ALL[6] = {255, 255, 255, 255, 255, 255};

static int rng(void*, unsigned char* b, size_t n) { esp_fill_random(b, n); return 0; }
static void onRx(const uint8_t* mac, const uint8_t* d, int n) {
  if (n < 4 || n > (int)sizeof(Msg) || memcmp(d, "TS1", 3)) return;
  Rx r;
  memcpy(r.mac, mac, 6);
  r.len = n - 4;
  memcpy(&r.m, d, n);
  xQueueSend(q, &r, 0);
}
static void send(const uint8_t* mac, uint8_t type, const uint8_t* b, int n) {
  if (!esp_now_is_peer_exist(mac)) {
    esp_now_peer_info_t p = {};
    memcpy(p.peer_addr, mac, 6);
    p.ifidx = WIFI_IF_STA;
    esp_now_add_peer(&p);
  }
  Msg m;
  memcpy(m.magic, "TS1", 3);
  m.type = type;
  memcpy(m.body, b, n);
  esp_now_send(mac, (uint8_t*)&m, n + 4);
}
static void sha(uint8_t out[32], std::initializer_list<std::pair<const uint8_t*, size_t>> parts) {
  mbedtls_sha256_context c;
  mbedtls_sha256_init(&c);
  mbedtls_sha256_starts_ret(&c, 0);
  for (auto& p : parts) mbedtls_sha256_update_ret(&c, p.first, p.second);
  mbedtls_sha256_finish_ret(&c, out);
  mbedtls_sha256_free(&c);
}
static bool newKeys() {
  static bool init = false;
  if (!init) {
    mbedtls_ecp_group_init(&grp);
    mbedtls_mpi_init(&priv);
    mbedtls_ecp_point_init(&pubPt);
    mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_SECP256R1);
    init = true;
  }
  size_t n;
  esp_fill_random(myNon, NON);
  return !mbedtls_ecdh_gen_public(&grp, &priv, &pubPt, rng, nullptr) &&
         !mbedtls_ecp_point_write_binary(&grp, &pubPt, MBEDTLS_ECP_PF_UNCOMPRESSED, &n, myPub, PUB) && n == PUB;
}
// Both sides feed the giver's values first, so they get the same code and key.
static bool derive() {
  mbedtls_ecp_point p;
  mbedtls_mpi z;
  mbedtls_ecp_point_init(&p);
  mbedtls_mpi_init(&z);
  uint8_t s[32], h[32];
  bool ok = !mbedtls_ecp_point_read_binary(&grp, &p, thPub, PUB) && !mbedtls_ecp_check_pubkey(&grp, &p) &&
            !mbedtls_ecdh_compute_shared(&grp, &z, &p, &priv, rng, nullptr) && !mbedtls_mpi_write_binary(&z, s, 32);
  mbedtls_ecp_point_free(&p);
  mbedtls_mpi_free(&z);
  if (!ok) return false;
  const uint8_t *gp = giver ? myPub : thPub, *gn = giver ? myNon : thNon, *rp = giver ? thPub : myPub, *rn = giver ? thNon : myNon;
  sha(key, {{(const uint8_t*)"key", 3}, {s, 32}, {gp, PUB}, {rp, PUB}, {gn, NON}, {rn, NON}});
  sha(h, {{(const uint8_t*)"code", 4}, {gp, PUB}, {rp, PUB}, {gn, NON}, {rn, NON}});
  digits = ((h[0] << 16) | (h[1] << 8) | h[2]) % 10000;
  memset(s, 0, sizeof(s));
  return true;
}
static bool start(bool give) {
  if (!q) q = xQueueCreate(6, sizeof(Rx));
  xQueueReset(q);
  if (active) esp_now_deinit();
  active = esp_now_init() == ESP_OK && newKeys();
  if (!active) { st = State::Failed; return false; }
  esp_now_register_recv_cb(onRx);
  giver = give;
  locked = got = false;
  digits = -1;
  started = millis();
  st = State::Waiting;
  return true;
}
void offer(uint8_t cam) {
  myCam = cam;
  start(true);
}
void listen() {
  start(false);
  sha(commit, {{myPub, PUB}, {myNon, NON}});
}
void stop() {
  if (active) esp_now_deinit();
  active = locked = false;
  digits = -1;
  memset(key, 0, sizeof(key));
  st = State::Off;
}
void hop() {
  if (!active || giver || locked) return;
  chan = chan % 13 + 1;
  esp_wifi_set_channel(chan, WIFI_SECOND_CHAN_NONE);
  send(ALL, HELLO, commit, 32);
}
void approve() {
  if (!giver || st != State::Confirm) return;
  Wifi w = {};
  strlcpy(w.ssid, WiFi.SSID().c_str(), sizeof(w.ssid));
  strlcpy(w.pass, WiFi.psk().c_str(), sizeof(w.pass));
  w.cam = myCam;
  uint8_t b[12 + 16 + sizeof(Wifi)];
  esp_fill_random(b, 12);
  mbedtls_gcm_context g;
  mbedtls_gcm_init(&g);
  mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, key, 256);
  mbedtls_gcm_crypt_and_tag(&g, MBEDTLS_GCM_ENCRYPT, sizeof(w), b, 12, nullptr, 0, (uint8_t*)&w, b + 28, 16, b + 12);
  mbedtls_gcm_free(&g);
  memset(&w, 0, sizeof(w));
  for (int i = 0; i < 4; i++) { send(peer, CREDS, b, sizeof(b)); delay(15); }
}
bool received(Wifi& w) {
  if (!got) return false;
  w = in;
  memset(&in, 0, sizeof(in));
  got = false;
  return true;
}

void loop() {
  if (!active) {
    if ((st == State::Sent || st == State::Failed) && millis() - started > 200000) st = State::Off;
    return;
  }
  uint32_t now = millis();
  if (giver && now - started > 180000) { stop(); return; }
  if (!giver && locked && now - lockAt > 60000) listen();  // nobody approved: look again
  if (giver && locked && st == State::Waiting && now - lockAt > 3000) locked = false;
  Rx r;
  while (active && xQueueReceive(q, &r, 0)) {
    bool same = locked && !memcmp(r.mac, peer, 6);
    const uint8_t* b = r.m.body;
    if (giver && r.m.type == HELLO && r.len == 32 && !locked) {
      memcpy(peer, r.mac, 6);
      memcpy(commit, b, 32);
      if (!newKeys()) continue;
      locked = true;
      lockAt = now;
      uint8_t o[PUB + NON];
      memcpy(o, myPub, PUB);
      memcpy(o + PUB, myNon, NON);
      send(peer, OFFER, o, sizeof(o));
    } else if (!giver && r.m.type == OFFER && r.len == PUB + NON && !locked) {
      memcpy(peer, r.mac, 6);
      memcpy(thPub, b, PUB);
      memcpy(thNon, b + PUB, NON);
      uint8_t o[PUB + NON];
      memcpy(o, myPub, PUB);
      memcpy(o + PUB, myNon, NON);
      locked = true;
      lockAt = now;
      for (int i = 0; i < 3; i++) { send(peer, REVEAL, o, sizeof(o)); delay(10); }
      if (derive()) st = State::Confirm; else listen();
    } else if (giver && same && r.m.type == REVEAL && r.len == PUB + NON && st == State::Waiting) {
      uint8_t h[32];
      memcpy(thPub, b, PUB);
      memcpy(thNon, b + PUB, NON);
      sha(h, {{thPub, PUB}, {thNon, NON}});
      if (memcmp(h, commit, 32) || !derive()) { locked = false; continue; }  // changed its mind: not to be trusted
      st = State::Confirm;
      started = now - 120000;  // a minute left to approve
    } else if (!giver && same && r.m.type == CREDS && r.len == 28 + (int)sizeof(Wifi) && !got) {
      mbedtls_gcm_context g;
      mbedtls_gcm_init(&g);
      mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, key, 256);
      if (!mbedtls_gcm_auth_decrypt(&g, sizeof(Wifi), b, 12, nullptr, 0, b + 12, 16, b + 28, (uint8_t*)&in)) {
        in.ssid[32] = in.pass[64] = 0;
        got = true;
        for (int i = 0; i < 4; i++) { send(peer, DONE, key, 0); delay(15); }
      }
      mbedtls_gcm_free(&g);
    } else if (giver && same && r.m.type == DONE && st == State::Confirm) {
      stop();
      st = State::Sent;
      started = now;
    }
  }
}
State state() { return st; }
int code() { return st == State::Confirm ? digits : -1; }
}  // namespace share

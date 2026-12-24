#include "updater.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Update.h>
#include <WiFiClientSecure.h>
#include <mbedtls/sha256.h>
#include "roots.h"

// latest.json: {"version":"1.2.0","size":123,"sha256":"..."}
static const char* BASE = "https://github.com/zacstudios/TallyStick/releases/latest/download/";

namespace updater {
static Info st;
static SemaphoreHandle_t mtx;
static TaskHandle_t task;
static String cur, sha;
static size_t size_ = 0;
enum : uint32_t { CHECK = 1, INSTALL = 2 };

static void set(State s, const char* err = "") {
  xSemaphoreTake(mtx, portMAX_DELAY);
  st.state = s;
  strlcpy(st.error, err, sizeof(st.error));
  xSemaphoreGive(mtx);
}
Info info() {
  xSemaphoreTake(mtx, portMAX_DELAY);
  Info i = st;
  xSemaphoreGive(mtx);
  return i;
}
bool busy() {
  State s = info().state;
  return s == State::Checking || s == State::Installing || s == State::Ready;
}

static bool newer(const char* a, const char* b) {  // a > b
  int x[3] = {}, y[3] = {};
  if (sscanf(a, "%d.%d.%d", x, x + 1, x + 2) != 3) return false;
  sscanf(b, "%d.%d.%d", y, y + 1, y + 2);
  for (int i = 0; i < 3; i++) if (x[i] != y[i]) return x[i] > y[i];
  return false;
}

static int open(HTTPClient& h, WiFiClientSecure& c, const char* file) {
  c.setCACert(ROOTS);
  c.setHandshakeTimeout(60);  // slow at 80 MHz
  h.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  h.setUserAgent("TallyStick");
  h.setTimeout(10000);
  if (!h.begin(c, String(BASE) + file)) return -1;
  uint32_t t = millis();
  int code = h.GET();
  Serial.printf("[update] %s: %d after %lu ms\n", file, code, millis() - t);
  return code;
}

static void doCheck() {
  set(State::Checking);
  WiFiClientSecure c;
  HTTPClient h;
  int code = open(h, c, "latest.json");
  if (code != 200) {
    Serial.printf("[update] check failed: %d, free heap %u, largest %u\n", code, ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    set(State::Failed, code == 404 ? "No release found" : "Couldn't reach GitHub");
    return;
  }
  JsonDocument d;
  bool ok = !deserializeJson(d, h.getString());
  const char* v = d["version"] | "";
  sha = d["sha256"] | "";
  size_ = d["size"] | 0;
  if (!ok || !*v || sha.length() != 64 || !size_) { set(State::Failed, "The release is incomplete"); return; }
  xSemaphoreTake(mtx, portMAX_DELAY);
  strlcpy(st.latest, v, sizeof(st.latest));
  xSemaphoreGive(mtx);
  bool n = newer(v, cur.c_str());
  Serial.printf("[update] running %s, latest %s\n", cur.c_str(), v);
  set(n ? State::Available : State::Current);
}

static const char* download() {
  WiFiClientSecure c;
  HTTPClient h;
  if (open(h, c, "firmware.bin") != 200) return "Couldn't download the update";
  if (h.getSize() != (int)size_) return "The file has the wrong size";
  if (!Update.begin(size_)) return "Not enough room for the update";
  mbedtls_sha256_context sc;
  mbedtls_sha256_init(&sc);
  mbedtls_sha256_starts_ret(&sc, 0);
  static uint8_t buf[2048];
  size_t got = 0;
  uint32_t last = millis();
  WiFiClient* s = h.getStreamPtr();
  const char* err = nullptr;
  while (got < size_ && !err) {
    int n = s->read(buf, min(sizeof(buf), size_ - got));
    if (n > 0) {
      last = millis();
      mbedtls_sha256_update_ret(&sc, buf, n);
      if (Update.write(buf, n) != (size_t)n) err = "Couldn't save the update";
      got += n;
      xSemaphoreTake(mtx, portMAX_DELAY);
      st.percent = got * 100 / size_;
      xSemaphoreGive(mtx);
    } else if (millis() - last > 15000) err = "The download stopped";
    vTaskDelay(2);  // leave time for tally
  }
  uint8_t dig[32];
  mbedtls_sha256_finish_ret(&sc, dig);
  mbedtls_sha256_free(&sc);
  char hex[65];
  for (int i = 0; i < 32; i++) sprintf(hex + i * 2, "%02x", dig[i]);
  if (!err && !sha.equalsIgnoreCase(hex)) err = "The file is damaged";
  if (err) { Update.abort(); return err; }
  return Update.end() ? nullptr : "Not a valid firmware file";
}

static void run(void*) {
  uint32_t what;
  for (;;) {
    xTaskNotifyWait(0, UINT32_MAX, &what, portMAX_DELAY);
    if (what & CHECK) doCheck();
    if (what & INSTALL) {
      const char* e = download();
      Serial.printf("[update] %s\n", e ? e : "installed");
      set(e ? State::Failed : State::Ready, e ? e : "");
    }
  }
}

void begin(const char* v) {
  cur = v;
  mtx = xSemaphoreCreateMutex();
  // The TLS handshake is seconds of solid work. Lowest priority on core 1 means the
  // screen and tally always go first, and core 0's watchdog is never starved.
  xTaskCreatePinnedToCore(run, "update", 10240, nullptr, 0, &task, 1);
}
void check() {
  if (busy()) return;
  set(State::Checking);
  xTaskNotify(task, CHECK, eSetBits);
}
void install() {
  if (info().state != State::Available) return;
  set(State::Installing);
  xTaskNotify(task, INSTALL, eSetBits);
}
}  // namespace updater

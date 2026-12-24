#include "updater.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <esp_ota_ops.h>
#include <WiFiClientSecure.h>
#include <lwip/netif.h>
#include <lwip/priv/tcp_priv.h>
#include <mbedtls/sha256.h>
#include <memory>
#include "roots.h"

// latest.json: {"version":"1.2.0","size":123,"sha256":"..."}
// GitHub Pages: one fast connection. Release downloads need three slow ones, and often time out.
static const char* BASE = "https://zacstudios.github.io/TallyStick/";

namespace updater {
#ifdef TEST_GAPS
int testMode = 0, testRest = 10;  // 1: no saving, 2: no download, 4: stop before installing
#else
constexpr int testMode = 0, testRest = 10;
#endif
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

// If there is ever a redirect, each hop gets fresh objects, because there isn't
// enough unbroken memory for a second secure connection while anything of the first remains.
struct Conn { WiFiClientSecure c; HTTPClient h; };  // c must outlive h
static char url[2048];

static std::unique_ptr<Conn> open(const char* file, int& code) {
  snprintf(url, sizeof(url), "%s%s", BASE, file);
  for (int hop = 0; hop < 5; hop++) {
    std::unique_ptr<Conn> n(new Conn);
    n->c.setCACert(ROOTS);
    n->c.setHandshakeTimeout(60);  // slow at 80 MHz
    n->h.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    n->h.setUserAgent("TallyStick");
    n->h.setTimeout(10000);
    n->h.setReuse(false);
    code = -1;
    if (strncmp(url, "https://", 8) || !n->h.begin(n->c, url)) return nullptr;
    uint32_t t = millis();
    size_t before = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    code = n->h.GET();
    Serial.printf("[update] %s hop %d: %d after %lu ms, largest block %u\n", file, hop, code, millis() - t, before);
    if (code == 200) return n;
    if (code != 301 && code != 302 && code != 303 && code != 307 && code != 308) return nullptr;
    if (n->h.getLocation().length() >= sizeof(url)) { code = -1; return nullptr; }
    strlcpy(url, n->h.getLocation().c_str(), sizeof(url));
  }
  code = -1;
  return nullptr;
}

static void doCheck() {
  set(State::Checking);
  int code;
  std::unique_ptr<Conn> n;
  for (int i = 0; i < 3 && !n; i++) {
    if (i) vTaskDelay(pdMS_TO_TICKS(3000));
    n = open("latest.json", code);
    if (code == 404) break;
  }
  if (!n) {
    Serial.printf("[update] check failed: %d, free heap %u, largest %u\n", code, heap_caps_get_free_size(MALLOC_CAP_8BIT), heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    set(State::Failed, code == 404 ? "No release found" : "Couldn't reach GitHub");
    return;
  }
  JsonDocument d;
  bool ok = !deserializeJson(d, n->h.getString());
  const char* v = d["version"] | "";
  sha = d["sha256"] | "";
  size_ = d["size"] | 0;
  if (!ok || !*v || sha.length() != 64 || !size_) { set(State::Failed, "The release is incomplete"); return; }
  xSemaphoreTake(mtx, portMAX_DELAY);
  strlcpy(st.latest, v, sizeof(st.latest));
  xSemaphoreGive(mtx);
  bool up = newer(v, cur.c_str());
  Serial.printf("[update] running %s, latest %s\n", cur.c_str(), v);
  set(up ? State::Available : State::Current);
}

// Erases and writes 4 KB at a time with a rest after each, so tally never waits long.
// (Arduino's Update erases 64 KB at once, and the radio is deaf meanwhile.)
static const char* download() {
  int code;
  auto conn = open("firmware.bin", code);
  if (!conn) return "Couldn't download the update";
#ifdef TEST_GAPS
  if (testMode) size_ = conn->h.getSize();
#endif
  if (conn->h.getSize() != (int)size_) return "The file has the wrong size";
  const esp_partition_t* part = esp_ota_get_next_update_partition(nullptr);
  esp_ota_handle_t ota;
  if (!part || size_ > part->size) return "Not enough room for the update";
  if (esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &ota) != ESP_OK) return "Couldn't save the update";
  mbedtls_sha256_context sc;
  mbedtls_sha256_init(&sc);
  mbedtls_sha256_starts_ret(&sc, 0);
  static uint8_t buf[4096];
  size_t got = 0, fill = 0;
  uint32_t last = millis();
  WiFiClient* s = conn->h.getStreamPtr();
  const char* err = nullptr;
  while (got < size_ && !err) {
    size_t want = min(sizeof(buf), size_ - got);
    if (testMode & 2 && !got) buf[0] = 0xE9;
    int n = testMode & 2 ? want : s->read(buf + fill, want - fill);
    if (n > 0) {
      last = millis();
      fill += n;
      if (fill == want) {
        mbedtls_sha256_update_ret(&sc, buf, fill);
        if (!(testMode & 1) && esp_ota_write(ota, buf, fill) != ESP_OK) err = "Couldn't save the update";
        got += fill;
        fill = 0;
        xSemaphoreTake(mtx, portMAX_DELAY);
        st.percent = got * 100 / size_;
        xSemaphoreGive(mtx);
        vTaskDelay(pdMS_TO_TICKS(testRest));
      }
    } else if (millis() - last > 20000) err = "The download stopped";
    vTaskDelay(2);  // leave time for tally
  }
  uint8_t dig[32];
  mbedtls_sha256_finish_ret(&sc, dig);
  mbedtls_sha256_free(&sc);
  char hex[65];
  for (int i = 0; i < 32; i++) sprintf(hex + i * 2, "%02x", dig[i]);
  if (!err && !sha.equalsIgnoreCase(hex)) err = "The file is damaged";
  if (testMode) { esp_ota_abort(ota); return err && !(testMode & 2) ? err : "Test finished"; }
  if (err) { esp_ota_abort(ota); return err; }
  if (esp_ota_end(ota) != ESP_OK || esp_ota_set_boot_partition(part) != ESP_OK) return "Not a valid firmware file";
  return nullptr;
}

static void run(void*) {
  uint32_t what;
  for (;;) {
    xTaskNotifyWait(0, UINT32_MAX, &what, portMAX_DELAY);
    // At 80 MHz the handshake is so slow that GitHub sometimes hangs up. 160 runs from the same PLL.
    setCpuFrequencyMhz(160);
    if (what & CHECK) doCheck();
    if (what & INSTALL) {
      const char* e = download();
      for (int i = 0; i < 2 && e && !testMode; i++) {
        Serial.printf("[update] %s, trying again\n", e);
        vTaskDelay(pdMS_TO_TICKS(3000));
        e = download();
      }
      Serial.printf("[update] %s\n", e ? e : "installed");
      set(testMode ? State::Available : e ? State::Failed : State::Ready, e ? e : "");
    }
    setCpuFrequencyMhz(80);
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

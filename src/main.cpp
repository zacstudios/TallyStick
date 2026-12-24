// Hub-free tally light: M5StickC / StickC Plus <-> OSEE GoStream over WiFi.
#include <M5Unified.h>
#include <WiFi.h>
#include <DNSServer.h>
#include <esp_wifi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <Update.h>
#include "gostream.h"
#include "pages.h"
#include "updater.h"
#include "share.h"
#include "peers.h"

#ifndef FW_VERSION
#define FW_VERSION "1.6.4"
#endif

struct Config {
  uint8_t cam = 1, numbering = NUM_AUTO, bright = 160;
  bool keys = true;
  uint32_t ip = 0;  // 0 = find automatically
  bool dim = false, led = true, flip = false;
  char name[17] = "";
  bool flash = true, beep = false;  // when this camera goes live
  uint8_t eco = 1;  // power saving: 0 never, 1 on battery, 2 always
} cfg;

enum class Link : uint8_t { NoWifi, Searching, Connecting, Up };
struct Status {
  Link link = Link::NoWifi;
  Tally tally = Tally::Unknown;
  Tally all[8] = {};
  bool zero = false;
  int pgm = -1, pvw = -1;
  uint32_t ip = 0;
  char ver[16] = "";
};

Preferences prefs;
WebServer web(80);
M5Canvas cv(&M5.Display);
SemaphoreHandle_t mtx;
Status shared;   // guarded by mtx
Config netCfg;   // copy used by the network task, guarded by mtx
volatile bool reconnect = false;
String host;
uint32_t selectUntil = 0;
bool redraw = true;
uint32_t identUntil = 0;
enum class Ota : uint8_t { No, Wait, Ok };  // web updates need a button press on the light
Ota ota = Ota::No;
uint32_t otaUntil = 0;
bool otaRemote = false;  // asked for by Update all: wait until the camera is in standby
uint32_t wantUntil = 0;  // Update all is waiting for this stick until then
bool wantChecked = false;
bool otaOnline = false;  // approve a GitHub update rather than an uploaded file
bool booting = true;
// A message from the All lights page. It never replaces LIVE, PREVIEW or a "no tally" screen.
struct Note { char text[peers::TEXT] = ""; uint8_t id = 0, state = peers::NONE; uint32_t at = 0; } note;
constexpr uint32_t NOTE_MS = 120000;

// ---------- power ----------
// The Plus2 has no way to sense USB power, so there it counts as running on battery.
struct Batt { int level = -1; bool usb = false, low = false; } batt;
volatile bool eco = false;
// Once low it stays low until it is clearly above the limit, as the level wobbles by a few percent.
bool isLow(bool was, int level, bool usb, int limit) { return !usb && level >= 0 && level <= (was ? limit + 5 : limit); }
void updatePower(bool force = false) {
  static uint32_t last = 0;
  if (!force && last && millis() - last < 3000) return;
  last = millis() | 1;
  batt.level = M5.Power.getBatteryLevel();
  int v = M5.Power.getVBUSVoltage();
  batt.usb = v > 4000;
  // Measured: a Plus goes from 30% to off in 9 minutes, and from 15% in under 3.
  batt.low = isLow(batt.low, batt.level, batt.usb, M5.getBoard() == m5::board_t::board_M5StickCPlus2 ? 15 : 30);
  bool e = (cfg.eco == 2 || (cfg.eco == 1 && !batt.usb));
  eco = e;  // WiFi sleep was measured too: no saving, twice the delay
}
bool lowBatt() { return batt.low; }

void saveCfg() {
  prefs.putUChar("cam", cfg.cam);
  prefs.putUChar("num", cfg.numbering);
  prefs.putUChar("bri", cfg.bright);
  prefs.putBool("keys", cfg.keys);
  prefs.putUInt("ip", cfg.ip);
  prefs.putBool("dim", cfg.dim);
  prefs.putBool("led", cfg.led);
  prefs.putBool("flash", cfg.flash);
  prefs.putBool("beep", cfg.beep);
  prefs.putBool("flip", cfg.flip);
  prefs.putString("name", cfg.name);
  prefs.putUChar("eco", cfg.eco);
}
void publishCfg() {
  xSemaphoreTake(mtx, portMAX_DELAY);
  netCfg = cfg;
  xSemaphoreGive(mtx);
}
Status readStatus() {
  xSemaphoreTake(mtx, portMAX_DELAY);
  Status s = shared;
  xSemaphoreGive(mtx);
  return s;
}

// ---------- network task: everything that can block lives here ----------
void netTask(void*) {
  static GoStream gs;
  gs.stop();
  uint32_t ip = 0;
  int fails = 0;
  auto report = [&](Link l) {
    xSemaphoreTake(mtx, portMAX_DELAY);
    Config c = netCfg;
    shared.link = l;
    shared.ip = ip;
    shared.pgm = gs.pgm();
    shared.pvw = gs.pvw();
    strlcpy(shared.ver, gs.version().c_str(), sizeof(shared.ver));
    for (int i = 0; i < 8; i++) shared.all[i] = l == Link::Up ? gs.tallyFor(i + 1, c.numbering, c.keys) : Tally::Unknown;
    shared.tally = shared.all[c.cam - 1];
    shared.zero = gs.zeroBased(c.numbering);
    xSemaphoreGive(mtx);
    return c;
  };
  // Where the Osee was last time. Trying that first saves the 8 second search.
  uint32_t last = prefs.getUInt("osee", 0);
  bool tryLast = true, guess = false;
  for (;;) {
    if (reconnect) { reconnect = false; gs.stop(); ip = 0; fails = 0; tryLast = guess = false; }
    if (WiFi.status() != WL_CONNECTED) {
      gs.stop();
      report(Link::NoWifi);
      delay(200);
      continue;
    }
    if (gs.alive()) {
      gs.setEco(eco);
      gs.loop();
      if (gs.gotState()) {
        fails = 0;
        guess = false;
        if (!netCfg.ip && ip && ip != last) { last = ip; prefs.putUInt("osee", ip); }
      }
      report(gs.gotState() ? Link::Up : Link::Connecting);
      delay(eco ? 15 : 5);
      continue;
    }
#ifdef TEST_LISTEN
    // Bench test only: the simulator dials in (tools/fake_osee.py --connect).
    {
      static WiFiServer srv(GoStream::PORT);
      static bool begun = false;
      if (!begun) { srv.begin(); begun = true; }
      bool got = false;
      for (uint32_t t = millis(); millis() - t < 12000 && !got && !reconnect; delay(20))
        if (WiFiClient cl = srv.available()) got = gs.adopt(cl);
      if (got) continue;
    }
#endif
    Config c = report(ip ? Link::Connecting : Link::Searching);
    if (c.ip) ip = c.ip;
    else if (!ip && tryLast && last && ((last ^ (uint32_t)WiFi.localIP()) & (uint32_t)WiFi.subnetMask()) == 0) {
      ip = last;
      tryLast = false;
      guess = true;
      fails = 0;
    } else if (!ip || fails >= (guess ? 3 : 5)) {
      ip = 0;
      fails = 0;
      guess = false;
      report(Link::Searching);
      IPAddress f;
      if (GoStream::findOnSubnet(f, reconnect)) {
        ip = f;
        Serial.printf("[osee] found %s\n", f.toString().c_str());
      } else { tryLast = true; delay(1000); continue; }
    }
    report(Link::Connecting);
    fails++;
    // Short tries for a remembered address: the first packets after joining WiFi often get lost.
    if (!gs.connect(IPAddress(ip), guess ? 400 : 1500)) delay(guess ? 100 : 700);
  }
}

// ---------- screen ----------
// The StickC Plus backlight is completely dark below about 60.
constexpr int MIN_BRIGHT = 70, DIM_LEVEL = 80;
// Red LED: GPIO 10 lit when low (StickC, StickC Plus), GPIO 19 lit when high (Plus2).
int LED_PIN = 10;
bool hasLed = false, ledHigh = false;
void setLed(bool on) {
  if (hasLed) digitalWrite(LED_PIN, on == ledHigh ? HIGH : LOW);
}

// ---------- going live ----------
// Two short beeps on the Plus and Plus2 buzzer, without holding up tally.
constexpr int BUZZ_PIN = 2, BUZZ_CH = 4;
bool hasBuzzer = false;
uint32_t beepAt = 0;
uint32_t stamp() { uint32_t t = millis(); return t ? t : 1; }  // 0 means "not running"
void startBeep() { if (hasBuzzer) beepAt = stamp(); }
void beepLoop() {
  static bool on = false;
  uint32_t age = millis() - beepAt;
  bool want = beepAt && (age < 120 || (age >= 200 && age < 320));
  if (beepAt && age >= 320) beepAt = 0;
  if (want == on) return;
  on = want;
  if (on) {
    ledcSetup(BUZZ_CH, 4000, 8);  // loudest near 4 kHz
    ledcAttachPin(BUZZ_PIN, BUZZ_CH);
    ledcWrite(BUZZ_CH, 128);
  } else {
    ledcWrite(BUZZ_CH, 0);
    ledcDetachPin(BUZZ_PIN);
    pinMode(BUZZ_PIN, OUTPUT);
    digitalWrite(BUZZ_PIN, LOW);
  }
}
// Draws attention to a camera going live or a new message: the background colour darkens gently twice.
// Numbers and text stay at full strength. The colour fades, not the backlight, because the backlights of
// the Plus (about 11 levels) and the Plus2 (smooth) look very different.
constexpr uint32_t DIP_MS = 800, PULSE_MS = 2 * DIP_MS;
constexpr int PULSE_LOW = 115;  // of 255
uint32_t pulseAt = 0;
void startPulse() { pulseAt = stamp(); }
int pulseLevel() {
  uint32_t t = pulseAt ? millis() - pulseAt : PULSE_MS;
  if (t >= PULSE_MS) return 255;
  return PULSE_LOW + lroundf((255 - PULSE_LOW) * (1 + cosf(2 * PI * t / DIP_MS)) / 2);
}
uint8_t fadeIdx = 0;   // background colour of the picture in cv
bool fadeOk = false;   // cv holds a picture that may pulse
uint16_t shownBg = 0;
uint16_t bgAt(int level) {
  int r = (fadeIdx >> 5) * 255 / 7, g = (fadeIdx >> 2 & 7) * 255 / 7, b = (fadeIdx & 3) * 85;
  return lgfx::swap565(r * level / 255, g * level / 255, b * level / 255);
}
// The panel refreshes along its long side, but the picture is drawn sideways. Sending it row by row
// crosses the refresh and shows as a diagonal wipe, so it is turned here and sent in refresh order,
// starting just behind the line being refreshed. The panel itself always stays in rotation 0.
uint32_t pushUs = 0, waitUs = 0, pushes = 0, unsynced = 0, torn = 0;
constexpr int LINES = 344, LINE_US = 50;  // measured: 344 lines in 17.2 ms, the picture is on 40 to 279
// The line being refreshed. The panel's answer comes in steps of two lines, with bit 7 set from step 64 up.
int scanLine() {
  uint32_t r = M5.Display.getPanel()->readCommand(0x45, 0, 3);
  int v = (r >> 8 & 1) << 8 | (r >> 16 & 255);
  return 2 * (v >= 0xC0 ? v - 0x80 : v);
}
int waitScan() {
  static int fails = 0;
  if (cv.width() != 240 || fails >= 5) return -1;  // the original StickC, or a panel that doesn't answer
  uint32_t t = micros();
  do {
    int l = scanLine();
    if (l >= 52 && l <= 200) { fails = 0; return l; }
  } while (micros() - t < 20000);
  fails++;
  return -1;
}
void sendPicture(int level) {
  static uint16_t lut[256], line[160];
  static bool ready = false;
  if (!ready) {
    ready = true;
    for (int i = 0; i < 256; i++) lut[i] = lgfx::color_convert<lgfx::swap565_t, lgfx::rgb332_t>(i);
  }
  uint16_t keep = lut[fadeIdx];
  if (level < 255) lut[fadeIdx] = shownBg;
  int W = cv.width(), H = cv.height();
  const uint8_t* px = (const uint8_t*)cv.getBuffer();
  uint32_t t = micros();
  int from = waitScan();
  waitUs = micros() - t;
  t = micros();
  M5.Display.startWrite();
  M5.Display.setAddrWindow(0, 0, H, W);
  for (int i = 0; i < W; i++) {
    const uint8_t* p = cfg.flip ? px + W - 1 - i : px + (H - 1) * W + i;
    int step = cfg.flip ? W : -W;
    for (int j = 0; j < H; j++, p += step) line[j] = lut[*p];
    M5.Display.writePixels((const lgfx::swap565_t*)line, H);
  }
  M5.Display.endWrite();
  pushUs = micros() - t;
  pushes++;
  if (from < 0) unsynced++;
  else if (pushUs > uint32_t((LINES + 279 - from) * LINE_US)) torn++;  // the next refresh caught up
  lut[fadeIdx] = keep;
}
void pushPlain() { fadeOk = false; sendPicture(255); }
void pushFrame() {
  int level = fadeOk ? pulseLevel() : 255;
  shownBg = bgAt(level);
  sendPicture(level);
}
void pulseLoop() {
  if (!pulseAt) return;
  if (fadeOk && bgAt(pulseLevel()) != shownBg) pushFrame();
  if (millis() - pulseAt >= PULSE_MS) pulseAt = 0;
}
void watchLive(const Status& s) {
  static Tally known = Tally::Unknown;  // kept while the switcher is away, so coming back on air is quiet
  static uint32_t leftAt = 0;
  if (s.link != Link::Up || s.tally == Tally::Unknown) return;
  if (s.tally == Tally::Live && known != Tally::Live) {
    bool flutter = leftAt && millis() - leftAt < 1000;
    if (!flutter) {
      if (cfg.flash) startPulse();
      if (cfg.beep && known != Tally::Unknown) startBeep();  // never when switched on during a shot
    }
  } else if (s.tally != Tally::Live && known == Tally::Live) {
    leftAt = stamp();
    pulseAt = 0;
  }
  known = s.tally;
}
void setNote(uint8_t id, const char* text) {
  strlcpy(note.text, text, sizeof(note.text));
  note.id = id & 15;
  note.state = text[0] ? peers::SHOWING : peers::NONE;
  note.at = millis();
  if (text[0]) { if (!pulseAt) startPulse(); } else pulseAt = 0;
  redraw = true;
}
// Draws text as large as fits the box, split between words over up to 4 lines.
void fitText(const char* text, int x, int y, int w, int h) {
  static const lgfx::IFont* const F[] = {&fonts::FreeSansBold24pt7b, &fonts::FreeSansBold18pt7b, &fonts::FreeSansBold12pt7b, &fonts::FreeSansBold9pt7b, &fonts::Font2, &fonts::Font0};
  cv.setTextSize(1);
  cv.setTextDatum(middle_center);
  String line[4];
  for (auto f : F) {
    bool last = f == &fonts::Font0;
    cv.setFont(f);
    int lh = cv.fontHeight() * (f == &fonts::Font2 || last ? 1.0f : 0.95f), n = 0;
    int room = min(4, max(1, h / lh));
    bool ok = true;
    for (auto& l : line) l = "";
    for (const char* p = text; *p && ok;) {
      while (*p == ' ') p++;
      int len = strcspn(p, " ");
      String word = String(p).substring(0, len);
      p += len;
      String t = line[n].length() ? line[n] + " " + word : word;
      if (cv.textWidth(t) <= w) { line[n] = t; continue; }
      if (line[n].length() && ++n >= room) { ok = false; break; }
      if (cv.textWidth(word) <= w) line[n] = word;
      else if (!last) ok = false;
      else for (char c : word) {  // smallest font: cut a very long word
        if (cv.textWidth(line[n] + c) > w && ++n >= room) { ok = false; break; }
        line[n] += c;
      }
    }
    if (!ok && !last) continue;
    int used = min(n + 1, room), top = y + (h - used * lh) / 2 + lh / 2;
    for (int i = 0; i < used; i++) cv.drawString(line[i], x + w / 2, top + i * lh);
    return;
  }
}
void draw(const Status& s) {
  uint16_t bg = TFT_BLACK, fg = TFT_WHITE;
  const char* label = "";
  switch (s.link) {
    case Link::NoWifi: bg = 0x0010; label = "NO WIFI"; break;
    case Link::Searching: bg = 0x0010; label = "FINDING OSEE"; break;
    case Link::Connecting: bg = 0x0010; label = "NO SWITCHER"; break;
    case Link::Up:
      if (s.tally == Tally::Live) { bg = TFT_RED; label = "LIVE"; }
      else if (s.tally == Tally::Preview) { bg = TFT_GREEN; fg = TFT_BLACK; label = "PREVIEW"; }
      else if (s.tally == Tally::Off) { fg = 0xC618; label = "STANDBY"; }
      else { bg = 0x0010; label = "WAITING"; }
  }
  bool showNote = note.state == peers::SHOWING && !selectUntil && !identUntil;
  M5.Display.setBrightness(!showNote && (cfg.dim || eco) && s.link == Link::Up && s.tally == Tally::Off && !selectUntil && ota == Ota::No ? min<int>(cfg.bright, DIM_LEVEL) : cfg.bright);
  if (identUntil && s.tally != Tally::Live) {  // never red or green, so it can't be mistaken for tally
    bg = (millis() / 250) & 1 ? TFT_BLUE : TFT_WHITE;
    fg = bg == TFT_BLUE ? TFT_WHITE : TFT_BLACK;
    label = "THIS ONE";
  }
  bool sel = selectUntil != 0;
  if (sel) { bg = 0xFD20; fg = TFT_BLACK; label = "SET CAMERA"; }
  int W = cv.width(), H = cv.height();
  fadeIdx = lgfx::color_convert<lgfx::rgb332_t, lgfx::rgb565_t>(bg);
  fadeOk = !sel && !(identUntil && s.tally != Tally::Live);
  if (showNote && s.link == Link::Up && s.tally == Tally::Off) {  // standby: the message fills the screen
    cv.fillScreen(TFT_WHITE);
    fadeIdx = 0xFF;
    cv.setTextColor(TFT_BLACK);
    int foot = H >= 120 ? 18 : 10;
    fitText(note.text, 4, 2, W - 8, H - foot - 4);
    if (H >= 120) cv.setFont(&fonts::Font2); else cv.setFont(&fonts::Font0);
    cv.setTextDatum(bottom_left);
    cv.drawString("Camera " + String(cfg.cam), 4, H - 1);
    cv.setTextDatum(bottom_right);
    cv.drawString(H >= 120 ? "Front button: seen" : "Front: seen", W - 4, H - 1);
    pushFrame();
    setLed(false);
    return;
  }
  cv.fillScreen(bg);
  if (showNote) {  // tally keeps its colour, number and label; the message gets a strip below
    int strip = H * 0.34f, top = H - strip;
    cv.setTextColor(fg);
    cv.setTextDatum(middle_center);
    cv.setFont(&fonts::Font7);
    cv.setTextSize(H >= 120 ? 1.0f : 0.6f);
    cv.drawNumber(cfg.cam, W / 2, top * 0.34f);
    cv.setTextSize(1);
    cv.setFont(H >= 120 ? &fonts::FreeSansBold12pt7b : &fonts::FreeSansBold9pt7b);
    cv.drawString(label, W / 2, top * 0.82f);
    cv.fillRect(0, top, W, strip, TFT_BLACK);
    cv.setTextColor(TFT_WHITE);
    fitText(note.text, 3, top + 1, W - 6, strip - 2);
    pushFrame();
    setLed(cfg.led && s.link == Link::Up && s.tally == Tally::Live);
    return;
  }
  cv.setTextColor(fg);
  cv.setTextDatum(middle_center);
  cv.setFont(&fonts::Font7);
  cv.setTextSize(H >= 120 ? 1.5f : 0.9f);
  cv.drawNumber(cfg.cam, W / 2, H * (cfg.name[0] ? 0.43 : 0.38));
  cv.setTextSize(1);
  cv.setFont(H >= 120 ? &fonts::FreeSansBold18pt7b : &fonts::FreeSansBold9pt7b);
  if (cv.textWidth(label) > W - 6) cv.setFont(&fonts::FreeSansBold12pt7b);
  if (cv.textWidth(label) > W - 6) cv.setFont(&fonts::FreeSansBold9pt7b);
  cv.drawString(label, W / 2, H * (cfg.name[0] ? 0.82 : 0.78));
  if (cfg.name[0]) {
    if (H >= 120) cv.setFont(&fonts::Font2); else cv.setFont(&fonts::Font0);
    cv.setTextDatum(top_center);
    cv.drawString(cfg.name, W / 2, 0);
  }
  cv.setFont(&fonts::Font0);
  cv.setTextDatum(bottom_left);
  cv.drawString(WiFi.localIP().toString(), 2, H - 1);
  cv.setTextDatum(bottom_right);
  if (batt.level >= 0) {
    // Battery icon. When low it blinks and swaps to LOW BATTERY text.
    int w = 22, h = 10, x = W - w - 5, y = H - h - 2;
    bool low = lowBatt(), blink = low && ((millis() / 500) & 1);
    if (!blink) {
      cv.drawRect(x, y, w, h, fg);
      cv.fillRect(x + w, y + 3, 2, h - 6, fg);
      int f = (w - 4) * batt.level / 100;
      cv.fillRect(x + 2, y + 2, f > 1 ? f : 1, h - 4, fg);
      if (batt.usb) {  // bolt
        int cx = x + w / 2;
        cv.fillTriangle(cx + 2, y - 1, cx - 5, y + 6, cx + 1, y + 6, bg);
        cv.fillTriangle(cx - 2, y + h, cx + 5, y + 3, cx - 1, y + 3, bg);
        cv.drawLine(cx + 2, y, cx - 2, y + h - 1, fg);
      }
    }
    cv.drawString(low ? "LOW BATTERY " + String(batt.level) + "%" : String(batt.level) + "%", x - 3, H - 2);
  }
  pushFrame();
  setLed(cfg.led && s.link == Link::Up && s.tally == Tally::Live);
}

void message(const String& a, const String& b, const String& c, const String& d) {
  cv.fillScreen(0x0010);
  cv.setTextColor(TFT_WHITE);
  cv.setTextDatum(top_left);
  if (cv.height() >= 120) cv.setFont(&fonts::Font2); else cv.setFont(&fonts::Font0);
  int y = 4, st = cv.height() / 4 - 1;
  for (auto& l : {a, b, c, d}) { cv.drawString(l, 4, y); y += st; }
  pushPlain();
}

// ---------- boot screen ----------
// Drawn like a device self-test: one line per step, ticked off as it completes.
void bootScreen(int step, const String& detail = "") {
  static const char* names[] = {"WiFi", "Osee", "Tally"};
  static String done[3];
  if (step > 0 && step <= 3 && detail.length()) done[step - 1] = detail;
  int W = cv.width(), H = cv.height();
  bool big = H >= 120;
  const uint16_t dim = 0x7BEF, acc = 0x2D7F;
  cv.fillScreen(TFT_BLACK);
  cv.setTextSize(1);
  // mark: a light with a ring
  int r = big ? 13 : 8, cx = r + 8, cy = r + (big ? 9 : 5);
  cv.fillCircle(cx, cy, r, acc);
  cv.fillCircle(cx, cy, r - 3, TFT_BLACK);
  cv.fillCircle(cx, cy, r - 6 > 2 ? r - 6 : 3, TFT_WHITE);
  cv.setTextDatum(middle_left);
  cv.setTextColor(TFT_WHITE);
  if (big) cv.setFont(&fonts::FreeSansBold12pt7b); else cv.setFont(&fonts::FreeSansBold9pt7b);
  cv.drawString("TallyStick", cx + r + 8, cy);
  cv.setFont(&fonts::Font0);
  cv.setTextDatum(middle_right);
  cv.setTextColor(dim);
  cv.drawString("v" FW_VERSION, W - 4, cy);
  int y = cy + r + (big ? 8 : 4);
  cv.drawFastHLine(0, y, W, 0x39E7);
  int lh = big ? 22 : 13;
  y += lh / 2 + (big ? 6 : 3);
  if (big) cv.setFont(&fonts::Font2);
  for (int i = 0; i < 3; i++, y += lh) {
    bool ok = i < step, now = i == step;
    if (ok) {
      for (int t = 0; t < 2; t++) {
        cv.drawLine(9, y + t, 12, y + 3 + t, acc);
        cv.drawLine(12, y + 3 + t, 18, y - 4 + t, acc);
      }
    } else if (now) cv.fillCircle(13, y, (millis() / 300) & 1 ? 4 : 2, TFT_WHITE);
    else cv.drawCircle(13, y, 3, 0x39E7);
    cv.setTextDatum(middle_left);
    cv.setTextColor(ok || now ? TFT_WHITE : dim);
    cv.drawString(names[i], 28, y);
    cv.setTextDatum(middle_right);
    cv.setTextColor(dim);
    String d = ok ? done[i] : now ? (i == 0 ? String("joining") : i == 1 ? String("finding") : String("starting")) : String();
    while (d.length() > 3 && cv.textWidth(d) > W - 90) d.remove(d.length() - 1);
    cv.drawString(d, W - 6, y);
  }
  int bw = W - 16, by = H - (big ? 9 : 6);
  cv.fillRect(8, by, bw, 3, 0x39E7);
  cv.fillRect(8, by, bw * (step + 1) / 4, 3, acc);
  pushPlain();
}

// ---------- web ----------
// Changes need a header that other websites can't send to us.
peers::Info myInfo() {
  peers::Info i = {};
  Status s = readStatus();
  memcpy(i.magic, "TSP1", 4);
  strlcpy(i.host, host.c_str(), sizeof(i.host));
  strlcpy(i.name, cfg.name, sizeof(i.name));
  strlcpy(i.fw, FW_VERSION, sizeof(i.fw));
  i.cam = cfg.cam;
  i.tally = (uint8_t)s.tally;
  i.link = (uint8_t)s.link;
  auto u = updater::info().state;
  i.flags = (batt.usb ? peers::USB : 0) | (lowBatt() ? peers::LOW_BATT : 0) | (ledHigh ? peers::PLUS2 : 0) |
            (u == updater::State::Installing || u == updater::State::Ready ? peers::UPDATING : 0) |
            (u == updater::State::Available ? peers::NEWER : 0) | (ota == Ota::Wait ? peers::ASKING : 0) |
            (u == updater::State::Failed ? peers::FAILED : 0) | (u == updater::State::Checking ? peers::CHECKING : 0);
  i.percent = updater::info().percent;
  i.can = 2 | note.state << 2 | note.id << 4;
  i.battery = batt.level;
  i.rssi = WiFi.RSSI();
  return i;
}
void handleLights() {
  static const char* tn[] = {"unknown", "off", "preview", "live"};
  static const char* ln[] = {"nowifi", "searching", "connecting", "up"};
  JsonDocument d;
  auto add = [&](const peers::Info& i, uint32_t ip, uint32_t ago, bool self) {
    JsonObject o = d.add<JsonObject>();
    o["host"] = String(i.host);  // String: copied, because i may not outlive this
    o["name"] = String(i.name);
    o["fw"] = String(i.fw);
    o["cam"] = i.cam;
    o["tally"] = tn[i.tally];
    o["link"] = ln[i.link];
    o["battery"] = i.battery;
    o["usb"] = bool(i.flags & peers::USB);
    o["low"] = bool(i.flags & peers::LOW_BATT);
    o["plus2"] = bool(i.flags & peers::PLUS2);
    o["updating"] = bool(i.flags & peers::UPDATING);
    o["newer"] = bool(i.flags & peers::NEWER);
    o["asking"] = bool(i.flags & peers::ASKING);
    o["failed"] = bool(i.flags & peers::FAILED);
    o["checking"] = bool(i.flags & peers::CHECKING);
    o["percent"] = i.percent;
    o["can"] = i.can > 0;
    o["texts"] = (i.can & 3) >= 2;
    o["msg"] = i.can >> 2 & 3;
    o["mid"] = i.can >> 4;
    if (self) o["latest"] = String(updater::info().latest);
    o["rssi"] = i.rssi;
    o["ip"] = IPAddress(ip).toString();
    o["ago"] = ago / 1000;
    o["self"] = self;
  };
  add(myInfo(), (uint32_t)WiFi.localIP(), 0, true);
  int n;
  const peers::Peer* p = peers::list(n);
  for (int k = 0; k < n; k++) {
    uint32_t ago = millis() - p[k].seen;
    if (ago < 600000) add(p[k].i, p[k].ip, ago, false);  // gone for 10 minutes: probably put away
  }
  String out;
  serializeJson(d, out);
  web.send(200, "application/json", out);
}
bool allowed() {
  if (web.hasHeader("X-Tally")) return true;
  web.send(403, "text/plain", "Use the light's own page.");
  return false;
}
void handleState() {
  static const char* tn[] = {"unknown", "off", "preview", "live"};
  static const char* ln[] = {"nowifi", "searching", "connecting", "up"};
  static const char* on[] = {"no", "wait", "ok"};
  Status s = readStatus();
  JsonDocument d;
  d["link"] = ln[(int)s.link];
  d["tally"] = tn[(int)s.tally];
  for (auto t : s.all) d["cams"].add(tn[(int)t]);
  d["pgm"] = s.pgm;
  d["pvw"] = s.pvw;
  d["zero"] = s.zero;
  d["osee"] = s.ip ? IPAddress(s.ip).toString() : String();
  d["ver"] = s.ver;
  d["cam"] = cfg.cam;
  d["name"] = cfg.name;
  d["bright"] = cfg.bright;
  d["dim"] = cfg.dim;
  d["led"] = cfg.led;
  d["flash"] = cfg.flash;
  d["beep"] = cfg.beep;
  d["buzzer"] = hasBuzzer;
  d["flip"] = cfg.flip;
  d["keys"] = cfg.keys;
  d["num"] = cfg.numbering;
  d["ip"] = cfg.ip ? IPAddress(cfg.ip).toString() : String();
  d["ssid"] = WiFi.SSID();
  d["rssi"] = WiFi.RSSI();
  d["self"] = WiFi.localIP().toString();
  d["host"] = host;
  d["battery"] = batt.level;
  d["usb"] = batt.usb;
  d["low"] = lowBatt();
  d["eco"] = cfg.eco;
  d["saving"] = (bool)eco;
  d["uptime"] = millis() / 1000;
  d["fw"] = FW_VERSION;
  static const char* sn[] = {"off", "waiting", "confirm", "sent", "failed"};
  d["share"] = sn[(int)share::state()];
  d["model"] = ledHigh ? "StickC Plus2" : M5.getBoard() == m5::board_t::board_M5StickCPlus ? "StickC Plus" : "StickC";
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: case ESP_RST_EXT: d["reset"] = "power or USB"; break;
    case ESP_RST_SW: d["reset"] = "requested"; break;
    case ESP_RST_BROWNOUT: d["reset"] = "low power"; break;
    default: d["reset"] = "fault"; break;
  }
  d["update"] = on[(int)ota];
  static const char* un[] = {"idle", "checking", "current", "available", "installing", "ready", "failed"};
  auto u = updater::info();
  d["online"] = un[(int)u.state];
  d["latest"] = u.latest;
  d["percent"] = u.percent;
  d["uperr"] = u.error;
  String o;
  serializeJson(d, o);
  web.send(200, "application/json", o);
}
// Only the settings that are sent get changed.
// Passes a change on to another stick, so the page only ever talks to this one.
void handleLight() {
  if (!allowed()) return;
  int cam = web.arg("cam").toInt();
  if (web.hasArg("cam") && (cam < 1 || cam > 8)) { web.send(400, "text/plain", "Cameras go from 1 to 8."); return; }
  bool ok = peers::send(web.arg("host"), web.hasArg("cam") ? peers::SET_CAM : peers::IDENTIFY, cam);
  if (ok) web.send(200, "text/plain", "ok");
  else web.send(404, "text/plain", "That light isn't responding.");
}
// Shows a short text on one light (host) or all of them. Empty text clears it. Answers with the message number.
void handleMessage() {
  if (!allowed()) return;
  String t = web.arg("text"), h = web.arg("host");
  t.trim();
  bool ok = t.length() < peers::TEXT;
  for (char c : t) ok = ok && c >= 32 && c <= 126;
  if (!ok) { web.send(400, "text/plain", "Up to 40 plain letters, numbers and signs."); return; }
  static uint8_t id = esp_random() & 15;
  id = id % 15 + 1;
  if (h.length() && h != host) {
    if (!peers::send(h, peers::MESSAGE, id, t.c_str())) { web.send(404, "text/plain", "That light isn't responding."); return; }
  } else {
    setNote(id, t.c_str());
    int n;
    const peers::Peer* p = peers::list(n);
    if (!h.length()) for (int k = 0; k < n; k++) if ((p[k].i.can & 3) >= 2) peers::send(p[k].i.host, peers::MESSAGE, id, t.c_str());
  }
  web.send(200, "text/plain", String(id));
}
// Every stick checks GitHub, then asks on its own screen. Nothing installs without a press there.
void wantUpdate() {
  if (updater::info().state == updater::State::Installing || updater::info().state == updater::State::Ready) return;
  wantUntil = (millis() + 300000) | 1;
  wantChecked = false;
}
void handleUpdateAll() {
  if (!allowed()) return;
  bool look = web.hasArg("check");
  int n;
  const peers::Peer* p = peers::list(n);
  for (int k = 0; k < n; k++) peers::send(p[k].i.host, look ? peers::CHECK : peers::UPDATE, 0);
  if (look) updater::check(); else wantUpdate();
  web.send(200, "text/plain", "ok");
}
void handleConfig() {
  if (!allowed()) return;
  Config n = cfg;
  auto num = [&](const char* k, int lo, int hi, uint8_t& out) {
    if (web.hasArg(k)) out = constrain(web.arg(k).toInt(), lo, hi);
  };
  auto flag = [&](const char* k, bool& out) { if (web.hasArg(k)) out = web.arg(k) == "1"; };
  num("cam", 1, 8, n.cam);
  num("num", 0, 2, n.numbering);
  num("bright", MIN_BRIGHT, 255, n.bright);
  num("eco", 0, 2, n.eco);
  flag("keys", n.keys);
  flag("dim", n.dim);
  flag("led", n.led);
  flag("flash", n.flash);
  flag("beep", n.beep);
  flag("flip", n.flip);
  if (web.hasArg("ip")) {
    String t = web.arg("ip");
    t.trim();
    IPAddress ip;
    if (t.length() && !ip.fromString(t)) { web.send(400, "text/plain", "That IP address isn't valid."); return; }
    n.ip = t.length() ? (uint32_t)ip : 0;
  }
  if (web.hasArg("name")) {
    String t = web.arg("name");
    t.trim();
    for (char c : t) if (c < 32 || c > 126) { web.send(400, "text/plain", "The light can only show English letters."); return; }
    strlcpy(n.name, t.c_str(), sizeof(n.name));
  }
  bool newIp = n.ip != cfg.ip;
  cfg = n;
  saveCfg();
  publishCfg();
  updatePower(true);
  if (newIp) reconnect = true;
  redraw = true;
  web.send(200, "text/plain", "ok");
}
void restartSoon() {
  delay(500);
  ESP.restart();
}
void handleArm() {
  if (!allowed()) return;
  if (readStatus().tally == Tally::Live) { web.send(409, "text/plain", "This camera is live. Update when it's off air."); return; }
#ifdef TEST_APPROVE
  ota = Ota::Ok;
#else
  ota = Ota::Wait;
#endif
  otaOnline = web.arg("from") == "github";
  otaRemote = false;
  if (otaOnline && updater::info().state != updater::State::Available) {
    ota = Ota::No;
    web.send(409, "text/plain", "There is no update to install.");
    return;
  }
  otaUntil = millis() + 30000;
  redraw = true;
  web.send(200, "text/plain", "ok");
}
bool otaRunning = false;
void handleUpload() {
  HTTPUpload& u = web.upload();
  if (u.status == UPLOAD_FILE_START) {
    otaRunning = ota == Ota::Ok && !otaOnline && !updater::busy() && web.hasHeader("X-Tally") && Update.begin(UPDATE_SIZE_UNKNOWN);
    ota = Ota::No;
    if (otaRunning) message("Updating...", "", "Keep powered on", "");
  } else if (u.status == UPLOAD_FILE_WRITE && otaRunning) {
    if (Update.write(u.buf, u.currentSize) != u.currentSize) { Update.abort(); otaRunning = false; }
  } else if (u.status == UPLOAD_FILE_END && otaRunning) {
    otaRunning = Update.end(true);
  } else if (u.status == UPLOAD_FILE_ABORTED && otaRunning) {
    Update.abort();
    otaRunning = false;
  }
}
void handleUpdateDone() {
  redraw = true;
  if (!otaRunning) { web.send(400, "text/plain", "Update failed: not approved, or not a firmware file. The old firmware is still running."); return; }
  otaRunning = false;
  web.send(200, "text/plain", "ok");
  restartSoon();
}

// What the hardware is really showing, for checking without seeing it.
void handleDebug() {
  char b[340];
  auto p = cfg.flip ? M5.Display.readPixelRGB(20, cv.width() - 5) : M5.Display.readPixelRGB(cv.height() - 21, 4);
  auto c = cv.readPixelRGB(4, 20);
  snprintf(b, sizeof(b), "panel rgb %d,%d,%d\ndrawn rgb %d,%d,%d\nled lit %d\nusb %.0f mA, battery %.0f mA, cpu %u MHz, heap %u\npicture %u us, wait %u us, %u drawn, %u unsynced, %u torn\n", p.r, p.g, p.b, c.r, c.g, c.b, hasLed ? digitalRead(LED_PIN) == ledHigh : -1,
           M5.Power.getType() == m5::Power_Class::pmic_axp192 ? M5.Power.Axp192.getVBUSCurrent() : -1.0f, (float)M5.Power.getBatteryCurrent(), getCpuFrequencyMhz(), ESP.getFreeHeap(), pushUs, waitUs, pushes, unsynced, torn);
  web.send(200, "text/plain", b);
}
String esc(const String& in) {  // network names come from strangers' routers
  String o;
  for (char c : in) {
    if (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;";
    else if (c == '\'') o += "&#39;";
    else o += c;
  }
  return o;
}
extern const uint8_t QRJS[] asm("_binary_data_jsqr_js_gz_start");
extern const uint8_t QRJS_END[] asm("_binary_data_jsqr_js_gz_end");
void handleQrJs() {
  web.sendHeader("Content-Encoding", "gzip");
  web.sendHeader("Cache-Control", "max-age=86400");
  web.send_P(200, "text/javascript", (const char*)QRJS, QRJS_END - QRJS);
}

// The one WiFi page, used both on the network and in setup mode.
bool inPortal = false;
String netList;
void scanNets() {
  int n = WiFi.scanNetworks();  // strongest first
  netList = "";
  for (int i = 0; i < n; i++) {
    String name = WiFi.SSID(i);
    bool dup = !name.length();
    for (int j = 0; j < i && !dup; j++) dup = WiFi.SSID(j) == name;
    if (dup) continue;
    int r = WiFi.RSSI(i);
    bool open = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
    netList += "<button type=button class=n data-o=" + String(open ? 1 : 0) + " data-s=\"" + esc(name) + "\">" + esc(name) + "<small>" +
               (r > -60 ? "Strong" : r > -75 ? "OK" : "Weak") + (open ? ", no password" : "") + "</small></button>";
  }
  WiFi.scanDelete();
}
void handleWifi() {
  if (!inPortal || web.hasArg("again") || !netList.length()) scanNets();
  String h = F("<!doctype html><html lang=en><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>Tally light WiFi</title><style>");
  h += FPSTR(CSS);
  h += F(".n{display:flex;justify-content:space-between;text-align:left;margin:.5rem 0}#b button{margin-top:.6rem}</style><main><h1>Tally light WiFi</h1>");
  if (prefs.isKey("wfail")) h += "<p class=bad>Couldn't join <b>" + esc(prefs.getString("wfail")) + "</b>. Check the password and try again.</p>";
  h += F("<section id=a><h2>Tap your network</h2>");
  h += netList.length() ? netList : String("<p>No networks found.</p>");
  h += F("<p><a href='/wifi?again=1'>Scan again</a></p></section>"
    "<section id=c><h2>Or use a WiFi QR code</h2><p class=mut>Fills in the name and password. Choose a screenshot of your network's QR code, or take a photo of one.</p>"
    "<input type=file id=f accept='image/*' hidden><button type=button id=q>Choose QR picture</button><p id=m role=status></p>"
    "<details><summary>Where is my QR code?</summary><p class=mut>iPhone: Passwords app, Wi-Fi, your network, Show Network QR Code. "
    "Android: WiFi settings, your network, Share. Take a screenshot, then come back here.</p></details></section>"
    "<form id=b method=post action=/wifi hidden><section><h2 id=t></h2><p id=x class=bad hidden>This light can't see that network right now. It may be out of range, or 5 GHz only.</p><input type=hidden name=s id=s>"
    "<div id=w><input type=password name=p id=p maxlength=63 placeholder=Password autocomplete=off autocapitalize=off autocorrect=off>"
    "<label class=c><input type=checkbox id=v>Show password</label></div>"
    "<button class=go>Join</button><button type=button id=k>Back</button></section></form>");
  if (!inPortal) h += F("<p><a href=/>Back to settings</a></p>");
  h += F("</main><script>"
    "var g=function(i){return document.getElementById(i)};document.querySelectorAll('.n').forEach(function(e){e.onclick=function(){"
    "g('x').hidden=true;g('s').value=e.dataset.s;g('t').textContent=e.dataset.s;var o=e.dataset.o=='1';g('w').hidden=o;g('p').required=!o;g('p').minLength=o?0:8;g('p').value='';"
    "g('a').hidden=g('c').hidden=true;g('b').hidden=false;if(!o)g('p').focus()}});"
    "g('v').onchange=function(){g('p').type=this.checked?'text':'password'};g('k').onclick=function(){g('b').hidden=true;g('a').hidden=g('c').hidden=false};");
  h += FPSTR(QR_PAGE_JS);
  h += F("</script>");
  web.send(200, "text/html", h);
}
void handleJoin() {
  String s = web.arg("s"), p = web.arg("p");
  if (!s.length() || s.length() > 32 || p.length() > 63 || (p.length() && p.length() < 8)) {
    web.send(400, "text/plain", "WiFi passwords have at least 8 characters. Go back and try again.");
    return;
  }
  prefs.putString("trys", s);
  prefs.putString("tryp", p);
  prefs.putBool("tryPortal", inPortal);
  web.send(200, "text/html", "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width'><body style='font:18px system-ui;margin:2em'><h2>Joining " + esc(s) +
    "...</h2><p>You're done here. Watch the light's screen.</p>");
  delay(700);
  ESP.restart();
}

// ---------- WiFi ----------
// Networks that have worked before, newest first, so one light can move between venues.
constexpr int MAX_NETS = 4;
String saved(char kind, int i) {
  String k = String(kind) + i;
  return prefs.isKey(k.c_str()) ? prefs.getString(k.c_str()) : String();
}
void rememberNetwork() {
  String ss[MAX_NETS + 1], pw[MAX_NETS + 1];
  ss[0] = WiFi.SSID();
  pw[0] = WiFi.psk();
  if (!ss[0].length() || (saved('s', 0) == ss[0] && saved('p', 0) == pw[0])) return;
  int n = 1;
  for (int i = 0; i < MAX_NETS; i++) {
    String s = saved('s', i);
    if (!s.length() || s == ss[0]) continue;
    ss[n] = s;
    pw[n++] = saved('p', i);
  }
  for (int i = 0; i < min(n, MAX_NETS); i++) {
    prefs.putString(("s" + String(i)).c_str(), ss[i]);
    prefs.putString(("p" + String(i)).c_str(), pw[i]);
  }
}

void requestPortal() {
  prefs.putBool("portal", true);
  ESP.restart();
}

bool waitWifi(uint32_t ms) {
  for (uint32_t t = millis(); millis() - t < ms; delay(20)) {
    M5.update();
    static uint32_t f = 0;
    if (millis() - f > 150) { f = millis(); bootScreen(0); }
    if (M5.BtnB.pressedFor(3000)) requestPortal();
    if (WiFi.status() == WL_CONNECTED) return true;
  }
  return false;
}

void showCode(const char* hint) {
  char c[5];
  snprintf(c, sizeof(c), "%04d", share::code());
  int W = cv.width(), H = cv.height();
  cv.fillScreen(0x0010);
  cv.setTextColor(TFT_WHITE);
  cv.setTextDatum(middle_center);
  if (H >= 120) cv.setFont(&fonts::Font2); else cv.setFont(&fonts::Font0);
  cv.setTextSize(1);
  cv.drawString("Same code on both sticks?", W / 2, H * 0.12);
  cv.drawString(hint, W / 2, H * 0.88);
  cv.setFont(&fonts::Font7);
  cv.setTextSize(H >= 120 ? 1.2f : 0.8f);
  cv.drawString(c, W / 2, H * 0.5);
  cv.setTextSize(1);
  pushPlain();
}

// Setup mode: scan the QR code and the page opens by itself. Ends in a restart.
void runPortal(const String& ap) {
  String pass = String(10000000 + esp_random() % 90000000);  // shown on screen only
  bool haveSaved = saved('s', 0).length();
  message("TallyStick", "Looking for WiFi...", "", "");
  inPortal = true;
  scanNets();
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(ap.c_str(), pass.c_str());
  delay(100);
  DNSServer dns;
  dns.start(53, "*", WiFi.softAPIP());
  web.on("/", HTTP_GET, handleWifi);
  web.on("/wifi", HTTP_GET, handleWifi);
  web.on("/qr.js", HTTP_GET, handleQrJs);
  web.on("/wifi", HTTP_POST, handleJoin);
  web.onNotFound([]() {  // makes phones pop the page up
    web.sendHeader("Location", "http://192.168.4.1/");
    web.send(302, "text/plain", "");
  });
  web.begin();
  Serial.println("[wifi] setup portal open");

  int H = cv.height(), q = H - 8, y = 4;
  cv.fillScreen(0x0010);
  cv.setTextColor(TFT_WHITE);
  cv.setTextDatum(top_left);
  if (H >= 120) cv.setFont(&fonts::Font2); else cv.setFont(&fonts::Font0);
  for (auto& l : {String("Scan to join"), ap, String("Password:"), pass, String("then open"), String("192.168.4.1")}) {
    cv.drawString(l, 3, y);
    y += H / 6 - 1;
  }
  cv.fillRect(cv.width() - q - 6, 2, q + 4, q + 4, TFT_WHITE);
  cv.qrcode("WIFI:T:WPA;S:" + ap + ";P:" + pass + ";;", cv.width() - q - 4, 4, q);
  pushPlain();

  // Also look for a stick that is sharing its WiFi, unless a phone is using this one.
  uint32_t idle = millis(), hopAt = 0, burst = millis();
  bool codeShown = false;
  share::listen();
  for (;;) {
    share::loop();
    share::Wifi w;
    if (share::received(w)) {
      prefs.putString("trys", w.ssid);
      prefs.putString("tryp", w.pass);
      prefs.putBool("tryPortal", true);
      if (!prefs.isKey("cam")) prefs.putUChar("cam", w.cam % 8 + 1);  // a new stick takes the next camera
      Serial.printf("[share] received WiFi %s\n", w.ssid);
      message("WiFi received", w.ssid, "", "Restarting...");
      delay(1200);
      ESP.restart();
    }
    if (share::code() >= 0) {
      if (!codeShown) { codeShown = true; Serial.printf("[share] code %04d\n", share::code()); showCode("Check the other stick"); }
      idle = millis();
    } else if (codeShown) ESP.restart();
    else if (!WiFi.softAPgetStationNum() && millis() - burst < 4000) {
      if (millis() - hopAt > 150) { hopAt = millis(); share::hop(); }
    } else if (millis() - burst > 10000) burst = millis();
    dns.processNextRequest();
    web.handleClient();
    if (WiFi.softAPgetStationNum()) idle = millis();
    if (haveSaved && millis() - idle > 300000) ESP.restart();  // nobody came: back to normal
    delay(2);
  }
}

void startWifi(bool forcePortal) {
  uint8_t m[6];
  WiFi.mode(WIFI_STA);
  esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N);  // remembered by the chip, so always set
  WiFi.macAddress(m);
  char id[5];
  snprintf(id, sizeof(id), "%02x%02x", m[4], m[5]);
  host = String("tallystick-") + id;
  WiFi.setHostname(host.c_str());

  wifi_config_t wc = {};
  esp_wifi_get_config(WIFI_IF_STA, &wc);
  if (forcePortal || (!wc.sta.ssid[0] && !saved('s', 0).length() && !prefs.isKey("trys"))) {
    runPortal("TallyStick-" + String(id));
  } else {
    bootScreen(0);
    bool joined = false;
    if (prefs.isKey("trys")) {  // chosen on the /wifi page; tried once
      String s = prefs.getString("trys"), p = prefs.getString("tryp", "");
      prefs.remove("trys");
      prefs.remove("tryp");
      bool fromPortal = prefs.getBool("tryPortal", false);
      WiFi.begin(s.c_str(), p.c_str());
      joined = waitWifi(20000);
      if (joined) { if (prefs.isKey("wfail")) prefs.remove("wfail"); }
      else {
        Serial.println("[wifi] could not join the new network, going back");
        prefs.putString("wfail", s);
        message("Could not join", s, "Wrong password?", "");
        delay(2500);
        if (fromPortal || !saved('s', 0).length()) requestPortal();
        WiFi.disconnect();
        if (saved('s', 0).length()) WiFi.begin(saved('s', 0).c_str(), saved('p', 0).c_str());
      }
    } else WiFi.begin();  // last network used
    while (!joined && !waitWifi(10000)) {
      Serial.printf("[wifi] not joined (status %d), looking for saved networks\n", (int)WiFi.status());
      WiFi.disconnect();
      int found = WiFi.scanNetworks();
      bool ok = false;
      for (int k = 0; k < MAX_NETS && !ok; k++) {
        String s = saved('s', k);
        for (int i = 0; s.length() && i < found && !ok; i++)
          if (WiFi.SSID(i) == s) {
            WiFi.begin(s.c_str(), saved('p', k).c_str());
            ok = waitWifi(12000);
            break;
          }
      }
      WiFi.scanDelete();
      if (ok) break;
      WiFi.begin();
    }
  }
  rememberNetwork();
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(WIFI_PS_NONE);  // keeps tally delay low
#ifdef TEST_GAPS
  wifi_ap_record_t ap;
  esp_wifi_sta_get_ap_info(&ap);
  Serial.printf("[wifi] 11n %d\n", ap.phy_11n);
#endif
  Serial.printf("[wifi] connected to %s, %s  http://%s.local  gateway %s  bssid %s  %d dBm\n", WiFi.SSID().c_str(),
                WiFi.localIP().toString().c_str(), host.c_str(), WiFi.gatewayIP().toString().c_str(), WiFi.BSSIDstr().c_str(), WiFi.RSSI());
}

void setup() {
  auto c = M5.config();
  c.serial_baudrate = 115200;
  c.internal_spk = false;  // the buzzer is driven directly
  M5.begin(c);
  setCpuFrequencyMhz(80);  // plenty for this; the updater uses 160 while it works
  M5.Display.setRotation(0);
  auto bd = M5.getBoard();
  ledHigh = bd == m5::board_t::board_M5StickCPlus2;
  if (ledHigh) LED_PIN = 19;
  hasLed = ledHigh || bd == m5::board_t::board_M5StickC || bd == m5::board_t::board_M5StickCPlus;
  hasBuzzer = ledHigh || bd == m5::board_t::board_M5StickCPlus;
  if (hasLed) { pinMode(LED_PIN, OUTPUT); setLed(false); }
  cv.setColorDepth(8);  // half the memory of 16; updates need every bit of it
  cv.createSprite(M5.Display.height(), M5.Display.width());
  Serial.printf("\n[tally] board %d, screen %dx%d\n", (int)M5.getBoard(), cv.width(), cv.height());

  prefs.begin("oseetally");
  cfg.cam = constrain(prefs.getUChar("cam", 1), 1, 8);
  cfg.numbering = prefs.getUChar("num", NUM_AUTO);
  cfg.bright = max<int>(prefs.getUChar("bri", 160), MIN_BRIGHT);
  cfg.keys = prefs.getBool("keys", true);
  cfg.ip = prefs.getUInt("ip", 0);
  cfg.dim = prefs.getBool("dim", false);
  cfg.led = prefs.getBool("led", true);
  cfg.flash = prefs.getBool("flash", true);
  cfg.beep = prefs.getBool("beep", false);
  cfg.flip = prefs.getBool("flip", false);
  cfg.eco = prefs.getUChar("eco", 1);
  if (prefs.isKey("name")) prefs.getString("name", cfg.name, sizeof(cfg.name));
  M5.Display.setBrightness(cfg.bright);

  bool portal = prefs.getBool("portal", false);
  if (portal) prefs.putBool("portal", false);
  bootScreen(0);
  startWifi(portal);
  bootScreen(1, WiFi.SSID());

  mtx = xSemaphoreCreateMutex();
  publishCfg();
  MDNS.begin(host.c_str());
  MDNS.addService("http", "tcp", 80);
  static const char* hdrs[] = {"X-Tally"};
  web.collectHeaders(hdrs, 1);
  web.on("/", HTTP_GET, []() { web.send_P(200, "text/html", HOME); });
  web.on("/tally", HTTP_GET, []() { web.send_P(200, "text/html", PHONE); });
  web.on("/style.css", HTTP_GET, []() { web.sendHeader("Cache-Control", "max-age=600"); web.send_P(200, "text/css", CSS); });
  web.on("/favicon.ico", HTTP_GET, []() { web.send(204); });
  web.on("/api/state", HTTP_GET, handleState);
  web.on("/api/config", HTTP_POST, handleConfig);
  web.on("/all", HTTP_GET, []() { web.send_P(200, "text/html", ALL); });
  web.on("/api/lights", HTTP_GET, handleLights);
  web.on("/api/light", HTTP_POST, handleLight);
  web.on("/api/updateall", HTTP_POST, handleUpdateAll);
  web.on("/api/message", HTTP_POST, handleMessage);
  web.on("/api/identify", HTTP_POST, []() {
    if (!allowed()) return;
    if (readStatus().tally == Tally::Live) { web.send(409, "text/plain", "This camera is live, so the light won't flash."); return; }
    identUntil = millis() + 4000;
    web.send(200, "text/plain", "ok");
  });
  web.on("/api/beep", HTTP_POST, []() {
    if (!allowed()) return;
    if (readStatus().tally == Tally::Live) { web.send(409, "text/plain", "This camera is live, so the light won't beep."); return; }
    startBeep();
    web.send(200, "text/plain", "ok");
  });
  web.on("/api/reconnect", HTTP_POST, []() { if (!allowed()) return; reconnect = true; web.send(200, "text/plain", "ok"); });
  web.on("/api/restart", HTTP_POST, []() { if (!allowed()) return; web.send(200, "text/plain", "ok"); restartSoon(); });
  web.on("/api/arm", HTTP_POST, handleArm);
#ifdef TEST_GAPS
  web.on("/api/last", HTTP_POST, []() { IPAddress a; a.fromString(web.arg("ip")); prefs.putUInt("osee", a); web.send(200, "text/plain", "ok"); });
  web.on("/api/mode", HTTP_POST, []() { updater::testMode = web.arg("m").toInt(); updater::testRest = web.arg("r").toInt(); web.send(200, "text/plain", "ok"); });
#endif
  web.on("/api/share", HTTP_POST, []() { if (!allowed()) return; share::offer(cfg.cam); web.send(200, "text/plain", "ok"); });
  web.on("/api/unshare", HTTP_POST, []() { if (!allowed()) return; share::stop(); web.send(200, "text/plain", "ok"); });
  web.on("/api/setup", HTTP_POST, []() {
    if (!allowed()) return;
    if (readStatus().tally == Tally::Live) { web.send(409, "text/plain", "This camera is live. Try when it's off air."); return; }
    web.send(200, "text/plain", "ok");
    delay(300);
    requestPortal();
  });
  web.on("/api/check", HTTP_POST, []() { if (!allowed()) return; updater::check(); web.send(200, "text/plain", "ok"); });
  web.on("/api/update", HTTP_POST, handleUpdateDone, handleUpload);
  web.on("/wifi", HTTP_GET, handleWifi);
  web.on("/qr.js", HTTP_GET, handleQrJs);
  web.on("/wifi", HTTP_POST, handleJoin);
  web.on("/debug", HTTP_GET, handleDebug);
  web.begin();
  updater::begin(FW_VERSION);
  xTaskCreatePinnedToCore(netTask, "net", 8192, nullptr, 2, nullptr, 0);
}

void loop() {
#ifdef TEST_GAPS
  static uint32_t lt = 0, lw = 0, lp = 0;
  if (lt && millis() - lt > lw) lw = millis() - lt;
  lt = millis();
  if (lt - lp > 2000) { if (lw > 150) Serial.printf("[screen] worst wait %lu ms\n", lw); lp = lt; lw = 0; }
#endif
  static uint32_t lastDraw = 0;
  static Status prev;
  M5.update();
  web.handleClient();
  updatePower();
  static uint32_t peerAt = 0;
  if (millis() - peerAt > 40) { peerAt = millis(); peers::loop(myInfo()); }
  uint8_t what, val;
  char text[peers::TEXT];
  if (peers::asked(what, val, text)) {  // from another stick's All lights page
    if (what == peers::SET_CAM && val >= 1 && val <= 8 && val != cfg.cam) {
      cfg.cam = val;
      saveCfg();
      publishCfg();
      redraw = true;
    } else if (what == peers::IDENTIFY && readStatus().tally != Tally::Live) identUntil = millis() + 4000;
    else if (what == peers::UPDATE) wantUpdate();
    else if (what == peers::CHECK) updater::check();
    else if (what == peers::MESSAGE) setNote(val, text);
  }

  if (wantUntil) {
    auto u = updater::info().state;
    if ((int32_t)(millis() - wantUntil) > 0) wantUntil = 0;
    else if (!wantChecked) { updater::check(); wantChecked = true; }  // does nothing if already checking
    else if (u == updater::State::Current || u == updater::State::Failed) wantUntil = 0;
    else if (u == updater::State::Available && ota == Ota::No) {
      ota = Ota::Wait;
      otaOnline = otaRemote = true;
      otaUntil = wantUntil;
      redraw = true;
    }
  }
  // Only a question that is on the screen can be answered.
  Tally tNow = readStatus().tally;
  bool noteUp = note.state == peers::SHOWING;  // a message goes before an update question
  bool asking = ota == Ota::Wait && !noteUp && tNow != Tally::Live && !(otaRemote && tNow == Tally::Preview);
#ifdef TEST_APPROVE
  static uint32_t askAt = 0;
  if (!asking) askAt = 0;
  else if (!askAt) askAt = millis() | 1;
  else if (millis() - askAt > 6000) { ota = Ota::Ok; otaUntil = millis() + 30000; wantUntil = 0; asking = false; }
#endif
  bool declined = false;
  if (asking && M5.BtnB.wasClicked()) {
    ota = Ota::No;
    wantUntil = 0;
    asking = false;
    redraw = declined = true;
  }
  if (ota != Ota::No) {
    if ((int32_t)(millis() - otaUntil) > 0) { ota = Ota::No; redraw = true; }
    else if (asking && M5.BtnA.wasPressed()) { ota = Ota::Ok; otaUntil = millis() + 30000; wantUntil = 0; redraw = true; }
  }
  if (identUntil) {
    if ((int32_t)(millis() - identUntil) > 0) identUntil = 0;
    static uint32_t phase = 0;
    if (phase != millis() / 250 || !identUntil) { phase = millis() / 250; redraw = true; }
  }

  share::loop();
  static share::State lastShare = share::State::Off;
  if (share::state() != lastShare) {
    lastShare = share::state();
    if (share::code() >= 0) Serial.printf("[share] code %04d\n", share::code());
    redraw = true;
  }
  bool confirming = share::state() == share::State::Confirm;
#ifdef TEST_APPROVE
  if (confirming) { delay(2000); share::approve(); }
#endif

  // Hold A to choose the camera, then tap A; saves 3 s after the last tap.
  if (asking) {
  } else if (confirming) {
    if (M5.BtnA.wasPressed() && readStatus().tally != Tally::Live) share::approve();
  } else if (noteUp && !selectUntil && M5.BtnA.wasClicked()) {
    note.state = peers::SEEN;
    pulseAt = 0;
    redraw = true;
  } else if (selectUntil) {
    if (M5.BtnA.wasClicked()) {
      cfg.cam = cfg.cam % 8 + 1;
      selectUntil = millis() + 3000;
      lastDraw = 0;
    } else if ((int32_t)(millis() - selectUntil) > 0) {
      selectUntil = 0;
      saveCfg();
      publishCfg();
      lastDraw = 0;
    }
  } else if (M5.BtnA.wasHold()) {
    selectUntil = millis() + 3000;
    lastDraw = 0;
  }
  if (note.state == peers::SHOWING && millis() - note.at > NOTE_MS) { note.state = peers::MISSED; redraw = true; }
  // Tap B: brightness. Hold B 3 s: WiFi setup.
  if (M5.BtnB.wasClicked() && !declined) {
    cfg.bright = cfg.bright < 100 ? 160 : cfg.bright < 200 ? 255 : 80;
    redraw = true;
    saveCfg();
  }
  if (M5.BtnB.pressedFor(3000)) requestPortal();

  Status s = readStatus();
  watchLive(s);
  pulseLoop();
  beepLoop();
  // Boot screen until the Osee answers. A live camera skips straight to red.
  if (booting) {
    static uint32_t t0 = millis(), upAt = 0;
    if (s.link == Link::Up && !upAt) {
      upAt = millis();
      bootScreen(2, IPAddress(s.ip).toString());
      bootScreen(3, "camera " + String(cfg.cam));
    } else if (!upAt) {
      static uint32_t f = 0;
      if (millis() - f > 150) { f = millis(); bootScreen(1); }
    }
    if (s.tally == Tally::Live || (upAt && millis() - upAt > 900) || (!upAt && millis() - t0 > 20000) || s.link == Link::NoWifi || selectUntil) booting = false;
    redraw = true;
  }
  // Look for a new version shortly after start, then once a day. Installing always needs a button press.
  static uint32_t nextCheck = 30000;
  if ((int32_t)(millis() - nextCheck) > 0 && s.link == Link::Up) {
    nextCheck = millis() + 86400000UL;
    esp_reset_reason_t r = esp_reset_reason();
    bool fault = r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT;
    if (!fault) {  // never risk a restart loop
      updater::check();
    }
  }
  if (ota == Ota::Ok && otaOnline) {
    ota = Ota::No;
    updater::install();
  }
  // Never restart while this camera is on air.
  if (updater::info().state == updater::State::Ready && s.tally != Tally::Live) {
    message("Update installed", "Restarting...", "", "");
    delay(800);
    ESP.restart();
  }

  bool diff = s.link != prev.link || s.tally != prev.tally || s.pgm != prev.pgm || s.pvw != prev.pvw;
  if (diff) {
    if (booting) prev = s;
    static const char* tn[] = {"unknown", "off", "PREVIEW", "LIVE"};
    static const char* ln[] = {"no-wifi", "searching", "connecting", "up"};
    Serial.printf("[tally] %lu cam=%d link=%s pgm=%d pvw=%d -> %s fw=%s\n", millis(), cfg.cam, ln[(int)s.link], s.pgm, s.pvw, tn[(int)s.tally], s.ver);
  }
  static uint32_t lowTick = 0;
  if (lowBatt() && lowTick != millis() / 500) { lowTick = millis() / 500; redraw = true; }
  if (!booting && (diff || redraw || !lastDraw || millis() - lastDraw > 2000)) {
    prev = s;
    redraw = false;
    bool noteNow = note.state == peers::SHOWING && !(confirming && s.tally != Tally::Live);
    if (noteNow) draw(s);
    else if (ota == Ota::Wait && s.tally != Tally::Live && !(otaRemote && s.tally == Tally::Preview))
      message("Install update?", otaOnline ? String("Version ") + updater::info().latest : String("From a file"), "Front button: yes", "Side button: not now");
    else if (confirming && s.tally != Tally::Live) showCode("Yes: press the front button");
    else draw(s);
    lastDraw = millis() | 1;
  }
  delay(eco || updater::busy() ? 15 : 5);
}

// OSEE GoStream network client (TCP 19010). Read-only: only ever sends "get".
// Packet: EB A6 00 | len u16le (JSON+2) | JSON | CRC16-Modbus u16le
#pragma once
#include <Arduino.h>
#include <WiFi.h>

enum class Tally : uint8_t { Unknown, Off, Preview, Live };
enum Numbering : uint8_t { NUM_AUTO = 0, NUM_FROM_1 = 1, NUM_FROM_0 = 2 };

class GoStream {
 public:
  static constexpr uint16_t PORT = 19010;
  static constexpr int USK = 2, DSK = 2, WIN = 8;

  bool connect(IPAddress ip, int timeout = 1500);
  bool adopt(WiFiClient c);  // use an already open connection
  void loop();              // call often while connected
  void setEco(bool e) { eco_ = e; }  // ask less often; the switcher still pushes changes at once
  bool alive() { return up_; }
  bool gotState() const { return pgm_ >= 0 && pvw_ >= 0; }
  void stop();
  Tally tallyFor(int cam, uint8_t numbering, bool useKeys) const;
  bool zeroBased(uint8_t numbering) const { return numbering == NUM_AUTO ? legacy_ : numbering == NUM_FROM_0; }
  int pgm() const { return pgm_; }
  int pvw() const { return pvw_; }
  const String& version() const { return ver_; }

  static bool findOnSubnet(IPAddress& found, volatile bool& abort);  // look for port 19010 on our /24

 private:
  struct Key { bool on = false; int type = 0; int fill[4] = {-1, -1, -1, -1}; };
  void get(const char* id, int index = -1);
  void pollSlow();
  void handle(const uint8_t* p, size_t n);
  bool isCam(int src, int cam, bool zero) const;
  bool contains(int src, int cam, bool zero) const;

  WiFiClient c_;
  bool up_ = false, eco_ = false;
  int pgm_ = -1, pvw_ = -1;
  // Reported by the switcher. Indexes past these return garbage, so never ask for them.
  int nUsk_ = 1, nDsk_ = 1, nWin_ = 0;
  bool trans_ = false, legacy_ = false, known_ = false;
  String ver_;
  Key usk_[USK], dsk_[DSK];
  int win_[WIN], ms_[2];
  bool winOn_[WIN];
  uint32_t lastRx_ = 0, lastFast_ = 0, lastSlow_ = 0, since_ = 0;
  int slow_ = 0;
  uint8_t rx_[4096];
  size_t len_ = 0;
};

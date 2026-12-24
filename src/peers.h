// Sticks on the same network tell each other how they are, for the All lights page.
// Small UDP broadcasts: every 1.5 s, and at once when something changes.
#pragma once
#include <Arduino.h>

namespace peers {
constexpr uint16_t PORT = 19011;
constexpr int MAX = 16;
enum : uint8_t { USB = 1, LOW_BATT = 2, PLUS2 = 4, UPDATING = 8, NEWER = 16, ASKING = 32, FAILED = 64, CHECKING = 128 };
#pragma pack(push, 1)
struct Info {
  char magic[4];
  char host[20], name[17], fw[10];
  uint8_t percent, can;  // both 0 from versions before 1.4.
  // can, bits 0-1: 1 understands UPDATE and CHECK, 2 also MESSAGE. Bits 2-3: MsgState. Bits 4-7: message number.
  uint8_t cam, tally, link, flags;
  int8_t battery, rssi;
};
#pragma pack(pop)
struct Peer { Info i; uint32_t ip = 0, seen = 0; };

void loop(const Info& me);             // call often, only while on WiFi
const Peer* list(int& n);              // others heard since start, newest data
enum : uint8_t { SET_CAM = 1, IDENTIFY = 2, UPDATE = 3, CHECK = 4, MESSAGE = 5 };
enum MsgState : uint8_t { NONE = 0, SHOWING = 1, SEEN = 2, MISSED = 3 };
constexpr int TEXT = 41;  // 40 characters
bool send(const String& host, uint8_t what, uint8_t val, const char* text = nullptr);  // repeats until that stick confirms
bool asked(uint8_t& what, uint8_t& val, char* text);  // a request for this stick; text holds TEXT bytes
}  // namespace peers

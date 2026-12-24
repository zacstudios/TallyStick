// Passes WiFi details from a stick that is set up to one that isn't, over ESP-NOW.
// ECDH key exchange; both screens show a 4-digit code and a person approves it.
#pragma once
#include <Arduino.h>

namespace share {
enum class State : uint8_t { Off, Waiting, Confirm, Sent, Failed };
struct Wifi { char ssid[33]; char pass[65]; uint8_t cam; };

// Giving side (connected to WiFi)
void offer(uint8_t cam);     // start a 3 minute window
void approve();              // the codes match: send
void stop();
// Receiving side (in setup mode, not connected)
void listen();
void hop();                  // try the next channel; call about every 150 ms until found
bool received(Wifi& w);      // true once details have arrived

void loop();
State state();
int code();                  // 4 digits, or -1
}  // namespace share

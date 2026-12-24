// Updates from GitHub releases. Checks and downloads in the background so tally keeps running.
#pragma once
#include <Arduino.h>

namespace updater {
enum class State : uint8_t { Idle, Checking, Current, Available, Installing, Ready, Failed };
struct Info {
  State state = State::Idle;
  uint8_t percent = 0;
  char latest[16] = "";
  char error[48] = "";
};
void begin(const char* currentVersion);
void check();    // ask GitHub for the newest version
#ifdef TEST_GAPS
extern int testMode, testRest;
#endif
void install();  // download the version found by check(); ends in Ready or Failed
Info info();
bool busy();
}  // namespace updater

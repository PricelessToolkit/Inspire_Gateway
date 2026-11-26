#pragma once
#include <stdint.h>

namespace Gdansk {
enum Command : uint8_t { On, Off, BrightUp, BrightDown, Warm, Cold, Default, Other };
constexpr unsigned CommandCount = Other;
extern const char *const names[CommandCount + 1];
struct Fields {
  uint32_t prefix;
  uint16_t action, remaining, check, receivedCrc, calculatedCrc;
  uint8_t counter;
  Command command;
  bool valid() const { return receivedCrc == calculatedCrc; }
};
Fields decode(const uint8_t address[5], const uint8_t payload[12]);
}

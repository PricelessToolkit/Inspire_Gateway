#include "profiles.h"

namespace Learning {
bool Record::valid() const {
  if ((version != GdanskV1 && !isLong()) || !mask || (mask >> Gdansk::CommandCount))
    return false;
  if (isLong() && memcmp(address, LongFrame::Address, 5)) return false;
  for (unsigned i = 0; i < Gdansk::CommandCount; ++i) {
    if (!has(Command(i))) continue;
    if (isLong()) {
      if (longCommand(packets[i]) != i) return false;
      continue;
    }
    const auto frame = Gdansk::decode(address, packets[i]);
    if (!frame.valid() || frame.command != i || memcmp(prefix, packets[i], 4))
      return false;
  }
  return true;
}

bool Profile::accept(Command command, uint8_t counter, uint32_t now) {
  // A native 501-frame burst lasts 1.96 s. Loss can split it into UART bursts.
  // The countdown and CRC change within a press. Counters need only be equal.
  const bool duplicate = command == lastCommand && counter == lastCounter &&
                         uint32_t(now - lastSeen) < 2200;
  lastSeen = now;
  lastCounter = counter;
  lastCommand = command;
  return !duplicate;
}
}

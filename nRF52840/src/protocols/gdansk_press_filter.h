#pragma once
#include "gdansk_wire.h"

namespace Gdansk {
// The existing RX line at a silence boundary is also useful for malformed
// packet diagnostics. Inside that burst forward each new, CRC-valid press.
class PressFilter {
 public:
  bool forward(const uint8_t address[5], const uint8_t *payload, unsigned length,
               unsigned s1, bool firstInBurst, uint32_t nowUs) {
    if (length != 12 || s1 != 5) return firstInBurst;
    const uint16_t received = (uint16_t(payload[10]) << 8) | payload[11];
    if (received != protocolCrc(address, payload)) return firstInBurst;

    const uint32_t prefix = getBitsMsb(payload, 0, 32);
    const uint32_t actionAndCounter = getBitsMsb(payload, 32, 21);
    for (auto &p : recent) {
      if (p.valid && p.prefix == prefix && p.actionAndCounter == actionAndCounter) {
        const bool duplicate = uint32_t(nowUs - p.lastUs) < 2200000;
        p.lastUs = nowUs;
        return firstInBurst || !duplicate;
      }
    }
    recent[next] = {prefix, actionAndCounter, nowUs, true};
    next = (next + 1) % (sizeof(recent) / sizeof(recent[0]));
    return true;
  }

 private:
  struct Press {
    uint32_t prefix, actionAndCounter, lastUs;
    bool valid;
  };
  Press recent[16]{};
  unsigned next = 0;
};
} // namespace Gdansk

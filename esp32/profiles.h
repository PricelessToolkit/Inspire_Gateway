#pragma once
#include "gdansk.h"
#include "../nRF52840/src/protocols/long_frame_actions.h"
#include <string.h>

namespace Learning {
using Gdansk::Command;

// Format 1 is the original Gdansk layout. Format 2 stores the known long-frame
// codebook's eight-byte fingerprints in the same slots (remaining bytes zero).
enum RecordFormat : uint8_t { GdanskV1 = 1, LongFrameV1 = 2 };
inline Command longCommand(const uint8_t payload[8]) {
  static constexpr Command commands[] = {Gdansk::On, Gdansk::Off, Gdansk::BrightUp,
      Gdansk::BrightDown, Gdansk::Warm, Gdansk::Cold, Gdansk::Default};
  const int i = LongFrame::actionIndex(payload);
  return i < 0 ? Gdansk::Other : commands[i];
}

// Byte-only, versioned NVS record. Fixed width across compiler versions.
struct Record {
  uint8_t version, mask, address[5], prefix[4], packets[Gdansk::CommandCount][12];
  bool has(Command c) const { return c < Gdansk::Other && (mask & (1u << c)); }
  bool isLong() const { return version == LongFrameV1; }
  unsigned payloadSize() const { return isLong() ? 8 : 12; }
  bool matches(RecordFormat format, const uint8_t addr[5], const uint8_t *payload) const {
    return version == format && !memcmp(address, addr, 5) &&
           (isLong() || !memcmp(prefix, payload, 4));
  }
  bool valid() const;
};
static_assert(sizeof(Record) == 95, "NVS format v1");

struct Profile {
  Record record{};
  bool occupied = false; // Includes unreadable slots, to avoid overwriting them.
  bool discoveryPending = false, statePending = false;
  Command power = Gdansk::Other;
  Command lastCommand = Gdansk::Other;
  uint8_t lastCounter = 0;
  uint32_t lastSeen = 0;
  int rssi = 0;
  bool accept(Command command, uint8_t counter, uint32_t now);
};
struct Window {
  bool enabled = false;
  uint32_t start = 0;
  void set(bool on, uint32_t now) {
    if (on && !enabled) start = now;
    enabled = on;
  }
  bool expire(uint32_t now) {
    if (!enabled || uint32_t(now - start) < 300000) return false;
    enabled = false;
    return true;
  }
};
constexpr unsigned Capacity = 16;
extern Profile profiles[Capacity];
void begin();
Profile *observeLong(const uint8_t addr[5], const uint8_t payload[8], bool learning, int rssi, uint32_t now);
Profile *observe(const uint8_t addr[5], const uint8_t payload[12],
                 const Gdansk::Fields &frame, bool learning, int rssi, uint32_t now);
}

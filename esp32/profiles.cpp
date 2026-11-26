#include <Preferences.h>
#include "profiles.h"

namespace Learning {
Profile profiles[Capacity];
static Preferences store;
static bool ready;

static void slotKey(unsigned i, char (&key)[8]) {
  snprintf(key, sizeof(key), "p%u", i);
}

void begin() {
  ready = store.begin("inspire_rf", false);
  if (!ready && Serial) Serial.println("RF profile storage unavailable");
  if (!ready) return;
  for (unsigned i = 0; i < Capacity; ++i) {
    char key[8];
    slotKey(i, key);
    if (!store.isKey(key)) continue;
    auto &p = profiles[i];
    p.occupied = true;
    Record r{};
    if (store.getBytes(key, &r, sizeof(r)) == sizeof(r) && r.valid())
      p.record = r;
    else if (Serial) Serial.printf("Skipped invalid RF profile slot %u\n", i);
  }
}

static Profile *recordPress(RecordFormat format, const uint8_t addr[5], const uint8_t *payload,
                            Command command, uint8_t counter, bool learning, int rssi, uint32_t now) {
  Profile *p = nullptr;
  Profile *empty = nullptr;
  for (auto &slot : profiles) {
    if (slot.record.mask && slot.record.matches(format, addr, payload)) { p = &slot; break; }
    if (!slot.occupied && !empty) empty = &slot;
  }
  if (!p && learning && ready) p = empty;
  if (!p) return nullptr;

  if (learning && !p->record.has(command)) {
    Record next = p->record;
    next.version = format;
    memcpy(next.address, addr, 5);
    if (!next.isLong()) memcpy(next.prefix, payload, 4);
    next.mask |= 1u << command;
    memcpy(next.packets[command], payload, next.payloadSize());
    char key[8];
    slotKey(p - profiles, key);
    if (store.putBytes(key, &next, sizeof(next)) == sizeof(next)) {
      p->record = next;
      p->occupied = true;
      p->discoveryPending = true;
    } else {
      if (Serial) Serial.println("RF profile save failed");
      if (!p->record.mask) return nullptr;
    }
  }
  if (format == GdanskV1 && !p->accept(command, counter, now)) return nullptr;
  // The long-frame modem sends one UART line per action/burst. It has no counter.
  p->lastCommand = command;
  p->rssi = rssi;
  if (command == Gdansk::On || command == Gdansk::Off) p->power = command;
  p->statePending = true;
  return p;
}

Profile *observe(const uint8_t addr[5], const uint8_t payload[12],
                 const Gdansk::Fields &f, bool learning, int rssi, uint32_t now) {
  if (!f.valid() || f.command == Gdansk::Other) return nullptr;
  return recordPress(GdanskV1, addr, payload, f.command, f.counter, learning, rssi, now);
}

Profile *observeLong(const uint8_t addr[5], const uint8_t payload[8],
                     bool learning, int rssi, uint32_t now) {
  const Command command = longCommand(payload);
  if (command == Gdansk::Other || memcmp(addr, LongFrame::Address, 5)) return nullptr;
  return recordPress(LongFrameV1, addr, payload, command, 0, learning, rssi, now);
}
}

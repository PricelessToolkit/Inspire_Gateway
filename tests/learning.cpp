// Run from the repository root (command in esp32/README.md).
#include "profiles.h"
#include "Preferences.h"
#include <array>
#include <cassert>
#include <fstream>
#include <regex>

int main() {
  using namespace Learning;
  const uint8_t address[] = {0x55, 0xE9, 0x64, 0x99, 0xB5};
  std::ifstream captures("REMOTE_COMMANDS.md");
  std::regex pattern("gdansk_inspire address=55E96499B5 repeat=50 payload=([0-9A-F]{24})");
  std::string line;
  uint32_t now = 1;
  unsigned seen = 0;
  begin();
  for (std::smatch m; std::getline(captures, line);) {
    if (!std::regex_search(line, m, pattern)) continue;
    std::array<uint8_t, 12> packet{};
    auto data = m[1].str();
    for (unsigned i = 0; i < packet.size(); ++i)
      packet[i] = std::stoul(data.substr(2 * i, 2), nullptr, 16);
    const auto f = Gdansk::decode(address, packet.data());
    assert(f.valid() && f.command != Gdansk::Other);
    assert(f.prefix == (seen < 7 ? 0x9A62EB6Fu : 0x9A65E36Fu));
    ++seen;
    if (seen == 1) {
      assert(!observe(address, packet.data(), f, false, -51, now));
      Preferences::failWrite = true;
      assert(!observe(address, packet.data(), f, true, -51, now));
      Preferences::failWrite = false;
    }
    auto p = observe(address, packet.data(), f, true, -52, now++);
    assert(p && p == &profiles[seen <= 7 ? 0 : 1]);
    assert(p->record.has(f.command) && p->record.valid());
    assert(!memcmp(p->record.packets[f.command], packet.data(), packet.size()));
    assert(!observe(address, packet.data(), f, true, -52, now++));
    packet.back() ^= 1;
    auto bad = Gdansk::decode(address, packet.data());
    assert(!bad.valid() && !observe(address, packet.data(), bad, true, -51, now++));
  }
  assert(seen == 12 && Preferences::records.size() == 2);
  for (auto &p : profiles) p = {};
  begin();
  assert(profiles[0].record.mask == 0x7f);
  assert(profiles[1].record.mask == 0x2f);
  // The documented long-frame codebook shares one logical profile and coexists
  // with format-1 Gdansk NVS records. A fingerprint alone is not a remote ID.
  const uint8_t unknown[8]{};
  assert(!observeLong(LongFrame::Address, unknown, true, -50, now));
  assert(!observeLong(address, LongFrame::Fingerprints[0], true, -50, now));
  assert(!observeLong(LongFrame::Address, LongFrame::Fingerprints[0], false, -50, now));
  for (unsigned i = 0; i < Gdansk::CommandCount; ++i) {
    auto *found = observeLong(LongFrame::Address, LongFrame::Fingerprints[i], true, -48, now++);
    assert(found == &profiles[2] && found->record.has(Gdansk::Command(i)));
    assert(found->record.valid() && found->record.payloadSize() == 8);
  }
  for (auto &slot : profiles) slot = {};
  begin();
  assert(profiles[2].record.isLong() && profiles[2].record.mask == 0x7f);
  assert(profiles[0].record.mask == 0x7f && !profiles[0].record.isLong());
  assert(observeLong(LongFrame::Address, LongFrame::Fingerprints[1], false, -45, now) == &profiles[2]);
  assert(profiles[2].power == Gdansk::Off);
  auto &p = profiles[0];
  const auto &off = p.record.packets[Gdansk::Off];
  auto f = Gdansk::decode(address, off);
  assert(observe(address, off, f, false, -69, now) == &p);
  assert(p.power == Gdansk::Off && p.rssi == -69);

  // Simulate an interrupted 1.95-second burst straddling millis() wrap.
  uint32_t start = UINT32_MAX - 1000;
  assert(p.accept(Gdansk::On, 255, start));
  assert(!p.accept(Gdansk::On, 255, start + 1950));
  assert(p.accept(Gdansk::On, 0, start + 1960));
  assert(p.accept(Gdansk::On, 0, start + 5000));
  assert(p.accept(Gdansk::Off, 0, start + 5001));
  Window window;
  assert(!window.enabled);
  window.set(true, start);
  window.set(true, start + 100);
  assert(!window.expire(start + 299999));
  assert(window.expire(start + 300000) && !window.enabled);
  Preferences::records["p0"].back() ^= 1;
  for (auto &slot : profiles) slot = {};
  begin();
  assert(profiles[0].occupied && !profiles[0].record.mask);
  assert(profiles[1].record.valid());
  puts("Passed capture, storage, deduplication, rollover and timeout checks.");
}

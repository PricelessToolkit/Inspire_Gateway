// Host regression for the modem UART gate. Payloads are repository captures.
#include "../nRF52840/src/protocols/gdansk_press_filter.h"
#include "../nRF52840/src/protocols/long_frame_press_filter.h"
#include <cassert>
#include <initializer_list>

int main() {
  const uint8_t address[] = {0x55,0xE9,0x64,0x99,0xB5};
  uint8_t on[] = {0x9A,0x62,0xEB,0x6F,0x8D,0x8D,0xA8,0x0F,0xA1,0x82,0x7D,0x58};
  uint8_t off[] = {0x9A,0x62,0xEB,0x6F,0x8D,0x95,0xB0,0x0F,0xA1,0x81,0xD5,0x28};
  uint8_t other[] = {0x9A,0x65,0xE3,0x6F,0x8D,0x8E,0x78,0x0F,0xA5,0x5B,0x02,0x68};
  Gdansk::PressFilter filter;
  uint32_t t = UINT32_MAX - 6000;
  auto forward = [&](const uint8_t *p, bool gap = false) {
    t += 3906;
    return filter.forward(address, p, 12, 5, gap, t);
  };
  on[11] ^= 1;
  assert(forward(on, true)); // Raw diagnostic for the first, corrupt packet.
  assert(!forward(on));
  on[11] ^= 1;
  assert(forward(on)); // First valid copy, including across micros() wrap.
  assert(!forward(on));
  assert(forward(off)); // Rapid change without RF silence.
  assert(forward(other)); // Two transmitters on the same RF address.
  assert(!forward(off));

  // Same button, new press counter. Counter rollover is accepted immediately.
  for (uint8_t counter : {255, 0}) {
    on[5] = (on[5] & 0xF8) | (counter >> 5);
    on[6] = (on[6] & 7) | uint8_t(counter << 3);
    uint16_t crc = Gdansk::protocolCrc(address, on);
    on[10] = crc >> 8;
    on[11] = crc;
    assert(forward(on));
    on[8] ^= 8; // Change the burst countdown, preserving the press identity.
    crc = Gdansk::protocolCrc(address, on);
    on[10] = crc >> 8;
    on[11] = crc;
    assert(!forward(on));
  }

  LongFrame::PressFilter longPress;
  const auto &up = LongFrame::Fingerprints[2];
  const auto &down = LongFrame::Fingerprints[3];
  uint32_t us = UINT32_MAX - 30000;
  assert(longPress.forward(up, true, us));
  us += 97000;
  assert(!longPress.forward(up, true, us)); // Second group of the same tap.
  us += 16000;
  assert(longPress.forward(down, false, us)); // Changed action while scanning.
  us += 3406;
  assert(!longPress.forward(down, false, us));
  us += 151000;
  assert(longPress.forward(down, true, us)); // Separate tap on the same button.
}

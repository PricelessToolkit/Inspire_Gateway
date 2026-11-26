#include "gdansk.h"
#include "../nRF52840/src/protocols/gdansk_wire.h"

namespace Gdansk {
const char *const names[CommandCount + 1] = {
  "ON", "OFF", "BRIGHT_UP", "BRIGHT_DOWN", "WARM", "COLD", "DEFAULT", "OTHER"
};

Fields decode(const uint8_t address[5], const uint8_t payload[12]) {
  Fields f{};
  f.prefix = getBitsMsb(payload, 0, 32);
  f.action = getBitsMsb(payload, 32, 13);
  f.command = f.action >= 0x11B1 && f.action <= 0x11B6
                  ? Command(f.action - 0x11B1)
                  : (f.action == 0x11BD ? Default : Other);
  f.counter = getBitsMsb(payload, 45, 8);
  f.remaining = getBitsMsb(payload, 56, 13);
  f.check = getBitsMsb(payload, 69, 11);
  f.receivedCrc = uint16_t(payload[10] << 8) | payload[11];
  f.calculatedCrc = protocolCrc(address, payload);
  return f;
}
} // namespace Gdansk

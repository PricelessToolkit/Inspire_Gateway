#pragma once
#include <stddef.h>
#include <stdint.h>

// Wire primitives shared by the modem press filter and the ESP32 decoder.
namespace Gdansk {
inline uint32_t getBitsMsb(const uint8_t *bytes, unsigned offset, unsigned count) {
  uint32_t result = 0;
  for (unsigned index = 0; index < count; ++index) {
    const unsigned bit = offset + index;
    result = (result << 1) |
             ((bytes[bit / 8] >> (7 - (bit % 8))) & 1U);
  }
  return result;
}

inline uint16_t crcFeedBit(uint16_t crc, uint8_t bit) {
  const bool feedback = ((crc >> 15) & 1U) ^ (bit & 1U);
  crc = uint16_t(crc << 1);
  if (feedback) crc ^= 0x1021;
  return crc;
}

inline uint16_t protocolCrc(const uint8_t address[5], const uint8_t payload[10]) {
  uint16_t crc = 0xFFFF;
  for (size_t byte = 0; byte < 5; ++byte)
    for (int bit = 7; bit >= 0; --bit)
      crc = crcFeedBit(crc, (address[byte] >> bit) & 1U);

  // PCF: length=12, PID=2, NO_ACK=1 -> 001100101.
  constexpr uint16_t pcf = 0b001100101;
  for (int bit = 8; bit >= 0; --bit)
    crc = crcFeedBit(crc, (pcf >> bit) & 1U);

  for (size_t byte = 0; byte < 10; ++byte)
    for (int bit = 7; bit >= 0; --bit)
      crc = crcFeedBit(crc, (payload[byte] >> bit) & 1U);
  return crc ^ 0xB294;
}

} // namespace Gdansk

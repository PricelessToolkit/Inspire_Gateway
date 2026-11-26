#pragma once
#include <Arduino.h>
#include <PubSubClient.h>
#include "profiles.h"

namespace HomeAssistant {
using Transmit = bool (*)(const char *protocol, const char *address, int repeats,
                          const char *payload, String &message);
void begin(PubSubClient &client, Transmit transmit);
bool connected();
void message(const char *topic, const uint8_t *input, size_t size);
void sampleRf(int rssi);
void receive(const uint8_t address[5], const uint8_t packet[12],
             const Gdansk::Fields &frame, int rssi);
void receiveLong(const uint8_t address[5], const uint8_t packet[8], int rssi);
bool scanRequested();
void tick();
}

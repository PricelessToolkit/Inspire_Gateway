#include "home_assistant.h"
#include "config.h"
#include <ArduinoJson.h>
#include <WiFi.h>
#include <esp_timer.h>

namespace HomeAssistant {
using namespace GatewayConfig;
using Learning::Profile;
using Gdansk::Command;
static PubSubClient *bus;
static Transmit sendRf;
static String gateway, base;
static Learning::Window window;
static bool gatewayPending, diagnosticsPending, learningPending, legacyPending;
static bool hasRf;
static int lastRf;
static uint32_t lastDiagnostics;
static bool subscribed[Learning::Capacity];

static String hex(const uint8_t *bytes, size_t length) {
  char buf[25];
  for (size_t i = 0; i < length; ++i) snprintf(buf + i * 2, 3, "%02X", bytes[i]);
  return String(buf);
}

static String profileKey(const Profile &p) {
  if (p.record.isLong()) return "2ano4_" + hex(p.record.address, 5);
  return "gdansk_" + hex(p.record.address, 5) + "_" + hex(p.record.prefix, 4);
}

void begin(PubSubClient &client, Transmit transmit) {
  bus = &client;
  sendRf = transmit;
  String mac = WiFi.macAddress();
  mac.replace(":", "");
  gateway = String(HA_DEVICE_ID) + "_" + mac;
  base = String("inspire-gateway/") + mac;
  Learning::begin();
}

static void refresh() {
  gatewayPending = diagnosticsPending = learningPending = true;
  for (auto &p : Learning::profiles) {
    if (p.record.mask) p.discoveryPending = p.statePending = true;
  }
}

// PubSubClient does not expose the MQTT RETAIN flag. Clear the retained
// command before subscribing on a clean session (TCP preserves ordering).
static bool subscribeCommand(const String &topic) {
  return bus->publish(topic.c_str(), "", true) && bus->subscribe(topic.c_str());
}

bool connected() {
  memset(subscribed, 0, sizeof(subscribed));
  refresh();
  return subscribeCommand(base + "/learning/set") && bus->subscribe(HA_STATUS_TOPIC)
      && bus->subscribe(HA_DEVICE_DISCOVERY_TOPIC);
}

static bool publishConfig(const String &id, JsonDocument &doc) {
  const String topic = String("homeassistant/device/") + id + "/config";
  String body;
  if (doc.overflowed() || !body.reserve(measureJson(doc)) ||
      serializeJson(doc, body) != measureJson(doc)) return false;
  return bus->publish(topic.c_str(), reinterpret_cast<const uint8_t *>(body.c_str()),
                      body.length(), true);
}

static void metadata(JsonDocument &doc, const String &id, const String &name) {
  JsonObject device = doc["device"].to<JsonObject>();
  device["identifiers"].to<JsonArray>().add(id);
  device["name"] = name;
  doc["origin"]["name"] = DEVICE_MANUFACTURER;
  doc["origin"]["sw_version"] = FIRMWARE_VERSION;
  doc["availability_topic"] = MQTT_AVAILABILITY_TOPIC;
}

static JsonObject entity(JsonObject components, const String &id, const char *key,
                         const char *platform, const char *name) {
  auto e = components[key].to<JsonObject>();
  e["platform"] = platform;
  e["unique_id"] = id + "_" + key;
  e["name"] = name;
  return e;
}

struct Sensor {
  const char *key, *name, *unit, *deviceClass;
};

static bool gatewayConfig() {
  JsonDocument doc;
  metadata(doc, gateway, DEVICE_NAME);
  auto device = doc["device"].as<JsonObject>();
  device["manufacturer"] = DEVICE_MANUFACTURER;
  device["model"] = DEVICE_MODEL;
  device["sw_version"] = FIRMWARE_VERSION;
  device["configuration_url"] = "http://" + WiFi.localIP().toString() + "/";
  auto connection = device["connections"].to<JsonArray>().add<JsonArray>();
  connection.add("mac");
  connection.add(WiFi.macAddress());
  auto c = doc["components"].to<JsonObject>();
  auto sw = entity(c, gateway, "learning", "switch", "RF Learning");
  sw["command_topic"] = base + "/learning/set";
  sw["state_topic"] = base + "/learning";
  sw["entity_category"] = "config";

  static const Sensor diagnostics[] = {
    {"ip", "IP address", nullptr, nullptr},
    {"wifi_rssi", "Wi-Fi RSSI", "dBm", "signal_strength"},
    {"rf_rssi", "Last RF RSSI", "dBm", "signal_strength"},
    {"uptime", "Uptime", "s", "duration"}, {"heap", "Free heap", "B", "data_size"},
    {"devices", "Discovered device count", nullptr, nullptr},
    {"commands", "Learned command count", nullptr, nullptr}
  };
  for (auto &s : diagnostics) {
    auto e = entity(c, gateway, s.key, "sensor", s.name);
    e["entity_category"] = "diagnostic";
    e["state_topic"] = base + "/diagnostics";
    e["value_template"] = String("{{ value_json.") + s.key + " }}";
    if (s.unit) e["unit_of_measurement"] = s.unit;
    if (s.deviceClass) e["device_class"] = s.deviceClass;
  }
  // Keep the existing raw packet inspection sensors on the gateway.
  static const char *const fields[][2] = {
    {"address","Address"}, {"protocol","Protocol"}, {"payload","Payload"},
    {"length","Payload Length"}, {"protocol_valid","Protocol Valid"}, {"prefix","Prefix"},
    {"action","Action"}, {"button","Button"}, {"counter","Counter"},
    {"remaining","Remote Packet Count"}, {"check","Check"},
    {"crc_received","Received CRC"}, {"crc_calculated","Calculated CRC"}
  };
  for (auto &field : fields) {
    String key = String("rx_") + field[0];
    auto e = entity(c, gateway, key.c_str(), "sensor", field[1]);
    e["state_topic"] = MQTT_RX_TOPIC;
    e["value_template"] = String("{{ value_json.") + field[0] + " | default(none) }}";
  }
  return publishConfig(gateway, doc);
}

static bool profileConfig(Profile &p) {
  const String key = profileKey(p), id = gateway + "_" + key;
  const String root = base + "/" + key;
  JsonDocument doc;
  const String name = p.record.isLong() ? String("Inspire 2ANO4") : "Inspire " + hex(p.record.prefix, 4);
  metadata(doc, id, name);
  doc["device"]["via_device"] = gateway;
  doc["device"]["model"] = p.record.isLong() ? LongFrame::Protocol : "Gdansk RF profile";
  auto c = doc["components"].to<JsonObject>();
  auto event = entity(c, id, "remote", "event", "Remote");
  event["state_topic"] = root + "/event";
  auto types = event["event_types"].to<JsonArray>();
  for (unsigned i = 0; i < Gdansk::CommandCount; ++i) types.add(Gdansk::names[i]);

  auto rssi = entity(c, id, "rssi", "sensor", "RF RSSI");
  rssi["state_topic"] = root + "/rssi";
  rssi["entity_category"] = "diagnostic";
  rssi["unit_of_measurement"] = "dBm";
  rssi["device_class"] = "signal_strength";
  if (p.record.has(Gdansk::On) && p.record.has(Gdansk::Off)) {
    auto light = entity(c, id, "power", "light", "Light (estimated)");
    light["command_topic"] = root + "/set";
    light["state_topic"] = root + "/power";
    light["optimistic"] = false;
  }
  static const char *const buttons[] = {
    "Brightness +", "Brightness -", "Warmer", "Colder", "Default"
  };
  for (unsigned i = Gdansk::BrightUp; i < Gdansk::CommandCount; ++i) {
    if (!p.record.has(Command(i))) continue;
    auto e = entity(c, id, Gdansk::names[i], "button", buttons[i-Gdansk::BrightUp]);
    e["command_topic"] = root + "/set";
    e["payload_press"] = Gdansk::names[i];
  }
  return publishConfig(id, doc);
}

static bool configureProfile(Profile &p, const String &root) {
  const unsigned i = &p - Learning::profiles;
  if (!subscribed[i]) subscribed[i] = subscribeCommand(root + "/set");
  if (!subscribed[i]) return false;
  if (p.discoveryPending && profileConfig(p)) p.discoveryPending = false;
  return !p.discoveryPending;
}

static bool equals(const uint8_t *input, size_t size, const char *value) {
  return strlen(value) == size && !memcmp(input, value, size);
}

void message(const char *topic, const uint8_t *input, size_t size) {
  if (!strcmp(topic, HA_STATUS_TOPIC)) {
    if (equals(input, size, "online")) refresh();
    return;
  }
  if (!strcmp(topic, HA_DEVICE_DISCOVERY_TOPIC)) {
    // Only retire the old shared discovery document for this raw RX feed.
    JsonDocument legacy;
    if (size && !deserializeJson(legacy, input, size) &&
        legacy["device"]["identifiers"][0] == HA_DEVICE_ID &&
        legacy["components"]["rx_address"]["state_topic"] == MQTT_RX_TOPIC)
      legacyPending = true;
    return;
  }
  if (base + "/learning/set" == topic) {
    if (equals(input, size, "ON")) window.set(true, millis());
    else if (equals(input, size, "OFF")) window.set(false, millis());
    learningPending = true;
    return;
  }
  for (auto &p : Learning::profiles) {
    if (!p.record.mask || base + "/" + profileKey(p) + "/set" != topic) continue;
    for (unsigned i = 0; i < Gdansk::CommandCount; ++i) {
      if (!p.record.has(Command(i)) || !equals(input, size, Gdansk::names[i])) continue;
      const bool power = i == Gdansk::On || i == Gdansk::Off;
      if (power && !(p.record.has(Gdansk::On) && p.record.has(Gdansk::Off))) return;
      String reason;
      const char *protocol = p.record.isLong() ? LongFrame::Protocol : "gdansk_inspire";
      if (sendRf(protocol, hex(p.record.address, 5).c_str(), p.record.isLong() ? 150 : 50,
                 hex(p.record.packets[i], p.record.payloadSize()).c_str(), reason)) {
        if (power) { p.power = Command(i); p.statePending = true; }
      } else if (Serial) Serial.println("Rejected HA TX: " + reason);
      return;
    }
  }
}

void sampleRf(int rssi) { hasRf = true; lastRf = rssi; }

static void reportPress(Profile *p) {
  if (!p) return;
  if (p->discoveryPending) diagnosticsPending = true;
  if (bus->connected()) {
    const String root = base + "/" + profileKey(*p);
    if (!configureProfile(*p, root)) return;
    const String topic = root + "/event";
    const String event = String("{\"event_type\":\"") + Gdansk::names[p->lastCommand] + "\"}";
    bus->publish(topic.c_str(), event.c_str(), false);
  }
}

void receive(const uint8_t address[5], const uint8_t packet[12],
             const Gdansk::Fields &frame, int rssi) {
  if (window.expire(millis())) learningPending = true;
  reportPress(Learning::observe(address, packet, frame, window.enabled, rssi, millis()));
}

void receiveLong(const uint8_t address[5], const uint8_t packet[8], int rssi) {
  if (window.expire(millis())) learningPending = true;
  reportPress(Learning::observeLong(address, packet, window.enabled, rssi, millis()));
}

bool scanRequested() {
  if (window.enabled) return true;
  for (const auto &p : Learning::profiles)
    if (p.record.isLong()) return true;
  return false;
}

static bool diagnostics() {
  unsigned devices = 0, commands = 0;
  for (auto &p : Learning::profiles) {
    if (p.record.mask) ++devices;
    commands += __builtin_popcount(p.record.mask);
  }
  JsonDocument d;
  d["ip"] = WiFi.localIP().toString();
  d["wifi_rssi"] = WiFi.RSSI();
  if (hasRf) d["rf_rssi"] = lastRf;
  else d["rf_rssi"] = nullptr;
  d["uptime"] = esp_timer_get_time() / 1000000;
  d["heap"] = ESP.getFreeHeap();
  d["devices"] = devices;
  d["commands"] = commands;
  String body;
  serializeJson(d, body);
  return bus->publish((base + "/diagnostics").c_str(), body.c_str(), true);
}

void tick() {
  if (window.expire(millis())) learningPending = true;
  if (!bus->connected()) return;
  if (legacyPending && bus->publish(HA_DEVICE_DISCOVERY_TOPIC, "", true))
    legacyPending = false;
  if (gatewayPending && gatewayConfig()) {
    gatewayPending = false;
    if (Serial) Serial.println("Home Assistant gateway discovery published: " + gateway);
  }
  if (learningPending && bus->publish((base + "/learning").c_str(), window.enabled ? "ON" : "OFF", true))
    learningPending = false;
  if (diagnosticsPending || uint32_t(millis() - lastDiagnostics) >= WIFI_RSSI_PUBLISH_INTERVAL_MS) {
    if (diagnostics()) { diagnosticsPending = false; lastDiagnostics = millis(); }
  }
  for (unsigned i = 0; i < Learning::Capacity; ++i) {
    auto &p = Learning::profiles[i];
    if (!p.record.mask || !(p.discoveryPending || p.statePending)) continue;
    const String root = base + "/" + profileKey(p);
    if (!configureProfile(p, root)) continue;
    if (!p.statePending) continue;
    if (p.lastCommand != Gdansk::Other &&
        !bus->publish((root + "/rssi").c_str(), String(p.rssi).c_str(), true)) continue;
    if (p.power != Gdansk::Other &&
        !bus->publish((root + "/power").c_str(), Gdansk::names[p.power], true)) continue;
    p.statePending = false;
  }
}
}

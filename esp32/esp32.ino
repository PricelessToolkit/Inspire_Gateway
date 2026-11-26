/*
 * Inspire Gateway ESP32-C3 controller.
 *
 * The ESP owns Wi-Fi, MQTT, Home Assistant discovery, validation, and decoding.
 * The nRF52840 is a runtime-plugin RF modem.
 */

#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <PubSubClient.h>
#include <WebServer.h>
#include <WiFi.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "home_assistant.h"
#include "web_ui.h"

using namespace GatewayConfig;

WiFiClient networkClient;
PubSubClient mqtt(networkClient);
WebServer webServer(80);
Preferences preferences;

struct RuntimeConfig {
  char wifiSsid[33];
  char wifiPassword[65];
  char mqttHost[65];
  uint16_t mqttPort;
  char mqttUsername[65];
  char mqttPassword[65];
} runtimeConfig;

char uartLine[UART_LINE_MAX + 1];
size_t uartLineLength = 0;
bool uartLineOverflow = false;

uint32_t lastWifiAttemptMs = 0;
uint32_t lastMqttAttemptMs = 0;
int64_t nrfBusyUntilUs = 0;
SemaphoreHandle_t txMutex;
bool rssiPending = false;
bool wifiConnectionReported = false;
int latestRssi = 0;
uint32_t lastRssiSampleMs = 0;
uint32_t restartAtMs = 0;
char lastRxJson[RX_JSON_MAX] = {};
size_t lastRxJsonLength = 0;
uint32_t lastRxAtMs = 0;
uint32_t lastRxSequence = 0;
portMUX_TYPE lastRxMux = portMUX_INITIALIZER_UNLOCKED;

char rxQueue[RX_QUEUE_DEPTH][RX_JSON_MAX];
size_t rxQueueLength[RX_QUEUE_DEPTH] = {};
size_t rxQueueHead = 0;
size_t rxQueueCount = 0;

int hexNibble(char value) {
  if (value >= '0' && value <= '9') return value - '0';
  if (value >= 'a' && value <= 'f') return value - 'a' + 10;
  if (value >= 'A' && value <= 'F') return value - 'A' + 10;
  return -1;
}

bool parseHex(const char *text, uint8_t *output, size_t capacity,
              size_t &outputLength, size_t requiredLength = 0) {
  if (!text) return false;
  const size_t characters = strlen(text);
  if (!characters || (characters & 1U)) return false;
  const size_t bytes = characters / 2;
  if (bytes > capacity || (requiredLength && bytes != requiredLength))
    return false;
  for (size_t index = 0; index < bytes; ++index) {
    const int high = hexNibble(text[index * 2]);
    const int low = hexNibble(text[index * 2 + 1]);
    if (high < 0 || low < 0) return false;
    output[index] = uint8_t((high << 4) | low);
  }
  outputLength = bytes;
  return true;
}

bool isExactHex(const char *text, size_t characters) {
  if (!text || strlen(text) != characters) return false;
  for (size_t index = 0; index < characters; ++index)
    if (hexNibble(text[index]) < 0) return false;
  return true;
}

bool isSafeProtocolName(const char *text) {
  if (!text || !*text || strlen(text) > 24) return false;
  for (const char *character = text; *character; ++character)
    if (!isalnum(static_cast<unsigned char>(*character)) &&
        *character != '_' && *character != '-')
      return false;
  return true;
}

void copySetting(char *destination, size_t capacity, const String &value) {
  value.toCharArray(destination, capacity);
}

void loadRuntimeConfig() {
  preferences.begin("gateway", true);
  copySetting(runtimeConfig.wifiSsid, sizeof(runtimeConfig.wifiSsid),
              preferences.getString("wifi_ssid", WIFI_SSID));
  copySetting(runtimeConfig.wifiPassword, sizeof(runtimeConfig.wifiPassword),
              preferences.getString("wifi_pass", WIFI_PASSWORD));
  copySetting(runtimeConfig.mqttHost, sizeof(runtimeConfig.mqttHost),
              preferences.getString("mqtt_host", MQTT_HOST));
  runtimeConfig.mqttPort = preferences.getUShort("mqtt_port", MQTT_PORT);
  copySetting(runtimeConfig.mqttUsername, sizeof(runtimeConfig.mqttUsername),
              preferences.getString("mqtt_user", MQTT_USERNAME));
  copySetting(runtimeConfig.mqttPassword, sizeof(runtimeConfig.mqttPassword),
              preferences.getString("mqtt_pass", MQTT_PASSWORD));
  preferences.end();
}

bool webAuthenticated() {
  if (webServer.authenticate(WEB_USERNAME, WEB_PASSWORD)) return true;
  webServer.requestAuthentication();
  return false;
}

void sendJsonDocument(int status, JsonDocument &document) {
  String body;
  serializeJson(document, body);
  webServer.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate");
  webServer.sendHeader("Pragma", "no-cache");
  webServer.sendHeader("Expires", "0");
  webServer.send(status, "application/json", body);
}

void sendApiError(int status, const char *message) {
  JsonDocument document;
  document["ok"] = false;
  document["error"] = message;
  sendJsonDocument(status, document);
}

void queueRxJson(const char *json, size_t length) {
  if (length >= RX_JSON_MAX) return;
  if (rxQueueCount == RX_QUEUE_DEPTH) {
    rxQueueHead = (rxQueueHead + 1) % RX_QUEUE_DEPTH;
    --rxQueueCount;
    if (Serial) Serial.println("RX queue full: discarded oldest event");
  }
  const size_t tail = (rxQueueHead + rxQueueCount) % RX_QUEUE_DEPTH;
  memcpy(rxQueue[tail], json, length);
  rxQueue[tail][length] = 0;
  rxQueueLength[tail] = length;
  ++rxQueueCount;
}

void publishOrQueueRx(const char *json, size_t length) {
  if (mqtt.connected() &&
      mqtt.publish(MQTT_RX_TOPIC, reinterpret_cast<const uint8_t *>(json),
                   unsigned(length), false)) {
    if (Serial) {
      Serial.printf("MQTT RX published at %lu ms: ",
                    (unsigned long)millis());
      Serial.write(reinterpret_cast<const uint8_t *>(json), length);
      Serial.println();
    }
    return;
  }
  if (Serial) {
    Serial.printf("MQTT RX queued at %lu ms: ", (unsigned long)millis());
    Serial.write(reinterpret_cast<const uint8_t *>(json), length);
    Serial.println();
  }
  queueRxJson(json, length);
}

void flushRxQueue() {
  while (mqtt.connected() && rxQueueCount) {
    if (!mqtt.publish(MQTT_RX_TOPIC,
                      reinterpret_cast<const uint8_t *>(rxQueue[rxQueueHead]),
                      unsigned(rxQueueLength[rxQueueHead]), false))
      return;
    if (Serial) {
      Serial.printf("MQTT queued RX published at %lu ms: ",
                    (unsigned long)millis());
      Serial.write(reinterpret_cast<const uint8_t *>(rxQueue[rxQueueHead]),
                   rxQueueLength[rxQueueHead]);
      Serial.println();
    }
    rxQueueHead = (rxQueueHead + 1) % RX_QUEUE_DEPTH;
    --rxQueueCount;
    mqtt.loop();
  }
}

void publishRssiIfNeeded() {
  if (!rssiPending || !mqtt.connected()) return;
  char value[16];
  const int length = snprintf(value, sizeof(value), "%d", latestRssi);
  if (length > 0 && length < int(sizeof(value)) &&
      mqtt.publish(MQTT_RSSI_TOPIC,
                   reinterpret_cast<const uint8_t *>(value),
                   unsigned(length), true))
    rssiPending = false;
}

void sampleWifiRssiIfNeeded() {
  if (WiFi.status() != WL_CONNECTED) return;
  const uint32_t now = millis();
  if (lastRssiSampleMs &&
      uint32_t(now - lastRssiSampleMs) < WIFI_RSSI_PUBLISH_INTERVAL_MS)
    return;
  lastRssiSampleMs = now;
  latestRssi = WiFi.RSSI();
  rssiPending = true;
}

bool parseSigned(const char *text, int &result) {
  if (!text || !*text) return false;
  char *end = nullptr;
  const long parsed = strtol(text, &end, 10);
  if (!end || *end) return false;
  result = int(parsed);
  return true;
}

void handleNrfLine(char *line) {
  if (Serial) {
    Serial.print("nRF: ");
    Serial.println(line);
  }

  char original[UART_LINE_MAX + 1];
  strlcpy(original, line, sizeof(original));
  char *save = nullptr;
  char *type = strtok_r(line, " ", &save);
  if (!type || strcmp(type, "RX")) return;

  const char *addressText = nullptr;
  const char *payloadText = nullptr;
  const char *protocolText = nullptr;
  int rssi = 0;
  int length = -1;
  int s1 = -1;
  bool haveRssi = false;

  for (char *token = strtok_r(nullptr, " ", &save); token;
       token = strtok_r(nullptr, " ", &save)) {
    char *equals = strchr(token, '=');
    if (!equals) continue;
    *equals = 0;
    const char *value = equals + 1;
    if (!strcmp(token, "protocol")) protocolText = value;
    else if (!strcmp(token, "address")) addressText = value;
    else if (!strcmp(token, "payload")) payloadText = value;
    else if (!strcmp(token, "rssi")) haveRssi = parseSigned(value, rssi);
    else if (!strcmp(token, "len")) parseSigned(value, length);
    else if (!strcmp(token, "s1")) parseSigned(value, s1);
  }

  uint8_t address[5];
  uint8_t payload[12];
  size_t addressLength = 0;
  size_t payloadLength = 0;
  if (!haveRssi || !parseHex(addressText, address, sizeof(address),
                             addressLength, 5) ||
      !parseHex(payloadText, payload, sizeof(payload), payloadLength) ||
      length != int(payloadLength)) {
    if (Serial) {
      Serial.print("Ignored malformed nRF line: ");
      Serial.println(original);
    }
    return;
  }

  const bool protocolShape = protocolText &&
                             !strcmp(protocolText, "gdansk_inspire") &&
                             payloadLength == 12 && s1 == 5;
  const auto frame = protocolShape ? Gdansk::decode(address, payload) : Gdansk::Fields{};
  const bool crcOk = protocolShape && frame.valid();

  // The 2ANO4 modem has already checked the fixed 107-byte frame prefix.
  // Only the documented address and exact action tokens identify this codebook.
  const bool longShape = protocolText && !strcmp(protocolText, LongFrame::Protocol) &&
                         payloadLength == 8 && s1 == 0 && !memcmp(address, LongFrame::Address, 5);
  const auto longAction = longShape ? Learning::longCommand(payload) : Gdansk::Other;
  const bool longValid = longAction != Gdansk::Other;

  JsonDocument document;
  document["protocol"] = protocolText ? protocolText : "unknown";
  document["address"] = addressText;
  document["rssi"] = rssi;
  document["length"] = payloadLength;
  document["s1"] = s1;
  document["payload"] = payloadText;
  document["protocol_valid"] = crcOk || longValid;
  document["event_type"] = Gdansk::names[protocolShape ? frame.command : longAction];
  if (longValid) document["button"] = Gdansk::names[longAction];
  if (protocolShape) {
    char prefixHex[9];
    char actionHex[7];
    char checkHex[6];
    snprintf(prefixHex, sizeof(prefixHex), "%08lX", (unsigned long)frame.prefix);
    snprintf(actionHex, sizeof(actionHex), "0x%04X", frame.action);
    snprintf(checkHex, sizeof(checkHex), "0x%03X", frame.check);
    document["prefix"] = prefixHex;
    document["action"] = actionHex;
    document["button"] = Gdansk::names[frame.command];
    document["counter"] = frame.counter;
    document["remaining"] = frame.remaining;
    document["check"] = checkHex;
    char receivedCrcHex[7];
    char calculatedCrcHex[7];
    snprintf(receivedCrcHex, sizeof(receivedCrcHex), "%04X", frame.receivedCrc);
    snprintf(calculatedCrcHex, sizeof(calculatedCrcHex), "%04X", frame.calculatedCrc);
    document["crc_received"] = receivedCrcHex;
    document["crc_calculated"] = calculatedCrcHex;
  }

  char json[RX_JSON_MAX];
  const size_t jsonLength = serializeJson(document, json, sizeof(json));
  if (jsonLength && jsonLength < sizeof(json)) {
    portENTER_CRITICAL(&lastRxMux);
    memcpy(lastRxJson, json, jsonLength + 1);
    lastRxJsonLength = jsonLength;
    lastRxAtMs = millis();
    ++lastRxSequence;
    portEXIT_CRITICAL(&lastRxMux);
    publishOrQueueRx(json, jsonLength);
  }
  if (HA_DISCOVERY_ENABLED) {
    HomeAssistant::sampleRf(rssi);
    if (crcOk) HomeAssistant::receive(address, payload, frame, rssi);
    else if (longValid) HomeAssistant::receiveLong(address, payload, rssi);
  }
}

void processNrfUart() {
  while (Serial1.available()) {
    const char value = char(Serial1.read());
    if (value == '\r') continue;
    if (value == '\n') {
      if (!uartLineOverflow && uartLineLength) {
        uartLine[uartLineLength] = 0;
        handleNrfLine(uartLine);
      }
      uartLineLength = 0;
      uartLineOverflow = false;
    } else if (!uartLineOverflow) {
      if (uartLineLength < UART_LINE_MAX) uartLine[uartLineLength++] = value;
      else uartLineOverflow = true;
    }
  }
}

bool processTxJson(const uint8_t *input, size_t inputLength, String &message) {
  JsonDocument document;
  const DeserializationError error = deserializeJson(document, input, inputLength);
  if (error || !document.is<JsonObject>()) {
    message = "Invalid JSON object";
    return false;
  }

  const char *protocol = document["protocol"] | static_cast<const char *>(nullptr);
  const char *address = document["address"] | static_cast<const char *>(nullptr);
  const char *payload = document["payload"] | static_cast<const char *>(nullptr);
  const int repeat = document["repeat"] | 0;
  return transmitRf(protocol, address, repeat, payload, message);
}

bool transmitRf(const char *protocol, const char *address, int repeat,
                const char *payload, String &message) {
  if (!isSafeProtocolName(protocol) ||
      !isExactHex(address, 10) ||
      !payload || strlen(payload) < 2 || strlen(payload) > 376 ||
      (strlen(payload) & 1U) || !isExactHex(payload, strlen(payload)) ||
      repeat < 1 || repeat > 501) {
    message = "Protocol, address, payload, or repeat value is invalid";
    return false;
  }

  if (!txMutex || !xSemaphoreTake(txMutex, 0)) {
    message = "nRF transmitter is still busy";
    return false;
  }
  if (esp_timer_get_time() < nrfBusyUntilUs) {
    xSemaphoreGive(txMutex);
    message = "nRF transmitter is still busy";
    return false;
  }

  char command[512];
  const int written = snprintf(command, sizeof(command),
      "TX protocol=%s address=%s repeat=%d payload=%s\n",
      protocol, address, repeat, payload);
  if (written <= 0 || written >= int(sizeof(command))) {
    xSemaphoreGive(txMutex);
    message = "Generated nRF command is too long";
    return false;
  }
  if (Serial1.write(reinterpret_cast<const uint8_t *>(command), written) != size_t(written)) {
    xSemaphoreGive(txMutex);
    message = "Incomplete nRF UART write";
    return false;
  }
  if (Serial) {
    Serial.print("Sent to nRF: ");
    Serial.print(command);
  }

  // nRF gives no completion response. Use the selected protocol's fixed
  // interval plus a small startup margin.
  const uint32_t intervalNs = !strcmp(protocol, "2ANO4-25W2R4G")
                                  ? 3406250UL
                                  : 3906250UL;
  nrfBusyUntilUs = esp_timer_get_time() + uint64_t(repeat) * intervalNs / 1000 + 10000;
  xSemaphoreGive(txMutex);
  message = "RF command accepted";
  return true;
}

void mqttCallback(char *topic, byte *input, unsigned int inputLength) {
  if (strcmp(topic, MQTT_TX_TOPIC)) {
    if (HA_DISCOVERY_ENABLED) HomeAssistant::message(topic, input, inputLength);
    return;
  }
  String message;
  if (!processTxJson(input, inputLength, message) && Serial) {
    Serial.print("Rejected MQTT TX: ");
    Serial.println(message);
  }
}

void handleWebRoot() {
  if (!webAuthenticated()) return;
  webServer.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate");
  webServer.sendHeader("Pragma", "no-cache");
  webServer.sendHeader("Expires", "0");
  webServer.send_P(200, "text/html; charset=utf-8", WEB_UI_HTML);
}

void handleApiStatus() {
  if (!webAuthenticated()) return;
  char rxSnapshot[RX_JSON_MAX] = {};
  size_t rxSnapshotLength;
  uint32_t rxSnapshotAtMs;
  uint32_t rxSnapshotSequence;
  portENTER_CRITICAL(&lastRxMux);
  rxSnapshotLength = lastRxJsonLength;
  rxSnapshotAtMs = lastRxAtMs;
  rxSnapshotSequence = lastRxSequence;
  if (rxSnapshotLength)
    memcpy(rxSnapshot, lastRxJson, rxSnapshotLength + 1);
  portEXIT_CRITICAL(&lastRxMux);

  JsonDocument document;
  JsonDocument latest;
  document["firmware"] = FIRMWARE_VERSION;
  document["uptime_ms"] = millis();
  document["free_heap"] = ESP.getFreeHeap();
  JsonObject wifi = document["wifi"].to<JsonObject>();
  const bool wifiConnected = WiFi.status() == WL_CONNECTED;
  wifi["connected"] = wifiConnected;
  wifi["ssid"] = runtimeConfig.wifiSsid;
  wifi["ip"] = wifiConnected ? WiFi.localIP().toString() : "";
  wifi["rssi"] = wifiConnected ? WiFi.RSSI() : 0;
  JsonObject mqttStatus = document["mqtt"].to<JsonObject>();
  mqttStatus["connected"] = mqtt.connected();
  mqttStatus["host"] = runtimeConfig.mqttHost;
  mqttStatus["port"] = runtimeConfig.mqttPort;
  JsonObject rx = document["rx"].to<JsonObject>();
  rx["queued"] = rxQueueCount;
  rx["capacity"] = RX_QUEUE_DEPTH;
  rx["sequence"] = rxSnapshotSequence;
  if (rxSnapshotLength) {
    rx["last_age_ms"] = uint32_t(millis() - rxSnapshotAtMs);
    if (!deserializeJson(latest, rxSnapshot, rxSnapshotLength)) {
      rx["button"] = latest["button"] | latest["event_type"] | "OTHER";
    }
  } else {
    rx["last_age_ms"] = nullptr;
  }
  bool busy = true;
  if (txMutex && xSemaphoreTake(txMutex, 0)) {
    busy = esp_timer_get_time() < nrfBusyUntilUs;
    xSemaphoreGive(txMutex);
  }
  document["nrf_busy"] = busy;
  String body;
  serializeJson(document, body);
  if (rxSnapshotLength && body.endsWith("}")) {
    body.remove(body.length() - 1);
    body += F(",\"rx_data\":");
    body.concat(rxSnapshot, rxSnapshotLength);
    body += '}';
  }
  webServer.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate");
  webServer.sendHeader("Pragma", "no-cache");
  webServer.sendHeader("Expires", "0");
  webServer.send(200, "application/json", body);
}

void handleApiLastRx() {
  if (!webAuthenticated()) return;
  char rxSnapshot[RX_JSON_MAX] = {};
  size_t rxSnapshotLength;
  portENTER_CRITICAL(&lastRxMux);
  rxSnapshotLength = lastRxJsonLength;
  if (rxSnapshotLength)
    memcpy(rxSnapshot, lastRxJson, rxSnapshotLength + 1);
  portEXIT_CRITICAL(&lastRxMux);
  if (!rxSnapshotLength) {
    JsonDocument document;
    document["available"] = false;
    sendJsonDocument(200, document);
    return;
  }
  webServer.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate");
  webServer.sendHeader("Pragma", "no-cache");
  webServer.sendHeader("Expires", "0");
  webServer.send(200, "application/json", rxSnapshot);
}

void handleApiSettings() {
  if (!webAuthenticated()) return;
  JsonDocument document;
  document["wifi_ssid"] = runtimeConfig.wifiSsid;
  document["wifi_password_set"] = runtimeConfig.wifiPassword[0] != 0;
  document["mqtt_host"] = runtimeConfig.mqttHost;
  document["mqtt_port"] = runtimeConfig.mqttPort;
  document["mqtt_username"] = runtimeConfig.mqttUsername;
  document["mqtt_password_set"] = runtimeConfig.mqttPassword[0] != 0;
  sendJsonDocument(200, document);
}

void handleApiTx() {
  if (!webAuthenticated()) return;
  const String &body = webServer.arg("plain");
  String message;
  if (!processTxJson(reinterpret_cast<const uint8_t *>(body.c_str()),
                     body.length(), message)) {
    sendApiError(400, message.c_str());
    return;
  }
  JsonDocument response;
  response["ok"] = true;
  response["message"] = message;
  sendJsonDocument(202, response);
}

void handleApiSaveSettings() {
  if (!webAuthenticated()) return;
  JsonDocument document;
  if (deserializeJson(document, webServer.arg("plain")) ||
      !document.is<JsonObject>()) {
    sendApiError(400, "Invalid JSON object");
    return;
  }
  const char *ssid = document["wifi_ssid"] | "";
  const char *wifiPassword = document["wifi_password"] | "";
  const char *mqttHost = document["mqtt_host"] | "";
  const int mqttPort = document["mqtt_port"] | 0;
  const char *mqttUsername = document["mqtt_username"] | "";
  const char *mqttPassword = document["mqtt_password"] | "";
  if (!*ssid || strlen(ssid) > 32 || !*mqttHost || strlen(mqttHost) > 64 ||
      strlen(wifiPassword) > 64 || strlen(mqttUsername) > 64 ||
      strlen(mqttPassword) > 64 || mqttPort < 1 || mqttPort > 65535) {
    sendApiError(400, "One or more settings are invalid");
    return;
  }

  preferences.begin("gateway", false);
  preferences.putString("wifi_ssid", ssid);
  if (*wifiPassword) preferences.putString("wifi_pass", wifiPassword);
  preferences.putString("mqtt_host", mqttHost);
  preferences.putUShort("mqtt_port", uint16_t(mqttPort));
  preferences.putString("mqtt_user", mqttUsername);
  if (*mqttPassword) preferences.putString("mqtt_pass", mqttPassword);
  preferences.end();
  JsonDocument response;
  response["ok"] = true;
  response["message"] = "Settings saved; rebooting";
  sendJsonDocument(200, response);
  restartAtMs = millis() + 750;
}

void handleApiDefaults() {
  if (!webAuthenticated()) return;
  preferences.begin("gateway", false);
  preferences.clear();
  preferences.end();
  JsonDocument response;
  response["ok"] = true;
  response["message"] = "Compiled defaults restored; rebooting";
  sendJsonDocument(200, response);
  restartAtMs = millis() + 750;
}

void handleApiReboot() {
  if (!webAuthenticated()) return;
  JsonDocument response;
  response["ok"] = true;
  response["message"] = "Rebooting";
  sendJsonDocument(200, response);
  restartAtMs = millis() + 750;
}

void configureWebServer() {
  webServer.on("/", HTTP_GET, handleWebRoot);
  webServer.on("/api/status", HTTP_GET, handleApiStatus);
  webServer.on("/api/last-rx", HTTP_GET, handleApiLastRx);
  webServer.on("/api/settings", HTTP_GET, handleApiSettings);
  webServer.on("/api/settings", HTTP_POST, handleApiSaveSettings);
  webServer.on("/api/tx", HTTP_POST, handleApiTx);
  webServer.on("/api/defaults", HTTP_POST, handleApiDefaults);
  webServer.on("/api/reboot", HTTP_POST, handleApiReboot);
  webServer.onNotFound([]() {
    if (!webAuthenticated()) return;
    sendApiError(404, "Not found");
  });
  webServer.begin();
}

void webServerTask(void *) {
  for (;;) {
    webServer.handleClient();
    vTaskDelay(pdMS_TO_TICKS(1));
  }
}

void connectWifiIfNeeded() {
  if (WiFi.status() == WL_CONNECTED) {
    if (!wifiConnectionReported) {
      wifiConnectionReported = true;
      if (Serial) {
        Serial.print("Wi-Fi connected, IP address: ");
        Serial.println(WiFi.localIP());
        Serial.print("Web interface: http://");
        Serial.print(WiFi.localIP());
        Serial.println('/');
      }
    }
    return;
  }
  wifiConnectionReported = false;
  const uint32_t now = millis();
  if (lastWifiAttemptMs &&
      uint32_t(now - lastWifiAttemptMs) < WIFI_RECONNECT_INTERVAL_MS)
    return;
  lastWifiAttemptMs = now;
  if (Serial) {
    Serial.print("Connecting Wi-Fi to ");
    Serial.println(runtimeConfig.wifiSsid);
  }
  WiFi.begin(runtimeConfig.wifiSsid, runtimeConfig.wifiPassword);
}

void makeClientId(char *output, size_t capacity) {
  uint64_t mac = ESP.getEfuseMac();
  snprintf(output, capacity, "%s-%012llX", MQTT_CLIENT_ID_PREFIX,
           (unsigned long long)mac);
}

void connectMqttIfNeeded() {
  if (WiFi.status() != WL_CONNECTED || mqtt.connected()) return;
  const uint32_t now = millis();
  if (lastMqttAttemptMs &&
      uint32_t(now - lastMqttAttemptMs) < MQTT_RECONNECT_INTERVAL_MS)
    return;
  lastMqttAttemptMs = now;

  char clientId[64];
  makeClientId(clientId, sizeof(clientId));
  if (Serial) {
    Serial.print("Connecting MQTT as ");
    Serial.println(clientId);
  }
  const bool connected = mqtt.connect(clientId, runtimeConfig.mqttUsername,
                                      runtimeConfig.mqttPassword,
                                      MQTT_AVAILABILITY_TOPIC, 0, true,
                                      "offline");
  if (!connected) {
    if (Serial)
      Serial.printf("MQTT connection failed, state=%d\n", mqtt.state());
    return;
  }
  if (!mqtt.subscribe(MQTT_TX_TOPIC, 1) ||
      (HA_DISCOVERY_ENABLED && !HomeAssistant::connected()) ||
      !mqtt.publish(MQTT_AVAILABILITY_TOPIC, "online", true)) {
    networkClient.stop(); // Unexpected close delivers the offline Will.
    return;
  }
  lastRssiSampleMs = 0;
  sampleWifiRssiIfNeeded();
  if (Serial) Serial.println("MQTT connected");
}

void setup() {
  Serial.begin(USB_SERIAL_BAUD);
  // USB can report connected even when the host is not consuming output.
  // Drop diagnostic output under backpressure instead of waiting in RX/TX.
  Serial.setTxTimeoutMs(0);
  delay(100);
  if (Serial) Serial.println("Inspire Gateway ESP32-C3 starting");

  loadRuntimeConfig();
  Serial1.begin(NRF_UART_BAUD, SERIAL_8N1, NRF_UART_RX_PIN, NRF_UART_TX_PIN);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);

  mqtt.setServer(runtimeConfig.mqttHost, runtimeConfig.mqttPort);
  mqtt.setCallback(mqttCallback);
  mqtt.setBufferSize(MQTT_BUFFER_BYTES);
  mqtt.setKeepAlive(MQTT_KEEPALIVE_SECONDS);
  txMutex = xSemaphoreCreateMutex();
  if (HA_DISCOVERY_ENABLED) HomeAssistant::begin(mqtt, transmitRf);
  configureWebServer();
  xTaskCreate(webServerTask, "web-server", 8192, nullptr, 1, nullptr);
  connectWifiIfNeeded();
}

void updateReceiveScan() {
  // Repeat the desired mode so a separately rebooted modem recovers it.
  static int lastMode = -1;
  static uint32_t lastUpdate = 0;
  const int mode = HomeAssistant::scanRequested();
  if (mode == lastMode && uint32_t(millis() - lastUpdate) < 10000) return;
  if (!txMutex || !xSemaphoreTake(txMutex, 0)) return;
  if (esp_timer_get_time() >= nrfBusyUntilUs) {
    const char *command = mode ? "SCAN ON\n" : "SCAN OFF\n";
    if (Serial1.print(command) == strlen(command)) {
      lastMode = mode;
      lastUpdate = millis();
    }
  }
  xSemaphoreGive(txMutex);
}

void loop() {
  processNrfUart();
  connectWifiIfNeeded();
  connectMqttIfNeeded();
  sampleWifiRssiIfNeeded();
  if (mqtt.connected()) {
    mqtt.loop();
    publishRssiIfNeeded();
    flushRxQueue();
  }
  if (HA_DISCOVERY_ENABLED) {
    HomeAssistant::tick();
    updateReceiveScan();
  }
  if (restartAtMs && int32_t(millis() - restartAtMs) >= 0) ESP.restart();
  delay(1);
}

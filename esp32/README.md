# Inspire Gateway ESP32-C3 controller

The ESP32-C3 owns credentials, MQTT, light commands, RF payload validation, and
decoding. The nRF52840 filters repeated radio packets before forwarding them over UART.

## Configure

Edit `config.h` for installation defaults:

- Wi-Fi SSID and password
- MQTT broker host/IP, port, username, and password
- MQTT client-ID prefix and topics
- Home Assistant device identity and discovery topics
- UART pins/timing if the hardware changes
- Web sign-in

The defaults use:

```text
TX: inspire-gateway/tx
RX: inspire-gateway/rx
RSSI: inspire-gateway/rssi
availability: inspire-gateway/availability
```

The availability topic is retained and contains `online` or `offline`.

## Web interface

Once connected to Wi-Fi, open the IP address printed on USB Serial or shown by
your router. The default HTTP Basic Auth sign-in is `admin` /
`inspire-gateway`; both values are defined in `config.h`.

The single embedded page provides live gateway status, every field from the
latest received packet, manual RF command-line transmission, and Wi-Fi/MQTT
settings. Browser transmissions pass through the same validation and nRF busy
check as MQTT commands.

Settings saved from the page are stored in NVS and take effect after its
automatic reboot. Empty password fields retain the existing passwords, and
the API never sends stored passwords back to the browser. **Restore compiled
defaults** clears the saved overrides and returns to the values in `config.h`.
The firmware remains station-only and does not create a setup access point.

## Home Assistant discovery

The gateway publishes a retained Home Assistant device discovery document at
`homeassistant/device/inspire_gateway_<MAC>/config`. The MAC is the 12-digit
uppercase station MAC with the separators removed. Device metadata includes
the MAC, firmware version, manufacturer and current web URL. A retained online
announcement and offline Last Will use the configured availability topic.

**Learning.** Enable **RF Learning** on the gateway device and tap the seven
buttons on a supported remote. Learning expires after five minutes and starts
off after reboot. Up to 16 profiles share the same NVS store. Existing Gdansk
profiles keep their identifiers and payloads.

- **Gdansk** uses the RF address and four-byte prefix to identify a profile
  and stores each complete CRC-valid packet.
- **2ANO4** learns the seven known action fingerprints at `4E22C32B40`.
  The modem checks the common 107-byte frame prefix before extracting the
  fingerprint. Identical code sets share one logical profile. Each learned
  control replays its fingerprint through the modem's captured-frame table.

Update both boards for two-channel reception. The ESP32 requests receive-only
scanning while learning or whenever a 2ANO4 profile is stored, including after
reboot. With scanning off the modem follows the most recent TX protocol.

**Home Assistant entities.** Gdansk profiles appear as `Inspire <profile ID>`
and the long-frame profile as **Inspire 2ANO4**. Each has
a **Remote** event entity and an **RF RSSI** sensor. Learning both ON and OFF
adds **Light (estimated)**. Brightness +/−, Warmer, Colder and Default appear
individually as they are learned.

Physical presses generate events without retransmission. A quick ON or OFF
tap updates the power estimate even with learning off. An accepted native
Home Assistant power command also updates it. The lamp provides no state
feedback. For older installations that miss quick taps, update the nRF52840
firmware. Existing learned profiles continue to work.

With `B = inspire-gateway/<MAC>` and
`P = gdansk_<10-digit address>_<8-digit prefix>` or `2ano4_4E22C32B40`,
the native topics are:

| Topic | Content | Retained |
|---|---|---|
| `B/learning/set` | Command, `ON` or `OFF` | No |
| `B/learning` | Actual learning switch state | Yes |
| `B/diagnostics` | IP, Wi-Fi RSSI, last RF RSSI, uptime (seconds), free heap (bytes), profile/command counts | Yes |
| `B/P/set` | Learned action name, e.g. `BRIGHT_UP` | No |
| `B/P/power`, `B/P/rssi` | Last estimated ON/OFF, last profile RF signal (dBm) | Yes |
| `B/P/event` | Live physical press, e.g. `{"event_type":"ON"}` | No |
| `homeassistant/device/inspire_gateway_<MAC>_<P>/config` | Profile discovery | Yes |

Gateway diagnostics update every 30 seconds and RF RSSI is unknown before the
first reception. Both MQTT reconnection and the HA online birth message trigger
rediscovery and a state refresh. Live events are not replayed after reconnect.
The original raw feed retains its own eight-event offline queue. Always publish
commands without retain. Stale native commands are cleared before subscription.
For multiple gateways on one broker, also give the legacy TX, RX, RSSI and
availability topics separate values per gateway in `config.h`.

**Upgrading from 1.0** replaces the old shared discovery document when it
matches this gateway's legacy ID and raw RX topic. The new discovery IDs are
derived from hardware identity. Check HA entity references in dashboards and
automations after upgrading. The original raw topics and JSON formats continue
to work, including manual transmission from the web page.

## Wiring

Both boards use 3.3 V logic and must share ground:

```text
XIAO ESP32-C3 D9 / GPIO9 TX  -> nRF52840 P0.06 RX
XIAO ESP32-C3 D10 / GPIO10 RX <- nRF52840 P0.08 TX
XIAO ESP32-C3 GND            <-> nRF52840 GND
```

UART is fixed at 921600 baud, 8N1 by default.

## MQTT TX command

Publish a non-retained JSON object to the configured TX topic:

```json
{"protocol":"gdansk_inspire","address":"55E96499B5","repeat":50,"payload":"9A62EB6F8D8DA80FA1827D58"}
```

That is the proven first-light ON command. OFF is:

```json
{"protocol":"gdansk_inspire","address":"55E96499B5","repeat":50,"payload":"9A62EB6F8D95B00FA181D528"}
```

The fields are deliberately explicit:

- `protocol`: registered nRF radio plugin name
- `address`: required five-byte RF address / exactly ten hexadecimal characters
- `repeat`: plugin-specific repeat count
- `payload`: protocol-specific hexadecimal payload; up to 188 bytes

The five-byte address is forwarded on every command and becomes the nRF's
active receive address afterward. Known `gdansk_inspire` remotes share
`55E96499B5`; their payload prefixes identify individual profiles. A changed
address also needs a payload/CRC valid for that address.

Example for the long-frame plugin:

```json
{"protocol":"2ANO4-25W2R4G","address":"4E22C32B40","repeat":150,"payload":"38103B2650AB2B39"}
```

**Never retain a message on the TX topic.** MQTT brokers deliver retained
messages again after the ESP reconnects and subscribes, which would repeat an
old light command unexpectedly. RX events are also published non-retained.

Example Home Assistant `mqtt.publish` action data:

```yaml
topic: inspire-gateway/tx
payload: >-
  {"protocol":"gdansk_inspire","address":"55E96499B5","repeat":50,"payload":"9A62EB6F8D8DA80FA1827D58"}
retain: false
```

## MQTT RX event

The nRF mirrors received frames to USB when the terminal can keep up. It
forwards the first frame after a radio gap for raw diagnostics and, for
Gdansk, each new validated press. A bad first packet can therefore be followed
by a good copy from the same press. Example raw event:

```json
{"protocol":"gdansk_inspire","address":"55E96499B5","rssi":-52,"length":12,"s1":5,"payload":"9A62EB6F8D8DA80FA1827D58","protocol_valid":true,"event_type":"ON","prefix":"9A62EB6F","action":"0x11B1","button":"ON","counter":181,"remaining":500,"check":"0x182","crc_received":"7D58","crc_calculated":"7D58"}
```

Known button names are `ON`, `OFF`, `BRIGHT_UP`, `BRIGHT_DOWN`, `WARM`, `COLD`,
and `DEFAULT`; unknown action codes are reported as `OTHER`. The raw payload is
always included so it can be copied into another controller.

Gdansk validation checks the address-dependent CRC. Long-frame validation checks
the supported address, shape and exact action fingerprint after modem prefix validation. Malformed UART lines are ignored. Correctly formed but unfamiliar frames
can still be published with `protocol_valid:false` for diagnosis.

Up to eight decoded RX events are buffered in RAM while MQTT is disconnected;
if that queue fills, the oldest event is discarded.

When a USB terminal is connected, USB Serial at 115200 baud logs
`MQTT RX published` with the ESP32 millisecond timestamp and JSON payload after
an immediate MQTT publish succeeds. It logs `MQTT RX queued` when an event must
be buffered and `MQTT queued RX published` when a buffered event is subsequently
sent. All USB writes are skipped when no terminal is connected so diagnostics
can never delay MQTT publication.

## Build

Required Arduino libraries:

- PubSubClient 2.8
- ArduinoJson 7.x

Tested to compile with ESP32 Arduino core 3.3.12:

```sh
arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32C3 esp32
```

USB Serial diagnostics use 115200 baud. The nRF UART uses 921600 baud.

The capture regression test runs on a host with a C++17 compiler. Run from the
repository root:

```sh
g++ -std=c++17 -Wall -Wextra -Werror -Itests/host -Iesp32 tests/learning.cpp \
  esp32/gdansk.cpp esp32/profile_record.cpp esp32/profiles.cpp -o /tmp/inspire-learning-test
/tmp/inspire-learning-test
```

It exercises both documented Gdansk profiles and all seven 2ANO4 action
fingerprints, including mixed-protocol storage, write failures and reloads. It also checks duplicate suppression, counter and timer wrap, and
learning expiry.

On the XIAO ESP32-C3, select the Espressif USB Serial/JTAG port and leave
**Erase All Flash Before Sketch Upload** disabled. If the upload verifies but
the serial console prints `waiting for download`, press RESET with BOOT
released. With esptool 5, a read-only chip command followed by a watchdog reset
can also start the application without writing flash again. See
[Espressif's USB Serial/JTAG troubleshooting guide](https://docs.espressif.com/projects/esptool/en/latest/esp32c3/troubleshooting.html#leaving-download-mode-in-usb-serial-jtag-mode).

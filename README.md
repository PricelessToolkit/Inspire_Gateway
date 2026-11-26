<div align="center">

  <img src="img/ghtop.png" alt="Inspire Gateway" width="100%">

🤗 Please consider subscribing to my YouTube channel. Your subscription goes a
long way toward supporting my work. If you would like to contribute even more,
you can also buy me a coffee.

[Shop](https://www.pricelesstoolkit.com) |
[YouTube](https://www.youtube.com/watch?v=mJt_VbMeRAU)

</div>

<p align="center">
  <a href="https://ko-fi.com/U6U2QLAF8">
    <img src="https://ko-fi.com/img/githubbutton_sm.svg" alt="Buy me a coffee"/>
  </a>
</p>

# Inspire Gateway

Inspire Gateway learns commands from Gdansk and supported 2ANO4 remotes and
exposes each learned profile as a separate device in Home Assistant through
MQTT discovery. Use the light and buttons to control a lamp, or use physical
remote presses to trigger scenes and automations.

I created this project because Inspire lights with
RF remotes cost roughly half as much as comparable Zigbee models, yet this
gateway gives them similar smart-home functionality. This repository is
intended for DIY enthusiasts who want to build or customize their own gateway.
In the future, I also plan to develop an RF module that brings the same
functionality to my [CapiBridge gateway](https://github.com/PricelessToolkit/CapiBridge).

## Home Assistant

1. Connect the gateway to the MQTT broker used by Home Assistant and enable MQTT discovery.
2. Open **Settings → Devices & services → MQTT**, select **Inspire-Gateway**, and turn on **RF Learning**.
3. Tap ON, OFF, brightness up, brightness down, warmer, colder and Default once each. Learning turns off after five minutes. Saved commands survive a reboot, and learning starts off.

Gdansk profiles appear as `Inspire <profile ID>`. The documented long-frame remote appears as **Inspire 2ANO4**. Both expose the same entities:

| Entity | What it does |
|---|---|
| **Light (estimated)** | Turns the lamp on or off. Appears once both ON and OFF are learned. |
| **Brightness +**, **Brightness -**, **Warmer**, **Colder**, **Default** | Each button appears when its command is learned. |
| **Remote** | Reports each physical button press for use in automations. |
| **RF RSSI** | Shows the last received signal strength for that remote. |

Quick physical ON/OFF taps update the light estimate even with learning off.
The lamp does not report its actual state. The gateway also exposes network,
memory and RF diagnostics, uptime, and learned profile and command counts.

The gateway scans both channels during learning and continues scanning while
a 2ANO4 profile is stored. For 2ANO4, the gateway recognizes the
seven documented button codes at address `4E22C32B40`. Remotes sending these
same codes share one profile. Raw MQTT RX and TX remain available. [MQTT topic reference](esp32/README.md#home-assistant-discovery)

### Turning off several lights

When using the dashboard to turn off several lights on the same gateway,
leave **600 ms (0.6 seconds) between taps**. If all the lights are Gdansk,
**250 ms** is enough. The gateway transmits one RF command at a time and
drops commands that arrive while the transmitter is busy.

For an “all off” script or automation, target one light per action and insert
a delay between actions. Replace the example entity IDs with your own.

```yaml
sequence:
  - action: light.turn_off
    target: {entity_id: light.kitchen}
  - delay: {milliseconds: 600}
  - action: light.turn_off
    target: {entity_id: light.hall}
  - delay: {milliseconds: 600}
  - action: light.turn_off
    target: {entity_id: light.bedroom}
```

## Interface preview

| Web interface | Home Assistant |
|:---:|:---:|
| [![Inspire Gateway web interface](img/webui.png)](img/webui.png) | [![Inspire Gateway device in Home Assistant](img/HA.png)](img/HA.png) |

Click either screenshot to view it at full size.

## Tested lights

The gateway has been tested with the Inspire Gdansk ceiling lights and the
**2.4 GHz RF handheld remotes** pictured below.

<table>
  <tr>
    <th align="center">Tested 2.4 GHz RF handheld remotes</th>
    <th align="center">Tested Inspire Gdansk ceiling lights</th>
  </tr>
  <tr>
    <td align="center" valign="top">
      <a href="img/remote.png">
        <img src="img/remote.png" alt="Two tested Inspire 2.4 GHz RF handheld remotes" width="405">
      </a>
    </td>
    <td align="center" valign="top">
      <a href="img/light1.png">
        <img src="img/light1.png" alt="Tested Inspire Gdansk 59.5 by 59.5 cm ceiling light" width="420">
      </a><br>
      <strong>59.5 × 59.5 cm</strong><br><br>
      <a href="img/light2.png">
        <img src="img/light2.png" alt="Tested wide Inspire Gdansk 119.5 by 29.5 cm ceiling light" width="420">
      </a><br>
      <strong>119.5 × 29.5 cm</strong>
    </td>
  </tr>
</table>

Click a photo to view it at full size.

## Features

- Learns Gdansk and supported 2ANO4 remotes and discovers their lights, controls and events in Home Assistant.
- Publishes decoded packets as JSON and accepts raw MQTT commands for replay.
- Provides a web dashboard for configuration, RF monitoring and manual transmission.
- Buffers up to eight raw RX events while MQTT is offline.

## 📣 Updates, Bugfixes, and Breaking Changes

**26.11.2026 — Firmware 1.2.0**

- Added all seven commands for the documented `2ANO4-25W2R4G` remote. Update both boards, then use **RF Learning** to add **Inspire 2ANO4** alongside existing Gdansk profiles.
- Fixed duplicate Home Assistant events when a single 2ANO4 adjustment tap sends two groups of packets.

**26.11.2026 — Gdansk remote learning and Home Assistant discovery**

- Added a five-minute RF Learning switch that saves all seven Gdansk commands across reboots.
- Each learned remote now appears as a Home Assistant device with an estimated ON/OFF light, five adjustment buttons, remote press events and RF signal strength. Controls appear as their commands are learned.
- Added gateway diagnostics for IP address, signal strength, uptime, free heap, and learned profile and command counts.
- Fixed missed quick taps in the nRF52840 firmware. Physical ON/OFF presses now update the light estimate even with learning off.
- **Upgrading from 1.0:** Discovery IDs now include the gateway MAC address. Check entity references in dashboards and automations after upgrading. Existing raw MQTT topics and JSON payloads remain compatible.

## Supported RF protocols

| Plugin | RF address | Command payload | Recommended repeats |
|---|---|---:|---:|
| `gdansk_inspire` | `55E96499B5` | Complete 12-byte packet | 150 |
| [`2ANO4-25W2R4G`](https://fccid.io/2ANO4-25W2R4G/Internal-Photos/Confidential-2ANO4-25W2R4G-Internal-Photos-3650716) | `4E22C32B40` | 8-byte known-action fingerprint or complete 188-byte body | 150 |

> [!NOTE]
> The longer remote shown above is visually the same as the remote documented
> under FCC ID `2ANO4-25W2R4G`. However, it was purchased about five years ago
> and its exact model number is no longer known, so this identification is based
> on its appearance and the decoded RF protocol rather than the original label.

The complete list of captured commands is in
[REMOTE_COMMANDS.md](REMOTE_COMMANDS.md). Detailed protocol notes are in
[gdansk_inspire.md](nRF52840/src/protocols/gdansk_inspire.md) and
[2ano4_25w2r4g.md](nRF52840/src/protocols/2ano4_25w2r4g.md).

> [!TIP]
> Want to add support for another remote or RF device? The
> [Agentic RF Reverse-Engineering Guide](AI_AGENT_RF_REVERSE_ENGINEERING_GUIDE.md)
> documents the HackRF-based, AI-assisted workflow I used to capture and analyze
> unknown 2.4 GHz signals, identify their protocol, and turn the results into a
> new gateway protocol plugin.

## Required Hardware

- [Seeed Studio XIAO ESP32-C3 - Aliexpress Link](https://s.click.aliexpress.com/e/_c2wn9qFF)
- [Nice!Nano/Pro Micro nRF52840 - Aliexpress Link](https://s.click.aliexpress.com/e/_c4ndoKkH)
- [3 x jumper wires Female/Female - Aliexpress Link](https://s.click.aliexpress.com/e/_c4oNRSyl)
- External 2.4 GHz antenna for the nRF52840 (recommended for better range)
- 2 x USB Cable

> [!TIP]
> I added an external 2.4 GHz antenna to the nRF52840 board to improve its
> range. With this antenna, the gateway can control every tested light throughout
> my 80 m² apartment, including through concrete walls. The nRF52840 has a
> maximum transmit power of only **+8 dBm**, and this firmware already selects
> that maximum for both supported protocols. Because the output cannot be raised
> further in software, improving the antenna is the practical way to increase
> range without adding an external RF power amplifier. See the official
> [Nordic nRF52840 product specification](https://docs.nordicsemi.com/r/bundle/ps_nrf52840/page/keyfeatures_html5.html).

### Wiring

| XIAO ESP32-C3 | Direction | nRF52840 |
|---|---:|---|
| D9 / GPIO9 TX | → | P0.06 RX (D3 header position) |
| D10 / GPIO10 RX | ← | P0.08 TX (D2 header position) |
| GND | ↔ | GND |

The inter-board UART runs at **921600 baud, 8N1**.
The ESP32 firmware uses GPIO9 for TX and GPIO10 for RX. The nRF52840 firmware
is compiled with the Adafruit Feather nRF52840 variant, where Arduino pin 11
maps to physical P0.06 and Arduino pin 12 maps to physical P0.08.

## Configuration

Edit [esp32/config.h](esp32/config.h) before compiling the ESP32 firmware:

```cpp
constexpr char WIFI_SSID[] = "YOUR_WIFI_NAME";
constexpr char WIFI_PASSWORD[] = "YOUR_WIFI_PASSWORD";

constexpr char MQTT_HOST[] = "192.168.1.10";
constexpr uint16_t MQTT_PORT = 1883;
constexpr char MQTT_USERNAME[] = "YOUR_MQTT_USER";
constexpr char MQTT_PASSWORD[] = "YOUR_MQTT_PASSWORD";

constexpr char WEB_USERNAME[] = "admin";
constexpr char WEB_PASSWORD[] = "inspire-gateway";
```

These compiled settings are also the defaults restored by the web interface.
After the gateway is connected, Wi-Fi and MQTT settings can be changed from
the browser and are saved in ESP32 non-volatile storage.

The default MQTT topics are:

| Purpose | Topic | Retained |
|---|---|---:|
| Send an RF command | `inspire-gateway/tx` | **No** |
| Receive decoded RF data | `inspire-gateway/rx` | No |
| ESP32 Wi-Fi signal | `inspire-gateway/rssi` | Yes |
| Gateway availability | `inspire-gateway/availability` | Yes |
| Home Assistant discovery | `homeassistant/device/inspire_gateway_<MAC>/config` | Yes |

## Web interface

Open the IP address printed by the ESP32 in a browser, for example
`http://192.168.1.50/`.
The default sign-in is configured in [esp32/config.h](esp32/config.h):

```text
Username: admin
Password: inspire-gateway
```

The responsive one-page dashboard provides:

- Wi-Fi, MQTT, uptime, memory, RX queue, and nRF transmitter status
- A live view of every decoded field from the latest received packet
- Manual protocol/address/repeat/payload command-line transmission
- Persistent Wi-Fi and MQTT configuration, reboot, and restore-default controls
- Dark and light themes stored locally in the browser

The web interface uses the existing Wi-Fi connection only. It does not create
an access point or captive portal. Password values are never returned by its
settings API; leaving a password box empty keeps the currently stored value.

## Sending a payload from Home Assistant

Publish a JSON object to `inspire-gateway/tx`. The TX message must **not** be
retained.

Use **Developer Tools → Actions**, select `mqtt.publish`, and provide:

```yaml
topic: inspire-gateway/tx
payload: >-
  {"protocol":"gdansk_inspire","address":"55E96499B5","repeat":200,"payload":"9A62EB6F8D8DA80FA1827D58"}
retain: false
```

That example turns the first-profile light on. To turn it off, use the same
Home Assistant action with this payload:

```yaml
topic: inspire-gateway/tx
payload: >-
  {"protocol":"gdansk_inspire","address":"55E96499B5","repeat":200,"payload":"9A62EB6F8D95B00FA181D528"}
retain: false
```

The same action can be used in a Home Assistant script or automation:

```yaml
sequence:
  - action: mqtt.publish
    data:
      topic: inspire-gateway/tx
      payload: >-
        {"protocol":"gdansk_inspire","address":"55E96499B5","repeat":200,"payload":"9A62EB6F8D8DA80FA1827D58"}
      retain: false
```

### TX JSON fields

| Field | Meaning |
|---|---|
| `protocol` | Registered nRF plugin name |
| `address` | Five-byte RF address represented by exactly 10 hexadecimal characters |
| `repeat` | Number of RF transmissions; must be within the selected plugin's limit |
| `payload` | Protocol-specific, even-length hexadecimal payload |

For `gdansk_inspire`, send the complete captured 12-byte payload, including its
CRC. The CRC includes the RF address, so changing `address` without generating
a matching payload will not work.

For `2ANO4-25W2R4G`, a known 8-byte fingerprint is expanded by the nRF plugin
into its captured 188-byte radio frame. Example Home Assistant ON action data:

```yaml
topic: inspire-gateway/tx
payload: >-
  {"protocol":"2ANO4-25W2R4G","address":"4E22C32B40","repeat":150,"payload":"38103B2650AB2B39"}
retain: false
```

Allow about 790 ms between the shown 200-repeat `gdansk_inspire` commands and
about 525 ms between 150-repeat `2ANO4-25W2R4G` commands.

## Receiving and copying a payload

The discovered Home Assistant sensors show the decoded fields from each remote
press. The underlying message on `inspire-gateway/rx` contains JSON similar to:

```json
{
  "protocol": "gdansk_inspire",
  "address": "55E96499B5",
  "rssi": -52,
  "length": 12,
  "s1": 5,
  "payload": "9A62EB6F8D8DA80FA1827D58",
  "protocol_valid": true,
  "event_type": "ON",
  "prefix": "9A62EB6F",
  "action": "0x11B1",
  "button": "ON",
  "counter": 181,
  "remaining": 500,
  "check": "0x182",
  "crc_received": "7D58",
  "crc_calculated": "7D58"
}
```

To replay a captured `gdansk_inspire` command, copy `protocol`, `address`, and
the complete `payload` into a TX JSON object and add a suitable `repeat` value:

```json
{
  "protocol": "gdansk_inspire",
  "address": "55E96499B5",
  "repeat": 50,
  "payload": "9A62EB6F8D8DA80FA1827D58"
}
```

The nRF forwards the first packet after a radio gap for raw diagnostics. For
Gdansk it also forwards the first CRC-valid packet of each distinct press
as soon as it arrives, even when successive presses have no gap. The nRF's
red LED remains illuminated during the complete RF burst because every received
duplicate extends its LED timeout; this does not mean MQTT publication is
delayed.

## USB diagnostics

The ESP32 USB serial port runs at **115200 baud**. While a terminal is connected,
successful and queued MQTT RX operations are logged with an ESP32 millisecond
timestamp:

```text
MQTT RX published at 12345 ms: {"protocol":"gdansk_inspire",...}
MQTT RX queued at 12345 ms: {"protocol":"gdansk_inspire",...}
MQTT queued RX published at 12890 ms: {"protocol":"gdansk_inspire",...}
```

USB logging is skipped entirely when no terminal is connected, so a closed
serial monitor cannot delay MQTT publication.

The nRF52840 USB serial port runs at **921600 baud** and mirrors RF reception.
Its `DUMP_RX`, `DUMP_RX_ALL`, and `DUMP_RX_STOP` commands are documented in
[nRF52840/README.md](nRF52840/README.md).

## Building and flashing

### ESP32-C3

Requirements:

- ESP32 Arduino core 3.3.12
- ArduinoJson 7.x
- PubSubClient 2.8

```sh
arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32C3 esp32
arduino-cli upload \
  --fqbn esp32:esp32:XIAO_ESP32C3 \
  --port /dev/ttyACM0 \
  esp32
```

If upload mode is not entered automatically, hold **BOOT**, press and release
**RESET**, and then release **BOOT** before retrying.

### nRF52840

The current generic nRF52840 board is built using Adafruit's Feather nRF52840
variant:

```sh
arduino-cli compile --fqbn adafruit:nrf52:feather52840 nRF52840
arduino-cli upload \
  --fqbn adafruit:nrf52:feather52840 \
  --port /dev/ttyACM0 \
  nRF52840
```

Board-specific implementation details are documented in
[esp32/README.md](esp32/README.md) and [nRF52840/README.md](nRF52840/README.md).

## Project structure

```text
esp32/                  Wi-Fi, MQTT, Home Assistant, and decoder firmware
nRF52840/               RF modem and protocol plugins
REMOTE_COMMANDS.md      Known commands for all captured remotes
AI_AGENT_RF_REVERSE_ENGINEERING_GUIDE.md
                        Capture and protocol-development workflow
```

## Important limitations

> [!IMPORTANT]
> - The modem listens on one channel at a time. It alternates channels during
>   RF Learning and while a 2ANO4 profile is enrolled. Outside scanning, it
>   listens on the protocol selected by the last transmission.
> - Unknown remotes may use a different RF address, profile, CRC, pairing value,
>   or complete long frame. Capture and validate them before transmitting.
> - RF transmission must comply with the laws and band rules applicable in your
>   location. Use the gateway only with devices you are authorized to control.

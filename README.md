# ESP8266 MQTT Relay + RFID Timer Controller

Firmware for **ESP8266** that exposes a **relay** and a **list of RFID tags** via **MQTT**, with **EEPROM** persistence and **timer-based automation**. It includes **NTP time sync**, **Timezone handling**, and **OTA updates**. Topic names are per-device (based on the MAC address) and organized under a configurable `topic_base`.

> ⚠️ **Security note:** Do **not** commit your `config.h` (Wi-Fi/MQTT secrets). Use the provided `config.example.h` template and keep your local `config.h` out of Git.

## Features
- MQTT control & feedback of a relay (manual or pulse mode with adjustable duration).
- Store up to **64 RFID tags** in EEPROM, editable over MQTT.
- Publish RFID reads and acceptance status (ACCEPTED/REJECTED).
- **16 timers** (enable/disable times + per-day enable matrix) stored in EEPROM.
- NTP time sync and Timezone support.
- OTA firmware update (ArduinoOTA) and basic system/Wi-Fi info topics.
- All topics namespaced by `topic_base` and device **MAC address**.

## Build Requirements (Arduino/ESP8266)

Install the following versions:

- **ESP8266 Arduino Core**: `esp8266@3.0.2`  
- **ESP8266 mDNS**: `esp8266_mdns@1.1.8`  
- **Modbus (ESP8266)**: `modbus-esp8266@4.1.0`  
- **PubSubClient**: `PubSubClient@2.8.0`  
- **NTPClient**: `NTPClient@3.2.1`  
- **Time**: `Time@1.6.1`  
- **Timezone**: `Timezone@1.2.5`  

> 💡 Tip: Pin the versions above to avoid breaking changes in newer library releases.

## Configure (do this first)
1. Copy `main/config.example.h` → `main/config.h`. **Never commit `config.h`.**
2. Set in `config.h`: `WIFI_SSID`, `WIFI_PASSWORD`, `mqttServer`, `mqttPort`, `mqttUser`, `mqttPassword`, `topic_base`, and `OTA_Password_Hash` (MD5 of your OTA password).
3. Flash the firmware to an ESP8266 (1MB flash minimum).

## MQTT Topic Layout

`<topic_base>/<MAC_ADDRESS>/...`

### Control / Status (relay & system)
- **in**  `.../relay-in`: write `0|1` to set relay OFF/ON.  
- **out** `.../relay-out`: publishes `0|1` when relay changes.  
- **out** `.../system-info`: MCU/firmware/system info.  
- **out** `.../wifi-info`: SSID, MAC, IP, Netmask, Gateway.  
- **in**  `.../relay-mode`: `0=disabled`, `1=manual`, `2=pulse` (stored in EEPROM).  
- **in**  `.../relay-pulse-duration`: integer in **×0.1s** units (stored in EEPROM).  
- **in**  `.../reboot`: send `1` to reboot and reset EEPROM to defaults.  
- **out** `.../first-boot`: publishes after first initialization.

### RFID
- **in**  `.../rfid-tags-in`: send a CSV: `TAG1,TAG2,...,TAG64` (stored in EEPROM).  
- **out** `.../rfid-tags-out`: publishes the current EEPROM tag list.  
- **out** `.../rfid-tag-read`: publishes `TAG,ACCEPTED` or `TAG,REJECTED` when a tag is read.

---
## 🪪 Programming RFID tags via MQTT — Examples

You can program the EEPROM tag list remotely by publishing a CSV list of tags to `.../rfid-tags-in`. Tags are plain hex strings (or whatever tag ID format your reader emits). Replace `<BASE>` and `<MAC>` with your `topic_base` and device MAC address.

### 🧩 Example fake tags
- `04A3C2B1`
- `A1B2C3D4`
- `00112233`
- `ABCDEF01`
- `1234ABCD`

### 1️⃣ Write a list of tags (overwrite EEPROM list)
```bash
mosquitto_pub -h your.mqtt.server -t "<BASE>/<MAC>/rfid-tags-in" -m "04A3C2B1,A1B2C3D4,00112233,"
```

### 2️⃣ Read the stored tags
```bash
mosquitto_sub -h your.mqtt.server -t "<BASE>/<MAC>/rfid-tags-out" -v
# Example output:
# <BASE>/<MAC>/rfid-tags-out 04A3C2B1,A1B2C3D4,00112233
```

### 3️⃣ Append a new tag safely
Fetch the current list, append locally, then publish again:
```bash
mosquitto_pub -h your.mqtt.server -t "<BASE>/<MAC>/rfid-tags-in" -m "04A3C2B1,A1B2C3D4,00112233,ABCDEF01,"
```

### 4️⃣ Remove a tag
Fetch current list, remove the tag, and republish the updated CSV.

### 5️⃣ Set exactly five fake tags
```bash
mosquitto_pub -h your.mqtt.server -t "<BASE>/<MAC>/rfid-tags-in" -m "04A3C2B1,A1B2C3D4,00112233,ABCDEF01,1234ABCD,"
```

> 🧠 **Tips:**  
> - Subscribe to `rfid-tags-out` after writing to confirm the list.  
> - Limit tags to ≤64 entries.  
> - Avoid spaces/special chars in tag IDs.  

---
## Timers
Each of the **16 timers** stores:
- A **days-of-week bitmask** (7 bits).
- An **enable_time** (HHMMSS as integer).
- A **disable_time** (HHMMSS as integer).

Example:
```bash
mosquitto_pub -h your.mqtt.server -t "<BASE>/<MAC>/timers_config/3/enable_time" -m "73000"
mosquitto_pub -h your.mqtt.server -t "<BASE>/<MAC>/timers_config/3/disable_time" -m "223000"
mosquitto_pub -h your.mqtt.server -t "<BASE>/<MAC>/timers_config/3/Monday" -m "1"
```

## Project Structure
```
main/
  main.ino
  config.example.h   # template (copy to config.h locally)
LICENSE
README.md
.gitignore
.gitattributes
```

## Notes & Status
- Code originally written in **2020**.  
- This is **not a finished project** — some code areas need polish but are shared to help others.  
- **Disclaimer:** The author cannot be held responsible for any misuse or damage.

## License
Creative Commons **Attribution‑NonCommercial 4.0 International (CC BY‑NC 4.0)**  
See the [LICENSE](./LICENSE) file.

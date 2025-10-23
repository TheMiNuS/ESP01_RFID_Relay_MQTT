#pragma once
// Local configuration for Wi‑Fi, MQTT, OTA, and topics.
// Copy this file beside the .ino and DO NOT COMMIT it (it's in .gitignore).
// Fill in your own values below.

// ==== Wi‑Fi ====
#define WIFI_SSID      "YOUR_WIFI_SSID"
#define WIFI_PASSWORD  "YOUR_WIFI_PASSWORD"

// ==== MQTT ====
static char mqttServer[]   = "mqtt.local"; // or IP like "192.168.1.10"
static int  mqttPort       = 1883;         // 1883 by default
static char mqttUser[]     = "";           // optional
static char mqttPassword[] = "";           // optional

// Base topic prefix used in code to publish metrics.
#define topic_base "esp01-relay-modules/"         // MQTT Devices base. Devices will declare themselves with their respective MAC_Address /topic_base/MAC_ADDRESS/...

// ==== OTA (ArduinoOTA) ====
// Store ONLY the MD5 hash of your OTA password (32 lowercase hex chars).
// Generate with:  echo -n "your-ota-password" | md5sum | awk '{print $1}'
#define OTA_Password_Hash "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"

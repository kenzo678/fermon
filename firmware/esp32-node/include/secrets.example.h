// Copy to secrets.h (git-ignored) and fill in. Never commit secrets.h.
#pragma once

#define WIFI_SSID "your-2.4GHz-network"
#define WIFI_PASSWORD "your-wifi-password"

// LAN IP of the computer running `docker compose` (the broker publishes port 1883).
#define MQTT_HOST "192.168.1.50"

// Password of the MQTT user named like TANK_ID (config.h), created with mosquitto_passwd (README).
#define MQTT_PASSWORD "the-device-password"

// Non-secret settings of the node. Secrets (WiFi, broker password) go in secrets.h.
#pragma once

#include <stdint.h>

// The tank this node measures. It is also the MQTT username: the broker's ACL lets a device publish
// only to fermon/tanks/<its username>/readings. Create the user with the same name (README).
#define TANK_ID "tank-esp32"
#define TOPIC_PREFIX "fermon"
#define MQTT_PORT 1883

// How often a reading of each sensor is taken. The server raises a "silent sensor" alert after
// 10 min without data, so keep this well below that.
constexpr uint32_t kSampleIntervalMs = 30 * 1000;

// Readings kept while WiFi or the broker is down (oldest dropped when full). 2 sensors every 30 s:
// 512 readings ~= 2 h of outage.
constexpr size_t kQueueCapacity = 512;

// A published reading not acknowledged (QoS 1 PUBACK) in this time is sent again. Duplicates are
// harmless: the server stores each (tank, sensor, measurement, recorded_at) once.
constexpr uint32_t kAckTimeoutMs = 15 * 1000;

// --- Pins (ESP32 DevKit) ---
constexpr int kPinOneWire = 4;    // DS18B20 data, 4.7 kOhm pull-up to 3V3
constexpr int kPinSda = 21;       // OLED + DS3231
constexpr int kPinScl = 22;
constexpr int kPinNanoRx = 16;    // from the Nano's TX, through the level shifter
constexpr int kPinLedGreen = 25;  // broker connected
constexpr int kPinLedYellow = 26; // blinks on each acknowledged reading
constexpr int kPinLedRed = 27;    // a problem: no valid clock, sensor fault, or readings dropped
constexpr int kPinButtonScreen = 32;  // to GND; short press: next screen
constexpr int kPinButtonZero = 33;    // to GND; hold 3 s at atmospheric pressure: set the zero

// --- Pressure (F2: Nano + MPX5999D) ---
// Off until the Nano is wired: then no pressure readings are sent, and the screen says so.
// Set it to 1 here, or build with -DPRESSURE_ENABLED=1.
#ifndef PRESSURE_ENABLED
#define PRESSURE_ENABLED 0
#endif
constexpr uint32_t kNanoBaud = 9600;
constexpr uint32_t kPressureStaleMs = 5000;  // a Nano line older than this is not used
// Second calibration point: gain = reference_gauge_bar / node_reading_bar at 1-2 bar, measured with
// gain 1.0 after setting the zero. Recompile after changing it.
constexpr float kPressureGain = 1.0f;

// --- Time ---
#define NTP_SERVER_1 "pool.ntp.org"
#define NTP_SERVER_2 "time.google.com"

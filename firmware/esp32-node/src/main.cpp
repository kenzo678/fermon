// Fermon ESP32 node: reads a DS18B20 (and, with PRESSURE_ENABLED, the Nano's MPX5999D line),
// timestamps each reading with NTP time (DS3231 as backup), queues it, and publishes it with MQTT
// QoS 1 to fermon/tanks/<TANK_ID>/readings. Contract and logic: lib/fermon_core.

#include <Arduino.h>
#include <DallasTemperature.h>
#include <OneWire.h>
#include <Preferences.h>
#include <RTClib.h>
#include <U8g2lib.h>
#include <WiFi.h>
#include <Wire.h>
#include <esp_sntp.h>
#include <espMqttClient.h>
#include <sys/time.h>
#include <time.h>

#include "config.h"
#include "fermon_core.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "Copy include/secrets.example.h to include/secrets.h and fill it in."
#endif

using fermon::Measurement;
using fermon::Reading;

namespace {

// --- Hardware ---
OneWire oneWire(kPinOneWire);
DallasTemperature thermometer(&oneWire);
RTC_DS3231 rtc;
U8G2_SSD1306_128X64_NONAME_F_HW_I2C display(U8G2_R0, U8X8_PIN_NONE);
Preferences prefs;
// Callbacks run from loop() (no internal task), so no locking is needed.
espMqttClient mqtt(espMqttClientTypes::UseInternalTask::NO);

// --- State ---
char topic[96];
fermon::ReadingQueue<kQueueCapacity> queue;
fermon::Backoff mqttBackoff(1000, 30000);
uint32_t nextMqttAttemptAt = 0;
bool mqttConnecting = false;

uint16_t inFlightId = 0;  // packet id of the queue head while waiting for its PUBACK
uint32_t inFlightSince = 0;
uint32_t sentCount = 0;
int64_t lastSentRecordedAt = 0;
uint32_t yellowUntil = 0;

bool rtcPresent = false;
volatile bool ntpSynced = false;  // set from the SNTP callback (another task)
bool ntpEverSynced = false;
const char* clockSource = "none";

uint32_t nextSampleAt = 0;
bool conversionPending = false;
uint32_t conversionReadyAt = 0;
float lastTemperature = NAN;
bool temperatureFault = false;

fermon::LineBuffer nanoLine;
fermon::PressureCalibration pressureCal;
float lastPressureRatio = NAN;
uint32_t lastPressureAt = 0;
[[maybe_unused]] float lastPressureBar = NAN;

uint8_t screen = 0;
constexpr uint8_t kScreens = 3;
uint32_t screenPressedAt = 0;
uint32_t zeroPressedAt = 0;
bool zeroHandled = false;
char statusMessage[24] = "";
uint32_t statusUntil = 0;

int64_t nowEpoch() { return static_cast<int64_t>(time(nullptr)); }

void showStatus(const char* message) {
  snprintf(statusMessage, sizeof statusMessage, "%s", message);
  statusUntil = millis() + 3000;
  Serial.println(message);
}

// --- Time ---

void onNtpSync(struct timeval*) { ntpSynced = true; }

void setSystemTime(int64_t epoch) {
  struct timeval tv = {static_cast<time_t>(epoch), 0};
  settimeofday(&tv, nullptr);
}

void initClock() {
  rtcPresent = rtc.begin(&Wire);
  if (rtcPresent && !rtc.lostPower()) {
    const int64_t rtcEpoch = rtc.now().unixtime();
    if (fermon::isClockValid(rtcEpoch)) {
      setSystemTime(rtcEpoch);
      clockSource = "rtc";
    }
  }
  Serial.printf("RTC %s, clock source: %s\n", rtcPresent ? "found" : "not found", clockSource);
  sntp_set_time_sync_notification_cb(onNtpSync);
  configTime(0, 0, NTP_SERVER_1, NTP_SERVER_2);  // UTC: recorded_at is always sent in UTC
}

void handleNtpSync() {
  if (!ntpSynced) return;
  ntpSynced = false;
  ntpEverSynced = true;
  clockSource = "ntp";
  const int64_t epoch = nowEpoch();
  if (rtcPresent && fermon::isClockValid(epoch)) {
    rtc.adjust(DateTime(static_cast<uint32_t>(epoch)));  // keeps the backup clock right
  }
  Serial.printf("NTP synced: %lld\n", static_cast<long long>(epoch));
}

// --- Readings ---

void enqueue(Measurement measurement, float value) {
  const int64_t epoch = nowEpoch();
  if (!fermon::isClockValid(epoch)) {
    // The server would reject it (and it would be wrong). Never record without a real clock.
    Serial.println("clock not set yet: reading not recorded");
    return;
  }
  if (!queue.push(Reading{measurement, value, epoch})) {
    Serial.println("queue full: oldest reading dropped");
    // The dropped reading was the head, which may be the one awaiting its PUBACK: forget it, or
    // that late PUBACK would remove the next (unsent) reading.
    inFlightId = 0;
  }
}

void samplePressure() {
#if PRESSURE_ENABLED
  if (isnan(lastPressureRatio) || millis() - lastPressureAt > kPressureStaleMs) {
    lastPressureBar = NAN;
    Serial.println("no recent line from the Nano: pressure not recorded");
    return;
  }
  float bar;
  if (fermon::calibratedBar(lastPressureRatio, pressureCal, &bar)) {
    lastPressureBar = bar;
    enqueue(Measurement::Pressure, bar);
  } else {
    lastPressureBar = NAN;
    Serial.printf("implausible pressure (ratio %.4f): not recorded\n", lastPressureRatio);
  }
#endif
}

void handleSampling() {
  const uint32_t now = millis();
  if (!conversionPending && static_cast<int32_t>(now - nextSampleAt) >= 0) {
    nextSampleAt = now + kSampleIntervalMs;
    thermometer.requestTemperatures();  // non-blocking: read it when the conversion is done
    conversionPending = true;
    conversionReadyAt = now + 800;      // 12-bit conversion takes 750 ms
    samplePressure();
  }
  if (conversionPending && static_cast<int32_t>(now - conversionReadyAt) >= 0) {
    conversionPending = false;
    const float celsius = thermometer.getTempCByIndex(0);
    temperatureFault = !fermon::isPlausibleTemperature(celsius);
    if (temperatureFault) {
      lastTemperature = NAN;
      Serial.printf("implausible temperature %.2f (check the DS18B20 wiring)\n", celsius);
      return;
    }
    lastTemperature = celsius;
    enqueue(Measurement::Temperature, celsius);
  }
}

void handleNanoSerial() {
  while (Serial2.available() > 0) {
    if (nanoLine.feed(static_cast<char>(Serial2.read()))) {
      float ratio;
      if (fermon::parsePressureLine(nanoLine.line(), &ratio)) {
        lastPressureRatio = ratio;
        lastPressureAt = millis();
      }
    }
  }
}

// --- MQTT ---

void onMqttConnect(bool) {
  mqttConnecting = false;
  mqttBackoff.reset();
  inFlightId = 0;  // anything unacknowledged is sent again
  Serial.println("MQTT connected");
}

void onMqttDisconnect(espMqttClientTypes::DisconnectReason reason) {
  mqttConnecting = false;
  inFlightId = 0;
  const uint32_t delayMs = mqttBackoff.next();
  nextMqttAttemptAt = millis() + delayMs;
  Serial.printf("MQTT disconnected (reason %d), retry in %lu ms\n", static_cast<int>(reason),
                static_cast<unsigned long>(delayMs));
  // Reason NOT_AUTHORIZED / BAD_USERNAME_OR_PASSWORD: check MQTT_PASSWORD and that the broker
  // has a user named like TANK_ID.
}

void onMqttPublish(uint16_t packetId) {
  if (packetId != inFlightId || queue.empty()) return;
  lastSentRecordedAt = queue.front().recordedAt;
  queue.pop();
  inFlightId = 0;
  ++sentCount;
  yellowUntil = millis() + 100;
}

void handleMqtt() {
  mqtt.loop();
  const uint32_t now = millis();
  if (!mqtt.connected()) {
    if (WiFi.status() == WL_CONNECTED && !mqttConnecting &&
        static_cast<int32_t>(now - nextMqttAttemptAt) >= 0) {
      mqttConnecting = true;
      Serial.printf("MQTT connecting to %s:%d as %s\n", MQTT_HOST, MQTT_PORT, TANK_ID);
      mqtt.connect();
    }
    return;
  }
  if (inFlightId != 0 && now - inFlightSince > kAckTimeoutMs) {
    Serial.println("no PUBACK in time: sending again");
    inFlightId = 0;
  }
  if (inFlightId != 0 || queue.empty()) return;

  char payload[192];
  if (!fermon::buildPayload(TANK_ID, queue.front(), payload, sizeof payload)) {
    Serial.println("unsendable reading dropped");  // cannot happen with validated inputs
    queue.pop();
    return;
  }
  const uint16_t id = mqtt.publish(topic, 1, false, payload);
  if (id != 0) {
    inFlightId = id;
    inFlightSince = now;
  }
}

// --- Buttons, LEDs, screen ---

void handleButtons() {
  const uint32_t now = millis();
  const bool screenDown = digitalRead(kPinButtonScreen) == LOW;
  if (screenDown && screenPressedAt == 0) screenPressedAt = now;
  if (!screenDown && screenPressedAt != 0) {
    if (now - screenPressedAt > 30) screen = (screen + 1) % kScreens;  // 30 ms debounce
    screenPressedAt = 0;
  }

  const bool zeroDown = digitalRead(kPinButtonZero) == LOW;
  if (zeroDown && zeroPressedAt == 0) {
    zeroPressedAt = now;
    zeroHandled = false;
  }
  if (!zeroDown) zeroPressedAt = 0;
  if (zeroDown && !zeroHandled && now - zeroPressedAt > 3000) {
    zeroHandled = true;
#if PRESSURE_ENABLED
    const bool fresh = !isnan(lastPressureRatio) && now - lastPressureAt <= kPressureStaleMs;
    const float raw = fresh ? fermon::ratioToRawBar(lastPressureRatio) : NAN;
    if (fresh && fabsf(raw) < 0.5f) {  // must be near atmospheric: the hose open to the air
      pressureCal.zeroOffsetBar = raw;
      prefs.putFloat("p_zero", raw);
      showStatus("pressure zero set");
    } else {
      showStatus("zero refused");
    }
#else
    showStatus("pressure disabled");
#endif
  }
}

void updateLeds() {
  const bool clockOk = fermon::isClockValid(nowEpoch());
  digitalWrite(kPinLedGreen, mqtt.connected() ? HIGH : LOW);
  digitalWrite(kPinLedYellow, static_cast<int32_t>(millis() - yellowUntil) < 0 ? HIGH : LOW);
  digitalWrite(kPinLedRed, (!clockOk || temperatureFault || queue.droppedCount() > 0) ? HIGH : LOW);
}

void drawScreen() {
  static uint32_t lastDraw = 0;
  if (millis() - lastDraw < 500) return;
  lastDraw = millis();

  char line[32];
  display.clearBuffer();
  display.setFont(u8g2_font_6x10_tf);
  display.drawStr(0, 10, TANK_ID);

  if (screen == 0) {
    display.setFont(u8g2_font_10x20_tf);
    if (isnan(lastTemperature)) snprintf(line, sizeof line, "T --.- C");
    else snprintf(line, sizeof line, "T %.1f C", lastTemperature);
    display.drawStr(0, 30, line);
#if PRESSURE_ENABLED
    if (isnan(lastPressureBar)) snprintf(line, sizeof line, "P -.-- bar");
    else snprintf(line, sizeof line, "P %.2f bar", lastPressureBar);
#else
    snprintf(line, sizeof line, "P off");
#endif
    display.drawStr(0, 48, line);
    display.setFont(u8g2_font_6x10_tf);
    snprintf(line, sizeof line, "%s %s q%u", WiFi.status() == WL_CONNECTED ? "WiFi" : "----",
             mqtt.connected() ? "MQTT" : "----", static_cast<unsigned>(queue.size()));
    display.drawStr(0, 62, line);
  } else if (screen == 1) {
    snprintf(line, sizeof line, "IP %s", WiFi.localIP().toString().c_str());
    display.drawStr(0, 22, line);
    snprintf(line, sizeof line, "RSSI %d dBm", static_cast<int>(WiFi.RSSI()));
    display.drawStr(0, 32, line);
    char iso[21];
    if (fermon::isClockValid(nowEpoch()) && fermon::formatIsoUtc(nowEpoch(), iso, sizeof iso)) {
      display.drawStr(0, 42, iso);
    } else {
      display.drawStr(0, 42, "clock not set");
    }
    snprintf(line, sizeof line, "clock: %s", clockSource);
    display.drawStr(0, 52, line);
    snprintf(line, sizeof line, "sent %lu drop %lu", static_cast<unsigned long>(sentCount),
             static_cast<unsigned long>(queue.droppedCount()));
    display.drawStr(0, 62, line);
  } else {
    display.drawStr(0, 22, "pressure (Nano)");
    if (isnan(lastPressureRatio)) snprintf(line, sizeof line, "ratio --");
    else snprintf(line, sizeof line, "ratio %.4f", lastPressureRatio);
    display.drawStr(0, 32, line);
    snprintf(line, sizeof line, "zero %.3f bar", pressureCal.zeroOffsetBar);
    display.drawStr(0, 42, line);
    snprintf(line, sizeof line, "gain %.3f", pressureCal.gain);
    display.drawStr(0, 52, line);
    display.drawStr(0, 62, "hold B 3s: zero");
  }

  if (static_cast<int32_t>(millis() - statusUntil) < 0) {
    display.setDrawColor(0);
    display.drawBox(0, 53, 128, 11);
    display.setDrawColor(1);
    display.drawStr(0, 62, statusMessage);
  }
  display.sendBuffer();
}

[[noreturn]] void haltWithError(const char* message) {
  Serial.println(message);
  display.clearBuffer();
  display.setFont(u8g2_font_6x10_tf);
  display.drawStr(0, 10, "CONFIG ERROR");
  display.drawStr(0, 30, message);
  display.sendBuffer();
  for (;;) {
    digitalWrite(kPinLedRed, !digitalRead(kPinLedRed));
    delay(250);
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  pinMode(kPinLedGreen, OUTPUT);
  pinMode(kPinLedYellow, OUTPUT);
  pinMode(kPinLedRed, OUTPUT);
  pinMode(kPinButtonScreen, INPUT_PULLUP);
  pinMode(kPinButtonZero, INPUT_PULLUP);

  Wire.begin(kPinSda, kPinScl);
  display.begin();

  if (!fermon::buildTopic(TOPIC_PREFIX, TANK_ID, topic, sizeof topic)) {
    haltWithError("bad TANK_ID");
  }
  Serial.printf("Fermon node %s -> %s\n", TANK_ID, topic);

  prefs.begin("fermon", false);
  pressureCal.zeroOffsetBar = prefs.getFloat("p_zero", 0.0f);
  pressureCal.gain = kPressureGain;
  Serial2.begin(kNanoBaud, SERIAL_8N1, kPinNanoRx, -1);

  thermometer.begin();
  thermometer.setResolution(12);
  thermometer.setWaitForConversion(false);
  if (thermometer.getDeviceCount() == 0) Serial.println("no DS18B20 found (check the pull-up)");

  initClock();

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCredentials(TANK_ID, MQTT_PASSWORD);  // the username is the tank id (broker ACL)
  mqtt.setClientId(TANK_ID);
  mqtt.setCleanSession(true);
  mqtt.setKeepAlive(30);
  mqtt.onConnect(onMqttConnect);
  mqtt.onDisconnect(onMqttDisconnect);
  mqtt.onPublish(onMqttPublish);
}

void loop() {
  handleNtpSync();
  handleNanoSerial();
  handleSampling();
  handleMqtt();
  handleButtons();
  updateLeds();
  drawScreen();
}

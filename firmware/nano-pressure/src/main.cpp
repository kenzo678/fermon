// Fermon pressure board: Arduino Nano + MPX5999D.
//
// Every second: 64 readings of the sensor on A0 are averaged and sent to the ESP32 node as one line,
// "ADC <counts>" (9600 baud, software serial TX on D3, through the 5 V -> 3.3 V level shifter). The
// same line goes to USB serial for debugging. The OLED shows the uncalibrated pressure: the zero and
// gain are applied on the ESP32, which also timestamps and publishes the reading.
//
// The ADC uses the default 5 V reference, the same supply as the sensor: the MPX5999D is
// ratiometric, so counts / 1023 = Vout / Vs whatever the exact supply voltage is.

#include <Arduino.h>
#include <SoftwareSerial.h>
#include <U8x8lib.h>

#include "nano_core.h"

namespace {

constexpr uint8_t kPinSensor = A0;     // MPX5999D pin 1 (Vout), 470 pF to GND
constexpr uint8_t kPinToEsp32Rx = 2;   // unused: the link is one-way
constexpr uint8_t kPinToEsp32Tx = 3;   // -> level shifter -> ESP32 GPIO16
constexpr uint32_t kEsp32Baud = 9600;  // must match kNanoBaud in the ESP32's config.h
constexpr uint32_t kUsbBaud = 115200;
constexpr uint32_t kLineIntervalMs = 1000;

SoftwareSerial toEsp32(kPinToEsp32Rx, kPinToEsp32Tx);
// Text mode: no frame buffer (U8g2's full buffer would take half of the Nano's 2 KB of RAM).
U8X8_SSD1306_128X64_NONAME_HW_I2C oled(U8X8_PIN_NONE);

uint32_t nextLineAt = 0;

uint16_t sampleTenths() {
  uint32_t sum = 0;
  for (uint8_t i = 0; i < nano::kSamplesPerLine; ++i) sum += analogRead(kPinSensor);
  return nano::averageTenths(sum, nano::kSamplesPerLine);
}

void show(uint16_t tenths, const char* line) {
  char bar[8];
  oled.drawString(0, 0, "Pressure (raw)");
  oled.clearLine(2);  // the big value spans rows 2-3; clear what a longer text left there
  oled.clearLine(3);
  if (nano::isAtRail(tenths)) {
    oled.draw2x2String(0, 2, "SENSOR?");  // unplugged, unpowered or shorted
  } else if (nano::formatCentibar(nano::rawCentibar(tenths), bar, sizeof bar)) {
    oled.draw2x2String(0, 2, bar);  // 2x2 font: at most "-0.40" / "10.65", columns 0-9
    oled.drawString(11, 3, "bar");
  }
  char text[17];
  snprintf(text, sizeof text, "%-16s", line);
  oled.drawString(0, 6, text);
  oled.drawString(0, 7, "zero/gain: ESP32");  // 16 columns
}

}  // namespace

void setup() {
  pinMode(LED_BUILTIN, OUTPUT);
  analogReference(DEFAULT);  // 5 V, the sensor's own supply (ratiometric)
  Serial.begin(kUsbBaud);
  toEsp32.begin(kEsp32Baud);
  oled.begin();
  oled.setFont(u8x8_font_chroma48medium8_r);
  oled.clearDisplay();
  Serial.println(F("Fermon pressure board: sending ADC lines on D3"));
}

void loop() {
  const uint32_t now = millis();
  if (static_cast<int32_t>(now - nextLineAt) < 0) return;
  nextLineAt = now + kLineIntervalMs;

  const uint16_t tenths = sampleTenths();
  char line[16];
  if (!nano::formatAdcLine(tenths, line, sizeof line)) return;  // cannot happen: tenths <= 10230
  toEsp32.println(line);  // "\r\n": the ESP32 ignores the '\r'
  Serial.println(line);
  show(tenths, line);

  digitalWrite(LED_BUILTIN, !digitalRead(LED_BUILTIN));  // blinks once per line sent
}

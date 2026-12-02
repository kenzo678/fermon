// Hardware-independent logic of the ESP32 node: no Arduino headers here, so everything in this
// library is unit-tested natively (`pio test -e native`). main.cpp wires it to the hardware.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace fermon {

// --- Time ---------------------------------------------------------------------------------------

// 2025-01-01T00:00:00Z. The server rejects any recorded_at before this date (a clock that was never
// set: an ESP32 without NTP starts at 1970, a DS3231 without battery at 2000), so the node never
// records a reading until its clock is past it.
constexpr int64_t kEarliestValidEpoch = 1735689600;

bool isClockValid(int64_t epochSeconds);

// Writes "YYYY-MM-DDTHH:MM:SSZ" (UTC). Needs 21 bytes. Returns false if it does not fit or the
// time is invalid.
bool formatIsoUtc(int64_t epochSeconds, char* out, size_t outLen);

// --- Identifiers and the MQTT contract ----------------------------------------------------------

// A tank id usable in a topic and as the MQTT username: 1-64 chars of [A-Za-z0-9._-].
bool isValidId(const char* id);

enum class Measurement : uint8_t { Temperature, Pressure };

const char* measurementName(Measurement m);  // "temperature" / "pressure"
const char* unitName(Measurement m);         // "celsius" / "bar"
const char* sensorSuffix(Measurement m);     // "temp" / "pressure" (sensor_id = "<tank>-<suffix>")

struct Reading {
  Measurement measurement;
  float value;
  int64_t recordedAt;  // epoch seconds, UTC
};

// "{prefix}/tanks/{tankId}/readings"
bool buildTopic(const char* prefix, const char* tankId, char* out, size_t outLen);

// {"sensor_id","measurement","value","unit","recorded_at"}, the same payload the simulator sends.
bool buildPayload(const char* tankId, const Reading& reading, char* out, size_t outLen);

// --- Readings waiting to be sent ----------------------------------------------------------------

// Fixed-size FIFO. When full, the oldest reading is dropped to make room: during a long outage the
// most recent data is the most useful.
template <size_t N>
class ReadingQueue {
 public:
  // Returns false if a reading had to be dropped to make room.
  bool push(const Reading& r) {
    bool dropped = false;
    if (count_ == N) {
      pop();
      ++dropped_;
      dropped = true;
    }
    items_[(head_ + count_) % N] = r;
    ++count_;
    return !dropped;
  }
  const Reading& front() const { return items_[head_]; }
  void pop() {
    if (count_ == 0) return;
    head_ = (head_ + 1) % N;
    --count_;
  }
  size_t size() const { return count_; }
  bool empty() const { return count_ == 0; }
  static constexpr size_t capacity() { return N; }
  uint32_t droppedCount() const { return dropped_; }

 private:
  Reading items_[N] = {};
  size_t head_ = 0;
  size_t count_ = 0;
  uint32_t dropped_ = 0;
};

// --- DS18B20 ------------------------------------------------------------------------------------

// False for the driver's "disconnected" value (-127), the sensor's power-on value (85.0, returned
// when a conversion did not run), NaN, and anything outside the server's limits (-20..100 °C).
bool isPlausibleTemperature(float celsius);

// --- MPX5999D pressure --------------------------------------------------------------------------

// Datasheet transfer function: Vout = Vs * (0.000901 * P_kPa + 0.04). The sensor is ratiometric,
// so with the Nano's ADC referenced to the same 5 V supply, ratio = adc / 1023 = Vout / Vs.
float ratioToRawBar(float ratio);

struct PressureCalibration {
  float zeroOffsetBar = 0.0f;  // raw reading at atmospheric pressure (set with the zero button)
  float gain = 1.0f;           // from the second calibration point against a reference gauge
};

// Calibrated gauge pressure in bar. Small negatives (noise around zero, down to -0.05 bar) become
// 0; anything else outside 0..10 bar (the server's limits) is rejected.
bool calibratedBar(float ratio, const PressureCalibration& cal, float* outBar);

// Parses a line from the Nano: "ADC <counts>", counts 0..1023 (may be fractional: averaged).
// Writes the ratio counts / 1023.
bool parsePressureLine(const char* line, float* outRatio);

// Accumulates serial bytes into lines ('\n'-terminated, '\r' ignored). An overlong line is
// discarded whole rather than parsed truncated.
class LineBuffer {
 public:
  static constexpr size_t kMax = 48;
  // Returns true when a complete line is available in line().
  bool feed(char c);
  const char* line() const { return buf_; }

 private:
  char buf_[kMax + 1] = {};
  size_t len_ = 0;
  bool overflow_ = false;
};

// --- Reconnection -------------------------------------------------------------------------------

// Delays initial, 2x, 4x, ... capped at max; reset() after a success. Same policy as the ingestor.
class Backoff {
 public:
  Backoff(uint32_t initialMs, uint32_t maxMs) : initial_(initialMs), max_(maxMs), next_(initialMs) {}
  uint32_t next();
  void reset() { next_ = initial_; }

 private:
  uint32_t initial_;
  uint32_t max_;
  uint32_t next_;
};

}  // namespace fermon

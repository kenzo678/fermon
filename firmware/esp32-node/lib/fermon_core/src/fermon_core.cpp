#include "fermon_core.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace fermon {

namespace {

constexpr size_t kMaxIdLength = 64;
constexpr float kMinTemperature = -20.0f;  // server limits for temperature
constexpr float kMaxTemperature = 100.0f;
constexpr float kMaxPressureBar = 10.0f;      // server limit for pressure
constexpr float kZeroNoiseBar = 0.05f;        // negatives down to this are noise around zero
constexpr float kMpxOffsetRatio = 0.04f;      // MPX5999D datasheet
constexpr float kMpxRatioPerKpa = 0.000901f;  // MPX5999D datasheet
constexpr float kAdcMax = 1023.0f;            // Nano 10-bit ADC

// Days since 1970-01-01 -> civil date (Howard Hinnant's algorithm). Avoids gmtime(), whose time_t
// is 32-bit on some ESP32 toolchains.
void civilFromDays(int64_t z, int* year, unsigned* month, unsigned* day) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  *day = doy - (153 * mp + 2) / 5 + 1;
  *month = mp < 10 ? mp + 3 : mp - 9;
  *year = static_cast<int>(yoe + era * 400 + (*month <= 2 ? 1 : 0));
}

bool isIdChar(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
         c == '_' || c == '.';
}

bool fits(int written, size_t outLen) { return written > 0 && static_cast<size_t>(written) < outLen; }

}  // namespace

bool isClockValid(int64_t epochSeconds) { return epochSeconds >= kEarliestValidEpoch; }

bool formatIsoUtc(int64_t epochSeconds, char* out, size_t outLen) {
  if (out == nullptr || epochSeconds < 0) return false;
  const int64_t days = epochSeconds / 86400;
  const int64_t secs = epochSeconds % 86400;
  int year;
  unsigned month, day;
  civilFromDays(days, &year, &month, &day);
  const int written = snprintf(out, outLen, "%04d-%02u-%02uT%02u:%02u:%02uZ", year, month, day,
                               static_cast<unsigned>(secs / 3600),
                               static_cast<unsigned>((secs % 3600) / 60),
                               static_cast<unsigned>(secs % 60));
  return fits(written, outLen);
}

bool isValidId(const char* id) {
  if (id == nullptr || *id == '\0') return false;
  size_t len = 0;
  for (const char* p = id; *p; ++p) {
    if (!isIdChar(*p) || ++len > kMaxIdLength) return false;
  }
  return true;
}

const char* measurementName(Measurement m) {
  return m == Measurement::Temperature ? "temperature" : "pressure";
}

const char* unitName(Measurement m) { return m == Measurement::Temperature ? "celsius" : "bar"; }

const char* sensorSuffix(Measurement m) {
  return m == Measurement::Temperature ? "temp" : "pressure";
}

bool buildTopic(const char* prefix, const char* tankId, char* out, size_t outLen) {
  if (out == nullptr || !isValidId(prefix) || !isValidId(tankId)) return false;
  return fits(snprintf(out, outLen, "%s/tanks/%s/readings", prefix, tankId), outLen);
}

bool buildPayload(const char* tankId, const Reading& reading, char* out, size_t outLen) {
  if (out == nullptr || !isValidId(tankId) || !isfinite(reading.value) ||
      !isClockValid(reading.recordedAt)) {
    return false;
  }
  char recordedAt[21];
  if (!formatIsoUtc(reading.recordedAt, recordedAt, sizeof recordedAt)) return false;
  const int written = snprintf(
      out, outLen,
      "{\"sensor_id\":\"%s-%s\",\"measurement\":\"%s\",\"value\":%.2f,\"unit\":\"%s\","
      "\"recorded_at\":\"%s\"}",
      tankId, sensorSuffix(reading.measurement), measurementName(reading.measurement),
      static_cast<double>(reading.value), unitName(reading.measurement), recordedAt);
  return fits(written, outLen);
}

bool isPlausibleTemperature(float celsius) {
  if (!isfinite(celsius) || celsius == 85.0f) return false;
  return celsius >= kMinTemperature && celsius <= kMaxTemperature;
}

float ratioToRawBar(float ratio) {
  const float kpa = (ratio - kMpxOffsetRatio) / kMpxRatioPerKpa;
  return kpa / 100.0f;
}

bool calibratedBar(float ratio, const PressureCalibration& cal, float* outBar) {
  if (outBar == nullptr || !isfinite(ratio)) return false;
  float bar = (ratioToRawBar(ratio) - cal.zeroOffsetBar) * cal.gain;
  if (!isfinite(bar)) return false;
  if (bar < 0.0f) {
    if (bar < -kZeroNoiseBar) return false;
    bar = 0.0f;
  }
  if (bar > kMaxPressureBar) return false;
  *outBar = bar;
  return true;
}

bool parsePressureLine(const char* line, float* outRatio) {
  static const char kPrefix[] = "ADC ";
  if (line == nullptr || outRatio == nullptr) return false;
  if (strncmp(line, kPrefix, sizeof kPrefix - 1) != 0) return false;
  const char* number = line + sizeof kPrefix - 1;
  if (*number == '\0') return false;
  char* end = nullptr;
  const float counts = strtof(number, &end);
  if (end == number || *end != '\0' || !isfinite(counts)) return false;
  if (counts < 0.0f || counts > kAdcMax) return false;
  *outRatio = counts / kAdcMax;
  return true;
}

bool LineBuffer::feed(char c) {
  if (c == '\r') return false;
  if (c == '\n') {
    const bool complete = !overflow_ && len_ > 0;
    buf_[len_] = '\0';
    len_ = 0;
    overflow_ = false;
    return complete;
  }
  if (len_ >= kMax) {
    overflow_ = true;
    return false;
  }
  buf_[len_++] = c;
  return false;
}

uint32_t Backoff::next() {
  const uint32_t current = next_;
  next_ = (next_ > max_ / 2) ? max_ : next_ * 2;
  return current < max_ ? current : max_;
}

}  // namespace fermon

#include "nano_core.h"

#include <stdio.h>

namespace nano {

namespace {

constexpr uint16_t kMaxTenths = kAdcMax * 10;
// MPX5999D datasheet; keep in step with fermon_core (the native tests compare both).
constexpr float kMpxOffsetRatio = 0.04f;
constexpr float kMpxRatioPerKpa = 0.000901f;
// Below 10 or above 1013 counts: outside what the sensor can output (0.2-4.7 V of 5 V).
constexpr uint16_t kLowRailTenths = 100;
constexpr uint16_t kHighRailTenths = 10130;

bool fits(int written, size_t outLen) { return written > 0 && static_cast<size_t>(written) < outLen; }

}  // namespace

uint16_t averageTenths(uint32_t sum, uint16_t samples) {
  if (samples == 0) return 0;
  return static_cast<uint16_t>((sum * 10 + samples / 2) / samples);
}

bool formatAdcLine(uint16_t tenths, char* out, size_t outLen) {
  if (out == nullptr || tenths > kMaxTenths) return false;
  const int written = snprintf(out, outLen, "ADC %u.%u", static_cast<unsigned>(tenths / 10),
                               static_cast<unsigned>(tenths % 10));
  return fits(written, outLen);
}

int16_t rawCentibar(uint16_t tenths) {
  const float ratio = tenths / static_cast<float>(kMaxTenths);
  const float kpa = (ratio - kMpxOffsetRatio) / kMpxRatioPerKpa;  // 1 kPa = 1 centibar
  return static_cast<int16_t>(kpa >= 0 ? kpa + 0.5f : kpa - 0.5f);
}

bool formatCentibar(int16_t centibar, char* out, size_t outLen) {
  if (out == nullptr) return false;
  const bool negative = centibar < 0;
  const unsigned magnitude = static_cast<unsigned>(negative ? -centibar : centibar);
  const int written =
      snprintf(out, outLen, "%s%u.%02u", negative ? "-" : "", magnitude / 100, magnitude % 100);
  return fits(written, outLen);
}

bool isAtRail(uint16_t tenths) { return tenths < kLowRailTenths || tenths > kHighRailTenths; }

}  // namespace nano

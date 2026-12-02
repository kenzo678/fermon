// Hardware-independent logic of the Nano pressure board, unit-tested natively. AVR's printf has no
// %f, so values are formatted from integers.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace nano {

constexpr uint16_t kAdcMax = 1023;
constexpr uint8_t kSamplesPerLine = 64;  // oversampling: 64 x 1023 fits easily in uint32_t

// Average of `samples` ADC readings summed in `sum`, in tenths of a count, rounded (0..10230).
// 0 samples gives 0.
uint16_t averageTenths(uint32_t sum, uint16_t samples);

// "ADC <counts>" with one decimal, e.g. "ADC 133.1" (no line ending: the sketch adds it).
// This is the line lib/fermon_core's parsePressureLine reads on the ESP32.
bool formatAdcLine(uint16_t tenths, char* out, size_t outLen);

// Uncalibrated gauge pressure for the local display, in hundredths of a bar (may be negative).
// Same MPX5999D transfer function as the ESP32 node: Vout = Vs * (0.000901 * P_kPa + 0.04).
// The calibrated value (zero and gain) is only known on the ESP32.
int16_t rawCentibar(uint16_t tenths);

// "-0.05", "1.20", "10.62": hundredths of a bar as text.
bool formatCentibar(int16_t centibar, char* out, size_t outLen);

// True when the reading is stuck at a rail: sensor unplugged, unpowered or shorted.
bool isAtRail(uint16_t tenths);

}  // namespace nano

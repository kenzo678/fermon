#include <unity.h>

#include "fermon_core.h"  // the ESP32 node's side of the serial contract
#include "nano_core.h"

using namespace nano;

void setUp() {}
void tearDown() {}

void test_average_tenths_rounds() {
  TEST_ASSERT_EQUAL_UINT16(1331, averageTenths(13309 * 64 / 100, 64));  // 133.09 counts -> 1331 tenths
  TEST_ASSERT_EQUAL_UINT16(5000, averageTenths(500 * 64, 64));
  TEST_ASSERT_EQUAL_UINT16(10230, averageTenths(1023UL * 64, 64));
  TEST_ASSERT_EQUAL_UINT16(0, averageTenths(0, 64));
  TEST_ASSERT_EQUAL_UINT16(0, averageTenths(1000, 0));  // no samples
  TEST_ASSERT_EQUAL_UINT16(15, averageTenths(3, 2));     // 1.5 counts
}

void test_format_adc_line() {
  char out[16];
  TEST_ASSERT_TRUE(formatAdcLine(1331, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("ADC 133.1", out);
  TEST_ASSERT_TRUE(formatAdcLine(0, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("ADC 0.0", out);
  TEST_ASSERT_TRUE(formatAdcLine(10230, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("ADC 1023.0", out);
}

void test_format_adc_line_rejects_bad_input() {
  char out[16];
  TEST_ASSERT_FALSE(formatAdcLine(10231, out, sizeof out));  // above the ADC range
  char small[8];
  TEST_ASSERT_FALSE(formatAdcLine(1331, small, sizeof small));
}

// The contract: every line the Nano can send is read by the ESP32 as tenths / 10230.
void test_esp32_parses_every_line_the_nano_sends() {
  char line[16];
  for (uint16_t tenths = 0; tenths <= 10230; ++tenths) {
    TEST_ASSERT_TRUE(formatAdcLine(tenths, line, sizeof line));
    float ratio = -1;
    TEST_ASSERT_TRUE_MESSAGE(fermon::parsePressureLine(line, &ratio), line);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, tenths / 10230.0f, ratio);
  }
}

void test_raw_centibar_matches_the_esp32_conversion() {
  for (uint16_t tenths = 0; tenths <= 10230; tenths += 7) {
    const float expectedBar = fermon::ratioToRawBar(tenths / 10230.0f);
    TEST_ASSERT_INT16_WITHIN(1, static_cast<int16_t>(expectedBar * 100.0f), rawCentibar(tenths));
  }
}

void test_raw_centibar_known_points() {
  TEST_ASSERT_INT16_WITHIN(1, 0, rawCentibar(409));     // 0.04 ratio: atmospheric
  TEST_ASSERT_INT16_WITHIN(1, 100, rawCentibar(1331));  // 0.1301 ratio: 1 bar
}

void test_format_centibar() {
  char out[8];
  TEST_ASSERT_TRUE(formatCentibar(120, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("1.20", out);
  TEST_ASSERT_TRUE(formatCentibar(0, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("0.00", out);
  TEST_ASSERT_TRUE(formatCentibar(-5, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("-0.05", out);
  TEST_ASSERT_TRUE(formatCentibar(-120, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("-1.20", out);
  TEST_ASSERT_TRUE(formatCentibar(1062, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("10.62", out);
  char small[4];
  TEST_ASSERT_FALSE(formatCentibar(1062, small, sizeof small));
}

void test_rails() {
  TEST_ASSERT_TRUE(isAtRail(0));
  TEST_ASSERT_TRUE(isAtRail(10230));
  TEST_ASSERT_FALSE(isAtRail(409));    // atmospheric (0.2 V)
  TEST_ASSERT_FALSE(isAtRail(9611));   // ~4.7 V, the sensor's full scale
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_average_tenths_rounds);
  RUN_TEST(test_format_adc_line);
  RUN_TEST(test_format_adc_line_rejects_bad_input);
  RUN_TEST(test_esp32_parses_every_line_the_nano_sends);
  RUN_TEST(test_raw_centibar_matches_the_esp32_conversion);
  RUN_TEST(test_raw_centibar_known_points);
  RUN_TEST(test_format_centibar);
  RUN_TEST(test_rails);
  return UNITY_END();
}

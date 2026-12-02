#include <math.h>
#include <string.h>
#include <unity.h>

#include "fermon_core.h"

using namespace fermon;

void setUp() {}
void tearDown() {}

// --- time ---

void test_clock_validity_matches_the_server_floor() {
  TEST_ASSERT_FALSE(isClockValid(0));           // ESP32 without NTP
  TEST_ASSERT_FALSE(isClockValid(946684800));   // 2000-01-01, DS3231 without battery
  TEST_ASSERT_FALSE(isClockValid(kEarliestValidEpoch - 1));
  TEST_ASSERT_TRUE(isClockValid(kEarliestValidEpoch));
  TEST_ASSERT_TRUE(isClockValid(1796126400));   // 2026-12-01T12:00:00Z
}

void test_format_iso_utc() {
  char out[21];
  TEST_ASSERT_TRUE(formatIsoUtc(1796126400, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("2026-12-01T12:00:00Z", out);
  TEST_ASSERT_TRUE(formatIsoUtc(kEarliestValidEpoch, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("2025-01-01T00:00:00Z", out);
}

void test_format_iso_utc_needs_room() {
  char out[20];
  TEST_ASSERT_FALSE(formatIsoUtc(1796126400, out, sizeof out));
}

// --- identifiers and contract ---

void test_valid_ids() {
  TEST_ASSERT_TRUE(isValidId("tank-esp32"));
  TEST_ASSERT_TRUE(isValidId("Tank_1.a"));
  TEST_ASSERT_FALSE(isValidId(""));
  TEST_ASSERT_FALSE(isValidId(nullptr));
  TEST_ASSERT_FALSE(isValidId("tank/1"));  // would change the topic
  TEST_ASSERT_FALSE(isValidId("tank+"));
  TEST_ASSERT_FALSE(isValidId("tank 1"));
  TEST_ASSERT_FALSE(isValidId("ta\"nk"));  // would break the JSON
  char longId[66];
  memset(longId, 'a', 65);
  longId[65] = '\0';
  TEST_ASSERT_FALSE(isValidId(longId));
}

void test_measurement_names_match_the_server_contract() {
  TEST_ASSERT_EQUAL_STRING("temperature", measurementName(Measurement::Temperature));
  TEST_ASSERT_EQUAL_STRING("celsius", unitName(Measurement::Temperature));
  TEST_ASSERT_EQUAL_STRING("pressure", measurementName(Measurement::Pressure));
  TEST_ASSERT_EQUAL_STRING("bar", unitName(Measurement::Pressure));
  TEST_ASSERT_EQUAL_STRING("temp", sensorSuffix(Measurement::Temperature));
  TEST_ASSERT_EQUAL_STRING("pressure", sensorSuffix(Measurement::Pressure));
}

void test_build_topic() {
  char out[64];
  TEST_ASSERT_TRUE(buildTopic("fermon", "tank-esp32", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("fermon/tanks/tank-esp32/readings", out);
}

void test_build_topic_rejects_bad_ids_and_small_buffers() {
  char out[64];
  TEST_ASSERT_FALSE(buildTopic("fermon", "tank/1", out, sizeof out));
  char small[10];
  TEST_ASSERT_FALSE(buildTopic("fermon", "tank-esp32", small, sizeof small));
}

void test_build_temperature_payload() {
  char out[192];
  Reading r{Measurement::Temperature, 21.256f, 1796126400};
  TEST_ASSERT_TRUE(buildPayload("tank-esp32", r, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(
      "{\"sensor_id\":\"tank-esp32-temp\",\"measurement\":\"temperature\",\"value\":21.26,"
      "\"unit\":\"celsius\",\"recorded_at\":\"2026-12-01T12:00:00Z\"}",
      out);
}

void test_build_pressure_payload() {
  char out[192];
  Reading r{Measurement::Pressure, 1.2f, 1796126400};
  TEST_ASSERT_TRUE(buildPayload("tank-esp32", r, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(
      "{\"sensor_id\":\"tank-esp32-pressure\",\"measurement\":\"pressure\",\"value\":1.20,"
      "\"unit\":\"bar\",\"recorded_at\":\"2026-12-01T12:00:00Z\"}",
      out);
}

void test_build_payload_rejects_what_the_server_would_reject() {
  char out[192];
  TEST_ASSERT_FALSE(buildPayload("tank-esp32", {Measurement::Temperature, NAN, 1796126400}, out,
                                 sizeof out));
  TEST_ASSERT_FALSE(
      buildPayload("tank-esp32", {Measurement::Temperature, 20.0f, 0}, out, sizeof out));
  TEST_ASSERT_FALSE(
      buildPayload("bad id", {Measurement::Temperature, 20.0f, 1796126400}, out, sizeof out));
  char small[40];
  TEST_ASSERT_FALSE(buildPayload("tank-esp32", {Measurement::Temperature, 20.0f, 1796126400},
                                 small, sizeof small));
}

// --- queue ---

void test_queue_is_fifo() {
  ReadingQueue<3> q;
  TEST_ASSERT_TRUE(q.empty());
  q.push({Measurement::Temperature, 1.0f, 1});
  q.push({Measurement::Temperature, 2.0f, 2});
  TEST_ASSERT_EQUAL(2, q.size());
  TEST_ASSERT_EQUAL_FLOAT(1.0f, q.front().value);
  q.pop();
  TEST_ASSERT_EQUAL_FLOAT(2.0f, q.front().value);
  q.pop();
  TEST_ASSERT_TRUE(q.empty());
  q.pop();  // popping an empty queue is harmless
  TEST_ASSERT_TRUE(q.empty());
}

void test_full_queue_drops_the_oldest() {
  ReadingQueue<2> q;
  TEST_ASSERT_TRUE(q.push({Measurement::Temperature, 1.0f, 1}));
  TEST_ASSERT_TRUE(q.push({Measurement::Temperature, 2.0f, 2}));
  TEST_ASSERT_FALSE(q.push({Measurement::Temperature, 3.0f, 3}));
  TEST_ASSERT_EQUAL(2, q.size());
  TEST_ASSERT_EQUAL_UINT32(1, q.droppedCount());
  TEST_ASSERT_EQUAL_FLOAT(2.0f, q.front().value);
  q.pop();
  TEST_ASSERT_EQUAL_FLOAT(3.0f, q.front().value);
}

// --- DS18B20 ---

void test_plausible_temperatures() {
  TEST_ASSERT_TRUE(isPlausibleTemperature(18.5f));
  TEST_ASSERT_TRUE(isPlausibleTemperature(-20.0f));
  TEST_ASSERT_TRUE(isPlausibleTemperature(100.0f));
  TEST_ASSERT_FALSE(isPlausibleTemperature(-127.0f));  // DEVICE_DISCONNECTED_C
  TEST_ASSERT_FALSE(isPlausibleTemperature(85.0f));    // power-on value
  TEST_ASSERT_FALSE(isPlausibleTemperature(NAN));
  TEST_ASSERT_FALSE(isPlausibleTemperature(-20.5f));
  TEST_ASSERT_FALSE(isPlausibleTemperature(100.5f));
}

// --- pressure ---

void test_ratio_to_raw_bar_follows_the_datasheet() {
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, ratioToRawBar(0.04f));
  // 0.04 + 0.000901 * 100 kPa = 0.1301 -> 1 bar
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, ratioToRawBar(0.1301f));
}

void test_calibrated_bar_applies_zero_and_gain() {
  float bar = -1;
  PressureCalibration cal;
  cal.zeroOffsetBar = 0.1f;
  cal.gain = 1.1f;
  TEST_ASSERT_TRUE(calibratedBar(0.1301f, cal, &bar));  // raw 1.0 bar
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.99f, bar);         // (1.0 - 0.1) * 1.1
}

void test_calibrated_bar_clamps_noise_around_zero() {
  float bar = -1;
  PressureCalibration cal;
  cal.zeroOffsetBar = 0.03f;
  TEST_ASSERT_TRUE(calibratedBar(0.04f, cal, &bar));  // raw 0 -> -0.03 after zero
  TEST_ASSERT_EQUAL_FLOAT(0.0f, bar);
}

void test_calibrated_bar_rejects_out_of_range() {
  float bar = 0;
  PressureCalibration cal;
  TEST_ASSERT_FALSE(calibratedBar(0.0f, cal, &bar));  // -0.44 bar: sensor fault or bad wiring
  TEST_ASSERT_FALSE(calibratedBar(1.0f, cal, &bar));  // 10.6 bar: above the server limit
  TEST_ASSERT_FALSE(calibratedBar(NAN, cal, &bar));
}

void test_parse_pressure_line() {
  float ratio = -1;
  TEST_ASSERT_TRUE(parsePressureLine("ADC 1023", &ratio));
  TEST_ASSERT_FLOAT_WITHIN(0.0001f, 1.0f, ratio);
  TEST_ASSERT_TRUE(parsePressureLine("ADC 133.1", &ratio));
  TEST_ASSERT_FLOAT_WITHIN(0.0001f, 133.1f / 1023.0f, ratio);
}

void test_parse_pressure_line_rejects_garbage() {
  float ratio = 0;
  TEST_ASSERT_FALSE(parsePressureLine("", &ratio));
  TEST_ASSERT_FALSE(parsePressureLine("ADC", &ratio));
  TEST_ASSERT_FALSE(parsePressureLine("ADC abc", &ratio));
  TEST_ASSERT_FALSE(parsePressureLine("ADC 12x", &ratio));
  TEST_ASSERT_FALSE(parsePressureLine("ADC -1", &ratio));
  TEST_ASSERT_FALSE(parsePressureLine("ADC 1024", &ratio));
  TEST_ASSERT_FALSE(parsePressureLine("XYZ 100", &ratio));
  TEST_ASSERT_FALSE(parsePressureLine(nullptr, &ratio));
}

void test_line_buffer_splits_lines_and_ignores_cr() {
  LineBuffer lb;
  const char* input = "ADC 1\r\nADC 2\n";
  int lines = 0;
  for (const char* p = input; *p; ++p) {
    if (lb.feed(*p)) {
      ++lines;
      TEST_ASSERT_EQUAL_STRING(lines == 1 ? "ADC 1" : "ADC 2", lb.line());
    }
  }
  TEST_ASSERT_EQUAL(2, lines);
}

void test_line_buffer_discards_overlong_lines() {
  LineBuffer lb;
  for (size_t i = 0; i < LineBuffer::kMax + 10; ++i) TEST_ASSERT_FALSE(lb.feed('9'));
  TEST_ASSERT_FALSE(lb.feed('\n'));  // the overlong line is dropped, not returned truncated
  const char* next = "ADC 5\n";
  bool got = false;
  for (const char* p = next; *p; ++p) got = lb.feed(*p);
  TEST_ASSERT_TRUE(got);
  TEST_ASSERT_EQUAL_STRING("ADC 5", lb.line());
}

// --- backoff ---

void test_backoff_doubles_caps_and_resets() {
  Backoff b(1000, 30000);
  const uint32_t expected[] = {1000, 2000, 4000, 8000, 16000, 30000, 30000};
  for (uint32_t e : expected) TEST_ASSERT_EQUAL_UINT32(e, b.next());
  b.reset();
  TEST_ASSERT_EQUAL_UINT32(1000, b.next());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_clock_validity_matches_the_server_floor);
  RUN_TEST(test_format_iso_utc);
  RUN_TEST(test_format_iso_utc_needs_room);
  RUN_TEST(test_valid_ids);
  RUN_TEST(test_measurement_names_match_the_server_contract);
  RUN_TEST(test_build_topic);
  RUN_TEST(test_build_topic_rejects_bad_ids_and_small_buffers);
  RUN_TEST(test_build_temperature_payload);
  RUN_TEST(test_build_pressure_payload);
  RUN_TEST(test_build_payload_rejects_what_the_server_would_reject);
  RUN_TEST(test_queue_is_fifo);
  RUN_TEST(test_full_queue_drops_the_oldest);
  RUN_TEST(test_plausible_temperatures);
  RUN_TEST(test_ratio_to_raw_bar_follows_the_datasheet);
  RUN_TEST(test_calibrated_bar_applies_zero_and_gain);
  RUN_TEST(test_calibrated_bar_clamps_noise_around_zero);
  RUN_TEST(test_calibrated_bar_rejects_out_of_range);
  RUN_TEST(test_parse_pressure_line);
  RUN_TEST(test_parse_pressure_line_rejects_garbage);
  RUN_TEST(test_line_buffer_splits_lines_and_ignores_cr);
  RUN_TEST(test_line_buffer_discards_overlong_lines);
  RUN_TEST(test_backoff_doubles_caps_and_resets);
  return UNITY_END();
}

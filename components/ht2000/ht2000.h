#pragma once

#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/time/real_time_clock.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/usb_host/usb_host.h"
#include "esphome/core/component.h"
#include "esphome/core/optional.h"

#include <array>
#include <atomic>
#include <deque>
#include <vector>

namespace esphome::ht2000 {

/// Editable fields of the parameter block (vendor "Set Param"), see README.
enum ParamField : uint8_t {
  PARAM_TEMPERATURE_ALARM_LOW,   // °C
  PARAM_TEMPERATURE_ALARM_HIGH,  // °C
  PARAM_HUMIDITY_ALARM_LOW,      // %
  PARAM_HUMIDITY_ALARM_HIGH,     // %
  PARAM_CO2_ALARM,               // ppm, 1..9999
  PARAM_LOG_INTERVAL,            // 1..255 (in PARAM_LOG_INTERVAL_UNIT)
  PARAM_LOG_INTERVAL_UNIT,       // 0 = sec, 1 = min, 2 = hour
  PARAM_LOG_SIZE,                // 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 12700
  PARAM_START_IMMEDIATELY,       // 0 = REC key, 1 = immediately
  PARAM_FAHRENHEIT,              // 0 = °C, 1 = °F (display only)
  PARAM_RECORD_LED,              // 0 = off, 1 = "testing", 5/10/20/30/60 = flash every N s
  PARAM_ALARM_LED,               // 0 = off, 1 = slow, 2 = fast
  PARAM_COUNT,
};

/// HT2000 CO2 / temperature / humidity meter (Silicon Labs HID, 10C4:82CD).
/// Polls a HID Feature report over EP0 and decodes it.
class HT2000 : public usb_host::USBClient {
 public:
  HT2000(uint16_t vid, uint16_t pid) : USBClient(vid, pid) {}

  void setup() override;
  void loop() override;
  void dump_config() override;

  /// Poll the meter now, outside the update interval (e.g. from a button or API action).
  void update() { this->request_report_(this->report_id_); }
  /// Read the parameter blocks (dump_reports) once and log them as hex.
  void dump_reports();
  /// Set the meter clock from time_id (vendor "Set Time", output report 1). Refused while recording.
  void sync_time();
  /// Stage a parameter change (validated). Nothing is sent until apply_settings().
  bool set_param(ParamField field, float value);
  /// Current value: the staged one if any, else the one read from the meter (parameter block 6).
  optional<float> get_param(ParamField field) const;
  /// Number of staged changes.
  size_t staged_count() const;
  void discard_settings();
  /// Send all staged changes with one Set Param (output report 2): read-modify-write of
  /// parameter block 6, time zone and parameter time refreshed like the vendor tool does.
  /// ERASES THE METER LOG. Refused if the block layout check fails.
  void apply_settings();
  /// Shortcut: stage the CO2 alarm and apply immediately.
  void set_co2_alarm(uint16_t ppm) {
    if (this->set_param(PARAM_CO2_ALARM, ppm))
      this->apply_settings();
  }

  void set_update_interval(uint32_t ms) { this->update_interval_ = ms; }
  void set_report_id(uint8_t id) { this->report_id_ = id; }
  void set_report_length(uint16_t len) { this->report_length_ = len; }
  void add_dump_report(uint8_t id) { this->dump_report_ids_.push_back(id); }

  void set_temperature_sensor(sensor::Sensor *s) { this->temperature_sensor_ = s; }
  void set_humidity_sensor(sensor::Sensor *s) { this->humidity_sensor_ = s; }
  void set_co2_sensor(sensor::Sensor *s) { this->co2_sensor_ = s; }
  void set_temperature_alarm_low_sensor(sensor::Sensor *s) { this->temperature_alarm_low_sensor_ = s; }
  void set_temperature_alarm_high_sensor(sensor::Sensor *s) { this->temperature_alarm_high_sensor_ = s; }
  void set_humidity_alarm_low_sensor(sensor::Sensor *s) { this->humidity_alarm_low_sensor_ = s; }
  void set_humidity_alarm_high_sensor(sensor::Sensor *s) { this->humidity_alarm_high_sensor_ = s; }
  void set_co2_alarm_sensor(sensor::Sensor *s) { this->co2_alarm_sensor_ = s; }
  void set_record_count_sensor(sensor::Sensor *s) { this->record_count_sensor_ = s; }
  void set_device_clock_text_sensor(text_sensor::TextSensor *s) { this->device_clock_text_sensor_ = s; }
  void set_recording_binary_sensor(binary_sensor::BinarySensor *s) { this->recording_binary_sensor_ = s; }
  void set_fahrenheit_binary_sensor(binary_sensor::BinarySensor *s) { this->fahrenheit_binary_sensor_ = s; }
  void set_time(time::RealTimeClock *t) { this->time_ = t; }

 protected:
  static constexpr size_t MAX_REPORT = 255;

  void on_connected() override;
  void on_disconnected() override;

  static constexpr size_t CHUNK_SIZE = 59;
  static constexpr size_t PARAM_BLOCK_SIZE = 88;
  static constexpr uint8_t MAX_CHUNK_READS = 4;

  void request_report_(uint8_t report_id);
  void request_next_dump_();
  void handle_report_();
  void handle_param_chunk_(uint8_t id, const uint8_t *b, size_t n);
  void send_output_report_(const uint8_t *data, size_t len);
  void send_next_output_();
  void decode_status_(const uint8_t *b, size_t n);
  static void publish_(sensor::Sensor *s, float value);
  static void publish_if_changed_(sensor::Sensor *s, float value);

  uint32_t update_interval_{30000};
  uint8_t report_id_{5};
  uint16_t report_length_{64};
  std::vector<uint8_t> dump_report_ids_;
  std::deque<uint8_t> pending_dumps_;  // main loop only
  // Parameter block being assembled from two alternating chunks (main loop only).
  std::array<uint8_t, 2 * CHUNK_SIZE> param_buf_{};
  uint8_t param_chunks_{0};  // bit i = chunk i received
  uint8_t param_reads_{0};
  // Last complete parameter block 6 (the set the vendor tool edits), wire format.
  std::array<uint8_t, 2 * CHUNK_SIZE> block6_{};
  bool block6_valid_{false};
  int32_t status_co2_alarm_{-1};  // from the last status report
  std::array<int32_t, PARAM_COUNT> staged_{};  // raw value per field, -1 = not staged
  bool staged_init_{false};
  std::deque<std::array<uint8_t, 61>> pending_out_;  // output reports to send in order
  // From the last status report; -1 = unknown.
  int8_t recording_{-1};

  sensor::Sensor *temperature_sensor_{nullptr};
  sensor::Sensor *humidity_sensor_{nullptr};
  sensor::Sensor *co2_sensor_{nullptr};
  sensor::Sensor *temperature_alarm_low_sensor_{nullptr};
  sensor::Sensor *temperature_alarm_high_sensor_{nullptr};
  sensor::Sensor *humidity_alarm_low_sensor_{nullptr};
  sensor::Sensor *humidity_alarm_high_sensor_{nullptr};
  sensor::Sensor *co2_alarm_sensor_{nullptr};
  sensor::Sensor *record_count_sensor_{nullptr};
  text_sensor::TextSensor *device_clock_text_sensor_{nullptr};
  binary_sensor::BinarySensor *recording_binary_sensor_{nullptr};
  binary_sensor::BinarySensor *fahrenheit_binary_sensor_{nullptr};
  time::RealTimeClock *time_{nullptr};

  // Written by the USB task, consumed by the main loop.
  std::array<uint8_t, MAX_REPORT> rx_buf_{};
  size_t rx_len_{0};
  bool rx_ok_{false};
  uint16_t rx_status_{0};
  uint8_t rx_report_id_{0};
  bool rx_is_out_{false};  // completion of an output report (no payload)
  std::atomic<bool> rx_ready_{false};
  std::atomic<bool> in_flight_{false};
};

}  // namespace esphome::ht2000
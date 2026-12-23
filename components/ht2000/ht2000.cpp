#include "ht2000.h"

#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#include "esphome/core/time.h"

#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace esphome::ht2000 {

static const char *const TAG = "ht2000";

// HID class request
static constexpr uint8_t HID_GET_REPORT = 0x01;
static constexpr uint8_t HID_SET_REPORT = 0x09;
static constexpr uint8_t HID_REPORT_TYPE_OUTPUT = 0x02;
static constexpr uint8_t HID_REPORT_TYPE_FEATURE = 0x03;
// Reports are 61 bytes including the report ID (HID descriptor of the meter).
static constexpr size_t OUT_REPORT_SIZE = 61;
// Vendor tool commands (output reports), see README.
static constexpr uint8_t CMD_SET_TIME = 1;
static constexpr uint8_t CMD_SET_PARAM = 2;
// Parameter block fields (wire format, big endian), see README.
static constexpr size_t PB_START_TIME = 0x42;  // u32 Unix time, written by the tool on Set Param
static constexpr size_t PB_CO2_ALARM = 0x4F;   // u16 ppm
static constexpr uint16_t HID_INTERFACE = 0;

// Meter range is 0..9999 ppm; 9999 means "invalid / over range".
static constexpr uint16_t CO2_OUT_OF_RANGE = 9999;

// Status report (id 5) layout, big endian. Sources: HT2000Lib, globalblindspot.blogspot.com.
// Verified on a real meter: temperature, humidity, CO2 and the clock match the display;
// CO2 alarm at 28..29 matches the value set on the meter (2200 ppm). HT2000Lib's CO2 alarm
// offsets (22 / 26) are wrong. See README.md for reports 6 and 7.
static constexpr size_t OFF_CLOCK = 1;        // u32, device clock, see CLOCK_OFFSET
static constexpr size_t OFF_RECORDS = 5;      // u16, records stored in the log
static constexpr size_t OFF_TEMP = 7;         // u16, (raw - 400) / 10 °C
static constexpr size_t OFF_RH = 9;           // u16, raw / 10 %
static constexpr size_t OFF_TEMP_ALM_LO = 11;  // u16, temperature encoding
static constexpr size_t OFF_TEMP_ALM_HI = 13;
static constexpr size_t OFF_RH_ALM_LO = 15;  // u16, humidity encoding
static constexpr size_t OFF_RH_ALM_HI = 17;
static constexpr size_t OFF_UNIT = 19;       // low nibble 1 = display in °F (values stay °C)
static constexpr size_t OFF_PARAM_FLAGS = 20;  // bit 0 / bit 1: parameter sets 6 / 7 present
static constexpr size_t OFF_RECORDING = 21;    // != 0: log recording in progress
static constexpr size_t OFF_CO2 = 24;      // u16, ppm
static constexpr size_t OFF_CO2_ALM = 28;  // u16, ppm
static constexpr size_t MIN_STATUS_LEN = OFF_CO2 + 2;

// Device clock = seconds, linear (+1/s), shifted from Unix time. Measured on a real meter:
// raw 0xE10F6B8C <-> display 2026-02-21 18:51:33 (accurate to a few seconds), re-checked
// 5m42s later. The globalblindspot blog quotes 2004450700: exactly 3 d 2 h off, likely a
// differently set clock / time zone on that unit.
static constexpr uint32_t CLOCK_OFFSET = 2004184279UL;

static inline uint16_t be16(const uint8_t *b, size_t off) { return encode_uint16(b[off], b[off + 1]); }
static inline float decode_temp(uint16_t raw) { return (static_cast<int>(raw) - 400) / 10.0f; }

void HT2000::setup() {
  USBClient::setup();
  this->set_interval("poll", this->update_interval_, [this]() { this->request_report_(this->report_id_); });
}

void HT2000::on_connected() {
  ESP_LOGI(TAG, "HT2000 connected, requesting first report");
  this->request_report_(this->report_id_);
  // Diagnostic reports follow once the status report has been handled.
  this->pending_dumps_.assign(this->dump_report_ids_.begin(), this->dump_report_ids_.end());
  this->param_reads_ = 0;
}

void HT2000::on_disconnected() {
  this->in_flight_.store(false);
  this->rx_ready_.store(false);
  this->pending_dumps_.clear();
  this->recording_ = -1;
  this->block6_valid_ = false;
  this->status_co2_alarm_ = -1;
  this->pending_out_.clear();
  for (auto *s : {this->temperature_sensor_, this->humidity_sensor_, this->co2_sensor_}) {
    if (s != nullptr)
      s->publish_state(NAN);
  }
  USBClient::on_disconnected();
}

void HT2000::dump_reports() {
  if (this->dump_report_ids_.empty()) {
    ESP_LOGW(TAG, "No dump_reports configured");
    return;
  }
  this->pending_dumps_.assign(this->dump_report_ids_.begin(), this->dump_report_ids_.end());
  this->param_reads_ = 0;
  if (!this->in_flight_.load())
    this->request_next_dump_();
}

void HT2000::request_next_dump_() {
  if (this->pending_dumps_.empty() || this->in_flight_.load())
    return;
  // The front entry stays queued until both chunks of its parameter block were read.
  this->request_report_(this->pending_dumps_.front());
}

void HT2000::handle_param_chunk_(uint8_t id, const uint8_t *b, size_t n) {
  // Each read returns the next chunk: [id, chunk index, 59 bytes]; two chunks = one block.
  if (this->param_reads_ == 0)
    this->param_chunks_ = 0;
  this->param_reads_++;
  if (n >= 2 + CHUNK_SIZE && b[1] < 2) {
    std::memcpy(&this->param_buf_[b[1] * CHUNK_SIZE], b + 2, CHUNK_SIZE);
    this->param_chunks_ |= 1 << b[1];
  } else {
    char hex[format_hex_pretty_size(MAX_REPORT)];
    ESP_LOGW(TAG, "Report %u: unexpected chunk (%u bytes): %s", id, (unsigned) n, format_hex_pretty_to(hex, b, n, ' '));
  }

  const bool complete = this->param_chunks_ == 0x03;
  if (!complete && this->param_reads_ < MAX_CHUNK_READS)
    return;  // read the same report again for the other chunk

  if (complete && id == 6) {
    this->block6_ = this->param_buf_;
    this->block6_valid_ = true;
  }
  if (complete) {
    char hex[format_hex_pretty_size(PARAM_BLOCK_SIZE)];
    ESP_LOGI(TAG, "Parameter block %u (%u bytes): %s", id, (unsigned) PARAM_BLOCK_SIZE,
             format_hex_pretty_to(hex, this->param_buf_.data(), PARAM_BLOCK_SIZE, ' '));
  } else {
    ESP_LOGW(TAG, "Report %u: got chunks mask 0x%X after %u reads", id, this->param_chunks_, this->param_reads_);
  }
  this->param_reads_ = 0;
  if (!this->pending_dumps_.empty())
    this->pending_dumps_.pop_front();
}

void HT2000::send_output_report_(const uint8_t *data, size_t len) {
  std::array<uint8_t, OUT_REPORT_SIZE> buf{};
  std::memcpy(buf.data(), data, std::min(len, buf.size()));
  this->pending_out_.push_back(buf);
  if (!this->in_flight_.load())
    this->send_next_output_();
}

void HT2000::send_next_output_() {
  // SET_REPORT(Output) on EP0. The vendor tool writes the same report to the interrupt OUT
  // endpoint (EP 0x01); the meter accepts both (Set Time verified).
  if (this->pending_out_.empty())
    return;
  if (this->in_flight_.exchange(true))
    return;  // sent from loop() when the current transfer completes
  const auto &front = this->pending_out_.front();
  std::vector<uint8_t> buf(front.begin(), front.end());
  this->pending_out_.pop_front();
  const uint8_t id = buf[0];
  const uint8_t type = usb_host::USB_DIR_OUT | usb_host::USB_TYPE_CLASS | usb_host::USB_RECIP_INTERFACE;  // 0x21
  const uint16_t value = (HID_REPORT_TYPE_OUTPUT << 8) | id;
  bool ok = this->control_transfer(
      type, HID_SET_REPORT, value, HID_INTERFACE,
      [this, id](const usb_host::TransferStatus &status) {
        this->rx_len_ = 0;
        this->rx_ok_ = status.success;
        this->rx_status_ = status.error_code;
        this->rx_report_id_ = id;
        this->rx_is_out_ = true;
        this->rx_ready_.store(true, std::memory_order_release);
        this->enable_loop_soon_any_context();
      },
      buf);
  if (!ok) {
    ESP_LOGW(TAG, "Failed to submit output report %u", id);
    this->pending_out_.clear();
    this->in_flight_.store(false);
  }
}

namespace {
struct FieldDef {
  uint8_t offset;
  uint8_t size;  // 1 or 2 bytes; 0 = low nibble of a byte
};
// Offsets in the parameter block, indexed by ParamField.
constexpr FieldDef FIELDS[PARAM_COUNT] = {
    {0x39, 2}, {0x3B, 2}, {0x3D, 2}, {0x3F, 2}, {0x4F, 2}, {0x35, 1},
    {0x36, 1}, {0x33, 2}, {0x46, 1}, {0x38, 0}, {0x37, 1}, {0x41, 1},
};
constexpr uint16_t LOG_SIZES[] = {20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 12700};
constexpr uint8_t RECORD_LED[] = {0, 1, 5, 10, 20, 30, 60};
constexpr size_t PB_ZONE = 0x31;  // i16 -(UTC offset, min)

template<size_t N, typename T> bool contains(const T (&arr)[N], int32_t v) {
  for (auto a : arr)
    if (a == v)
      return true;
  return false;
}

// Physical value -> raw field value, -1 if invalid.
int32_t encode_param(ParamField f, float v) {
  if (std::isnan(v))
    return -1;
  const int32_t i = static_cast<int32_t>(lroundf(v));
  switch (f) {
    case PARAM_TEMPERATURE_ALARM_LOW:
    case PARAM_TEMPERATURE_ALARM_HIGH:
      return (v >= -40.0f && v <= 125.0f) ? static_cast<int32_t>(lroundf((v + 40.0f) * 10.0f)) : -1;
    case PARAM_HUMIDITY_ALARM_LOW:
    case PARAM_HUMIDITY_ALARM_HIGH:
      return (v >= 0.0f && v <= 100.0f) ? static_cast<int32_t>(lroundf(v * 10.0f)) : -1;
    case PARAM_CO2_ALARM:
      return (i >= 1 && i <= 9999) ? i : -1;
    case PARAM_LOG_INTERVAL:
      return (i >= 1 && i <= 255) ? i : -1;
    case PARAM_LOG_INTERVAL_UNIT:
    case PARAM_ALARM_LED:
      return (i >= 0 && i <= 2) ? i : -1;
    case PARAM_LOG_SIZE:
      return contains(LOG_SIZES, i) ? i : -1;
    case PARAM_START_IMMEDIATELY:
    case PARAM_FAHRENHEIT:
      return (i == 0 || i == 1) ? i : -1;
    case PARAM_RECORD_LED:
      return contains(RECORD_LED, i) ? i : -1;
    default:
      return -1;
  }
}

float decode_param(ParamField f, int32_t raw) {
  switch (f) {
    case PARAM_TEMPERATURE_ALARM_LOW:
    case PARAM_TEMPERATURE_ALARM_HIGH:
      return raw / 10.0f - 40.0f;
    case PARAM_HUMIDITY_ALARM_LOW:
    case PARAM_HUMIDITY_ALARM_HIGH:
      return raw / 10.0f;
    default:
      return static_cast<float>(raw);
  }
}

int32_t read_field(const uint8_t *block, ParamField f) {
  const auto &d = FIELDS[f];
  if (d.size == 2)
    return encode_uint16(block[d.offset], block[d.offset + 1]);
  if (d.size == 1)
    return block[d.offset];
  return (block[d.offset] & 0x0F) == 1;  // nibble flag
}

void write_field(uint8_t *block, ParamField f, int32_t raw) {
  const auto &d = FIELDS[f];
  if (d.size == 2) {
    block[d.offset] = raw >> 8;
    block[d.offset + 1] = raw & 0xFF;
  } else if (d.size == 1) {
    block[d.offset] = raw;
  } else {
    block[d.offset] = (block[d.offset] & 0xF0) | (raw ? 1 : 0);  // keep the high nibble
  }
}

const char *const PARAM_NAMES[PARAM_COUNT] = {
    "temperature alarm low", "temperature alarm high", "humidity alarm low", "humidity alarm high",
    "CO2 alarm",             "log interval",           "log interval unit",  "log size",
    "start immediately",     "fahrenheit",             "record LED",         "alarm LED",
};
}  // namespace

bool HT2000::set_param(ParamField field, float value) {
  if (field >= PARAM_COUNT)
    return false;
  if (!this->staged_init_) {
    this->staged_.fill(-1);
    this->staged_init_ = true;
  }
  const int32_t raw = encode_param(field, value);
  if (raw < 0) {
    ESP_LOGW(TAG, "Invalid value %.1f for %s", value, PARAM_NAMES[field]);
    return false;
  }
  this->staged_[field] = raw;
  ESP_LOGI(TAG, "Staged %s = %.1f (%u pending, press Apply to write to the meter)", PARAM_NAMES[field],
           decode_param(field, raw), (unsigned) this->staged_count());
  return true;
}

optional<float> HT2000::get_param(ParamField field) const {
  if (field >= PARAM_COUNT)
    return {};
  if (this->staged_init_ && this->staged_[field] >= 0)
    return decode_param(field, this->staged_[field]);
  if (!this->block6_valid_)
    return {};
  return decode_param(field, read_field(this->block6_.data(), field));
}

size_t HT2000::staged_count() const {
  if (!this->staged_init_)
    return 0;
  size_t n = 0;
  for (auto v : this->staged_)
    n += v >= 0;
  return n;
}

void HT2000::discard_settings() {
  this->staged_.fill(-1);
  this->staged_init_ = true;
  ESP_LOGI(TAG, "Staged settings discarded");
}

void HT2000::apply_settings() {
  if (this->state_ != usb_host::USB_CLIENT_CONNECTED) {
    ESP_LOGW(TAG, "Apply settings: meter not connected");
    return;
  }
  if (this->staged_count() == 0) {
    ESP_LOGI(TAG, "Apply settings: nothing staged");
    return;
  }
  if (!this->block6_valid_ || this->status_co2_alarm_ < 0) {
    ESP_LOGW(TAG, "Apply settings: parameter block 6 / status not read yet, reading now; try again");
    this->dump_reports();
    return;
  }
  // Layout check: the block must hold the CO2 alarm the meter reports right now.
  const uint16_t current = be16(this->block6_.data(), PB_CO2_ALARM);
  if (current != this->status_co2_alarm_) {
    ESP_LOGE(TAG, "Apply settings refused: block 6 has CO2 alarm %u ppm, status reports %d ppm", current,
             (int) this->status_co2_alarm_);
    return;
  }

  // Read-modify-write: fields not staged are sent back as read. Bytes past the 88-byte block
  // are zero, as the vendor tool sends them.
  std::array<uint8_t, 2 * CHUNK_SIZE> block = this->block6_;
  std::fill(block.begin() + PARAM_BLOCK_SIZE, block.end(), 0);
  for (uint8_t f = 0; f < PARAM_COUNT; f++) {
    if (this->staged_[f] < 0)
      continue;
    ESP_LOGI(TAG, "  %s: %.1f -> %.1f", PARAM_NAMES[f], decode_param((ParamField) f, read_field(block.data(), (ParamField) f)),
             decode_param((ParamField) f, this->staged_[f]));
    write_field(block.data(), (ParamField) f, this->staged_[f]);
  }
  // Like the vendor tool: refresh the time zone and the parameter time.
  if (this->time_ != nullptr && this->time_->now().is_valid()) {
    const uint16_t zone = static_cast<uint16_t>(static_cast<int16_t>(-ESPTime::timezone_offset() / 60));
    block[PB_ZONE] = zone >> 8;
    block[PB_ZONE + 1] = zone & 0xFF;
    const uint32_t utc = static_cast<uint32_t>(this->time_->timestamp_now());
    for (int i = 0; i < 4; i++)
      block[PB_START_TIME + i] = utc >> (24 - 8 * i);
  }

  ESP_LOGW(TAG, "Writing %u setting(s) to the meter (Set Param: the meter log will be erased)",
           (unsigned) this->staged_count());
  for (uint8_t chunk = 0; chunk < 2; chunk++) {
    uint8_t out[2 + CHUNK_SIZE];
    out[0] = CMD_SET_PARAM;
    out[1] = chunk;
    std::memcpy(out + 2, block.data() + chunk * CHUNK_SIZE, CHUNK_SIZE);
    this->send_output_report_(out, sizeof(out));
  }
  this->staged_.fill(-1);
  this->block6_valid_ = false;  // re-read after the write
}

void HT2000::sync_time() {
  if (this->state_ != usb_host::USB_CLIENT_CONNECTED) {
    ESP_LOGW(TAG, "Set time: meter not connected");
    return;
  }
  if (this->time_ == nullptr) {
    ESP_LOGW(TAG, "Set time: no time_id configured");
    return;
  }
  const time_t now = this->time_->timestamp_now();
  if (!this->time_->now().is_valid()) {
    ESP_LOGW(TAG, "Set time: clock not synchronized yet");
    return;
  }
  // Same guard as the vendor tool: no clock change while the meter is logging.
  if (this->recording_ != 0) {
    ESP_LOGW(TAG, "Set time refused: %s", this->recording_ < 0 ? "meter status unknown" : "meter is recording");
    return;
  }
  const uint32_t utc = static_cast<uint32_t>(now);
  // Model 8 (HT2000): UTC time + int16 = -(UTC offset in minutes), both big endian.
  const int16_t zone = static_cast<int16_t>(-ESPTime::timezone_offset() / 60);
  const uint8_t cmd[] = {CMD_SET_TIME,
                         static_cast<uint8_t>(utc >> 24),
                         static_cast<uint8_t>(utc >> 16),
                         static_cast<uint8_t>(utc >> 8),
                         static_cast<uint8_t>(utc),
                         static_cast<uint8_t>(static_cast<uint16_t>(zone) >> 8),
                         static_cast<uint8_t>(zone)};
  ESP_LOGI(TAG, "Set time: UTC %" PRIu32 ", zone field %d min", utc, zone);
  this->send_output_report_(cmd, sizeof(cmd));
}

void HT2000::request_report_(uint8_t report_id) {
  if (this->state_ != usb_host::USB_CLIENT_CONNECTED)
    return;
  if (this->in_flight_.exchange(true)) {
    ESP_LOGD(TAG, "Previous request still pending, skipping report %u", report_id);
    return;
  }

  // For an IN control transfer only data.size() matters (it becomes wLength).
  std::vector<uint8_t> placeholder(this->report_length_);
  const uint8_t type = usb_host::USB_DIR_IN | usb_host::USB_TYPE_CLASS | usb_host::USB_RECIP_INTERFACE;  // 0xA1
  const uint16_t value = (HID_REPORT_TYPE_FEATURE << 8) | report_id;

  ESP_LOGV(TAG, "GET_REPORT feature id=%u len=%u", report_id, this->report_length_);
  bool ok = this->control_transfer(
      type, HID_GET_REPORT, value, HID_INTERFACE,
      [this, report_id](const usb_host::TransferStatus &status) {
        // USB task context: copy and hand over to the main loop.
        size_t len = status.data_len > usb_host::SETUP_PACKET_SIZE ? status.data_len - usb_host::SETUP_PACKET_SIZE : 0;
        len = std::min(len, this->rx_buf_.size());
        if (len > 0)
          std::memcpy(this->rx_buf_.data(), status.data + usb_host::SETUP_PACKET_SIZE, len);
        this->rx_len_ = len;
        this->rx_ok_ = status.success;
        this->rx_status_ = status.error_code;
        this->rx_report_id_ = report_id;
        this->rx_ready_.store(true, std::memory_order_release);
        this->enable_loop_soon_any_context();
      },
      placeholder);
  if (!ok) {
    ESP_LOGW(TAG, "Failed to submit GET_REPORT %u", report_id);
    this->in_flight_.store(false);
  }
}

void HT2000::loop() {
  bool work = this->process_usb_events_();
  if (this->rx_ready_.load(std::memory_order_acquire)) {
    const bool was_out = this->rx_is_out_;
    this->handle_report_();
    this->rx_is_out_ = false;
    this->rx_ready_.store(false);
    this->in_flight_.store(false);
    if (was_out) {
      if (!this->rx_ok_)
        this->pending_out_.clear();  // don't send the rest of a failed command
      if (!this->pending_out_.empty()) {
        this->send_next_output_();
      } else {
        // Read back the result right away: status first, then the parameter blocks.
        this->pending_dumps_.assign(this->dump_report_ids_.begin(), this->dump_report_ids_.end());
        this->param_reads_ = 0;
        this->request_report_(this->report_id_);
      }
    } else if (!this->pending_out_.empty()) {
      this->send_next_output_();  // a command was queued while a read was in flight
    } else {
      this->request_next_dump_();
    }
    work = true;
  }
  if (!work)
    this->disable_loop();
}

void HT2000::handle_report_() {
  const uint8_t id = this->rx_report_id_;
  if (this->rx_is_out_) {
    if (this->rx_ok_) {
      ESP_LOGI(TAG, "Output report %u accepted", id);
    } else {
      ESP_LOGW(TAG, "Output report %u failed, transfer status %u", id, this->rx_status_);
    }
    return;
  }
  if (!this->rx_ok_) {
    ESP_LOGW(TAG, "GET_REPORT %u failed, transfer status %u", id, this->rx_status_);
    if (id != this->report_id_ && !this->pending_dumps_.empty()) {
      this->param_reads_ = 0;
      this->pending_dumps_.pop_front();  // give up on this parameter block
    }
    return;
  }
  const uint8_t *b = this->rx_buf_.data();
  const size_t n = this->rx_len_;
  char hex[format_hex_pretty_size(MAX_REPORT)];

  if (id != this->report_id_) {
    ESP_LOGD(TAG, "Report %u (%u bytes): %s", id, (unsigned) n, format_hex_pretty_to(hex, b, n, ' '));
    this->handle_param_chunk_(id, b, n);
    return;
  }

  ESP_LOGV(TAG, "Report %u (%u bytes): %s", id, (unsigned) n, format_hex_pretty_to(hex, b, n, ' '));
  if (n < MIN_STATUS_LEN) {
    ESP_LOGW(TAG, "Report too short to decode (%u bytes)", (unsigned) n);
    return;
  }
  if (b[0] != this->report_id_)
    ESP_LOGW(TAG, "Unexpected report id 0x%02X", b[0]);
  this->decode_status_(b, n);
}

void HT2000::decode_status_(const uint8_t *b, size_t n) {
  // After the meter powers up it reports zeros until its sensors have warmed up.
  // A raw zero is "no data" (temperature 0 would decode as -40 °C), so publish NAN.
  const uint16_t raw_t = be16(b, OFF_TEMP);
  const uint16_t raw_rh = be16(b, OFF_RH);
  const uint16_t raw_co2 = be16(b, OFF_CO2);

  const float temperature = raw_t == 0 ? NAN : decode_temp(raw_t);
  const float humidity = raw_rh == 0 ? NAN : raw_rh / 10.0f;
  // 9999 ppm is the top of the meter's range: it reports it when the NDIR reading is
  // invalid (condensation, sensor error), so it is not a real concentration.
  const bool co2_invalid = raw_co2 == 0 || raw_co2 >= CO2_OUT_OF_RANGE;
  const float co2 = co2_invalid ? NAN : static_cast<float>(raw_co2);

  if (raw_t == 0 || raw_rh == 0 || raw_co2 == 0)
    ESP_LOGI(TAG, "Meter not ready (warming up?): raw T=%u RH=%u CO2=%u", raw_t, raw_rh, raw_co2);
  if (raw_co2 >= CO2_OUT_OF_RANGE)
    ESP_LOGW(TAG, "CO2 out of range (%u ppm): sensor error or condensation", raw_co2);
  ESP_LOGD(TAG, "T=%.1f°C RH=%.1f%% CO2=%.0f ppm", temperature, humidity, co2);

  publish_(this->temperature_sensor_, temperature);
  publish_(this->humidity_sensor_, humidity);
  publish_(this->co2_sensor_, co2);

  // The first report after power-up is all zeros (clock included): settings are not loaded yet.
  const uint32_t raw_clock = encode_uint32(b[OFF_CLOCK], b[OFF_CLOCK + 1], b[OFF_CLOCK + 2], b[OFF_CLOCK + 3]);
  if (raw_clock == 0)
    return;

  if (n > OFF_RECORDING) {
    const int8_t rec = b[OFF_RECORDING] != 0;
    if (rec != this->recording_)
      ESP_LOGI(TAG, "Recording: %s, parameter flags 0x%02X", rec ? "yes" : "no", b[OFF_PARAM_FLAGS]);
    this->recording_ = rec;
    if (this->recording_binary_sensor_ != nullptr)
      this->recording_binary_sensor_->publish_state(rec);
    // The meter always reports °C; the flag only changes its own display.
    if (this->fahrenheit_binary_sensor_ != nullptr)
      this->fahrenheit_binary_sensor_->publish_state((b[OFF_UNIT] & 0x0F) == 1);
  }

  // Settings and log state: rarely change, publish only on change.
  publish_if_changed_(this->record_count_sensor_, be16(b, OFF_RECORDS));
  publish_if_changed_(this->temperature_alarm_low_sensor_, decode_temp(be16(b, OFF_TEMP_ALM_LO)));
  publish_if_changed_(this->temperature_alarm_high_sensor_, decode_temp(be16(b, OFF_TEMP_ALM_HI)));
  publish_if_changed_(this->humidity_alarm_low_sensor_, be16(b, OFF_RH_ALM_LO) / 10.0f);
  publish_if_changed_(this->humidity_alarm_high_sensor_, be16(b, OFF_RH_ALM_HI) / 10.0f);
  if (n >= OFF_CO2_ALM + 2) {
    this->status_co2_alarm_ = be16(b, OFF_CO2_ALM);
    publish_if_changed_(this->co2_alarm_sensor_, this->status_co2_alarm_);
  }

  if (this->device_clock_text_sensor_ != nullptr) {
    // The meter has no time zone: the result is its wall-clock time, as on the display.
    // The vendor tool reads the clock as plain seconds since 1970 (local wall time). This unit
    // reported a value far beyond 2038 instead; for such values use the measured CLOCK_OFFSET.
    const uint32_t wall = raw_clock >= 0x80000000UL ? raw_clock - CLOCK_OFFSET : raw_clock;
    ESPTime t = ESPTime::from_epoch_utc(wall);
    char buf[48];
    snprintf(buf, sizeof(buf), "%04u-%02u-%02u %02u:%02u:%02u (0x%08" PRIX32 ")", t.year, t.month, t.day_of_month,
             t.hour, t.minute, t.second, raw_clock);
    if (this->device_clock_text_sensor_->get_state() != buf)
      this->device_clock_text_sensor_->publish_state(buf);
  }
}

void HT2000::publish_(sensor::Sensor *s, float value) {
  if (s == nullptr)
    return;
  // Don't spam NAN every poll while the meter is warming up.
  if (std::isnan(value) && s->has_state() && std::isnan(s->state))
    return;
  s->publish_state(value);
}

void HT2000::publish_if_changed_(sensor::Sensor *s, float value) {
  if (s == nullptr)
    return;
  if (s->has_state() && s->state == value)
    return;
  s->publish_state(value);
}

void HT2000::dump_config() {
  USBClient::dump_config();
  ESP_LOGCONFIG(TAG,
                "HT2000:\n"
                "  Update interval: %" PRIu32 " ms\n"
                "  Feature report: id=%u len=%u\n"
                "  Dump reports: %u configured",
                this->update_interval_, this->report_id_, this->report_length_,
                (unsigned) this->dump_report_ids_.size());
  LOG_SENSOR("  ", "Temperature", this->temperature_sensor_);
  LOG_SENSOR("  ", "Humidity", this->humidity_sensor_);
  LOG_SENSOR("  ", "CO2", this->co2_sensor_);
  LOG_SENSOR("  ", "Temperature alarm low", this->temperature_alarm_low_sensor_);
  LOG_SENSOR("  ", "Temperature alarm high", this->temperature_alarm_high_sensor_);
  LOG_SENSOR("  ", "Humidity alarm low", this->humidity_alarm_low_sensor_);
  LOG_SENSOR("  ", "Humidity alarm high", this->humidity_alarm_high_sensor_);
  LOG_SENSOR("  ", "CO2 alarm", this->co2_alarm_sensor_);
  LOG_SENSOR("  ", "Record count", this->record_count_sensor_);
  LOG_TEXT_SENSOR("  ", "Device clock", this->device_clock_text_sensor_);
  LOG_BINARY_SENSOR("  ", "Recording", this->recording_binary_sensor_);
  LOG_BINARY_SENSOR("  ", "Fahrenheit display", this->fahrenheit_binary_sensor_);
  ESP_LOGCONFIG(TAG, "  Time source: %s", this->time_ != nullptr ? "yes" : "no");
}

}  // namespace esphome::ht2000
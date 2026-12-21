#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace tuya_mcu {

inline constexpr size_t MAX_FRAME_BYTES = 512 + 7;

// The RF remote is enabled when the MCU enum is 0, not 1.
struct RfRemoteDp {
  static constexpr uint8_t ID = 102;
  static constexpr uint8_t TYPE = 4;
  static constexpr uint8_t ENABLED = 0;
  static constexpr uint8_t DISABLED = 1;

  static constexpr uint8_t encode(bool enabled) { return enabled ? ENABLED : DISABLED; }
  static constexpr bool decode(uint8_t value) { return value == ENABLED; }
};

class FrameParser {
 public:
  template<typename Callback> void feed(uint8_t byte, uint32_t now, Callback callback) {
    if (used_ != 0 && now - last_ms_ > 250) used_ = 0;
    last_ms_ = now;
    if (used_ == 0 && byte != 0x55) return;
    data_[used_++] = byte;
    while (used_ >= 2) {
      if (data_[1] == 0xAA) {
        if (used_ < 6) return;
        const size_t total = 7 + (static_cast<size_t>(data_[4]) << 8) + data_[5];
        if (total <= data_.size()) {
          if (used_ < total) return;
          uint8_t sum = 0;
          for (size_t i = 0; i + 1 < total; ++i) sum += data_[i];
          if (sum == data_[total - 1]) {
            callback(data_.data(), total);
            discard(total);
            continue;
          }
        }
      }
      discard(1);
    }
  }

 private:
  void discard(size_t skip) {
    while (skip < used_ && data_[skip] != 0x55) ++skip;
    used_ -= skip;
    for (size_t i = 0; i < used_; ++i) data_[i] = data_[i + skip];
  }
  std::array<uint8_t, MAX_FRAME_BYTES> data_{};
  size_t used_{};
  uint32_t last_ms_{};
};

// Call only on a checksum-validated frame. Validate the entire TLV sequence
// before making any values visible, including when a report contains multiple DPs.
template<typename Callback> void visit_report(const uint8_t *frame, size_t size, Callback callback) {
  if (size < 7 || frame[2] != 0x03 || frame[3] != 0x07) return;
  const size_t end = size - 1;
  for (size_t pos = 6; pos < end;) {
    if (end - pos < 4) return;
    const size_t len = (static_cast<size_t>(frame[pos + 2]) << 8) | frame[pos + 3];
    if (len > end - pos - 4) return;
    pos += 4 + len;
  }
  for (size_t pos = 6; pos < end;) {
    const size_t len = (static_cast<size_t>(frame[pos + 2]) << 8) | frame[pos + 3];
    if (len == 1) callback(frame[pos], frame[pos + 1], frame[pos + 4]);
    pos += 4 + len;
  }
}

class StateRegistry {
 public:
  struct Entry {
    uint8_t id, type, max_value;
    bool known{};
    uint8_t value{};
  };

  const Entry *get(uint8_t id) const {
    for (const auto &e : entries_) if (e.id == id) return &e;
    return nullptr;
  }

  bool controls_ready() const {
    return get(1)->known && get(40)->known && get(38)->known && get(102)->known;
  }

  template<typename Callback> void feed(uint8_t byte, uint32_t now, Callback changed) {
    parser_.feed(byte, now, [this, &changed](const uint8_t *frame, size_t size) {
      visit_report(frame, size, [this, &changed](uint8_t id, uint8_t type, uint8_t value) {
        for (auto &e : entries_) {
          if (e.id != id || e.type != type || value > e.max_value) continue;
          if (!e.known || e.value != value) {
            e.value = value;
            e.known = true;
            changed(e);
          }
          break;
        }
      });
    });
  }

 private:
  FrameParser parser_;
  std::array<Entry, 6> entries_{{{1, 1, 1}, {40, 1, 1}, {38, 4, 1},
                                 {RfRemoteDp::ID, RfRemoteDp::TYPE, RfRemoteDp::DISABLED},
                                 {101, 4, 2}, {7, 1, 1}}};
};

}  // namespace tuya_mcu

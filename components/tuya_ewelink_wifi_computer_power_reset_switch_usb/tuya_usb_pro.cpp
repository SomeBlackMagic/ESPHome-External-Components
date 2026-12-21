#include "tuya_usb_pro.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::tuya_ewelink_wifi_computer_power_reset_switch_usb {

static const char *const TAG = "tuya_usb_pro";

void TuyaUsbPro::setup() {
  this->set_timeout("startup_sync", 500, [this] { this->sync_step_(); });
}

void TuyaUsbPro::loop() {
  // The debugger observes these reads; do not attach a second UART reader.
  uint8_t byte;
  const uint32_t now = millis();
  for (size_t i = 0; i < 128 && this->available() > 0 && this->read_byte(&byte); ++i) {
    state_.feed(byte, now, [this](const auto &entry) { this->publish_(entry); });
  }
}

void TuyaUsbPro::sync_step_() {
  if (state_.controls_ready()) {
    ESP_LOGI(TAG, "MCU startup sync complete (DP 1, 38, 40, 102)");
    return;
  }
  if (attempts_ >= 3) {
    for (uint8_t dp : {1, 38, 40, 102}) {
      if (!state_.get(dp)->known)
        ESP_LOGW(TAG, "MCU startup sync: no report for DP %u", static_cast<unsigned>(dp));
    }
    return;
  }
  ++attempts_;
  // Stock network notification elicited DP reports; an ACK does not set state.
  static const uint8_t request[] = {0x55, 0xAA, 0, 3, 0, 1, 4, 7};
  this->write_array(request, sizeof(request));
  this->set_timeout("startup_sync", 2000, [this] { this->sync_step_(); });
}

void TuyaUsbPro::publish_(const tuya_mcu::StateRegistry::Entry &entry) {
  switch (entry.id) {
    case 1: if (power_status_ != nullptr) power_status_->publish_state(entry.value != 0); break;
    case 40: if (child_lock_ != nullptr) child_lock_->publish_state(entry.value != 0); break;
    case tuya_mcu::RfRemoteDp::ID:
      if (remote_control_ != nullptr) remote_control_->publish_state(tuya_mcu::RfRemoteDp::decode(entry.value));
      break;
    case 38: if (reset_mode_ != nullptr) reset_mode_->publish_state(static_cast<size_t>(entry.value)); break;
    default: break;
  }
}

void TuyaUsbPro::write_dp(uint8_t id, uint8_t type, uint8_t value) {
  uint8_t frame[] = {0x55, 0xAA, 0, 6, 0, 5, id, type, 0, 1, value, 0};
  for (size_t i = 0; i + 1 < sizeof(frame); ++i) frame[sizeof(frame) - 1] += frame[i];
  this->write_array(frame, sizeof(frame));
}

}  // namespace esphome::tuya_ewelink_wifi_computer_power_reset_switch_usb

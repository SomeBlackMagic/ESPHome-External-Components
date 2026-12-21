#pragma once

#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/button/button.h"
#include "esphome/components/select/select.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/uart/uart.h"
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "tuya_mcu_state.h"

namespace esphome::tuya_ewelink_wifi_computer_power_reset_switch_usb {

class TuyaUsbPro : public Component, public uart::UARTDevice {
 public:
  void setup() override;
  void loop() override;
  void set_power_status(binary_sensor::BinarySensor *entity) { power_status_ = entity; }
  void set_child_lock(switch_::Switch *entity) { child_lock_ = entity; }
  void set_remote_control(switch_::Switch *entity) { remote_control_ = entity; }
  void set_reset_mode(select::Select *entity) { reset_mode_ = entity; }
  void write_dp(uint8_t id, uint8_t type, uint8_t value);

 private:
  void sync_step_();
  void publish_(const tuya_mcu::StateRegistry::Entry &entry);
  tuya_mcu::StateRegistry state_;
  binary_sensor::BinarySensor *power_status_{nullptr};
  switch_::Switch *child_lock_{nullptr};
  switch_::Switch *remote_control_{nullptr};
  select::Select *reset_mode_{nullptr};
  uint8_t attempts_{0};
};

class PowerOnButton : public button::Button {
 public:
  explicit PowerOnButton(TuyaUsbPro *parent) : parent_(parent) {}
 protected:
  void press_action() override { parent_->write_dp(1, 1, 1); }
 private:
  TuyaUsbPro *parent_;
};

// DP 101 value 1 has caused a long Power SW hold on the tested board.
class ResetButton : public button::Button {
 public:
  explicit ResetButton(TuyaUsbPro *parent) : parent_(parent) {}
 protected:
  void press_action() override {
    const uint32_t now = millis();
    if (sent_ && static_cast<uint32_t>(now - last_sent_ms_) < 20000U) return;
    sent_ = true;
    last_sent_ms_ = now;
    parent_->write_dp(101, 4, 1);
  }
 private:
  TuyaUsbPro *parent_;
  bool sent_{false};
  uint32_t last_sent_ms_{0};
};

class DpSwitch : public switch_::Switch {
 public:
  DpSwitch(TuyaUsbPro *parent, uint8_t dp, uint8_t type) : parent_(parent), dp_(dp), type_(type) {}
 protected:
  void write_state(bool state) override { parent_->write_dp(dp_, type_, state); }
 private:
  TuyaUsbPro *parent_;
  uint8_t dp_, type_;
};

class RfRemoteSwitch : public switch_::Switch {
 public:
  explicit RfRemoteSwitch(TuyaUsbPro *parent) : parent_(parent) {}
 protected:
  void write_state(bool state) override {
    using Dp = tuya_mcu::RfRemoteDp;
    parent_->write_dp(Dp::ID, Dp::TYPE, Dp::encode(state));
  }
 private:
  TuyaUsbPro *parent_;
};

class ResetMode : public select::Select {
 public:
  explicit ResetMode(TuyaUsbPro *parent) : parent_(parent) {}
 protected:
  void control(size_t index) override {
    if (index < 2) parent_->write_dp(38, 4, static_cast<uint8_t>(index));
  }
 private:
  TuyaUsbPro *parent_;
};

}  // namespace esphome::tuya_ewelink_wifi_computer_power_reset_switch_usb

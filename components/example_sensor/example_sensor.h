#pragma once

#include "esphome/core/component.h"
#include "esphome/components/sensor/sensor.h"

namespace esphome {
namespace example_sensor {

class ExampleSensor : public sensor::Sensor, public PollingComponent {
 public:
  void setup() override;
  void update() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_multiplier(float multiplier) { this->multiplier_ = multiplier; }

 protected:
  float multiplier_{1.0f};
  uint32_t counter_{0};
};

}  // namespace example_sensor
}  // namespace esphome

#include "example_sensor.h"
#include "esphome/core/log.h"

namespace esphome {
namespace example_sensor {

static const char *const TAG = "example_sensor";

void ExampleSensor::setup() { ESP_LOGCONFIG(TAG, "Setting up Example Sensor..."); }

void ExampleSensor::update() {
  // Replace with real hardware reading.
  float value = static_cast<float>(this->counter_++) * this->multiplier_;
  ESP_LOGD(TAG, "Publishing value: %.1f", value);
  this->publish_state(value);
}

void ExampleSensor::dump_config() {
  LOG_SENSOR("", "Example Sensor", this);
  ESP_LOGCONFIG(TAG, "  Multiplier: %.2f", this->multiplier_);
  LOG_UPDATE_INTERVAL(this);
}

}  // namespace example_sensor
}  // namespace esphome

# ESPHome External Components

A collection of custom [external components](https://esphome.io/components/external_components.html) for ESPHome.

## Components

| Component | Type | Hardware | Description |
|-----------|------|----------|-------------|
| [`tuya_ewelink_wifi_computer_power_reset_switch_usb`](components/tuya_ewelink_wifi_computer_power_reset_switch_usb) | hub (top-level) | BK7231N + Tuya MCU over UART | Local control of the Tuya / eWeLink Wi-Fi PC power & reset switch (USB version): power status, power-on button, child lock, RF remote, reset mode. |
| [`ht2000`](components/ht2000) | hub (top-level), `usb_host` client | ESP32-S3 (USB host) + SLAB HT2000 CO2 meter (`10C4:82CD`, also sold as HTI HT-501) | CO2, temperature and humidity over USB HID; alarm thresholds, log state and meter clock as diagnostics; set the meter clock and all meter settings (Set Time / Set Param, protocol decoded from the vendor tool). |
| [`example_sensor`](components/example_sensor) | `sensor` platform | any | Template component that publishes a counter value. Starting point for new components. |

Each component has its own README with configuration details.

## Usage

Add the repository to your device configuration and list the components you need:

```yaml
external_components:
  - source: github://SomeBlackMagic/ESPHome-External-Components@master
    components: [tuya_ewelink_wifi_computer_power_reset_switch_usb]
```

Pin a tag or commit instead of `master` for reproducible builds, e.g. `github://SomeBlackMagic/ESPHome-External-Components@<commit>`.

### Example: Tuya / eWeLink PC power switch

```yaml
uart:
  id: mcu_uart
  rx_pin: P10
  tx_pin: P11
  baud_rate: 9600
  rx_buffer_size: 512

tuya_ewelink_wifi_computer_power_reset_switch_usb:
  uart_id: mcu_uart
  pc_power_status:
    name: "PC Power Status"
  power_on:
    name: "PC Power On"
  child_lock:
    name: "Child Lock"
    restore_mode: DISABLED
  rf_remote_control:
    name: "RF Remote Control"
    restore_mode: DISABLED
  reset_mode:
    name: "Reset Mode"
```

See the [component README](components/tuya_ewelink_wifi_computer_power_reset_switch_usb/README.md) and the [full board profile](examples/tuya_ewelink_wifi_computer_power_reset_switch_usb.yaml).

### Example: HT2000 CO2 meter

```yaml
usb_host:
  max_packet_size: 128   # required by ht2000

time:
  - platform: homeassistant
    id: ha_time

ht2000:
  id: ht2000_usb
  update_interval: 5s
  time_id: ha_time       # needed for sync_time() / apply_settings()
  temperature:
    name: "Temperature"
  humidity:
    name: "Humidity"
  co2:
    name: "CO2"
  co2_alarm:
    name: "CO2 alarm"
  recording:
    name: "Recording"

button:
  - platform: template
    name: "Sync meter clock"
    on_press:
      - lambda: id(ht2000_usb)->sync_time();
```

Meter settings are staged with `set_param()` and written with `apply_settings()` (this erases the meter's own log).
See the [component README](components/ht2000/README.md) for all options, the decoded protocol and the settings API, and the
[full example](examples/ht2000.yaml) with every sensor, number, select and button.

### Example: example_sensor

```yaml
external_components:
  - source: github://SomeBlackMagic/ESPHome-External-Components@master
    components: [example_sensor]

sensor:
  - platform: example_sensor
    name: "Example Sensor"
    multiplier: 2.5
    update_interval: 10s
```

## Repository layout

```
components/
  <component_name>/
    __init__.py          # component root: namespace, CODEOWNERS, DEPENDENCIES
                         # (for top-level/hub components also CONFIG_SCHEMA and to_code)
    sensor.py            # platform schema + code generation (only for platform components)
    *.h / *.cpp          # C++ implementation
    README.md            # component documentation
examples/
  <component_name>.yaml  # example config using a local source, compiled by CI
.github/workflows/ci.yml # validates and compiles the examples listed in its matrix
```

## Adding a new component

1. Copy `components/example_sensor` (platform component) to `components/<new_name>` and rename the namespace, classes and files. For a top-level component, put the schema and `to_code` in `__init__.py` (see `tuya_ewelink_wifi_computer_power_reset_switch_usb`).
2. Add `components/<new_name>/README.md`.
3. Add an example config to `examples/<new_name>.yaml` that uses a local source (`path: ../components`).
4. Add the example to the `matrix.file` list in `.github/workflows/ci.yml`.
5. Add a row to the components table above.

## Local development

```bash
pip install esphome
esphome config examples/tuya_ewelink_wifi_computer_power_reset_switch_usb.yaml
esphome compile examples/tuya_ewelink_wifi_computer_power_reset_switch_usb.yaml
esphome compile examples/ht2000.yaml
```

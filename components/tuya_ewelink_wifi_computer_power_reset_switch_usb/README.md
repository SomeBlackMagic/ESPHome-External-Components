# Tuya EWeLink Wifi Computer Power Reset Switch USB

Local ESPHome external component for boards connected to an MCU that implements this device's UART protocol and DP layout. It is not a generic Tuya UART component.

```mermaid
flowchart LR
  Y[Board YAML: UART pins and entity names] --> C[Tuya EWeLink component]
  C <-->|9600 8N1| M[Compatible MCU]
  C --> H[ESPHome entities]
  D[Optional diagnostics] -. observes UART .- C
```

## Minimal board-profile fragment

Add this to a board's normal ESPHome configuration. Copy the `components` directory next to the YAML or adjust the local source path. Choose pins supported by the board and verify the actual wiring and logic levels. The pin names below are for the existing BK7231N profile.

```yaml
external_components:
  - source:
      type: local
      path: components
    components: [tuya_ewelink_wifi_computer_power_reset_switch_usb]

uart:
  id: mcu_uart
  rx_pin: P10
  tx_pin: P11
  baud_rate: 9600
  data_bits: 8
  parity: NONE
  stop_bits: 1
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
    mode_0: "Mode 0"
    mode_1: "Mode 1"
```

Each entity is optional; omit keys the board does not expose. Device name, network availability, API, OTA and Wi-Fi stay in the board profile. If using more than one component instance, give each a separate UART; do not attach a second RX reader to the same UART.

The component owns the per-instance MCU state registry, UART framing, startup `03 / 04` synchronization and verified DP writes. It publishes only valid `07` readbacks, not inferred state from outgoing writes or ACKs. Startup sends at most three network-status notifications, never a DP write. The MCU may not produce a state burst on every notification. RF Remote Control uses DP 102 (enum): `0` is ON and `1` is OFF. The component translates both commands and reports; do not set `inverted` in the board profile. `mode_0` and `mode_1` are display labels only; they do not change the UART values, and the RESET / Force Reset mapping is not verified.

The BK7231N board profile is `ESP/tuya-usb-pro-uart-monitor-image_bk7231n.yaml`. Its diagnostics descendants keep HEX logging, test buttons, UART history and manual UART sends outside the component. If using UART debugging, leave `dummy_receiver: false`; it must observe reads by the component, not compete with it.

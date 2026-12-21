# Tuya / eWeLink Wi-Fi Computer Power Reset Switch (USB)

ESPHome external component for the Tuya / eWeLink Wi-Fi PC power & reset switch (USB version). The device has a Wi-Fi module (BK7231N in the tested unit) that talks to a separate MCU over UART; the MCU drives the PC power/reset lines. This component replaces the Tuya cloud firmware logic with a local ESPHome implementation.

> **Not a generic Tuya MCU component.** It implements only this device's UART protocol subset and DP layout. For other Tuya MCU devices use the built-in [`tuya`](https://esphome.io/components/tuya.html) component.

```mermaid
flowchart LR
  Y[Board YAML: UART pins and entity names] --> C[tuya_ewelink_wifi_computer_power_reset_switch_usb]
  C <-->|UART 9600 8N1| M[Device MCU]
  M --> PC[PC power / reset header]
  C --> H[ESPHome entities / Home Assistant]
```

## Installation

From GitHub:

```yaml
external_components:
  - source: github://SomeBlackMagic/ESPHome-External-Components@master
    components: [tuya_ewelink_wifi_computer_power_reset_switch_usb]
```

For local development point `source` at the `components` directory:

```yaml
external_components:
  - source:
      type: local
      path: ../components
    components: [tuya_ewelink_wifi_computer_power_reset_switch_usb]
```

## Configuration

Full working board profile: [`examples/tuya_ewelink_wifi_computer_power_reset_switch_usb.yaml`](../../examples/tuya_ewelink_wifi_computer_power_reset_switch_usb.yaml).

```yaml
bk72xx:
  board: generic-bk7231n-qfn32-tuya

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
  reset:
    name: "Reset"
    disabled_by_default: true  # DP 101=1 caused a long Power SW hold on the tested board.
  child_lock:
    name: "Child Lock"
    restore_mode: DISABLED
  rf_remote_control:
    name: "RF Remote Control"
    restore_mode: DISABLED
  reset_mode:
    name: "Reset Mode"
    mode_0: "Force Reset"  # Provisional label supplied by the device owner.
    mode_1: "Mode 1"
```

The pins `P10` / `P11` are for the BK7231N module in the tested unit. Check the wiring and logic levels of your board before flashing.

The optional `reset` button sends DP 101 enum value 1 (`55 AA 00 06 00 05 65 04 00 01 01 75`) and defaults to disabled in Home Assistant. It ignores repeat presses for 20 seconds; this does not block other controls or raw UART API actions. On the tested board this frame caused a long Power SW hold, not a confirmed Reset SW pulse. Test with the real PC disconnected; the MCU's 1 → 2 report does not prove which contact operated.

### Configuration variables

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `id` | ID | no | Component ID. |
| `uart_id` | ID | no | UART bus connected to the MCU. Must be 9600 baud, 8N1, with both `rx_pin` and `tx_pin` (checked at validation time). |
| `pc_power_status` | [Binary sensor](https://esphome.io/components/binary_sensor/) | no | PC power state reported by the MCU (DP 1). Device class `power`. |
| `power_on` | [Button](https://esphome.io/components/button/) | no | Sends a "power on" command (writes `1` to DP 1). |
| `reset` | [Button](https://esphome.io/components/button/) | no | Writes enum `1` to DP 101. `disabled_by_default` defaults to `true`; repeat presses within 20 s are ignored. See the warning above. |
| `child_lock` | [Switch](https://esphome.io/components/switch/) | no | Child lock (DP 40). |
| `rf_remote_control` | [Switch](https://esphome.io/components/switch/) | no | Enables/disables the RF remote (DP 102). `inverted` is not allowed — the inversion is handled internally. |
| `reset_mode` | [Select](https://esphome.io/components/select/) | no | Reset mode (DP 38). |
| `reset_mode.mode_0` | string | no | Label for MCU value `0`. Default `Force Reset` (provisional). |
| `reset_mode.mode_1` | string | no | Label for MCU value `1`. Default `Mode 1`. Must differ from `mode_0`. |

All entities are optional; omit the ones you do not need. Each entity accepts the standard ESPHome options for its type (`name`, `id`, `icon`, `entity_category`, …). Wi-Fi, API, OTA, logger and device name stay in the board profile.

Recommended: set `restore_mode: DISABLED` on the switches so ESPHome does not write a restored state to the MCU on boot — the actual state is read back from the MCU instead.

## Data points

| DP | Type | Values | Entity | Direction |
|----|------|--------|--------|-----------|
| 1 | bool | `0` off, `1` on | `pc_power_status`, `power_on` | report / write `1` |
| 38 | enum | `0`, `1` | `reset_mode` | report / write |
| 40 | bool | `0` off, `1` on | `child_lock` | report / write |
| 102 | enum | `0` **enabled**, `1` disabled | `rf_remote_control` | report / write |
| 101 | enum | `0`–`2` | `reset` (write `1`) | report (tracked) / write `1` |
| 7 | bool | `0`, `1` | — (tracked, not exposed) | report |

## Behavior

- **State comes only from the MCU.** Entities are published only from valid `0x07` status reports (checksum verified, whole TLV sequence validated). Outgoing writes and ACKs never change entity state — if the MCU ignores a command, the entity keeps its previous state.
- **Startup sync.** 500 ms after boot the component sends a network-status notification (command `0x03`, status `0x04`) and repeats it every 2 s, at most 3 times, until DP 1, 38, 40 and 102 have all been reported. No DP writes are sent during startup. The MCU does not always answer with a full state burst; missing DPs are logged as warnings.
- **Writes** use command `0x06` with a single DP.
- **RF remote inversion.** DP 102 uses `0` = ON, `1` = OFF; the component translates both directions.
- **Reset mode labels** (`mode_0` / `mode_1`) are display names only; they do not change the values sent over UART. The mapping between the values and the device's "RESET" / "Force Reset" modes has **not been verified**.

## Limitations

- One component instance per UART. Multiple instances (`MULTI_CONF`) are supported, but each needs its own UART.
- Do not attach a second reader to the same UART. If you use `uart.debug`, keep `dummy_receiver: false` so the debugger observes the component's reads instead of competing with them.
- Only the DPs listed above are handled; other MCU commands (heartbeat, product info, OTA, etc.) are ignored.

## Troubleshooting

Log tag: `tuya_usb_pro`.

- `MCU startup sync complete (DP 1, 38, 40, 102)` — all controls received their initial state.
- `MCU startup sync: no report for DP N` — the MCU did not report that DP during startup. The entity stays unknown until the MCU reports it (e.g. after a button press on the device or a state change).

To inspect raw traffic, add UART debugging to the board profile:

```yaml
uart:
  # ...
  debug:
    direction: BOTH
    dummy_receiver: false
```

## Files

| File | Purpose |
|------|---------|
| `__init__.py` | Config schema, UART validation and code generation. |
| `tuya_usb_pro.h` / `.cpp` | Component, entity classes, startup sync and DP writes. |
| `tuya_mcu_state.h` | Frame parser, `0x07` report decoder and DP state registry (no ESPHome dependencies). |

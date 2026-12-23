# ht2000

ESPHome external component for the **HT2000** CO2 / temperature / humidity meter
(Dongguan Xintai Instrument, sold as HT2000, HTI HT-501, Perfect Prime CO2000, ...),
connected to an ESP32-S3 (or other `usb_host`-capable chip) over USB.

USB: Silicon Labs HID, `10C4:82CD`, "SLAB HT2000", one interface, EP 0x81 IN / 0x01 OUT (interrupt, 64 B).
Data is read with HID `GET_REPORT` (Feature) control transfers on EP0.

## Configuration

```yaml
external_components:
  - source:
      type: local
      path: components
    components: [ht2000]

usb_host:
  max_packet_size: 128   # required: 8-byte setup + 61..64-byte report

ht2000:
  id: ht2000_usb
  update_interval: 5s          # default 30s
  # report_id: 5               # status report
  # report_length: 64
  temperature:
    name: Temperature
  humidity:
    name: Humidity
  co2:
    name: CO2
  # Diagnostic entities, published only on change:
  temperature_alarm_low:
    name: Temperature alarm low
  temperature_alarm_high:
    name: Temperature alarm high
  humidity_alarm_low:
    name: Humidity alarm low
  humidity_alarm_high:
    name: Humidity alarm high
  co2_alarm:
    name: CO2 alarm
  record_count:
    name: Record count
  device_clock:
    name: Device clock
  recording:                   # status byte 21
    name: Recording
  fahrenheit_display:          # status byte 19; values are always reported in °C
    name: Fahrenheit display
  time_id: ha_time             # clock source for sync_time()
  # Parameter blocks read on connect (both chunks) and logged as hex (INFO).
  dump_reports: [6, 7]
```

From lambdas: `id(ht2000_usb)->update();` polls now, `id(ht2000_usb)->dump_reports();` re-reads the parameter blocks,
`id(ht2000_usb)->sync_time();` sets the meter clock (vendor "Set Time": UTC + zone field, sent as SET_REPORT(Output) on EP0;
refused while the meter is recording or before the first valid status report). Verified on hardware.
**Meter settings (Set Param)** — staged, then written at once:

```cpp
id(ht2000_usb)->set_param(ht2000::PARAM_CO2_ALARM, 2000);        // stage (validated), returns false if invalid
id(ht2000_usb)->get_param(ht2000::PARAM_CO2_ALARM);              // optional<float>: staged value, else read from the meter
id(ht2000_usb)->staged_count();
id(ht2000_usb)->apply_settings();                                // one Set Param with all staged changes
id(ht2000_usb)->discard_settings();
id(ht2000_usb)->set_co2_alarm(2000);                             // stage + apply
```

Fields (`ht2000::ParamField`): `PARAM_TEMPERATURE_ALARM_LOW/HIGH` (°C), `PARAM_HUMIDITY_ALARM_LOW/HIGH` (%),
`PARAM_CO2_ALARM` (1..9999 ppm), `PARAM_LOG_INTERVAL` (1..255), `PARAM_LOG_INTERVAL_UNIT` (0 sec, 1 min, 2 hour),
`PARAM_LOG_SIZE` (20…12700), `PARAM_START_IMMEDIATELY` (0/1), `PARAM_FAHRENHEIT` (0/1, display only),
`PARAM_RECORD_LED` (0, 1, 5, 10, 20, 30, 60), `PARAM_ALARM_LED` (0..2).

`apply_settings()` does a read-modify-write of parameter block 6: unstaged fields are sent back as read, and like the
vendor tool it also writes the time zone (from the ESPHome time zone) and the parameter time. It is refused unless
block 6 holds the CO2 alarm the status report shows (layout check). **Every apply erases the meter log.**
`ht2000-usb-probe.yaml` has template `number` / `select` entities and Apply / Discard buttons wired to this API.

### Value handling

- After power-up the meter returns an all-zero report for a few seconds; CO2 stays 0 for ~30 s while warming up.
  Zero values are published as `NAN` (unknown), settings and clock are not published from such a report.
- CO2 `9999` (top of range) means an invalid NDIR reading (condensation, sensor error) and is published as `NAN`.
- On USB disconnect the measurements become `NAN`.

## Protocol notes

All multi-byte values are big endian. Report byte 0 is the report ID. Reports are 61 bytes.

### Report 5 — status (verified)

| Offset | Size | Meaning | Decoding |
|---|---|---|---|
| 1 | 4 | device clock | seconds; `unix = raw - 2004184279` gives the time on the display (no time zone) |
| 5 | 2 | records in the log | |
| 7 | 2 | temperature | `(raw - 400) / 10` °C |
| 9 | 2 | humidity | `raw / 10` % |
| 11 / 13 | 2 | temperature alarm low / high | as temperature |
| 15 / 17 | 2 | humidity alarm low / high | as humidity |
| 19 | 3 | unknown | |
| 24 | 2 | CO2 | ppm |
| 28 | 2 | CO2 alarm | ppm (confirmed: 2200 on the meter = 2200 here) |

HT2000Lib places the CO2 alarm at 22 / 26 — that is wrong on this firmware.
The clock offset in the globalblindspot blog (2004450700) differs by exactly 3 d 2 h.

### Report 7 — settings (partly decoded)

```
07 | 01 | 03 20 | 00 64 | 03 B6 | 00 | 5F E9 34 97 | 01 | 5F E9 34 97 | 00 00 00 00 | 08 98 | 00...
```

| Offset | Value | Meaning |
|---|---|---|
| 1 | `01` | unknown (flag / mode?) |
| 2 | `0320` | temperature alarm high, 40.0 °C |
| 4 | `0064` | humidity alarm low, 10.0 % |
| 6 | `03B6` | humidity alarm high, 95.0 % |
| 9, 14 | `5FE93497` | plain Unix time, 2020-12-28 01:27:51 — probably last "Set Param" / log start |
| 22 | `0898` | CO2 alarm, 2200 ppm (confirmed) |

### Report 6 — unknown

Mostly zeros; tail `FE 20 | 00 64 | 01 00 | 01 B0 | 01 90` (… 100 / 256 / 432 / 400).
`0190` = 400 may be the temperature alarm low (0.0 °C). Static between reads.

### Vendor software protocol (static analysis of "HT Communication Tool" `HT(EN).exe`)

The vendor tool (MFC, uses Silicon Labs `SLABHIDDevice.dll`) was decompiled with Ghidra, not run.
It detects the model from the USB product string: `HT2000` → internal model **8** (same handling as `HT502` = 11, `HT858` = 7).
Reads use `GET_REPORT(Input)` on EP0, writes use **output reports on the interrupt OUT endpoint (EP 0x01)**.
Buffers are 61 bytes incl. the report ID; multi-byte fields are big endian.

| Report | Dir | Payload | Function |
|---|---|---|---|
| 1 | out | `01 TT TT TT TT ZZ ZZ` | **Set Time**: `T` = current UTC Unix time; for model 8 `Z` = int16 = −(UTC offset in minutes), e.g. UTC+2 → `FF 88`. The tool refuses while recording (status byte 21 ≠ 0) |
| 2 | out | `02 NN <59 bytes>` ×2 | **Set Param**: 88-byte parameter block sent as chunk `NN`=0 (bytes 0..58) and 1 (59..117, zero padded). Erases the log |
| 3 | out | `03 00` | **Stop Recording** |
| 4 | out | `04 ...` | log page select, then input report 8 = log page |
| 5 | in | status | see above |
| 6 / 7 | in | `0N CC <59 bytes>` | **Read Param**: each read returns the next chunk (`CC` = 0/1, alternating); two reads = one 88-byte block. 6 = parameter set read when status byte 20 bit 0 is set, 7 = when bit 1 is set (likely current / recording parameters) |

Status report fields used by the tool (report offsets): 5–6 record count, 7–8 temperature, 9–10 humidity,
11–14 temperature alarm low/high, 15–18 humidity alarm low/high, **19 low nibble = 1 → °F**,
**20 = parameter flags** (bit 0: set 6 present, bit 1: set 7 present / recording mode; 0 = "new device, no parameters"),
**21 = recording in progress**, 24–25 CO2, 28–29 CO2 alarm (the tool compares CO2 against it — confirms the offset).
The tool formats the clock (1–4) as plain seconds since 1970 (no time zone); on this unit the clock is
apparently not in that form (see `CLOCK_OFFSET`), which may change after a Set Time.

Parameter block (88 bytes, big endian on the wire). Decoded from the vendor tool's Set Param dialog
(`CSetParamDlg`: init / OK handlers, DDX ranges, defaults) and its parameter display; values = this unit (block 6).

| Offset | Size | Field | Encoding / range | Default | This unit |
|---|---|---|---|---|---|
| 0x00 | 1 | device address | 1..254 (`FF` = none) | 1 | 1 |
| 0x01 | 10 | serial number | ASCII, ≤ 10 chars | "" | "" |
| 0x0B | 36 | test name | UTF-16LE, ≤ 18 chars | "" | "" |
| 0x2F | 2 | — | unused | 0 | 0 |
| 0x31 | 2 | time zone | int16 = −(UTC offset, min) — same as in Set Time | PC zone | `FE20` = −480 (UTC+8, factory) |
| 0x33 | 2 | total records (log size) | 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 12700 | 100 | 100 |
| 0x35 | 1 | log interval value | number | 5 | 1 |
| 0x36 | 1 | log interval unit | 0 = sec, 1 = min, 2 = hour | 0 | sec |
| 0x37 | 1 | LED flash while logging | 0 = no flash, 1 = "testing", 5/10/20/30/60 = every N s | 1 | 1 |
| 0x38 | 1 | units | low nibble: temperature 0 = °C, 1 = °F; high nibble: units of other models (keep) | 0 | `B0` (°C) |
| 0x39 | 2 | temperature alarm low | `(°C + 40) × 10` | 400 (0.0 °C) | 400 |
| 0x3B | 2 | temperature alarm high | `(°C + 40) × 10` | 1100 (70.0 °C) | 800 (40.0 °C) |
| 0x3D | 2 | humidity alarm low | `% × 10`, 0..100 % | 100 | 100 |
| 0x3F | 2 | humidity alarm high | `% × 10`, 0..100 % | 950 | 950 |
| 0x41 | 1 | alarm LED | 0 = no flash, 1 = slow, 2 = fast | 0 | 0 |
| 0x42 | 4 | parameter time | Unix time (UTC), written by Set Param | — | 2020-12-28 01:27:51 |
| 0x46 | 1 | start mode | 0 = manual (REC key), 1 = immediately | 0 | 1 |
| 0x47 | 4 | log start time | Unix time; shown by the tool when ≠ 0 | — | = 0x42 |
| 0x4B | 2 | records logged? | shown instead of total for cyclic logging (other model) | 0 | 0 |
| 0x4D / 0x4E | 1 | low / high alarm enable | used by sound-level models | 0 | 0 |
| 0x4F | 2 | CO2 alarm | ppm, 1..9999 | — | 2200 |
| 0x51 / 0x53 | 2 | — | other models only (sub-interval, firmware version) | 0 | 0 |

Read Param returns the same block; report 6 = the set Set Param writes, report 7 = the set the meter is logging with.

### Other reports (from HT2000Lib, not used here)

- Output report 4: `04 PP PP` selects log page `PPPP`; then input report 8 returns up to 12 five-byte log entries.

### Not available over USB (as far as known)

- **CO2 calibration**: neither the protocol nor the vendor software ("HT2000 Communication Tool") has it.
  The meter relies on automatic baseline calibration (ABC). Readings below ~400 ppm indoors mean the
  baseline has drifted; keep the meter powered and air the room / take it outside regularly.
- Set Time (`sync_time()`) and the CO2 alarm part of Set Param (`set_co2_alarm()`) are implemented; Stop Recording and the other Set Param fields are not.

## Sources

- https://github.com/gsuberland/HT2000Lib
- https://github.com/tomvanbraeckel/slab_ht2000
- https://globalblindspot.blogspot.com/2016/08/reverse-engineering-slab-ht2000-co2_11.html
- HT-501 manual: https://www.astroshop.eu/Produktdownloads/69001_Bedienungsanleitung_EN.pdf
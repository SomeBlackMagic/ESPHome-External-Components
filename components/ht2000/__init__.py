import esphome.codegen as cg
from esphome.components import binary_sensor, sensor, text_sensor, time
from esphome.components.usb_host import USBClient, register_usb_client, usb_device_schema
import esphome.config_validation as cv
from esphome.const import (
    CONF_CO2,
    CONF_HUMIDITY,
    CONF_TEMPERATURE,
    CONF_TIME_ID,
    CONF_UPDATE_INTERVAL,
    DEVICE_CLASS_CARBON_DIOXIDE,
    DEVICE_CLASS_HUMIDITY,
    DEVICE_CLASS_TEMPERATURE,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
    UNIT_CELSIUS,
    UNIT_PARTS_PER_MILLION,
    UNIT_PERCENT,
)
import esphome.final_validate as fv

CODEOWNERS = []
DEPENDENCIES = ["esp32"]
AUTO_LOAD = ["usb_host", "sensor", "text_sensor", "binary_sensor", "time"]

CONF_REPORT_ID = "report_id"
CONF_REPORT_LENGTH = "report_length"
CONF_DUMP_REPORTS = "dump_reports"
CONF_TEMPERATURE_ALARM_LOW = "temperature_alarm_low"
CONF_TEMPERATURE_ALARM_HIGH = "temperature_alarm_high"
CONF_HUMIDITY_ALARM_LOW = "humidity_alarm_low"
CONF_HUMIDITY_ALARM_HIGH = "humidity_alarm_high"
CONF_CO2_ALARM = "co2_alarm"
CONF_RECORD_COUNT = "record_count"
CONF_DEVICE_CLOCK = "device_clock"
CONF_RECORDING = "recording"
CONF_FAHRENHEIT_DISPLAY = "fahrenheit_display"


def _diag_temp():
    return sensor.sensor_schema(
        unit_of_measurement=UNIT_CELSIUS,
        accuracy_decimals=1,
        device_class=DEVICE_CLASS_TEMPERATURE,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        icon="mdi:thermometer-alert",
    )


def _diag_humidity():
    return sensor.sensor_schema(
        unit_of_measurement=UNIT_PERCENT,
        accuracy_decimals=1,
        device_class=DEVICE_CLASS_HUMIDITY,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        icon="mdi:water-alert",
    )

HT2000_VID = 0x10C4
HT2000_PID = 0x82CD
SETUP_PACKET_SIZE = 8

ht2000_ns = cg.esphome_ns.namespace("ht2000")
HT2000 = ht2000_ns.class_("HT2000", USBClient)

CONFIG_SCHEMA = usb_device_schema(HT2000, HT2000_VID, HT2000_PID).extend(
    {
        cv.Optional(CONF_UPDATE_INTERVAL, default="30s"): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_REPORT_ID, default=5): cv.uint8_t,
        cv.Optional(CONF_REPORT_LENGTH, default=64): cv.int_range(min=1, max=255),
        cv.Optional(CONF_TEMPERATURE): sensor.sensor_schema(
            unit_of_measurement=UNIT_CELSIUS,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_TEMPERATURE,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
        cv.Optional(CONF_HUMIDITY): sensor.sensor_schema(
            unit_of_measurement=UNIT_PERCENT,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_HUMIDITY,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
        cv.Optional(CONF_CO2): sensor.sensor_schema(
            unit_of_measurement=UNIT_PARTS_PER_MILLION,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_CARBON_DIOXIDE,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
        # Feature reports read once on connect (and by dump_reports()) and logged as hex.
        cv.Optional(CONF_DUMP_REPORTS, default=[6, 7]): cv.ensure_list(cv.uint8_t),
        cv.Optional(CONF_TEMPERATURE_ALARM_LOW): _diag_temp(),
        cv.Optional(CONF_TEMPERATURE_ALARM_HIGH): _diag_temp(),
        cv.Optional(CONF_HUMIDITY_ALARM_LOW): _diag_humidity(),
        cv.Optional(CONF_HUMIDITY_ALARM_HIGH): _diag_humidity(),
        cv.Optional(CONF_CO2_ALARM): sensor.sensor_schema(
            unit_of_measurement=UNIT_PARTS_PER_MILLION,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_CARBON_DIOXIDE,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            icon="mdi:molecule-co2",
        ),
        cv.Optional(CONF_RECORD_COUNT): sensor.sensor_schema(
            accuracy_decimals=0,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            icon="mdi:database",
        ),
        cv.Optional(CONF_DEVICE_CLOCK): text_sensor.text_sensor_schema(
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            icon="mdi:clock-outline",
        ),
        cv.Optional(CONF_RECORDING): binary_sensor.binary_sensor_schema(
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            icon="mdi:record-rec",
        ),
        cv.Optional(CONF_FAHRENHEIT_DISPLAY): binary_sensor.binary_sensor_schema(
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            icon="mdi:temperature-fahrenheit",
        ),
        # Clock source for sync_time() (vendor "Set Time").
        cv.Optional(CONF_TIME_ID): cv.use_id(time.RealTimeClock),
    }
)


def _final_validate(config):
    # Control transfers share the usb_host transfer buffers: setup packet + report must fit.
    host = fv.full_config.get().get("usb_host") or {}
    max_packet = host.get("max_packet_size", 64)
    needed = SETUP_PACKET_SIZE + config[CONF_REPORT_LENGTH]
    if needed > max_packet:
        raise cv.Invalid(
            f"ht2000 needs {needed} bytes per control transfer; set "
            f"'usb_host: max_packet_size: 128' (currently {max_packet})"
        )
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config):
    var = await register_usb_client(config)
    cg.add(var.set_update_interval(config[CONF_UPDATE_INTERVAL]))
    cg.add(var.set_report_id(config[CONF_REPORT_ID]))
    cg.add(var.set_report_length(config[CONF_REPORT_LENGTH]))
    if conf := config.get(CONF_TEMPERATURE):
        cg.add(var.set_temperature_sensor(await sensor.new_sensor(conf)))
    if conf := config.get(CONF_HUMIDITY):
        cg.add(var.set_humidity_sensor(await sensor.new_sensor(conf)))
    if conf := config.get(CONF_CO2):
        cg.add(var.set_co2_sensor(await sensor.new_sensor(conf)))
    for report_id in config[CONF_DUMP_REPORTS]:
        cg.add(var.add_dump_report(report_id))
    for key, setter in (
        (CONF_TEMPERATURE_ALARM_LOW, var.set_temperature_alarm_low_sensor),
        (CONF_TEMPERATURE_ALARM_HIGH, var.set_temperature_alarm_high_sensor),
        (CONF_HUMIDITY_ALARM_LOW, var.set_humidity_alarm_low_sensor),
        (CONF_HUMIDITY_ALARM_HIGH, var.set_humidity_alarm_high_sensor),
        (CONF_CO2_ALARM, var.set_co2_alarm_sensor),
        (CONF_RECORD_COUNT, var.set_record_count_sensor),
    ):
        if conf := config.get(key):
            cg.add(setter(await sensor.new_sensor(conf)))
    if conf := config.get(CONF_RECORDING):
        cg.add(var.set_recording_binary_sensor(await binary_sensor.new_binary_sensor(conf)))
    if conf := config.get(CONF_FAHRENHEIT_DISPLAY):
        cg.add(var.set_fahrenheit_binary_sensor(await binary_sensor.new_binary_sensor(conf)))
    if time_id := config.get(CONF_TIME_ID):
        cg.add(var.set_time(await cg.get_variable(time_id)))
    if conf := config.get(CONF_DEVICE_CLOCK):
        cg.add(var.set_device_clock_text_sensor(await text_sensor.new_text_sensor(conf)))
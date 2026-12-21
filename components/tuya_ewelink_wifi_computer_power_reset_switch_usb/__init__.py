import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor, button, select, switch, uart
from esphome.const import CONF_DISABLED_BY_DEFAULT, CONF_ID, DEVICE_CLASS_POWER

DEPENDENCIES = ["uart"]
AUTO_LOAD = ["binary_sensor", "button", "select", "switch"]
MULTI_CONF = True

ns = cg.esphome_ns.namespace("tuya_ewelink_wifi_computer_power_reset_switch_usb")
TuyaUsbPro = ns.class_("TuyaUsbPro", cg.Component, uart.UARTDevice)
PowerOnButton = ns.class_("PowerOnButton", button.Button)
ResetButton = ns.class_("ResetButton", button.Button)
DpSwitch = ns.class_("DpSwitch", switch.Switch)
RfRemoteSwitch = ns.class_("RfRemoteSwitch", switch.Switch)
ResetMode = ns.class_("ResetMode", select.Select)

CONFIG_SCHEMA = cv.Schema({
    cv.GenerateID(): cv.declare_id(TuyaUsbPro),
    cv.Optional("pc_power_status"): binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_POWER),
    cv.Optional("power_on"): button.button_schema(PowerOnButton),
    cv.Optional("reset"): button.button_schema(ResetButton).extend({
        cv.Optional(CONF_DISABLED_BY_DEFAULT, default=True): cv.boolean,
    }),
    cv.Optional("child_lock"): switch.switch_schema(DpSwitch),
    cv.Optional("rf_remote_control"): switch.switch_schema(RfRemoteSwitch, block_inverted=True),
    cv.Optional("reset_mode"): select.select_schema(ResetMode).extend({
        cv.Optional("mode_0", default="Force Reset"): cv.string_strict,
        cv.Optional("mode_1", default="Mode 1"): cv.string_strict,
    }),
}).extend(cv.COMPONENT_SCHEMA).extend(uart.UART_DEVICE_SCHEMA)

FINAL_VALIDATE_SCHEMA = uart.final_validate_device_schema(
    "tuya_ewelink_wifi_computer_power_reset_switch_usb", baud_rate=9600, require_rx=True, require_tx=True,
    data_bits=8, parity="NONE", stop_bits=1,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)
    if entry := config.get("pc_power_status"):
        cg.add(var.set_power_status(await binary_sensor.new_binary_sensor(entry)))
    if entry := config.get("power_on"):
        await button.new_button(entry, var)
    if entry := config.get("reset"):
        await button.new_button(entry, var)
    if entry := config.get("child_lock"):
        cg.add(var.set_child_lock(await switch.new_switch(entry, var, 40, 1)))
    if entry := config.get("rf_remote_control"):
        cg.add(var.set_remote_control(await switch.new_switch(entry, var)))
    if entry := config.get("reset_mode"):
        options = [entry["mode_0"], entry["mode_1"]]
        if options[0] == options[1]:
            raise cv.Invalid("reset_mode option names must differ")
        cg.add(var.set_reset_mode(await select.new_select(entry, var, options=options, fixed_options=True)))

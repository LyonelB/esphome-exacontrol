"""Exacontrol radio thermostat (Saunier Duval / Vaillant, 868 MHz) for ESPHome."""

import esphome.codegen as cg
from esphome.components import cc1101
import esphome.config_validation as cv
from esphome.const import CONF_ID

CODEOWNERS = ["@LyonelB"]
DEPENDENCIES = ["cc1101"]
AUTO_LOAD = ["sensor", "binary_sensor", "text_sensor"]

CONF_EXACONTROL_ID = "exacontrol_id"
CONF_CC1101_ID = "cc1101_id"
CONF_NETWORK_ID = "network_id"
CONF_THERMOSTAT_ADDRESS = "thermostat_address"
CONF_RECEIVER_ADDRESS = "receiver_address"
CONF_ALLOW_TRANSMIT = "allow_transmit"

exacontrol_ns = cg.esphome_ns.namespace("exacontrol")
ExacontrolComponent = exacontrol_ns.class_(
    "ExacontrolComponent", cg.Component, cc1101.CC1101Listener
)


def network_id(value):
    """Accept 0xA1B2C3D4, "A1B2C3D4" or "A1 B2 C3 D4"."""
    if isinstance(value, int):
        return cv.hex_uint32_t(value)
    text = str(value).replace(" ", "").replace(":", "")
    if text.lower().startswith("0x"):
        text = text[2:]
    if len(text) != 8:
        raise cv.Invalid("network_id must be 4 bytes, for example A1 B2 C3 D4")
    try:
        return cv.hex_uint32_t(int(text, 16))
    except ValueError as err:
        raise cv.Invalid(f"invalid network_id: {value}") from err


CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(ExacontrolComponent),
        cv.GenerateID(CONF_CC1101_ID): cv.use_id(cc1101.CC1101Component),
        cv.Optional(CONF_NETWORK_ID): network_id,
        cv.Optional(CONF_THERMOSTAT_ADDRESS, default=0x30): cv.hex_uint8_t,
        cv.Optional(CONF_RECEIVER_ADDRESS, default=0x15): cv.hex_uint8_t,
        cv.Optional(CONF_ALLOW_TRANSMIT, default=False): cv.boolean,
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    radio = await cg.get_variable(config[CONF_CC1101_ID])
    cg.add(var.set_cc1101(radio))
    cg.add(radio.register_listener(var))
    if CONF_NETWORK_ID in config:
        cg.add(var.set_network_id(config[CONF_NETWORK_ID]))
    cg.add(var.set_thermostat_address(config[CONF_THERMOSTAT_ADDRESS]))
    cg.add(var.set_receiver_address(config[CONF_RECEIVER_ADDRESS]))
    cg.add(var.set_allow_transmit(config[CONF_ALLOW_TRANSMIT]))

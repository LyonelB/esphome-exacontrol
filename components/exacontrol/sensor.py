import esphome.codegen as cg
from esphome.components import sensor
import esphome.config_validation as cv
from esphome.const import (
    DEVICE_CLASS_SIGNAL_STRENGTH,
    DEVICE_CLASS_TEMPERATURE,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
    UNIT_CELSIUS,
    UNIT_DECIBEL_MILLIWATT,
)

from . import CONF_EXACONTROL_ID, ExacontrolComponent

CONF_ROOM_TEMPERATURE = "room_temperature"
CONF_SETPOINT = "setpoint"
CONF_RSSI = "rssi"
CONF_OUTDOOR_TEMPERATURE = "outdoor_temperature"
CONF_CONSTANT_SETPOINT = "constant_setpoint"
CONF_DHW_SETPOINT = "dhw_setpoint"
CONF_VACATION_TEMPERATURE = "vacation_temperature"
CONF_OUTDOOR_LINK = "outdoor_link"


def _temperature(decimals=1, state_class=STATE_CLASS_MEASUREMENT):
    return sensor.sensor_schema(
        unit_of_measurement=UNIT_CELSIUS,
        accuracy_decimals=decimals,
        device_class=DEVICE_CLASS_TEMPERATURE,
        state_class=state_class,
    )


CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_EXACONTROL_ID): cv.use_id(ExacontrolComponent),
        cv.Optional(CONF_ROOM_TEMPERATURE): sensor.sensor_schema(
            unit_of_measurement=UNIT_CELSIUS,
            accuracy_decimals=2,
            device_class=DEVICE_CLASS_TEMPERATURE,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
        cv.Optional(CONF_SETPOINT): sensor.sensor_schema(
            unit_of_measurement=UNIT_CELSIUS,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_TEMPERATURE,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
        cv.Optional(CONF_RSSI): sensor.sensor_schema(
            unit_of_measurement=UNIT_DECIBEL_MILLIWATT,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_SIGNAL_STRENGTH,
            state_class=STATE_CLASS_MEASUREMENT,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
        cv.Optional(CONF_OUTDOOR_TEMPERATURE): _temperature(0),
        cv.Optional(CONF_CONSTANT_SETPOINT): _temperature(),
        cv.Optional(CONF_DHW_SETPOINT): _temperature(),
        cv.Optional(CONF_VACATION_TEMPERATURE): _temperature(),
        # Outdoor sensor radio link quality (register 0x3E, read on request).
        cv.Optional(CONF_OUTDOOR_LINK): sensor.sensor_schema(
            accuracy_decimals=0,
            icon="mdi:signal-variant",
            state_class=STATE_CLASS_MEASUREMENT,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
    }
)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_EXACONTROL_ID])
    if conf := config.get(CONF_ROOM_TEMPERATURE):
        cg.add(parent.set_room_temperature_sensor(await sensor.new_sensor(conf)))
    if conf := config.get(CONF_SETPOINT):
        cg.add(parent.set_setpoint_sensor(await sensor.new_sensor(conf)))
    if conf := config.get(CONF_RSSI):
        cg.add(parent.set_rssi_sensor(await sensor.new_sensor(conf)))
    if conf := config.get(CONF_OUTDOOR_TEMPERATURE):
        cg.add(parent.set_outdoor_temperature_sensor(await sensor.new_sensor(conf)))
    if conf := config.get(CONF_CONSTANT_SETPOINT):
        cg.add(parent.set_constant_setpoint_sensor(await sensor.new_sensor(conf)))
    if conf := config.get(CONF_DHW_SETPOINT):
        cg.add(parent.set_dhw_setpoint_sensor(await sensor.new_sensor(conf)))
    if conf := config.get(CONF_VACATION_TEMPERATURE):
        cg.add(parent.set_vacation_temperature_sensor(await sensor.new_sensor(conf)))
    if conf := config.get(CONF_OUTDOOR_LINK):
        cg.add(parent.set_outdoor_link_sensor(await sensor.new_sensor(conf)))

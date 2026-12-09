import esphome.codegen as cg
from esphome.components import binary_sensor
import esphome.config_validation as cv
from esphome.const import DEVICE_CLASS_CONNECTIVITY, ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_EXACONTROL_ID, ExacontrolComponent

CONF_OVERRIDE_ACTIVE = "override_active"
CONF_RECEIVER_LINK = "receiver_link"
CONF_HEATING_ENABLED = "heating_enabled"
CONF_HEATING_PROGRAM_ENABLED = "heating_program_enabled"
CONF_DHW_ENABLED = "dhw_enabled"
CONF_DHW_PROGRAM_ENABLED = "dhw_program_enabled"
CONF_VACATION_ACTIVE = "vacation_active"

# key -> setter
SIMPLE = {
    CONF_OVERRIDE_ACTIVE: "set_override_active_binary_sensor",
    CONF_HEATING_ENABLED: "set_heating_enabled_binary_sensor",
    CONF_HEATING_PROGRAM_ENABLED: "set_heating_program_enabled_binary_sensor",
    CONF_DHW_ENABLED: "set_dhw_enabled_binary_sensor",
    CONF_DHW_PROGRAM_ENABLED: "set_dhw_program_enabled_binary_sensor",
    CONF_VACATION_ACTIVE: "set_vacation_active_binary_sensor",
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_EXACONTROL_ID): cv.use_id(ExacontrolComponent),
        cv.Optional(CONF_RECEIVER_LINK): binary_sensor.binary_sensor_schema(
            device_class=DEVICE_CLASS_CONNECTIVITY,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
        **{cv.Optional(key): binary_sensor.binary_sensor_schema() for key in SIMPLE},
    }
)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_EXACONTROL_ID])
    if conf := config.get(CONF_RECEIVER_LINK):
        cg.add(
            parent.set_receiver_link_binary_sensor(
                await binary_sensor.new_binary_sensor(conf)
            )
        )
    for key, setter in SIMPLE.items():
        if conf := config.get(key):
            sens = await binary_sensor.new_binary_sensor(conf)
            cg.add(getattr(parent, setter)(sens))

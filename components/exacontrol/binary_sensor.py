import esphome.codegen as cg
from esphome.components import binary_sensor
import esphome.config_validation as cv
from esphome.const import DEVICE_CLASS_CONNECTIVITY, ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_EXACONTROL_ID, ExacontrolComponent

CONF_OVERRIDE_ACTIVE = "override_active"
CONF_RECEIVER_LINK = "receiver_link"

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_EXACONTROL_ID): cv.use_id(ExacontrolComponent),
        cv.Optional(CONF_OVERRIDE_ACTIVE): binary_sensor.binary_sensor_schema(),
        cv.Optional(CONF_RECEIVER_LINK): binary_sensor.binary_sensor_schema(
            device_class=DEVICE_CLASS_CONNECTIVITY,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
    }
)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_EXACONTROL_ID])
    if conf := config.get(CONF_OVERRIDE_ACTIVE):
        cg.add(
            parent.set_override_active_binary_sensor(
                await binary_sensor.new_binary_sensor(conf)
            )
        )
    if conf := config.get(CONF_RECEIVER_LINK):
        cg.add(
            parent.set_receiver_link_binary_sensor(
                await binary_sensor.new_binary_sensor(conf)
            )
        )

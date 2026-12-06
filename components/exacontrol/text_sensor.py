import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_EXACONTROL_ID, ExacontrolComponent

CONF_SETPOINT_UNTIL = "setpoint_until"
CONF_BOILER_TIME = "boiler_time"
CONF_LAST_FRAME = "last_frame"

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_EXACONTROL_ID): cv.use_id(ExacontrolComponent),
        cv.Optional(CONF_SETPOINT_UNTIL): text_sensor.text_sensor_schema(),
        cv.Optional(CONF_BOILER_TIME): text_sensor.text_sensor_schema(
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
        cv.Optional(CONF_LAST_FRAME): text_sensor.text_sensor_schema(
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
    }
)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_EXACONTROL_ID])
    if conf := config.get(CONF_SETPOINT_UNTIL):
        cg.add(
            parent.set_setpoint_until_text_sensor(
                await text_sensor.new_text_sensor(conf)
            )
        )
    if conf := config.get(CONF_BOILER_TIME):
        cg.add(
            parent.set_boiler_time_text_sensor(await text_sensor.new_text_sensor(conf))
        )
    if conf := config.get(CONF_LAST_FRAME):
        cg.add(
            parent.set_last_frame_text_sensor(await text_sensor.new_text_sensor(conf))
        )

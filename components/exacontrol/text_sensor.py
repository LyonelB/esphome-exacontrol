import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_EXACONTROL_ID, ExacontrolComponent

CONF_SETPOINT_UNTIL = "setpoint_until"
CONF_BOILER_TIME = "boiler_time"
CONF_LAST_FRAME = "last_frame"
CONF_RAW_FRAME = "raw_frame"
CONF_HEATING_PROGRAM = "heating_program"
CONF_DHW_PROGRAM = "dhw_program"
CONF_VACATION_START = "vacation_start"
CONF_VACATION_END = "vacation_end"

DAYS = ["monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday"]

PROGRAM_SCHEMA = cv.Schema(
    {cv.Optional(day): text_sensor.text_sensor_schema(icon="mdi:calendar-clock") for day in DAYS}
)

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
        # Every received packet in hex with its level, "<bytes> | -68 dBm".
        cv.Optional(CONF_RAW_FRAME): text_sensor.text_sensor_schema(
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            icon="mdi:code-brackets",
        ),
        # Day programmes, as "00:00 17° · 07:50 19° · 22:30 17°".
        cv.Optional(CONF_HEATING_PROGRAM): PROGRAM_SCHEMA,
        cv.Optional(CONF_DHW_PROGRAM): PROGRAM_SCHEMA,
        cv.Optional(CONF_VACATION_START): text_sensor.text_sensor_schema(
            icon="mdi:bag-suitcase"
        ),
        cv.Optional(CONF_VACATION_END): text_sensor.text_sensor_schema(
            icon="mdi:bag-suitcase"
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
    if conf := config.get(CONF_RAW_FRAME):
        cg.add(
            parent.set_raw_frame_text_sensor(await text_sensor.new_text_sensor(conf))
        )
    if conf := config.get(CONF_LAST_FRAME):
        cg.add(
            parent.set_last_frame_text_sensor(await text_sensor.new_text_sensor(conf))
        )
    for key, setter in (
        (CONF_HEATING_PROGRAM, "set_heating_program_text_sensor"),
        (CONF_DHW_PROGRAM, "set_dhw_program_text_sensor"),
    ):
        program = config.get(key) or {}
        for index, day in enumerate(DAYS):
            if conf := program.get(day):
                sens = await text_sensor.new_text_sensor(conf)
                cg.add(getattr(parent, setter)(index, sens))
    if conf := config.get(CONF_VACATION_START):
        cg.add(
            parent.set_vacation_start_text_sensor(
                await text_sensor.new_text_sensor(conf)
            )
        )
    if conf := config.get(CONF_VACATION_END):
        cg.add(
            parent.set_vacation_end_text_sensor(await text_sensor.new_text_sensor(conf))
        )

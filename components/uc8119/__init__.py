import inspect

from esphome import automation
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import i2c
from esphome.const import CONF_ID, CONF_RESET_PIN, CONF_STATE
from esphome import pins

DEPENDENCIES = ["i2c"]
CODEOWNERS = ["@oxynatOr"]

CONF_BUSY_PIN = "busy_pin"
CONF_ENABLE_PIN = "enable_pin"
CONF_GHOST_CLEAR_INTERVAL = "ghost_clear_interval"
CONF_FULL_UPDATE_EVERY = "full_update_every"
CONF_FULL = "full"
CONF_SEGMENT = "segment"

SEGMENT_COUNT = 136

def _ghost_clear_interval(value):
    # A plain 0 (= off) has no time unit, which the time validator rejects
    if value in (0, "0"):
        value = "0s"
    return cv.positive_time_period_milliseconds(value)


uc8119_ns = cg.esphome_ns.namespace("uc8119")
UC8119 = uc8119_ns.class_("UC8119", cg.Component, i2c.I2CDevice)

SetSegmentAction = uc8119_ns.class_("SetSegmentAction", automation.Action)
RefreshAction = uc8119_ns.class_("RefreshAction", automation.Action)

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(UC8119),
            cv.Required(CONF_RESET_PIN): pins.gpio_output_pin_schema,
            cv.Required(CONF_BUSY_PIN): pins.gpio_input_pin_schema,
            cv.Optional(CONF_ENABLE_PIN): pins.gpio_output_pin_schema,
            cv.Optional(CONF_FULL_UPDATE_EVERY, default=10): cv.uint32_t,
            cv.Optional(CONF_GHOST_CLEAR_INTERVAL, default="30min"): _ghost_clear_interval,  # 0 = off
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    .extend(i2c.i2c_device_schema(0x50))
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await i2c.register_i2c_device(var, config)

    reset = await cg.gpio_pin_expression(config[CONF_RESET_PIN])
    cg.add(var.set_reset_pin(reset))

    busy = await cg.gpio_pin_expression(config[CONF_BUSY_PIN])
    cg.add(var.set_busy_pin(busy))

    cg.add(var.set_full_update_every(config[CONF_FULL_UPDATE_EVERY]))
    cg.add(var.set_ghost_clear_interval(config[CONF_GHOST_CLEAR_INTERVAL]))

    if CONF_ENABLE_PIN in config:
        en = await cg.gpio_pin_expression(config[CONF_ENABLE_PIN])
        cg.add(var.set_enable_pin(en))


# Newer ESPHome versions want to know that no action continues later (e.g. from
# loop()); older ones do not have the parameter.
_ACTION_ARGS = (
    {"synchronous": True}
    if "synchronous" in inspect.signature(automation.register_action).parameters
    else {}
)

SIMPLE_ACTION_SCHEMA = automation.maybe_simple_id({cv.GenerateID(): cv.use_id(UC8119)})


async def _simple_action_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    return var


for _name, _class in (
    ("clear", "ClearAction"),
    ("commit", "CommitAction"),
    ("request_ghost_clear", "RequestGhostClearAction"),
    ("power_on", "PowerOnAction"),
    ("power_off", "PowerOffAction"),
):
    automation.register_action(
        f"uc8119.{_name}",
        uc8119_ns.class_(_class, automation.Action),
        SIMPLE_ACTION_SCHEMA,
        **_ACTION_ARGS,
    )(_simple_action_to_code)


@automation.register_action(
    "uc8119.set_segment",
    SetSegmentAction,
    cv.Schema(
        {
            cv.GenerateID(): cv.use_id(UC8119),
            cv.Required(CONF_SEGMENT): cv.templatable(cv.int_range(min=0, max=SEGMENT_COUNT - 1)),
            cv.Optional(CONF_STATE, default=True): cv.templatable(cv.boolean),
        }
    ),
    **_ACTION_ARGS,
)
async def set_segment_to_code(config, action_id, template_arg, args):
    var = await _simple_action_to_code(config, action_id, template_arg, args)
    cg.add(var.set_segment(await cg.templatable(config[CONF_SEGMENT], args, cg.uint8)))
    cg.add(var.set_state(await cg.templatable(config[CONF_STATE], args, cg.bool_)))
    return var


@automation.register_action(
    "uc8119.refresh",
    RefreshAction,
    automation.maybe_simple_id(
        {
            cv.GenerateID(): cv.use_id(UC8119),
            cv.Optional(CONF_FULL, default=False): cv.templatable(cv.boolean),
        }
    ),
    **_ACTION_ARGS,
)
async def refresh_to_code(config, action_id, template_arg, args):
    var = await _simple_action_to_code(config, action_id, template_arg, args)
    cg.add(var.set_full(await cg.templatable(config[CONF_FULL], args, cg.bool_)))
    return var

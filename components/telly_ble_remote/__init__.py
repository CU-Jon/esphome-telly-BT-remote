import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor, button, esp32_ble, esp32_ble_server
from esphome.const import CONF_ID, DEVICE_CLASS_CONNECTIVITY, ENTITY_CATEGORY_DIAGNOSTIC

DEPENDENCIES = ["esp32_ble", "esp32_ble_server"]
AUTO_LOAD = ["binary_sensor", "button"]
CONFLICTS_WITH = ["esp32_ble_beacon", "esp32_ble_tracker", "esp32_improv"]

CONF_SERVER_ID = "server_id"
CONF_REPORT_ID = "report_id"
CONF_SUBSCRIPTION_ID = "subscription_id"
CONF_PAIR_BUTTON = "pair_button"
CONF_SLEEP_BUTTON = "sleep_button"
CONF_COMMANDS = "commands"
CONF_READY = "ready"

# Telly turns off both screens when Power is held for at least three seconds.
SLEEP_HOLD_MS = 3500
# TYRC-1 Consumer Page usages, including Telly's extended key map.
COMMAND_USAGES = {
    "power": 0x0030,
    "input": 0x01BB,
    "home": 0x0223,
    "back": 0x0224,
    "menu": 0x0040,
    "red_button": 0x0221,
    "top_screen": 0x007A,
    "bottom_screen": 0x0079,
    "up": 0x0042,
    "down": 0x0043,
    "left": 0x0044,
    "right": 0x0045,
    "ok": 0x0041,
    "mute": 0x00E2,
    "volume_up": 0x00E9,
    "volume_down": 0x00EA,
    "a": 0x00E5,
    "b": 0x0203,
}

ns = cg.esphome_ns.namespace("telly_ble_remote")
TellyBleRemote = ns.class_("TellyBleRemote", cg.Component)
TellyPairButton = ns.class_("TellyPairButton", button.Button)
TellyCommandButton = ns.class_("TellyCommandButton", button.Button)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(TellyBleRemote),
        cv.Required(esp32_ble.CONF_BLE_ID): cv.use_id(esp32_ble.ESP32BLE),
        cv.Required(CONF_SERVER_ID): cv.use_id(esp32_ble_server.BLEServer),
        cv.Required(CONF_REPORT_ID): cv.use_id(esp32_ble_server.BLECharacteristic),
        cv.Required(CONF_SUBSCRIPTION_ID): cv.use_id(esp32_ble_server.BLEDescriptor),
        cv.Required(CONF_PAIR_BUTTON): button.button_schema(TellyPairButton),
        cv.Required(CONF_SLEEP_BUTTON): button.button_schema(TellyCommandButton),
        cv.Optional(CONF_COMMANDS, default={}): cv.Schema(
            {
                cv.Optional(command): button.button_schema(TellyCommandButton)
                for command in COMMAND_USAGES
            }
        ),
        cv.Required(CONF_READY): binary_sensor.binary_sensor_schema(
            binary_sensor.BinarySensor,
            device_class=DEVICE_CLASS_CONNECTIVITY,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    radio = await cg.get_variable(config[esp32_ble.CONF_BLE_ID])
    server = await cg.get_variable(config[CONF_SERVER_ID])
    report = await cg.get_variable(config[CONF_REPORT_ID])
    subscription = await cg.get_variable(config[CONF_SUBSCRIPTION_ID])
    ready = await binary_sensor.new_binary_sensor(config[CONF_READY])
    remote = cg.new_Pvariable(config[CONF_ID], server, report, subscription, ready)
    await cg.register_component(remote, config)
    esp32_ble.register_gap_event_handler(radio, remote)
    esp32_ble.register_gatts_event_handler(radio, remote)
    esp32_ble.register_ble_status_event_handler(radio, remote)

    pair = await button.new_button(config[CONF_PAIR_BUTTON])
    cg.add(pair.set_remote(remote))
    await button.new_button(config[CONF_SLEEP_BUTTON], remote, COMMAND_USAGES["power"], SLEEP_HOLD_MS)
    for command, button_config in config[CONF_COMMANDS].items():
        await button.new_button(button_config, remote, COMMAND_USAGES[command])

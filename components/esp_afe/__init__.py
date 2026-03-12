import esphome.codegen as cg
import esphome.config_validation as cv
from esphome import automation
from esphome.components import esp32, microphone
from esphome.const import CONF_ID, CONF_MICROPHONE

DEPENDENCIES = ["microphone"]
CODEOWNERS = ["@sean"]

esp_afe_ns = cg.esphome_ns.namespace("esp_afe")
EspAfeComponent = esp_afe_ns.class_("EspAfeComponent", cg.Component)

CONF_WAKE_WORD_MODEL = "wake_word_model"
CONF_ON_WAKE_WORD_DETECTED = "on_wake_word_detected"

WAKENET_MODELS = {
    "wn9_hilexin": "CONFIG_SR_WN_WN9_HILEXIN",
    "wn9_hiesp": "CONFIG_SR_WN_WN9_HIESP",
    "wn9_xiaoying": "CONFIG_SR_WN_WN9_XIAOYING",
    "wn9_nihaoxiaozhi": "CONFIG_SR_WN_WN9_NIHAOXIAOZHI",
}

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(EspAfeComponent),
            cv.Optional(CONF_MICROPHONE, default={}): microphone.microphone_source_schema(
                min_bits_per_sample=16,
                max_bits_per_sample=16,
                min_channels=1,
                max_channels=1,
            ),
            cv.Optional(CONF_WAKE_WORD_MODEL, default="wn9_hilexin"): cv.one_of(
                *WAKENET_MODELS, lower=True
            ),
            cv.Optional(CONF_ON_WAKE_WORD_DETECTED): automation.validate_automation(
                single=True
            ),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on_esp32,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    mic_source = await microphone.microphone_source_to_code(config[CONF_MICROPHONE])
    cg.add(var.set_microphone_source(mic_source))

    model_name = config[CONF_WAKE_WORD_MODEL]
    cg.add(var.set_wake_word_model(model_name))

    esp32.add_idf_component(
        name="esp-sr",
        repo="https://github.com/espressif/esp-sr.git",
        ref="v1.8.0",
    )

    sdkconfig_key = WAKENET_MODELS[model_name]
    esp32.add_idf_sdkconfig_option(sdkconfig_key, True)

    if CONF_ON_WAKE_WORD_DETECTED in config:
        await automation.build_automation(
            var.get_wake_word_detected_trigger(),
            [(cg.std_string, "wake_word")],
            config[CONF_ON_WAKE_WORD_DETECTED],
        )

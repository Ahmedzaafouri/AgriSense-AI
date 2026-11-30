idf_component_register(
    SRCS "main.c" "sensor_acq.c" "net_mqtt.c" "flash_storage.c" "ai_farm_cls.cpp"
    INCLUDE_DIRS "."
    REQUIRES esp_adc driver esp_event esp_netif esp_pm esp_timer esp_wifi freertos json led_strip log mqtt nvs_flash spiffs esp-dl
    # Demo images for the AI command (AI:<name>.jpg / {"ai":"<name>.jpg"})
    EMBED_FILES "../../ml/esp32-demo/main/test_images/fire.jpg"
                "../../ml/esp32-demo/main/test_images/flood.jpg"
                "../../ml/esp32-demo/main/test_images/normal.jpg"
                "../../ml/esp32-demo/main/test_images/rain.jpg"
)

# Embed the trained classifier (output of ml/scripts/train_and_convert.py),
# 16-byte aligned as ESP-DL requires. Retrain -> rebuild picks the new model up.
idf_build_get_property(component_targets __COMPONENT_TARGETS)
if("___idf_espressif__esp-dl" IN_LIST component_targets)
    idf_component_get_property(espdl_dir espressif__esp-dl COMPONENT_DIR)
else()
    idf_component_get_property(espdl_dir esp-dl COMPONENT_DIR)
endif()
set(cmake_dir ${espdl_dir}/fbs_loader/cmake)  # used inside utilities.cmake
include(${cmake_dir}/utilities.cmake)
target_add_aligned_binary_data(${COMPONENT_LIB} "${PROJECT_DIR}/../ml/models/farm_cls.espdl" BINARY)

idf_component_register(
    SRCS "main.c" "sensor_acq.c" "net_mqtt.c" "flash_storage.c" "app_shared.h"
    INCLUDE_DIRS "."
    REQUIRES esp_adc driver esp_event esp_netif esp_pm esp_timer esp_wifi freertos json led_strip log mqtt nvs_flash spiffs
)
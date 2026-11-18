#include "app_shared.h"
#include "driver/gpio.h"
#include "led_strip.h"
#include "esp_pm.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "AGRISENSE_MAIN";
#define PUMP_GPIO GPIO_NUM_2
#define RGB_GPIO  38  // Change to 48 if your board silkscreen says RGB=48

device_config_t g_cfg;
device_state_t g_state = {.last_ai_cmd = "NONE"};
static led_strip_handle_t led_strip;

void actuators_init(void) {
    gpio_reset_pin(PUMP_GPIO);
    gpio_set_direction(PUMP_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(PUMP_GPIO, 0);

    led_strip_config_t strip_cfg = {.strip_gpio_num = RGB_GPIO, .max_leds = 1};
    led_strip_rmt_config_t rmt_cfg = {.resolution_hz = 10 * 1000 * 1000};
    ESP_ERROR_CHECK(led_strip_new_rmt_device(&strip_cfg, &rmt_cfg, &led_strip));
    actuators_set_rgb(0, 40, 0);
}

void actuators_set_pump(bool on) {
    g_state.pump_on = on;
    gpio_set_level(PUMP_GPIO, on ? 1 : 0);
}

void actuators_set_rgb(uint8_t r, uint8_t g, uint8_t b) {
    led_strip_set_pixel(led_strip, 0, r, g, b);
    led_strip_refresh(led_strip);
}

static void power_management_init(void) {
    esp_pm_config_t pm_cfg = {
        .max_freq_mhz = 240,
        .min_freq_mhz = 80,
        .light_sleep_enable = true
    };
    ESP_ERROR_CHECK(esp_pm_configure(&pm_cfg));
    ESP_LOGI(TAG, "Power Management enabled: DFS (80-240MHz) + Automatic Light-Sleep");
}

void app_main(void) {
    power_management_init();
    storage_init_and_load_cfg();
    actuators_init();
    sensors_init();
    net_init_all();

    while (1) {
        sensors_read_all();

        if (g_state.soil_pct < g_cfg.soil_min_pct) {
            actuators_set_pump(true);
            actuators_set_rgb(0, 0, 60); // Blue: Soil dry -> Irrigating
        } else if (g_state.temp_c > g_cfg.temp_max_c) {
            actuators_set_pump(true);
            actuators_set_rgb(60, 0, 0); // Red: High temp -> Cooling ON
        } else if (strcmp(g_state.last_ai_cmd, "START_IRRIGATION") != 0) {
            actuators_set_pump(false);
            actuators_set_rgb(0, 40, 0); // Green: Normal
        }

        storage_append_history();
        net_publish_telemetry();

        vTaskDelay(pdMS_TO_TICKS(g_cfg.sample_period_s * 1000));
    }
}

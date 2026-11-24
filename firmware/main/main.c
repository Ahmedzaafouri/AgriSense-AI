#include "app_shared.h"
#include "driver/gpio.h"
#include "led_strip.h"
#include "esp_pm.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include "esp_sleep.h"

static const char *TAG = "AGRISENSE_MAIN";
#define PUMP_GPIO GPIO_NUM_5
#define RGB_GPIO  48  // Change to 48 if your board silkscreen says RGB=48
RTC_DATA_ATTR static int boot_count = 0;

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
        .light_sleep_enable = false/// Set to true to enable light sleep when no locks are taken
    };
    ESP_ERROR_CHECK(esp_pm_configure(&pm_cfg));
    ESP_LOGI(TAG, "Power Management enabled: DFS (80-240MHz) + Automatic Light-Sleep");
}
static void enter_rtc_deep_sleep(uint64_t sleep_seconds) {
    ESP_LOGW(TAG, "Entering RTC Deep-Sleep for %llu seconds...", sleep_seconds);
    actuators_set_pump(false);
    actuators_set_rgb(0, 0, 0);
    vTaskDelay(pdMS_TO_TICKS(100)); // Allow UART log to flush

    esp_sleep_enable_timer_wakeup(sleep_seconds * 1000000ULL);
    esp_deep_sleep_start();
}

void app_main(void) {
    boot_count++;
    esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
    ESP_LOGI(TAG, "Boot #%d | Wakeup cause: %d (4 = RTC Timer)", boot_count, cause);

    power_management_init();
    storage_init_and_load_cfg();
    actuators_init();
    sensors_init();
    net_init_all();
    ai_init();

    while (1) {
        sensors_read_all();

        // Trigger RTC Deep-Sleep if battery is critically low (<= 10%)
        if (g_state.battery_pct <= 10) {
            net_publish_telemetry();
            enter_rtc_deep_sleep(15); // Sleeps 15s at ~7 uA, then wakes & reboots
        }
        // Priority: MQTT override > AI order > sensor thresholds
        if (g_state.mqtt_pump_override) {
            actuators_set_pump(g_state.mqtt_pump_on);
        } else if (strcmp(g_state.last_ai_cmd, "EMERGENCY_STOP") == 0 ||
                   strcmp(g_state.last_ai_cmd, "STOP_IRRIGATION") == 0) {
            actuators_set_pump(false);
        } else if (strcmp(g_state.last_ai_cmd, "START_IRRIGATION") == 0) {
            actuators_set_pump(true);
        } else if (g_state.soil_pct < g_cfg.soil_min_pct) {
            actuators_set_pump(true);
        } else if (g_state.temp_c > g_cfg.temp_max_c) {
            actuators_set_pump(true);
        } else {
            actuators_set_pump(false);
        }

        if (g_state.mqtt_led_override) {
            uint8_t level = g_state.mqtt_led_on ? 40 : 0;
            actuators_set_rgb(level, level, level);
        } else {
            if (g_state.fire) {
                actuators_set_rgb(80, 0, 0);       // fire: bright red
            } else if (g_state.flood) {
                actuators_set_rgb(60, 0, 60);      // flood: magenta
            } else if (g_state.rain) {
                actuators_set_rgb(0, 40, 40);      // rain: cyan
            } else if (g_state.soil_pct < g_cfg.soil_min_pct) {
                actuators_set_rgb(0, 0, 60);
            } else if (g_state.temp_c > g_cfg.temp_max_c) {
                actuators_set_rgb(60, 0, 0);
            } else {
                actuators_set_rgb(0, 40, 0);
            }
        }
        storage_append_history();
        net_publish_telemetry();
        //esp_pm_dump_locks(stdout);  for enabling the light sleep 

        vTaskDelay(pdMS_TO_TICKS(g_cfg.sample_period_s * 1000));
    }
}

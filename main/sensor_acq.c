#include "app_shared.h"
#include "esp_adc/adc_oneshot.h"
#include "driver/uart.h"
#include "cJSON.h"
#include "esp_log.h"
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "SENSORS";
static adc_oneshot_unit_handle_t adc1_handle;
static char serial_line[512];
static size_t serial_line_length;
static bool serial_line_overflow;
static bool simulator_active;

static void update_float(cJSON *root, const char *key, float *value) {
    cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (cJSON_IsNumber(item) && isfinite(item->valuedouble)) {
        *value = (float)item->valuedouble;
    }
}

static void update_int(cJSON *root, const char *key, int *value) {
    cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (cJSON_IsNumber(item) && isfinite(item->valuedouble) &&
        item->valuedouble >= INT_MIN && item->valuedouble <= INT_MAX) {
        *value = (int)item->valuedouble;
    }
}

static void update_uint32(cJSON *root, const char *key, uint32_t *value) {
    cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (cJSON_IsNumber(item) && isfinite(item->valuedouble) &&
        item->valuedouble >= 0 && item->valuedouble <= UINT32_MAX) {
        *value = (uint32_t)item->valuedouble;
    }
}

static void update_bool(cJSON *root, const char *key, bool *value) {
    cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (cJSON_IsBool(item)) {
        *value = cJSON_IsTrue(item);
    }
}

static void update_state(cJSON *root) {
    cJSON *item = cJSON_GetObjectItemCaseSensitive(root, "state");
    if (!cJSON_IsString(item) || item->valuestring == NULL) {
        return;
    }

    const char *state = item->valuestring;
    if (strcmp(state, "normal") == 0 || strcmp(state, "rain") == 0 ||
        strcmp(state, "flood") == 0 || strcmp(state, "fire") == 0) {
        snprintf(g_state.state, sizeof(g_state.state), "%s", state);
    } else {
        ESP_LOGW(TAG, "Ignoring invalid sensor state: %s", state);
    }
}

static bool parse_sensor_line(const char *line) {
    const char *json_start = strchr(line, '{');
    if (json_start == NULL) {
        return false;
    }

    cJSON *root = cJSON_Parse(json_start);
    if (!cJSON_IsObject(root)) {
        ESP_LOGW(TAG, "Ignoring invalid sensor JSON");
        cJSON_Delete(root);
        return false;
    }

    update_float(root, "temp", &g_state.temp_c);
    update_float(root, "hum", &g_state.hum_pct);
    update_float(root, "soil_temp", &g_state.soil_temp_c);
    update_int(root, "soil_hum", &g_state.soil_pct);
    update_int(root, "battery", &g_state.battery_pct);
    update_int(root, "light", &g_state.light_lux);
    update_float(root, "pressure", &g_state.pressure_hpa);
    update_int(root, "co2", &g_state.co2_ppm);
    update_float(root, "wind_speed", &g_state.wind_speed_mps);
    update_uint32(root, "uptime", &g_state.uptime_s);
    update_bool(root, "rain", &g_state.rain);
    update_bool(root, "flood", &g_state.flood);
    update_bool(root, "fire", &g_state.fire);
    update_state(root);

    // {"ai":"fire.jpg"} -> run the farm classifier on that image
    cJSON *ai = cJSON_GetObjectItemCaseSensitive(root, "ai");
    if (cJSON_IsString(ai) && ai->valuestring != NULL) {
        ai_request_image(ai->valuestring);
    }

    cJSON_Delete(root);
    simulator_active = true;
    ESP_LOGI(TAG, "Sensor metrics received: temp=%.1fC hum=%.1f%% soil=%d%%",
             g_state.temp_c, g_state.hum_pct, g_state.soil_pct);
    return true;
}

static void process_serial_bytes(const uint8_t *bytes, size_t length) {
    for (size_t i = 0; i < length; i++) {
        const char ch = (char)bytes[i];
        if (ch == '\r') {
            continue;
        }
        if (ch == '\n') {
            if (serial_line_overflow) {
                ESP_LOGW(TAG, "Ignoring oversized sensor serial line");
            } else if (serial_line_length > 0) {
                serial_line[serial_line_length] = '\0';
                parse_sensor_line(serial_line);
            }
            serial_line_length = 0;
            serial_line_overflow = false;
            continue;
        }
        if (!serial_line_overflow) {
            if (serial_line_length < sizeof(serial_line) - 1) {
                serial_line[serial_line_length++] = ch;
            } else {
                serial_line_length = 0;
                serial_line_overflow = true;
            }
        }
    }
}

void sensors_init(void) {
    adc_oneshot_unit_init_cfg_t init_cfg = {.unit_id = ADC_UNIT_1};
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&init_cfg, &adc1_handle));

    adc_oneshot_chan_cfg_t chan_cfg = {
        .bitwidth = ADC_BITWIDTH_12,
        .atten = ADC_ATTEN_DB_12,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc1_handle, ADC_CHANNEL_3, &chan_cfg));

    uart_config_t uart_cfg = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
    };
    uart_param_config(UART_NUM_0, &uart_cfg);
    // Room for several emulator lines (~250 B each) per sample period.
    uart_driver_install(UART_NUM_0, 4096, 0, 0, NULL, 0);

    g_state.temp_c = 24.5f;
    g_state.hum_pct = 55.0f;
    g_state.soil_temp_c = 21.8f;
    g_state.soil_pct = 42;
    g_state.battery_pct = 87;
    g_state.light_lux = 620;
    g_state.pressure_hpa = 1013.2f;
    g_state.co2_ppm = 480;
    g_state.wind_speed_mps = 3.2f;
    g_state.uptime_s = 120;
    g_state.rain = false;
    g_state.flood = false;
    g_state.fire = false;
    snprintf(g_state.state, sizeof(g_state.state), "normal");
}

void sensors_read_all(void) {
    if (!simulator_active) {
        int sum = 0;
        int raw = 0;
        for (int i = 0; i < 16; i++) {
            adc_oneshot_read(adc1_handle, ADC_CHANNEL_3, &raw);
            sum += raw;
        }
        g_state.soil_pct = ((sum / 16) * 100) / 4095;
    }

    // Drain everything received since the last sample period; reading only
    // one chunk let the RX ring buffer overflow and split JSON lines.
    uint8_t rx_buf[256];
    int len;
    while ((len = uart_read_bytes(UART_NUM_0, rx_buf, sizeof(rx_buf), pdMS_TO_TICKS(20))) > 0) {
        process_serial_bytes(rx_buf, (size_t)len);
    }
}

#include "app_shared.h"
#include "esp_adc/adc_oneshot.h"
#include "driver/uart.h"
#include "cJSON.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "SENSORS";
static adc_oneshot_unit_handle_t adc1_handle;

void sensors_init(void) {
    adc_oneshot_unit_init_cfg_t init_cfg = {.unit_id = ADC_UNIT_1};
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&init_cfg, &adc1_handle));

    adc_oneshot_chan_cfg_t chan_cfg = {
        .bitwidth = ADC_BITWIDTH_12,
        .atten = ADC_ATTEN_DB_12,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc1_handle, ADC_CHANNEL_0, &chan_cfg));

    uart_config_t uart_cfg = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
    };
    uart_param_config(UART_NUM_0, &uart_cfg);
    uart_driver_install(UART_NUM_0, 512, 0, 0, NULL, 0);

    g_state.temp_c = 24.5f;
    g_state.hum_pct = 55.0f;
}

void sensors_read_all(void) {
    int sum = 0, raw = 0;
    for (int i = 0; i < 16; i++) {
        adc_oneshot_read(adc1_handle, ADC_CHANNEL_0, &raw);
        sum += raw;
    }
    g_state.soil_pct = ((sum / 16) * 100) / 4095;

    uint8_t rx_buf[128];
    int len = uart_read_bytes(UART_NUM_0, rx_buf, sizeof(rx_buf) - 1, pdMS_TO_TICKS(20));
    if (len > 0) {
        rx_buf[len] = '\0';
        char *json_start = strchr((char *)rx_buf, '{');
        if (json_start) {
            cJSON *root = cJSON_Parse(json_start);
            if (root) {
                cJSON *t = cJSON_GetObjectItem(root, "temp");
                cJSON *h = cJSON_GetObjectItem(root, "hum");
                if (cJSON_IsNumber(t)) g_state.temp_c = (float)t->valuedouble;
                if (cJSON_IsNumber(h)) g_state.hum_pct = (float)h->valuedouble;
                ESP_LOGI(TAG, "PC Virtual Sensor -> Temp: %.1fC, Hum: %.1f%%",
                         g_state.temp_c, g_state.hum_pct);
                cJSON_Delete(root);
            }
        }
    }
}

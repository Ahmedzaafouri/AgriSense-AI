#include "app_shared.h"
#include "cJSON.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_wifi.h"
#include "mqtt_client.h"
#include "sdkconfig.h"
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MQTT_BROKER_URI "mqtt://broker.emqx.io:1883"
#define MQTT_CLIENT_ID "agrisense-esp32"
#define MQTT_KEEP_ALIVE 60
#define MQTT_STATUS_TOPIC "elbahi-sd7x9/device/status"
#define MQTT_COMMAND_TOPIC "elbahi-sd7x9/device/cmd"

static const char *TAG = "AGRISENSE_MQTT";
static esp_mqtt_client_handle_t mqtt_client;
static bool mqtt_started;

static bool add_number(cJSON *root, const char *key, double value) {
    return cJSON_AddNumberToObject(root, key, value) != NULL;
}

/* floats -> 1 decimal, so JSON shows 21.8 instead of 21.799999237060547 */
static bool add_float1(cJSON *root, const char *key, float value) {
    return add_number(root, key, round((double)value * 10.0) / 10.0);
}

static bool add_bool(cJSON *root, const char *key, bool value) {
    return cJSON_AddBoolToObject(root, key, value) != NULL;
}

static void publish_config(void) {
    char payload[160];
    snprintf(payload, sizeof(payload),
             "{\"cmd\":\"config\",\"soil_min\":%d,\"temp_max\":%.1f,\"period\":%d}",
             g_cfg.soil_min_pct, g_cfg.temp_max_c, g_cfg.sample_period_s);
    net_publish_msg(AGRI_REPLY_TOPIC, payload);
}

/* CFG:{"soil_min":30,"temp_max":33.5,"period":5} -> validate, apply, save to NVS */
static void apply_config(const char *json) {
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        net_publish_msg(AGRI_REPLY_TOPIC, "{\"cmd\":\"config\",\"error\":\"invalid_json\"}");
        return;
    }
    const cJSON *soil = cJSON_GetObjectItemCaseSensitive(root, "soil_min");
    const cJSON *temp = cJSON_GetObjectItemCaseSensitive(root, "temp_max");
    const cJSON *period = cJSON_GetObjectItemCaseSensitive(root, "period");
    bool ok = (soil == NULL || (cJSON_IsNumber(soil) && soil->valuedouble >= 0 && soil->valuedouble <= 100)) &&
              (temp == NULL || (cJSON_IsNumber(temp) && temp->valuedouble >= -20 && temp->valuedouble <= 80)) &&
              (period == NULL || (cJSON_IsNumber(period) && period->valuedouble >= 1 && period->valuedouble <= 3600));
    if (ok) {
        if (soil) g_cfg.soil_min_pct = (int)soil->valuedouble;
        if (temp) g_cfg.temp_max_c = (float)temp->valuedouble;
        if (period) g_cfg.sample_period_s = (int)period->valuedouble;
        storage_save_cfg();
        publish_config();
    } else {
        net_publish_msg(AGRI_REPLY_TOPIC, "{\"cmd\":\"config\",\"error\":\"out_of_range\"}");
    }
    cJSON_Delete(root);
}

static void handle_command(const char *cmd) {
    if (strcmp(cmd, "LED_ON") == 0 || strcmp(cmd, "LED_OFF") == 0) {
        g_state.mqtt_led_override = true;
        g_state.mqtt_led_on = strcmp(cmd, "LED_ON") == 0;
        uint8_t level = g_state.mqtt_led_on ? 40 : 0;
        actuators_set_rgb(level, level, level);
    } else if (strcmp(cmd, "PUMP_ON") == 0 || strcmp(cmd, "PUMP_OFF") == 0) {
        g_state.mqtt_pump_override = true;
        g_state.mqtt_pump_on = strcmp(cmd, "PUMP_ON") == 0;
        actuators_set_pump(g_state.mqtt_pump_on);
    } else if (strcmp(cmd, "AUTO") == 0) {
        // give pump and LED back to the automatic rules
        g_state.mqtt_pump_override = false;
        g_state.mqtt_led_override = false;
    } else if (strncmp(cmd, "AI:", 3) == 0) {
        ai_request_image(cmd + 3);  // classify one of the embedded demo images
    } else if (strcmp(cmd, "STORAGE_INFO") == 0) {
        storage_publish_info();
    } else if (strncmp(cmd, "HISTORY:", 8) == 0) {
        int n = atoi(cmd + 8);
        storage_publish_history(n > 50 ? 50 : n);
    } else if (strcmp(cmd, "CFG?") == 0) {
        publish_config();
    } else if (strncmp(cmd, "CFG:", 4) == 0) {
        apply_config(cmd + 4);
    } else if (strcmp(cmd, "TELEMETRY") == 0) {
        net_publish_telemetry();
    } else if (strcmp(cmd, "RESET") == 0) {
        // Remote reboot (e.g. voice command "reset the board"): acknowledge,
        // give the QoS 0 reply time to leave, then restart. history.csv rows
        // are written with a single fwrite, so a reboot here cannot tear one.
        ESP_LOGW(TAG, "RESET command received, rebooting");
        net_publish_msg(AGRI_REPLY_TOPIC, "{\"cmd\":\"reset\",\"ok\":true}");
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
    } else {
        ESP_LOGW(TAG, "Ignoring unknown MQTT command: %s", cmd);
    }
}

/* ---- Image upload, RAM only ------------------------------------------------
 * A JPEG published on AGRI_UPLOAD_TOPIC_PREFIX<name>.jpg arrives in several
 * MQTT_EVENT_DATA chunks (only the first carries the topic). It is assembled
 * in PSRAM and handed to the AI task, which classifies it and frees it.
 * Nothing is written to flash. */
#define UPLOAD_MAX_BYTES (80 * 1024)
#define UPLOAD_NAME_MAX  20

static uint8_t *s_up_buf;
static size_t s_up_total;
static char s_up_name[UPLOAD_NAME_MAX + 1];

static bool upload_name_ok(const char *name) {
    size_t len = strnlen(name, UPLOAD_NAME_MAX + 1);
    if (len < 5 || len > UPLOAD_NAME_MAX || strcmp(name + len - 4, ".jpg") != 0) {
        return false;
    }
    for (size_t i = 0; i < len; i++) {
        char c = name[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '_' || c == '-' || c == '.';
        if (!ok || (c == '.' && name[i + 1] == '.')) {
            return false;
        }
    }
    return true;
}

static void upload_reply(const char *name, size_t bytes, const char *error) {
    char json[160];
    if (error) {
        snprintf(json, sizeof(json), "{\"cmd\":\"upload\",\"image\":\"%.20s\",\"ok\":false,\"error\":\"%s\"}",
                 name, error);
        ESP_LOGW(TAG, "Upload of %.20s rejected: %s", name, error);
    } else {
        snprintf(json, sizeof(json),
                 "{\"cmd\":\"upload\",\"image\":\"%s\",\"bytes\":%u,\"ok\":true,\"stored\":\"ram\"}",
                 name, (unsigned)bytes);
    }
    net_publish_msg(AGRI_REPLY_TOPIC, json);
}

static void upload_abort(void) {
    if (s_up_buf) {
        heap_caps_free(s_up_buf);
        s_up_buf = NULL;
    }
}

static void upload_begin(const char *topic_name, size_t name_len, int total) {
    upload_abort();
    char name[32];
    snprintf(name, sizeof(name), "%.*s", (int)name_len, topic_name);
    if (!upload_name_ok(name)) {
        upload_reply(name, 0, "invalid_filename");
    } else if (total <= 0 || total > UPLOAD_MAX_BYTES) {
        upload_reply(name, 0, "invalid_size");
    } else if ((s_up_buf = heap_caps_malloc((size_t)total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)) == NULL) {
        upload_reply(name, 0, "out_of_memory");
    } else {
        s_up_total = (size_t)total;
        snprintf(s_up_name, sizeof(s_up_name), "%s", name);
    }
}

static void upload_chunk(const esp_mqtt_event_handle_t event) {
    if (!s_up_buf) {
        return;
    }
    size_t off = (size_t)event->current_data_offset, len = (size_t)event->data_len;
    if (off + len > s_up_total) {
        upload_abort();
        upload_reply(s_up_name, 0, "invalid_size");
        return;
    }
    memcpy(s_up_buf + off, event->data, len);
    if (off + len == s_up_total) {
        uint8_t *buf = s_up_buf;  // ownership goes to the AI task
        s_up_buf = NULL;
        upload_reply(s_up_name, s_up_total, NULL);
        if (!ai_request_jpeg(s_up_name, buf, s_up_total)) {
            upload_reply(s_up_name, 0, "ai_busy");
        }
    }
}

static void handle_data(esp_mqtt_event_handle_t event) {
    const size_t prefix_len = strlen(AGRI_UPLOAD_TOPIC_PREFIX);
    if (event->current_data_offset == 0) {
        if (event->topic_len > (int)prefix_len &&
            memcmp(event->topic, AGRI_UPLOAD_TOPIC_PREFIX, prefix_len) == 0) {
            upload_begin(event->topic + prefix_len, (size_t)event->topic_len - prefix_len,
                         event->total_data_len);
            upload_chunk(event);
            return;
        }
        upload_abort();  // a new message that is not an upload ends any partial one
        if (event->topic_len != (int)strlen(MQTT_COMMAND_TOPIC) ||
            memcmp(event->topic, MQTT_COMMAND_TOPIC, (size_t)event->topic_len) != 0) {
            return;
        }
        if (event->data_len != event->total_data_len || event->data_len >= 256) {
            ESP_LOGW(TAG, "Ignoring oversized MQTT command");
            return;
        }
        char cmd[256];
        memcpy(cmd, event->data, (size_t)event->data_len);
        cmd[event->data_len] = 0;
        handle_command(cmd);
        return;
    }
    upload_chunk(event);  // continuation of an upload (oversized commands are ignored)
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base,
                               int32_t event_id, void *event_data) {
    (void)handler_args;
    (void)base;
    esp_mqtt_event_handle_t event = event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "Connected to MQTT broker");
        if (esp_mqtt_client_subscribe(mqtt_client, MQTT_COMMAND_TOPIC, 1) < 0 ||
            esp_mqtt_client_subscribe(mqtt_client, AGRI_UPLOAD_TOPIC_PREFIX "+", 1) < 0) {
            ESP_LOGE(TAG, "Failed to subscribe to the command/upload topics");
        }
        break;
    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "Disconnected from MQTT broker");
        upload_abort();
        break;
    case MQTT_EVENT_DATA:
        handle_data(event);
        break;
    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "MQTT transport error");
        break;
    default:
        break;
    }
}

static void wifi_event_handler(void *handler_args, esp_event_base_t event_base,
                               int32_t event_id, void *event_data) {
    (void)handler_args;
    (void)event_data;

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        ESP_ERROR_CHECK(esp_wifi_connect());
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        // esp_restart() (RESET command) stops Wi-Fi, which also raises this
        // event: reconnecting then fails with ESP_ERR_WIFI_NOT_STARTED and must
        // not abort, or the reboot turns into a crash.
        esp_err_t err = esp_wifi_connect();
        if (err == ESP_OK) {
            ESP_LOGW(TAG, "Wi-Fi disconnected; reconnecting");
        } else if (err != ESP_ERR_WIFI_NOT_STARTED) {
            ESP_LOGE(TAG, "Wi-Fi reconnect failed: %s", esp_err_to_name(err));
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP && !mqtt_started) {
        ESP_ERROR_CHECK(esp_mqtt_client_start(mqtt_client));
        mqtt_started = true;
    }
}

void net_init_all(void) {
    const bool use_menuconfig = g_cfg.wifi_ssid[0] == '\0';
    const char *wifi_ssid = use_menuconfig ? CONFIG_AGRISENSE_WIFI_SSID : g_cfg.wifi_ssid;
    const char *wifi_password =
        use_menuconfig ? CONFIG_AGRISENSE_WIFI_PASSWORD : g_cfg.wifi_pass;
    const size_t ssid_length = use_menuconfig
                                   ? strlen(wifi_ssid)
                                   : strnlen(wifi_ssid, sizeof(g_cfg.wifi_ssid));
    const size_t password_length = use_menuconfig
                                       ? strlen(wifi_password)
                                       : strnlen(wifi_password, sizeof(g_cfg.wifi_pass));

    if (ssid_length == 0) {
        ESP_LOGE(TAG, "Wi-Fi SSID is empty; set it in menuconfig or device configuration");
        return;
    }
    if (ssid_length > sizeof(((wifi_config_t *)0)->sta.ssid) ||
        password_length > sizeof(((wifi_config_t *)0)->sta.password)) {
        ESP_LOGE(TAG, "Wi-Fi credentials exceed the supported length");
        return;
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    if (esp_netif_create_default_wifi_sta() == NULL) {
        ESP_LOGE(TAG, "Failed to create Wi-Fi station interface");
        return;
    }

    wifi_init_config_t wifi_init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wifi_init_cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                               wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                               wifi_event_handler, NULL));

    wifi_config_t wifi_cfg = {0};
    memcpy(wifi_cfg.sta.ssid, wifi_ssid, ssid_length);
    memcpy(wifi_cfg.sta.password, wifi_password, password_length);
    wifi_cfg.sta.threshold.authmode = password_length == 0 ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    wifi_cfg.sta.pmf_cfg.capable = true;
    wifi_cfg.sta.pmf_cfg.required = false;

    ESP_LOGI(TAG, "Connecting to Wi-Fi SSID='%.*s' (pass_len=%u)",
             (int)ssid_length, wifi_ssid, (unsigned)password_length);

    const esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = MQTT_BROKER_URI,
        .credentials.client_id = MQTT_CLIENT_ID,
        .session.protocol_ver = MQTT_PROTOCOL_V_3_1_1,
        .session.keepalive = MQTT_KEEP_ALIVE,
    };
    mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    if (mqtt_client == NULL) {
        ESP_LOGE(TAG, "Failed to create MQTT client");
        return;
    }
    ESP_ERROR_CHECK(esp_mqtt_client_register_event(mqtt_client, ESP_EVENT_ANY_ID,
                                                  mqtt_event_handler, NULL));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
}

void net_publish_msg(const char *topic, const char *payload) {
    if (mqtt_client == NULL || !mqtt_started) {
        return;
    }
    int message_id = esp_mqtt_client_publish(mqtt_client, topic, payload, 0, 0, 0);
    if (message_id < 0) {
        ESP_LOGE(TAG, "Failed to publish to %s", topic);
    }
}

void net_publish_telemetry(void) {
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        ESP_LOGE(TAG, "Failed to allocate telemetry JSON");
        return;
    }

    if (!add_float1(root, "temp", g_state.temp_c) ||
        !add_float1(root, "hum", g_state.hum_pct) ||
        !add_float1(root, "soil_temp", g_state.soil_temp_c) ||
        !add_number(root, "soil_hum", g_state.soil_pct) ||
        !add_number(root, "battery", g_state.battery_pct) ||
        !add_number(root, "light", g_state.light_lux) ||
        !add_float1(root, "pressure", g_state.pressure_hpa) ||
        !add_number(root, "co2", g_state.co2_ppm) ||
        !add_float1(root, "wind_speed", g_state.wind_speed_mps) ||
        !add_number(root, "uptime", g_state.uptime_s) ||
        !add_bool(root, "rain", g_state.rain) ||
        !add_bool(root, "flood", g_state.flood) ||
        !add_bool(root, "fire", g_state.fire) ||
        !add_bool(root, "pump", g_state.pump_on) ||
        cJSON_AddStringToObject(root, "ai_class", g_state.ai_class) == NULL ||
        !add_number(root, "ai_score", round((double)g_state.ai_score * 1000.0) / 1000.0) ||
        cJSON_AddStringToObject(root, "ai_cmd", g_state.last_ai_cmd) == NULL ||
        cJSON_AddStringToObject(root, "state", g_state.state) == NULL) {
        cJSON_Delete(root);
        ESP_LOGE(TAG, "Failed to build telemetry JSON");
        return;
    }

    char *payload = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (payload == NULL) {
        ESP_LOGE(TAG, "Failed to serialize telemetry JSON");
        return;
    }

    net_publish_msg(MQTT_STATUS_TOPIC, payload);
    cJSON_free(payload);
}
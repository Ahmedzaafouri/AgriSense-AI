#include "app_shared.h"
#include "cJSON.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "mqtt_client.h"
#include "sdkconfig.h"
#include <stdio.h>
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

static bool add_bool(cJSON *root, const char *key, bool value) {
    return cJSON_AddBoolToObject(root, key, value) != NULL;
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base,
                               int32_t event_id, void *event_data) {
    (void)handler_args;
    (void)base;
    esp_mqtt_event_handle_t event = event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
    case MQTT_EVENT_CONNECTED: {
        ESP_LOGI(TAG, "Connected to MQTT broker");
        int message_id = esp_mqtt_client_subscribe(mqtt_client, MQTT_COMMAND_TOPIC, 1);
        if (message_id < 0) {
            ESP_LOGE(TAG, "Failed to subscribe to %s", MQTT_COMMAND_TOPIC);
        }
        break;
    }
    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "Disconnected from MQTT broker");
        break;
    case MQTT_EVENT_DATA:
        if (event->topic_len == (int)strlen(MQTT_COMMAND_TOPIC) &&
            memcmp(event->topic, MQTT_COMMAND_TOPIC, (size_t)event->topic_len) == 0) {
            if (event->data_len == (int)strlen("LED_ON") &&
                memcmp(event->data, "LED_ON", (size_t)event->data_len) == 0) {
                g_state.mqtt_led_override = true;
                g_state.mqtt_led_on = true;
                actuators_set_rgb(40, 40, 40);
            } else if (event->data_len == (int)strlen("LED_OFF") &&
                       memcmp(event->data, "LED_OFF", (size_t)event->data_len) == 0) {
                g_state.mqtt_led_override = true;
                g_state.mqtt_led_on = false;
                actuators_set_rgb(0, 0, 0);
            } else if (event->data_len == (int)strlen("PUMP_ON") &&
                       memcmp(event->data, "PUMP_ON", (size_t)event->data_len) == 0) {
                g_state.mqtt_pump_override = true;
                g_state.mqtt_pump_on = true;
                actuators_set_pump(true);
            } else if (event->data_len == (int)strlen("PUMP_OFF") &&
                       memcmp(event->data, "PUMP_OFF", (size_t)event->data_len) == 0) {
                g_state.mqtt_pump_override = true;
                g_state.mqtt_pump_on = false;
                actuators_set_pump(false);
            } else if (event->data_len > 3 && event->data_len < 64 &&
                       memcmp(event->data, "AI:", 3) == 0) {
                // "AI:<file>.jpg" -> classify /storage/images/<file> (or demo image)
                char filename[64];
                memcpy(filename, event->data + 3, (size_t)event->data_len - 3);
                filename[event->data_len - 3] = '\0';
                ai_request_image(filename);
            } else {
                ESP_LOGW(TAG, "Ignoring unknown MQTT command");
            }
        }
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
        ESP_LOGW(TAG, "Wi-Fi disconnected; reconnecting");
        ESP_ERROR_CHECK(esp_wifi_connect());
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

    if (!add_number(root, "temp", g_state.temp_c) ||
        !add_number(root, "hum", g_state.hum_pct) ||
        !add_number(root, "soil_temp", g_state.soil_temp_c) ||
        !add_number(root, "soil_hum", g_state.soil_pct) ||
        !add_number(root, "battery", g_state.battery_pct) ||
        !add_number(root, "light", g_state.light_lux) ||
        !add_number(root, "pressure", g_state.pressure_hpa) ||
        !add_number(root, "co2", g_state.co2_ppm) ||
        !add_number(root, "wind_speed", g_state.wind_speed_mps) ||
        !add_number(root, "uptime", g_state.uptime_s) ||
        !add_bool(root, "rain", g_state.rain) ||
        !add_bool(root, "flood", g_state.flood) ||
        !add_bool(root, "fire", g_state.fire) ||
        !add_bool(root, "pump", g_state.pump_on) ||
        cJSON_AddStringToObject(root, "ai_class", g_state.ai_class) == NULL ||
        !add_number(root, "ai_score", g_state.ai_score) ||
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
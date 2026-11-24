#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char wifi_ssid[32];
    char wifi_pass[64];
    char mqtt_uri[64];
    int soil_min_pct;
    float temp_max_c;
    int sample_period_s;
} device_config_t;

typedef struct {
    int soil_pct;
    float temp_c;
    float hum_pct;
    float soil_temp_c;
    int battery_pct;
    int light_lux;
    float pressure_hpa;
    int co2_ppm;
    float wind_speed_mps;
    uint32_t uptime_s;
    bool rain;
    bool flood;
    bool fire;
    char state[8];
    bool mqtt_led_override;
    bool mqtt_led_on;
    bool mqtt_pump_override;
    bool mqtt_pump_on;
    bool pump_on;
    char last_ai_cmd[32];
    char ai_class[8];      // last AI result: fire/flood/normal/rain ("" = none yet)
    float ai_score;        // confidence of ai_class, 0..1
} device_state_t;

#define AGRI_AI_RESULT_TOPIC "elbahi-sd7x9/ai/result"
#define AGRI_REPLY_TOPIC "elbahi-sd7x9/device/reply"           // storage/config replies
#define AGRI_HISTORY_TOPIC "elbahi-sd7x9/history/data"         // one CSV row per message
#define AGRI_UPLOAD_TOPIC_PREFIX "elbahi-sd7x9/device/upload/" // + <name>.jpg, JPEG bytes

extern device_config_t g_cfg;
extern device_state_t g_state;

// Member 2 (Flash & NVS Storage)
void storage_init_and_load_cfg(void);
void storage_save_cfg(void);
void storage_append_history(void);
void storage_publish_history(int max_lines);
void storage_publish_info(void);              // SPIFFS usage, rows, images -> reply topic
void storage_list_images(void);               // /storage/images/* -> reply topic
void storage_delete_image(const char *name);
bool storage_image_begin(const char *name, int total_len);  // upload to /storage/images
bool storage_image_write(const char *data, size_t len);
void storage_image_end(bool ok);

// Member 1 (Sensors & Actuators)
void sensors_init(void);
void sensors_read_all(void);
void actuators_init(void);
void actuators_set_pump(bool on);
void actuators_set_rgb(uint8_t r, uint8_t g, uint8_t b);

// Member 3 (Wi-Fi, MQTT, HTTP & Alexa)
void net_init_all(void);
void net_publish_telemetry(void);
void net_publish_msg(const char *topic, const char *payload);

// Member 4 (Edge-AI farm classifier, ESP-DL)
void ai_init(void);                                  // load model, start AI task
bool ai_request_image(const char *filename);         // queue a JPEG (any task)
void execute_ai_image_command(const char *filename); // run now (AI task only)
#ifdef __cplusplus
}
#endif
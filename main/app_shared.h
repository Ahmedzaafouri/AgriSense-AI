#pragma once
#include <stdint.h>
#include <stdbool.h>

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
} device_state_t;

extern device_config_t g_cfg;
extern device_state_t g_state;

// Member 2 (Flash & NVS Storage)
void storage_init_and_load_cfg(void);
void storage_save_cfg(void);
void storage_append_history(void);
void storage_publish_history(int max_lines);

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

// Member 4 (Edge-AI YOLO11n)
#ifdef __cplusplus
extern "C" {
#endif
void execute_ai_image_command(const char *filename);
#ifdef __cplusplus
}
#endif
/*
 * ai_farm_cls.cpp  --  Member 4 (Edge-AI)
 *
 * Runs the trained farm-state classifier (YOLOv8n-cls, int8 ESP-DL model
 * smart_farm_yolo_esp32s3/farm_cls.espdl, classes fire/flood/normal/rain)
 * on a JPEG and acts on the result.
 *
 * Image source: /storage/images/<name> on SPIFFS, otherwise one of the demo
 * images embedded in flash (fire.jpg, flood.jpg, normal.jpg, rain.jpg).
 *
 * Requests: ai_request_image() from any task (MQTT "AI:<name>" command or
 * serial {"ai":"<name>"}); inference runs in its own task.
 *
 * Result -> action:
 *   fire   -> START_IRRIGATION  (pump on)
 *   flood  -> EMERGENCY_STOP    (pump off)
 *   rain   -> STOP_IRRIGATION   (pump off)
 *   normal -> NONE              (back to the sensor rules)
 * and g_state.state / alert flags, published on AGRI_AI_RESULT_TOPIC.
 */
#include "app_shared.h"

#include "dl_cls_base.hpp"
#include "dl_cls_postprocessor.hpp"
#include "dl_image_jpeg.hpp"
#include "dl_model_base.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include <new>
#include <stdio.h>
#include <string.h>

static const char *TAG = "AI_FARM";

static constexpr size_t MAX_FILENAME_LEN = 48;
static constexpr size_t MAX_JPEG_SIZE = 80 * 1024;
static constexpr int AI_TASK_STACK = 16 * 1024;
static constexpr int AI_QUEUE_LEN = 4;

// Same order as training (alphabetical folder names)
static const char *farm_cat_names[] = {"fire", "flood", "normal", "rain"};

extern const uint8_t model_espdl[] asm("_binary_farm_cls_espdl_start");

extern const uint8_t fire_jpg_start[] asm("_binary_fire_jpg_start");
extern const uint8_t fire_jpg_end[] asm("_binary_fire_jpg_end");
extern const uint8_t flood_jpg_start[] asm("_binary_flood_jpg_start");
extern const uint8_t flood_jpg_end[] asm("_binary_flood_jpg_end");
extern const uint8_t normal_jpg_start[] asm("_binary_normal_jpg_start");
extern const uint8_t normal_jpg_end[] asm("_binary_normal_jpg_end");
extern const uint8_t rain_jpg_start[] asm("_binary_rain_jpg_start");
extern const uint8_t rain_jpg_end[] asm("_binary_rain_jpg_end");

struct embedded_image_t {
    const char *name;
    const uint8_t *start;
    const uint8_t *end;
};

static const embedded_image_t embedded_images[] = {
    {"fire.jpg", fire_jpg_start, fire_jpg_end},
    {"flood.jpg", flood_jpg_start, flood_jpg_end},
    {"normal.jpg", normal_jpg_start, normal_jpg_end},
    {"rain.jpg", rain_jpg_start, rain_jpg_end},
};

struct ai_request_t {
    char filename[MAX_FILENAME_LEN];
};

class FarmPostprocessor : public dl::cls::ClsPostprocessor {
public:
    explicit FarmPostprocessor(dl::Model *model)
        // top-1, no threshold, softmax is already inside the exported model
        : ClsPostprocessor(model, 1, -1.0f, false, "")
    {
        m_cat_names = farm_cat_names;
    }
};

class FarmCls : public dl::cls::ClsImpl {
public:
    FarmCls()
    {
        m_model = new dl::Model((const char *)model_espdl, fbs::MODEL_LOCATION_IN_FLASH_RODATA);
        m_model->minimize();
        // Training preprocessing: RGB, pixel / 255
        m_image_preprocessor = new dl::image::ImagePreprocessor(m_model, {0, 0, 0}, {255, 255, 255});
        m_postprocessor = new FarmPostprocessor(m_model);
    }
};

static FarmCls *s_cls;
static QueueHandle_t s_queue;
static esp_pm_lock_handle_t s_pm_lock;

static void publish_error(const char *filename, const char *reason)
{
    char payload[128];
    snprintf(payload, sizeof(payload), "{\"image\":\"%s\",\"error\":\"%s\"}",
             filename ? filename : "", reason);
    ESP_LOGE(TAG, "%s: %s", filename ? filename : "?", reason);
    net_publish_msg(AGRI_AI_RESULT_TOPIC, payload);
}

static bool is_safe_jpeg_filename(const char *filename)
{
    if (filename == nullptr) {
        return false;
    }
    const size_t len = strnlen(filename, MAX_FILENAME_LEN);
    if (len < 5 || len >= MAX_FILENAME_LEN || strcmp(filename + len - 4, ".jpg") != 0) {
        return false;
    }
    for (size_t i = 0; i < len; ++i) {
        const char c = filename[i];
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                             (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        if (!allowed || (c == '.' && filename[i + 1] == '.')) {
            return false;
        }
    }
    return true;
}

/* Loads /storage/images/<filename> into PSRAM. Returns nullptr if absent. */
static uint8_t *load_spiffs_jpeg(const char *filename, size_t *out_len, const char **err)
{
    char path[80];
    snprintf(path, sizeof(path), "/storage/images/%s", filename);
    FILE *f = fopen(path, "rb");
    if (f == nullptr) {
        return nullptr;
    }
    uint8_t *buf = nullptr;
    long size = -1;
    if (fseek(f, 0, SEEK_END) == 0) {
        size = ftell(f);
    }
    if (size <= 0 || (size_t)size > MAX_JPEG_SIZE || fseek(f, 0, SEEK_SET) != 0) {
        *err = "invalid_image_size";
    } else if ((buf = (uint8_t *)heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)) == nullptr) {
        *err = "memory_allocation_failed";
    } else if (fread(buf, 1, size, f) != (size_t)size) {
        heap_caps_free(buf);
        buf = nullptr;
        *err = "file_read_error";
    } else {
        *out_len = (size_t)size;
    }
    fclose(f);
    return buf;
}

static const char *action_for(const char *label)
{
    if (strcmp(label, "fire") == 0) return "START_IRRIGATION";
    if (strcmp(label, "flood") == 0) return "EMERGENCY_STOP";
    if (strcmp(label, "rain") == 0) return "STOP_IRRIGATION";
    return "NONE";
}

extern "C" void execute_ai_image_command(const char *filename)
{
    if (s_cls == nullptr) {
        publish_error(filename, "model_not_loaded");
        return;
    }
    if (!is_safe_jpeg_filename(filename)) {
        publish_error(filename, "invalid_filename");
        return;
    }

    const char *err = nullptr;
    size_t jpg_len = 0;
    uint8_t *spiffs_buf = load_spiffs_jpeg(filename, &jpg_len, &err);
    const uint8_t *jpg = spiffs_buf;
    const char *source = "spiffs";
    if (err != nullptr) {
        publish_error(filename, err);
        return;
    }
    if (jpg == nullptr) {
        for (const auto &img : embedded_images) {
            if (strcmp(img.name, filename) == 0) {
                jpg = img.start;
                jpg_len = (size_t)(img.end - img.start);
                source = "embedded";
                break;
            }
        }
    }
    if (jpg == nullptr) {
        publish_error(filename, "file_not_found");
        return;
    }

    dl::image::jpeg_img_t jpeg = {.data = (void *)jpg, .data_len = jpg_len};
    dl::image::img_t rgb = dl::image::sw_decode_jpeg(jpeg, dl::image::DL_IMAGE_PIX_TYPE_RGB888);
    if (spiffs_buf) {
        heap_caps_free(spiffs_buf);
    }
    if (rgb.data == nullptr) {
        publish_error(filename, "jpeg_decode_failed");
        return;
    }

    if (s_pm_lock) esp_pm_lock_acquire(s_pm_lock);  // full 240 MHz for inference
    const int64_t t0 = esp_timer_get_time();
    auto &res = s_cls->run(rgb);
    const int64_t ms = (esp_timer_get_time() - t0) / 1000;
    if (s_pm_lock) esp_pm_lock_release(s_pm_lock);
    heap_caps_free(rgb.data);

    if (res.empty()) {
        publish_error(filename, "no_result");
        return;
    }
    const char *label = res[0].cat_name;
    const float score = res[0].score;
    const char *action = action_for(label);

    // Update the shared device state; main loop applies pump/LED rules.
    snprintf(g_state.ai_class, sizeof(g_state.ai_class), "%s", label);
    g_state.ai_score = score;
    snprintf(g_state.last_ai_cmd, sizeof(g_state.last_ai_cmd), "%s", action);
    snprintf(g_state.state, sizeof(g_state.state), "%s", label);
    g_state.fire = strcmp(label, "fire") == 0;
    g_state.flood = strcmp(label, "flood") == 0;
    g_state.rain = strcmp(label, "rain") == 0;
    if (!g_state.mqtt_pump_override) {
        actuators_set_pump(strcmp(action, "START_IRRIGATION") == 0);
    }

    if (g_state.fire || g_state.flood) {
        ESP_LOGW(TAG, "!!! ALERT: %s detected in %s !!!", label, filename);
    }
    ESP_LOGI(TAG, "image: %s (%s) -> %s (%.0f%%) in %lld ms -> %s",
             filename, source, label, score * 100, (long long)ms, action);

    char payload[192];
    snprintf(payload, sizeof(payload),
             "{\"image\":\"%s\",\"source\":\"%s\",\"class\":\"%s\",\"score\":%.3f,"
             "\"ms\":%lld,\"executed_order\":\"%s\"}",
             filename, source, label, score, (long long)ms, action);
    net_publish_msg(AGRI_AI_RESULT_TOPIC, payload);
    net_publish_telemetry();  // dashboards see the new state immediately
}

static void ai_task(void *arg)
{
    (void)arg;
    const int64_t t0 = esp_timer_get_time();
    s_cls = new (std::nothrow) FarmCls();
    if (s_cls == nullptr) {
        ESP_LOGE(TAG, "Could not allocate the classifier");
    } else {
        ESP_LOGI(TAG, "Farm classifier ready in %lld ms (PSRAM free %u B)",
                 (long long)((esp_timer_get_time() - t0) / 1000),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    }

    ai_request_t req;
    while (true) {
        if (xQueueReceive(s_queue, &req, portMAX_DELAY) == pdTRUE) {
            execute_ai_image_command(req.filename);
        }
    }
}

extern "C" void ai_init(void)
{
    if (s_queue != nullptr) {
        return;
    }
    s_queue = xQueueCreate(AI_QUEUE_LEN, sizeof(ai_request_t));
    if (esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "ai", &s_pm_lock) != ESP_OK) {
        s_pm_lock = nullptr;
    }
    if (s_queue == nullptr ||
        xTaskCreatePinnedToCore(ai_task, "ai_task", AI_TASK_STACK, nullptr, 4, nullptr, 1) != pdPASS) {
        ESP_LOGE(TAG, "Could not start the AI task");
    }
}

extern "C" bool ai_request_image(const char *filename)
{
    if (s_queue == nullptr || filename == nullptr) {
        return false;
    }
    ai_request_t req = {};
    snprintf(req.filename, sizeof(req.filename), "%s", filename);
    if (xQueueSend(s_queue, &req, 0) != pdTRUE) {
        ESP_LOGW(TAG, "AI queue full, dropped %s", req.filename);
        return false;
    }
    ESP_LOGI(TAG, "Queued AI request: %s", req.filename);
    return true;
}

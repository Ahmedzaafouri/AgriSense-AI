/*
 * ai_farm_cls.cpp  --  Member 4 (Edge-AI)
 *
 * Runs the trained farm-state classifier (YOLOv8n-cls, int8 ESP-DL model
 * ml/models/farm_cls.espdl, classes fire/flood/normal/rain)
 * on a JPEG and acts on the result.
 *
 * Image source: one of the demo images embedded in flash
 * (fire.jpg, flood.jpg, normal.jpg, rain.jpg), or a JPEG uploaded over MQTT
 * that is held in PSRAM only (ai_request_jpeg) and freed after inference.
 * Nothing is read from or written to SPIFFS.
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
    uint8_t *data;  // uploaded JPEG in PSRAM (owned by the request), or nullptr
    size_t len;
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

/* Area (box-filter) downscale of an RGB888 image to MODEL_INPUT x MODEL_INPUT.
 *
 * ESP-DL's ImagePreprocessor only resizes with nearest neighbour, which drops
 * the thin 1-2 px rain streaks the model was trained to see (training resizes
 * smoothly): rain accuracy fell to ~64 % even with the float model. Averaging
 * every source pixel into the output first matches training (200/200 on the
 * dataset) and leaves ESP-DL's own resize as an identity copy.
 * Returns a PSRAM image the caller frees, or data == nullptr on OOM. */
static constexpr int MODEL_INPUT = 96;

static dl::image::img_t area_resize_rgb888(const dl::image::img_t &src)
{
    dl::image::img_t dst = {};
    const int sw = src.width, sh = src.height, D = MODEL_INPUT;
    uint8_t *out = (uint8_t *)heap_caps_malloc(D * D * 3, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (out == nullptr) {
        return dst;
    }
    const uint8_t *in = (const uint8_t *)src.data;
    for (int dy = 0; dy < D; ++dy) {
        const int y0 = dy * sh / D;
        int y1 = ((dy + 1) * sh + D - 1) / D;
        if (y1 <= y0) y1 = y0 + 1;
        for (int dx = 0; dx < D; ++dx) {
            const int x0 = dx * sw / D;
            int x1 = ((dx + 1) * sw + D - 1) / D;
            if (x1 <= x0) x1 = x0 + 1;
            uint32_t r = 0, g = 0, b = 0;
            for (int y = y0; y < y1; ++y) {
                const uint8_t *p = in + ((size_t)y * sw + x0) * 3;
                for (int x = x0; x < x1; ++x, p += 3) {
                    r += p[0];
                    g += p[1];
                    b += p[2];
                }
            }
            const uint32_t n = (uint32_t)((y1 - y0) * (x1 - x0));
            uint8_t *q = out + ((size_t)dy * D + dx) * 3;
            q[0] = (uint8_t)((r + n / 2) / n);
            q[1] = (uint8_t)((g + n / 2) / n);
            q[2] = (uint8_t)((b + n / 2) / n);
        }
    }
    dst.data = out;
    dst.width = D;
    dst.height = D;
    dst.pix_type = dl::image::DL_IMAGE_PIX_TYPE_RGB888;
    return dst;
}

static const char *action_for(const char *label)
{
    if (strcmp(label, "fire") == 0) return "START_IRRIGATION";
    if (strcmp(label, "flood") == 0) return "EMERGENCY_STOP";
    if (strcmp(label, "rain") == 0) return "STOP_IRRIGATION";
    return "NONE";
}

static void classify_jpeg(const char *filename, const uint8_t *jpg, size_t jpg_len, const char *source);

extern "C" void execute_ai_image_command(const char *filename)
{
    if (!is_safe_jpeg_filename(filename)) {
        publish_error(filename, "invalid_filename");
        return;
    }
    for (const auto &img : embedded_images) {
        if (strcmp(img.name, filename) == 0) {
            classify_jpeg(filename, img.start, (size_t)(img.end - img.start), "embedded");
            return;
        }
    }
    publish_error(filename, "file_not_found");
}

/* Decode, resize, classify, act and publish. `source`: "embedded" or "ram". */
static void classify_jpeg(const char *filename, const uint8_t *jpg, size_t jpg_len, const char *source)
{
    if (s_cls == nullptr) {
        publish_error(filename, "model_not_loaded");
        return;
    }
    dl::image::jpeg_img_t jpeg = {.data = (void *)jpg, .data_len = jpg_len};
    dl::image::img_t rgb = dl::image::sw_decode_jpeg(jpeg, dl::image::DL_IMAGE_PIX_TYPE_RGB888);
    if (rgb.data == nullptr) {
        publish_error(filename, "jpeg_decode_failed");
        return;
    }

    if (s_pm_lock) esp_pm_lock_acquire(s_pm_lock);  // full 240 MHz for inference
    const int64_t t0 = esp_timer_get_time();
    dl::image::img_t small = area_resize_rgb888(rgb);
    heap_caps_free(rgb.data);
    if (small.data == nullptr) {
        if (s_pm_lock) esp_pm_lock_release(s_pm_lock);
        publish_error(filename, "memory_allocation_failed");
        return;
    }
    auto &res = s_cls->run(small);
    const int64_t ms = (esp_timer_get_time() - t0) / 1000;
    if (s_pm_lock) esp_pm_lock_release(s_pm_lock);
    heap_caps_free(small.data);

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
            if (req.data != nullptr) {
                classify_jpeg(req.filename, req.data, req.len, "ram");
                heap_caps_free(req.data);  // the upload never outlives its inference
            } else {
                execute_ai_image_command(req.filename);
            }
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

extern "C" bool ai_request_jpeg(const char *filename, uint8_t *data, size_t len)
{
    if (s_queue == nullptr || filename == nullptr || data == nullptr) {
        heap_caps_free(data);
        return false;
    }
    ai_request_t req = {};
    snprintf(req.filename, sizeof(req.filename), "%s", filename);
    req.data = data;
    req.len = len;
    if (xQueueSend(s_queue, &req, 0) != pdTRUE) {
        ESP_LOGW(TAG, "AI queue full, dropped uploaded %s", req.filename);
        heap_caps_free(data);
        return false;
    }
    ESP_LOGI(TAG, "Queued AI request: %s (%u B in RAM)", req.filename, (unsigned)len);
    return true;
}

// Farm condition classifier: YOLOv8n-cls running on ESP32-S3 with ESP-DL
// Classes: fire, flood, normal, rain
#include "dl_cls_base.hpp"
#include "dl_cls_postprocessor.hpp"
#include "dl_image_jpeg.hpp"
#include "dl_model_base.hpp"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstring>

static const char *TAG = "farm";
#define ALARM_GPIO GPIO_NUM_2   // LED / buzzer: ON for fire or flood

// Same order as training (alphabetical folder names)
static const char *farm_cat_names[] = {"fire", "flood", "normal", "rain"};

// ---- the YOLO model embedded in flash ----
extern const uint8_t model_espdl[] asm("_binary_farm_cls_espdl_start");

// ---- test images embedded in flash ----
extern const uint8_t fire_start[] asm("_binary_fire_jpg_start");
extern const uint8_t fire_end[] asm("_binary_fire_jpg_end");
extern const uint8_t flood_start[] asm("_binary_flood_jpg_start");
extern const uint8_t flood_end[] asm("_binary_flood_jpg_end");
extern const uint8_t normal_start[] asm("_binary_normal_jpg_start");
extern const uint8_t normal_end[] asm("_binary_normal_jpg_end");
extern const uint8_t rain_start[] asm("_binary_rain_jpg_start");
extern const uint8_t rain_end[] asm("_binary_rain_jpg_end");

// Postprocessor with our 4 class names
class FarmPostprocessor : public dl::cls::ClsPostprocessor {
public:
    FarmPostprocessor(dl::Model *model)
        // topk=1, no threshold, softmax already inside the YOLO model
        : ClsPostprocessor(model, 1, -1.0f, false, "")
    {
        m_cat_names = farm_cat_names;
    }
};

// Classifier = model + preprocessing + postprocessing
class FarmCls : public dl::cls::ClsImpl {
public:
    FarmCls()
    {
        m_model = new dl::Model((const char *)model_espdl, fbs::MODEL_LOCATION_IN_FLASH_RODATA);
        m_model->minimize();
        // YOLO input: RGB, pixel / 255  -> mean 0, std 255
        m_image_preprocessor = new dl::image::ImagePreprocessor(m_model, {0, 0, 0}, {255, 255, 255});
        m_postprocessor = new FarmPostprocessor(m_model);
    }
};

static void classify(FarmCls *cls, const char *name, const uint8_t *start, const uint8_t *end)
{
    dl::image::jpeg_img_t jpeg = {.data = (void *)start, .data_len = (size_t)(end - start)};
    dl::image::img_t img = dl::image::sw_decode_jpeg(jpeg, dl::image::DL_IMAGE_PIX_TYPE_RGB888);

    int64_t t0 = esp_timer_get_time();
    auto &res = cls->run(img);
    int64_t ms = (esp_timer_get_time() - t0) / 1000;

    const char *label = res[0].cat_name;
    ESP_LOGI(TAG, "image: %-8s -> prediction: %-7s (%.0f%%)  %lld ms",
             name, label, res[0].score * 100, ms);

    bool danger = (strcmp(label, "fire") == 0 || strcmp(label, "flood") == 0);
    gpio_set_level(ALARM_GPIO, danger ? 1 : 0);
    if (danger) ESP_LOGW(TAG, "!!! ALERT: %s detected !!!", label);

    heap_caps_free(img.data);
}

extern "C" void app_main(void)
{
    gpio_reset_pin(ALARM_GPIO);
    gpio_set_direction(ALARM_GPIO, GPIO_MODE_OUTPUT);

    FarmCls *cls = new FarmCls();
    ESP_LOGI(TAG, "YOLO farm classifier ready");

    while (true) {
        classify(cls, "fire",   fire_start,   fire_end);   vTaskDelay(pdMS_TO_TICKS(3000));
        classify(cls, "flood",  flood_start,  flood_end);  vTaskDelay(pdMS_TO_TICKS(3000));
        classify(cls, "normal", normal_start, normal_end); vTaskDelay(pdMS_TO_TICKS(3000));
        classify(cls, "rain",   rain_start,   rain_end);   vTaskDelay(pdMS_TO_TICKS(3000));
    }
}

#include "app_shared.h"
#include "coco_detect.hpp"
#include "dl_image_jpeg.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

#include <new>
#include <stdio.h>
#include <string.h>

static const char *TAG = "YOLO11_CMD";

static constexpr size_t MAX_FILENAME_LEN = 64;
static constexpr size_t MAX_JPEG_SIZE = 80 * 1024;

static void publish_error(const char *reason)
{
    char payload[96];
    snprintf(payload, sizeof(payload), "{\"error\":\"%s\"}", reason);
    net_publish_msg("agrisense/ai/result", payload);
}

static bool is_safe_jpeg_filename(const char *filename)
{
    if (filename == nullptr) {
        return false;
    }

    size_t len = 0;
    while (len < MAX_FILENAME_LEN && filename[len] != '\0') {
        ++len;
    }

    if (len < 5 || len >= MAX_FILENAME_LEN ||
        strcmp(filename + len - 4, ".jpg") != 0) {
        return false;
    }

    for (size_t i = 0; i < len; ++i) {
        const char c = filename[i];
        const bool allowed =
            (c >= 'a' && c <= 'z') ||
            (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') ||
            c == '_' || c == '-' || c == '.';

        if (!allowed || (c == '.' && i + 1 < len && filename[i + 1] == '.')) {
            return false;
        }
    }

    return true;
}

extern "C" void execute_ai_image_command(const char *filename)
{
    if (!is_safe_jpeg_filename(filename)) {
        ESP_LOGE(TAG, "Rejected invalid image filename");
        publish_error("invalid_filename");
        return;
    }

    char full_path[96];
    const int path_len = snprintf(
        full_path, sizeof(full_path), "/storage/images/%s", filename);

    if (path_len < 0 || static_cast<size_t>(path_len) >= sizeof(full_path)) {
        ESP_LOGE(TAG, "Image path is too long");
        publish_error("invalid_filename");
        return;
    }

    FILE *file = fopen(full_path, "rb");
    if (file == nullptr) {
        ESP_LOGE(TAG, "Image not found: %s", full_path);
        publish_error("file_not_found");
        return;
    }

    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        ESP_LOGE(TAG, "Could not seek image: %s", filename);
        publish_error("file_read_error");
        return;
    }

    const long file_size = ftell(file);
    if (file_size <= 0 ||
        static_cast<size_t>(file_size) > MAX_JPEG_SIZE ||
        fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        ESP_LOGE(TAG, "Image has invalid size: %s", filename);
        publish_error("invalid_image_size");
        return;
    }

    const size_t jpg_size = static_cast<size_t>(file_size);
    uint8_t *jpg_buf = static_cast<uint8_t *>(
        heap_caps_malloc(jpg_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));

    if (jpg_buf == nullptr) {
        fclose(file);
        ESP_LOGE(TAG, "Could not allocate PSRAM for image");
        publish_error("memory_allocation_failed");
        return;
    }

    const size_t bytes_read = fread(jpg_buf, 1, jpg_size, file);
    const bool read_failed = ferror(file) != 0;
    fclose(file);

    if (read_failed || bytes_read != jpg_size) {
        heap_caps_free(jpg_buf);
        ESP_LOGE(TAG, "Could not read complete image: %s", filename);
        publish_error("file_read_error");
        return;
    }

    dl::image::jpeg_img_t jpeg_img{};
    jpeg_img.data = jpg_buf;
    jpeg_img.data_len = jpg_size;

    dl::image::img_t rgb_img =
        dl::image::sw_decode_jpeg(jpeg_img, dl::image::DL_IMAGE_PIX_TYPE_RGB888);
    heap_caps_free(jpg_buf);

    if (rgb_img.data == nullptr) {
        ESP_LOGE(TAG, "JPEG decode failed: %s", filename);
        publish_error("jpeg_decode_failed");
        return;
    }

    ESP_LOGI(TAG, "Running YOLO11n on %s (%dx%d)",
             filename, rgb_img.width, rgb_img.height);

    COCODetect *detector = new (std::nothrow) COCODetect();
    if (detector == nullptr) {
        heap_caps_free(rgb_img.data);
        ESP_LOGE(TAG, "Could not allocate YOLO detector");
        publish_error("detector_allocation_failed");
        return;
    }

    const size_t psram_total = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    const size_t psram_free_before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    const int64_t inference_start_us = esp_timer_get_time();
    auto &results = detector->run(rgb_img);
    const int64_t inference_duration_us = esp_timer_get_time() - inference_start_us;
    const size_t psram_free_after = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    const size_t psram_used_before = psram_total - psram_free_before;
    const size_t psram_used_after = psram_total - psram_free_after;
    ESP_LOGI(TAG,
             "Inference took %lld us; PSRAM used %llu -> %llu of %llu bytes",
             static_cast<long long>(inference_duration_us),
             static_cast<unsigned long long>(psram_used_before),
             static_cast<unsigned long long>(psram_used_after),
             static_cast<unsigned long long>(psram_total));
    bool start_irrigation = false;
    bool emergency_stop = false;

    for (const auto &result : results) {
        ESP_LOGI(TAG, "Detected class=%d confidence=%.2f",
                 result.category, result.score);

        if (result.score < 0.45f) {
            continue;
        }

        // COCO 76=scissors, 11=stop sign; 39=bottle, 41=cup.
        if (result.category == 76 || result.category == 11) {
            emergency_stop = true;
        } else if (result.category == 39 || result.category == 41) {
            start_irrigation = true;
        }
    }

    if (emergency_stop) {
        strcpy(g_state.last_ai_cmd, "EMERGENCY_STOP");
        actuators_set_pump(false);
        actuators_set_rgb(255, 0, 0);
    } else if (start_irrigation) {
        strcpy(g_state.last_ai_cmd, "START_IRRIGATION");
        actuators_set_pump(true);
        actuators_set_rgb(0, 0, 255);
    } else {
        strcpy(g_state.last_ai_cmd, "NO_MATCHING_ORDER");
    }

    delete detector;
    heap_caps_free(rgb_img.data);

    char response[128];
    const int response_len = snprintf(
        response, sizeof(response),
        "{\"image\":\"%s\",\"executed_order\":\"%s\"}",
        filename, g_state.last_ai_cmd);

    if (response_len < 0 ||
        static_cast<size_t>(response_len) >= sizeof(response)) {
        ESP_LOGE(TAG, "AI result message is too long");
        publish_error("response_too_long");
        return;
    }

    net_publish_msg("agrisense/ai/result", response);
}
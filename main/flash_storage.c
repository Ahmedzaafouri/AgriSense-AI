/*
 * flash_storage.c  --  Member 2 (Flash & NVS storage)
 *
 * NVS  : Wi-Fi SSID/password, MQTT URI, thresholds, sample period.
 * SPIFFS (/storage) : history.csv (one row per sample).
 *
 * Decisions implemented (see member2_known_issues_and_decisions.md):
 *   B1  no deletion / rotation of history
 *   B2  capacity guard: checked every 100 appends, logging stops at 70 % used
 *   B3  key "temp_max", x10 scale, rounded with lroundf()
 *   B4  config values are NOT validated or clamped here
 *   B5  max_lines is NOT capped here
 *   B6  no mutex
 *   B8  storage_publish_history(N) = latest N rows, oldest -> newest,
 *       header excluded, no trailing newline in the payload
 *   B9  SPIFFS mounted with format_if_mount_failed = false; failure is non-fatal
 *   B10 NVS init failure after erase-and-retry is fatal
 *   B11 torn-row tolerance (row validation + incomplete last line closed at boot)
 *   B12 Wi-Fi defaults come from Kconfig.
 */
#include "app_shared.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_spiffs.h"
#include "esp_timer.h"
#include "esp_log.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#include <dirent.h>
#include <sys/stat.h>

static const char *TAG = "STORAGE";

#define NVS_NAMESPACE        "agrisense"
#define SPIFFS_BASE_PATH     "/storage"
#define SPIFFS_LABEL         "storage"
#define HISTORY_PATH         "/storage/history.csv"
#define HISTORY_HEADER       "uptime_s,soil_pct,temp_c,hum_pct,pump_on\n"
#define HISTORY_TOPIC        AGRI_HISTORY_TOPIC

/* ---- B2: capacity guard ----------------------------------------------- */
#define CAPACITY_CHECK_EVERY 100   /* appends between two checks            */
#define CAPACITY_STOP_PCT    70    /* stop logging at this % of SPIFFS used */

/* ---- B11: row format --------------------------------------------------
 * uptime_s,soil_pct,temp_c,hum_pct,pump_on   -> exactly 4 commas          */
#define ROW_COMMAS           4
#define ROW_BUF_SIZE         96

static bool     s_spiffs_ok       = false;  /* SPIFFS mounted (B9)          */
static bool     s_logging_stopped = false;  /* capacity guard tripped (B2)  */
static uint32_t s_append_count    = 0;

/* Copy with guaranteed NUL termination (truncates; see A10 for SSID limit). */
static void copy_str(char *dst, size_t dst_size, const char *src)
{
    strncpy(dst, src, dst_size - 1);
    dst[dst_size - 1] = '\0';
}

/* ------------------------------------------------------------------------
 * History helpers
 * --------------------------------------------------------------------- */

/* B11: complete data row = starts with a digit and has exactly 4 commas.
 * `row` has already been stripped of its newline. The header starts with
 * 'u' and is therefore rejected too. */
static bool row_is_valid(const char *row)
{
    if (row[0] < '0' || row[0] > '9') {
        return false;
    }
    int commas = 0;
    for (const char *p = row; *p; p++) {
        if (*p == ',') {
            commas++;
        }
    }
    return commas == ROW_COMMAS;
}

/* Read the next valid row from `f` into `out` (newline removed).
 * Returns false at end of file. Rejected lines (header, torn, over-long,
 * not newline-terminated) are skipped, never deleted (B11). */
static bool read_next_valid_row(FILE *f, char *out, size_t out_size)
{
    while (fgets(out, out_size, f)) {
        size_t len = strlen(out);

        if (len == 0 || out[len - 1] != '\n') {
            if (feof(f)) {
                return false;               /* incomplete last line: reject */
            }
            /* Over-long line: discard the rest of it, then continue. */
            int c;
            while ((c = fgetc(f)) != EOF && c != '\n') { }
            continue;
        }

        out[--len] = '\0';
        if (len > 0 && out[len - 1] == '\r') {
            out[--len] = '\0';
        }
        if (row_is_valid(out)) {
            return true;
        }
    }
    return false;
}

/* Close an incomplete last line left by a power cut so the next append
 * cannot be glued to it (B11). Also writes the header if the file is empty. */
static void repair_history_file(void)
{
    FILE *f = fopen(HISTORY_PATH, "rb");
    if (!f) {
        f = fopen(HISTORY_PATH, "wb");
        if (!f) {
            ESP_LOGE(TAG, "Cannot create %s", HISTORY_PATH);
            return;
        }
        fputs(HISTORY_HEADER, f);
        fclose(f);
        ESP_LOGI(TAG, "Created %s", HISTORY_PATH);
        return;
    }

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    int last = -1;
    if (size > 0) {
        fseek(f, -1, SEEK_END);
        last = fgetc(f);
    }
    fclose(f);

    if (size <= 0) {                         /* empty file: add the header */
        f = fopen(HISTORY_PATH, "wb");
        if (f) {
            fputs(HISTORY_HEADER, f);
            fclose(f);
        }
        return;
    }
    if (last != '\n') {                      /* torn last line: close it   */
        f = fopen(HISTORY_PATH, "ab");
        if (f) {
            fputc('\n', f);
            fclose(f);
            ESP_LOGW(TAG, "Closed an incomplete last row in %s", HISTORY_PATH);
        }
    }
}

/* ------------------------------------------------------------------------
 * Public API (declared in app_shared.h)
 * --------------------------------------------------------------------- */

void storage_init_and_load_cfg(void)
{
    /* ---- NVS (B10: failure after erase-and-retry is fatal) ---- */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    /* ---- Kconfig defaults (B12) ---------------------------------------- */
    copy_str(g_cfg.wifi_ssid, sizeof(g_cfg.wifi_ssid), CONFIG_AGRISENSE_WIFI_SSID);
    copy_str(g_cfg.wifi_pass, sizeof(g_cfg.wifi_pass), CONFIG_AGRISENSE_WIFI_PASSWORD);
    copy_str(g_cfg.mqtt_uri,  sizeof(g_cfg.mqtt_uri),  "mqtt://broker.emqx.io:1883");
    g_cfg.soil_min_pct    = 35;
    g_cfg.temp_max_c      = 32.0f;
    g_cfg.sample_period_s = 5;

    /* ---- Overlay with what is stored in NVS (no validation, B4) ---- */
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        size_t len = sizeof(g_cfg.wifi_ssid);
        nvs_get_str(h, "ssid", g_cfg.wifi_ssid, &len);
        len = sizeof(g_cfg.wifi_pass);
        nvs_get_str(h, "pass", g_cfg.wifi_pass, &len);
        len = sizeof(g_cfg.mqtt_uri);
        nvs_get_str(h, "mqtt", g_cfg.mqtt_uri, &len);

        int32_t s_min = 35, t_max_x10 = 320, period = 5;   /* B3: key + x10 scale */
        nvs_get_i32(h, "soil_min", &s_min);
        nvs_get_i32(h, "temp_max", &t_max_x10);
        nvs_get_i32(h, "period",   &period);
        g_cfg.soil_min_pct    = s_min;
        g_cfg.temp_max_c      = t_max_x10 / 10.0f;
        g_cfg.sample_period_s = period;
        nvs_close(h);
        ESP_LOGI(TAG, "Loaded NVS config: soil_min=%d%%, temp_max=%.1fC, period=%ds",
                 g_cfg.soil_min_pct, g_cfg.temp_max_c, g_cfg.sample_period_s);
    } else {
        ESP_LOGI(TAG, "No NVS config yet, using defaults");
    }

    /* ---- SPIFFS (B9: never formats, failure is non-fatal) ---- */
    esp_vfs_spiffs_conf_t spiffs_cfg = {
        .base_path              = SPIFFS_BASE_PATH,
        .partition_label        = SPIFFS_LABEL,
        .max_files              = 8,
        .format_if_mount_failed = true,
    };
    esp_err_t sret = esp_vfs_spiffs_register(&spiffs_cfg);
    if (sret != ESP_OK) {
        s_spiffs_ok = false;
        ESP_LOGE(TAG, "SPIFFS mount failed (%s): history logging disabled. "
                      "Flash the storage partition (full flash) to enable it.",
                 esp_err_to_name(sret));
        return;
    }
    s_spiffs_ok = true;

    size_t total = 0, used = 0;
    if (esp_spiffs_info(SPIFFS_LABEL, &total, &used) == ESP_OK) {
        ESP_LOGI(TAG, "SPIFFS mounted: %u / %u bytes used", (unsigned)used, (unsigned)total);
    }

    repair_history_file();
}

void storage_save_cfg(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed (%s): config not saved", esp_err_to_name(err));
        return;
    }

    /* B3: round to 0.1 C (the truncating cast of the guide is replaced). */
    int32_t t_max_x10 = (int32_t)lroundf(g_cfg.temp_max_c * 10.0f);

    err = nvs_set_str(h, "ssid", g_cfg.wifi_ssid);
    if (err == ESP_OK) err = nvs_set_str(h, "pass", g_cfg.wifi_pass);
    if (err == ESP_OK) err = nvs_set_str(h, "mqtt", g_cfg.mqtt_uri);
    if (err == ESP_OK) err = nvs_set_i32(h, "soil_min", g_cfg.soil_min_pct);
    if (err == ESP_OK) err = nvs_set_i32(h, "temp_max", t_max_x10);
    if (err == ESP_OK) err = nvs_set_i32(h, "period",   g_cfg.sample_period_s);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Committed updated config to NVS Flash");
    } else {
        ESP_LOGE(TAG, "Saving config to NVS failed (%s)", esp_err_to_name(err));
    }
}

void storage_append_history(void)
{
    if (!s_spiffs_ok || s_logging_stopped) {
        return;
    }

    /* B2: every 100 appends (and on the first one after boot) check usage. */
    if (s_append_count % CAPACITY_CHECK_EVERY == 0) {
        size_t total = 0, used = 0;
        if (esp_spiffs_info(SPIFFS_LABEL, &total, &used) == ESP_OK && total > 0 &&
            ((uint64_t)used * 100u) >= ((uint64_t)total * CAPACITY_STOP_PCT)) {
            s_logging_stopped = true;
            ESP_LOGW(TAG, "SPIFFS %u/%u bytes used (>= %d%%): history logging stopped",
                     (unsigned)used, (unsigned)total, CAPACITY_STOP_PCT);
            return;
        }
    }
    s_append_count++;

    /* Build the whole row first, then write it with a single fwrite. */
    char row[ROW_BUF_SIZE];
    long long sec = (long long)(esp_timer_get_time() / 1000000LL);
    int n = snprintf(row, sizeof(row), "%lld,%d,%.1f,%.1f,%d\n",
                     sec, g_state.soil_pct, g_state.temp_c, g_state.hum_pct,
                     g_state.pump_on ? 1 : 0);
    if (n <= 0 || n >= (int)sizeof(row)) {
        ESP_LOGE(TAG, "History row too long, skipped");
        return;
    }

    FILE *f = fopen(HISTORY_PATH, "a");
    if (!f) {
        ESP_LOGE(TAG, "Cannot open %s for append", HISTORY_PATH);
        return;
    }
    size_t w = fwrite(row, 1, (size_t)n, f);
    if (fclose(f) != 0 || w != (size_t)n) {
        ESP_LOGE(TAG, "History append failed");
    }
}

void storage_publish_history(int max_lines)
{
    if (!s_spiffs_ok || max_lines <= 0) {
        return;
    }

    FILE *f = fopen(HISTORY_PATH, "r");
    if (!f) {
        ESP_LOGW(TAG, "No history file to publish");
        return;
    }

    char row[ROW_BUF_SIZE];

    /* Pass 1: count the valid rows. */
    int total = 0;
    while (read_next_valid_row(f, row, sizeof(row))) {
        total++;
    }

    /* Pass 2: skip all but the latest max_lines rows, publish the rest
     * oldest -> newest (B8). At most max_lines are sent even if the file
     * grew between the two passes. */
    int skip = (total > max_lines) ? (total - max_lines) : 0;
    rewind(f);

    int seen = 0, sent = 0;
    while (sent < max_lines && read_next_valid_row(f, row, sizeof(row))) {
        if (seen++ < skip) {
            continue;
        }
        net_publish_msg(HISTORY_TOPIC, row);   /* row has no trailing newline */
        sent++;
    }
    fclose(f);
    ESP_LOGI(TAG, "Published %d history row(s) (requested %d, %d valid in file)",
             sent, max_lines, total);
}

/* ------------------------------------------------------------------------
 * Test / maintenance commands (MQTT "STORAGE_INFO", "IMAGES", uploads)
 * Replies go to AGRI_REPLY_TOPIC as one JSON object.
 * --------------------------------------------------------------------- */

#define IMAGES_PREFIX        "images/"          /* SPIFFS is flat: "images/x.jpg" */
#define IMAGES_DIR           SPIFFS_BASE_PATH "/" IMAGES_PREFIX
#define UPLOAD_TMP_PATH      SPIFFS_BASE_PATH "/upload.tmp"
#define MAX_IMAGE_NAME       20                 /* SPIFFS object names are <= 31 chars */
#define MAX_IMAGE_BYTES      (80 * 1024)        /* same limit as the AI loader */

static FILE  *s_up_file;
static char   s_up_name[MAX_IMAGE_NAME + 1];
static size_t s_up_bytes;

static void reply(const char *json)
{
    net_publish_msg(AGRI_REPLY_TOPIC, json);
}

static bool image_name_ok(const char *name)
{
    size_t len = strnlen(name, MAX_IMAGE_NAME + 1);
    if (len < 5 || len > MAX_IMAGE_NAME || strcmp(name + len - 4, ".jpg") != 0) {
        return false;
    }
    for (size_t i = 0; i < len; i++) {
        char c = name[i];
        bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                       (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        if (!allowed || (c == '.' && name[i + 1] == '.')) {
            return false;
        }
    }
    return true;
}

void storage_publish_info(void)
{
    char json[256];
    if (!s_spiffs_ok) {
        reply("{\"cmd\":\"storage_info\",\"mounted\":false}");
        return;
    }
    size_t total = 0, used = 0;
    esp_spiffs_info(SPIFFS_LABEL, &total, &used);

    int rows = 0;
    long history_bytes = 0;
    FILE *f = fopen(HISTORY_PATH, "r");
    if (f) {
        char row[ROW_BUF_SIZE];
        while (read_next_valid_row(f, row, sizeof(row))) {
            rows++;
        }
        history_bytes = ftell(f);
        fclose(f);
    }

    int images = 0;
    DIR *dir = opendir(SPIFFS_BASE_PATH);
    if (dir) {
        struct dirent *e;
        while ((e = readdir(dir)) != NULL) {
            if (strncmp(e->d_name, IMAGES_PREFIX, strlen(IMAGES_PREFIX)) == 0) {
                images++;
            }
        }
        closedir(dir);
    }

    snprintf(json, sizeof(json),
             "{\"cmd\":\"storage_info\",\"mounted\":true,\"total\":%u,\"used\":%u,"
             "\"history_rows\":%d,\"history_bytes\":%ld,\"images\":%d,\"logging_stopped\":%s}",
             (unsigned)total, (unsigned)used, rows, history_bytes, images,
             s_logging_stopped ? "true" : "false");
    reply(json);
}

void storage_list_images(void)
{
    char json[768];
    int n = snprintf(json, sizeof(json), "{\"cmd\":\"images\",\"images\":[");
    DIR *dir = s_spiffs_ok ? opendir(SPIFFS_BASE_PATH) : NULL;
    bool first = true;
    if (dir) {
        struct dirent *e;
        while ((e = readdir(dir)) != NULL && n < (int)sizeof(json) - 64) {
            if (strncmp(e->d_name, IMAGES_PREFIX, strlen(IMAGES_PREFIX)) != 0) {
                continue;
            }
            char path[sizeof(SPIFFS_BASE_PATH) + sizeof(e->d_name) + 1];
            struct stat st = {0};
            snprintf(path, sizeof(path), SPIFFS_BASE_PATH "/%s", e->d_name);
            stat(path, &st);
            n += snprintf(json + n, sizeof(json) - n, "%s{\"name\":\"%s\",\"bytes\":%ld}",
                          first ? "" : ",", e->d_name + strlen(IMAGES_PREFIX), (long)st.st_size);
            first = false;
        }
        closedir(dir);
    }
    snprintf(json + n, sizeof(json) - n, "]}");
    reply(json);
}

void storage_delete_image(const char *name)
{
    char json[96];
    char path[64];
    bool ok = s_spiffs_ok && image_name_ok(name);
    if (ok) {
        snprintf(path, sizeof(path), IMAGES_DIR "%s", name);
        ok = remove(path) == 0;
    }
    snprintf(json, sizeof(json), "{\"cmd\":\"delete_image\",\"image\":\"%.20s\",\"ok\":%s}",
             name, ok ? "true" : "false");
    reply(json);
}

bool storage_image_begin(const char *name, int total_len)
{
    char json[128];
    const char *err = NULL;
    if (!s_spiffs_ok) {
        err = "spiffs_not_mounted";
    } else if (!image_name_ok(name)) {
        err = "invalid_filename";
    } else if (total_len <= 0 || total_len > MAX_IMAGE_BYTES) {
        err = "invalid_size";
    } else {
        if (s_up_file) {
            fclose(s_up_file);
        }
        s_up_file = fopen(UPLOAD_TMP_PATH, "wb");
        if (!s_up_file) {
            err = "open_failed";
        }
    }
    if (err) {
        snprintf(json, sizeof(json), "{\"cmd\":\"upload\",\"image\":\"%.20s\",\"ok\":false,\"error\":\"%s\"}",
                 name, err);
        reply(json);
        ESP_LOGW(TAG, "Upload of %.20s rejected: %s", name, err);
        return false;
    }
    copy_str(s_up_name, sizeof(s_up_name), name);
    s_up_bytes = 0;
    ESP_LOGI(TAG, "Receiving image %s (%d bytes)", name, total_len);
    return true;
}

bool storage_image_write(const char *data, size_t len)
{
    if (!s_up_file || fwrite(data, 1, len, s_up_file) != len) {
        return false;
    }
    s_up_bytes += len;
    return true;
}

void storage_image_end(bool ok)
{
    char json[128];
    char path[64];
    if (s_up_file) {
        ok = (fclose(s_up_file) == 0) && ok;
        s_up_file = NULL;
    } else {
        ok = false;
    }
    if (ok) {
        snprintf(path, sizeof(path), IMAGES_DIR "%s", s_up_name);
        remove(path);                                   /* replace an older copy */
        ok = rename(UPLOAD_TMP_PATH, path) == 0;
    }
    if (!ok) {
        remove(UPLOAD_TMP_PATH);
    }
    snprintf(json, sizeof(json), "{\"cmd\":\"upload\",\"image\":\"%s\",\"bytes\":%u,\"ok\":%s}",
             s_up_name, (unsigned)s_up_bytes, ok ? "true" : "false");
    reply(json);
    ESP_LOGI(TAG, "Image %s %s (%u bytes)", s_up_name, ok ? "stored" : "upload failed",
             (unsigned)s_up_bytes);
}

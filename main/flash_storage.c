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
 *   B12 credentials: placeholders here, real values in uncommitted wifi_secrets.h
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

/* ---- B12: credentials ------------------------------------------------- */
#if __has_include("wifi_secrets.h")
#include "wifi_secrets.h"   /* not committed to Git: defines WIFI_SSID_DEFAULT / WIFI_PASS_DEFAULT */
#endif
#ifndef WIFI_SSID_DEFAULT
#define WIFI_SSID_DEFAULT "YOUR_WIFI_SSID"
#endif
#ifndef WIFI_PASS_DEFAULT
#define WIFI_PASS_DEFAULT "YOUR_WIFI_PASSWORD"
#endif

static const char *TAG = "STORAGE";

#define NVS_NAMESPACE        "agrisense"
#define SPIFFS_BASE_PATH     "/storage"
#define SPIFFS_LABEL         "storage"
#define HISTORY_PATH         "/storage/history.csv"
#define HISTORY_HEADER       "uptime_s,soil_pct,temp_c,hum_pct,pump_on\n"
#define HISTORY_TOPIC        "agrisense/history/data"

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

    /* ---- Defaults (B12: placeholders unless wifi_secrets.h exists) ---- */
    copy_str(g_cfg.wifi_ssid, sizeof(g_cfg.wifi_ssid), WIFI_SSID_DEFAULT);
    copy_str(g_cfg.wifi_pass, sizeof(g_cfg.wifi_pass), WIFI_PASS_DEFAULT);
    copy_str(g_cfg.mqtt_uri,  sizeof(g_cfg.mqtt_uri),  "mqtt://broker.hivemq.com:1883");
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
        .format_if_mount_failed = false,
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

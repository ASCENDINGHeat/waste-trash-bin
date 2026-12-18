#include "app_config.h"
#include <math.h>
#include <string.h>
#include <inttypes.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"

static const char *TAG = "app_config";
static const char *NVS_NAMESPACE = "smartbin";

static smartbin_config_t s_config;
static SemaphoreHandle_t s_cfg_mutex = NULL;
static StaticSemaphore_t s_cfg_mutex_buf;
static portMUX_TYPE s_cfg_init_mux = portMUX_INITIALIZER_UNLOCKED;

static SemaphoreHandle_t get_cfg_mutex(void)
{
    if (s_cfg_mutex == NULL) {
        taskENTER_CRITICAL(&s_cfg_init_mux);
        if (s_cfg_mutex == NULL) {
            s_cfg_mutex = xSemaphoreCreateRecursiveMutexStatic(&s_cfg_mutex_buf);
        }
        taskEXIT_CRITICAL(&s_cfg_init_mux);
    }
    return s_cfg_mutex;
}

void app_config_lock(void)
{
    SemaphoreHandle_t mux = get_cfg_mutex();
    if (mux != NULL) {
        xSemaphoreTakeRecursive(mux, portMAX_DELAY);
    }
}

void app_config_unlock(void)
{
    if (s_cfg_mutex != NULL) {
        xSemaphoreGiveRecursive(s_cfg_mutex);
    }
}

void app_config_get_snapshot(smartbin_config_t *out_cfg)
{
    if (out_cfg == NULL) {
        return;
    }
    app_config_lock();
    *out_cfg = s_config;
    app_config_unlock();
}

smartbin_config_t *app_config_get(void)
{
    return &s_config;
}

esp_err_t app_config_load(smartbin_config_t *cfg)
{
    if (cfg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    app_config_lock();

    /* Populate defaults from Kconfig */
    memset(cfg, 0, sizeof(*cfg));
    strncpy(cfg->wifi_ssid, CONFIG_SMARTBIN_DEFAULT_WIFI_SSID, sizeof(cfg->wifi_ssid) - 1);
    strncpy(cfg->wifi_pass, CONFIG_SMARTBIN_DEFAULT_WIFI_PASS, sizeof(cfg->wifi_pass) - 1);
    strncpy(cfg->mqtt_uri, CONFIG_SMARTBIN_DEFAULT_MQTT_URI, sizeof(cfg->mqtt_uri) - 1);
    cfg->full_dist_cm         = (float)CONFIG_SMARTBIN_FULL_DIST_CM;
    cfg->empty_dist_cm        = (float)CONFIG_SMARTBIN_EMPTY_DIST_CM;
    cfg->periodic_interval_s  = (uint32_t)CONFIG_SMARTBIN_PERIODIC_INTERVAL_SEC;
    cfg->oled_sleep_timeout_s = (uint32_t)CONFIG_SMARTBIN_OLED_SLEEP_TIMEOUT_SEC;
    cfg->oled_ui_mode         = 0; /* OLED_UI_MODE_HUD_MASCOT */
    cfg->servo_open_angle     = (uint8_t)CONFIG_SMARTBIN_SERVO_OPEN_ANGLE;
    cfg->servo_closed_angle   = (uint8_t)CONFIG_SMARTBIN_SERVO_CLOSED_ANGLE;
    cfg->hold_open_s          = (uint8_t)CONFIG_SMARTBIN_HOLD_OPEN_SEC;
    cfg->open_cycles          = 0;
#ifdef CONFIG_SMARTBIN_ENABLE_DEEP_SLEEP
    cfg->deep_sleep_enabled   = true;
#else
    cfg->deep_sleep_enabled   = false;
#endif
    cfg->batt_capacity_mah    = (uint16_t)CONFIG_SMARTBIN_BATT_CAPACITY_MAH;
    cfg->batt_low_pct         = (uint8_t)CONFIG_SMARTBIN_BATT_LOW_PCT;

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "No saved NVS config found; using Kconfig defaults");
        app_config_unlock();
        return ESP_OK;
    } else if (err != ESP_OK) {
        ESP_LOGW(TAG, "Failed to open NVS (%s); using defaults", esp_err_to_name(err));
        app_config_unlock();
        return err;
    }

    size_t len = sizeof(cfg->wifi_ssid);
    nvs_get_str(handle, "wifi_ssid", cfg->wifi_ssid, &len);

    len = sizeof(cfg->wifi_pass);
    nvs_get_str(handle, "wifi_pass", cfg->wifi_pass, &len);

    len = sizeof(cfg->mqtt_uri);
    nvs_get_str(handle, "mqtt_uri", cfg->mqtt_uri, &len);

    int32_t full_mm = 0;
    if (nvs_get_i32(handle, "full_mm", &full_mm) == ESP_OK && full_mm > 0) {
        cfg->full_dist_cm = (float)full_mm / 10.0f;
    }

    int32_t empty_mm = 0;
    if (nvs_get_i32(handle, "empty_mm", &empty_mm) == ESP_OK && empty_mm > 0) {
        cfg->empty_dist_cm = (float)empty_mm / 10.0f;
    }

    uint32_t u32_val = 0;
    if (nvs_get_u32(handle, "periodic_s", &u32_val) == ESP_OK && u32_val >= 30) {
        cfg->periodic_interval_s = u32_val;
    }
    if (nvs_get_u32(handle, "oled_sleep_s", &u32_val) == ESP_OK) {
        cfg->oled_sleep_timeout_s = u32_val;
    }
    if (nvs_get_u32(handle, "open_cycles", &u32_val) == ESP_OK) {
        cfg->open_cycles = u32_val;
    }

    uint16_t u16_val = 0;
    if (nvs_get_u16(handle, "batt_cap", &u16_val) == ESP_OK && u16_val >= 100 && u16_val <= 20000) {
        cfg->batt_capacity_mah = u16_val;
    }

    uint8_t u8_val = 0;
    if (nvs_get_u8(handle, "deep_sleep", &u8_val) == ESP_OK) {
        cfg->deep_sleep_enabled = (u8_val != 0);
    }
    if (nvs_get_u8(handle, "oled_ui_mode", &u8_val) == ESP_OK && u8_val <= 2) {
        cfg->oled_ui_mode = u8_val;
    }
    if (nvs_get_u8(handle, "batt_low", &u8_val) == ESP_OK && u8_val >= 5 && u8_val <= 50) {
        cfg->batt_low_pct = u8_val;
    }

    nvs_close(handle);
    ESP_LOGI(TAG, "Loaded NVS config: SSID='%s', MQTT='%s', Full=%.1fcm, Empty=%.1fcm, Cycles=%" PRIu32 ", Batt=%umAh/%u%%",
             cfg->wifi_ssid, cfg->mqtt_uri, cfg->full_dist_cm, cfg->empty_dist_cm,
             cfg->open_cycles, (unsigned)cfg->batt_capacity_mah, (unsigned)cfg->batt_low_pct);
    app_config_unlock();
    return ESP_OK;
}

esp_err_t app_config_save(const smartbin_config_t *cfg)
{
    if (cfg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    app_config_lock();

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        app_config_unlock();
        return err;
    }

    int32_t full_mm  = (int32_t)lroundf(cfg->full_dist_cm * 10.0f);
    int32_t empty_mm = (int32_t)lroundf(cfg->empty_dist_cm * 10.0f);

    if ((err = nvs_set_str(handle, "wifi_ssid", cfg->wifi_ssid)) != ESP_OK ||
        (err = nvs_set_str(handle, "wifi_pass", cfg->wifi_pass)) != ESP_OK ||
        (err = nvs_set_str(handle, "mqtt_uri", cfg->mqtt_uri)) != ESP_OK ||
        (err = nvs_set_i32(handle, "full_mm", full_mm)) != ESP_OK ||
        (err = nvs_set_i32(handle, "empty_mm", empty_mm)) != ESP_OK ||
        (err = nvs_set_u32(handle, "periodic_s", cfg->periodic_interval_s)) != ESP_OK ||
        (err = nvs_set_u32(handle, "oled_sleep_s", cfg->oled_sleep_timeout_s)) != ESP_OK ||
        (err = nvs_set_u32(handle, "open_cycles", cfg->open_cycles)) != ESP_OK ||
        (err = nvs_set_u16(handle, "batt_cap", cfg->batt_capacity_mah)) != ESP_OK ||
        (err = nvs_set_u8(handle, "deep_sleep", cfg->deep_sleep_enabled ? 1 : 0)) != ESP_OK ||
        (err = nvs_set_u8(handle, "oled_ui_mode", cfg->oled_ui_mode)) != ESP_OK ||
        (err = nvs_set_u8(handle, "batt_low", cfg->batt_low_pct)) != ESP_OK) {
        ESP_LOGE(TAG, "nvs_set failed: %s", esp_err_to_name(err));
        nvs_close(handle);
        app_config_unlock();
        return err;
    }

    err = nvs_commit(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_commit failed: %s", esp_err_to_name(err));
    }
    nvs_close(handle);
    app_config_unlock();
    return err;
}

uint32_t app_config_increment_cycles(smartbin_config_t *cfg)
{
    if (cfg == NULL) {
        return 0;
    }

    app_config_lock();
    cfg->open_cycles++;
    uint32_t cycles = cfg->open_cycles;

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_set_u32(handle, "open_cycles", cycles);
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Failed to persist open_cycles: %s", esp_err_to_name(err));
        }
        nvs_close(handle);
    }
    app_config_unlock();
    return cycles;
}

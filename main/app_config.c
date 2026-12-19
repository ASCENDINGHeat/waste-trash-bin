#include "app_config.h"
#include <ctype.h>
#include <math.h>
#include <string.h>
#include <inttypes.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include "cJSON.h"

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
    cfg->device_name[0]       = '\0';
    cfg->full_dist_cm         = (float)CONFIG_SMARTBIN_FULL_DIST_CM;
    cfg->empty_dist_cm        = (float)CONFIG_SMARTBIN_EMPTY_DIST_CM;
    cfg->periodic_interval_s  = (uint32_t)CONFIG_SMARTBIN_PERIODIC_INTERVAL_SEC;
    cfg->oled_sleep_timeout_s = (uint32_t)CONFIG_SMARTBIN_OLED_SLEEP_TIMEOUT_SEC;
    cfg->oled_ui_mode         = 0; /* OLED_UI_MODE_HUD_MASCOT */
    cfg->oled_contrast        = 0xCF;
    cfg->oled_flip_180        = false;
    cfg->oled_invert          = false;
    cfg->rgb_enabled          = true;
    cfg->rgb_brightness_pct   = 100;
    cfg->rgb_hold_s           = 5;
    cfg->servo_open_angle     = (uint8_t)CONFIG_SMARTBIN_SERVO_OPEN_ANGLE;
    cfg->servo_closed_angle   = (uint8_t)CONFIG_SMARTBIN_SERVO_CLOSED_ANGLE;
    cfg->hold_open_s          = (uint8_t)CONFIG_SMARTBIN_HOLD_OPEN_SEC;
    cfg->max_stuck_open_s     = (uint8_t)CONFIG_SMARTBIN_MAX_STUCK_OPEN_SEC;
    cfg->pir_enabled          = true;
    cfg->servo_close_speed    = (uint8_t)SERVO_CLOSE_SPEED_NORMAL;
    cfg->full_alert_pct       = 95;
    cfg->near_full_pct        = 85;
    cfg->settle_delay_ms      = 400;
    cfg->ultra_samples        = 5;
    cfg->open_cycles          = 0;
#ifdef CONFIG_SMARTBIN_ENABLE_DEEP_SLEEP
    cfg->deep_sleep_enabled   = true;
#else
    cfg->deep_sleep_enabled   = false;
#endif
    cfg->deep_sleep_idle_s    = 15;
    cfg->ina219_shunt_mohm    = (uint16_t)CONFIG_SMARTBIN_INA219_SHUNT_MOHM;
    cfg->batt_capacity_mah    = (uint16_t)CONFIG_SMARTBIN_BATT_CAPACITY_MAH;
    cfg->batt_low_pct         = (uint8_t)CONFIG_SMARTBIN_BATT_LOW_PCT;
    cfg->mqtt_enabled         = true;
    cfg->lan_enabled          = true;
    cfg->lan_port             = 80;
    cfg->softap_enabled       = false;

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

    len = sizeof(cfg->device_name);
    nvs_get_str(handle, "dev_name", cfg->device_name, &len);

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
    if (nvs_get_u16(handle, "settle_ms", &u16_val) == ESP_OK && u16_val >= 200 && u16_val <= 2000) {
        cfg->settle_delay_ms = u16_val;
    }
    if (nvs_get_u16(handle, "ds_idle_s", &u16_val) == ESP_OK && u16_val >= 15 && u16_val <= 300) {
        cfg->deep_sleep_idle_s = u16_val;
    }
    if (nvs_get_u16(handle, "ina_shunt", &u16_val) == ESP_OK && u16_val >= 10 && u16_val <= 1000) {
        cfg->ina219_shunt_mohm = u16_val;
    }
    if (nvs_get_u16(handle, "lan_port", &u16_val) == ESP_OK && (u16_val == 80 || u16_val >= 1024)) {
        cfg->lan_port = u16_val;
    }

    uint8_t u8_val = 0;
    if (nvs_get_u8(handle, "deep_sleep", &u8_val) == ESP_OK) {
        cfg->deep_sleep_enabled = (u8_val != 0);
    }
    if (nvs_get_u8(handle, "oled_ui_mode", &u8_val) == ESP_OK && u8_val <= 2) {
        cfg->oled_ui_mode = u8_val;
    }
    if (nvs_get_u8(handle, "oled_ctr", &u8_val) == ESP_OK) {
        cfg->oled_contrast = u8_val;
    }
    if (nvs_get_u8(handle, "oled_flip", &u8_val) == ESP_OK) {
        cfg->oled_flip_180 = (u8_val != 0);
    }
    if (nvs_get_u8(handle, "oled_inv", &u8_val) == ESP_OK) {
        cfg->oled_invert = (u8_val != 0);
    }
    if (nvs_get_u8(handle, "rgb_en", &u8_val) == ESP_OK) {
        cfg->rgb_enabled = (u8_val != 0);
    }
    if (nvs_get_u8(handle, "rgb_bri", &u8_val) == ESP_OK && u8_val <= 100) {
        cfg->rgb_brightness_pct = u8_val;
    }
    if (nvs_get_u8(handle, "rgb_hold_s", &u8_val) == ESP_OK && u8_val >= 1 && u8_val <= 30) {
        cfg->rgb_hold_s = u8_val;
    }
    if (nvs_get_u8(handle, "srv_open", &u8_val) == ESP_OK && u8_val >= 30 && u8_val <= 180) {
        cfg->servo_open_angle = u8_val;
    }
    if (nvs_get_u8(handle, "srv_close", &u8_val) == ESP_OK && u8_val <= 90) {
        cfg->servo_closed_angle = u8_val;
    }
    if (cfg->servo_closed_angle >= cfg->servo_open_angle) {
        cfg->servo_closed_angle = (uint8_t)CONFIG_SMARTBIN_SERVO_CLOSED_ANGLE;
        cfg->servo_open_angle = (uint8_t)CONFIG_SMARTBIN_SERVO_OPEN_ANGLE;
    }
    if (nvs_get_u8(handle, "hold_open_s", &u8_val) == ESP_OK && u8_val >= 1 && u8_val <= 60) {
        cfg->hold_open_s = u8_val;
    }
    if (nvs_get_u8(handle, "max_stuck_s", &u8_val) == ESP_OK && u8_val >= 5 && u8_val <= 120) {
        cfg->max_stuck_open_s = u8_val;
    }
    if (nvs_get_u8(handle, "pir_en", &u8_val) == ESP_OK) {
        cfg->pir_enabled = (u8_val != 0);
    }
    if (nvs_get_u8(handle, "srv_speed", &u8_val) == ESP_OK && u8_val <= 2) {
        cfg->servo_close_speed = u8_val;
    }
    if (nvs_get_u8(handle, "full_pct", &u8_val) == ESP_OK && u8_val >= 70 && u8_val <= 100) {
        cfg->full_alert_pct = u8_val;
    }
    if (nvs_get_u8(handle, "near_pct", &u8_val) == ESP_OK && u8_val >= 50 && u8_val <= 95) {
        cfg->near_full_pct = u8_val;
    }
    if (cfg->near_full_pct >= cfg->full_alert_pct) {
        cfg->near_full_pct = (cfg->full_alert_pct > 55) ? (uint8_t)(cfg->full_alert_pct - 10) : 50;
    }
    if (nvs_get_u8(handle, "ultra_samp", &u8_val) == ESP_OK && (u8_val == 3 || u8_val == 5 || u8_val == 7)) {
        cfg->ultra_samples = u8_val;
    }
    if (nvs_get_u8(handle, "batt_low", &u8_val) == ESP_OK && u8_val >= 5 && u8_val <= 50) {
        cfg->batt_low_pct = u8_val;
    }
    if (nvs_get_u8(handle, "mqtt_en", &u8_val) == ESP_OK) {
        cfg->mqtt_enabled = (u8_val != 0);
    }
    if (nvs_get_u8(handle, "lan_en", &u8_val) == ESP_OK) {
        cfg->lan_enabled = (u8_val != 0);
    }
    if (nvs_get_u8(handle, "softap_en", &u8_val) == ESP_OK) {
        cfg->softap_enabled = (u8_val != 0);
    }

    nvs_close(handle);
    ESP_LOGI(TAG, "Loaded NVS config: Name='%s', SSID='%s', MQTT='%s'(%d), Full=%.1fcm, Empty=%.1fcm, Cycles=%" PRIu32 ", Batt=%umAh/%u%%",
             cfg->device_name, cfg->wifi_ssid, cfg->mqtt_uri, (int)cfg->mqtt_enabled,
             cfg->full_dist_cm, cfg->empty_dist_cm,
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
        (err = nvs_set_str(handle, "dev_name", cfg->device_name)) != ESP_OK ||
        (err = nvs_set_i32(handle, "full_mm", full_mm)) != ESP_OK ||
        (err = nvs_set_i32(handle, "empty_mm", empty_mm)) != ESP_OK ||
        (err = nvs_set_u32(handle, "periodic_s", cfg->periodic_interval_s)) != ESP_OK ||
        (err = nvs_set_u32(handle, "oled_sleep_s", cfg->oled_sleep_timeout_s)) != ESP_OK ||
        (err = nvs_set_u32(handle, "open_cycles", cfg->open_cycles)) != ESP_OK ||
        (err = nvs_set_u16(handle, "batt_cap", cfg->batt_capacity_mah)) != ESP_OK ||
        (err = nvs_set_u16(handle, "settle_ms", cfg->settle_delay_ms)) != ESP_OK ||
        (err = nvs_set_u16(handle, "ds_idle_s", cfg->deep_sleep_idle_s)) != ESP_OK ||
        (err = nvs_set_u16(handle, "ina_shunt", cfg->ina219_shunt_mohm)) != ESP_OK ||
        (err = nvs_set_u16(handle, "lan_port", cfg->lan_port)) != ESP_OK ||
        (err = nvs_set_u8(handle, "deep_sleep", cfg->deep_sleep_enabled ? 1 : 0)) != ESP_OK ||
        (err = nvs_set_u8(handle, "oled_ui_mode", cfg->oled_ui_mode)) != ESP_OK ||
        (err = nvs_set_u8(handle, "oled_ctr", cfg->oled_contrast)) != ESP_OK ||
        (err = nvs_set_u8(handle, "oled_flip", cfg->oled_flip_180 ? 1 : 0)) != ESP_OK ||
        (err = nvs_set_u8(handle, "oled_inv", cfg->oled_invert ? 1 : 0)) != ESP_OK ||
        (err = nvs_set_u8(handle, "rgb_en", cfg->rgb_enabled ? 1 : 0)) != ESP_OK ||
        (err = nvs_set_u8(handle, "rgb_bri", cfg->rgb_brightness_pct)) != ESP_OK ||
        (err = nvs_set_u8(handle, "rgb_hold_s", cfg->rgb_hold_s)) != ESP_OK ||
        (err = nvs_set_u8(handle, "srv_open", cfg->servo_open_angle)) != ESP_OK ||
        (err = nvs_set_u8(handle, "srv_close", cfg->servo_closed_angle)) != ESP_OK ||
        (err = nvs_set_u8(handle, "hold_open_s", cfg->hold_open_s)) != ESP_OK ||
        (err = nvs_set_u8(handle, "max_stuck_s", cfg->max_stuck_open_s)) != ESP_OK ||
        (err = nvs_set_u8(handle, "pir_en", cfg->pir_enabled ? 1 : 0)) != ESP_OK ||
        (err = nvs_set_u8(handle, "srv_speed", cfg->servo_close_speed)) != ESP_OK ||
        (err = nvs_set_u8(handle, "full_pct", cfg->full_alert_pct)) != ESP_OK ||
        (err = nvs_set_u8(handle, "near_pct", cfg->near_full_pct)) != ESP_OK ||
        (err = nvs_set_u8(handle, "ultra_samp", cfg->ultra_samples)) != ESP_OK ||
        (err = nvs_set_u8(handle, "batt_low", cfg->batt_low_pct)) != ESP_OK ||
        (err = nvs_set_u8(handle, "mqtt_en", cfg->mqtt_enabled ? 1 : 0)) != ESP_OK ||
        (err = nvs_set_u8(handle, "lan_en", cfg->lan_enabled ? 1 : 0)) != ESP_OK ||
        (err = nvs_set_u8(handle, "softap_en", cfg->softap_enabled ? 1 : 0)) != ESP_OK) {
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

esp_err_t app_config_reset_cycles(smartbin_config_t *cfg)
{
    if (cfg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    app_config_lock();
    cfg->open_cycles = 0;

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_set_u32(handle, "open_cycles", 0);
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
        nvs_close(handle);
    }
    app_config_unlock();
    return err;
}

esp_err_t app_config_factory_reset(void)
{
    app_config_lock();
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_erase_all(handle);
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
        nvs_close(handle);
    } else if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = ESP_OK;
    }
    app_config_unlock();
    ESP_LOGW(TAG, "Factory reset erased NVS namespace '%s' (%s)", NVS_NAMESPACE, esp_err_to_name(err));
    return err;
}

void app_config_sanitize_hostname(const char *in, char *out, size_t out_size)
{
    if (out == NULL || out_size == 0) {
        return;
    }
    out[0] = '\0';
    if (in == NULL) {
        return;
    }

    size_t j = 0;
    for (size_t i = 0; in[i] != '\0' && j + 1 < out_size; i++) {
        unsigned char c = (unsigned char)in[i];
        if (isalnum(c)) {
            out[j++] = (char)tolower(c);
        } else if (c == '-' || c == '_' || c == ' ') {
            if (j > 0 && out[j - 1] != '-') {
                out[j++] = '-';
            }
        }
    }
    while (j > 0 && out[j - 1] == '-') {
        j--;
    }
    out[j] = '\0';
}

static const char *oled_ui_mode_str(uint8_t mode)
{
    switch (mode) {
        case 1:  return "split_dashboard";
        case 2:  return "mascot_only";
        case 0:
        default: return "hud_mascot";
    }
}

static const char *servo_speed_str(uint8_t speed)
{
    switch (speed) {
        case SERVO_CLOSE_SPEED_FAST:   return "fast";
        case SERVO_CLOSE_SPEED_SLOW:   return "slow";
        case SERVO_CLOSE_SPEED_NORMAL:
        default:                       return "normal";
    }
}

esp_err_t app_config_apply_json(const struct cJSON *root, smartbin_config_apply_result_t *out_res)
{
    smartbin_config_apply_result_t local_res;
    memset(&local_res, 0, sizeof(local_res));

    if (root == NULL || !cJSON_IsObject(root)) {
        local_res.error_code = "invalid_json";
        if (out_res != NULL) {
            *out_res = local_res;
        }
        return ESP_ERR_INVALID_ARG;
    }

    app_config_lock();
    smartbin_config_t *cfg = app_config_get();
    smartbin_config_t next = *cfg;

    /* 1. Ultrasonic distance thresholds */
    const cJSON *full_cm = cJSON_GetObjectItemCaseSensitive(root, "full_cm");
    const cJSON *empty_cm = cJSON_GetObjectItemCaseSensitive(root, "empty_cm");
    bool has_full = cJSON_IsNumber(full_cm);
    bool has_empty = cJSON_IsNumber(empty_cm);
    if (has_full) {
        if (full_cm->valuedouble <= 1.0 || full_cm->valuedouble > 400.0) {
            local_res.error_code = "invalid_full_cm";
            goto fail;
        }
        next.full_dist_cm = (float)full_cm->valuedouble;
    }
    if (has_empty) {
        if (empty_cm->valuedouble <= 1.0 || empty_cm->valuedouble > 400.0) {
            local_res.error_code = "invalid_empty_cm";
            goto fail;
        }
        next.empty_dist_cm = (float)empty_cm->valuedouble;
    }
    if ((has_full || has_empty) && !(next.full_dist_cm < next.empty_dist_cm)) {
        local_res.error_code = "full_must_be_less_than_empty";
        goto fail;
    }

    /* 2. Fill alert thresholds */
    const cJSON *full_pct = cJSON_GetObjectItemCaseSensitive(root, "full_alert_pct");
    const cJSON *near_pct = cJSON_GetObjectItemCaseSensitive(root, "near_full_pct");
    bool has_full_pct = cJSON_IsNumber(full_pct);
    bool has_near_pct = cJSON_IsNumber(near_pct);
    if (has_full_pct) {
        if (full_pct->valueint < 70 || full_pct->valueint > 100) {
            local_res.error_code = "invalid_full_alert_pct";
            goto fail;
        }
        next.full_alert_pct = (uint8_t)full_pct->valueint;
        local_res.update_rgb = true;
    }
    if (has_near_pct) {
        if (near_pct->valueint < 50 || near_pct->valueint > 95) {
            local_res.error_code = "invalid_near_full_pct";
            goto fail;
        }
        next.near_full_pct = (uint8_t)near_pct->valueint;
        local_res.update_rgb = true;
    }
    if ((has_full_pct || has_near_pct) && !(next.near_full_pct < next.full_alert_pct)) {
        local_res.error_code = "near_full_must_be_less_than_full_alert";
        goto fail;
    }

    /* 3. Ultrasonic settle & sample count */
    const cJSON *settle_ms = cJSON_GetObjectItemCaseSensitive(root, "settle_delay_ms");
    if (cJSON_IsNumber(settle_ms)) {
        if (settle_ms->valueint < 200 || settle_ms->valueint > 2000) {
            local_res.error_code = "invalid_settle_delay_ms";
            goto fail;
        }
        next.settle_delay_ms = (uint16_t)settle_ms->valueint;
        local_res.update_servo = true;
    }
    const cJSON *ultra_samp = cJSON_GetObjectItemCaseSensitive(root, "ultra_samples");
    if (cJSON_IsNumber(ultra_samp)) {
        int s = ultra_samp->valueint;
        if (s != 3 && s != 5 && s != 7) {
            local_res.error_code = "invalid_ultra_samples";
            goto fail;
        }
        next.ultra_samples = (uint8_t)s;
        local_res.update_ultra = true;
    }

    /* 4. Periodic interval */
    const cJSON *per_s = cJSON_GetObjectItemCaseSensitive(root, "periodic_interval_s");
    if (cJSON_IsNumber(per_s)) {
        if (per_s->valueint < 30 || per_s->valueint > 86400) {
            local_res.error_code = "invalid_periodic_interval_s";
            goto fail;
        }
        next.periodic_interval_s = (uint32_t)per_s->valueint;
        local_res.reload_timer = true;
    }

    /* 5. Lid & Servo mechanics */
    const cJSON *srv_open = cJSON_GetObjectItemCaseSensitive(root, "servo_open_angle");
    const cJSON *srv_close = cJSON_GetObjectItemCaseSensitive(root, "servo_closed_angle");
    bool has_srv_open = cJSON_IsNumber(srv_open);
    bool has_srv_close = cJSON_IsNumber(srv_close);
    if (has_srv_open) {
        if (srv_open->valueint < 30 || srv_open->valueint > 180) {
            local_res.error_code = "invalid_servo_open_angle";
            goto fail;
        }
        next.servo_open_angle = (uint8_t)srv_open->valueint;
    }
    if (has_srv_close) {
        if (srv_close->valueint < 0 || srv_close->valueint > 90) {
            local_res.error_code = "invalid_servo_closed_angle";
            goto fail;
        }
        next.servo_closed_angle = (uint8_t)srv_close->valueint;
    }
    if ((has_srv_open || has_srv_close) && !(next.servo_closed_angle < next.servo_open_angle)) {
        local_res.error_code = "servo_closed_must_be_less_than_open";
        goto fail;
    }

    const cJSON *hold_s = cJSON_GetObjectItemCaseSensitive(root, "hold_open_s");
    if (cJSON_IsNumber(hold_s)) {
        if (hold_s->valueint < 1 || hold_s->valueint > 60) {
            local_res.error_code = "invalid_hold_open_s";
            goto fail;
        }
        next.hold_open_s = (uint8_t)hold_s->valueint;
    }

    const cJSON *max_stuck = cJSON_GetObjectItemCaseSensitive(root, "max_stuck_open_s");
    if (cJSON_IsNumber(max_stuck)) {
        if (max_stuck->valueint < 5 || max_stuck->valueint > 120) {
            local_res.error_code = "invalid_max_stuck_open_s";
            goto fail;
        }
        next.max_stuck_open_s = (uint8_t)max_stuck->valueint;
    }

    const cJSON *pir_en = cJSON_GetObjectItemCaseSensitive(root, "pir_enabled");
    if (cJSON_IsBool(pir_en)) {
        next.pir_enabled = cJSON_IsTrue(pir_en);
    }

    const cJSON *srv_spd = cJSON_GetObjectItemCaseSensitive(root, "servo_close_speed");
    if (srv_spd != NULL) {
        if (cJSON_IsString(srv_spd) && srv_spd->valuestring != NULL) {
            if (strcmp(srv_spd->valuestring, "fast") == 0) {
                next.servo_close_speed = (uint8_t)SERVO_CLOSE_SPEED_FAST;
            } else if (strcmp(srv_spd->valuestring, "normal") == 0) {
                next.servo_close_speed = (uint8_t)SERVO_CLOSE_SPEED_NORMAL;
            } else if (strcmp(srv_spd->valuestring, "slow") == 0) {
                next.servo_close_speed = (uint8_t)SERVO_CLOSE_SPEED_SLOW;
            } else {
                local_res.error_code = "invalid_servo_close_speed";
                goto fail;
            }
            local_res.update_servo = true;
        } else if (cJSON_IsNumber(srv_spd) && srv_spd->valueint >= 0 && srv_spd->valueint <= 2) {
            next.servo_close_speed = (uint8_t)srv_spd->valueint;
            local_res.update_servo = true;
        } else {
            local_res.error_code = "invalid_servo_close_speed";
            goto fail;
        }
    }

    /* 6. OLED display settings */
    const cJSON *oled_s = cJSON_GetObjectItemCaseSensitive(root, "oled_sleep_timeout_s");
    if (cJSON_IsNumber(oled_s)) {
        if (oled_s->valueint < 0 || oled_s->valueint > 3600) {
            local_res.error_code = "invalid_oled_sleep_timeout_s";
            goto fail;
        }
        next.oled_sleep_timeout_s = (uint32_t)oled_s->valueint;
        local_res.update_oled_sleep = true;
    }

    const cJSON *ui_mode = cJSON_GetObjectItemCaseSensitive(root, "oled_ui_mode");
    if (ui_mode != NULL) {
        if (cJSON_IsString(ui_mode) && ui_mode->valuestring != NULL) {
            if (strcmp(ui_mode->valuestring, "hud_mascot") == 0) {
                next.oled_ui_mode = 0;
            } else if (strcmp(ui_mode->valuestring, "split_dashboard") == 0) {
                next.oled_ui_mode = 1;
            } else if (strcmp(ui_mode->valuestring, "mascot_only") == 0) {
                next.oled_ui_mode = 2;
            } else {
                local_res.error_code = "invalid_oled_ui_mode";
                goto fail;
            }
            local_res.update_oled_ui = true;
        } else if (cJSON_IsNumber(ui_mode) && ui_mode->valueint >= 0 && ui_mode->valueint <= 2) {
            next.oled_ui_mode = (uint8_t)ui_mode->valueint;
            local_res.update_oled_ui = true;
        } else {
            local_res.error_code = "invalid_oled_ui_mode";
            goto fail;
        }
    }

    const cJSON *oled_ctr = cJSON_GetObjectItemCaseSensitive(root, "oled_contrast");
    if (cJSON_IsNumber(oled_ctr)) {
        if (oled_ctr->valueint < 0 || oled_ctr->valueint > 255) {
            local_res.error_code = "invalid_oled_contrast";
            goto fail;
        }
        next.oled_contrast = (uint8_t)oled_ctr->valueint;
        local_res.update_oled_display = true;
    }

    const cJSON *oled_flip = cJSON_GetObjectItemCaseSensitive(root, "oled_flip_180");
    if (cJSON_IsBool(oled_flip)) {
        next.oled_flip_180 = cJSON_IsTrue(oled_flip);
        local_res.update_oled_display = true;
    }

    const cJSON *oled_inv = cJSON_GetObjectItemCaseSensitive(root, "oled_invert");
    if (cJSON_IsBool(oled_inv)) {
        next.oled_invert = cJSON_IsTrue(oled_inv);
        local_res.update_oled_display = true;
    }

    /* 7. RGB status LED */
    const cJSON *rgb_en = cJSON_GetObjectItemCaseSensitive(root, "rgb_enabled");
    if (cJSON_IsBool(rgb_en)) {
        next.rgb_enabled = cJSON_IsTrue(rgb_en);
        local_res.update_rgb = true;
    }

    const cJSON *rgb_bri = cJSON_GetObjectItemCaseSensitive(root, "rgb_brightness_pct");
    if (cJSON_IsNumber(rgb_bri)) {
        if (rgb_bri->valueint < 0 || rgb_bri->valueint > 100) {
            local_res.error_code = "invalid_rgb_brightness_pct";
            goto fail;
        }
        next.rgb_brightness_pct = (uint8_t)rgb_bri->valueint;
        local_res.update_rgb = true;
    }

    const cJSON *rgb_hold = cJSON_GetObjectItemCaseSensitive(root, "rgb_hold_s");
    if (cJSON_IsNumber(rgb_hold)) {
        if (rgb_hold->valueint < 1 || rgb_hold->valueint > 30) {
            local_res.error_code = "invalid_rgb_hold_s";
            goto fail;
        }
        next.rgb_hold_s = (uint8_t)rgb_hold->valueint;
        local_res.update_rgb = true;
    }

    /* 8. Power, Deep Sleep & INA219 */
    const cJSON *ds_en = cJSON_GetObjectItemCaseSensitive(root, "deep_sleep_enabled");
    if (cJSON_IsBool(ds_en)) {
        next.deep_sleep_enabled = cJSON_IsTrue(ds_en);
    }

    const cJSON *ds_idle = cJSON_GetObjectItemCaseSensitive(root, "deep_sleep_idle_s");
    if (cJSON_IsNumber(ds_idle)) {
        if (ds_idle->valueint < 15 || ds_idle->valueint > 300) {
            local_res.error_code = "invalid_deep_sleep_idle_s";
            goto fail;
        }
        next.deep_sleep_idle_s = (uint16_t)ds_idle->valueint;
    }

    const cJSON *ina_shunt = cJSON_GetObjectItemCaseSensitive(root, "ina219_shunt_mohm");
    if (cJSON_IsNumber(ina_shunt)) {
        if (ina_shunt->valueint < 10 || ina_shunt->valueint > 1000) {
            local_res.error_code = "invalid_ina219_shunt_mohm";
            goto fail;
        }
        if ((uint16_t)ina_shunt->valueint != cfg->ina219_shunt_mohm) {
            next.ina219_shunt_mohm = (uint16_t)ina_shunt->valueint;
            local_res.reboot_required = true;
        }
    }

    const cJSON *batt_cap = cJSON_GetObjectItemCaseSensitive(root, "batt_capacity_mah");
    if (cJSON_IsNumber(batt_cap)) {
        if (batt_cap->valueint < 100 || batt_cap->valueint > 20000) {
            local_res.error_code = "invalid_batt_capacity_mah";
            goto fail;
        }
        next.batt_capacity_mah = (uint16_t)batt_cap->valueint;
        local_res.update_batt = true;
    }

    const cJSON *batt_low = cJSON_GetObjectItemCaseSensitive(root, "batt_low_pct");
    if (cJSON_IsNumber(batt_low)) {
        if (batt_low->valueint < 5 || batt_low->valueint > 50) {
            local_res.error_code = "invalid_batt_low_pct";
            goto fail;
        }
        next.batt_low_pct = (uint8_t)batt_low->valueint;
        local_res.update_batt = true;
    }

    /* 9. Network & Identity */
    const cJSON *dev_name = cJSON_GetObjectItemCaseSensitive(root, "device_name");
    if (cJSON_IsString(dev_name) && dev_name->valuestring != NULL) {
        char sanitized[sizeof(next.device_name)];
        app_config_sanitize_hostname(dev_name->valuestring, sanitized, sizeof(sanitized));
        if (strcmp(sanitized, cfg->device_name) != 0) {
            snprintf(next.device_name, sizeof(next.device_name), "%s", sanitized);
            local_res.reboot_required = true;
        }
    }

    const cJSON *mqtt_en = cJSON_GetObjectItemCaseSensitive(root, "mqtt_enabled");
    if (cJSON_IsBool(mqtt_en)) {
        bool en = cJSON_IsTrue(mqtt_en);
        if (en != cfg->mqtt_enabled) {
            next.mqtt_enabled = en;
            local_res.update_mqtt = true;
        }
    }

    const cJSON *mqtt_uri = cJSON_GetObjectItemCaseSensitive(root, "mqtt_uri");
    if (cJSON_IsString(mqtt_uri) && mqtt_uri->valuestring != NULL) {
        if (strlen(mqtt_uri->valuestring) >= sizeof(next.mqtt_uri)) {
            local_res.error_code = "invalid_mqtt_uri";
            goto fail;
        }
        if (strcmp(mqtt_uri->valuestring, cfg->mqtt_uri) != 0) {
            snprintf(next.mqtt_uri, sizeof(next.mqtt_uri), "%s", mqtt_uri->valuestring);
            local_res.update_mqtt = true;
        }
    }

    const cJSON *lan_en = cJSON_GetObjectItemCaseSensitive(root, "lan_enabled");
    if (cJSON_IsBool(lan_en)) {
        bool en = cJSON_IsTrue(lan_en);
        if (en != cfg->lan_enabled) {
            next.lan_enabled = en;
            local_res.update_lan = true;
            local_res.reboot_required = true;
        }
    }

    const cJSON *lan_port = cJSON_GetObjectItemCaseSensitive(root, "lan_port");
    if (cJSON_IsNumber(lan_port)) {
        int port = lan_port->valueint;
        if (!(port == 80 || (port >= 1024 && port <= 65535))) {
            local_res.error_code = "invalid_lan_port";
            goto fail;
        }
        if ((uint16_t)port != cfg->lan_port) {
            next.lan_port = (uint16_t)port;
            local_res.update_lan = true;
            local_res.reboot_required = true;
        }
    }

    const cJSON *softap_en = cJSON_GetObjectItemCaseSensitive(root, "softap_enabled");
    if (cJSON_IsBool(softap_en)) {
        bool en = cJSON_IsTrue(softap_en);
        if (en != cfg->softap_enabled) {
            next.softap_enabled = en;
            local_res.update_softap = true;
            local_res.reboot_required = true;
        }
    }

    *cfg = next;
    esp_err_t save_err = app_config_save(cfg);
    app_config_unlock();

    if (save_err != ESP_OK) {
        local_res.error_code = "config_save_failed";
    }
    if (out_res != NULL) {
        *out_res = local_res;
    }
    return save_err;

fail:
    app_config_unlock();
    if (out_res != NULL) {
        *out_res = local_res;
    }
    return ESP_ERR_INVALID_ARG;
}

void app_config_append_to_json(struct cJSON *root, const smartbin_config_t *cfg)
{
    if (root == NULL || cfg == NULL) {
        return;
    }
    cJSON_AddNumberToObject(root, "full_cm", (double)lroundf(cfg->full_dist_cm * 10.0f) / 10.0);
    cJSON_AddNumberToObject(root, "empty_cm", (double)lroundf(cfg->empty_dist_cm * 10.0f) / 10.0);
    cJSON_AddNumberToObject(root, "periodic_interval_s", cfg->periodic_interval_s);
    cJSON_AddNumberToObject(root, "oled_sleep_timeout_s", cfg->oled_sleep_timeout_s);
    cJSON_AddStringToObject(root, "oled_ui_mode", oled_ui_mode_str(cfg->oled_ui_mode));
    cJSON_AddNumberToObject(root, "oled_contrast", cfg->oled_contrast);
    cJSON_AddBoolToObject(root, "oled_flip_180", cfg->oled_flip_180);
    cJSON_AddBoolToObject(root, "oled_invert", cfg->oled_invert);
    cJSON_AddBoolToObject(root, "rgb_enabled", cfg->rgb_enabled);
    cJSON_AddNumberToObject(root, "rgb_brightness_pct", cfg->rgb_brightness_pct);
    cJSON_AddNumberToObject(root, "rgb_hold_s", cfg->rgb_hold_s);
    cJSON_AddNumberToObject(root, "servo_open_angle", cfg->servo_open_angle);
    cJSON_AddNumberToObject(root, "servo_closed_angle", cfg->servo_closed_angle);
    cJSON_AddNumberToObject(root, "hold_open_s", cfg->hold_open_s);
    cJSON_AddNumberToObject(root, "max_stuck_open_s", cfg->max_stuck_open_s);
    cJSON_AddBoolToObject(root, "pir_enabled", cfg->pir_enabled);
    cJSON_AddStringToObject(root, "servo_close_speed", servo_speed_str(cfg->servo_close_speed));
    cJSON_AddNumberToObject(root, "full_alert_pct", cfg->full_alert_pct);
    cJSON_AddNumberToObject(root, "near_full_pct", cfg->near_full_pct);
    cJSON_AddNumberToObject(root, "settle_delay_ms", cfg->settle_delay_ms);
    cJSON_AddNumberToObject(root, "ultra_samples", cfg->ultra_samples);
    cJSON_AddBoolToObject(root, "deep_sleep_enabled", cfg->deep_sleep_enabled);
    cJSON_AddNumberToObject(root, "deep_sleep_idle_s", cfg->deep_sleep_idle_s);
    cJSON_AddNumberToObject(root, "ina219_shunt_mohm", cfg->ina219_shunt_mohm);
    cJSON_AddNumberToObject(root, "batt_capacity_mah", cfg->batt_capacity_mah);
    cJSON_AddNumberToObject(root, "batt_low_pct", cfg->batt_low_pct);
    cJSON_AddStringToObject(root, "device_name", cfg->device_name);
    cJSON_AddBoolToObject(root, "mqtt_enabled", cfg->mqtt_enabled);
    cJSON_AddStringToObject(root, "mqtt_uri", cfg->mqtt_uri);
    cJSON_AddBoolToObject(root, "lan_enabled", cfg->lan_enabled);
    cJSON_AddNumberToObject(root, "lan_port", cfg->lan_port);
    cJSON_AddBoolToObject(root, "softap_enabled", cfg->softap_enabled);
}

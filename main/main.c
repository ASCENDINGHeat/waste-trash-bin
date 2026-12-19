#include <stdio.h>
#include <inttypes.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "esp_log.h"

#include "app_config.h"
#include "power_mgr.h"
#include "servo_sg90.h"
#include "ultrasonic_hcsr04.h"
#include "rgb_status.h"
#include "i2c_bus.h"
#include "oled_dancing_cat.h"
#include "battery_ina219.h"
#include "net_ble_mqtt.h"
#include "trash_bin_fsm.h"

static const char *TAG = "app_main";

static void on_remote_config_updated(const smartbin_config_t *new_cfg)
{
    if (new_cfg != NULL) {
        trash_bin_fsm_reload_timer(new_cfg->periodic_interval_s);
        battery_ina219_update_config(new_cfg->batt_capacity_mah, new_cfg->batt_low_pct);
        oled_dancing_cat_set_sleep_timeout(new_cfg->oled_sleep_timeout_s);
        oled_hud_set_ui_mode((oled_ui_mode_t)new_cfg->oled_ui_mode);
        oled_dancing_cat_set_display_config(new_cfg->oled_contrast,
                                            new_cfg->oled_flip_180,
                                            new_cfg->oled_invert);
        rgb_status_update_config(new_cfg->rgb_enabled, new_cfg->rgb_brightness_pct,
                                 new_cfg->rgb_hold_s, new_cfg->near_full_pct,
                                 new_cfg->full_alert_pct);
        servo_sg90_set_close_params(new_cfg->servo_close_speed, new_cfg->settle_delay_ms);
        ultrasonic_hcsr04_set_sample_count(new_cfg->ultra_samples);
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "=== W.A.S.T.E. (Waste Automation and Sensing Technology Engine) | ESP-IDF v6.1 ===");

    /* 1. Initialize NVS Flash and load persisted configuration */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    smartbin_config_t *cfg = app_config_get();
    app_config_load(cfg);

    /* 2. Initialize Power Manager (DFS 40<->240MHz, Light Sleep, 5V Rail Gate) */
    esp_sleep_wakeup_cause_t wakeup_cause = power_mgr_get_wakeup_cause();
    ESP_ERROR_CHECK(power_mgr_init());

    /* 3. Initialize shared I2C_NUM_0 bus (SCL=6, SDA=7) for OLED (0x3C) + INA219 (0x40) */
    ESP_ERROR_CHECK(smartbin_i2c_bus_init());

    /* 4. Probe/init INA219 while I2C bus is idle, then start Core 1 OLED HUD engine */
    battery_ina219_set_shunt_mohm(cfg->ina219_shunt_mohm);
    ESP_ERROR_CHECK(battery_ina219_start(cfg->batt_capacity_mah, cfg->batt_low_pct));
    ESP_ERROR_CHECK(oled_dancing_cat_start(cfg->oled_sleep_timeout_s));

    /* 5. Initialize Onboard WS2812B Status RGB LED (GPIO 48), SG90 Servo (GPIO 21), and HC-SR04 (GPIO 5, 18) */
    rgb_status_init();
    rgb_status_update_config(cfg->rgb_enabled, cfg->rgb_brightness_pct,
                             cfg->rgb_hold_s, cfg->near_full_pct,
                             cfg->full_alert_pct);
    servo_sg90_set_close_params(cfg->servo_close_speed, cfg->settle_delay_ms);
    ESP_ERROR_CHECK(servo_sg90_init(cfg->servo_closed_angle));
    ultrasonic_hcsr04_set_sample_count(cfg->ultra_samples);
    ESP_ERROR_CHECK(ultrasonic_hcsr04_init());

    /* 6. Initialize Wi-Fi STA, NimBLE Provisioning/Failover, MQTT Client & PSRAM Ring Buffer */
    const net_cmd_callbacks_t net_cbs = {
        .on_measure_now    = trash_bin_fsm_trigger_measure_now,
        .on_open_lid       = trash_bin_fsm_trigger_remote_open,
        .on_config_updated = on_remote_config_updated,
    };
    ESP_ERROR_CHECK(net_ble_mqtt_init(&net_cbs));

    /* 7. Start Core 0 Smart Trash Bin Finite State Machine (PIR GPIO 2 + Periodic Timer) */
    ESP_ERROR_CHECK(trash_bin_fsm_start(wakeup_cause));

    ESP_LOGI(TAG, "All subsystems started successfully.");
}

#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "sdkconfig.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Lid mechanical states for the Smart Trash Bin FSM
 */
typedef enum {
    LID_STATE_CLOSED = 0,
    LID_STATE_OPENING,
    LID_STATE_OPEN_HOLD,
    LID_STATE_CLOSING,
    LID_STATE_SETTLING,
    LID_STATE_MEASURING,
    LID_STATE_COOLDOWN
} smartbin_lid_state_t;

/**
 * @brief Trigger source for an ultrasonic fill-level telemetry event
 */
typedef enum {
    TRIGGER_LID_CLOSE = 0,
    TRIGGER_PERIODIC,
    TRIGGER_REMOTE_CMD,
    TRIGGER_BOOT
} smartbin_trigger_t;

/**
 * @brief Servo soft-close speed presets
 */
typedef enum {
    SERVO_CLOSE_SPEED_FAST = 0,
    SERVO_CLOSE_SPEED_NORMAL = 1,
    SERVO_CLOSE_SPEED_SLOW = 2
} smartbin_servo_speed_t;

/**
 * @brief Runtime configuration persisted in NVS ("smartbin" namespace)
 */
typedef struct {
    char wifi_ssid[33];
    char wifi_pass[65];
    char mqtt_uri[128];
    char device_name[32];          /* Friendly display name / mDNS hostname (empty = smartbin_s3_<mac>) */
    float full_dist_cm;            /* Default: 10.0 cm -> 100% */
    float empty_dist_cm;           /* Default: 30.0 cm -> 0%   */
    uint32_t periodic_interval_s;  /* Default: 900 s (15 min)  */
    uint32_t oled_sleep_timeout_s; /* 0 = Always On, >0 = sleep timeout */
    uint8_t oled_ui_mode;          /* 0 = hud_mascot, 1 = split_dashboard, 2 = mascot_only */
    uint8_t oled_contrast;         /* SSD1306 0x81 contrast (0..255, default 207) */
    bool oled_flip_180;            /* Flip display 180 deg (0xA0/0xC0 vs 0xA1/0xC8) */
    bool oled_invert;              /* Global display invert override */
    bool rgb_enabled;              /* Enable onboard WS2812B status LED */
    uint8_t rgb_brightness_pct;    /* RGB brightness scale (0..100%) */
    uint8_t rgb_hold_s;            /* Fill-level LED hold duration (1..30 s) */
    uint8_t servo_open_angle;      /* Default: 180 deg (30..180) */
    uint8_t servo_closed_angle;    /* Default: 0 deg (0..90) */
    uint8_t hold_open_s;           /* Default: 3 s (1..60) */
    uint8_t max_stuck_open_s;      /* Stuck-PIR safety close timeout (5..120 s) */
    bool pir_enabled;              /* Enable PIR motion auto-open */
    uint8_t servo_close_speed;     /* 0 = fast, 1 = normal, 2 = slow */
    uint8_t full_alert_pct;        /* Full-bin alert threshold (70..100%, default 95) */
    uint8_t near_full_pct;         /* Near-full warning threshold (50..95%, default 85) */
    uint16_t settle_delay_ms;      /* Post-close settle delay before ultrasonic ping (200..2000 ms) */
    uint8_t ultra_samples;         /* Ultrasonic median sample count (3, 5, or 7) */
    uint32_t open_cycles;          /* Persisted total lid open counter */
    bool deep_sleep_enabled;       /* Deep sleep between events */
    uint16_t deep_sleep_idle_s;    /* Idle seconds before entering deep sleep (15..300 s) */
    uint16_t ina219_shunt_mohm;    /* INA219 shunt resistor in mOhm (10..1000) */
    uint16_t batt_capacity_mah;    /* Nominal 1S cell capacity in mAh */
    uint8_t batt_low_pct;          /* Low-battery warning threshold (%) */
    bool mqtt_enabled;             /* Enable MQTT client connection */
    bool lan_enabled;              /* Enable LAN HTTP REST server */
    uint16_t lan_port;             /* LAN HTTP port (80 or 1024..65535) */
    bool softap_enabled;           /* Enable fallback SoftAP (WASTE-<mac>) */
} smartbin_config_t;

/**
 * @brief Result flags returned by app_config_apply_json()
 */
typedef struct {
    bool reboot_required;
    bool reload_timer;
    bool update_oled_sleep;
    bool update_oled_ui;
    bool update_oled_display;
    bool update_rgb;
    bool update_batt;
    bool update_ultra;
    bool update_servo;
    bool update_mqtt;
    bool update_lan;
    bool update_softap;
    const char *error_code;        /* NULL on success, static error token on validation failure */
} smartbin_config_apply_result_t;

struct cJSON;

/**
 * @brief Single telemetry snapshot for MQTT publishing, PSRAM buffering, and BLE GATT
 */
typedef struct {
    smartbin_trigger_t trigger;
    uint8_t fill_percent;
    float distance_cm;
    bool full_alert;
    smartbin_lid_state_t lid_state;
    uint32_t open_cycles;
    int8_t wifi_rssi;
    uint32_t uptime_s;
    bool battery_present;
    uint8_t battery_pct;
    float battery_v;
    float battery_ma;
    bool battery_charging;
    bool battery_low;
} smartbin_telemetry_t;

/**
 * @brief Load configuration from NVS (falling back to Kconfig defaults)
 */
esp_err_t app_config_load(smartbin_config_t *cfg);

/**
 * @brief Save configuration to NVS
 */
esp_err_t app_config_save(const smartbin_config_t *cfg);

/**
 * @brief Increment and persist the lid open cycle counter in NVS
 */
uint32_t app_config_increment_cycles(smartbin_config_t *cfg);

/**
 * @brief Reset the persisted lid open cycle counter to 0 in RAM and NVS
 */
esp_err_t app_config_reset_cycles(smartbin_config_t *cfg);

/**
 * @brief Erase all saved keys in the "smartbin" NVS namespace (factory reset)
 */
esp_err_t app_config_factory_reset(void);

/**
 * @brief Sanitize a user-provided display name into a safe mDNS hostname
 */
void app_config_sanitize_hostname(const char *in, char *out, size_t out_size);

/**
 * @brief Validate and apply partial JSON configuration fields to global config & NVS.
 *        Populates out_res with subsystem hot-apply flags and reboot_required.
 */
esp_err_t app_config_apply_json(const struct cJSON *root, smartbin_config_apply_result_t *out_res);

/**
 * @brief Append all configuration fields to a cJSON object (for GET /api/status)
 */
void app_config_append_to_json(struct cJSON *root, const smartbin_config_t *cfg);

/**
 * @brief Acquire recursive mutex protecting the global configuration struct
 */
void app_config_lock(void);

/**
 * @brief Release recursive mutex protecting the global configuration struct
 */
void app_config_unlock(void);

/**
 * @brief Copy a thread-safe snapshot of the global configuration struct
 */
void app_config_get_snapshot(smartbin_config_t *out_cfg);

/**
 * @brief Get global mutable configuration pointer (hold app_config_lock() when mutating)
 */
smartbin_config_t *app_config_get(void);

#ifdef __cplusplus
}
#endif

#endif /* APP_CONFIG_H */

#include "battery_ina219.h"
#include "i2c_bus.h"
#include "oled_dancing_cat.h"
#include "sdkconfig.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <inttypes.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "batt_ina219";

/* INA219 Register Addresses */
#define INA219_REG_CONFIG       0x00U
#define INA219_REG_SHUNT_V      0x01U
#define INA219_REG_BUS_V        0x02U
#define INA219_REG_POWER        0x03U
#define INA219_REG_CURRENT      0x04U
#define INA219_REG_CALIBRATION  0x05U

/*
 * Config register:
 *   BRNG = 0 (16V FSR, optimal for 1S Li-ion 3.0V..4.2V)
 *   PG   = 3 (+/-320mV gain /8 -> up to +/-3.2A across R100 0.1 ohm)
 *   BADC = 0xA (12-bit, 4-sample avg, 2.13ms)
 *   SADC = 0xA (12-bit, 4-sample avg, 2.13ms)
 *   MODE = 0x7 (Shunt + Bus continuous)
 */
#define INA219_CFG_ACTIVE       ((0U << 13) | (3U << 11) | (0xAU << 7) | (0xAU << 3) | 0x7U)
#define INA219_CFG_POWERDOWN    (INA219_CFG_ACTIVE & ~0x7U)

#define INA219_I2C_FREQ_HZ      100000
#define INA219_I2C_TIMEOUT_MS   200
#define INA219_POLL_INTERVAL_MS 1000

/* Current LSB = 100 uA/bit (0.1 mA/bit), Power LSB = 20 * Current_LSB = 2.0 mW/bit */
#define INA219_CURRENT_LSB_MA   0.1f
#define INA219_POWER_LSB_MW     2.0f

/* Hybrid SoC tuning constants for 1S Li-ion / LiPo */
#define BATT_EMA_ALPHA          0.20f
#define BATT_CHARGING_THRESH_MA (-25.0f)
#define BATT_FULL_V_THRESH      4.15f
#define BATT_FULL_I_MAX_MA      50.0f
#define BATT_FULL_HOLD_SAMPLES  10
#define BATT_EMPTY_V_THRESH     3.05f
#define BATT_EMPTY_I_MAX_MA     150.0f
#define BATT_LOW_V_THRESH       3.30f
#define BATT_WARN_COOLDOWN_US   (300LL * 1000000LL) /* 5 min between low-batt modals */

/* Piecewise-linear 1S Li-ion Open-Circuit Voltage (OCV) lookup table */
typedef struct {
    float voltage_v;
    float soc_pct;
} ocv_point_t;

static const ocv_point_t s_ocv_table[] = {
    { 4.20f, 100.0f },
    { 4.10f,  90.0f },
    { 3.95f,  75.0f },
    { 3.82f,  50.0f },
    { 3.70f,  25.0f },
    { 3.55f,  15.0f },
    { 3.30f,   5.0f },
    { 3.00f,   0.0f },
};

static i2c_master_dev_handle_t s_ina_dev = NULL;
static portMUX_TYPE s_batt_mux = portMUX_INITIALIZER_UNLOCKED;

static battery_status_t s_status = {
    .present = false,
    .voltage_v = 0.0f,
    .current_ma = 0.0f,
    .power_mw = 0.0f,
    .soc_pct = 0,
    .charging = false,
    .low_battery = false,
};

static uint16_t s_capacity_mah = 1000;
static uint8_t s_low_pct = 15;
static float s_remaining_mah = 1000.0f;
static float s_filtered_v = 3.70f;

static esp_err_t ina219_write_reg(uint8_t reg, uint16_t val)
{
    if (s_ina_dev == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t tx[3] = {
        reg,
        (uint8_t)((val >> 8) & 0xFFU),
        (uint8_t)(val & 0xFFU),
    };
    return i2c_master_transmit(s_ina_dev, tx, sizeof(tx), INA219_I2C_TIMEOUT_MS);
}

static esp_err_t ina219_read_reg(uint8_t reg, uint16_t *out_val)
{
    if (s_ina_dev == NULL || out_val == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t rx[2] = {0, 0};
    esp_err_t err = i2c_master_transmit_receive(s_ina_dev, &reg, 1, rx, sizeof(rx), INA219_I2C_TIMEOUT_MS);
    if (err != ESP_OK) {
        return err;
    }
    *out_val = (uint16_t)(((uint16_t)rx[0] << 8) | rx[1]);
    return ESP_OK;
}

static uint16_t ina219_compute_calibration(uint32_t shunt_mohm)
{
    if (shunt_mohm == 0U) {
        shunt_mohm = 100U;
    }
    /* Cal = floor(0.04096 / (0.0001 A * (shunt_mohm / 1000))) = 409600 / shunt_mohm */
    uint32_t cal = 409600U / shunt_mohm;
    if (cal > 0xFFFEU) {
        cal = 0xFFFEU;
    }
    /* Datasheet: LSB (bit 0) of calibration register is always 0 */
    cal &= ~1U;
    return (uint16_t)cal;
}

static float ocv_to_soc_pct(float voltage_v)
{
    const size_t n = sizeof(s_ocv_table) / sizeof(s_ocv_table[0]);
    if (voltage_v >= s_ocv_table[0].voltage_v) {
        return 100.0f;
    }
    if (voltage_v <= s_ocv_table[n - 1].voltage_v) {
        return 0.0f;
    }
    for (size_t i = 0; i < n - 1; i++) {
        float v_hi = s_ocv_table[i].voltage_v;
        float v_lo = s_ocv_table[i + 1].voltage_v;
        if (voltage_v <= v_hi && voltage_v >= v_lo) {
            float frac = (voltage_v - v_lo) / (v_hi - v_lo);
            return s_ocv_table[i + 1].soc_pct +
                   frac * (s_ocv_table[i].soc_pct - s_ocv_table[i + 1].soc_pct);
        }
    }
    return 0.0f;
}

static esp_err_t ina219_read_sample(float *out_vbat_v, float *out_curr_ma, float *out_pwr_mw)
{
    uint16_t raw_shunt = 0;
    uint16_t raw_bus = 0;
    uint16_t raw_curr = 0;
    uint16_t raw_pwr = 0;

    esp_err_t err = ina219_read_reg(INA219_REG_SHUNT_V, &raw_shunt);
    if (err != ESP_OK) {
        return err;
    }
    err = ina219_read_reg(INA219_REG_BUS_V, &raw_bus);
    if (err != ESP_OK) {
        return err;
    }
    err = ina219_read_reg(INA219_REG_CURRENT, &raw_curr);
    if (err != ESP_OK) {
        return err;
    }
    err = ina219_read_reg(INA219_REG_POWER, &raw_pwr);
    if (err != ESP_OK) {
        return err;
    }

    float shunt_mv = (float)((int16_t)raw_shunt) * 0.01f;
    float bus_v = (float)(raw_bus >> 3) * 0.004f;

    /* True battery terminal voltage: INA219 measures V_bus on VIN- */
    *out_vbat_v = bus_v + (shunt_mv / 1000.0f);
    *out_curr_ma = (float)((int16_t)raw_curr) * INA219_CURRENT_LSB_MA;
    *out_pwr_mw = (float)raw_pwr * INA219_POWER_LSB_MW;
    return ESP_OK;
}

static void battery_monitor_task(void *arg)
{
    (void)arg;
    int64_t last_us = esp_timer_get_time();
    int64_t last_warn_us = -BATT_WARN_COOLDOWN_US;
    int full_hold_count = 0;
    bool was_low = false;

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(INA219_POLL_INTERVAL_MS));

        float vbat_v = 0.0f;
        float curr_ma = 0.0f;
        float pwr_mw = 0.0f;
        esp_err_t err = ina219_read_sample(&vbat_v, &curr_ma, &pwr_mw);
        int64_t now_us = esp_timer_get_time();

        if (err != ESP_OK) {
            last_us = now_us;
            continue;
        }

        float dt_h = (float)(now_us - last_us) / 3600000000.0f;
        last_us = now_us;
        if (dt_h < 0.0f || dt_h > 0.05f) {
            dt_h = (float)INA219_POLL_INTERVAL_MS / 3600000.0f;
        }

        /* EMA smooth voltage to ignore transient SG90 servo / Wi-Fi TX sags */
        s_filtered_v = (BATT_EMA_ALPHA * vbat_v) + ((1.0f - BATT_EMA_ALPHA) * s_filtered_v);

        uint16_t cap_mah;
        uint8_t low_pct;
        float rem_mah;
        taskENTER_CRITICAL(&s_batt_mux);
        cap_mah = s_capacity_mah;
        low_pct = s_low_pct;
        rem_mah = s_remaining_mah;
        taskEXIT_CRITICAL(&s_batt_mux);

        /* Coulomb counting integration: +curr_ma discharges, -curr_ma charges */
        rem_mah -= curr_ma * dt_h;
        if (rem_mah > (float)cap_mah) {
            rem_mah = (float)cap_mah;
        } else if (rem_mah < 0.0f) {
            rem_mah = 0.0f;
        }

        /* Re-anchor at full charge to eliminate long-term coulomb drift */
        if (s_filtered_v >= BATT_FULL_V_THRESH && curr_ma <= BATT_FULL_I_MAX_MA) {
            full_hold_count++;
            if (full_hold_count >= BATT_FULL_HOLD_SAMPLES) {
                rem_mah = (float)cap_mah;
                full_hold_count = BATT_FULL_HOLD_SAMPLES;
            }
        } else {
            full_hold_count = 0;
        }

        /* Deep discharge floor guard under light load */
        if (s_filtered_v <= BATT_EMPTY_V_THRESH && curr_ma <= BATT_EMPTY_I_MAX_MA) {
            rem_mah = 0.0f;
        }

        float soc_f = (cap_mah > 0U) ? ((rem_mah / (float)cap_mah) * 100.0f) : 0.0f;
        if (soc_f > 100.0f) {
            soc_f = 100.0f;
        } else if (soc_f < 0.0f) {
            soc_f = 0.0f;
        }
        uint8_t soc_pct = (uint8_t)lroundf(soc_f);
        bool charging = (curr_ma < BATT_CHARGING_THRESH_MA);
        bool low_batt = (!charging) && ((soc_pct <= low_pct) || (s_filtered_v <= BATT_LOW_V_THRESH));

        taskENTER_CRITICAL(&s_batt_mux);
        s_remaining_mah = rem_mah;
        s_status.present = true;
        s_status.voltage_v = s_filtered_v;
        s_status.current_ma = curr_ma;
        s_status.power_mw = pwr_mw;
        s_status.soc_pct = soc_pct;
        s_status.charging = charging;
        s_status.low_battery = low_batt;
        taskEXIT_CRITICAL(&s_batt_mux);

        oled_hud_set_battery_state(true, soc_pct, s_filtered_v, charging, low_batt);

        /* Trigger low-battery OLED warning modal on transition or after cooldown */
        if (low_batt && (!was_low || (now_us - last_warn_us) >= BATT_WARN_COOLDOWN_US)) {
            char l1[48];
            char l2[32];
            int mv = (s_filtered_v > 0.0f) ? (int)lroundf(s_filtered_v * 1000.0f) : 0;
            unsigned v_whole = (unsigned)(mv / 1000) % 100U;
            unsigned v_frac = (unsigned)((mv % 1000) / 10);
            snprintf(l1, sizeof(l1), "Batt: %u%% (%u.%02uV)", (unsigned)soc_pct, v_whole, v_frac);
            snprintf(l2, sizeof(l2), "Please recharge 1S");
            oled_hud_show_warning(OLED_WARN_LOW_BATTERY, l1, l2, 4000);
            ESP_LOGW(TAG, "LOW BATTERY: %u%% (%.2fV, %.1fmA)", (unsigned)soc_pct, s_filtered_v, curr_ma);
            last_warn_us = now_us;
        }
        was_low = low_batt;
    }
}

esp_err_t battery_ina219_start(uint16_t capacity_mah, uint8_t low_pct)
{
    if (capacity_mah < 100U) {
        capacity_mah = 1000U;
    }
    if (low_pct < 5U || low_pct > 50U) {
        low_pct = 15U;
    }

    taskENTER_CRITICAL(&s_batt_mux);
    s_capacity_mah = capacity_mah;
    s_low_pct = low_pct;
    taskEXIT_CRITICAL(&s_batt_mux);

    i2c_master_bus_handle_t bus = smartbin_i2c_bus_get();
    if (bus == NULL) {
        ESP_LOGW(TAG, "Shared I2C bus unavailable; INA219 battery monitor disabled");
        return ESP_OK;
    }

    /* Give INA219 power rail a brief settle window, then probe with retries */
    uint16_t detected_addr = 0;
    esp_err_t probe_err = ESP_ERR_NOT_FOUND;
    for (int attempt = 0; attempt < 3; attempt++) {
        probe_err = i2c_master_probe(bus, CONFIG_SMARTBIN_INA219_I2C_ADDR, INA219_I2C_TIMEOUT_MS);
        if (probe_err == ESP_OK) {
            detected_addr = CONFIG_SMARTBIN_INA219_I2C_ADDR;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    if (detected_addr == 0) {
        /* Scan I2C_NUM_0 for diagnostics & auto-detect alternate INA219 addresses (0x40..0x4F) */
        ESP_LOGW(TAG, "INA219 not detected at 0x%02X (%s); scanning I2C_NUM_0 (SDA=%d, SCL=%d)...",
                 CONFIG_SMARTBIN_INA219_I2C_ADDR, esp_err_to_name(probe_err),
                 CONFIG_SMARTBIN_OLED_SDA_GPIO, CONFIG_SMARTBIN_OLED_SCL_GPIO);
        for (uint16_t addr = 0x08; addr <= 0x77; addr++) {
            if (i2c_master_probe(bus, addr, 30) == ESP_OK) {
                ESP_LOGI(TAG, "  I2C device found at 0x%02X", (unsigned)addr);
                if (detected_addr == 0 && addr >= 0x40 && addr <= 0x4F) {
                    detected_addr = addr;
                }
            }
        }
    }

    if (detected_addr == 0) {
        ESP_LOGW(TAG, "No INA219 found in 0x40..0x4F — battery SoC telemetry disabled");
        oled_hud_set_battery_state(false, 0, 0.0f, false, false);
        return ESP_OK;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = detected_addr,
        .scl_speed_hz = INA219_I2C_FREQ_HZ,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &dev_cfg, &s_ina_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_master_bus_add_device(INA219 0x%02X) failed: %s",
                 (unsigned)detected_addr, esp_err_to_name(err));
        return err;
    }

    uint16_t cal_val = ina219_compute_calibration((uint32_t)CONFIG_SMARTBIN_INA219_SHUNT_MOHM);
    err = ina219_write_reg(INA219_REG_CALIBRATION, cal_val);
    if (err == ESP_OK) {
        err = ina219_write_reg(INA219_REG_CONFIG, INA219_CFG_ACTIVE);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "INA219 @ 0x%02X register setup failed (%s) — disabling monitor",
                 (unsigned)detected_addr, esp_err_to_name(err));
        return ESP_OK;
    }

    /* Wait for first 4-sample averaged conversion (~5 ms) and seed SoC from OCV LUT */
    vTaskDelay(pdMS_TO_TICKS(10));
    float v_sum = 0.0f;
    float c_sum = 0.0f;
    float p_sum = 0.0f;
    int valid = 0;
    for (int i = 0; i < 4; i++) {
        float v = 0.0f, c = 0.0f, p = 0.0f;
        if (ina219_read_sample(&v, &c, &p) == ESP_OK) {
            v_sum += v;
            c_sum += c;
            p_sum += p;
            valid++;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }

    if (valid > 0) {
        s_filtered_v = v_sum / (float)valid;
        float init_curr = c_sum / (float)valid;
        float init_pwr = p_sum / (float)valid;
        float init_soc = ocv_to_soc_pct(s_filtered_v);
        s_remaining_mah = (init_soc / 100.0f) * (float)capacity_mah;

        uint8_t soc_pct = (uint8_t)lroundf(init_soc);
        bool charging = (init_curr < BATT_CHARGING_THRESH_MA);
        bool low_batt = (!charging) && ((soc_pct <= low_pct) || (s_filtered_v <= BATT_LOW_V_THRESH));

        taskENTER_CRITICAL(&s_batt_mux);
        s_status.present = true;
        s_status.voltage_v = s_filtered_v;
        s_status.current_ma = init_curr;
        s_status.power_mw = init_pwr;
        s_status.soc_pct = soc_pct;
        s_status.charging = charging;
        s_status.low_battery = low_batt;
        taskEXIT_CRITICAL(&s_batt_mux);

        oled_hud_set_battery_state(true, soc_pct, s_filtered_v, charging, low_batt);

        ESP_LOGI(TAG, "INA219 @ 0x%02X (R=%d mOhm, cal=%" PRIu16 ") | Init: %.2fV, %.1fmA, SoC=%u%% (%u mAh)",
                 (unsigned)detected_addr, CONFIG_SMARTBIN_INA219_SHUNT_MOHM,
                 cal_val, s_filtered_v, init_curr, (unsigned)soc_pct, (unsigned)capacity_mah);
    }

    BaseType_t ok = xTaskCreatePinnedToCore(battery_monitor_task, "batt_ina219", 3072, NULL, 2, NULL, 0);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "Failed to create battery_monitor_task");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void battery_ina219_get_status(battery_status_t *out)
{
    if (out == NULL) {
        return;
    }
    taskENTER_CRITICAL(&s_batt_mux);
    *out = s_status;
    taskEXIT_CRITICAL(&s_batt_mux);
}

void battery_ina219_update_config(uint16_t capacity_mah, uint8_t low_pct)
{
    if (capacity_mah < 100U || capacity_mah > 20000U) {
        return;
    }
    if (low_pct < 5U || low_pct > 50U) {
        return;
    }

    taskENTER_CRITICAL(&s_batt_mux);
    float prev_ratio = (s_capacity_mah > 0U) ? (s_remaining_mah / (float)s_capacity_mah) : 1.0f;
    s_capacity_mah = capacity_mah;
    s_low_pct = low_pct;
    s_remaining_mah = prev_ratio * (float)capacity_mah;
    taskEXIT_CRITICAL(&s_batt_mux);

    ESP_LOGI(TAG, "Updated battery config: capacity=%u mAh, low_threshold=%u%%",
             (unsigned)capacity_mah, (unsigned)low_pct);
}

void battery_ina219_power_down(void)
{
    if (s_ina_dev != NULL) {
        esp_err_t err = ina219_write_reg(INA219_REG_CONFIG, INA219_CFG_POWERDOWN);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "INA219 entered power-down mode (<15 uA)");
        }
    }
}

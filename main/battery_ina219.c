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
#define INA219_CFG_RESET        0x8000U
#define INA219_CFG_ACTIVE       ((0U << 13) | (3U << 11) | (0xAU << 7) | (0xAU << 3) | 0x7U)
#define INA219_CFG_POWERDOWN    (INA219_CFG_ACTIVE & ~0x7U)
#define INA219_CFG_VERIFY_MASK  0x3FFFU

#define INA219_I2C_FREQ_HZ          100000
#define INA219_I2C_FALLBACK_FREQ_HZ 50000
#define INA219_I2C_SCL_WAIT_US      2000
#define INA219_I2C_TIMEOUT_MS       200
#define INA219_I2C_LOCK_MS          500
#define INA219_POLL_INTERVAL_MS     1000
#define INA219_REPROBE_INTERVAL_MS  15000
#define INA219_ERR_RESET_THRESH     3
#define INA219_ERR_DETACH_THRESH    10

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
static uint16_t s_ina_addr = 0;
static uint32_t s_ina_freq_hz = INA219_I2C_FREQ_HZ;
static bool s_diag_scan_done = false;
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

static uint16_t s_capacity_mah = 2400;
static uint8_t s_low_pct = 15;
static uint16_t s_shunt_mohm = (CONFIG_SMARTBIN_INA219_SHUNT_MOHM > 0)
                                   ? (uint16_t)CONFIG_SMARTBIN_INA219_SHUNT_MOHM
                                   : 100U;
static float s_remaining_mah = 2400.0f;
static float s_filtered_v = 3.70f;
static bool s_soc_seeded = false;
static bool s_powering_down = false;

static bool ina219_is_powering_down(void)
{
    taskENTER_CRITICAL(&s_batt_mux);
    bool pd = s_powering_down;
    taskEXIT_CRITICAL(&s_batt_mux);
    return pd;
}

static esp_err_t ina219_write_reg(uint8_t reg, uint16_t val)
{
    if (!smartbin_i2c_lock(INA219_I2C_LOCK_MS)) {
        return ESP_ERR_TIMEOUT;
    }
    if (s_ina_dev == NULL) {
        smartbin_i2c_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t tx[3] = {
        reg,
        (uint8_t)((val >> 8) & 0xFFU),
        (uint8_t)(val & 0xFFU),
    };
    esp_err_t err = i2c_master_transmit(s_ina_dev, tx, sizeof(tx), INA219_I2C_TIMEOUT_MS);
    smartbin_i2c_unlock();
    return err;
}

static esp_err_t ina219_read_reg(uint8_t reg, uint16_t *out_val)
{
    if (out_val == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!smartbin_i2c_lock(INA219_I2C_LOCK_MS)) {
        return ESP_ERR_TIMEOUT;
    }
    if (s_ina_dev == NULL) {
        smartbin_i2c_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t rx[2] = {0, 0};
    esp_err_t err = i2c_master_transmit_receive(s_ina_dev, &reg, 1, rx, sizeof(rx), INA219_I2C_TIMEOUT_MS);
    smartbin_i2c_unlock();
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

static esp_err_t ina219_read_sample(float *out_vbat_v, float *out_curr_ma, float *out_pwr_mw, bool *out_overflow)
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

    float shunt_mv = (float)((int16_t)raw_shunt) * 0.01f;
    float bus_v = (float)(raw_bus >> 3) * 0.004f;
    bool ovf = ((raw_bus & 0x0001U) != 0U);
    if (out_overflow != NULL) {
        *out_overflow = ovf;
    }

    /* True battery terminal voltage: INA219 measures V_bus on VIN- */
    *out_vbat_v = bus_v + (shunt_mv / 1000.0f);

    if (ovf) {
        /* Math overflow (OVF=1): CURRENT/POWER registers are invalid; derive from shunt voltage */
        uint32_t shunt_mohm = (s_shunt_mohm >= 10U) ? (uint32_t)s_shunt_mohm : 100U;
        float fallback_curr_ma = (shunt_mv * 1000.0f) / (float)shunt_mohm;
        *out_curr_ma = fallback_curr_ma;
        *out_pwr_mw = fabsf(fallback_curr_ma) * (*out_vbat_v);
        return ESP_OK;
    }

    err = ina219_read_reg(INA219_REG_CURRENT, &raw_curr);
    if (err != ESP_OK) {
        return err;
    }
    err = ina219_read_reg(INA219_REG_POWER, &raw_pwr);
    if (err != ESP_OK) {
        return err;
    }

    *out_curr_ma = (float)((int16_t)raw_curr) * INA219_CURRENT_LSB_MA;
    *out_pwr_mw = (float)raw_pwr * INA219_POWER_LSB_MW;
    return ESP_OK;
}

static void ina219_detach_device(void)
{
    if (smartbin_i2c_lock(INA219_I2C_LOCK_MS)) {
        if (s_ina_dev != NULL) {
            esp_err_t rm_err = i2c_master_bus_rm_device(s_ina_dev);
            if (rm_err == ESP_OK) {
                s_ina_dev = NULL;
                s_ina_addr = 0;
            } else {
                ESP_LOGW(TAG, "i2c_master_bus_rm_device(INA219) failed: %s", esp_err_to_name(rm_err));
            }
        } else {
            s_ina_addr = 0;
        }
        smartbin_i2c_unlock();
    } else {
        ESP_LOGW(TAG, "ina219_detach_device: I2C lock timeout; retaining handle");
    }

    taskENTER_CRITICAL(&s_batt_mux);
    s_soc_seeded = false;
    s_status.present = false;
    s_status.voltage_v = 0.0f;
    s_status.current_ma = 0.0f;
    s_status.power_mw = 0.0f;
    s_status.soc_pct = 0;
    s_status.charging = false;
    s_status.low_battery = false;
    taskEXIT_CRITICAL(&s_batt_mux);

    oled_hud_set_battery_state(false, 0, 0.0f, false, false);
}

static esp_err_t ina219_configure_registers(uint16_t cal_val)
{
    esp_err_t err = ESP_FAIL;

    for (int attempt = 0; attempt < 3; attempt++) {
        /* 1. Soft-reset INA219 so internal state machine starts cleanly */
        err = ina219_write_reg(INA219_REG_CONFIG, INA219_CFG_RESET);
        if (err != ESP_OK) {
            (void)smartbin_i2c_bus_reset();
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(5));

        /* 2. Write active configuration and verify read-back */
        err = ina219_write_reg(INA219_REG_CONFIG, INA219_CFG_ACTIVE);
        if (err != ESP_OK) {
            (void)smartbin_i2c_bus_reset();
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        uint16_t rb_cfg = 0;
        err = ina219_read_reg(INA219_REG_CONFIG, &rb_cfg);
        if (err != ESP_OK || (rb_cfg & INA219_CFG_VERIFY_MASK) != (INA219_CFG_ACTIVE & INA219_CFG_VERIFY_MASK)) {
            ESP_LOGW(TAG, "INA219 @ 0x%02X CONFIG verify failed (err=%s, rb=0x%04X, exp=0x%04X)",
                     (unsigned)s_ina_addr, esp_err_to_name(err), (unsigned)rb_cfg, (unsigned)INA219_CFG_ACTIVE);
            err = (err == ESP_OK) ? ESP_ERR_INVALID_RESPONSE : err;
            (void)smartbin_i2c_bus_reset();
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        /* 3. Write calibration register and verify read-back */
        err = ina219_write_reg(INA219_REG_CALIBRATION, cal_val);
        if (err != ESP_OK) {
            (void)smartbin_i2c_bus_reset();
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        uint16_t rb_cal = 0;
        err = ina219_read_reg(INA219_REG_CALIBRATION, &rb_cal);
        if (err != ESP_OK || rb_cal != cal_val) {
            ESP_LOGW(TAG, "INA219 @ 0x%02X CAL verify failed (err=%s, rb=%" PRIu16 ", exp=%" PRIu16 ")",
                     (unsigned)s_ina_addr, esp_err_to_name(err), rb_cal, cal_val);
            err = (err == ESP_OK) ? ESP_ERR_INVALID_RESPONSE : err;
            (void)smartbin_i2c_bus_reset();
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        return ESP_OK;
    }

    return err;
}

static bool ina219_probe_and_init(bool allow_diag_scan)
{
    if (ina219_is_powering_down()) {
        return false;
    }

    i2c_master_bus_handle_t bus = smartbin_i2c_bus_get();
    if (bus == NULL) {
        return false;
    }

    /* 1. Targeted probe: configured address first (3 retries with settle backoff) */
    uint16_t detected_addr = 0;
    esp_err_t probe_err = ESP_ERR_NOT_FOUND;
    for (int attempt = 0; attempt < 3; attempt++) {
        if (ina219_is_powering_down()) {
            return false;
        }
        probe_err = smartbin_i2c_probe(CONFIG_SMARTBIN_INA219_I2C_ADDR, INA219_I2C_TIMEOUT_MS);
        if (probe_err == ESP_OK) {
            detected_addr = CONFIG_SMARTBIN_INA219_I2C_ADDR;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    /* 2. Targeted fallback: scan only valid INA219 address range 0x40..0x4F */
    if (detected_addr == 0) {
        for (uint16_t addr = 0x40; addr <= 0x4F; addr++) {
            if (ina219_is_powering_down()) {
                return false;
            }
            if (addr == CONFIG_SMARTBIN_INA219_I2C_ADDR) {
                continue;
            }
            if (smartbin_i2c_probe(addr, 50) == ESP_OK) {
                detected_addr = addr;
                ESP_LOGI(TAG, "INA219 auto-detected at alternate address 0x%02X", (unsigned)addr);
                break;
            }
        }
    }

    if (detected_addr == 0) {
        if (allow_diag_scan && !s_diag_scan_done) {
            ESP_LOGW(TAG, "INA219 not detected at 0x%02X (%s) or 0x40..0x4F",
                     CONFIG_SMARTBIN_INA219_I2C_ADDR, esp_err_to_name(probe_err));
            smartbin_i2c_diag_scan();
            s_diag_scan_done = true;
        }
        oled_hud_set_battery_state(false, 0, 0.0f, false, false);
        return false;
    }

    /* 3. Attach device and configure registers (try 100 kHz, then 50 kHz fallback) */
    const uint32_t speeds[2] = { INA219_I2C_FREQ_HZ, INA219_I2C_FALLBACK_FREQ_HZ };
    uint16_t cal_val = ina219_compute_calibration((uint32_t)s_shunt_mohm);
    esp_err_t setup_err = ESP_FAIL;

    for (size_t s = 0; s < 2; s++) {
        if (ina219_is_powering_down()) {
            return false;
        }

        i2c_device_config_t dev_cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = detected_addr,
            .scl_speed_hz = speeds[s],
            .scl_wait_us = INA219_I2C_SCL_WAIT_US,
        };

        esp_err_t add_err = ESP_ERR_TIMEOUT;
        if (smartbin_i2c_lock(INA219_I2C_LOCK_MS)) {
            if (s_ina_dev != NULL) {
                esp_err_t rm_err = i2c_master_bus_rm_device(s_ina_dev);
                if (rm_err == ESP_OK) {
                    s_ina_dev = NULL;
                    s_ina_addr = 0;
                } else {
                    ESP_LOGW(TAG, "i2c_master_bus_rm_device(INA219) failed: %s", esp_err_to_name(rm_err));
                    smartbin_i2c_unlock();
                    setup_err = rm_err;
                    continue;
                }
            }
            i2c_master_dev_handle_t new_dev = NULL;
            add_err = i2c_master_bus_add_device(bus, &dev_cfg, &new_dev);
            if (add_err == ESP_OK) {
                s_ina_dev = new_dev;
                s_ina_addr = detected_addr;
            }
            smartbin_i2c_unlock();
        }
        if (add_err != ESP_OK) {
            ESP_LOGE(TAG, "i2c_master_bus_add_device(INA219 0x%02X @ %" PRIu32 " Hz) failed: %s",
                     (unsigned)detected_addr, speeds[s], esp_err_to_name(add_err));
            setup_err = add_err;
            continue;
        }

        s_ina_freq_hz = speeds[s];
        setup_err = ina219_configure_registers(cal_val);
        if (setup_err == ESP_OK) {
            break;
        }

        ESP_LOGW(TAG, "INA219 @ 0x%02X setup failed at %" PRIu32 " Hz (%s)%s",
                 (unsigned)detected_addr, speeds[s], esp_err_to_name(setup_err),
                 (s == 0) ? " — retrying at 50 kHz" : "");
    }

    if (setup_err != ESP_OK) {
        ESP_LOGW(TAG, "INA219 @ 0x%02X setup failed (%s) — will retry in background every %d s",
                 (unsigned)detected_addr, esp_err_to_name(setup_err),
                 INA219_REPROBE_INTERVAL_MS / 1000);
        ina219_detach_device();
        return false;
    }

    /* 4. Wait for first 4-sample averaged conversion (~5 ms) and seed SoC from OCV LUT */
    vTaskDelay(pdMS_TO_TICKS(10));
    float v_sum = 0.0f;
    float c_sum = 0.0f;
    float p_sum = 0.0f;
    int valid = 0;
    for (int i = 0; i < 4; i++) {
        float v = 0.0f, c = 0.0f, p = 0.0f;
        if (ina219_read_sample(&v, &c, &p, NULL) == ESP_OK) {
            v_sum += v;
            c_sum += c;
            p_sum += p;
            valid++;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }

    if (valid > 0) {
        float init_v = v_sum / (float)valid;
        float init_curr = c_sum / (float)valid;
        float init_pwr = p_sum / (float)valid;
        float init_soc = ocv_to_soc_pct(init_v);
        uint8_t soc_pct = (uint8_t)lroundf(init_soc);
        bool charging = (init_curr < BATT_CHARGING_THRESH_MA);

        uint16_t capacity_mah;
        bool low_batt;
        taskENTER_CRITICAL(&s_batt_mux);
        capacity_mah = s_capacity_mah;
        uint8_t low_pct = s_low_pct;
        s_filtered_v = init_v;
        s_remaining_mah = (init_soc / 100.0f) * (float)capacity_mah;
        s_soc_seeded = true;
        low_batt = (!charging) && ((soc_pct <= low_pct) || (init_v <= BATT_LOW_V_THRESH));
        s_status.present = true;
        s_status.voltage_v = init_v;
        s_status.current_ma = init_curr;
        s_status.power_mw = init_pwr;
        s_status.soc_pct = soc_pct;
        s_status.charging = charging;
        s_status.low_battery = low_batt;
        taskEXIT_CRITICAL(&s_batt_mux);

        oled_hud_set_battery_state(true, soc_pct, init_v, charging, low_batt);

        ESP_LOGI(TAG, "INA219 @ 0x%02X (%" PRIu32 " Hz, R=%d mOhm, cal=%" PRIu16 ") | Init: %.2fV, %.1fmA, SoC=%u%% (%u mAh)",
                 (unsigned)detected_addr, s_ina_freq_hz, (unsigned)s_shunt_mohm,
                 cal_val, init_v, init_curr, (unsigned)soc_pct, (unsigned)capacity_mah);
    } else {
        taskENTER_CRITICAL(&s_batt_mux);
        s_soc_seeded = false;
        taskEXIT_CRITICAL(&s_batt_mux);
        ESP_LOGI(TAG, "INA219 @ 0x%02X configured (%" PRIu32 " Hz, cal=%" PRIu16 "); awaiting first sample",
                 (unsigned)detected_addr, s_ina_freq_hz, cal_val);
    }

    return true;
}

static void battery_monitor_task(void *arg)
{
    (void)arg;
    int64_t last_us = esp_timer_get_time();
    int64_t last_warn_us = -BATT_WARN_COOLDOWN_US;
    int64_t last_reprobe_us = last_us;
    int full_hold_count = 0;
    int consec_errors = 0;
    bool was_low = false;

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(INA219_POLL_INTERVAL_MS));
        if (ina219_is_powering_down()) {
            continue;
        }
        int64_t now_us = esp_timer_get_time();

        /* Periodic background re-probe if INA219 was absent at boot or detached after faults */
        if (!smartbin_i2c_lock(INA219_I2C_LOCK_MS)) {
            continue;
        }
        bool has_dev = (s_ina_dev != NULL);
        smartbin_i2c_unlock();

        if (!has_dev) {
            if ((now_us - last_reprobe_us) >= ((int64_t)INA219_REPROBE_INTERVAL_MS * 1000LL)) {
                last_reprobe_us = now_us;
                if (ina219_probe_and_init(false)) {
                    consec_errors = 0;
                    full_hold_count = 0;
                    was_low = false;
                    last_us = esp_timer_get_time();
                }
            }
            continue;
        }

        float vbat_v = 0.0f;
        float curr_ma = 0.0f;
        float pwr_mw = 0.0f;
        bool overflow = false;
        esp_err_t err = ina219_read_sample(&vbat_v, &curr_ma, &pwr_mw, &overflow);
        now_us = esp_timer_get_time();

        if (ina219_is_powering_down()) {
            continue;
        }

        if (err != ESP_OK) {
            consec_errors++;
            last_us = now_us;
            if (consec_errors == INA219_ERR_RESET_THRESH) {
                ESP_LOGW(TAG, "INA219 @ 0x%02X read failed %dx (%s) — resetting I2C bus & reconfiguring",
                         (unsigned)s_ina_addr, consec_errors, esp_err_to_name(err));
                (void)smartbin_i2c_bus_reset();
                uint16_t cal_val = ina219_compute_calibration((uint32_t)s_shunt_mohm);
                (void)ina219_configure_registers(cal_val);
            } else if (consec_errors >= INA219_ERR_DETACH_THRESH) {
                ESP_LOGW(TAG, "INA219 @ 0x%02X lost (%dx errors: %s) — detaching; will re-probe every %d s",
                         (unsigned)s_ina_addr, consec_errors, esp_err_to_name(err),
                         INA219_REPROBE_INTERVAL_MS / 1000);
                ina219_detach_device();
                consec_errors = 0;
                last_reprobe_us = now_us;
            }
            continue;
        }
        consec_errors = 0;

        float dt_h = (float)(now_us - last_us) / 3600000000.0f;
        last_us = now_us;
        if (dt_h < 0.0f || dt_h > 0.05f) {
            dt_h = (float)INA219_POLL_INTERVAL_MS / 3600000.0f;
        }

        /* Skip coulomb step on INA219 math overflow (OVF=1) to protect SoC */
        float delta_mah = overflow ? 0.0f : (curr_ma * dt_h);
        if (overflow) {
            ESP_LOGW(TAG, "INA219 math overflow (OVF=1); using shunt-derived %.1f mA and skipping coulomb step",
                     curr_ma);
        }

        uint8_t soc_pct;
        bool charging = (curr_ma < BATT_CHARGING_THRESH_MA);
        bool low_batt;
        float filtered_v_snap;

        taskENTER_CRITICAL(&s_batt_mux);
        uint16_t cap_mah = s_capacity_mah;
        uint8_t low_pct = s_low_pct;
        float rem_mah = s_remaining_mah;

        if (!s_soc_seeded) {
            /* Seed voltage filter and SoC from OCV on first valid sample after failed init reads */
            s_filtered_v = vbat_v;
            float init_soc = ocv_to_soc_pct(s_filtered_v);
            rem_mah = (init_soc / 100.0f) * (float)cap_mah;
            s_soc_seeded = true;
            full_hold_count = 0;
        } else {
            /* EMA smooth voltage to ignore transient SG90 servo / Wi-Fi TX sags */
            s_filtered_v = (BATT_EMA_ALPHA * vbat_v) + ((1.0f - BATT_EMA_ALPHA) * s_filtered_v);

            /* Coulomb counting integration: +curr_ma discharges, -curr_ma charges */
            rem_mah -= delta_mah;
            if (rem_mah > (float)cap_mah) {
                rem_mah = (float)cap_mah;
            } else if (rem_mah < 0.0f) {
                rem_mah = 0.0f;
            }

            /* Re-anchor at full charge only when current has tapered (|I| <= 50 mA) */
            if (s_filtered_v >= BATT_FULL_V_THRESH && fabsf(curr_ma) <= BATT_FULL_I_MAX_MA) {
                full_hold_count++;
                if (full_hold_count >= BATT_FULL_HOLD_SAMPLES) {
                    rem_mah = (float)cap_mah;
                    full_hold_count = BATT_FULL_HOLD_SAMPLES;
                }
            } else {
                full_hold_count = 0;
            }

            /* Deep discharge floor guard under light discharge load only (0 <= I <= 150 mA) */
            if (s_filtered_v <= BATT_EMPTY_V_THRESH && curr_ma >= 0.0f && curr_ma <= BATT_EMPTY_I_MAX_MA) {
                rem_mah = 0.0f;
            }
        }

        float soc_f = (cap_mah > 0U) ? ((rem_mah / (float)cap_mah) * 100.0f) : 0.0f;
        if (soc_f > 100.0f) {
            soc_f = 100.0f;
        } else if (soc_f < 0.0f) {
            soc_f = 0.0f;
        }
        soc_pct = (uint8_t)lroundf(soc_f);
        filtered_v_snap = s_filtered_v;
        low_batt = (!charging) && ((soc_pct <= low_pct) || (filtered_v_snap <= BATT_LOW_V_THRESH));

        s_remaining_mah = rem_mah;
        s_status.present = true;
        s_status.voltage_v = filtered_v_snap;
        s_status.current_ma = curr_ma;
        s_status.power_mw = pwr_mw;
        s_status.soc_pct = soc_pct;
        s_status.charging = charging;
        s_status.low_battery = low_batt;
        taskEXIT_CRITICAL(&s_batt_mux);

        oled_hud_set_battery_state(true, soc_pct, filtered_v_snap, charging, low_batt);

        /* Trigger low-battery OLED warning modal on transition or after cooldown */
        if (low_batt && (!was_low || (now_us - last_warn_us) >= BATT_WARN_COOLDOWN_US)) {
            char l1[48];
            char l2[32];
            int mv = (filtered_v_snap > 0.0f) ? (int)lroundf(filtered_v_snap * 1000.0f) : 0;
            unsigned v_whole = (unsigned)(mv / 1000) % 100U;
            unsigned v_frac = (unsigned)((mv % 1000) / 10);
            snprintf(l1, sizeof(l1), "Batt: %u%% (%u.%02uV)", (unsigned)soc_pct, v_whole, v_frac);
            snprintf(l2, sizeof(l2), "Please recharge 1S");
            oled_hud_show_warning(OLED_WARN_LOW_BATTERY, l1, l2, 4000);
            ESP_LOGW(TAG, "LOW BATTERY: %u%% (%.2fV, %.1fmA)", (unsigned)soc_pct, filtered_v_snap, curr_ma);
            last_warn_us = now_us;
        }
        was_low = low_batt;
    }
}

esp_err_t battery_ina219_start(uint16_t capacity_mah, uint8_t low_pct)
{
    if (capacity_mah < 100U || capacity_mah > 20000U) {
        capacity_mah = 2400U;
    }
    if (low_pct < 5U || low_pct > 50U) {
        low_pct = 15U;
    }

    taskENTER_CRITICAL(&s_batt_mux);
    s_capacity_mah = capacity_mah;
    s_low_pct = low_pct;
    s_remaining_mah = (float)capacity_mah;
    s_soc_seeded = false;
    s_powering_down = false;
    taskEXIT_CRITICAL(&s_batt_mux);

    i2c_master_bus_handle_t bus = smartbin_i2c_bus_get();
    if (bus == NULL) {
        ESP_LOGW(TAG, "Shared I2C bus unavailable; INA219 battery monitor disabled");
        return ESP_OK;
    }

    (void)ina219_probe_and_init(true);

    BaseType_t ok = xTaskCreatePinnedToCore(battery_monitor_task, "batt_ina219", 4096, NULL, 2, NULL, 0);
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

void battery_ina219_set_shunt_mohm(uint16_t shunt_mohm)
{
    if (shunt_mohm < 10U || shunt_mohm > 1000U) {
        shunt_mohm = 100U;
    }
    taskENTER_CRITICAL(&s_batt_mux);
    s_shunt_mohm = shunt_mohm;
    taskEXIT_CRITICAL(&s_batt_mux);
}

void battery_ina219_reset_full(void)
{
    taskENTER_CRITICAL(&s_batt_mux);
    s_remaining_mah = (float)s_capacity_mah;
    s_soc_seeded = true;
    s_status.soc_pct = 100;
    s_status.low_battery = false;
    bool present = s_status.present;
    float v = s_status.voltage_v;
    bool chg = s_status.charging;
    taskEXIT_CRITICAL(&s_batt_mux);

    if (present) {
        oled_hud_set_battery_state(true, 100, v, chg, false);
    }
    ESP_LOGI(TAG, "Battery coulomb counter reset to 100%% (%u mAh)", (unsigned)s_capacity_mah);
}

void battery_ina219_power_down(void)
{
    taskENTER_CRITICAL(&s_batt_mux);
    s_powering_down = true;
    taskEXIT_CRITICAL(&s_batt_mux);

    if (!smartbin_i2c_lock(INA219_I2C_LOCK_MS)) {
        ESP_LOGW(TAG, "battery_ina219_power_down: I2C lock timeout");
        return;
    }
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (s_ina_dev != NULL) {
        /* smartbin_i2c_lock is recursive, so ina219_write_reg safely re-locks */
        err = ina219_write_reg(INA219_REG_CONFIG, INA219_CFG_POWERDOWN);
    }
    smartbin_i2c_unlock();

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "INA219 entered power-down mode (<15 uA)");
    } else if (err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "INA219 power-down write failed: %s", esp_err_to_name(err));
    }
}

#ifndef BATTERY_INA219_H
#define BATTERY_INA219_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Thread-safe snapshot of 1S battery State of Charge & INA219 readings
 */
typedef struct {
    bool present;        /* true if INA219 ACKed on I2C_NUM_0 at init      */
    float voltage_v;     /* True battery terminal voltage (V_bus + V_shunt) */
    float current_ma;    /* +mA = discharging, -mA = charging               */
    float power_mw;      /* Instantaneous battery power in mW               */
    uint8_t soc_pct;     /* Estimated State of Charge (0..100%)             */
    bool charging;       /* true when current_ma < -25.0 mA                 */
    bool low_battery;    /* true when soc_pct <= low_pct or Vbat <= 3.30 V  */
} battery_status_t;

/**
 * @brief Initialize the INA219 sensor on the shared I2C_NUM_0 bus and start
 *        the Core 0 1 Hz hybrid OCV + coulomb-counting monitor task.
 *        Gracefully degrades (returns ESP_OK with present=false) if the sensor
 *        is not connected.
 *
 * @param capacity_mah Nominal 1S cell capacity in mAh (e.g., 2400 for INR18650-25R)
 * @param low_pct      Low-battery warning threshold in percent (e.g., 15)
 */
esp_err_t battery_ina219_start(uint16_t capacity_mah, uint8_t low_pct);

/**
 * @brief Copy the latest battery status snapshot (thread-safe).
 */
void battery_ina219_get_status(battery_status_t *out);

/**
 * @brief Dynamically update battery capacity (mAh) and low-battery threshold (%)
 *        from LAN / MQTT / BLE remote configuration.
 */
void battery_ina219_update_config(uint16_t capacity_mah, uint8_t low_pct);

/**
 * @brief Set INA219 shunt resistor value in mOhm (10..1000) prior to start.
 */
void battery_ina219_set_shunt_mohm(uint16_t shunt_mohm);

/**
 * @brief Reset coulomb counter SoC to 100% (call after charging cell to full).
 */
void battery_ina219_reset_full(void);

/**
 * @brief Put the INA219 into power-down mode (<15 uA) before ESP32-S3 Deep Sleep.
 */
void battery_ina219_power_down(void);

#ifdef __cplusplus
}
#endif

#endif /* BATTERY_INA219_H */

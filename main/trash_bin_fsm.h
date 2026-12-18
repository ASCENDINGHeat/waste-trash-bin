#ifndef TRASH_BIN_FSM_H
#define TRASH_BIN_FSM_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_sleep.h"
#include "app_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Start the Core 0 Smart Trash Bin Finite State Machine task,
 *        PIR GPIO 2 interrupt, and periodic ultrasonic check timer.
 *
 * @param wakeup_cause Deep sleep wakeup cause (if waking from RTC Deep Sleep)
 */
esp_err_t trash_bin_fsm_start(esp_sleep_wakeup_cause_t wakeup_cause);

/**
 * @brief Trigger an immediate ultrasonic fill-level measurement (e.g. from MQTT cmd)
 */
void trash_bin_fsm_trigger_measure_now(void);

/**
 * @brief Trigger a remote lid open cycle (e.g. from MQTT cmd)
 */
void trash_bin_fsm_trigger_remote_open(uint8_t hold_s);

/**
 * @brief Trigger a remote lid close through the FSM (updates OLED HUD & runs post-close measurement)
 */
void trash_bin_fsm_trigger_remote_close(void);

/**
 * @brief Trigger a live servo angle test (0..180 deg) serialized on the FSM task
 */
void trash_bin_fsm_trigger_servo_test(uint8_t angle);

/**
 * @brief Copy the latest telemetry snapshot produced by the FSM (thread-safe)
 *
 * @param[out] out_telem Destination telemetry struct
 * @return true if at least one measurement has been recorded, false otherwise
 */
bool trash_bin_fsm_get_latest_telemetry(smartbin_telemetry_t *out_telem);

/**
 * @brief Notify FSM that periodic interval or calibration was updated at runtime
 */
void trash_bin_fsm_reload_timer(uint32_t periodic_interval_s);

#ifdef __cplusplus
}
#endif

#endif /* TRASH_BIN_FSM_H */

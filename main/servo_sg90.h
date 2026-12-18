#ifndef SERVO_SG90_H
#define SERVO_SG90_H

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize LEDC 50 Hz PWM timer and channel on GPIO 21 for SG90 servo
 */
esp_err_t servo_sg90_init(uint8_t initial_closed_angle);

/**
 * @brief Open lid rapidly to the specified open angle (transit delay scales
 *        proportionally with travel angle, ~350 ms for 180 deg).
 */
esp_err_t servo_sg90_open_fast(uint8_t open_angle);

/**
 * @brief Update runtime soft-close speed preset (0=fast, 1=normal, 2=slow)
 *        and post-close mechanical settle delay (200..2000 ms).
 */
void servo_sg90_set_close_params(uint8_t speed_mode, uint16_t settle_delay_ms);

/**
 * @brief Live-test a target servo angle (moves to angle, holds briefly, then detaches PWM).
 */
esp_err_t servo_sg90_test_angle(uint8_t angle);

/**
 * @brief Smoothly ramp servo from current open angle back to normal closed angle,
 *        wait mechanical settle delay, and detach PWM pulses (ledc_stop)
 *        so the servo draws 0 mA idle current and causes no 5V noise.
 */
esp_err_t servo_sg90_close_soft_and_detach(uint8_t from_angle, uint8_t closed_angle);

#ifdef __cplusplus
}
#endif

#endif /* SERVO_SG90_H */

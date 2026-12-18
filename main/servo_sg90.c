#include "servo_sg90.h"
#include "power_mgr.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/ledc.h"
#include "esp_log.h"

static const char *TAG = "servo_sg90";

#define SERVO_LEDC_MODE       LEDC_LOW_SPEED_MODE
#define SERVO_LEDC_TIMER      LEDC_TIMER_0
#define SERVO_LEDC_CHANNEL    LEDC_CHANNEL_0
#define SERVO_PWM_FREQ_HZ     50
#define SERVO_DUTY_RES        LEDC_TIMER_14_BIT
#define SERVO_PERIOD_US       20000U
#define SERVO_MIN_PULSE_US           600U
#define SERVO_MAX_PULSE_US           2400U
#define SERVO_MAX_DEGREE             180U
#define SERVO_BOOT_ALIGN_MS          450U
#define SERVO_OPEN_FULL_SWEEP_MS     350U
#define SERVO_OPEN_MIN_MS            150U
#define SERVO_CLOSE_STEP_MS          20U
#define SERVO_CLOSE_FULL_SWEEP_STEPS 50
#define SERVO_CLOSE_MIN_STEPS        10

static uint8_t s_last_angle = 0;
static volatile uint8_t s_close_speed = 1; /* 0=fast, 1=normal, 2=slow */
static volatile uint16_t s_settle_delay_ms = 400;

static uint8_t clamp_angle(uint8_t angle)
{
    return (angle > SERVO_MAX_DEGREE) ? (uint8_t)SERVO_MAX_DEGREE : angle;
}

static uint32_t angle_to_duty(uint8_t angle)
{
    angle = clamp_angle(angle);
    uint32_t pulse_us = SERVO_MIN_PULSE_US +
                        ((uint32_t)angle * (SERVO_MAX_PULSE_US - SERVO_MIN_PULSE_US)) / SERVO_MAX_DEGREE;
    uint32_t max_duty = (1U << SERVO_DUTY_RES);
    return (pulse_us * max_duty) / SERVO_PERIOD_US;
}

static uint32_t compute_open_delay_ms(uint8_t from_angle, uint8_t to_angle)
{
    uint32_t delta = (to_angle > from_angle)
                         ? (uint32_t)(to_angle - from_angle)
                         : (uint32_t)(from_angle - to_angle);
    uint32_t delay_ms = (delta * SERVO_OPEN_FULL_SWEEP_MS + SERVO_MAX_DEGREE - 1U) / SERVO_MAX_DEGREE;
    return (delay_ms < SERVO_OPEN_MIN_MS) ? SERVO_OPEN_MIN_MS : delay_ms;
}

static esp_err_t servo_set_angle_raw(uint8_t angle)
{
    uint32_t duty = angle_to_duty(angle);
    esp_err_t err = ledc_set_duty(SERVO_LEDC_MODE, SERVO_LEDC_CHANNEL, duty);
    if (err == ESP_OK) {
        err = ledc_update_duty(SERVO_LEDC_MODE, SERVO_LEDC_CHANNEL);
    }
    return err;
}

esp_err_t servo_sg90_init(uint8_t initial_closed_angle)
{
    initial_closed_angle = clamp_angle(initial_closed_angle);
    power_mgr_set_5v_rail(true);

    ledc_timer_config_t timer_conf = {
        .speed_mode       = SERVO_LEDC_MODE,
        .duty_resolution  = SERVO_DUTY_RES,
        .timer_num        = SERVO_LEDC_TIMER,
        .freq_hz          = SERVO_PWM_FREQ_HZ,
        .clk_cfg          = LEDC_USE_XTAL_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer_conf));

    ledc_channel_config_t ch_conf = {
        .gpio_num   = CONFIG_SMARTBIN_SERVO_GPIO,
        .speed_mode = SERVO_LEDC_MODE,
        .channel    = SERVO_LEDC_CHANNEL,
        .intr_type  = LEDC_INTR_DISABLE,
        .timer_sel  = SERVO_LEDC_TIMER,
        .duty       = angle_to_duty(initial_closed_angle),
        .hpoint     = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&ch_conf));

    /* Hold closed position briefly to align horn on boot (450 ms covers full 180 deg sweep), then detach PWM */
    vTaskDelay(pdMS_TO_TICKS(SERVO_BOOT_ALIGN_MS));
    ledc_stop(SERVO_LEDC_MODE, SERVO_LEDC_CHANNEL, 0);
    s_last_angle = initial_closed_angle;

    ESP_LOGI(TAG, "SG90 initialized on GPIO %d (closed=%u deg, PWM auto-detached)",
             CONFIG_SMARTBIN_SERVO_GPIO, initial_closed_angle);
    return ESP_OK;
}

esp_err_t servo_sg90_open_fast(uint8_t open_angle)
{
    open_angle = clamp_angle(open_angle);
    uint32_t delay_ms = compute_open_delay_ms(s_last_angle, open_angle);

    power_mgr_set_5v_rail(true);
    ESP_LOGI(TAG, "Opening lid fast %u deg -> %u deg (%lu ms)",
             s_last_angle, open_angle, (unsigned long)delay_ms);
    esp_err_t err = servo_set_angle_raw(open_angle);
    vTaskDelay(pdMS_TO_TICKS(delay_ms));
    s_last_angle = open_angle;
    return err;
}

void servo_sg90_set_close_params(uint8_t speed_mode, uint16_t settle_delay_ms)
{
    if (speed_mode > 2U) {
        speed_mode = 1U;
    }
    if (settle_delay_ms < 200U) {
        settle_delay_ms = 200U;
    } else if (settle_delay_ms > 2000U) {
        settle_delay_ms = 2000U;
    }
    s_close_speed = speed_mode;
    s_settle_delay_ms = settle_delay_ms;
}

esp_err_t servo_sg90_test_angle(uint8_t angle)
{
    angle = clamp_angle(angle);
    uint32_t delay_ms = compute_open_delay_ms(s_last_angle, angle);
    if (delay_ms < 450U) {
        delay_ms = 450U;
    }

    power_mgr_set_5v_rail(true);
    ESP_LOGI(TAG, "Testing servo angle %u deg (%lu ms)", angle, (unsigned long)delay_ms);
    esp_err_t err = servo_set_angle_raw(angle);
    vTaskDelay(pdMS_TO_TICKS(delay_ms));
    ledc_stop(SERVO_LEDC_MODE, SERVO_LEDC_CHANNEL, 0);
    s_last_angle = angle;
    return err;
}

esp_err_t servo_sg90_close_soft_and_detach(uint8_t from_angle, uint8_t closed_angle)
{
    from_angle = clamp_angle(from_angle);
    closed_angle = clamp_angle(closed_angle);

    uint8_t speed = s_close_speed;
    uint16_t settle_ms = s_settle_delay_ms;
    int full_sweep_steps = SERVO_CLOSE_FULL_SWEEP_STEPS; /* normal: 50 steps * 20ms = 1000ms */
    if (speed == 0U) {
        full_sweep_steps = 25; /* fast: ~500ms */
    } else if (speed == 2U) {
        full_sweep_steps = 90; /* slow: ~1800ms */
    }

    int32_t delta = (from_angle > closed_angle)
                        ? ((int32_t)from_angle - (int32_t)closed_angle)
                        : ((int32_t)closed_angle - (int32_t)from_angle);
    int steps = (int)((delta * full_sweep_steps + (int32_t)SERVO_MAX_DEGREE - 1) /
                      (int32_t)SERVO_MAX_DEGREE);
    if (steps < SERVO_CLOSE_MIN_STEPS) {
        steps = SERVO_CLOSE_MIN_STEPS;
    }

    ESP_LOGI(TAG, "Soft-closing lid %u deg -> %u deg (%d steps, %lu ms, settle=%u ms)",
             from_angle, closed_angle, steps, (unsigned long)(steps * SERVO_CLOSE_STEP_MS),
             (unsigned)settle_ms);

    for (int i = 1; i <= steps; i++) {
        int32_t interp = (int32_t)from_angle +
                         (((int32_t)closed_angle - (int32_t)from_angle) * i) / steps;
        servo_set_angle_raw((uint8_t)interp);
        vTaskDelay(pdMS_TO_TICKS(SERVO_CLOSE_STEP_MS));
    }

    /* Mechanical settling delay before ultrasonic sensor fires */
    vTaskDelay(pdMS_TO_TICKS(settle_ms));

    /* Auto-detach PWM pulses to eliminate stall current and 5V rail noise */
    esp_err_t err = ledc_stop(SERVO_LEDC_MODE, SERVO_LEDC_CHANNEL, 0);
    s_last_angle = closed_angle;
    ESP_LOGI(TAG, "Lid returned to normal state; servo PWM detached");
    return err;
}

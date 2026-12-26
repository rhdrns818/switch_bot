#include "servo_control.h"

uint32_t servo_angle_to_duty(int angle) {
    // 1. 경계값 클램핑 (방어적 프로그래밍: 기구물 파손 방지)
    if (angle < SERVO_MIN_ANGLE) {
        angle = SERVO_MIN_ANGLE;
    } else if (angle > SERVO_MAX_ANGLE) {
        angle = SERVO_MAX_ANGLE;
    }

    // 2. 각도 -> 펄스 폭(us) 변환 (정수 오버플로우 방지를 위해 uint32_t 연산)
    uint32_t pulse_us = SERVO_MIN_PULSE_US +
        ((uint32_t)angle * (SERVO_MAX_PULSE_US - SERVO_MIN_PULSE_US)) / SERVO_MAX_ANGLE;

    // 3. 펄스 폭(us) -> 14-bit 듀티비 변환
    uint32_t duty = (pulse_us * SERVO_MAX_DUTY) / SERVO_PERIOD_US;

    return duty;
}

int servo_ramp_angle(int from, int to, int step, int steps) {
    if (steps <= 0 || step >= steps) {
        return to;
    }
    return from + (to - from) * step / steps;
}

#ifdef ESP_PLATFORM
#include "driver/ledc.h"
#include "driver/gpio.h"

#define SERVO_LEDC_MODE       LEDC_LOW_SPEED_MODE
#define SERVO_LEDC_TIMER      LEDC_TIMER_0
#define SERVO_LEDC_CHANNEL    LEDC_CHANNEL_0
#define SERVO_LEDC_FREQ_HZ    50
#define SERVO_LEDC_RESOLUTION LEDC_TIMER_14_BIT



esp_err_t servo_init(int gpio_num) {
    // 1. LEDC 타이머 설정 (50Hz, 14-bit)
    ledc_timer_config_t timer_conf = {
        .speed_mode       = SERVO_LEDC_MODE,
        .duty_resolution  = SERVO_LEDC_RESOLUTION,
        .timer_num        = SERVO_LEDC_TIMER,
        .freq_hz          = SERVO_LEDC_FREQ_HZ,
        .clk_cfg          = LEDC_AUTO_CLK
    };
    esp_err_t err = ledc_timer_config(&timer_conf);
    if (err != ESP_OK) {
        return err;
    }

    // 2. LEDC 채널 및 GPIO 핀 설정
    ledc_channel_config_t ch_conf = {
        .gpio_num       = gpio_num,
        .speed_mode     = SERVO_LEDC_MODE,
        .channel        = SERVO_LEDC_CHANNEL,
        .intr_type      = LEDC_INTR_DISABLE,
        .timer_sel      = SERVO_LEDC_TIMER,
        .duty           = 0,
        .hpoint         = 0
    };
    err = ledc_channel_config(&ch_conf);
    if (err != ESP_OK) {
        return err;
    }

    // 3. Light Sleep 중에는 모든 GPIO가 분리(floating)되어(CONFIG_PM_SLP_DISABLE_GPIO)
    //    신호선 잡음을 서보가 각도 명령으로 읽고 제멋대로 움직인다.
    //    잠든 동안에는 이 핀을 풀다운 입력으로 두어 LOW로 고정한다.
    err = gpio_sleep_set_direction(gpio_num, GPIO_MODE_INPUT);
    if (err != ESP_OK) {
        return err;
    }
    return gpio_sleep_set_pull_mode(gpio_num, GPIO_PULLDOWN_ONLY);
}

esp_err_t servo_set_angle(int angle) {
    uint32_t duty = servo_angle_to_duty(angle);
    esp_err_t err = ledc_set_duty(SERVO_LEDC_MODE, SERVO_LEDC_CHANNEL, duty);
    if (err != ESP_OK) {
        return err;
    }
    return ledc_update_duty(SERVO_LEDC_MODE, SERVO_LEDC_CHANNEL);
}

esp_err_t servo_release(void) {
    esp_err_t err = ledc_set_duty(SERVO_LEDC_MODE, SERVO_LEDC_CHANNEL, 0);
    if (err != ESP_OK) {
        return err;
    }
    return ledc_update_duty(SERVO_LEDC_MODE, SERVO_LEDC_CHANNEL);
}
#endif // ESP_PLATFORM

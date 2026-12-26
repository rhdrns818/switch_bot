#ifndef SERVO_CONTROL_H
#define SERVO_CONTROL_H

#include <stdint.h>
#ifdef ESP_PLATFORM
#include "esp_err.h"
#endif

#define SERVO_MIN_ANGLE       0
#define SERVO_MAX_ANGLE       180
#define SERVO_MIN_PULSE_US    500     // 0도일 때 펄스 폭 (0.5ms)
#define SERVO_MAX_PULSE_US    2500    // 180도일 때 펄스 폭 (2.5ms)
#define SERVO_PERIOD_US       20000   // 50Hz 주기 (20ms)
#define SERVO_MAX_DUTY        (1U << 14) // LEDC 14-bit 해상도 (16384)

// 순수 연산 함수 (단위 테스트 대상)
uint32_t servo_angle_to_duty(int angle);

// from에서 to까지 steps단계로 나눠 움직일 때 step번째(1부터) 각도
int servo_ramp_angle(int from, int to, int step, int steps);

#ifdef ESP_PLATFORM
// 하드웨어 제어 함수 (LEDC 연동)
esp_err_t servo_init(int gpio_num);
esp_err_t servo_set_angle(int angle);
// PWM 출력을 멈춰 서보 유지 전류를 없앰 (다음 servo_set_angle에서 다시 출력)
esp_err_t servo_release(void);
#endif // ESP_PLATFORM

#endif // SERVO_CONTROL_H

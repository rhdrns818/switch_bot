#include "switch_task.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_system.h"

#include "servo_control.h"

#define SERVO_GPIO         4
#define SERVO_ANGLE_REST   CONFIG_SWITCHBOT_REST_ANGLE
#define SERVO_ANGLE_PRESS  CONFIG_SWITCHBOT_PRESS_ANGLE
#define SERVO_MOVE_TIME_MS CONFIG_SWITCHBOT_MOVE_TIME_MS
#define SERVO_QUEUE_LEN    4

#if CONFIG_SWITCHBOT_PRESS_ON_TRUE
#define PRESS_MODE       PRESS_ON_TRUE
#elif CONFIG_SWITCHBOT_PRESS_ON_FALSE
#define PRESS_MODE       PRESS_ON_FALSE
#else
#define PRESS_MODE       PRESS_ON_BOTH
#endif

static const char *TAG = "SWITCH_TASK";
static QueueHandle_t servo_queue = NULL;
static esp_pm_lock_handle_t servo_pm_lock = NULL;
static switch_done_cb_t done_cb = NULL;

// 지정 각도로 이동하고 도달할 때까지 대기
static esp_err_t servo_move(int angle) {
    esp_err_t err = servo_set_angle(angle);
    if (err == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(SERVO_MOVE_TIME_MS));
    }
    return err;
}

// 하드웨어 제어 태스크: 큐에서 대기하다가 명령이 오면 누르고 대기 각도로 복귀
static void servo_task(void *arg) {
    switch_command_t cmd;

    // 전압 부족으로 재부팅된 직후 서보를 움직이면 전압이 다시 떨어져 재부팅이 반복된다.
    // 스스로 재시작한 경우(ESP_RST_SW)에는 이미 대기 위치에 있으므로 움직일 필요가 없다.
    esp_reset_reason_t reason = esp_reset_reason();
    if (reason == ESP_RST_BROWNOUT || reason == ESP_RST_SW) {
        ESP_LOGW(TAG, "초기 위치 정렬 생략 (재부팅 원인: %d)", reason);
    } else {
        // LEDC PWM은 APB 클럭 변경과 Light Sleep의 영향을 받으므로 서보가 움직이는 동안 막아 둔다
        esp_pm_lock_acquire(servo_pm_lock);
        if (servo_move(SERVO_ANGLE_REST) != ESP_OK) {
            ESP_LOGE(TAG, "서보모터 초기 위치 정렬 실패");
        }
        servo_release();
        esp_pm_lock_release(servo_pm_lock);
    }

    while (true) {
        xQueueReceive(servo_queue, &cmd, portMAX_DELAY);

        esp_pm_lock_acquire(servo_pm_lock);
        esp_err_t press_err = servo_move(SERVO_ANGLE_PRESS);
        esp_err_t rest_err = servo_move(SERVO_ANGLE_REST);  // 누르기에 실패해도 복귀는 시도
        servo_release();
        esp_pm_lock_release(servo_pm_lock);

        if (press_err == ESP_OK && rest_err == ESP_OK) {
            ESP_LOGI(TAG, "[제어] 스위치 %s 완료 (%d도 타격 후 복귀)",
                     (cmd == CMD_ON) ? "ON" : "OFF", SERVO_ANGLE_PRESS);
            done_cb(cmd);
        } else {
            ESP_LOGE(TAG, "서보모터 제어 실패 (누름: %s, 복귀: %s)",
                     esp_err_to_name(press_err), esp_err_to_name(rest_err));
        }
    }
}

esp_err_t switch_task_start(switch_done_cb_t cb) {
    if (cb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    done_cb = cb;

    esp_err_t err = servo_init(SERVO_GPIO);
    if (err != ESP_OK) {
        return err;
    }
    err = esp_pm_lock_create(ESP_PM_APB_FREQ_MAX, 0, "servo", &servo_pm_lock);
    if (err != ESP_OK) {
        return err;
    }
    servo_queue = xQueueCreate(SERVO_QUEUE_LEN, sizeof(switch_command_t));
    if (servo_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(servo_task, "servo_task", 3072, NULL, 5, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void switch_task_submit(switch_command_t cmd) {
    if (!switch_should_press(PRESS_MODE, cmd)) {
        ESP_LOGI(TAG, "이 기기가 담당하지 않는 명령 -> 무시");
    } else if (xQueueSend(servo_queue, &cmd, 0) != pdTRUE) {
        // 호출한 쪽(MQTT 태스크)은 서보 동작을 기다리지 않는다
        ESP_LOGW(TAG, "서보 명령 큐가 가득 참 -> 폐기(Drop)");
    }
}

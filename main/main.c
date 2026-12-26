#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "mqtt_client.h"

#include "switch_parser.h"
#include "servo_control.h"
#include "recovery.h"
#include "secrets.h"  // WIFI_SSID, WIFI_PASS, MQTT_BROKER

// 네트워크 및 하드웨어 설정
#define TOPIC_SUB_SET    "robot/switch/set"
#define TOPIC_PUB_GET    "robot/switch/get"

#define SERVO_GPIO       4
#define SERVO_ANGLE_REST   CONFIG_SWITCHBOT_REST_ANGLE
#define SERVO_ANGLE_PRESS  CONFIG_SWITCHBOT_PRESS_ANGLE
#define SERVO_MOVE_TIME_MS CONFIG_SWITCHBOT_MOVE_TIME_MS
#define SERVO_QUEUE_LEN    4

#define OFFLINE_CHECK_S    30
#define OFFLINE_RESTART_S  (CONFIG_SWITCHBOT_OFFLINE_RESTART_MIN * 60)

#if CONFIG_SWITCHBOT_PRESS_ON_TRUE
#define PRESS_MODE       PRESS_ON_TRUE
#elif CONFIG_SWITCHBOT_PRESS_ON_FALSE
#define PRESS_MODE       PRESS_ON_FALSE
#else
#define PRESS_MODE       PRESS_ON_BOTH
#endif

static const char *TAG = "SWITCH_BOT";
static esp_mqtt_client_handle_t mqtt_client = NULL;
static QueueHandle_t servo_queue = NULL;
static esp_pm_lock_handle_t servo_pm_lock = NULL;
static volatile bool mqtt_connected = false;

// 지정 각도로 이동하고 도달할 때까지 대기
static esp_err_t servo_move(int angle) {
    esp_err_t err = servo_set_angle(angle);
    if (err == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(SERVO_MOVE_TIME_MS));
    }
    return err;
}

// 하드웨어 제어 태스크: 큐에서 대기하다가 명령이 오면 누르고 0도로 복귀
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
            const char *state = (cmd == CMD_ON) ? "true" : "false";
            ESP_LOGI(TAG, "[제어] 스위치 %s 완료 (%d도 타격 후 복귀)", state, SERVO_ANGLE_PRESS);
            esp_mqtt_client_publish(mqtt_client, TOPIC_PUB_GET, state, 0, 0, 0);
        } else {
            ESP_LOGE(TAG, "서보모터 제어 실패 (누름: %s, 복귀: %s)",
                     esp_err_to_name(press_err), esp_err_to_name(rest_err));
        }
    }
}

// MQTT 이벤트 핸들러
static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            mqtt_connected = true;
            ESP_LOGI(TAG, "MQTT 브로커 접속 성공! 토픽 구독: %s", TOPIC_SUB_SET);
            esp_mqtt_client_subscribe(mqtt_client, TOPIC_SUB_SET, 0);
            break;

        case MQTT_EVENT_DATA: {
            ESP_LOGI(TAG, "메시지 수신: 토픽=%.*s, 데이터=%.*s",
                     event->topic_len, event->topic, event->data_len, event->data);

            // 검증된 파서 모듈로 명령 분석
            switch_command_t cmd = parse_mqtt_command(
                event->topic, (size_t)event->topic_len,
                event->data, (size_t)event->data_len
            );

            if (cmd < 0) {
                ESP_LOGW(TAG, "유효하지 않은 명령 수신 (에러 코드: %d) -> 폐기(Drop)", cmd);
            } else if (!switch_should_press(PRESS_MODE, cmd)) {
                ESP_LOGI(TAG, "이 기기가 담당하지 않는 명령 -> 무시");
            } else if (xQueueSend(servo_queue, &cmd, 0) != pdTRUE) {
                // MQTT 태스크는 서보 동작을 기다리지 않는다
                ESP_LOGW(TAG, "서보 명령 큐가 가득 참 -> 폐기(Drop)");
            }
            break;
        }

        case MQTT_EVENT_DISCONNECTED:
            mqtt_connected = false;
            ESP_LOGW(TAG, "MQTT 브로커 연결 끊김");
            break;

        default:
            break;
    }
}

// Wi-Fi 이벤트 핸들러
static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data) {
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        ESP_LOGW(TAG, "Wi-Fi 연결 끊김. 재연결 시도 중...");
        esp_wifi_connect();
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG, "Wi-Fi 연결 성공! IP: " IPSTR, IP2STR(&event->ip_info.ip));

        if (mqtt_client != NULL) {
            esp_mqtt_client_start(mqtt_client);
        }
    }
}

// 오랫동안 브로커에 접속하지 못하면 재시작해 네트워크 상태를 초기화한다
static void offline_check(void *arg) {
    static uint32_t offline_s = 0;
    if (recovery_offline_tick(mqtt_connected, OFFLINE_CHECK_S, OFFLINE_RESTART_S, &offline_s)) {
        ESP_LOGE(TAG, "%lu초 동안 브로커에 접속하지 못해 재시작", (unsigned long)offline_s);
        esp_restart();
    }
}

void app_main(void) {
    // 1. NVS 초기화
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // 2. 서보모터 초기화 및 제어 태스크 시작 (태스크가 초기 위치로 정렬)
    ESP_ERROR_CHECK(servo_init(SERVO_GPIO));
    ESP_ERROR_CHECK(esp_pm_lock_create(ESP_PM_APB_FREQ_MAX, 0, "servo", &servo_pm_lock));
    servo_queue = xQueueCreate(SERVO_QUEUE_LEN, sizeof(switch_command_t));
    ESP_ERROR_CHECK(servo_queue != NULL ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(servo_task, "servo_task", 3072, NULL, 5, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);

    const esp_timer_create_args_t offline_timer_args = {
        .callback = offline_check,
        .name = "offline_check",
    };
    esp_timer_handle_t offline_timer = NULL;
    ESP_ERROR_CHECK(esp_timer_create(&offline_timer_args, &offline_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(offline_timer, OFFLINE_CHECK_S * 1000000ULL));

    // 3. 네트워크 인터페이스 및 이벤트 루프 초기화
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    // 4. MQTT 클라이언트 사전 초기화 (Wi-Fi 연결 직후 안전하게 시작하기 위함)
    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = MQTT_BROKER,
    };
    mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    esp_mqtt_client_register_event(mqtt_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);

    // 5. Wi-Fi 설정 및 시작
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL));

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = WIFI_SSID,
            .password = WIFI_PASS,
        },
    };
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    // 6. 절전: Wi-Fi 연결은 유지하고 유휴 시간에는 모뎀과 CPU를 재운다
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_MIN_MODEM));
    esp_pm_config_t pm_cfg = {
        .max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
        .min_freq_mhz = CONFIG_XTAL_FREQ,
#if CONFIG_SWITCHBOT_LIGHT_SLEEP
        .light_sleep_enable = true,
#else
        .light_sleep_enable = false,
#endif
    };
    ESP_ERROR_CHECK(esp_pm_configure(&pm_cfg));
}

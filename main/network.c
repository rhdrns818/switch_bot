#include "network.h"

#include <stdbool.h>
#include <stdio.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "mqtt_client.h"

#include "recovery.h"
#include "switch_task.h"
#include "secrets.h"  // WIFI_SSID, WIFI_PASS, MQTT_BROKER

#define TOPIC_SUB_SET      "robot/switch/set"
#define TOPIC_PUB_GET      "robot/switch/get"
#define TOPIC_PUB_STATUS   "robot/switch/status"

#define OFFLINE_CHECK_S    30
#define OFFLINE_RESTART_S  (CONFIG_SWITCHBOT_OFFLINE_RESTART_MIN * 60)

static const char *TAG = "NETWORK";
static esp_mqtt_client_handle_t mqtt_client = NULL;
static volatile bool mqtt_connected = false;

static const char *reset_reason_name(esp_reset_reason_t reason) {
    switch (reason) {
        case ESP_RST_POWERON:  return "poweron";
        case ESP_RST_BROWNOUT: return "brownout";
        case ESP_RST_SW:       return "software";
        case ESP_RST_PANIC:    return "panic";
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT:      return "watchdog";
        case ESP_RST_USB:      return "usb";
        default:               return "other";
    }
}

// 접속할 때마다 마지막 재부팅 원인과 켜진 뒤 지난 시간을 알린다.
// uptime_s가 작으면 재부팅, 크면 재부팅 없이 네트워크만 끊겼다 붙은 것이다.
// 나중에 구독해도 마지막 값을 볼 수 있게 retain으로 남긴다.
static void publish_status(void) {
    esp_reset_reason_t reason = esp_reset_reason();
    char payload[80];
    snprintf(payload, sizeof(payload), "{\"reset\":\"%s\",\"code\":%d,\"uptime_s\":%lld}",
             reset_reason_name(reason), (int)reason,
             (long long)(esp_timer_get_time() / 1000000));
    esp_mqtt_client_publish(mqtt_client, TOPIC_PUB_STATUS, payload, 0, 0, 1);
}

// MQTT 이벤트 핸들러
static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            mqtt_connected = true;
            ESP_LOGI(TAG, "MQTT 브로커 접속 성공! 토픽 구독: %s", TOPIC_SUB_SET);
            esp_mqtt_client_subscribe(mqtt_client, TOPIC_SUB_SET, 0);
            publish_status();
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
            } else {
                switch_task_submit(cmd);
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

void network_publish_state(switch_command_t cmd) {
    const char *state = (cmd == CMD_ON) ? "true" : "false";
    esp_mqtt_client_publish(mqtt_client, TOPIC_PUB_GET, state, 0, 0, 0);
}

void network_start(void) {
    // 1. 네트워크 인터페이스 및 이벤트 루프 초기화
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    // 2. MQTT 클라이언트 사전 초기화 (Wi-Fi 연결 직후 안전하게 시작하기 위함)
    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = MQTT_BROKER,
    };
    mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    esp_mqtt_client_register_event(mqtt_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);

    // 3. Wi-Fi 설정 및 시작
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
    // Wi-Fi 연결은 유지하고 유휴 시간에는 모뎀을 재운다 (Modem Sleep)
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_MIN_MODEM));

    // 4. 오프라인 감시 시작
    const esp_timer_create_args_t offline_timer_args = {
        .callback = offline_check,
        .name = "offline_check",
    };
    esp_timer_handle_t offline_timer = NULL;
    ESP_ERROR_CHECK(esp_timer_create(&offline_timer_args, &offline_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(offline_timer, OFFLINE_CHECK_S * 1000000ULL));
}

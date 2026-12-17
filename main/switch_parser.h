#ifndef SWITCH_PARSER_H
#define SWITCH_PARSER_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    CMD_ERROR_NULL = -2,
    CMD_ERROR_INVALID = -1,
    CMD_OFF = 0,
    CMD_ON = 1
} switch_command_t;

// 이 기기가 어떤 명령에 스위치를 누를지 (좌/우 2대 구성)
typedef enum {
    PRESS_ON_BOTH = 0,  // ON/OFF 모두 (1대 벤치 테스트)
    PRESS_ON_TRUE,      // ON 명령만
    PRESS_ON_FALSE      // OFF 명령만
} press_mode_t;

// 수신된 MQTT 토픽과 페이로드를 분석하여 스위치 명령 반환
switch_command_t parse_mqtt_command(const char* topic, size_t topic_len, const char* payload, size_t payload_len);

// 해당 명령에 이 기기가 눌러야 하는지 판단 (오류 명령은 항상 false)
bool switch_should_press(press_mode_t mode, switch_command_t cmd);

#endif // SWITCH_PARSER_H

#ifndef NETWORK_H
#define NETWORK_H

#include "switch_parser.h"

// Wi-Fi와 MQTT 연결을 시작한다. 끊기면 스스로 재접속하고, 오래 끊기면 재시작한다.
// 받은 명령은 switch_task_submit()으로 전달하므로 switch_task_start() 뒤에 호출한다.
void network_start(void);

// 스위치 상태를 MQTT로 알린다
void network_publish_state(switch_command_t cmd);

#endif // NETWORK_H

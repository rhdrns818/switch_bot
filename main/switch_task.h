#ifndef SWITCH_TASK_H
#define SWITCH_TASK_H

#include "esp_err.h"
#include "switch_parser.h"

// 스위치를 누르고 대기 각도로 돌아온 뒤 호출된다 (서보 태스크에서 실행)
typedef void (*switch_done_cb_t)(switch_command_t cmd);

// 서보를 초기화하고 제어 태스크를 시작한다. done_cb는 NULL일 수 없다.
esp_err_t switch_task_start(switch_done_cb_t done_cb);

// 명령을 큐에 넣고 바로 돌아온다. 이 기기가 담당하지 않는 명령은 무시한다.
void switch_task_submit(switch_command_t cmd);

#endif // SWITCH_TASK_H

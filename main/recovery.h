#ifndef RECOVERY_H
#define RECOVERY_H

#include <stdbool.h>
#include <stdint.h>

// 주기적으로 호출해 연속 오프라인 시간을 누적하고, 재시작할 때가 되면 true를 반환한다.
// 접속 중이면 누적 시간을 0으로 되돌린다. limit_s가 0이면 재시작하지 않는다.
static inline bool recovery_offline_tick(bool connected, uint32_t period_s,
                                         uint32_t limit_s, uint32_t *offline_s) {
    if (connected) {
        *offline_s = 0;
        return false;
    }
    *offline_s += period_s;
    return limit_s > 0 && *offline_s >= limit_s;
}

// 서보가 대기 위치를 벗어나 있는지를 재부팅 뒤에도 남는 메모리에 기록한다.
// 전원이 꺼졌다 켜지면 값이 깨지므로 magic으로 유효한지 확인한다.
#define ARM_STATE_MAGIC      0x41524D31u
#define ARM_RETURN_ATTEMPTS  3

typedef struct {
    uint32_t magic;
    uint32_t away;      // 1: 대기 위치를 벗어났고 복귀가 끝나지 않음
    uint32_t attempts;  // 재부팅 뒤 복귀를 시도한 횟수
} arm_state_t;

static inline void arm_state_leave(arm_state_t *s) {
    s->magic = ARM_STATE_MAGIC;
    s->away = 1;
    s->attempts = 0;
}

static inline void arm_state_home(arm_state_t *s) {
    s->magic = ARM_STATE_MAGIC;
    s->away = 0;
    s->attempts = 0;
}

// 움직이다 재부팅됐으면 true. 복귀하다 또 재부팅되는 것이 반복되지 않게 횟수를 제한한다.
static inline bool arm_state_should_return(arm_state_t *s) {
    if (s->magic != ARM_STATE_MAGIC || s->away != 1 || s->attempts >= ARM_RETURN_ATTEMPTS) {
        return false;
    }
    s->attempts++;
    return true;
}

#endif // RECOVERY_H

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

#endif // RECOVERY_H

#include "esp_err.h"
#include "esp_pm.h"
#include "nvs_flash.h"

#include "network.h"
#include "switch_task.h"

void app_main(void) {
    // 1. NVS 초기화
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // 2. 서보 제어 시작 (동작이 끝나면 상태를 MQTT로 알림)
    ESP_ERROR_CHECK(switch_task_start(network_publish_state));

    // 3. Wi-Fi/MQTT 연결 시작
    network_start();

    // 4. 절전: 유휴 시간에는 CPU를 재운다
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

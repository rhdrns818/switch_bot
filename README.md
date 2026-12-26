# Siri 스위치봇

Siri로 벽 스위치를 눌러 주는 배터리 구동 스위치봇입니다. 벽 스위치의 배선을 바꾸지 않고, 서보모터가 대신 눌러 줍니다.

## 구성

```mermaid
graph LR
  A[iPhone / Siri] --> B[Homebridge]
  subgraph R[라즈베리파이 4 - Yocto]
    B <--> C[Mosquitto]
  end
  C <-->|MQTT| D[ESP32-C3]
  D -->|PWM| E[MG90S 서보]
  E --> F[벽 스위치]
```

| 부분 | 사용한 것 |
| --- | --- |
| 보드 | ESP32-C3 Supermini |
| 서보 | MG90S |
| 전원 | 3.7V 1000mAh LiPo, TP4056 충전 모듈 |
| 펌웨어 | C, ESP-IDF v5.5.5, FreeRTOS |
| 서버 | 라즈베리파이 4, Yocto, Mosquitto, Homebridge (homebridge-mqttthing) |
| 케이스 | 포맥스 |

## 주요 기능

- **누르고 복귀:** 명령을 받으면 스위치를 누르고 대기 각도로 돌아온 뒤 상태를 보고합니다.
- **절전:** Wi-Fi 연결을 유지한 채 Modem Sleep과 자동 Light Sleep을 사용합니다. 1000mAh 배터리로 약 5~6일 동작합니다.
- **재부팅 후 복귀:** 누르는 중에 재부팅돼도 팔이 대기 위치로 돌아옵니다.
- **자동 복구:** 약 5분 동안 서버에 접속하지 못하면 스스로 재시작합니다.
- **원격 진단:** 접속할 때마다 재부팅 원인을 MQTT로 보고합니다.

## MQTT 토픽

| 토픽 | 방향 | 내용 |
| --- | --- | --- |
| `robot/switch/set` | 서버 → 보드 | `true` 또는 `false`. 다른 값은 무시합니다. |
| `robot/switch/get` | 보드 → 서버 | 동작을 마친 뒤의 상태 |
| `robot/switch/status` | 보드 → 서버 | 재부팅 원인과 가동 시간 (retained) |

## 배선

| 서보 선 | 연결 |
| --- | --- |
| 신호 | GPIO 4 |
| + | 배터리 + |
| - | GND (보드와 공통) |

서보의 +를 보드의 3.3V 핀에 연결하면 배터리로 구동할 때 전류가 부족해 움직이지 않을 수 있습니다.

> [!WARNING]
> USB를 연결하기 전에 배터리 커넥터와 서보의 + 선을 모두 분리하세요.

## 빌드와 플래시

ESP-IDF v5.5.5가 필요합니다.

1. `main/secrets.h`를 만들고 접속 정보를 적습니다. 이 파일은 Git에 올라가지 않습니다.

   ```c
   #define WIFI_SSID   "Wi-Fi 이름"
   #define WIFI_PASS   "Wi-Fi 비밀번호"
   #define MQTT_BROKER "mqtt://브로커 주소:1883"
   ```

2. 빌드하고 보드에 올립니다.

   ```sh
   idf.py set-target esp32c3
   idf.py build
   idf.py -p <포트> flash monitor
   ```

각도와 이동 시간은 `idf.py menuconfig`의 **SwitchBot** 메뉴에서 바꿉니다.

| 설정 | 기본값 |
| --- | --- |
| 대기 각도 | 80도 |
| 누르는 각도 | 130도 |
| 이동 시간 | 500ms |
| 누를 명령 | ON과 OFF 모두 |
| 오프라인 재시작 | 5분 |

## 테스트

`main`에 푸시하거나 PR을 올리면 GitHub Actions가 Cppcheck 정적 분석, Unity 단위 테스트, ESP32-C3 빌드를 실행합니다.

실제 보드의 응답 시간은 브로커에 접속할 수 있는 곳에서 측정합니다. pytest와 paho-mqtt가 필요하고, **실행하면 서보가 움직입니다.**

```sh
SWITCHBOT_HOST=<브로커 주소> python3 -m pytest test/integration/test_switch_mqtt.py
```

벽 스위치에 붙인 보드로 확인한 결과입니다 (2026-12-26).

| 항목 | 결과 |
| --- | --- |
| 배터리로 연속 동작 | 10번 모두 스위치가 넘어감, 재부팅 없음 |
| 명령부터 응답까지 | 평균 약 1.13초, 최대 1.50초 (서보 동작 1초 포함) |
| 잘못된 메시지 | 5종 모두 무시 |
| 서버 접속을 7분간 차단 | 스스로 재시작, 차단 해제 4초 뒤 재접속 |

## 해결한 문제

| 문제 | 원인 | 해결 |
| --- | --- | --- |
| 배터리에서만 서보가 움직이지 않음 | 서보를 보드의 3.3V 출력에 연결해 전류가 부족함 | 서보 +를 배터리 +에 직접 연결 |
| 대기 중 서보가 제멋대로 움직임 | Light Sleep 중 신호 핀이 떠서 노이즈가 들어감 | 절전 중에도 풀다운 유지 |
| 누른 뒤 팔이 돌아오지 않음 | 누르는 중 재부팅된 뒤 위치를 맞추지 않음 | 팔의 상태를 RTC 메모리에 기록하고 재부팅 뒤 복귀 |
| 누르는 순간 재부팅됨 | 서보가 벽에 막힌 채 더 누르려다 전압이 떨어짐 | 벽 스위치에 붙여 각도를 80도 → 130도로 조정 |

## 폴더 구조

```text
main/
  main.c             시작 순서
  network.c          Wi-Fi, MQTT, 상태 보고, 오프라인 재시작
  switch_task.c      명령 큐와 누르기 동작
  servo_control.c    서보 PWM과 각도 계산
  switch_parser.c    MQTT 메시지 해석
  recovery.h         재시작과 팔 복귀 판단
test/
  test_host.c        PC에서 실행하는 단위 테스트
  integration/       실제 보드 테스트
```

## 개발 기록

[velog 스위치봇 시리즈](https://velog.io/@mogaeso/posts?tag=%EC%8A%A4%EC%9C%84%EC%B9%98%EB%B4%87)

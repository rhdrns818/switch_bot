"""실제 스위치봇의 MQTT 명령 응답과 지연 시간을 측정하는 통합 테스트.

주의: 실행하면 서보가 실제로 움직인다. SWITCHBOT_HOST가 없으면 건너뛴다.

실행 (라즈베리파이에서):
    SWITCHBOT_HOST=127.0.0.1 python3 -m pytest test_switch_mqtt.py

환경 변수:
    SWITCHBOT_HOST             MQTT 브로커 주소 (필수)
    SWITCHBOT_TOPIC            토픽 앞부분 (기본 robot/switch)
    SWITCHBOT_SAMPLES          측정 횟수 (기본 10)
    SWITCHBOT_MOVE_MS          펌웨어의 CONFIG_SWITCHBOT_MOVE_TIME_MS (기본 500)
    SWITCHBOT_MAX_OVERHEAD_MS  서보 동작 시간을 뺀 지연의 허용 최대값 (기본 1000)
"""
import os
import queue
import statistics
import threading
import time

import pytest

mqtt = pytest.importorskip("paho.mqtt.client")

HOST = os.environ.get("SWITCHBOT_HOST")
TOPIC = os.environ.get("SWITCHBOT_TOPIC", "robot/switch")
SAMPLES = int(os.environ.get("SWITCHBOT_SAMPLES", "10"))
MOVE_MS = int(os.environ.get("SWITCHBOT_MOVE_MS", "500"))
MAX_OVERHEAD_MS = int(os.environ.get("SWITCHBOT_MAX_OVERHEAD_MS", "1000"))

# 펌웨어는 누르기와 복귀가 모두 끝난 뒤 상태를 보고한다
MOTION_MS = 2 * MOVE_MS
REPLY_TIMEOUT_S = MOTION_MS / 1000 + 5
IDLE_S = 1.0  # 다음 명령 전에 기기가 절전 상태로 돌아갈 시간

pytestmark = pytest.mark.skipif(not HOST, reason="SWITCHBOT_HOST가 설정되지 않음")


class Switch:
    def __init__(self):
        # paho-mqtt 2.x는 콜백 버전을 요구한다
        args = [mqtt.CallbackAPIVersion.VERSION2] if hasattr(mqtt, "CallbackAPIVersion") else []
        self.client = mqtt.Client(*args)
        self.replies = queue.Queue()
        subscribed = threading.Event()
        self.client.on_connect = lambda *a: self.client.subscribe(TOPIC + "/get")
        self.client.on_subscribe = lambda *a: subscribed.set()
        self.client.on_message = self._on_message
        self.client.connect(HOST, 1883)
        self.client.loop_start()
        assert subscribed.wait(5), "브로커 구독 실패"

    def _on_message(self, client, userdata, msg):
        if not msg.retain:
            self.replies.put((time.perf_counter(), msg.payload.decode(errors="replace")))

    def send(self, payload):
        """명령을 보내고 보낸 시각을 반환한다."""
        while not self.replies.empty():
            self.replies.get_nowait()
        sent_at = time.perf_counter()
        self.client.publish(TOPIC + "/set", payload)
        return sent_at

    def close(self):
        self.client.disconnect()
        self.client.loop_stop()


@pytest.fixture
def switch():
    device = Switch()
    yield device
    device.close()


def test_command_latency(switch, capsys):
    overheads = []
    with capsys.disabled():
        print()
        for i in range(SAMPLES):
            command = "true" if i % 2 == 0 else "false"
            sent_at = switch.send(command)
            try:
                received_at, state = switch.replies.get(timeout=REPLY_TIMEOUT_S)
            except queue.Empty:
                pytest.fail(f"{i + 1}번째 명령({command})에 응답 없음")
            assert state == command

            total_ms = (received_at - sent_at) * 1000
            overheads.append(total_ms - MOTION_MS)
            print(f"  {i + 1:3d} {command:5s} 전체 {total_ms:6.0f} ms, 지연 {overheads[-1]:5.0f} ms")
            time.sleep(IDLE_S)

        print(f"  지연(서보 동작 {MOTION_MS} ms 제외): 평균 {statistics.mean(overheads):.0f}, "
              f"중앙값 {statistics.median(overheads):.0f}, 최대 {max(overheads):.0f} ms")

    assert min(overheads) >= 0, "SWITCHBOT_MOVE_MS가 펌웨어 설정과 다름"
    assert max(overheads) <= MAX_OVERHEAD_MS


@pytest.mark.parametrize("payload", ["True", "1", "", "hello", "true_but_too_long"])
def test_invalid_payload_is_dropped(switch, payload):
    switch.send(payload)
    with pytest.raises(queue.Empty):
        switch.replies.get(timeout=MOTION_MS / 1000 + 1)

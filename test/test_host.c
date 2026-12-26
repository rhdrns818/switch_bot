#include "unity.h"
#include "switch_parser.h"
#include "servo_control.h"
#include "recovery.h"

void setUp(void) {}
void tearDown(void) {}

void test_parse_valid_commands(void) {
    const char* topic = "robot/switch/set";
    TEST_ASSERT_EQUAL(CMD_ON, parse_mqtt_command(topic, 16, "true", 4));
    TEST_ASSERT_EQUAL(CMD_OFF, parse_mqtt_command(topic, 16, "false", 5));
}

void test_parse_invalid_payload(void) {
    const char* topic = "robot/switch/set";
    TEST_ASSERT_EQUAL(CMD_ERROR_INVALID, parse_mqtt_command(topic, 16, "True", 4));
    TEST_ASSERT_EQUAL(CMD_ERROR_INVALID, parse_mqtt_command(topic, 16, "1", 1));
    TEST_ASSERT_EQUAL(CMD_ERROR_INVALID, parse_mqtt_command(topic, 16, "hello", 5));
}

void test_parse_boundary_and_null(void) {
    const char* topic = "robot/switch/set";
    TEST_ASSERT_EQUAL(CMD_ERROR_INVALID, parse_mqtt_command(topic, 16, "", 0));
    TEST_ASSERT_EQUAL(CMD_ERROR_INVALID, parse_mqtt_command(topic, 16, "true_but_too_long", 17));
    TEST_ASSERT_EQUAL(CMD_ERROR_NULL, parse_mqtt_command(NULL, 0, "true", 4));
    TEST_ASSERT_EQUAL(CMD_ERROR_NULL, parse_mqtt_command(topic, 16, NULL, 0));
}

void test_servo_valid_angles(void) {
    TEST_ASSERT_EQUAL_UINT32(409, servo_angle_to_duty(0));
    TEST_ASSERT_EQUAL_UINT32(1228, servo_angle_to_duty(90));
    TEST_ASSERT_EQUAL_UINT32(2048, servo_angle_to_duty(180));
}

void test_servo_out_of_bounds_clamping(void) {
    TEST_ASSERT_EQUAL_UINT32(409, servo_angle_to_duty(-1));
    TEST_ASSERT_EQUAL_UINT32(409, servo_angle_to_duty(-100));
    TEST_ASSERT_EQUAL_UINT32(2048, servo_angle_to_duty(181));
    TEST_ASSERT_EQUAL_UINT32(2048, servo_angle_to_duty(360));
}

void test_press_mode_selects_command(void) {
    TEST_ASSERT_TRUE(switch_should_press(PRESS_ON_BOTH, CMD_ON));
    TEST_ASSERT_TRUE(switch_should_press(PRESS_ON_BOTH, CMD_OFF));
    TEST_ASSERT_TRUE(switch_should_press(PRESS_ON_TRUE, CMD_ON));
    TEST_ASSERT_FALSE(switch_should_press(PRESS_ON_TRUE, CMD_OFF));
    TEST_ASSERT_FALSE(switch_should_press(PRESS_ON_FALSE, CMD_ON));
    TEST_ASSERT_TRUE(switch_should_press(PRESS_ON_FALSE, CMD_OFF));
}

void test_press_mode_rejects_errors(void) {
    for (int mode = PRESS_ON_BOTH; mode <= PRESS_ON_FALSE; mode++) {
        TEST_ASSERT_FALSE(switch_should_press((press_mode_t)mode, CMD_ERROR_INVALID));
        TEST_ASSERT_FALSE(switch_should_press((press_mode_t)mode, CMD_ERROR_NULL));
    }
}

void test_offline_restart_after_limit(void) {
    uint32_t offline_s = 0;
    TEST_ASSERT_FALSE(recovery_offline_tick(false, 30, 90, &offline_s));
    TEST_ASSERT_FALSE(recovery_offline_tick(false, 30, 90, &offline_s));
    TEST_ASSERT_TRUE(recovery_offline_tick(false, 30, 90, &offline_s));
}

void test_offline_time_resets_on_connect(void) {
    uint32_t offline_s = 60;
    TEST_ASSERT_FALSE(recovery_offline_tick(true, 30, 90, &offline_s));
    TEST_ASSERT_EQUAL_UINT32(0, offline_s);
    TEST_ASSERT_FALSE(recovery_offline_tick(false, 30, 90, &offline_s));
}

void test_offline_restart_disabled(void) {
    uint32_t offline_s = 100000;
    TEST_ASSERT_FALSE(recovery_offline_tick(false, 30, 0, &offline_s));
}

void test_arm_returns_only_when_interrupted(void) {
    arm_state_t s = {0};  // 전원이 꺼졌다 켜져 기록이 없는 상태
    TEST_ASSERT_FALSE(arm_state_should_return(&s));
    arm_state_leave(&s);
    TEST_ASSERT_TRUE(arm_state_should_return(&s));
    arm_state_home(&s);
    TEST_ASSERT_FALSE(arm_state_should_return(&s));
}

void test_arm_return_attempts_are_limited(void) {
    arm_state_t s;
    arm_state_leave(&s);
    for (int i = 0; i < ARM_RETURN_ATTEMPTS; i++) {
        TEST_ASSERT_TRUE(arm_state_should_return(&s));
    }
    TEST_ASSERT_FALSE(arm_state_should_return(&s));
    arm_state_leave(&s);  // 새 명령이 오면 다시 시도할 수 있다
    TEST_ASSERT_TRUE(arm_state_should_return(&s));
}

void test_servo_ramp_reaches_target_both_ways(void) {
    TEST_ASSERT_EQUAL_INT(115, servo_ramp_angle(90, 140, 5, 10));
    TEST_ASSERT_EQUAL_INT(140, servo_ramp_angle(90, 140, 10, 10));
    TEST_ASSERT_EQUAL_INT(115, servo_ramp_angle(140, 90, 5, 10));
    TEST_ASSERT_EQUAL_INT(90, servo_ramp_angle(140, 90, 10, 10));
    TEST_ASSERT_EQUAL_INT(140, servo_ramp_angle(90, 140, 1, 0));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_parse_valid_commands);
    RUN_TEST(test_parse_invalid_payload);
    RUN_TEST(test_parse_boundary_and_null);
    RUN_TEST(test_servo_valid_angles);
    RUN_TEST(test_servo_out_of_bounds_clamping);
    RUN_TEST(test_press_mode_selects_command);
    RUN_TEST(test_press_mode_rejects_errors);
    RUN_TEST(test_offline_restart_after_limit);
    RUN_TEST(test_offline_time_resets_on_connect);
    RUN_TEST(test_offline_restart_disabled);
    RUN_TEST(test_arm_returns_only_when_interrupted);
    RUN_TEST(test_arm_return_attempts_are_limited);
    RUN_TEST(test_servo_ramp_reaches_target_both_ways);
    return UNITY_END();
}

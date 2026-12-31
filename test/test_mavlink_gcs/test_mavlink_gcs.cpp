#include <unity.h>

#ifdef MAVLINK_PARAMS_ENABLED
#undef MAVLINK_PARAMS_ENABLED
#endif

#include "telemetry/MavlinkHandler.h"

#include "../../src/utils/UsbCdcTx.cpp"
#include "../../src/telemetry/MavlinkTransport.cpp"
#include "../../src/telemetry/MavlinkHandler.cpp"

PioUart telemetryUart;

static bool armedState;
static bool armAccepted;
static bool armCommandCalled;
static bool armCommandValue;
static bool armCommandForce;
static bool serviceCommandCalled;
static uint16_t serviceAction;
static float serviceSurface, servicePulse, serviceDuration;

static bool provideArmState() {
    return armedState;
}

static bool handleArmCommand(bool arm, bool force, char* reason, size_t reasonLen) {
    armCommandCalled = true;
    armCommandValue = arm;
    armCommandForce = force;
    if (!armAccepted && reasonLen > 0) {
        strncpy(reason, "test denied", reasonLen - 1);
        reason[reasonLen - 1] = '\0';
    }
    armedState = armAccepted && arm;
    return armAccepted;
}

static uint8_t handleServiceCommand(uint16_t action, float p2, float p3, float p4,
                                    char* reason, size_t reasonLen) {
    serviceSurface = p2;
    servicePulse = p3;
    serviceDuration = p4;
    serviceCommandCalled = true;
    serviceAction = action;
    if (reasonLen > 0) {
        strncpy(reason, "service ok", reasonLen - 1);
        reason[reasonLen - 1] = '\0';
    }
    return MAV_RESULT_ACCEPTED;
}

static bool decodeFirstMessage(mavlink_message_t& out) {
    mavlink_status_t status = {};
    for (size_t i = 0; i < mavlinkTransport.captureSize(); i++) {
        if (mavlink_parse_char(MAVLINK_COMM_0, mavlinkTransport.capture()[i], &out, &status)) {
            return true;
        }
    }
    return false;
}

static bool decodeMessageById(uint32_t msgid, mavlink_message_t& out) {
    mavlink_status_t status = {};
    for (size_t i = 0; i < mavlinkTransport.captureSize(); i++) {
        if (mavlink_parse_char(MAVLINK_COMM_0, mavlinkTransport.capture()[i], &out, &status) &&
            out.msgid == msgid) {
            return true;
        }
    }
    return false;
}

void setUp() {
    setMockMillis(0);
    telemetryUart.bytesWritten = 0;
    mavlinkTransport = MavlinkTransport{};
    mavlinkTransport.resetCapture();
    UsbCdcTx::resetForTest();
    Serial.rxData = nullptr; Serial.rxSize = 0;
    Serial.connected = true;
    Serial.writeCapacity = 4096;
    Serial.bytesWritten = 0;
    mavlinkTransport.serviceUsbTx();
    armedState = false;
    armAccepted = true;
    armCommandCalled = false;
    armCommandValue = false;
    armCommandForce = false;
    serviceCommandCalled = false;
    serviceAction = 0;
}

void test_usb_transport_queues_packet_without_blocking_when_cdc_buffer_is_full() {
    MavlinkHandler handler;
    Serial.writeCapacity = 0;
    const uint32_t dropsBefore = mavlinkTransport.usbDroppedPackets();

    handler.sendHeartbeat();

    TEST_ASSERT_EQUAL_UINT32(dropsBefore, mavlinkTransport.usbDroppedPackets());
    TEST_ASSERT_EQUAL_UINT32(0, Serial.bytesWritten);
    TEST_ASSERT_GREATER_THAN_UINT32(0, UsbCdcTx::queuedBytes());
    mavlink_message_t message;
    TEST_ASSERT_TRUE(decodeFirstMessage(message));
    TEST_ASSERT_EQUAL_UINT32(MAVLINK_MSG_ID_HEARTBEAT, message.msgid);

    Serial.writeCapacity = 64;
    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_GREATER_THAN_UINT32(0, Serial.bytesWritten);
}

void test_usb_transport_drains_long_mavlink_frame_across_cdc_chunks() {
    Serial.writeCapacity = 0;
    uint8_t frame[130];
    memset(frame, 0xA5, sizeof(frame));
    TEST_ASSERT_TRUE(UsbCdcTx::enqueue(frame, sizeof(frame)));

    const size_t frameSize = UsbCdcTx::queuedBytes();
    TEST_ASSERT_GREATER_THAN_UINT32(64, frameSize);
    Serial.writeCapacity = 64;

    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_EQUAL_UINT32(64, Serial.bytesWritten);
    TEST_ASSERT_EQUAL_UINT32(frameSize - 64, UsbCdcTx::queuedBytes());

    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_EQUAL_UINT32(128, Serial.bytesWritten);
    TEST_ASSERT_EQUAL_UINT32(frameSize - 128, UsbCdcTx::queuedBytes());

    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_EQUAL_UINT32(frameSize, Serial.bytesWritten);
    TEST_ASSERT_EQUAL_UINT32(0, UsbCdcTx::queuedBytes());
}

void test_usb_reconnect_discards_old_heartbeat_and_keeps_offline_boot_text() {
    MavlinkHandler handler;
    Serial.writeCapacity = 0;
    handler.sendHeartbeat();
    TEST_ASSERT_GREATER_THAN_UINT32(0, UsbCdcTx::queuedBytes());
    Serial.connected = false;
    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_EQUAL_UINT32(0, UsbCdcTx::queuedBytes());
    TEST_ASSERT_TRUE(UsbCdcTx::enqueueLine("System Ready."));
    const size_t textBytes = UsbCdcTx::queuedBytes();
    for (int i = 0; i < 100; ++i) handler.sendHeartbeat();
    TEST_ASSERT_EQUAL_UINT32(textBytes, UsbCdcTx::queuedBytes());
    Serial.connected = true;
    Serial.writeCapacity = 64;
    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_EQUAL_UINT32(textBytes, Serial.bytesWritten);
    handler.sendHeartbeat();
    TEST_ASSERT_GREATER_THAN_UINT32(0, UsbCdcTx::queuedBytes());
}

void test_heartbeat_reports_safety_armed_bit() {
    MavlinkHandler handler;
    armedState = true;
    handler.setArmStateProvider(provideArmState);

    handler.sendHeartbeat();

    mavlink_message_t message;
    TEST_ASSERT_TRUE(decodeFirstMessage(message));
    TEST_ASSERT_EQUAL_UINT32(MAVLINK_MSG_ID_HEARTBEAT, message.msgid);
    mavlink_heartbeat_t heartbeat;
    mavlink_msg_heartbeat_decode(&message, &heartbeat);
    TEST_ASSERT_TRUE((heartbeat.base_mode & MAV_MODE_FLAG_SAFETY_ARMED) != 0);
}

void test_autopilot_version_reports_firmware_version() {
    MavlinkHandler handler;

    handler.sendAutopilotVersion();

    mavlink_message_t message;
    TEST_ASSERT_TRUE(decodeMessageById(MAVLINK_MSG_ID_AUTOPILOT_VERSION, message));
    mavlink_autopilot_version_t version;
    mavlink_msg_autopilot_version_decode(&message, &version);
    TEST_ASSERT_EQUAL_UINT32(AEROPICO_FLIGHT_SW_VERSION, version.flight_sw_version);
    const uint8_t expectedCustom[8] = {'v', '1', '.', '0', '.', '0', '-', 'r'};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expectedCustom, version.flight_custom_version, 8);
}

void test_command_long_arm_sends_ack_and_invokes_handler() {
    MavlinkHandler handler;
    handler.setArmCommandHandler(handleArmCommand);
    mavlink_message_t command;
    mavlink_msg_command_long_pack(
        255, 1, &command,
        MAV_SYSTEM_ID, MAV_COMPONENT_ID,
        MAV_CMD_COMPONENT_ARM_DISARM,
        0,
        1.0f, 0, 0, 0, 0, 0, 0
    );

    handler.handleMessageForTest(command);

    TEST_ASSERT_TRUE(armCommandCalled);
    TEST_ASSERT_TRUE(armCommandValue);
    TEST_ASSERT_FALSE(armCommandForce);
    mavlink_message_t ackMessage;
    TEST_ASSERT_TRUE(decodeMessageById(MAVLINK_MSG_ID_COMMAND_ACK, ackMessage));
    mavlink_command_ack_t ack;
    mavlink_msg_command_ack_decode(&ackMessage, &ack);
    TEST_ASSERT_EQUAL_UINT16(MAV_CMD_COMPONENT_ARM_DISARM, ack.command);
    TEST_ASSERT_EQUAL_UINT8(MAV_RESULT_ACCEPTED, ack.result);
}

void test_command_long_disarm_force_flag() {
    MavlinkHandler handler;
    handler.setArmCommandHandler(handleArmCommand);
    mavlink_message_t command;
    mavlink_msg_command_long_pack(
        255, 1, &command,
        MAV_SYSTEM_ID, MAV_COMPONENT_ID,
        MAV_CMD_COMPONENT_ARM_DISARM,
        0,
        0.0f, 21196.0f, 0, 0, 0, 0, 0
    );

    handler.handleMessageForTest(command);

    TEST_ASSERT_TRUE(armCommandCalled);
    TEST_ASSERT_FALSE(armCommandValue);
    TEST_ASSERT_TRUE(armCommandForce);
}

void test_unsupported_command_sends_unsupported_ack() {
    MavlinkHandler handler;
    mavlink_message_t command;
    mavlink_msg_command_long_pack(
        255, 1, &command,
        MAV_SYSTEM_ID, MAV_COMPONENT_ID,
        MAV_CMD_PREFLIGHT_REBOOT_SHUTDOWN,
        0,
        0, 0, 0, 0, 0, 0, 0
    );

    handler.handleMessageForTest(command);

    mavlink_message_t ackMessage;
    TEST_ASSERT_TRUE(decodeMessageById(MAVLINK_MSG_ID_COMMAND_ACK, ackMessage));
    mavlink_command_ack_t ack;
    mavlink_msg_command_ack_decode(&ackMessage, &ack);
    TEST_ASSERT_EQUAL_UINT8(MAV_RESULT_UNSUPPORTED, ack.result);
}

void test_request_message_returns_autopilot_version() {
    MavlinkHandler handler;
    mavlink_message_t command;
    mavlink_msg_command_long_pack(
        255, 1, &command,
        MAV_SYSTEM_ID, MAV_COMPONENT_ID,
        MAV_CMD_REQUEST_MESSAGE,
        0,
        MAVLINK_MSG_ID_AUTOPILOT_VERSION, 0, 0, 0, 0, 0, 0
    );

    handler.handleMessageForTest(command);

    mavlink_message_t versionMessage;
    TEST_ASSERT_TRUE(decodeMessageById(MAVLINK_MSG_ID_AUTOPILOT_VERSION, versionMessage));
    mavlink_message_t ackMessage;
    TEST_ASSERT_TRUE(decodeMessageById(MAVLINK_MSG_ID_COMMAND_ACK, ackMessage));
    mavlink_command_ack_t ack;
    mavlink_msg_command_ack_decode(&ackMessage, &ack);
    TEST_ASSERT_EQUAL_UINT16(MAV_CMD_REQUEST_MESSAGE, ack.command);
    TEST_ASSERT_EQUAL_UINT8(MAV_RESULT_ACCEPTED, ack.result);
}

void test_aeropico_service_command_sends_ack_and_statustext() {
    MavlinkHandler handler;
    handler.setServiceCommandHandler(handleServiceCommand);
    mavlink_message_t command;
    mavlink_msg_command_long_pack(
        255, 1, &command,
        MAV_SYSTEM_ID, MAV_COMPONENT_ID,
        MAV_CMD_USER_1,
        0,
        AEROPICO_CMD_SENSOR_CHECK, 0, 0, 0, 0, 0, 0
    );

    handler.handleMessageForTest(command);

    TEST_ASSERT_TRUE(serviceCommandCalled);
    TEST_ASSERT_EQUAL_UINT16(AEROPICO_CMD_SENSOR_CHECK, serviceAction);
    mavlink_message_t ackMessage;
    TEST_ASSERT_TRUE(decodeMessageById(MAVLINK_MSG_ID_COMMAND_ACK, ackMessage));
    mavlink_command_ack_t ack;
    mavlink_msg_command_ack_decode(&ackMessage, &ack);
    TEST_ASSERT_EQUAL_UINT16(MAV_CMD_USER_1, ack.command);
    TEST_ASSERT_EQUAL_UINT8(MAV_RESULT_ACCEPTED, ack.result);
    TEST_ASSERT_EQUAL_INT32(AEROPICO_CMD_SENSOR_CHECK, ack.result_param2);
    mavlink_message_t statusText;
    TEST_ASSERT_TRUE(decodeMessageById(MAVLINK_MSG_ID_STATUSTEXT, statusText));
}

void test_vfr_hud_reports_altitude_climb_heading_and_throttle() {
    MavlinkHandler handler;
    FlightData data = {};
    data.yaw = 370.0f;
    data.throttle = 1500;
    data.altitudeM = 123.4f;
    data.verticalSpeedMps = -1.25f;

    handler.sendVfrHud(data);

    mavlink_message_t message;
    TEST_ASSERT_TRUE(decodeFirstMessage(message));
    TEST_ASSERT_EQUAL_UINT32(MAVLINK_MSG_ID_VFR_HUD, message.msgid);
    mavlink_vfr_hud_t hud;
    mavlink_msg_vfr_hud_decode(&message, &hud);
    TEST_ASSERT_EQUAL_INT16(10, hud.heading);
    TEST_ASSERT_EQUAL_INT16(50, hud.throttle);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 123.4f, hud.alt);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -1.25f, hud.climb);
}

static unsigned stageCalls;
static bool stage(int32_t lat, int32_t lon, float radius) {
    ++stageCalls;
    return (lat == 557815525 && lon == 235787688 && radius == 300) ||
           (!lat && !lon && radius == 0);
}

void test_waypoint_ack_binds_command_action_and_sender() {
    MavlinkHandler handler;
    handler.setGpsHandlers(nullptr, stage);
    stageCalls = 0;
    mavlink_command_int_t cmd{};
    cmd.command = MAV_CMD_USER_2;
    cmd.frame = MAV_FRAME_GLOBAL;
    cmd.x = 557815525;
    cmd.y = 235787688;
    cmd.param1 = 300;
    auto check = [&](int result) {
        mavlinkTransport.resetCapture();
        mavlink_message_t m{};
        mavlink_msg_command_int_encode(42, 190, &m, &cmd);
        handler.handleMessageForTest(m);
        if (result < 0) {
            TEST_ASSERT_EQUAL(0, mavlinkTransport.captureSize());
            return;
        }
        mavlink_message_t ackMessage;
        TEST_ASSERT_TRUE(decodeMessageById(MAVLINK_MSG_ID_COMMAND_ACK, ackMessage));
        mavlink_command_ack_t ack{};
        mavlink_msg_command_ack_decode(&ackMessage, &ack);
        TEST_ASSERT_EQUAL_UINT16(MAV_CMD_USER_2, ack.command);
        TEST_ASSERT_EQUAL_UINT8(42, ack.target_system);
        TEST_ASSERT_EQUAL_UINT8(190, ack.target_component);
        TEST_ASSERT_EQUAL_INT32(cmd.param1 == 0 ? 2 : 1, ack.result_param2);
        TEST_ASSERT_EQUAL_UINT8(result, ack.result);
    };
    check(-1);
    cmd.target_system = 1;
    check(-1);
    cmd.target_component = 1;
    check(MAV_RESULT_DENIED);  // No arm-state provider means unknown.
    handler.setArmStateProvider(provideArmState);
    armedState = true;
    check(MAV_RESULT_DENIED);
    armedState = false;
    cmd.frame = MAV_FRAME_LOCAL_NED;
    check(MAV_RESULT_DENIED);
    cmd.frame = MAV_FRAME_GLOBAL;
    cmd.z = NAN;
    check(MAV_RESULT_DENIED);
    cmd.z = 0;
    cmd.autocontinue = 1;
    check(MAV_RESULT_DENIED);
    cmd.autocontinue = 0;
    TEST_ASSERT_EQUAL_UINT(0, stageCalls);
    check(MAV_RESULT_ACCEPTED);
    cmd.x = cmd.y = 0;
    cmd.param1 = 0;
    check(MAV_RESULT_ACCEPTED);
    TEST_ASSERT_EQUAL_UINT(2, stageCalls);
}

void test_gps_raw_int_reports_no_gps() {
    MavlinkHandler handler;

    handler.sendGpsRawInt();

    mavlink_message_t message;
    TEST_ASSERT_TRUE(decodeFirstMessage(message));
    TEST_ASSERT_EQUAL_UINT32(MAVLINK_MSG_ID_GPS_RAW_INT, message.msgid);
    mavlink_gps_raw_int_t gps;
    mavlink_msg_gps_raw_int_decode(&message, &gps);
    TEST_ASSERT_EQUAL_UINT8(GPS_FIX_TYPE_NO_GPS, gps.fix_type);
    TEST_ASSERT_EQUAL_UINT8(UINT8_MAX, gps.satellites_visible);
}

void test_mission_request_list_returns_zero_count() {
    MavlinkHandler handler;
    mavlink_message_t request;
    mavlink_msg_mission_request_list_pack(
        255, 1, &request,
        MAV_SYSTEM_ID, MAV_COMPONENT_ID,
        MAV_MISSION_TYPE_MISSION
    );

    handler.handleMessageForTest(request);

    mavlink_message_t message;
    TEST_ASSERT_TRUE(decodeMessageById(MAVLINK_MSG_ID_MISSION_COUNT, message));
    mavlink_mission_count_t count;
    mavlink_msg_mission_count_decode(&message, &count);
    TEST_ASSERT_EQUAL_UINT16(0, count.count);
    TEST_ASSERT_EQUAL_UINT8(255, count.target_system);
    TEST_ASSERT_EQUAL_UINT8(1, count.target_component);
}

void test_configurator_serial_packet_reaches_servo_service() {
    // Captured from the real Configurator with a simulated USB port.
    const uint8_t frame[] = {
        0xfd, 0x21, 0x00, 0x00, 0x00, 0xff, 0xbe, 0x4c, 0x00, 0x00,
        0x00, 0x00, 0x80, 0x40, 0x00, 0x00, 0x80, 0x3f, 0x00, 0x00,
        0xc8, 0x44, 0x00, 0x00, 0x2f, 0x44, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x22, 0x79,
        0x01, 0x01, 0x00, 0x09, 0xfc
    };
    MavlinkHandler handler;
    handler.setServiceCommandHandler(handleServiceCommand);
    mavlink_message_t msg = {};
    mavlink_status_t status = {};
    for (uint8_t byte : frame) {
        if (mavlink_parse_char(MAVLINK_COMM_0, byte, &msg, &status)) handler.handleMessageForTest(msg);
    }
    TEST_ASSERT_TRUE(serviceCommandCalled);
    TEST_ASSERT_EQUAL_UINT16(AEROPICO_CMD_SERVO_TEST, serviceAction);
    TEST_ASSERT_EQUAL_FLOAT(1, serviceSurface);
    TEST_ASSERT_EQUAL_FLOAT(1600, servicePulse);
    TEST_ASSERT_EQUAL_FLOAT(700, serviceDuration);
    mavlink_message_t reply = {};
    TEST_ASSERT_TRUE(decodeFirstMessage(reply));
    mavlink_command_ack_t ack = {};
    mavlink_msg_command_ack_decode(&reply, &ack);
    TEST_ASSERT_EQUAL_UINT16(MAV_CMD_USER_1, ack.command);
    TEST_ASSERT_EQUAL(MAV_RESULT_ACCEPTED, ack.result);
    TEST_ASSERT_EQUAL(AEROPICO_CMD_SERVO_TEST, ack.result_param2);
}

void test_radio_rate_limit_keeps_usb_stream_and_wraps_time() {
    MavlinkHandler handler;
    setMockMillis(UINT32_MAX - 59);
    handler.sendAttitude(1, 2, 3, 4, 5, 6);
    const size_t first = telemetryUart.bytesWritten;
    const size_t usb = UsbCdcTx::queuedBytes();
    TEST_ASSERT_GREATER_THAN(0, first);
    setMockMillis(39);
    handler.sendAttitude(1, 2, 3, 4, 5, 6);
    TEST_ASSERT_EQUAL(first, telemetryUart.bytesWritten);
    TEST_ASSERT_GREATER_THAN(usb, UsbCdcTx::queuedBytes());
    setMockMillis(40);
    handler.sendAttitude(1, 2, 3, 4, 5, 6);
    TEST_ASSERT_GREATER_THAN(first, telemetryUart.bytesWritten);
    TEST_ASSERT_EQUAL(1, mavlinkTransport.pioRateLimited());
}

void test_usb_stall_bounds_queue_preserves_ack_and_radio_feed() {
    MavlinkHandler handler;
    Serial.writeCapacity = 0;
    setMockMillis(70);
    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_TRUE(UsbCdcTx::congested());
    for (int i=0; i<100; ++i) {
        setMockMillis(70+i*20);
        handler.sendAttitude(1,2,3,4,5,6);
    }
    TEST_ASSERT_EQUAL(100, mavlinkTransport.usbPausedSamples());
    TEST_ASSERT_GREATER_THAN(0, telemetryUart.bytesWritten);
    TEST_ASSERT_EQUAL(0, UsbCdcTx::queuedBytes());
    handler.sendCommandAck(MAV_CMD_COMPONENT_ARM_DISARM, MAV_RESULT_DENIED);
    TEST_ASSERT_GREATER_THAN(0, UsbCdcTx::queuedBytes());
    Serial.writeCapacity = 64;
    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_FALSE(UsbCdcTx::congested());
    TEST_ASSERT_EQUAL(0, UsbCdcTx::queuedBytes());
    TEST_ASSERT_EQUAL(0, UsbCdcTx::droppedWrites());
}

void test_status_voltage_is_measured_or_unknown() {
    MavlinkHandler handler;
    for (auto expected : {UINT16_MAX, 12007}) {
        if (expected == 12007) handler.setBatteryMillivolts(expected);
        mavlinkTransport.resetCapture();
        handler.sendSysStatus(false, false, SensorHealth::Ok);
        mavlink_message_t message{};
        TEST_ASSERT_TRUE(decodeFirstMessage(message));
        TEST_ASSERT_EQUAL_UINT16(expected, mavlink_msg_sys_status_get_voltage_battery(&message));
        TEST_ASSERT_EQUAL_INT8(-1, mavlink_msg_sys_status_get_battery_remaining(&message));
    }
}

void test_cdc_short_reconnect_forgets_partial_command() {
    MavlinkHandler handler;
    handler.setArmCommandHandler(handleArmCommand);
    mavlink_message_t msg{};
    mavlink_msg_command_long_pack(255, 190, &msg, 1, 1, MAV_CMD_COMPONENT_ARM_DISARM,
                                   0, 1.0f, 0, 0, 0, 0, 0, 0);
    uint8_t buf[MAVLINK_MAX_PACKET_LEN];
    const uint16_t len = mavlink_msg_to_send_buffer(buf, &msg);
    auto feed = [&](size_t first, size_t end) {
        Serial.rxData = buf + first;
        Serial.rxSize = end - first;
        handler.update();
        TEST_ASSERT_EQUAL(0, Serial.available());
    };
    feed(0, 13);
    Serial.connected = false;
    mavlinkTransport.serviceUsbTx();
    Serial.connected = true;
    feed(13, len);
    TEST_ASSERT_FALSE(armCommandCalled);
    Serial.connected = false;
    feed(0, len); // A complete frame in TinyUSB while DTR is down.
    Serial.connected = true;
    handler.update();
    TEST_ASSERT_FALSE(armCommandCalled);
    feed(0, len);
    TEST_ASSERT_TRUE(armCommandCalled);
}

void test_heartbeat_regenerated_after_host_stall() {
    MavlinkHandler handler;
    handler.setArmStateProvider(provideArmState);
    armedState=true;
    setMockMillis(1000);
    Serial.writeCapacity=0;
    handler.update();
    TEST_ASSERT_EQUAL(0, UsbCdcTx::queuedBytes());
    TEST_ASSERT_EQUAL(0, mavlinkTransport.captureSize());
    armedState=false;
    setMockMillis(1080);
    Serial.writeCapacity=64;
    handler.update();
    mavlink_message_t msg{};
    TEST_ASSERT_TRUE(decodeMessageById(MAVLINK_MSG_ID_HEARTBEAT, msg));
    TEST_ASSERT_FALSE(mavlink_msg_heartbeat_get_base_mode(&msg) & MAV_MODE_FLAG_SAFETY_ARMED);
}

void test_attitude_must_be_current_even_after_clock_wrap() {
    FlightData data{};
    data.timestamp=UINT32_MAX-100;
    data.sensorHealth=data.estimatorHealth=SensorHealth::Ok;
    data.estimatorValid=true;
    TEST_ASSERT_TRUE(hasFreshAttitude(data, 20));
    TEST_ASSERT_FALSE(hasFreshAttitude(data, SENSOR_STALE_TIMEOUT_US-101));
    data.estimatorValid=false;
    TEST_ASSERT_FALSE(hasFreshAttitude(data, 20));
    data.estimatorValid=true;
    data.sensorHealth=SensorHealth::WarmingUp;
    TEST_ASSERT_FALSE(hasFreshAttitude(data, 20));
}


void test_foreign_vehicle_heartbeat_does_not_open_a_gcs_session() {
    MavlinkHandler handler;
    mavlink_message_t foreign{};
    mavlink_msg_heartbeat_pack(7, 1, &foreign, MAV_TYPE_FIXED_WING, MAV_AUTOPILOT_GENERIC,
                               0, 0, MAV_STATE_STANDBY);
    handler.handleMessageForTest(foreign);
    TEST_ASSERT_FALSE(handler.isGroundStationAlive());
    TEST_ASSERT_EQUAL(0, mavlinkTransport.captureSize());
}

void test_ack_is_addressed_and_distinguishes_arm_force_disarm() {
    MavlinkHandler handler;
    handler.setArmCommandHandler(handleArmCommand);
    for (int code : {1, 2, 3}) {
        mavlinkTransport.resetCapture();
        mavlink_message_t request{};
        mavlink_msg_command_long_pack(42, 191, &request, 1, 1, MAV_CMD_COMPONENT_ARM_DISARM, 0,
                                       code == 2 ? 0 : 1, code == 3 ? 21196 : 0, 0, 0, 0, 0, 0);
        handler.handleMessageForTest(request);
        mavlink_message_t response{};
        TEST_ASSERT_TRUE(decodeMessageById(MAVLINK_MSG_ID_COMMAND_ACK, response));
        mavlink_command_ack_t ack{};
        mavlink_msg_command_ack_decode(&response, &ack);
        TEST_ASSERT_EQUAL(42, ack.target_system);
        TEST_ASSERT_EQUAL(191, ack.target_component);
        TEST_ASSERT_EQUAL(code, ack.result_param2);
    }
}

void test_sys_status_separates_required_missing_and_stale() {
    MavlinkHandler handler;
    handler.setSensorCapabilityProvider([]() -> uint16_t { return SENSOR_CAP_IMU; });
    handler.setModuleStatusProvider([] { return MavlinkModuleStatus{true, false, true, true, false, true}; });
    handler.sendSysStatus(false, false, SensorHealth::Stale);
    mavlink_message_t response{};
    TEST_ASSERT_TRUE(decodeMessageById(MAVLINK_MSG_ID_SYS_STATUS, response));
    mavlink_sys_status_t status{};
    mavlink_msg_sys_status_decode(&response, &status);
    const uint32_t imu = MAV_SYS_STATUS_SENSOR_3D_GYRO | MAV_SYS_STATUS_SENSOR_3D_ACCEL;
    TEST_ASSERT_EQUAL_UINT32(imu | MAV_SYS_STATUS_SENSOR_GPS, status.onboard_control_sensors_present);
    TEST_ASSERT_EQUAL_UINT32(imu | MAV_SYS_STATUS_SENSOR_GPS | MAV_SYS_STATUS_SENSOR_ABSOLUTE_PRESSURE |
                           MAV_SYS_STATUS_SENSOR_RC_RECEIVER, status.onboard_control_sensors_enabled);
    TEST_ASSERT_EQUAL_UINT32(0, status.onboard_control_sensors_health);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_foreign_vehicle_heartbeat_does_not_open_a_gcs_session);
    RUN_TEST(test_ack_is_addressed_and_distinguishes_arm_force_disarm);
    RUN_TEST(test_sys_status_separates_required_missing_and_stale);
    RUN_TEST(test_attitude_must_be_current_even_after_clock_wrap);
    RUN_TEST(test_cdc_short_reconnect_forgets_partial_command);
    RUN_TEST(test_heartbeat_regenerated_after_host_stall);
    RUN_TEST(test_radio_rate_limit_keeps_usb_stream_and_wraps_time);
    RUN_TEST(test_usb_stall_bounds_queue_preserves_ack_and_radio_feed);
    RUN_TEST(test_status_voltage_is_measured_or_unknown);
    RUN_TEST(test_usb_transport_queues_packet_without_blocking_when_cdc_buffer_is_full);
    RUN_TEST(test_usb_transport_drains_long_mavlink_frame_across_cdc_chunks);
    RUN_TEST(test_usb_reconnect_discards_old_heartbeat_and_keeps_offline_boot_text);
    RUN_TEST(test_heartbeat_reports_safety_armed_bit);
    RUN_TEST(test_autopilot_version_reports_firmware_version);
    RUN_TEST(test_command_long_arm_sends_ack_and_invokes_handler);
    RUN_TEST(test_command_long_disarm_force_flag);
    RUN_TEST(test_unsupported_command_sends_unsupported_ack);
    RUN_TEST(test_request_message_returns_autopilot_version);
    RUN_TEST(test_aeropico_service_command_sends_ack_and_statustext);
    RUN_TEST(test_vfr_hud_reports_altitude_climb_heading_and_throttle);
    RUN_TEST(test_waypoint_ack_binds_command_action_and_sender);
    RUN_TEST(test_gps_raw_int_reports_no_gps);
    RUN_TEST(test_mission_request_list_returns_zero_count);
    RUN_TEST(test_configurator_serial_packet_reaches_servo_service);
    return UNITY_END();
}

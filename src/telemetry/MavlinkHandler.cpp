#include "MavlinkHandler.h"
#include <cmath>
#include "../BuildInfo.h"
#include "../core/safety/AttitudeHealth.h"
#include "../utils/UsbCdcTx.h"
#ifdef MAVLINK_PARAMS_ENABLED
#include "ParamManager.h"
#endif

MavlinkHandler mavlink;

void MavlinkHandler::init(uint32_t baud) {
    mavlinkTransport.init(baud);
    _lastGpsSent = millis() - 250u;
    UsbCdcTx::enqueueLine("[MAVLINK] Baslatildi.");
}

static uint16_t hzToPeriodMs(uint8_t hz, uint8_t minHz, uint8_t maxHz) {
    if (hz < minHz) hz = minHz;
    if (hz > maxHz) hz = maxHz;
    return (uint16_t)(1000u / hz);
}

void MavlinkHandler::setStreamRates(uint8_t attitudeHz, uint8_t rcHz, uint8_t sysStatusHz) {
    _attitudePeriodMs = hzToPeriodMs(attitudeHz, 1, 50);
    _rcPeriodMs = hzToPeriodMs(rcHz, 1, 25);
    _sysStatusPeriodMs = hzToPeriodMs(sysStatusHz, 1, 10);
}

void MavlinkHandler::update() {
    mavlinkTransport.serviceUsbTx();
#if MAVLINK_USB_ENABLED && !MAVLINK_TELEMETRY_RX_ENABLED
    // A link can close and reopen between two 20 ms MAVLink activations.
    // Never complete an old command with a different session's bytes.
    if (_usbSession != UsbCdcTx::session()) {
        _usbSession = UsbCdcTx::session();
        mavlink_reset_channel_status(MAVLINK_COMM_0);
        _groundStationAlive = false;
        _sentVersionToGcs = false;
        if (_clearRCOverrideHandler) _clearRCOverrideHandler();
    }
#endif
    // Bound each activation so a busy USB host cannot starve sensor updates.
    for (unsigned remaining = 512; remaining && mavlinkTransport.available(); --remaining) {
        int value = mavlinkTransport.read();
        if (value < 0) {
            break;
        }
        uint8_t byte = (uint8_t)value;
        _parse(byte);
    }

    uint32_t now = millis();

    // GCS heartbeat timeout - 3 saniye
    if (_groundStationAlive && (now - _lastGroundStationHeartbeat > 3000)) {
        _groundStationAlive = false;
        _sentVersionToGcs = false;
        UsbCdcTx::enqueueLine("[MAVLINK] GCS heartbeat kayboldu.");
    }

    // Heartbeat — 1 Hz
    if (now - _lastHeartbeatSent >= STREAM_HEARTBEAT_MS || mavlinkTransport.heartbeatDue()) {
        _lastHeartbeatSent = now;
        sendHeartbeat();
    }

    // Attitude — 10 Hz
    if (now - _lastAttitudeSent >= _attitudePeriodMs) {
        _lastAttitudeSent = now;
        FlightData d;
        if (_flightDataProvider && _flightDataProvider(d) && hasFreshAttitude(d, micros())) {
            sendAttitude(d.roll, d.pitch, d.yaw, d.gyroX, d.gyroY, d.gyroZ);
            sendVfrHud(d);
        }
    }

    // RC Channels — 5 Hz
    if (now - _lastRCSent >= _rcPeriodMs) {
        _lastRCSent = now;
        FlightData d;
        if (_flightDataProvider && _flightDataProvider(d)) {
            sendRCChannels(d.aileron, d.elevator, d.throttle, d.rudder);
        }
    }

    // SYS_STATUS — 2 Hz
    if (now - _lastSysStatusSent >= _sysStatusPeriodMs) {
        _lastSysStatusSent = now;
        FlightData d = {};
        bool hasData = _flightDataProvider && _flightDataProvider(d);
        bool armed = _armStateProvider ? _armStateProvider() : false;
        sendSysStatus(
            armed,
            hasData ? d.failsafe : true,
            hasData && hasFreshAttitude(d, micros()) ? d.sensorHealth : SensorHealth::Invalid
        );
    }
    // Phase the 2 Hz GPS stream away from the SYS_STATUS / attitude burst.
    // Keep room for fresh heartbeats without relaxing the USB stall guard.
    if (now - _lastGpsSent >= 500u) {
        _lastGpsSent = now;
        sendGpsRawInt();
    }

    mavlinkTransport.serviceUsbTx();
}

void MavlinkHandler::_parse(uint8_t byte) {
    if (mavlink_parse_char(MAVLINK_COMM_0, byte, &_msg, &_status)) {
        _handleMessage(_msg);
    }
}

void MavlinkHandler::_handleMessage(mavlink_message_t& msg) {
    switch (msg.msgid) {
        case MAVLINK_MSG_ID_HEARTBEAT: {
            if (msg.sysid == 0 || mavlink_msg_heartbeat_get_type(&msg) != MAV_TYPE_GCS ||
                mavlink_msg_heartbeat_get_mavlink_version(&msg) != 3) break;
            _lastGroundStationHeartbeat = millis();
            if (!_groundStationAlive) {
                _groundStationAlive = true;
                UsbCdcTx::enqueueLine("[MAVLINK] GCS heartbeat alindi.");
            }
            if (!_sentVersionToGcs) {
                sendAutopilotVersion();
                _sentVersionToGcs = true;
            }
            break;
        }
        case MAVLINK_MSG_ID_RC_CHANNELS_OVERRIDE: {
            mavlink_rc_channels_override_t rc;
            mavlink_msg_rc_channels_override_decode(&msg, &rc);
            if (!_targetsThisVehicle(rc.target_system, rc.target_component)) {
                break;
            }
            if (!_rcOverrideEnabled) {
                sendStatusText("RC override rejected", MAV_SEVERITY_WARNING);
                break;
            }
            if (!_rcOverrideAllowedWhileArmed && _armStateProvider && _armStateProvider()) {
                sendStatusText("RC override rejected while armed", MAV_SEVERITY_WARNING);
                break;
            }
            _applyRCOverrideRaw(rc.chan1_raw, rc.chan2_raw, rc.chan3_raw, rc.chan4_raw);
            break;
        }
        case MAVLINK_MSG_ID_COMMAND_INT: {
            mavlink_command_int_t cmd{};
            mavlink_msg_command_int_decode(&msg, &cmd);
            if (cmd.target_system != MAV_SYSTEM_ID || cmd.target_component != MAV_COMPONENT_ID ||
                cmd.command != MAV_CMD_USER_2 || !msg.sysid) break;
            const uint8_t result = GpsProtocol::stage(cmd, _stageWaypoint,
                                                      !_armStateProvider || _armStateProvider());
            sendCommandAck(cmd.command, result, cmd.param1 == 0 ? 2 : 1, msg.sysid, msg.compid);
            break;
        }
        case MAVLINK_MSG_ID_COMMAND_LONG:
            _handleCommandLong(msg);
            break;
        case MAVLINK_MSG_ID_MISSION_REQUEST_LIST: {
            mavlink_mission_request_list_t request;
            mavlink_msg_mission_request_list_decode(&msg, &request);
            if (_targetsThisVehicle(request.target_system, request.target_component)) {
                sendMissionCountZero(msg.sysid, msg.compid);
            }
            break;
        }
#ifdef MAVLINK_PARAMS_ENABLED
        case MAVLINK_MSG_ID_PARAM_REQUEST_LIST:
        case MAVLINK_MSG_ID_PARAM_SET:
            paramManager.handleMessage(msg);
            break;
#endif
        default:
            break;
    }
}

bool MavlinkHandler::_targetsThisVehicle(uint8_t targetSystem, uint8_t targetComponent) const {
    if (targetSystem != 0 && targetSystem != MAV_SYSTEM_ID) {
        return false;
    }
    if (targetComponent != 0 && targetComponent != MAV_COMPONENT_ID) {
        return false;
    }
    return true;
}

void MavlinkHandler::_handleCommandLong(const mavlink_message_t& msg) {
    mavlink_command_long_t command;
    mavlink_msg_command_long_decode(&msg, &command);
    if (!_targetsThisVehicle(command.target_system, command.target_component)) {
        return;
    }

    auto reply = [&](uint8_t result, int32_t action = 0) {
        sendCommandAck(command.command, result, action, msg.sysid, msg.compid);
    };
    if (command.command == MAV_CMD_REQUEST_MESSAGE) {
        if (command.param1 == MAVLINK_MSG_ID_AUTOPILOT_VERSION) {
            sendAutopilotVersion();
            reply(MAV_RESULT_ACCEPTED);
        } else {
            reply(MAV_RESULT_UNSUPPORTED);
        }
        return;
    }

    if (command.command == MAV_CMD_USER_1) {
        if (!std::isfinite(command.param1) || command.param1 < 1.0f ||
            command.param1 > 65535.0f || command.param1 != truncf(command.param1)) {
            reply(MAV_RESULT_DENIED);
            return;
        }
        char reason[50] = {};
        uint8_t result = MAV_RESULT_UNSUPPORTED;
        if (_serviceCommandHandler) {
            const uint16_t action = (uint16_t)command.param1;
            result = _serviceCommandHandler(action, command.param2, command.param3, command.param4,
                                           reason, sizeof(reason));
        } else {
            strncpy(reason, "service command unavailable", sizeof(reason) - 1);
        }
        reply(result, (int32_t)command.param1);
        if (reason[0] != '\0') {
            sendStatusText(reason, result == MAV_RESULT_ACCEPTED ? MAV_SEVERITY_INFO : MAV_SEVERITY_WARNING);
        }
        return;
    }

    if (command.command != MAV_CMD_COMPONENT_ARM_DISARM) {
        reply(MAV_RESULT_UNSUPPORTED);
        return;
    }

    if ((command.param1 != 0.0f && command.param1 != 1.0f) ||
        (command.param2 != 0.0f && command.param2 != 21196.0f)) {
        reply(MAV_RESULT_DENIED);
        return;
    }
    const bool arm = command.param1 == 1.0f;
    const bool force = command.param2 == 21196.0f;
    char reason[50] = {};
    bool accepted = false;
    if (_armCommandHandler) {
        accepted = _armCommandHandler(arm, force, reason, sizeof(reason));
    } else {
        strncpy(reason, "arm command unavailable", sizeof(reason) - 1);
    }

    // All three actions share command 400. Return a discriminator so a delayed
    // ARM acknowledgement can never be presented as a successful DISARM.
    reply(accepted ? MAV_RESULT_ACCEPTED : MAV_RESULT_DENIED, !arm ? 2 : force ? 3 : 1);
    if (reason[0] != '\0') {
        sendStatusText(reason, accepted ? MAV_SEVERITY_INFO : MAV_SEVERITY_WARNING);
    }
}

void MavlinkHandler::_applyRCOverrideRaw(uint16_t rawCh1, uint16_t rawCh2, uint16_t rawCh3, uint16_t rawCh4) {
    const uint16_t ignore = UINT16_MAX;
    if (rawCh1 == ignore && rawCh2 == ignore && rawCh3 == ignore && rawCh4 == ignore) {
        if (_clearRCOverrideHandler) {
            _clearRCOverrideHandler();
        }
        return;
    }

    FlightData d = {};
    bool hasData = _flightDataProvider && _flightDataProvider(d);
    uint16_t ch1 = (rawCh1 == ignore && hasData) ? d.aileron  : rawCh1;
    uint16_t ch2 = (rawCh2 == ignore && hasData) ? d.elevator : rawCh2;
    uint16_t ch3 = (rawCh3 == ignore && hasData) ? d.throttle : rawCh3;
    uint16_t ch4 = (rawCh4 == ignore && hasData) ? d.rudder   : rawCh4;

    if (rawCh1 == ignore && !hasData) ch1 = PWM_NEUTRAL;
    if (rawCh2 == ignore && !hasData) ch2 = PWM_NEUTRAL;
    if (rawCh3 == ignore && !hasData) ch3 = PWM_MIN;
    if (rawCh4 == ignore && !hasData) ch4 = PWM_NEUTRAL;

    if (_rcOverrideHandler) {
        _rcOverrideHandler(ch1, ch2, ch3, ch4);
    }
}

void MavlinkHandler::sendHeartbeat() {
    mavlink_message_t msg;
    const bool armed = _armStateProvider ? _armStateProvider() : false;
    uint8_t baseMode = MAV_MODE_FLAG_CUSTOM_MODE_ENABLED;
    if (armed) {
        baseMode |= MAV_MODE_FLAG_SAFETY_ARMED;
    }

    FlightData current{};
    const bool hasData = _flightDataProvider && _flightDataProvider(current);
    const bool fault = hasData ? (current.failsafe || !hasFreshAttitude(current, micros())) : armed;
    const uint8_t state = fault ? MAV_STATE_CRITICAL :
        (armed ? MAV_STATE_ACTIVE : (hasData ? MAV_STATE_STANDBY : MAV_STATE_BOOT));
    mavlink_msg_heartbeat_pack(
        MAV_SYSTEM_ID, MAV_COMPONENT_ID, &msg,
        MAV_TYPE_FIXED_WING,
        MAV_AUTOPILOT_GENERIC,
        baseMode,
        0,
        state
    );

    _sendMessage(msg);
}

void MavlinkHandler::sendAttitude(float roll, float pitch, float yaw,
                                   float rollRate, float pitchRate, float yawRate) {
    mavlink_message_t msg;

    mavlink_msg_attitude_pack(
        MAV_SYSTEM_ID, MAV_COMPONENT_ID, &msg,
        millis(),
        roll  * DEG_TO_RAD,
        pitch * DEG_TO_RAD,
        yaw   * DEG_TO_RAD,
        rollRate  * DEG_TO_RAD,
        pitchRate * DEG_TO_RAD,
        yawRate   * DEG_TO_RAD
    );

    _sendMessage(msg);
}

void MavlinkHandler::sendRCChannels(uint16_t ch1, uint16_t ch2,
                                     uint16_t ch3, uint16_t ch4) {
    mavlink_message_t msg;

    mavlink_msg_rc_channels_pack(
        MAV_SYSTEM_ID, MAV_COMPONENT_ID, &msg,
        millis(), 4,
        ch1, ch2, ch3, ch4,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0
    );

    _sendMessage(msg);
}

void MavlinkHandler::sendSysStatus(bool armed, bool failsafe, SensorHealth sensorHealth) {
    mavlink_message_t msg;

    // Only voltage is measured. Current and remaining charge are unknown.
    const int8_t battery_remaining = -1;
    const int16_t battery_current  = -1;
    const uint16_t caps = _sensorCapabilityProvider ? _sensorCapabilityProvider() : 0;
    const auto setup = _moduleStatusProvider ? _moduleStatusProvider() : MavlinkModuleStatus{};
    const MavlinkSensorBits fields(caps, sensorHealth, _moduleStatusProvider ? &setup : nullptr);
    // Arming is not a CPU load measurement and a battery or IMU failsafe
    // is not a communications drop. State is sent by HEARTBEAT.
    (void)armed;
    (void)failsafe;
    const uint16_t loadPermille = 0;
    const uint16_t commDropPermille = 0;

    mavlink_msg_sys_status_pack(
        MAV_SYSTEM_ID, MAV_COMPONENT_ID, &msg,
        fields.present,
        fields.enabled,
        fields.healthy,
        loadPermille,
        __atomic_load_n(&_batteryMv, __ATOMIC_ACQUIRE),
        battery_current,
        battery_remaining,
        commDropPermille, 0, 0, 0, 0, 0,
        0, 0, 0
    );

    _sendMessage(msg);
}

void MavlinkHandler::sendVfrHud(const FlightData& data) {
    mavlink_message_t msg;
    int16_t heading = std::isfinite(data.yaw) ? (int16_t)std::fmod(data.yaw, 360.0f) : 0;
    while (heading < 0) heading += 360;
    while (heading >= 360) heading -= 360;
    const uint16_t throttleUs = constrain(data.throttle, (uint16_t)PWM_MIN, (uint16_t)PWM_MAX);
    const int16_t throttlePercent = (int16_t)(((uint32_t)(throttleUs - PWM_MIN) * 100u) /
                                              (PWM_MAX - PWM_MIN));

    mavlink_msg_vfr_hud_pack(
        MAV_SYSTEM_ID, MAV_COMPONENT_ID, &msg,
        0.0f,
        0.0f,
        heading,
        throttlePercent,
        data.altitudeM,
        data.verticalSpeedMps
    );
    _sendMessage(msg);
}

void MavlinkHandler::sendGpsRawInt() {
    mavlink_message_t msg;
    GpsProtocol::pack(msg, MAV_SYSTEM_ID, MAV_COMPONENT_ID,
                      _gpsProvider ? _gpsProvider() : GpsStatus{}, millis());
    _sendMessage(msg);
}

void MavlinkHandler::sendMissionCountZero(uint8_t targetSystem, uint8_t targetComponent) {
    mavlink_message_t msg;
    mavlink_msg_mission_count_pack(
        MAV_SYSTEM_ID, MAV_COMPONENT_ID, &msg,
        targetSystem,
        targetComponent,
        0,
        MAV_MISSION_TYPE_MISSION,
        0
    );
    _sendMessage(msg);
}

void MavlinkHandler::sendCommandAck(uint16_t command, uint8_t result, int32_t resultParam2,
                                    uint8_t targetSystem, uint8_t targetComponent) {
    mavlink_message_t msg;
    mavlink_msg_command_ack_pack(
        MAV_SYSTEM_ID, MAV_COMPONENT_ID, &msg,
        command,
        result,
        0,
        resultParam2,
        targetSystem,
        targetComponent
    );
    _sendMessage(msg);
}

void MavlinkHandler::sendStatusText(const char* text, uint8_t severity) {
    mavlink_message_t msg;

    char statustext[50] = {};
    strncpy(statustext, text, sizeof(statustext) - 1);

    mavlink_msg_statustext_pack(
        MAV_SYSTEM_ID, MAV_COMPONENT_ID, &msg,
        severity,
        statustext,
        0,
        0
    );

    _sendMessage(msg);
}

void MavlinkHandler::sendAutopilotVersion() {
    mavlink_message_t msg;
    uint8_t flightCustom[8] = {};
    uint8_t middlewareCustom[8] = {};
    uint8_t osCustom[8] = {};
    uint8_t uid2[18] = {};
    strncpy((char*)flightCustom, AEROPICO_VERSION, sizeof(flightCustom));

    mavlink_msg_autopilot_version_pack(
        MAV_SYSTEM_ID,
        MAV_COMPONENT_ID,
        &msg,
        0,
        AEROPICO_FLIGHT_SW_VERSION,
        0,
        0,
        0,
        flightCustom,
        middlewareCustom,
        osCustom,
        0,
        0,
        0,
        uid2
    );
    _sendMessage(msg);

    char line[50] = {};
    snprintf(line, sizeof(line), "FW_VERSION %s %s", AEROPICO_VERSION, AEROPICO_MCU);
    sendStatusText(line, MAV_SEVERITY_INFO);
}

bool MavlinkHandler::isGroundStationAlive() const {
    return _groundStationAlive;
}

void MavlinkHandler::_sendMessage(mavlink_message_t& msg) {
    mavlinkTransport.writeMessage(msg);
}

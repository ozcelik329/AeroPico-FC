#pragma once

#include "serial_model.h"
#include "telemetry/AeroPicoMavlinkCommands.h"
#include <common/mavlink.h>
#include <string>

struct SimStreamStats {
    uint32_t count = 0, firstMs = 0, lastMs = 0, maxGapMs = 0;

    void record(uint32_t nowMs) {
        if (count == 0) firstMs = nowMs;
        else maxGapMs = std::max(maxGapMs, nowMs - lastMs);
        lastMs = nowMs;
        ++count;
    }
    uint32_t ageMs(uint32_t nowMs) const { return count ? nowMs - lastMs : UINT32_MAX; }
    void report(const char* name, uint32_t nowMs) const {
        std::printf("%s count=%u first_ms=%u last_ms=%u max_gap_ms=%u",
                    name, count, firstMs, lastMs, maxGapMs);
        if (count) std::printf(" age_ms=%u", ageMs(nowMs));
        std::putchar('\n');
    }
};

// GCS endpoint. Its encoder and decoder own their MAVLink state so running
// the host and the controller in one process cannot share protocol channels.
class SimGcs {
    static constexpr uint8_t hostId = 255, hostComponent = MAV_COMP_ID_MISSIONPLANNER;
    static constexpr uint8_t vehicleId = 1, vehicleComponent = MAV_COMP_ID_AUTOPILOT1;
    mavlink_status_t rxStatus = {}, txStatus = {};
    mavlink_message_t rxBuffer = {}, message = {};
    uint32_t lastPollMs = 0, session = 0;

    bool idle() const {
        return rxStatus.parse_state == MAVLINK_PARSE_STATE_IDLE ||
               rxStatus.parse_state == MAVLINK_PARSE_STATE_UNINIT;
    }
    void record(uint32_t nowMs) {
        ++frames;
        switch (message.msgid) {
            case MAVLINK_MSG_ID_HEARTBEAT:
                heartbeat.record(nowMs);
                mavlink_msg_heartbeat_decode(&message, &lastHeartbeat);
                break;
            case MAVLINK_MSG_ID_ATTITUDE:
                attitude.record(nowMs);
                mavlink_msg_attitude_decode(&message, &lastAttitude);
                break;
            case MAVLINK_MSG_ID_GPS_RAW_INT:
                gps.record(nowMs);
                mavlink_msg_gps_raw_int_decode(&message, &lastGps);
                break;
            case MAVLINK_MSG_ID_RC_CHANNELS:
                rc.record(nowMs);
                mavlink_msg_rc_channels_decode(&message, &lastRc);
                break;
            case MAVLINK_MSG_ID_SYS_STATUS:
                sysStatus.record(nowMs);
                mavlink_msg_sys_status_decode(&message, &lastSysStatus);
                break;
            case MAVLINK_MSG_ID_COMMAND_ACK:
                ack.record(nowMs);
                mavlink_msg_command_ack_decode(&message, &lastAck);
                if (lastAck.result == MAV_RESULT_ACCEPTED) ++acceptedAcks;
                else if (lastAck.result == MAV_RESULT_IN_PROGRESS) ++inProgressAcks;
                else ++rejectedAcks;
                break;
            case MAVLINK_MSG_ID_PARAM_VALUE:
                params.record(nowMs);
                mavlink_msg_param_value_decode(&message, &lastParam);
                break;
            case MAVLINK_MSG_ID_STATUSTEXT: {
                statusText.record(nowMs);
                mavlink_statustext_t status = {};
                mavlink_msg_statustext_decode(&message, &status);
                lastStatusText.assign(status.text, std::find(status.text, status.text + sizeof(status.text), '\0'));
                break;
            }
        }
    }
    bool inject(const mavlink_message_t& m) {
        uint8_t packet[MAVLINK_MAX_PACKET_LEN];
        const size_t n = mavlink_msg_to_send_buffer(packet, &m);
        return Serial.inject(packet, n);
    }

  public:
    mavlink_gps_raw_int_t lastGps{};
    SimStreamStats gps, heartbeat, attitude, rc, sysStatus, ack, params, statusText;
    uint32_t frames = 0, badFrames = 0, interruptedFrames = 0;
    uint32_t acceptedAcks = 0, rejectedAcks = 0, inProgressAcks = 0;
    uint64_t textBytes = 0;
    std::string rawText, lastStatusText;
    mavlink_heartbeat_t lastHeartbeat = {};
    mavlink_attitude_t lastAttitude = {};
    mavlink_rc_channels_t lastRc = {};
    mavlink_sys_status_t lastSysStatus = {};
    mavlink_command_ack_t lastAck = {};
    mavlink_param_value_t lastParam = {};

    void poll(uint32_t nowMs) {
        lastPollMs = nowMs;
        if (session != Serial.session) {
            if (!idle()) ++interruptedFrames;
            rxStatus = {};
            rxBuffer = {};
            session = Serial.session;
        }
        for (int c = Serial.hostRead(); c >= 0; c = Serial.hostRead()) {
            // Boot and health logs are plain text between complete frames.
            // While a frame is open, every byte belongs to the MAVLink parser.
            if (idle() && c != MAVLINK_STX && c != MAVLINK_STX_MAVLINK1) {
                rawText.push_back(static_cast<char>(c));
                ++textBytes;
                continue;
            }
            const uint8_t result = mavlink_frame_char_buffer(
                &rxBuffer, &rxStatus, static_cast<uint8_t>(c), &message, nullptr);
            if (result == MAVLINK_FRAMING_OK) record(nowMs);
            else if (result != MAVLINK_FRAMING_INCOMPLETE || idle()) ++badFrames;
        }
    }

    bool sendHeartbeat() {
        mavlink_message_t m = {};
        mavlink_msg_heartbeat_pack_status(hostId, hostComponent, &txStatus, &m,
            MAV_TYPE_GCS, MAV_AUTOPILOT_INVALID, 0, 0, MAV_STATE_ACTIVE);
        return inject(m);
    }
    bool requestParams() {
        mavlink_message_t m = {};
        mavlink_msg_param_request_list_pack_status(
            hostId, hostComponent, &txStatus, &m, vehicleId, vehicleComponent);
        return inject(m);
    }
    bool command(uint16_t id, float p1, float p2 = 0, float p3 = 0, float p4 = 0) {
        mavlink_message_t m = {};
        mavlink_msg_command_long_pack_status(hostId, hostComponent, &txStatus, &m,
            vehicleId, vehicleComponent, id, 0, p1, p2, p3, p4, 0, 0, 0);
        return inject(m);
    }
    bool servoTest(uint8_t surface, uint16_t pulseUs, uint16_t durationMs) {
        return command(MAV_CMD_USER_1, AEROPICO_CMD_SERVO_TEST, surface, pulseUs, durationMs);
    }
    bool arm(bool enable, bool force = false) {
        return command(MAV_CMD_COMPONENT_ARM_DISARM, enable ? 1.0f : 0.0f, force ? 21196.0f : 0.0f);
    }
    void report() const {
        heartbeat.report("HEARTBEAT", lastPollMs);
        attitude.report("ATTITUDE", lastPollMs);
        rc.report("RC_CHANNELS", lastPollMs);
        sysStatus.report("SYS_STATUS", lastPollMs);
        ack.report("COMMAND_ACK", lastPollMs);
        params.report("PARAM_VALUE", lastPollMs);
        statusText.report("STATUSTEXT", lastPollMs);
        std::printf("frames=%u bad_frames=%u interrupted_frames=%u text_bytes=%llu "
                    "accepted=%u rejected=%u in_progress=%u\n",
                    frames, badFrames, interruptedFrames, static_cast<unsigned long long>(textBytes),
                    acceptedAcks, rejectedAcks, inProgressAcks);
    }
};

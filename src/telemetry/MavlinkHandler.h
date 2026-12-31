#ifndef MAVLINK_HANDLER_H
#define MAVLINK_HANDLER_H

#include <Arduino.h>
#include <common/mavlink.h>
#include "../types.h"
#include "AeroPicoMavlinkCommands.h"
#include "MavlinkTransport.h"
#include "MavlinkModuleStatus.h"
#include "GpsProtocol.h"

#define MAV_SYSTEM_ID    1
#define MAV_COMPONENT_ID MAV_COMP_ID_AUTOPILOT1

// Stream frekansları (ms)
#define STREAM_HEARTBEAT_MS        1000  // 1 Hz
#define STREAM_ATTITUDE_DEFAULT_MS  100  // 10 Hz
#define STREAM_RC_DEFAULT_MS        200  // 5 Hz
#define STREAM_SYS_DEFAULT_MS       500  // 2 Hz

class MavlinkHandler {
  public:
    using FlightDataProvider = bool (*)(FlightData& out);
    using ArmStateProvider = bool (*)();
    using ArmCommandHandler = bool (*)(bool arm, bool force, char* reason, size_t reasonLen);
    using ServiceCommandHandler = uint8_t (*)(uint16_t action, float p2, float p3, float p4,
                                              char* reason, size_t reasonLen);
    using RCOverrideHandler = void (*)(uint16_t aileron, uint16_t elevator, uint16_t throttle, uint16_t rudder);
    using ClearRCOverrideHandler = void (*)();
    using ModuleStatusProvider = MavlinkModuleStatus (*)();
    using SensorCapabilityProvider = uint16_t (*)();

    void init(uint32_t baud = TELEMETRY_UART_BAUD);
    void update();
    void setFlightDataProvider(FlightDataProvider provider) { _flightDataProvider = provider; }
    void setArmStateProvider(ArmStateProvider provider) { _armStateProvider = provider; }
    void setArmCommandHandler(ArmCommandHandler handler) { _armCommandHandler = handler; }
    void setServiceCommandHandler(ServiceCommandHandler handler) { _serviceCommandHandler = handler; }
    void setRCOverrideHandler(RCOverrideHandler handler) { _rcOverrideHandler = handler; }
    void setClearRCOverrideHandler(ClearRCOverrideHandler handler) { _clearRCOverrideHandler = handler; }
    void setModuleStatusProvider(ModuleStatusProvider provider) { _moduleStatusProvider = provider; }
    void setSensorCapabilityProvider(SensorCapabilityProvider provider) { _sensorCapabilityProvider = provider; }
    void setRCOverrideEnabled(bool enabled) { _rcOverrideEnabled = enabled; }
    void setRCOverrideAllowedWhileArmed(bool allowed) { _rcOverrideAllowedWhileArmed = allowed; }
    void setStreamRates(uint8_t attitudeHz, uint8_t rcHz, uint8_t sysStatusHz);

    void setBatteryMillivolts(uint16_t mv) { __atomic_store_n(&_batteryMv, mv, __ATOMIC_RELEASE); }
    void sendHeartbeat();
    void sendAttitude(float roll, float pitch, float yaw,
                      float rollRate, float pitchRate, float yawRate);
    void sendRCChannels(uint16_t ch1, uint16_t ch2,
                        uint16_t ch3, uint16_t ch4);
    void sendSysStatus(bool armed, bool failsafe, SensorHealth sensorHealth);
    void sendVfrHud(const FlightData& data);
    void sendGpsRawInt();
    using GpsProvider = GpsStatus (*)();
    void setGpsHandlers(GpsProvider provider, GpsProtocol::Stage stage) {
        _gpsProvider = provider;
        _stageWaypoint = stage;
    }
    void sendMissionCountZero(uint8_t targetSystem, uint8_t targetComponent);
    void sendCommandAck(uint16_t command, uint8_t result, int32_t resultParam2 = 0,
                        uint8_t targetSystem = 0, uint8_t targetComponent = 0);
    void sendStatusText(const char* text, uint8_t severity = MAV_SEVERITY_WARNING);
    void sendAutopilotVersion();

    bool isGroundStationAlive() const;

#ifdef UNIT_TEST
    void handleRCOverrideForTest(uint16_t ch1, uint16_t ch2, uint16_t ch3, uint16_t ch4) {
        _applyRCOverrideRaw(ch1, ch2, ch3, ch4);
    }

    void handleRCOverrideMessageForTest(uint8_t targetSystem, uint8_t targetComponent,
                                                        uint16_t ch1, uint16_t ch2, uint16_t ch3, uint16_t ch4) {
        mavlink_message_t msg;
        mavlink_msg_rc_channels_override_pack(
            MAV_SYSTEM_ID,
            MAV_COMPONENT_ID,
            &msg,
            targetSystem,
            targetComponent,
            ch1,
            ch2,
            ch3,
            ch4,
            UINT16_MAX,
            UINT16_MAX,
            UINT16_MAX,
            UINT16_MAX,
            UINT16_MAX,
            UINT16_MAX,
            UINT16_MAX,
            UINT16_MAX,
            UINT16_MAX,
            UINT16_MAX,
            UINT16_MAX,
            UINT16_MAX,
            UINT16_MAX,
            UINT16_MAX
        );
        _handleMessage(msg);
    }
    void handleMessageForTest(mavlink_message_t& msg) { _handleMessage(msg); }
#endif

  private:
    void _parse(uint8_t byte);
    void _handleMessage(mavlink_message_t& msg);
    void _applyRCOverrideRaw(uint16_t ch1, uint16_t ch2, uint16_t ch3, uint16_t ch4);
    void _handleCommandLong(const mavlink_message_t& msg);
    bool _targetsThisVehicle(uint8_t targetSystem, uint8_t targetComponent) const;
    void _sendMessage(mavlink_message_t& msg);

    mavlink_message_t _msg;
    mavlink_status_t  _status;

    uint32_t _usbSession = 0;
    uint16_t _batteryMv = UINT16_MAX;
    uint32_t _lastGroundStationHeartbeat = 0;
    bool     _groundStationAlive         = false;
    FlightDataProvider _flightDataProvider = nullptr;
    ArmStateProvider _armStateProvider = nullptr;
    ArmCommandHandler _armCommandHandler = nullptr;
    ServiceCommandHandler _serviceCommandHandler = nullptr;
    RCOverrideHandler _rcOverrideHandler = nullptr;
    ClearRCOverrideHandler _clearRCOverrideHandler = nullptr;
    GpsProvider _gpsProvider = nullptr;
    GpsProtocol::Stage _stageWaypoint = nullptr;
    ModuleStatusProvider _moduleStatusProvider = nullptr;
    SensorCapabilityProvider _sensorCapabilityProvider = nullptr;
    bool _rcOverrideEnabled = false;
    bool _rcOverrideAllowedWhileArmed = false;

    // Stream zamanlayıcıları
    uint32_t _lastHeartbeatSent   = 0;
    uint32_t _lastAttitudeSent    = 0;
    uint32_t _lastRCSent          = 0;
    uint32_t _lastSysStatusSent   = 0;
    uint32_t _lastGpsSent         = 0;
    bool     _sentVersionToGcs    = false;
    uint16_t _attitudePeriodMs    = STREAM_ATTITUDE_DEFAULT_MS;
    uint16_t _rcPeriodMs          = STREAM_RC_DEFAULT_MS;
    uint16_t _sysStatusPeriodMs   = STREAM_SYS_DEFAULT_MS;
};

extern MavlinkHandler mavlink;

#endif

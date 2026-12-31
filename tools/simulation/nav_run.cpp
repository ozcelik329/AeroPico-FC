// Production boot, storage, UART driver, SBUS, MAVLink and control tasks.
// The only positive fixes are decoded from captured GPSD receiver sentences.
// No host code writes health flags, GPS state, arm state or a heartbeat.
#include "main.cpp"
#include "hardware/i2c.h"
#include "hardware/adc.h"
#include "hardware/flash.h"
#include "hardware/pio.h"
#include "hardware/gpio.h"
#include "scheduler.h"
#include "port.h"
#include <array>
#include <fstream>
#include <string>
#include <vector>

namespace {
SimGcs host;
FILE* logFile;
void record(const uint8_t* data, uint16_t size) {
    const uint32_t ms = millis();
    assert(fwrite(&ms, 4, 1, logFile) == 1);
    assert(fwrite(&size, 2, 1, logFile) == 1);
    if (size) assert(fwrite(data, 1, size, logFile) == size);
}
void waypoint(int32_t x, int32_t y, float radius) {
    mavlink_message_t message{};
    mavlink_msg_command_int_pack(255, MAV_COMP_ID_MISSIONPLANNER, &message,
        1, 1, MAV_FRAME_GLOBAL, MAV_CMD_USER_2, 0, 0, radius, 0, 0, 0, x, y, 0);
    uint8_t bytes[MAVLINK_MAX_PACKET_LEN]{};
    const auto n = mavlink_msg_to_send_buffer(bytes, &message);
    assert(Serial.inject(bytes, n));
}
void checkAck(uint16_t command, uint8_t result, int action) {
    assert(host.lastAck.command == command && host.lastAck.result == result);
    assert(host.lastAck.result_param2 == action && host.lastAck.target_system == 255);
    assert(host.lastAck.target_component == MAV_COMP_ID_MISSIONPLANNER);
}
std::vector<std::string> load(const char* file) {
    std::ifstream input(file);
    std::string line;
    std::vector<std::string> lines;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line + "\r\n");
    }
    return lines;
}
}

int main(int argc, char** argv) {
    assert(argc == 3);
    const std::string test = argv[1];
    const bool bench = BootProfile::inhibitPwm;
    const bool outputs = GpsRuntime::controlsEnabled();
    const bool endurance = test == "all-modules";
    const auto stationary = load("gpsd/zed-f9p.nmea");
    assert(stationary.size() == 655);
    const int end = endurance ? 660000 : 12500;
    const bool weak = test == "weak";
    const bool missing = test == "no-fix";
    const bool invalid = weak || missing;
    const auto data = load("gpsd/bt451.nmea");
    const auto demo = load("gpsd/garmin-geko201.nmea");
    assert(data.size() == 7 && demo.size() == 1);
    logFile = fopen(argv[2], "wb");
    assert(logFile);
    Serial.capture = record;
    mockAcceptTimer = true;
    memset(simFlash, 0xff, sizeof simFlash);
    simI2c::reset();
    simI2c::onTransfer = busDelay;
    wire::sink = port::receive;

    // Configure GPS through a real flash journal before the production boot.
    ParamManager saved;
    saved.setStorage(&paramStorage);
    assert(saved.setParamByName("EN_GPS", 1));
    assert(saved.setParamByName("TYPE_GPS", 1));
    if (endurance) {
        assert(saved.setParamByName("TYPE_BATT", 1));
        assert(saved.setParamByName("EN_BATT", 1));
    }
    assert(saved.savePersistent());
    setup();
    assert(gpsRuntime.enabled() && Serial2.rxPin == 9 && Serial2.txPin == 8);
    assert(Serial2.baud == 9600 && Serial2.beginCount == 1);
    start(flight, flightTaskHandle);
    start(telem, telemetryTaskHandle);
    start(sensors, sensorTaskHandle);

    const uint64_t startUs = simUs;
    uint64_t alarm = simUs + 2000;
    std::string rx;
    unsigned navMs = 0, outputMs = 0, changed = 0, noFixMs = 0, ackCount = 0;
    bool autoSeen = false, rthSeen = false, glideSeen = false, seenHome = false;
    bool blocked = false;
    GpsReason previous = GpsReason::Disarmed;
    unsigned observedMs = 0, requests = 0;
    uint32_t maxGpsAge = 0;
    for (int ms = 0; ms <= end; ++ms) {
        const uint64_t tick = startUs + uint64_t(ms) * 1000;
        simUs = tick;
        Serial.beginStep();
        // UART 8N1 serialized at 9600 baud. Preserve UTC spacing in the moving excerpt.
        if (ms == 3200) rx = data[0];
        if (ms == 4200) rx = demo[0];
        if (ms == 5000 && missing) rx = data[0];
        if (ms == 5000 && weak) rx = data[1];
        if (endurance && ms >= 5000 && ms < end && ms % 1000 == 0) {
            assert(rx.empty());
            rx = stationary.at((ms - 5000) / 1000);
        }
        if (!endurance && ms >= 5000 && ms <= 7000 && ms % 500 == 0 && !invalid)
            rx = data[2 + (ms - 5000) / 500];
        if (ms == 8200 && test == "duplicate") rx = data.back();
        if (ms == 8100 && test == "loss") rx = data[0];
        if (ms == 8300 && test == "loss") rx = data[1];
        if (!rx.empty() && ms % 25 != 0) {
            assert(Serial2.receive(uint8_t(rx.front())));
            rx.erase(0, 1);
        }
        if (ms == 8100 && test == "overflow") {
            for (unsigned k = 0; k < 129; ++k) Serial2.receive('x');
        }
        if (ms % 10 == 0 && sensorBootComplete) {
            const bool override = test == "pilot" && ms >= 8100 && ms < 8200;
            const bool release = endurance || ms < 6850;
            const uint16_t nav = (release || test == "glide") ? 172 : test == "rth" ? 1811 : 992;
            const uint16_t glide = !release && test == "glide" ? 1811 : 172;
            const bool lost = test == "rc" && ms >= 8100 && ms < 8300;
            assert(simSbus::frame(override ? 1450 : 992, 992, ms < 6500 || ms >= end - 1100 ? 172 : 800,
                                  992, 1811, lost, false, nav, glide));
        }
        if (ms == 2050) assert(host.command(MAV_CMD_REQUEST_MESSAGE, MAVLINK_MSG_ID_AUTOPILOT_VERSION));
        if (ms == 2150 || (endurance && ms % 15000 == 10000)) {
            assert(host.requestParams());
            ++requests;
        }
        // This byte stream never leaves the simulator. Require a permanent
        // rejection after sensor boot as well as a completely idle PWM block.
        if (bench && ms == 3400) assert(host.servoTest(1, 1600, 700));
        if (bench && ms == 3580) {
            assert(host.lastAck.command == MAV_CMD_USER_1 && host.lastAck.result == MAV_RESULT_DENIED);
            assert(!SystemTimer::servoTestActive());
        }
        if (ms == 3600) waypoint(557815525, 235787688, 300);
        if (ms == 3900) waypoint(0, 0, 0);
        if (ms == 4550) waypoint(557815525, 235787688, test == "stale" ? 300.5f : 300.0f);
        if (ms == 5950) assert(host.arm(true));
        if (ms == 7600 && !bench && !invalid) waypoint(0, 0, 0);
        if (ms == end - 800) assert(host.arm(false));
        wire::tick();
        dispatch(telem);
        dispatch(flight);
        dispatch(sensors);
        if (simUs == alarm) {
            if (bench) {
                assert(!mockTimer);  // No PWM initialization or alarm in pico_bench.
            } else {
                assert(mockTimer && mockPeriod == -2000);
                mockTimer(nullptr);
            }
            alarm += 2000;
        }
        while (sensors.wake < tick + 1000) {
            assert(sensors.wake > simUs);
            simUs = sensors.wake;
            dispatch(sensors);
        }
        host.poll(millis());
        assert(!wdtTimeout || millis() - wdtLast < wdtTimeout);
        assert(!host.badFrames && !port::bad);
        const auto status = gpsManager.status();
        const auto nav = gpsRuntime.guidance();
        FlightData frame{};
        const bool published = flightManager.peekLatest(frame);
        if (nav.reason != previous || host.ack.count != ackCount || ms % (endurance ? 60000 : 2000) == 0) {
            previous = nav.reason;
            ackCount = host.ack.count;
            printf("ms=%d mode=%s fix=%u usable=%d course=%d home=%d wp=%d arm=%d ack=%u/%d/%d\n",
               ms, GpsGuidance::reasonToken(nav.reason), unsigned(host.lastGps.fix_type),
               gpsManager.isAvailable(millis()), status.courseValid, nav.homeSet,
               nav.waypointSet, frame.armed, host.lastAck.command, host.lastAck.result,
               host.lastAck.result_param2);
            fflush(stdout);
        }
        if (bench) for (auto& sm : simServo::machines) assert(!sm.enabled && !sm.initCount);
        if (ms == 3800) checkAck(MAV_CMD_USER_2, MAV_RESULT_ACCEPTED, 1);
        if (ms == 4100) checkAck(MAV_CMD_USER_2, MAV_RESULT_ACCEPTED, 2);
        if (ms == 4850) checkAck(MAV_CMD_USER_2, MAV_RESULT_ACCEPTED, 1);
        if (ms == 5700) {
            assert(host.gps.count && host.lastGps.satellites_visible == UINT8_MAX);
            assert(host.lastGps.fix_type == (missing ? GPS_FIX_TYPE_NO_FIX : GPS_FIX_TYPE_2D_FIX));
            if (endurance) {
                assert(host.lastGps.lat == -458775917 && host.lastGps.lon == 1705001260);
            } else if (!invalid) {
                assert(host.lastGps.lat > 557800000 && host.lastGps.lat < 557810000);
                assert(host.lastGps.lon > 235780000 && host.lastGps.lon < 235790000);
                assert(host.lastGps.eph <= 128 && host.lastGps.eph >= 126);
            }
        }
        if (ms == 6300) {
            assert(host.lastAck.command == MAV_CMD_COMPONENT_ARM_DISARM);
            assert((host.lastAck.result == MAV_RESULT_ACCEPTED) == (!bench && !invalid));
            assert(flightManager.isArmed() == (!bench && !invalid));
        }
        if (ms == 7900 && !bench && !invalid) checkAck(MAV_CMD_USER_2, MAV_RESULT_DENIED, 2);
        if (ms < 5000 || invalid) assert(!gpsManager.isAvailable(millis()));
        if (invalid || bench) assert(!nav.active && !frame.guidanceActive && !frame.armed);
        if (nav.homeSet) seenHome = true;
        if (endurance && ms >= 6500 && ms < end - 1100) {
            assert(published && !frame.timingExceeded && !frame.batteryCritical);
            // A disabled actuator path must stay visible in diagnostics.
            assert(frame.actuatorFault == bench && frame.failsafe == bench);
            assert(bench ? !frame.armed : frame.armed);
            assert(!nav.active && !frame.guidanceActive);
            assert(hasFreshAttitude(frame, micros()) && rxManager.isValid());
            assert(sensorManager.hasBaro() && sensorManager.hasMag());
            assert(gpsUsable(status, millis()) && !status.checksumErrors);
            assert(host.lastGps.fix_type == GPS_FIX_TYPE_2D_FIX && host.lastSysStatus.voltage_battery == 12002);
            constexpr uint32_t expected = MAV_SYS_STATUS_SENSOR_3D_GYRO | MAV_SYS_STATUS_SENSOR_3D_ACCEL |
                MAV_SYS_STATUS_SENSOR_ABSOLUTE_PRESSURE | MAV_SYS_STATUS_SENSOR_3D_MAG |
                MAV_SYS_STATUS_SENSOR_RC_RECEIVER | MAV_SYS_STATUS_SENSOR_GPS;
            assert((host.lastSysStatus.onboard_control_sensors_health & expected) == expected);
            maxGpsAge = std::max(maxGpsAge, millis() - status.lastFixMs);
            ++observedMs;
        }
        if (nav.active) {
            assert(published && frame.armed && !frame.failsafe && !blocked);
            assert(frame.guidanceActive == outputs);
            assert(ms >= 7100 && ms < 11800);
            autoSeen |= nav.mode == GpsMode::Auto;
            rthSeen |= nav.mode == GpsMode::ReturnHome;
            glideSeen |= nav.mode == GpsMode::EmergencyGlide;
            if (nav.mode != GpsMode::EmergencyGlide) {
                assert(nav.homeSet && gpsManager.isAvailable(millis()));
                assert(std::abs(nav.targetRollDeg) <= 15);
            }
            ++navMs;
            if (frame.guidanceActive) {
                ++outputMs;
                if (ms > 7250 && ms < 8050 && simServo::pulse(16) != 1500) ++changed;
                if (test == "glide" && ms > 7200)
                    assert(frame.throttle == PWM_MIN && simServo::pulse(19) == PWM_MIN);
            }
        } else {
            assert(!frame.guidanceActive);
            if (navMs) blocked = true;
        }
        if (ms >= 8200 && (test == "pilot" || test == "rc" || test == "overflow" || test == "loss"))
            assert(!nav.active);
        if (ms >= 10150 && test != "glide") assert(!nav.active);
        if (!endurance && ms >= 10900 && test != "loss") {
            assert(host.lastGps.fix_type == GPS_FIX_TYPE_NO_GPS);
            assert(!(host.lastSysStatus.onboard_control_sensors_health & MAV_SYS_STATUS_SENSOR_GPS));
            ++noFixMs;
        }
    }
    fclose(logFile);
    if (endurance) {
        assert(observedMs == 652400 && maxGpsAge < 1050 && adcReads > 50000);
        assert(gpsManager.status().fix.utcMs == 5397000);  // 01:29:57 UTC
        assert(!navMs && !outputMs && seenHome == !bench);
        assert(host.gps.maxGapMs < 600 && host.heartbeat.count >= 659);
        assert(!port::gaps && !mavlinkTransport.usbDroppedPackets() && !blackbox.droppedRecords());
        printf("ALL observed_ms=%u max_fix_age_ms=%u adc=%llu lists=%u max_hb_gap_ms=%u GPS_gap_ms=%u\n",
            observedMs, maxGpsAge, (unsigned long long)adcReads, requests,
            host.heartbeat.maxGapMs, host.gps.maxGapMs);
    } else if (!bench && !invalid) {
        assert(seenHome && navMs > 700 && (outputs ? outputMs == navMs : outputMs == 0));
        if (test == "rth") assert(rthSeen && !autoSeen);
        else if (test == "glide") assert(glideSeen && !autoSeen);
        else assert(autoSeen && !glideSeen);
        if (outputs && test != "glide") assert(changed > 0);
        if (test == "duplicate" || test == "stale") assert(noFixMs && navMs > 2200 && navMs < 3100);
        assert(!gpsRuntime.guidance().waypointSet);
    }
    assert(!flightManager.isArmed() && !gpsRuntime.guidance().homeSet);
    assert(host.params.count == requests * PARAM_COUNT);
    assert(host.heartbeat.count >= 10 && host.heartbeat.maxGapMs < 1100);
    assert(host.attitude.count && host.sysStatus.count && host.rc.count && port::records);
    assert(simI2c::mpu.samples && simI2c::mag.samples && simI2c::baro.samples);
    assert(!Serial1.droppedBytes && Serial2.droppedBytes == (test == "overflow" ? 1u : 0u));
    assert(!port::bad && !port::lost && !host.badFrames);
    printf("PASS %s bench=%d outputs=%d nav_ms=%u applied_ms=%u hb=%u gps=%u log=%u\n",
           test.c_str(), bench, outputs, navMs, outputMs, host.heartbeat.count, host.gps.count, port::records);
}

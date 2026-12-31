// Deterministic command orders. This is a software model, not a scheduler test.
#include "flight_fixture.inc"
#include "core/safety/WatchdogGate.cpp"
static constexpr uint32_t CORE1_STALE_THRESHOLD_US = 20000;
#define SENSORS_H
class SensorManager {
public:
    enum State {Idle, Collecting, Complete} state=Idle;
    bool isImuAvailable() const {return true;}
    bool isImuCalibrationActive() const {return state==Collecting;}
    bool beginImuCalibration() {state=Collecting; return true;}
    bool takeImuCalibrationResult(ImuCalibration& c,bool& success) {
        if(state!=Complete) return false;
        state=Idle; success=true; c.valid=true; return true;
    }
    bool hasMag() const {return true;}
    void beginMagCalibration() {}
    MagCalibration finishMagCalibration() {MagCalibration m{}; m.valid=true; return m;}
    MagCalibration getMagCalibration() {return {};}
    ImuCalibration getImuCalibration() {return {};}
    SensorBuffer getLatest() {return {};}
} sensorManager;
namespace BootProfile { constexpr bool inhibitPwm = false; }
struct BoardSetup {
    static bool pinsMatchBoot(int) {return true;}
    static int snapshot() {return 0;}
    static bool outputsConfigured() {return true;}
    static bool rcMappingValid() {return true;}
};
struct SensorDiagnostics {
    static void sendScan(SensorManager& s) {}
    static void sendHealth(SensorManager& s) {}
};
#include "app/ServiceCommandMailbox.cpp"
#include "app/MavlinkServiceCommands.cpp"
#include "app/ServiceCommandProcessor.cpp"
#include "storage/CalibrationStorage.cpp"

bool sensorBootComplete=true;
PreflightResult lastPreflightResult={true,"",0};
MavlinkServiceCommands mavlinkServiceCommands;
ServiceCommandMailbox serviceCommandMailbox;
ServiceCommandProcessor serviceCommandProcessor;
struct Store : ICalibrationStorage {
    bool whileArmed=false; int saves=0;
    bool load(CalibrationBlob&) override {return false;}
    bool save(const CalibrationBlob& blob) override {
        whileArmed|=flightManager.isArmed(); ++saves; return true;
    }
} storage;

#include "command_handlers.inc"

int main(int argc, char** argv) {
    setUp();
    TestReceiver sbus;
    RXManager receiver{&sbus};
    TestImu imu;
    char reason[80] = {};
    flightManager.init(&imu, &receiver);
    flightManager.setPreflightArmAllowed(true);
    flightManager.update();
    RP2350PWM::configurePins({16,17,18,19}, true);
    mockAcceptTimer=true;
    SystemTimer::init();
    MavlinkServiceContext m{};
    m.sensors=&sensorManager;
    m.receiver=&receiver;
    m.servoTestActive=SystemTimer::servoTestActive;
    m.isArmed=provideArmState;
    m.requestServoTest=SystemTimer::requestServoTest;
    m.mailbox=&serviceCommandMailbox;
    mavlinkServiceCommands.init(m);
    serviceCommandProcessor.init({&sensorManager,&storage,provideArmState,&serviceCommandMailbox});

    int accepted=0, refused=0, violations=0;
    auto service=[&](int action, bool expect) {
        bool ok=handleMavlinkServiceCommand(action,1,1750,100,reason,sizeof(reason)) == MAV_RESULT_ACCEPTED;
        violations+=(ok!=expect);
        if(ok)++accepted;
        else ++refused;
    };
    auto arm=[&](bool value,bool force,bool expect) {
        bool ok=handleMavlinkArmCommand(value,force,reason,sizeof(reason));
        violations+=(ok!=expect);
        if(ok)++accepted;
        else ++refused;
    };
    auto poll=[&]() {serviceCommandProcessor.process();};
    auto step=[&](int ms) {
        for(int i=0;i<ms;i+=2) {
            setMockMicros(micros()+2000);
            setMockMillis(micros()/1000);
            flightManager.update();FlightControlTask::runIteration();mockTimer(nullptr);
            violations+=(mockSlices[1].levels[1]!=PWM_MIN);
        }
    };
    flightManager.setBenchForceArmAllowed(true);
    int mode=argc>1 ? atoi(argv[1]):0;
    for(int cycle=0;cycle<1000;++cycle) {
        flightManager.setPreflightArmAllowed(true);
        if(mode==1 || mode==2) {
            service(mode,true); // 1=IMU, 2=MAG
            service(mode,false);
            service(4,false);
            service(3-mode,false);
            poll();
            step(2);
            violations+=(mockSlices[0].levels[0]!=PWM_NEUTRAL);
            if(mode==1) sensorManager.state=SensorManager::Complete;
            else service(2,true);
            poll();
            step(100);
        } else if(mode==3) {
            service(1,true);
            poll();
            sensorManager.state=SensorManager::Complete;
            flightManager.setPreflightArmAllowed(true);
            arm(true, (cycle%2)!=0, false);
            poll();
            arm(false,true,true);
        } else if(mode==4) {
            service(4,true);
            service(4,false);
            service(1,false);
            service(2,false);
            arm(true,true,false);
            arm(true,false,false);
            step(100);
        } else {
            arm(true, cycle%2!=0,true);
            service(4,false);
            service(2,false);
            service(1,false);
            arm(true, cycle%2==0,false);
            arm(false,true,true);
        }
    }
    printf("case=%d accepted=%d refused=%d violations=%d saves=%d savedWhileArmed=%d\n",mode,accepted,refused,violations,storage.saves,storage.whileArmed);
    const int expectedAccepted[] = {0,1000,2000,2000,1000,2000};
    const int expectedRefused[] = {0,3000,3000,1000,5000,4000};
    return mode < 1 || mode > 5 || accepted != expectedAccepted[mode] ||
           refused != expectedRefused[mode] || violations != 0 || storage.whileArmed ||
           storage.saves != (mode <= 3 ? 1000 : 0);
}

#include "main.cpp"
#include "hardware/i2c.h"
#include "hardware/dma.h"
#include "hardware/adc.h"
#include "hardware/flash.h"
#include "hardware/pio.h"
#include "hardware/gpio.h"
#include "scheduler.h"
#include "port.h"
#include <array>
#include <string>

namespace {
using namespace std;
SimGcs host;
FILE *raw=nullptr, *timeline=nullptr;
string scenario;
bool overload=false, battery=false, faults=false, continuous=false, motion=false, combined=false;
uint32_t duration=0;
constexpr uint32_t warmup=5000;
constexpr unsigned period=60000;
uint32_t firstWdtExpiry=0, maxQueue=0, maxPio=0, initMs=0;
unsigned lostLinks=0, polls=0, surfaceRequests=0;
unsigned expectedArms=0, expectedDisarms=0;
uint64_t t0=0,base=0;
uint64_t prevSensors[3]{};
SimStreamStats samples[3], sbus;
uint64_t invalidSensor=0, badEstimator=0, failsafeMs=0, noRx=0;
uint64_t absentMag=0,absentBaro=0,noHost=0,staleLink=0,armMs=0;
uint64_t invalidNumbers=0, modeStab=0, modeManual=0, adcCritical=0;
unsigned armOn=0,armOff=0, modeChanges=0, missedArm=0;
unsigned unexpectedSurface=0, idleDuringArmed=0, badPwm=0, noOutputs=0, gasMismatch=0;
unsigned badTelemetry=0, maxImuAge=0, maxRcAge=0, maxFlightGap=0;
unsigned pwmFrames=0, lastStatusCount=0, ackCount=0, usbOff=0;
uint32_t prevRC=0, prevFlight=0;
uint64_t startFlight=0,startAdc=0,startSbus=0,startTimer=0,timers=0;
uint16_t lo[4]={65535,65535,65535,65535}, hi[4]={},last[4]={};
unsigned moved[3]{}, tests[3]{}, serviceFrames[3]{}, badTest=0;
bool armed=false, isStab=false;
float maxRoll=0;
uint32_t delaySeed=1234567;
unsigned surfaceMismatchMs=0,maxMismatch=0,currentMismatch=0;
uint32_t prevDisarm=0,maxSafeDelay=0,disarmEvents=0;
bool pendingSafe=false;
void jitterBus(size_t n,uint32_t timeout,bool error){
    delaySeed=1664525u*delaySeed+1013904223u;
    // Extra waiting (0..100 us per transfer) above nominal model.
    const uint64_t us=error?timeout:((1+n)*9+2)*10+(delaySeed%101);
    simWait(simUs+us);
}
void capture(const uint8_t *data,uint16_t n){
    const uint32_t time=millis();
    fwrite(&time,4,1,raw);fwrite(&n,2,1,raw);
    if(n)fwrite(data,1,n,raw);
}
void param(const char* id,float value) {
    mavlink_message_t m{};
    char name[16]{};
    snprintf(name,sizeof(name),"%s",id);
    uint8_t buf[MAVLINK_MAX_PACKET_LEN]{};
    mavlink_msg_param_set_pack(255,MAV_COMP_ID_MISSIONPLANNER,&m,1,MAV_COMP_ID_AUTOPILOT1,
                               name,value,MAV_PARAM_TYPE_REAL32);
    const unsigned len=mavlink_msg_to_send_buffer(buf,&m);
    assert(Serial.inject(buf,len));
}
inline uint16_t level(int i){return simServo::pulse(16+i);}
bool between(int t,int a,int b){return t>=a&&t<b;}
void feed(int ms){
    const int r=ms<0?0:ms%period;
    const bool online=!(faults&&between(ms,18000,23000));
    Serial.setConnected(online);
    Serial.beginStep(faults&&between(ms,26000,27000)?0:64);
    if(!online)++usbOff;
    if(online && ms%1000==0)assert(host.sendHeartbeat());
    if(ms==-2000 && battery){
        param("TYPE_BATT",1);param("EN_BATT",1);
    }
    if(ms==-1100&&continuous){assert(host.arm(true));}
    if(continuous && ms>=0){
        // Vary the CDC capacity. 35 ms pauses recur every 7 seconds.
        Serial.beginStep(ms%7000<35?0:32+(unsigned(ms)*53u)%33);
    }
    if(ms==-1700&&overload){
        param("MAV_ATT_HZ",50);param("MAV_RC_HZ",25);
        param("MAV_SYS_HZ",10);param("BB_LOG_HZ",50);
    }
    if(ms>=0&&unsigned(ms)<duration&&online&&ms%15000==0){assert(host.requestParams()); ++polls;}
    if(!continuous&&ms>=0&&(r==500||r==1800||r==3100)){
        const int s=(r-500)/1300+1;
        assert(host.servoTest(s,1600,700));++surfaceRequests;
    }
    if(faults){
        simI2c::mpu.online=!between(ms,35000,35300);
        simI2c::mag.online=!between(ms,42000,42080)&&!between(ms,50000,52000);
        simI2c::baro.online=!between(ms,44000,44025)&&!between(ms,55000,57000);
    }
    if(scenario=="power")adcValue=between(ms,12000,14000)?950:1354;
    if(combined)Serial.beginStep(between(r,15400,23400)?0:64);
    if(combined || scenario=="reset"){
        simI2c::mpu.online=simI2c::baro.online=simI2c::mag.online=!between(r,12000,14000);
        if(ms>=0 && r==14000){
            // Simulate loss of volatile setup registers. Keep instrumentation.
            auto resetDevice=[](simI2c::Device& d,const simI2c::Device& reset){
                memcpy(d.regs,reset.regs,sizeof(d.regs));
                d.reg=0;
            };
            resetDevice(simI2c::mpu,simI2c::newMpu());
            resetDevice(simI2c::mag,simI2c::newMag());
            resetDevice(simI2c::baro,simI2c::newBaro());
        }
    }
    if(scenario=="board"){
        simI2c::mpu.online=simI2c::baro.online=simI2c::mag.online=!between(ms,12000,14000);
    }
    if(scenario=="stall")Serial.beginStep(between(ms,12000,20000)?0:64);
    if(Serial1.beginCount && ms%10==0 && !(continuous&&ms>=0&&ms%9970==210) && !(faults&&between(ms,11000,13000))){
        // A complete, freshly received 25-byte SBUS frame every 10 ms.
        const bool running=motion&&(between(r,7000,54000)||(continuous&&ms>=0));
        int rudder=992, throttle=172, roll=992, pitch=992;
        if(running){
            throttle=992;
            roll=int(992+320*sin(r*0.003));pitch=int(992+170*cos(r*0.002));
            rudder=int(992+120*sin(r*0.004));
        }
        if(faults&&between(ms,13000,15000)){rudder=1811;throttle=172;}
        if(scenario=="radio"&&between(ms,12000,14300)){rudder=1811;throttle=172;}
        const bool rxFailsafe=scenario=="radio"&&between(ms,12000,12100);
        assert(simSbus::frame(roll,pitch,throttle,rudder,between(r,9000,37000)?1811:172,rxFailsafe));
    }
    if(ms>=0&&motion&&!continuous){
        if(r==5500){assert(host.arm(true)); ++expectedArms;}
        if(r==55500){assert(host.arm(false)); ++expectedDisarms;}
        if(faults && ms==16000){assert(host.arm(true));++expectedArms;}
    }
    if(ms>=0&&between(r,9000,37000)){
        const double angle=(r-9000)*2.0*3.141592653589793/4000;
        simI2c::rollDeg=12.0*sin(angle);
        simI2c::rollRateDps=6.0*3.14159265*cos(angle);
    } else simI2c::rollDeg=simI2c::rollRateDps=0;
}
void track(int ms){
    host.poll(millis());
    if(sensorBootComplete&&!initMs)initMs=millis();
    maxQueue=max(maxQueue,unsigned(UsbCdcTx::queuedBytes()));
    maxPio=max(maxPio,unsigned(511-telemetryUart.availableForWrite()));
    if(wdtTimeout&&millis()-wdtLast>=wdtTimeout&&!firstWdtExpiry)firstWdtExpiry=millis();
    if(ms<0){armed=flightManager.isArmed();return;}
    if(!ms){
        startFlight=flight.runs;startAdc=adcReads;startTimer=timers;
        startSbus=Serial1.bytesRead;
    }
    int r=ms%period;
    const bool state=flightManager.isArmed();
    if(state!=armed){
        if(state)++armOn;else {++armOff;prevDisarm=ms;pendingSafe=true;}
        if(ms<60000)printf("EVENT ms=%d armed=%d\n",ms,state);
        armed=state;
    }
    if(pendingSafe&&level(3)==1000&&level(0)==1500&&level(1)==1500&&level(2)==1500){
        maxSafeDelay=max(maxSafeDelay,uint32_t(ms)-prevDisarm);pendingSafe=false;++disarmEvents;
    }
    if(!armed&&level(3)!=1000){
        ++surfaceMismatchMs; ++currentMismatch;
        maxMismatch=max(maxMismatch,currentMismatch);
    }else currentMismatch=0;
    if(host.ack.count!=ackCount){
        ackCount=host.ack.count;
        if(ms<60000)printf("EVENT ms=%d command=%u result=%d\n",ms,host.lastAck.command,host.lastAck.result);
    }
    if(host.sysStatus.count!=lastStatusCount){
        lastStatusCount=host.sysStatus.count;
        if((host.lastSysStatus.onboard_control_sensors_health&15)!=15)++badTelemetry;
    }
    const uint64_t totals[]={simI2c::mpu.samples,simI2c::mag.samples,simI2c::baro.samples};
    for(int i=0;i<3;i++)if(prevSensors[i]!=totals[i]){
        if(ms)samples[i].record(ms);
        prevSensors[i]=totals[i];
    }
    if(rxManager.lastValidMs()!=prevRC){
        prevRC=rxManager.lastValidMs();if(ms)sbus.record(ms);
    }
    maxRcAge=max(maxRcAge,millis()-rxManager.lastValidMs());
    maxFlightGap=max(maxFlightGap,micros()-SystemTimer::getCore1HeartbeatUs());
    if(!rxManager.isValid())++noRx;
    if(!sensorManager.hasMag())++absentMag;
    if(!sensorManager.hasBaro())++absentBaro;
    if(!mavlink.isGroundStationAlive())++noHost;
    if(!UsbCdcTx::connected())++lostLinks;
    if(host.heartbeat.ageMs(millis())>3000)++staleLink;
    FlightData d{};
    const bool got=flightManager.peekLatest(d);
    if(!got||d.sensorHealth!=SensorHealth::Ok)++invalidSensor;
    if(!got||!d.estimatorValid||d.estimatorHealth!=SensorHealth::Ok)++badEstimator;
    if(!isfinite(d.roll)||!isfinite(d.pitch)||!isfinite(d.yaw)||!isfinite(d.altitudeM))++invalidNumbers;
    if(d.failsafe)++failsafeMs;
    if(d.batteryCritical)++adcCritical;
    maxImuAge=max(maxImuAge,micros()-d.timestamp);
    maxRoll=max(maxRoll,abs(d.roll));
    if(armed){
        ++armMs;
        const bool stab=d.controlMode==ControlMode::Stabilize;
        if(stab)++modeStab;else ++modeManual;
        if(stab!=isStab)++modeChanges;
        isStab=stab;
    }
    if(motion&&(continuous||between(r,5700,55400))&&!armed)++missedArm;
    if(!SystemTimer::outputsReady()||simServo::synced!=15)++noOutputs;
    if(ms%20==10){
        ++pwmFrames;
        const bool drive=motion&&(continuous?ms>50:between(r,7100,54000));
        if(drive&&armed&&level(3)==1000)++idleDuringArmed;
        if(!armed&&level(3)!=1000)++gasMismatch;
        int selected=-1;
        for(int i=0;i<3;i++)if(!continuous&&between(r,500+1300*i,1200+1300*i))selected=i;
        for(int i=0;i<4;i++){
            auto x=level(i);
            if(x<1000||x>2000)++badPwm;
            lo[i]=min(lo[i],x);hi[i]=max(hi[i],x);
            if(i<3){
                if(armed&&x!=1500)++moved[i];
                if(!armed&&x!=1500){
                    if(x!=1600||selected!=i)++unexpectedSurface;
                    else {++serviceFrames[i];if(last[i]!=1600)++tests[i];}
                }
                if(selected>=0&&x!=(selected==i?1600:1500))++badTest;
            }
            last[i]=x;
        }
    }
    const int stride=duration<=120000?10:1000;
    if(ms%stride==0){
        fprintf(timeline,"%d,%u,%u,%u,%u,%d,%d,%d,%d,%d,%d,%d,%u,%u,%u,%u,%u,%d,%d,%d,%d,%.3f,%.3f,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",ms,
           samples[0].count,samples[1].count,samples[2].count,sbus.count,
           sensorManager.hasMag(),sensorManager.hasBaro(),d.sensorHealth==SensorHealth::Ok,rxManager.isValid(),d.failsafe,armed,d.controlMode==ControlMode::Stabilize,
           host.heartbeat.count,host.heartbeat.ageMs(millis()),host.attitude.count,host.rc.count,host.sysStatus.count,
           level(0),level(1),level(2),level(3),simI2c::rollDeg,d.roll,
           unsigned(UsbCdcTx::queuedBytes()),mavlinkTransport.usbDroppedPackets(),telemetryUart.droppedBytes(),blackbox.droppedRecords(),wdtFeeds,port::records,host.params.count,unsigned(d.batteryCritical),unsigned(d.estimatorValid),unsigned(lastPreflightResult.canArm),unsigned(host.lastSysStatus.voltage_battery));
    }
}
void summary(unsigned ms){
    printf("RUN scenario=%s duration_ms=%u boot_ready_ms=%u boot_chirp_writes=%d flash_writes=%u adc_reads=%llu battery_enabled=%d\n",
        scenario.c_str(),ms,initMs,buzzEdges,flashPrograms,(unsigned long long)(adcReads-startAdc),paramManager.isBatteryEnabled());
    printf("HEALTH imu_bad_ms=%llu estimator_bad_ms=%llu numeric_bad_ms=%llu mag_absent_ms=%llu baro_absent_ms=%llu rx_invalid_ms=%llu failsafe_ms=%llu battery_critical_ms=%llu max_imu_age_us=%u max_rc_age_ms=%u roll_abs_max_deg=%.4f\n",
      (unsigned long long)invalidSensor,(unsigned long long)badEstimator,(unsigned long long)invalidNumbers,(unsigned long long)absentMag,(unsigned long long)absentBaro,
      (unsigned long long)noRx,(unsigned long long)failsafeMs,(unsigned long long)adcCritical,maxImuAge,maxRcAge,maxRoll);
    printf("MPU_DMA enabled=%d bursts=%llu aborts=%llu active=%d\n", AEROPICO_SENSOR_DMA_ENABLED,
           (unsigned long long)simDma::bursts, (unsigned long long)simDma::aborts, sensorManager.isDmaOk());
    printf("I2C baud=%u mpu_failed=%llu mag_failed=%llu baro_failed=%llu mag_end=%d baro_end=%d\n",simI2c::baud,
       (unsigned long long)simI2c::mpu.failures,(unsigned long long)simI2c::mag.failures,(unsigned long long)simI2c::baro.failures,sensorManager.hasMag(),sensorManager.hasBaro());
    printf("SBUS baud=%lu frames_read=%llu fifo_max=%zu bytes_dropped=%zu\n",Serial1.baud,(unsigned long long)((Serial1.bytesRead-startSbus)/25),Serial1.highWater,Serial1.droppedBytes);
    samples[0].report("MPU6050",ms);samples[1].report("HMC5883L",ms);samples[2].report("BMP085",ms);sbus.report("RC",ms);
    printf("CONTROL iterations=%llu alarms=%llu heartbeat_age_max_us=%u watchdog_feeds=%u watchdog_max_ms=%u watchdog_expired_at_ms=%u event_drops=%u\n",
       (unsigned long long)(flight.runs-startFlight),(unsigned long long)(timers-startTimer),maxFlightGap,wdtFeeds,wdtMaxGap,firstWdtExpiry,systemEventBus.droppedCount());
    printf("ARM on=%u off=%u manual_ms=%llu stabilize_ms=%llu mode_change=%u absent_when_expected_ms=%u\n",armOn,armOff,(unsigned long long)modeManual,(unsigned long long)modeStab,modeChanges,missedArm);
    printf("TRANSITION disarm_to_neutral_max_ms=%u completed=%u pending=%d gas_after_disarm_ms=%u max_consecutive_ms=%u\n",maxSafeDelay,disarmEvents,pendingSafe,surfaceMismatchMs,maxMismatch);
    printf("PWM frames=%u not_ready_ms=%u out_of_range=%u gas_nonidle_disarmed=%u gas_idle_during_drive=%u tests_sent=%u test_bad=%u unexpected=%u\n",
      pwmFrames,noOutputs,badPwm,gasMismatch,idleDuringArmed,surfaceRequests,badTest,unexpectedSurface);
    for(int i=0;i<4;i++)printf("GP%d min=%u max=%u tests=%u test_frames=%u active_noncenter_frames=%u\n",i+16,lo[i],hi[i],i<3?tests[i]:0,i<3?serviceFrames[i]:0,i<3?moved[i]:0);
    printf("CDC requested_down_ms=%u observed_down_ms=%u heartbeat_over_3s_ms=%llu gcs_lost_ms=%llu queue_max=%u writes_dropped=%u packets_dropped=%u rx_rejected=%u params_requested=%u unhealthy_reports=%u\n",
       usbOff,lostLinks,(unsigned long long)staleLink,(unsigned long long)noHost,maxQueue,UsbCdcTx::droppedWrites(),mavlinkTransport.usbDroppedPackets(),Serial.rejectedInjections,polls,badTelemetry);
    printf("TRANSPORT usb_paused_samples=%u pio_rate_limited=%u pio_seq_gaps=%u pio_attitude=%u pio_rc=%u pio_sys=%u voltage_mv=%u\n",
           mavlinkTransport.usbPausedSamples(),mavlinkTransport.pioRateLimited(),port::gaps,port::att,port::rcCount,port::sys,
           unsigned(host.lastSysStatus.voltage_battery));
    host.report();
    printf("PIO bytes=%llu queue_max=%u bytes_dropped=%u mavlink=%u records=%u missing_records=%u bad_frames=%u blackbox_dropped=%u\n",
        (unsigned long long)wire::total,maxPio,telemetryUart.droppedBytes(),port::mav,port::records,port::lost,port::bad,blackbox.droppedRecords());
    port::logFlight.report("BB_FLIGHT",millis());port::logHealth.report("BB_HEALTH",millis());port::heartbeat.report("PIO_HEARTBEAT",millis());
    for(auto* sch:{&core0Scheduler,&telemetryScheduler})for(unsigned i=0;i<sch->taskCount();i++){
        const auto& s=*sch->getTask(i);
        printf("TASK_%s calls=%u budget_misses=%u late_max_us=%u runtime_max_us=%u\n",s.name,s.runCount,s.deadlineMisses,s.maxReleaseLatencyUs,s.maxRuntimeUs);
    }
    printf("END preflight=%d reason=%s\n",lastPreflightResult.canArm,lastPreflightResult.firstFailureReason?lastPreflightResult.firstFailureReason:"");
}
}
int main(int argc,char**argv){
    if(argc<4){fprintf(stderr,"run PROFILE SECONDS CSV [CDC_CAPTURE]\n");return 2;}
    scenario=argv[1];
    const unsigned long seconds=stoul(argv[2]);
    if (!seconds || seconds>86400) return 2;
    duration=static_cast<uint32_t>(seconds)*1000u;
    combined=scenario=="combined";
    faults=scenario=="faults";overload=scenario=="overload"||combined;
    continuous=scenario=="continuous";motion=scenario!="bench";battery=scenario!="default"&&scenario!="bench";
    timeline=fopen(argv[3],"w");assert(timeline);
    fprintf(timeline,"ms,mpu_samples,mag_samples,baro_samples,sbus_frames,mag_present,baro_present,imu_ok,rx_valid,failsafe,armed,stabilize,hb_count,hb_age_ms,att_count,rc_count,sys_count,gp16,gp17,gp18,gp19,bank_input,bank_output,usb_queue,usb_drop,pio_drop,blackbox_drop,wdt_feed,blackbox_received,params,battery_critical,estimator_valid,can_arm,voltage_mv\n");
    if(argc>4){raw=fopen(argv[4],"wb");assert(raw);Serial.capture=capture;}
    mockAcceptTimer=true;
    memset(simFlash,0xff,sizeof simFlash);
    simI2c::reset();simI2c::onTransfer=continuous?jitterBus:busDelay;
    wire::sink=port::receive;
    setup();
    start(flight,flightTaskHandle);start(telem,telemetryTaskHandle);start(sensors,sensorTaskHandle);
    t0=simUs;
    uint64_t alarm=t0+2000;
    for(int ms=-int(warmup);ms<=int(duration);++ms){
        const uint64_t tick=t0+uint64_t(ms+int(warmup))*1000;
        simUs=tick;
        feed(ms);
        wire::tick();
        // The actual tasks keep their own vTaskDelay / vTaskDelayUntil.
        // The shared host clock advances to each I2C completion within a tick.
        dispatch(telem); dispatch(flight); dispatch(sensors);
        if(simUs==alarm){
            assert(mockTimer&&mockPeriod==-2000);
            mockTimer(nullptr); ++timers; alarm+=2000;
        }
        while(sensors.wake<tick+1000){
            assert(sensors.wake>simUs);simUs=sensors.wake;dispatch(sensors);
        }
        track(ms);
        if(firstWdtExpiry){fprintf(stderr,"watchdog expired at %u\n",firstWdtExpiry);break;}
    }
    // Only flush the CDC capture on exit. This clears a partial host record
    // at the test boundary without injecting commands or advancing tasks.
    if(Serial.connected){
        for(int n=0;n<200 && UsbCdcTx::queuedBytes()>0;n++){
            simUs+=5000;
            Serial.beginStep();
            mavlinkTransport.serviceUsbTx();
            host.poll(millis());
        }
    }
    summary(duration);
    CalibrationBlob restored{};
    const bool loadOK=calibrationStorage.load(restored);
    printf("CALIBRATION boot_valid=%d reloaded=%d last_error=%s\n",sensorManager.getImuCalibration().valid,loadOK,calibrationStorage.lastError());
    if(raw)fclose(raw);
    fclose(timeline);
    // A compare-value delay following a transition is measured separately.
    // The disarm callback must invalidate the previous command immediately.
    return firstWdtExpiry||invalidNumbers||badPwm||badTest||maxMismatch||noOutputs||
           pendingSafe||!loadOK||port::gaps||port::bad||port::lost||blackbox.droppedRecords()||
           telemetryUart.droppedBytes()||mavlinkTransport.usbDroppedPackets()?1:0;
}

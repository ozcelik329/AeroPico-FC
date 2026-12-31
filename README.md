<p align="center">
  <a href="https://aeropico-fc.vercel.app"><img src="docs/assets/badges/aeropico-tr.svg" alt="TR"></a>
  <img src="https://img.shields.io/badge/Platform-RP2350%20%2F%20Pico%202-7546C6" alt="RP2350">
  <img src="https://img.shields.io/badge/Language-C%2B%2B-00599C" alt="C++">
  <img src="https://img.shields.io/badge/Bench-v1.0.0--rc6-teal" alt="Release">
</p>
<div align="center">
  <img src="https://github.com/user-attachments/assets/0a66fec3-2c89-4f69-b286-e269c3606a84" width="658" height="298" />
</div>

# AeroPico FC · Pico 2 bench build

**Türkçe** · [Sürüm raporu](docs/V1_RELEASE_REPORT.md) · [Donanım durumu](docs/hardware-validation-log.md) · [GPS doğrulama](docs/GPS_AUTONOMY_VALIDATION.md) · [Son karar](docs/FINAL_RELEASE_GATE.md) · [Configurator](tools/aeropico-configurator/src/renderer/index.html)

**RC6 is a software build for bench evaluation on the Raspberry Pi Pico 2 (RP2350).**
No physical servo motion, continuous hardware connection, HIL or flight has been verified.
Extract the archive before opening the Configurator. The website and historical RC1 assets
do not identify the current firmware. Use the source and release record in this branch.

| PlatformIO profile | Behavior |
|---|---|
| `pico_usb_smoke` | CDC uptime and watchdog only. No MAVLink flight tasks or PWM. |
| `pico_bench` | **Start here for module diagnostics.** USB MAVLink, parameters, sensors and receiver. The PWM driver is inhibited. ARM, Force Arm and servo service requests are denied. |
| `pico` | Control software with real PWM capability. The regular servo service is for disarmed work only. A PWM-capable board can energize actuators immediately on boot. |

All three profiles keep the hardware watchdog. The distributed control and bench
profiles default to `EN_GPS=0`. With GPS configured, RC6 reports guidance decisions
for inspection only. Only the software simulator exercises the additional control law.
There is no automatic flight in the distributed builds.

The GP12 transmitter shares a 57,600 baud downlink with Blackbox. Attitude and HUD
are limited to 10 Hz, RC to 5 Hz, and system/GPS status to 2 Hz on this link. USB
carries bulk configuration replies. Pressure on the serial link delays bulk traffic
first. A new session needs a new parameter request.

> **Safety note:** This is not a certified flight system. Physical bench
> validation, HIL evidence, airframe-specific tuning and field test records are
> mandatory before any real flight or commercial use.

> **License note:** The source is published for noncommercial review,
> evaluation, education and research. Commercial use, product integration,
> resale, flight-controller kit production, paid UAV operation or derivative
> commercial firmware requires explicit written permission from the copyright
> holder.

---

## Control architecture

The Pico 2 runs acquisition, radio input and USB telemetry on one core. The other
core consumes coherent snapshots for fixed-wing control. Four synchronized PIO0 state
machines generate servo PWM. A 2 ms timer checks command age. An empty frame
reverts each surface to neutral and the throttle to minimum. A command already
sampled for the next pulse cannot be withdrawn. PIO1 serves telemetry.
The MPU6050 uses DMA for normal readings with bounded I2C polling on fallback.
The hardware watchdog remains enabled.

---

## v1.0 Scope

v1.0 focuses on manual fixed-wing infrastructure:

- `MANUAL` and stabilized control foundations
- SBUS receiver input and RC failsafe handling
- cascaded attitude/rate PID control
- fixed-wing mixer and 50 Hz PIO0 PWM
- MPU6050 / GY-87 sensor stack with bounded I2C reads
- adaptive Madgwick attitude estimator
- 2-state barometric vertical Kalman estimator
- typed state publishing and blackboard-style data flow
- MAVLink Common telemetry and command handling
- Mission Planner / QGroundControl generic autopilot compatibility
- AeroPico Configurator for setup, parameters, calibration and bench commands

The active flight modes remain manual and stabilized control. The monitoring
path can compute a single horizontal leg, home bearing and distance, fence return
and a throttle-cut level-attitude request. It cannot take over the packaged
outputs. Multi-waypoint missions, loiter, landing, an airspeed controller and a
full-state navigation EKF remain outside this release.

---

## Key Features

* **FreeRTOS dual-core isolation** - Acquisition, sensor health and telemetry
  run separately from the high-priority flight-control loop.
* **Time-triggered scheduling** - Telemetry, logging, health reporting and
  service tasks use explicit rates instead of ad-hoc timing.
* **Cascaded PID control** - Angle control feeds rate control before the fixed
  wing mixer computes actuator outputs.
* **Adaptive Madgwick filter** - Quaternion attitude estimation with beta
  adaptation based on vibration / acceleration quality.
* **2-state barometric vertical Kalman filter** - Altitude and vertical speed
  estimation for barometer-based vertical state. This is not a full-state EKF.
* **Servo PWM** runs a shared 3 MHz PIO0 program with a 20 ms period for the control surfaces and ESC.
* **Sensor acquisition** uses two DMA channels for the MPU6050 burst. Calibration and auxiliary sensors use bounded polling.
* **Sensor role/backend split** - IMU, magnetometer and barometer roles stay
  stable while chip-specific backends (`Mpu6050Backend`, `Hmc5883lBackend`,
  `Bmp085Backend`) hold device math and profiles.
* **MAVLink over USB and telemetry UART** - Mission Planner, QGroundControl,
  AeroPico Configurator and future AeroPico GCS share the same MAVLink path.
  USB is the bench path. GP12 carries TX. GP13 is reserved for future RX.
* **Configurator service commands** - IMU calibration, mag calibration,
  preflight check, RC monitor, sensor check and safe servo test use ACK-gated
  MAVLink commands.
* **Preflight and failsafe policy** - Arming is blocked on critical sensor,
  timing, battery, RC or actuator faults; failsafe output is centralized.
* **Blackbox logging** - Binary flight records are queued without blocking the
  control loop.
* **Flash-backed settings** - Parameter and calibration envelopes are stored
  with versioning and validation.

---

## System Architecture

```mermaid
flowchart LR
    subgraph CORE0 ["Core 0 Acquisition Telemetry"]
        IMU["IMU backend"]
        MAG["Mag backend"]
        BARO["Baro backend"]
        BUS["Bounded I2C reads"]
        AUX["Aux sensor bus"]
        RCIN["SBUS receiver"]
        RCP["RC pipeline"]
        SP["Sensor pipeline"]
        EST["Attitude and altitude estimators"]
        USB["USB Serial"]
        PIOU["Telemetry UART radio"]
        MAV["MAVLink transport"]
    end

    subgraph STATE ["Typed Blackboard"]
        SENSOR["SensorState"]
        VEHICLE["VehicleState"]
        ACT["ActuatorState"]
        HEALTH["HealthState"]
    end

    subgraph CORE1 ["Core 1 Flight Control"]
        FMODE["Flight mode manager"]
        CTRL["Control pipeline"]
        RATE["Angle and rate PID"]
        RATE --> MIX["FixedWingMixer"]
        FAIL["FailsafeManager"] --> MIX
        MIX --> PWM["PIO0 PWM outputs"]
        TIM["TimingMonitor"]
        WDG["WatchdogGate"]
    end

    IMU --> BUS
    BUS --> SP
    MAG --> AUX
    BARO --> AUX
    AUX --> SP
    RCIN --> RCP
    SP --> EST
    EST --> SENSOR
    RCP --> VEHICLE
    USB --> MAV
    PIOU --> MAV
    FMODE --> CTRL
    SENSOR --> CTRL
    VEHICLE --> CTRL
    CTRL --> RATE
    HEALTH --> FAIL
    TIM --> HEALTH
    WDG --> HEALTH
    PWM --> ACT
    MAV --> HEALTH
    MAV --> SENSOR
    MAV --> VEHICLE

    subgraph GCS ["Ground Stations"]
        CFG["AeroPico Configurator"]
        QGC["QGroundControl"]
        MP["Mission Planner"]
        AGCS["Future AeroPico GCS"]
    end

    CFG --> MAV
    MAV --> CFG
    QGC --> MAV
    MAV --> QGC
    MP --> MAV
    MAV --> MP
    AGCS --> MAV
    MAV --> AGCS

    subgraph FUTURE ["Future v1.5 / v2.0"]
        GPS["GPS capability"]
        NAV["Navigation state"]
        MIS["Mission RTL Loiter"]
    end
```

---

## Ground-Station Compatibility

AeroPico-FC behaves as a well-behaved generic MAVLink autopilot. It does not
pretend to be ArduPilot internally and does not emulate ArduPilot-specific
setup wizards.

The firmware implements these generic MAVLink messages. Physical GCS testing is pending.

- `HEARTBEAT` with real armed bit
- `COMMAND_LONG`
- `MAV_CMD_COMPONENT_ARM_DISARM`
- `COMMAND_ACK`
- `SYS_STATUS`
- `VFR_HUD`
- `GPS_RAW_INT` with `GPS_FIX_TYPE_NO_GPS` when GPS is absent
- `MISSION_REQUEST_LIST` response with `MISSION_COUNT = 0`
- `STATUSTEXT` for preflight, arm denial, service command and failsafe reasons
- MAVLink parameters with runtime safety gates

Recommended bench order:

1. AeroPico Configurator over Pico USB Serial
2. QGroundControl over Pico USB Serial
3. Mission Planner over Pico USB Serial
4. External UART telemetry radio after USB behavior is validated

---

## AeroPico Configurator

The Configurator lives in `tools/aeropico-configurator`.

It provides:

- serial port selection and baud selection
- MAVLink parameter read/write
- `PARAM_SAVE` flash persistence
- PID, mixer, servo, RC, failsafe, stream-rate and blackbox settings
- offline GPS track, fix age, horizontal dilution, satellites used, home, target, fence and navigation state
- one volatile waypoint, set and cleared only when safely disarmed
- module and heartbeat status
- armed/disarmed status
- command pending/accepted/rejected tracking
- safe service commands:
  - IMU calibration
  - two-step magnetometer hard-iron calibration
  - sensor check
  - preflight check
  - RC monitor
  - disarmed-only servo direction test
- Pico 2 pin mapper and local configuration audit

Run it locally:

```bash
# Desktop Electron build requires Node.js 22.12 or later
cd tools/aeropico-configurator
npm ci
npm start
```

Static check:

```bash
npm run check
```

---

## Hardware Pinout

| Function | Pico 2 pin | Type | Description |
| :--- | :--- | :--- | :--- |
| SDA | GP4 | I2C | GY-87 / MPU6050 / mag / baro |
| SCL | GP5 | I2C | GY-87 / MPU6050 / mag / baro |
| SBUS RX | GP1 | UART RX | RC receiver through transistor inverter |
| Telemetry TX | GP12 | PIO UART TX | MAVLink + blackbox to telemetry radio |
| Telemetry RX | GP13 | PIO UART RX | Reserved, RX disabled in this build |
| GPS TX | GP8 | UART1 TX | Reserved when GPS enabled |
| GPS RX | GP9 | UART1 RX | GNSS TX, 9600 baud NMEA GGA |
| Battery ADC | GP26 / ADC0 | ADC | Voltage divider input |
| Aileron | GP16 (physical 21) | PIO0 PWM | Aileron servo |
| Elevator | GP17 (physical 22) | PIO0 PWM | Elevator servo |
| Rudder | GP18 (physical 24) | PIO0 PWM | Rudder servo |
| Throttle | GP19 (physical 25) | PIO0 PWM | Motor / ESC signal |

Read the saved pin parameters before connecting hardware. Pin changes require a flash save and restart.
Use 3.3 V logic for Pico-side signals. Never feed 5 V pull-ups or 5 V signal
levels into RP2350 GPIO or ADC pins.

---

## Project Structure

| Path | Responsibility |
| --- | --- |
| `src/main.cpp` | Boot wiring, static FreeRTOS task creation and system composition |
| `src/board/Config.h` | Board pins, loop rates, defaults and safety constants |
| `src/core/` | Pipelines, control, safety, scheduling and state publishing |
| `src/drivers/` | Sensor, RC, GPS, telemetry UART and hardware-facing drivers |
| `src/estimators/` | Complementary attitude and barometric vertical estimators |
| `src/hal/` | HAL contracts for portability boundaries |
| `src/storage/` | Parameter and calibration persistence |
| `src/telemetry/` | MAVLink transport, handler, parameters and blackbox |
| `tools/aeropico-configurator/` | Desktop setup/configuration application |
| `tools/ci/` | Static architecture policy checks |
| `tools/fault_injection/` | Software fault-injection smoke tests |
| `tools/hil_smoke/` | Hardware-in-the-loop smoke-test entry points |
| `docs/` | User guide, developer guide, checklists and release notes |

---

## Performance Profile

| Parameter | Value |
| --- | --- |
| Control loop frequency | 500 Hz |
| Control output | PIO0 PWM, 50 Hz |
| Sensor read | 100 kHz I2C, MPU6050 DMA with polling fallback |
| Attitude estimation | Adaptive Madgwick quaternion estimator |
| Vertical estimation | 2-state barometric Kalman filter |
| Cross-core state | Static objects, atomics, seqlock-style snapshots |
| Watchdog policy | Fed only when the flight loop is healthy |
| RC failsafe timeout | 500 ms default |
| Critical allocation policy | No heap allocation on the flight-critical path |

---

## Build

Use PlatformIO Core and a project path without spaces. These commands only build images.

```bash
pio run -e pico_bench
pio run -e pico_usb_smoke
pio run -e pico
```

The output for each profile is `.pio/build/<profile>/firmware.uf2`.
Read the [release gate](docs/FINAL_RELEASE_GATE.md) before connecting a board.
The two diagnostics profiles have different USB behavior. The CDC-only image does
not answer MAVLink commands.

---

## Verification

Run these from the repository root after the three builds. See the
[simulation instructions](tools/simulation/README.md) for dependencies.

```bash
pio test -e native
pio test -e native_link
python3 tools/ci/check_architecture.py
python3 tools/fault_injection/fault_injection.py
python3 tools/ci/check_diagnostic_profiles.py
python3 tools/ci/rp2350_elf_smoke.py
python3 tools/ci/service_stress.py
CHECK_ELF=1 bash tools/simulation/run-all.sh
bash tools/simulation/run-navigation.sh
(cd tools/aeropico-configurator && npm run build && npm test)
git diff --check
```

---

## Bench Validation Required Before Flight

The following hardware evidence must be captured before moving from software RCI
to real flight readiness:

- servo PWM capture at 1000/1500/2000 us with a logic analyzer
- SBUS GP1 receiver input validation
- RC failsafe timeout and mode-channel validation
- battery ADC divider calibration with a multimeter
- GY-87 sensor health and stale-sample behavior
- watchdog behavior when the flight task stalls
- Mission Planner and QGroundControl USB connection records
- blackbox log capture and replay/inspection
- at least one documented dry-run checklist with propeller removed

---

## Optional & Companion Features

The core flight firmware is designed to run independently on the Pico 2. Extra
modules are optional and asynchronous so they cannot block the flight loop.

* **Telemetry radio:** GP12/GP13 expose a UART-style MAVLink telemetry port for
  an external serial radio. Video is intentionally kept outside the flight
  controller and should use a separate analog or digital FPV link.
* **GPS module**. Enable `EN_GPS`, save and restart with GP8/GP9 free before
  using the receiver. See [GPS validation](docs/GPS_AUTONOMY_VALIDATION.md)
  for message semantics and control limits.
* **Future AeroPico GCS:** The same MAVLink Common path used by Configurator,
  QGC and Mission Planner is intended to support a dedicated GCS later.

---

## Roadmap

| Feature | Status |
| --- | --- |
| Basic flight control loop | Done |
| Static FreeRTOS task model | Done |
| Dual-core acquisition/control separation | Done |
| PIO0 PWM | Software tested, measurement pending |
| Bounded I2C reads | Default |
| RC failsafe and signal-loss handling | Done |
| Watchdog gate | Done |
| MAVLink v2 over USB and telemetry UART | Done |
| Blackbox logger | Done |
| MPU6050 + GY-87 support | Done |
| Sensor backend registry foundation | Done |
| Mission Planner / QGC generic MAVLink | Done |
| AeroPico Configurator | Done |
| Telemetry radio bench validation | Bench pending |
| GPS-assisted navigation | Monitor only. Active control tested only in SIL. |
| RTL / mission / loiter | Future |
| Dedicated AeroPico GCS | Future |

---

## Documentation

Important project documents:

- `docs/AeroPico_FC_Kullanma_Kilavuzu.md`
- `docs/AeroPico_FC_Gelistirici_Kullanma_Kilavuzu.md`
- `docs/AeroPico_FC_v1_0_RCI_Release_Notes.md`
- `docs/Bench_Test_Checklist.md`
- `docs/First_Flight_Checklist.md`
- `docs/HIL_Bench_Artifact_Template.md`
- `docs/MAVLink_Security_Policy.md`
- `docs/Project_Structure.md`

---

## Release history

The [upstream RC1](https://github.com/ozcelik329/AeroPico-FC/releases/tag/v1.0.0-rc1)
predates the **RC6 bench** build. Historical review notes, roadmaps and
website material describe earlier versions. See [V1 release report](docs/V1_RELEASE_REPORT.md)
for this build's scope and limitations.

---

## Contribute

Issues and technical feedback are welcome. Because this project is licensed for
noncommercial use, proposed contributions must be compatible with the project
license and may require explicit maintainer approval before they are merged.

---

## License

AeroPico-FC and AeroPico Configurator are made available under the
**PolyForm Noncommercial License 1.0.0**. See `LICENSE`.

The source code is publicly visible for review, education, evaluation and
noncommercial research use.

Commercial use, product integration, resale, flight-controller kit production,
paid UAV operation or derivative commercial firmware requires explicit written
permission from the copyright holder.

Developed by Muhammed Fatih Emre Ozcelik.

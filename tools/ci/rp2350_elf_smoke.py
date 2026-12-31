#!/usr/bin/env python3
"""Run the Pico 2 release ELF against the configurator's MAVLink encoder and parser.

Run from the repository root after building the pico environment. Requires Node
and Python with unicorn==2.1.4 and pyelftools==0.33. No connected device needed.
Example command

    python tools/ci/rp2350_elf_smoke.py --report elf-report.json

This is a register-level test. It runs selected application and SDK functions
from the linked ELF, with explicit substitutes for peripherals and scheduling.
"""

import argparse
import hashlib
import io
import json
import subprocess
from pathlib import Path
from struct import pack, unpack

from elftools.elf.elffile import ELFFile
from servo_pio_mmio import ServoPio
from unicorn import (
    UC_ARCH_ARM,
    UC_HOOK_CODE,
    UC_HOOK_MEM_WRITE,
    UC_MODE_MCLASS,
    UC_MODE_THUMB,
    Uc,
)
from unicorn.arm_const import (
    UC_ARM_REG_C1_C0_2,
    UC_ARM_REG_FPEXC,
    UC_ARM_REG_IPSR,
    UC_ARM_REG_LR,
    UC_ARM_REG_PC,
    UC_ARM_REG_R0,
    UC_ARM_REG_R1,
    UC_ARM_REG_R2,
    UC_ARM_REG_R3,
    UC_ARM_REG_SP,
    UC_CPU_ARM_CORTEX_M33,
)

# Pico SDK rp2350/hardware_regs/include/hardware/regs/{addressmap,pwm,timer}.h
FLASH = 0x10000000
FLASH_SIZE = 0x400000
RAM = 0x20000000
STOP = RAM + 0x81000
CORE_ID = 0xD0000000
GPIO = 0x40028000
PWM = 0x400A8000
TIMER = 0x400B0000
WATCHDOG = 0x400D8000
PINS = [16, 17, 18, 19]
IDLE = [1500, 1500, 1500, 1000]
PARAM_OFFSET = FLASH_SIZE - 4 * 4096
ARGS = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]

# Use the real UI protocol code both to generate requests and verify replies.
JS = """
global.window = {};
require(process.argv[1]);
const { Encoder, Parser } = window.AeroPicoMavlink;
const encode = new Encoder();
const replies = JSON.parse(require('fs').readFileSync(0, 'utf8'));
const frames = {
  arm: encode.arm(),
  force: encode.arm(true),
  disarm: encode.disarm(true),
  surface: encode.aeroPicoService(4, 1, 1600, 700),
  elevator: encode.aeroPicoService(4, 2, 1600, 700),
  rudder: encode.aeroPicoService(4, 3, 1600, 700),
  throttle: encode.aeroPicoService(4, 4, 1711, 200),
  limit: encode.paramSet('SERVO_MAX', 1550),
  save: encode.paramSet('PARAM_SAVE', 1),
};
const result = {};
for (const [key, frame] of Object.entries(frames)) result[key] = Buffer.from(frame).toString('hex');
if (replies) {
  for (const [key, raw] of Object.entries(replies)) {
    result[key] = [];
    new Parser(message => result[key].push(message)).pushBytes(Buffer.from(raw, 'hex'));
  }
}
process.stdout.write(JSON.stringify(result));
"""


def check(value, reason):
    if not value:
        raise RuntimeError(reason)


def protocol(path, data=None):
    text = subprocess.check_output(
        ["node", "-e", JS, str(path.resolve())], input=json.dumps(data), text=True
    )
    return json.loads(text)


class Pico:
    diagnostic = False

    def __init__(self, image, persisted=None):
        self.cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        self.cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        self.cpu.reg_write(UC_ARM_REG_C1_C0_2, 0x00F00000)
        self.cpu.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
        for base, length in [
            (FLASH, FLASH_SIZE),
            (RAM, 0x82000),
            (CORE_ID, 0x1000),
            (0x40000000, 0x200000),
            (0xE0000000, 0x100000),
        ]:
            self.cpu.mem_map(base, length)
        self.cpu.mem_write(FLASH, b"\xff" * FLASH_SIZE)
        elf = ELFFile(io.BytesIO(image))
        check(elf["e_machine"] == "EM_ARM", "Expected an ARM ELF")
        table = elf.get_section_by_name(".symtab")
        check(table is not None, "Use the unstripped PlatformIO firmware.elf")
        self.symbols = {
            s.name: s["st_value"] & ~1
            if s["st_info"]["type"] == "STT_FUNC"
            else s["st_value"]
            for s in table.iter_symbols()
        }
        for seg in elf.iter_segments():
            if seg["p_type"] == "PT_LOAD" and seg["p_filesz"]:
                self.cpu.mem_write(seg["p_vaddr"], seg.data())
        if persisted is not None:
            self.cpu.mem_write(FLASH + PARAM_OFFSET, persisted)
        self.cpu.hook_add(
            UC_HOOK_MEM_WRITE, self.alias, begin=0x40000000, end=0x401FFFFF
        )
        self.pio = ServoPio(self)
        self.tx = bytearray()
        self.rx = []
        self.tasks = {}
        self.writes = []
        self.irq_handler = None
        self.alarm_enabled = False
        self.setup_substitutes()
        self.start()

    def load(self, address):
        return unpack("<I", self.cpu.mem_read(address, 4))[0]

    def store(self, address, value):
        self.cpu.mem_write(address, pack("<I", value & 0xFFFFFFFF))

    def alias(self, cpu, access, address, size, value, unused):
        # RP2350 APB atomic XOR, SET and CLEAR aliases.
        register = address & ~0x3000
        if register != address:
            old = self.load(register)
            values = (old, old ^ value, old | value, old & ~value)
            self.store(register, values[(address >> 12) & 3])

    def substitute(self, symbol, callback=None):
        def intercept(cpu, address, size, unused):
            result = callback(*(cpu.reg_read(r) for r in ARGS)) if callback else 0
            cpu.reg_write(UC_ARM_REG_R0, result or 0)
            cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

        address = self.symbols[symbol]
        self.cpu.hook_add(UC_HOOK_CODE, intercept, begin=address, end=address)

    def setup_substitutes(self):
        for symbol in [
            "delay",
            "_ZN9SerialUSB5beginEm",
            "_ZN14BenchAdminGate4initEv",
            "_ZN14BuzzerFeedback4initEh",
            "_ZN14BuzzerFeedback9bootChirpEv",
            "_ZN9RP2350ADC4initEhh",
            "_ZN8Blackbox4initEv",
            "_ZN7PioUart4initEm",
            "_ZN7PioUart5beginEm",
            "_ZN7PioUart5writeEPKhj",
            "_ZN10RP2350GPIO9configureEh11HALGpioMode",
            "_ZN10RP2350GPIO5writeEhb",
        ]:
            self.substitute(symbol)
        self.substitute("irq_set_exclusive_handler", self.register_irq)
        self.substitute("irq_set_enabled", self.enable_irq)
        self.substitute("xTaskCreateStaticAffinitySet", self.create_task)
        self.substitute("xTaskDelayUntil", self.end_iteration)
        # The pinned Arduino-Pico USBClass starts with an 8-byte mutex_t,
        # then initted. Feed ONLY peripheral bytes to the ELF. Every frame,
        # parser decision and ACK still has to come from the linked firmware.
        self.cpu.mem_write(self.symbols["USB"] + 8, bytes([1]))
        self.cdc_owned = False
        self.cdc_blocked = False
        self.cdc_online = True
        self.cdc_window = 64
        self.substitute("__get_freertos_mutex_for_ptr", lambda addr, *_: addr)
        self.substitute("xQueueSemaphoreTake", self.cdc_take)
        self.substitute("xQueueGenericSend", self.cdc_give)
        self.substitute("tud_cdc_n_connected", lambda *_: int(self.cdc_online))
        self.substitute("tud_cdc_n_write_available", lambda *_: self.cdc_window)
        self.substitute("tud_cdc_n_write", self.usb_write)
        self.substitute("tud_cdc_n_write_flush")
        self.substitute("tud_cdc_n_write_clear")
        self.substitute("tud_cdc_n_available", lambda *_: len(self.rx))
        self.substitute("tud_cdc_n_read", self.cdc_read)
        self.substitute("tud_cdc_n_read_flush", lambda *_: self.rx.clear())
        self.substitute("flash_range_erase", self.erase)
        self.substitute("flash_range_program", self.program)

    def register_irq(self, irq, handler, *_):
        check(irq == 3 and self.load(CORE_ID) == 0, "Unexpected SDK alarm IRQ")
        self.irq_handler = handler

    def enable_irq(self, irq, enabled, *_):
        if irq == 3:
            self.alarm_enabled = bool(enabled)

    def create_task(self, entry, name, words, _):
        sp = self.cpu.reg_read(UC_ARM_REG_SP)
        label = bytes(self.cpu.mem_read(name, 24)).split(b"\0")[0].decode()
        self.tasks[label] = {
            "stack_words": words,
            "priority": self.load(sp),
            "affinity_mask": self.load(sp + 12),
        }
        return self.load(sp + 8)

    def end_iteration(self, previous, ticks, *_):
        # Each invocation runs one real iteration up to the FreeRTOS blocking call.
        check(ticks == 2, "Unexpected FreeRTOS flight task period")
        self.cpu.reg_write(UC_ARM_REG_LR, STOP | 1)
        return 1

    def cdc_take(self, mutex, wait, *_):
        check(mutex == self.symbols["USB"] and not self.cdc_owned, "CDC lease")
        check(wait == 0, "Blocking USB semaphore")
        self.cdc_owned = not self.cdc_blocked
        return int(self.cdc_owned)

    def cdc_give(self, mutex, item, delay, _):
        check(mutex == self.symbols["USB"] and self.cdc_owned and not delay, "CDC unlock")
        self.cdc_owned = False
        return 1

    def cdc_read(self, index, ptr, count, _):
        check(index == 0 and self.cdc_owned, "Unserialized CDC read")
        n = min(count, len(self.rx))
        self.cpu.mem_write(ptr, bytes(self.rx[:n]))
        del self.rx[:n]
        return n

    def usb_write(self, serial, buf, count, _):
        check(serial == 0 and self.cdc_owned and count <= self.cdc_window, "CDC write budget")
        check(0 < count <= 64, "Unexpected USB transfer size")
        self.tx.extend(self.cpu.mem_read(buf, count))
        return count

    def erase(self, offset, size, *_):
        check(
            offset in (PARAM_OFFSET, PARAM_OFFSET + 4096) and size == 4096,
            "Unexpected parameter erase region",
        )
        self.cpu.mem_write(FLASH + offset, b"\xff" * size)

    def program(self, offset, buf, size, _):
        check(
            offset in (PARAM_OFFSET, PARAM_OFFSET + 4096) and size == 256,
            "Unexpected parameter page",
        )
        check(
            bytes(self.cpu.mem_read(FLASH + offset, size)) == b"\xff" * size,
            "Page not erased",
        )
        self.writes.append({"offset": hex(offset), "size": size})
        self.cpu.mem_write(FLASH + offset, bytes(self.cpu.mem_read(buf, size)))

    def call(self, target, *args, ipsr=0):
        address = self.symbols[target] if isinstance(target, str) else target
        self.cpu.reg_write(UC_ARM_REG_IPSR, ipsr)
        self.cpu.reg_write(UC_ARM_REG_SP, RAM + 0x80000)
        for reg, value in zip(ARGS, list(args) + [0] * 4):
            self.cpu.reg_write(reg, value)
        self.cpu.reg_write(UC_ARM_REG_LR, STOP | 1)
        self.cpu.emu_start(address | 1, STOP, count=200000)
        check(self.cpu.reg_read(UC_ARM_REG_PC) == STOP, f"Execution limit at {target}")
        return self.cpu.reg_read(UC_ARM_REG_R0)

    def start(self):
        # SDK clock configuration and selected constructors precede Arduino setup.
        self.now = 100000
        self.store(TIMER + 0x28, self.now)
        self.store(self.symbols["configured_freq"] + 5 * 4, 150000000)
        self.call("runtime_init_default_alarm_pool")
        for function in [
            "_GLOBAL__sub_I__ZN17FlightControlTask22initTimingMeasurementsEv",
            "_GLOBAL__sub_I_flightManager",
            "_GLOBAL__sub_I_mavlink",
            "setup",
        ]:
            self.call(function)
        masks = {name: task["affinity_mask"] for name, task in self.tasks.items()}
        check(
            masks == {"SensorTask": 1, "FlightTask": 2, "TelemetryTask": 1},
            "Task setup",
        )
        check(
            self.load(WATCHDOG) & (1 << 30) and self.load(WATCHDOG + 4) == 6000000,
            "Boot watchdog configuration",
        )
        self.store(CORE_ID, 1)
        self.call("_ZN17FlightControlTask4initEv")
        ready = self.call("_ZN17FlightControlTask12outputsReadyEv")
        if self.diagnostic:
            check(not ready, "Bench profile enabled outputs")
            self.drain_usb()
            return
        check(ready, "Output setup")
        self.mux = [self.load(GPIO + pin * 8 + 4) & 31 for pin in PINS]
        check(self.mux == [6] * 4, "Expected GP16-19 PIO0 function")
        self.pio_config = self.pio.verify_setup(PINS, IDLE)
        check(self.levels() == IDLE, "Unsafe startup pulse widths")
        check(self.load(TIMER + 0x44) & 8, "New alarm did not force an IRQ")
        self.irq()
        self.drain_usb()

    def levels(self):
        return self.pio.levels()

    def irq(self):
        check(
            self.alarm_enabled and self.irq_handler and self.load(TIMER + 0x40) & 8,
            "SDK alarm handler missing",
        )
        self.store(CORE_ID, 0)
        self.store(TIMER + 0x20, 0)  # Hardware clears ARMED when it fires.
        self.call(self.irq_handler, ipsr=16 + 3)
        check(self.load(TIMER + 0x1C) == self.now + 2000, "ALARM3 deadline not renewed")

    def advance(self, run_task=True):
        self.now += 2000
        self.store(TIMER + 0x28, self.now)
        self.store(self.symbols["xTickCount"], self.now // 1000)
        if run_task:
            self.store(CORE_ID, 1)
            self.call("_ZN17FlightControlTask3runEv")
        previous = self.pio.writes.copy()
        self.irq()
        check(all(n == old + 1 for n, old in zip(self.pio.writes, previous)),
              "Each alarm must refresh all four PIO outputs exactly once")
        return self.levels()

    def drain_usb(self):
        for _ in range(100):
            self.call("_ZN8UsbCdcTx7serviceEv")
            if not self.load(self.symbols["_ZN8UsbCdcTx6_countE"]):
                return
        raise RuntimeError("USB queue did not drain")

    def packet(self, request):
        self.store(CORE_ID, 0)
        self.rx.extend(bytes.fromhex(request))
        self.tx.clear()
        self.call("_ZN14MavlinkHandler6updateEv", self.symbols["mavlink"])
        self.drain_usb()
        check(not self.rx, "USB request not fully consumed")
        return self.tx.hex()

    def sensors_ready(self):
        # No physical IMU, I2C traffic or 750 ms startup delay in this test.
        self.cpu.mem_write(self.symbols["_ZL18sensorBootComplete"], b"\x01")


def verify(image, renderer):
    requests = protocol(renderer)
    board = Pico(image)
    replies = {"before_ready": board.packet(requests["surface"])}
    check(
        board.advance() == IDLE, "Servo test moved a surface before startup completed"
    )
    board.sensors_ready()
    channel_checks = {}
    for axis, key in enumerate(("surface", "elevator", "rudder")):
        name = ("move", "elevator", "rudder")[axis]
        replies[name] = board.packet(requests[key])
        expected = IDLE.copy()
        expected[axis] = 1600
        # Inspect PIO TX words every 2 ms, not physical GPIO edge timestamps.
        for _ in range(349):
            check(board.advance() == expected, f"Incorrect {key} output")
        check(board.advance() == IDLE, f"{key} did not expire at 700 ms")
        check(board.pio.consume_pending() == IDLE, "Servo request queued after timeout")
        check(board.advance() == IDLE, "Expired servo request replayed")
        channel_checks[key] = {"active": expected, "after": board.levels()}
    # DISARM during a live test must replace a queued word immediately,
    # even before the next alarm, and the task must not recreate the test.
    replies["before_disarm"] = board.packet(requests["surface"])
    check(board.advance() == [1600, 1500, 1500, 1000], "Test not active before DISARM")
    replies["disarm"] = board.packet(requests["disarm"])
    check(board.pio.consume_pending() == IDLE, "DISARM left a queued surface command")
    check(board.advance(False) == IDLE, "Alarm replayed a canceled command")
    check(board.advance() == IDLE, "Flight task restarted a canceled test")
    replies["throttle_denied"] = board.packet(requests["throttle"])
    check(board.advance() == IDLE, "Throttle test affected an output")
    replies["set_limit"] = board.packet(requests["limit"])
    replies["save_limit"] = board.packet(requests["save"])
    check(len(board.writes) == 1, "Expected one flash page write")
    snapshot = bytes(board.cpu.mem_read(FLASH + PARAM_OFFSET, 8192))
    second = Pico(image, snapshot)
    second.sensors_ready()
    replies["after_reload"] = second.packet(requests["surface"])
    limited = second.advance()
    check(limited == [1550, 1500, 1500, 1000], "Stored endpoint not applied on reboot")
    for _ in range(9):
        check(second.advance(False) == limited, "Guard shortened valid command")
    check(
        second.advance(False) == IDLE,
        "Stale output persisted after flight task stopped",
    )
    decoded = protocol(renderer, replies)
    for name, expected in [
        ("before_ready", 1),
        ("move", 0),
        ("elevator", 0),
        ("rudder", 0),
        ("before_disarm", 0),
        ("throttle_denied", 2),
        ("after_reload", 0),
    ]:
        check(
            any(
                m.get("command") == 31010
                and m.get("result") == expected
                and m.get("resultParam2") == 4
                for m in decoded[name]
            ),
            f"Bad ACK for {name}",
        )
    check(
        [(m.get("result"), m.get("resultParam2")) for m in decoded["disarm"]
         if m.get("command") == 400] == [(0, 2)],
        "DISARM was not acknowledged",
    )
    check(
        any(
            m.get("name") == "SERVO_MAX" and m.get("value") == 1550
            for m in decoded["set_limit"]
        ),
        "Missing or invalid parameter echo",
    )
    check(
        any(m.get("text") == "PARAM_SAVE_OK" for m in decoded["save_limit"]),
        "Missing parameter save confirmation",
    )
    return {
        "result": "PASS",
        "elf_sha256": hashlib.sha256(image).hexdigest(),
        "renderer_sha256": hashlib.sha256(renderer.read_bytes()).hexdigest(),
        "engine": "Unicorn Cortex-M33",
        "tasks": board.tasks,
        "clock_hz": 150000000,
        "gpio": PINS,
        "mux": board.mux,
        "pio0": board.pio_config,
        "queued_words_replaced": board.pio.replaced,
        "boot_watchdog_load": board.load(WATCHDOG + 4),
        "idle_pulses_us": IDLE,
        "timer0_alarm3_period_us": 2000,
        "servo_test_us": 1600,
        "servo_test_duration_ms": 700,
        "channel_checks": channel_checks,
        "flash_program_calls": board.writes,
        "loaded_pulses_us": limited,
        "stale_command_timeout_ms": 20,
        "requests": requests,
        "usb_responses": replies,
        "ui_decoded_responses": {k: decoded[k] for k in replies},
        "scope": "Linked ARM setup, MAVLink, control loop, PIO0 setup, SDK timer and parameter journal.",
        "limits": [
            "The test enters selected functions after ELF loading. No ROM boot or live FreeRTOS scheduling.",
            "Core IDs, IRQ dispatch, 150 MHz clock, timer, PIO0 registers and flash array are modeled.",
            "USB CDC transport is modeled at the TinyUSB API with a zero-wait mutex. The UI encoder and parser run in Node.",
            "Sensor readiness is injected. Sensors, radio, ADC, buzzer and blackbox are not tested.",
            "PIO startup instructions and TX queues are modeled. No live PIO waveform execution.",
            "No physical pin, actuator, electrical timing, real flash or multicore lockout measurements.",
        ],
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--elf", type=Path, default=Path(".pio/build/pico/firmware.elf")
    )
    parser.add_argument(
        "--js",
        type=Path,
        default=Path("tools/aeropico-configurator/src/renderer/mavlink.js"),
    )
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    report = json.dumps(verify(args.elf.read_bytes(), args.js), indent=2) + "\n"
    if args.report:
        args.report.write_text(report, encoding="utf-8")
    print(report, end="")


if __name__ == "__main__":
    main()

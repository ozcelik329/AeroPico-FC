"""Inspect diagnostic ELFs and run the real bench command gates on an ARM emulator."""
import argparse
from pathlib import Path
import hashlib
import json
from elftools.elf.elffile import ELFFile
from rp2350_elf_smoke import Pico, PWM, GPIO, CORE_ID, check, protocol
from servo_pio_mmio import PIO0


class Bench(Pico):
    diagnostic = True

    def assert_inhibited(self):
        # Neither servo backend may drive a pin, even transiently through PIO0.
        for pin in range(30):
            check(self.load(GPIO + pin * 8 + 4) & 31 not in (4, 6), f"GP{pin} used for PWM or PIO0")
        check(not self.load(PIO0) & 15 and not self.pio.enables, "Bench enabled PIO0")
        check(not self.pio.tx_count, "Bench submitted a PIO0 word")
        for index in range(12):
            check(not self.load(PWM + 20 * index) & 1, f"PWM slice {index} enabled")
            check(self.load(PWM + 20 * index + 12) == 0, f"PWM slice {index} has a command")


def verify(path, renderer):
    bench = (path / "pico_bench/firmware.elf").read_bytes()
    smoke = path / "pico_usb_smoke/firmware.elf"
    with smoke.open("rb") as src:
        elf = ELFFile(src)
        symbols = [s.name for s in elf.get_section_by_name(".symtab").iter_symbols()]
    check("setup" in symbols and "loop" in symbols and "_ZN8UsbCdcTx7serviceEv" in symbols,
          "Missing USB smoke entry point")
    for forbidden in ("RP2350PWM", "servo_frame", "ServoTest", "MavlinkHandler", "FlightControlTask", "SensorManager"):
        check(not any(forbidden in s for s in symbols), f"{forbidden} linked in smoke")
    board = Bench(bench)
    board.assert_inhibited()
    board.sensors_ready()  # Remove the boot gate to exercise the bench inhibition.
    frames = protocol(renderer)
    replies = {}
    for key in ("arm", "force", "surface", "elevator", "rudder", "throttle"):
        result = board.packet(frames[key])
        board.assert_inhibited()
        board.store(CORE_ID, 1)
        board.call("_ZN17FlightControlTask3runEv")
        board.store(CORE_ID, 0)
        board.assert_inhibited()
        cmd = 400 if key in ("arm", "force") else 31010
        packets = protocol(renderer, {"ack": result})["ack"]
        acks = [p["result"] for p in packets if p.get("command") == cmd]
        check(acks == [2], f"Unexpected ACK for {key}: {acks}")
        replies[key] = acks[0]
    # Tight loop with the USB semaphore held. No parsing may occur until free.
    board.cdc_blocked = True
    board.rx.extend(bytes.fromhex(frames["force"]))
    before = list(board.rx)
    for _ in range(20):
        board.call("_ZN14MavlinkHandler6updateEv", board.symbols["mavlink"])
    check(board.rx == before and not board.cdc_owned, "USB lock not honored")
    board.cdc_blocked = False
    board.cdc_online = False
    board.call("_ZN8UsbCdcTx7serviceEv")
    check(not board.rx, "Prior USB session left command bytes")
    board.cdc_online = True
    board.cdc_window = 0
    for _ in range(20):
        board.call("_ZN8UsbCdcTx7serviceEv")
    board.cdc_window = 64
    board.drain_usb()
    board.assert_inhibited()
    return dict(result="PASS", bench_sha256=hashlib.sha256(bench).hexdigest(),
                smoke_sha256=hashlib.sha256(smoke.read_bytes()).hexdigest(),
                command_rejections=replies, pwm_mux_count=0, enabled_pwm_slices=0,
                pio0_enables=board.pio.enables, pio0_tx_words=board.pio.tx_count,
                scope="ARM ELF startup, sensor boot flag, USB endpoint and RTOS calls modeled. No hardware.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=Path(".pio/build"))
    args = parser.parse_args()
    print(json.dumps(verify(args.build, Path("tools/aeropico-configurator/src/renderer/mavlink.js")), indent=2))

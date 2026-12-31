"""Compare two deterministic PIO0 output orderings and save/load through the project ELF simulator.

Run with the public symbol table of the locally built application, no hardware.
The peripheral models in rp2350_elf_smoke.py implement the RP2350 register aliases.
"""
import hashlib
from pathlib import Path
from struct import pack, unpack
import sys
import json
root = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(root / 'tools/ci'))
from rp2350_elf_smoke import Pico, RAM, TIMER, CORE_ID, FLASH, FLASH_SIZE, STOP, IDLE, check
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ
from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_PRIMASK

image = (root / '.pio/build/pico/firmware.elf').read_bytes()
class Board(Pico):
    def erase(self,offset,size,*rest):
        assert offset in (FLASH_SIZE-5*4096,FLASH_SIZE-6*4096) and size==4096
        self.cpu.mem_write(FLASH+offset,b'\xff'*size)
    def program(self,offset,buffer,size,*rest):
        assert offset in (FLASH_SIZE-5*4096,FLASH_SIZE-6*4096) and size==256
        self.cpu.mem_write(FLASH+offset,bytes(self.cpu.mem_read(buffer,size)))
        self.writes.append(offset)

def calibration(padding):
    board=Board(image)
    target=board.symbols['_ZL18calibrationStorage']
    imu=RAM+0x30000
    mag=imu+32
    blob=imu+64
    out=imu+160
    pad=bytes([padding])*3
    board.cpu.mem_write(imu,pack('<7fB',.25,-.125,.5,0,0,0,0,1)+pad)
    board.cpu.mem_write(mag,pack('<3fB',0,0,0,0)+pad)
    board.call('_ZN18CalibrationStorage8makeBlobERK14ImuCalibrationRK14MagCalibration',blob,imu,mag)
    valid=board.call('_ZN18CalibrationStorage7isValidERK15CalibrationBlob',blob)
    saved=board.call('_ZN25RPFlashCalibrationStorage4saveERK15CalibrationBlob',target,blob)
    loaded=board.call('_ZN25RPFlashCalibrationStorage4loadER15CalibrationBlob',target,out)
    readback=unpack('<3f',board.cpu.mem_read(out+12,12))
    ok=valid==1 and saved==1 and loaded==1 and readback==(.25,-.125,.5)
    return dict(padding=padding,valid=valid,saved=saved,loaded=loaded,bias=readback,writes=len(board.writes),match=ok)

def issue(board):
    board.store(CORE_ID,1)
    cmd=RAM+0x30000
    board.cpu.mem_write(cmd,pack('<4H',1880,1700,1600,1300))
    board.call('_ZN9RP2350PWM5writeERK13HALPwmOutputs',board.symbols['_ZL9pwmOutput'],cmd)

def prepare(stalled):
    b=Board(image)
    b.call('_ZN9RP2350PWM10beginFrameEv',b.symbols['_ZL9pwmOutput'])
    issue(b)
    b.advance(False)
    check(b.levels()==[1700,1600,1300,1880], "No active pulse before ordering test")
    if stalled:
        b.now+=20000
        b.store(TIMER+0x28,b.now)
    else:
        issue(b)  # Fresh publication waiting for the next alarm.
    return b

def prelock_ordering(stalled):
    # Core 1 enters the overdue-write guard as core 0 catches up (stalled).
    # Or core 0 has sampled a fresh command and core 1 invalidates it (cancel).
    # Locate the first read of the writer lock in the linked binary. Suspending
    # in the TX stores would leave the lock held and deadlock this simulation.
    run = issue if stalled else lambda board: board.advance(False)
    reference=prepare(stalled)
    writers=reference.symbols['_ZN12_GLOBAL__N_1L7writersE']
    seen=[]
    def observe(cpu,access,address,size,value,_):
        seen.append(cpu.reg_read(UC_ARM_REG_PC))
    reference.cpu.hook_add(UC_HOOK_MEM_READ,observe,begin=writers,end=writers+3)
    run(reference)
    expected=IDLE if stalled else [1700,1600,1300,1880]
    check(seen and reference.levels()==expected, "Unexpected uninterrupted output")
    target=seen[0]
    b=prepare(stalled)
    before=b.levels()
    def suspend(cpu,*unused):
        cpu.emu_stop()
    hook=b.cpu.hook_add(UC_HOOK_CODE,suspend,begin=target,end=target)
    try:
        run(b)
    except RuntimeError as exc:
        if 'Execution limit' not in str(exc): raise
    check(b.cpu.reg_read(UC_ARM_REG_PC)==target and not b.cpu.reg_read(UC_ARM_REG_PRIMASK),
          "Pause must be before the critical section")
    b.cpu.hook_del(hook)
    registers=b.cpu.context_save()
    stack=bytes(b.cpu.mem_read(RAM+0x7c000,0x4000))
    if stalled:
        b.irq()
    else:
        b.store(CORE_ID,1)
        b.call('_ZN9RP2350PWM10invalidateEv')
    interrupt=b.pio.consume_pending()
    check(interrupt==IDLE, "Safe pulse was not submitted immediately")
    b.cpu.context_restore(registers)
    b.cpu.mem_write(RAM+0x7c000,stack)
    b.store(CORE_ID,1 if stalled else 0)
    b.cpu.emu_start(target|1,STOP,count=10000)
    check(b.cpu.reg_read(UC_ARM_REG_PC)==STOP, "Failed to resume writer")
    resumed=b.pio.consume_pending()
    if not stalled:
        issue(b)  # Late completion of a frame sampled before cancellation.
    following=b.advance(False)
    check(resumed==following==IDLE, "Old command was replayed")
    if not stalled:
        return dict(initial=before,after_cancel=interrupt,after_alarm=resumed,
                    after_stale_frame=following)
    return dict(initial=before,after_alarm=interrupt,after_task=resumed,after_2ms=following,
                maintained_idle=resumed==IDLE and following==IDLE)

print(json.dumps(dict(elf_sha256=hashlib.sha256(image).hexdigest(),
                      calibration=[calibration(i) for i in (0,1,204)],
                      pwm=prelock_ordering(True),cancel=prelock_ordering(False)),indent=2))

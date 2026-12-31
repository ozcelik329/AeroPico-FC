"""Compare a deterministic PWM update ordering and save/load through the project ELF simulator.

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
from rp2350_elf_smoke import Pico, RAM, TIMER, CORE_ID, FLASH, FLASH_SIZE, PWM, STOP, IDLE
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_WRITE
from unicorn.arm_const import UC_ARM_REG_PC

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

def prepare():
    b=Board(image)
    issue(b)
    b.advance(False)
    assert b.levels()==[1700,1600,1300,1880]
    b.now+=20000
    b.store(TIMER+0x28,b.now)
    return b

def interleaving():
    # Locate the actual first write of the throttle compare register in this build.
    reference=prepare()
    seen=[]
    def observe(cpu,access,address,size,value,_):
        if address & ~0x3000 == PWM+20+12:
            seen.append(cpu.reg_read(UC_ARM_REG_PC))
    reference.cpu.hook_add(UC_HOOK_MEM_WRITE,observe,begin=PWM,end=PWM+0x3fff)
    issue(reference)
    assert reference.levels()==IDLE and seen
    target=seen[0]
    b=prepare()
    before=b.levels()
    def yield_to_timer(cpu,*unused):
        cpu.emu_stop()
    hook=b.cpu.hook_add(UC_HOOK_CODE,yield_to_timer,begin=target,end=target)
    try:
        issue(b)
    except RuntimeError as exc:
        if 'Execution limit' not in str(exc): raise
    assert b.cpu.reg_read(UC_ARM_REG_PC)==target
    b.cpu.hook_del(hook)
    registers=b.cpu.context_save()
    stack=bytes(b.cpu.mem_read(RAM+0x7c000,0x4000))
    b.irq()
    interrupt=b.levels()
    assert interrupt==IDLE
    b.cpu.context_restore(registers)
    b.cpu.mem_write(RAM+0x7c000,stack)
    b.store(CORE_ID,1)
    b.cpu.emu_start(target|1,STOP,count=10000)
    assert b.cpu.reg_read(UC_ARM_REG_PC)==STOP
    task=b.levels()
    following=b.advance(False)
    return dict(initial=before,after_alarm=interrupt,after_task=task,after_2ms=following,
                maintained_idle=task==IDLE and following==IDLE)
print(json.dumps(dict(elf_sha256=hashlib.sha256(image).hexdigest(),
                      calibration=[calibration(i) for i in (0,1,204)],
                      pwm=interleaving()),indent=2))

"""RP2350 PIO0 register model for the ARM ELF checks.

The linked firmware runs the SDK setup and FIFO writes. Model only the injected
SM instructions used during setup. Hold each pending word until the test asks
for a pull, exercising the busy-FIFO replacement path on repeated 2 ms updates.
No pad timing or concurrent PIO execution is inferred from this model.
"""
from unicorn import UC_HOOK_MEM_WRITE

PIO0 = 0x50200000
FSTAT = PIO0 + 0x04
TXF = PIO0 + 0x10
IMEM = PIO0 + 0x48
SM0 = PIO0 + 0xC8
STRIDE = 0x18
CLKDIV, EXECCTRL, SHIFTCTRL, ADDR, INSTR, PINCTRL = range(0, STRIDE, 4)
FJOIN = 3 << 30


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def pulse_us(word):
    require(word is not None, "No pulse loaded")
    high = (word & 0xffff) + 2
    low = (word >> 16) + 3
    require(1000 <= high <= 2000 and high + low == 20000, f"Bad servo word {word:#x}")
    return high


class ServoPio:
    def __init__(self, board):
        self.board = board
        self.fifo = [None] * 4
        self.osr = [None] * 4
        self.isr = [None] * 4
        self.direction = [None] * 4
        self.low = [None] * 4
        self.enables = []
        self.writes = [0] * 4
        self.replaced = 0
        board.cpu.mem_map(PIO0, 0x4000)
        board.cpu.hook_add(UC_HOOK_MEM_WRITE, self.write, begin=PIO0, end=PIO0 + 0x3fff)
        self.status()

    @property
    def tx_count(self):
        return sum(self.writes)

    def status(self):
        empty = sum((word is None) << sm for sm, word in enumerate(self.fifo))
        self.board.store(FSTAT, (empty << 24) | 0x0f00)

    def write(self, cpu, access, address, size, value, unused):
        require(size == 4, "Unexpected partial PIO store")
        register = address & ~0x3000
        old = self.board.load(register)
        if register != address:
            self.board.alias(cpu, access, address, size, value, unused)
            new = self.board.load(register)
        else:
            new = value
        if register == PIO0:
            if new & 15 and not old & 15:
                # The divider restart mask must be present in THIS write,
                # independently of earlier self-clearing CTRL commands.
                self.enables.append(value & 0xf0f)
        elif TXF <= register < TXF + 16:
            sm = (register - TXF) // 4
            require(self.fifo[sm] is None, f"SM{sm} would queue a stale pulse")
            pulse_us(new)
            self.fifo[sm] = new
            self.writes[sm] += 1
            self.status()
        elif SM0 <= register < SM0 + 4 * STRIDE:
            sm, offset = divmod(register - SM0, STRIDE)
            if offset == SHIFTCTRL and (old ^ new) & FJOIN:
                self.replaced += int(self.fifo[sm] is not None)
                self.fifo[sm] = None
                self.status()
            if offset == INSTR:
                self.inject(sm, new)

    def inject(self, sm, instr):
        base = SM0 + sm * STRIDE
        pins = self.board.load(base + PINCTRL)
        pin = (pins >> 5) & 31
        if instr < 32:  # JMP initial_pc
            self.board.store(base + ADDR, instr)
        elif instr in (0xe09f, 0xe081, 0xe000):  # SET PINDIRS or SET PINS, 0
            require((pins >> 26) & 7 == 1, f"SM{sm} SET must address one pin")
            (self.direction if instr & 0x80 else self.low)[sm] = pin
        elif instr == 0x8080:  # PULL NOBLOCK on prefilled FIFO
            require(self.fifo[sm] is not None, f"SM{sm} empty initial pull")
            self.osr[sm], self.fifo[sm] = self.fifo[sm], None
            self.status()
        elif instr == 0xa0c7:  # MOV ISR, OSR
            self.isr[sm] = self.osr[sm]
        else:
            raise RuntimeError(f"Unmodeled PIO setup instruction {instr:#x}")

    def verify_setup(self, pins, idle):
        load = self.board.load
        require(load(PIO0) & 15 == 15 and self.enables == [0xf0f], "PIO0 startup not synchronous")
        require(self.direction == self.low == pins, "Incorrect pin direction or initial SET")
        require(load(PIO0 + 0x168) == 0, "Unexpected GPIO base")
        require(self.osr == self.isr and list(map(pulse_us, self.isr)) == idle,
                "Unsafe PIO startup or missing ISR fallback")
        require(self.tx_count == 4 and not any(self.fifo), "Unexpected initial PIO queue")
        start = load(SM0 + ADDR)
        # Relocated servo_frame.pio instructions, including both JMP targets.
        program = [0x6030, 0x6050, 0xe201, 0x0243 + start, 0xe200,
                   0xa026, 0x8080, 0xa027, 0x0086 + start]
        require(start + len(program) <= 32, "Invalid PIO instruction address")
        require([load(IMEM + 4*(start+i)) for i in range(len(program))] == program,
                "Incorrect loaded servo program")
        for sm, pin in enumerate(pins):
            base = SM0 + sm * STRIDE
            ctrl = load(base + EXECCTRL)
            shifts = load(base + SHIFTCTRL)
            mapping = load(base + PINCTRL)
            require(load(base + CLKDIV) == 50 << 16, "Expected 3 MHz SM clock")
            require(load(base + ADDR) == start and (ctrl >> 7) & 31 == start and
                    (ctrl >> 12) & 31 == start + len(program) - 1, "Incorrect wrap or entry")
            require(shifts & (FJOIN | (1 << 17) | (1 << 19)) == 1 << 19, "Wrong FIFO or shift mode")
            require((mapping >> 5) & 31 == pin and (mapping >> 26) & 7 == 1, "Wrong SET mapping")
        return {"divider": 50, "program_offset": start, "instructions": len(program),
                "set_pins": self.direction, "clock_hz": 3000000, "synchronous_mask": 15}

    def levels(self):
        # Observe the words the firmware has actually submitted, without
        # claiming to have measured any physical pulses.
        return [pulse_us(word if word is not None else self.osr[i])
                for i, word in enumerate(self.fifo)]

    def consume_pending(self):
        require(all(word is not None for word in self.fifo), "Incomplete PIO refresh")
        self.osr = self.fifo.copy()
        self.fifo = [None] * 4
        self.status()
        return self.levels()

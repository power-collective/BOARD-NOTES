#!/usr/bin/env python3
"""
system_cov.py -- directed equivalence for src/system.c: what random single calls cannot reach
(HAL polling loops, the never-returning main loop, the STOP/wake loop, long sequences of the
10 kHz PB6/PB7 link state machine up to the 5-long-pulse DFU erase, the 1 kHz SysTick divider).

    $PY tools/system_cov.py [-n 200] [-v] [scenario ...]

Reuses tools/equiv.py (build, Emu: memory map + MMIO logging). Code hooks on the entry of the
functions in STUBS (per build, by symbol) return at once with a seeded status (mostly HAL_OK)
and log the call into the write list as a pseudo-entry (0xFFFF0000 + index, then the arguments;
struct arguments by content, since stack addresses differ between builds). So the call order
and arguments are compared along with the real MMIO writes, MMIO read addresses, SRAM at the
end and how each run ended.

Special stubs
  HAL_PWR_EnterSTOPMode  models the wake-up: with p = 1/2 it plants EXTI_PR (bit 2 / 5 / 6 /
                         none) and "returns into" EXTI2_3 or EXTI4_15_IRQHandler (PC = handler,
                         LR unchanged), so HAL_GPIO_EXTI_IRQHandler + HAL_GPIO_EXTI_Callback run
                         for real; otherwise an LPTIM wake (loop goes round). After 6 wakes PA2
                         (line 2) is forced so every trial leaves the STOP loop.
  fire_state_machine     (main loop only) iteration counter: plants the next iteration's events
                         (EV_200HZ always, the others at random), PA2 / PB5 levels, battery mV,
                         idle seconds near the sleep threshold, draw-hold near 14 s, ...; stops
                         after --loops iterations.
  HAL_GPIO_ReadPin /     (link scenarios) a model of the shared PB6/PB7 line: the base drives a
  HAL_GPIO_WritePin      scripted waveform, the pod's PB7 open-drain pulls it low, the base acks
                         the pod's data pulses (low 1.5 ms after release, for 2 ms).
  HAL_FLASHEx_Erase      logged by content, writes page_error = 0xFFFFFFFF (or junk, p = 0.1)
  HAL_NVIC_SystemReset   logged, stops the run (stock: 'b .' after the AIRCR write)
  Error_Handler          ('b .' in stock) logged and returned from
  app_main               only when main() is under test: logged, then the run stops

Scenarios
  init      main(): vector copy, VTOR, app_main (stubbed)
  mainloop  app_main(): boot + N loop iterations with planted events (incl. sleep entries)
  sleep     enter_sleep(): de-init, STOP loop with EXTI/LPTIM wakes, re-init
  clocks    board_init() to the end (SystemClock_Config, IWDG, GPIO, TIM3, PB5 EXTI, ...)
  link      pb6_gesture_task() x 3000 ticks on a random base waveform (all frame classes,
            malformed frames, long idle high / dead low), random link_send() calls in between
  dfu       pb6_gesture_task() x up to 40000 ticks: 5 frames with a 40..480 ms data pulse
            (sometimes one short frame in between, which restarts the count) -> marker erase
            + reset
  guards    input_debounce() (10 Hz) and iwdg_task() (100 Hz) interleaved for 3000 calls on
            PA2 / PB5 waveforms (dock/undock, 14 s draw, rapid PB5 edges); enter_sleep stubbed
  systick   SysTick_Handler() x 1500 from planted dividers around every threshold
"""
import os, sys, struct, random, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv as E
from unicorn import UC_HOOK_CODE, UcError
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
                               UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
                               UC_ARM_REG_R12, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP)

ARGREG = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
STUBS = {
    'HAL_RCC_OscConfig': [('s', 0x2c)], 'HAL_RCC_ClockConfig': [('s', 0x10), 'v'],
    'HAL_RCCEx_PeriphCLKConfig': [('s', 0x18)], 'HAL_IWDG_Init': ['v'],
    'HAL_ADC_DeInit': ['v'], 'HAL_DMA_DeInit': ['v'],
    'HAL_PWR_EnterSTOPMode': ['v', 'b'],
    'HAL_FLASHEx_Erase': [('s', 12)], 'HAL_NVIC_SystemReset': [],
    'adc_init': [],                  # ADC calibration polls with a HAL_GetTick timeout
    'fire_state_machine': [],        # other module; main-loop iteration counter here
    'Error_Handler': [],
    'app_main': [],
    'enter_sleep': [],               # only in 'guards'
    'HAL_GPIO_ReadPin': ['v', 'v'],  # only in link scenarios
    'HAL_GPIO_WritePin': ['v', 'v', 'v'],
}
OPTIONAL = {'app_main': 'stub_app_main', 'enter_sleep': 'stub_sleep',
            'HAL_GPIO_ReadPin': 'line', 'HAL_GPIO_WritePin': 'line', 'fire_state_machine': 'loopctl'}
SYMS = {}

G_EVENTS, EXTI_PR, GPIOA_IDR, GPIOB_IDR = 0x200001AC, 0x4002180C, 0x50000010, 0x50000410
BASELINE_COV = {}   # label -> stock address, counted on the baseline image only
COV = {
    'dfu_erase': 0x08001950, 'long_frame': 0x0800193e, 'class_change': 0x0800198e,
    'rx_ack': 0x080019a8, 'tx_acked': 0x08001b08, 'tx_noack': 0x08001ace,
    'hi_sat_send7': 0x08001816, 'lo_sat': 0x08001848, 'stop_loop': 0x080051fa,
    'wake_exti': 0x08002eb0, 'sleep_from_idle': 0x0800586c, 'docked4': 0x08001ce8,
    'heartbeat': 0x08001d32, 'undock_full': 0x08001d70, 'undock': 0x08001d82,
    'lockout_edges': 0x08004860, 'draw_14s': 0x080048c4, 'pb5_low_reset': 0x080048dc,
    'div_wrap': 0x08005108, 'ev_1hz': 0x080050f0, 'ev10s_clear': 0x08005888,
}


def u8(uc, a): return uc.mem_read(a, 1)[0]
def u16(uc, a): return struct.unpack('<H', uc.mem_read(a, 2))[0]
def u32(uc, a): return struct.unpack('<I', uc.mem_read(a, 4))[0]
def w8(uc, a, v): uc.mem_write(a, bytes([v & 0xFF]))
def w16(uc, a, v): uc.mem_write(a, struct.pack('<H', v & 0xFFFF))
def w32(uc, a, v): uc.mem_write(a, struct.pack('<I', v & 0xFFFFFFFF))


class Line:
    """shared PB6/PB7 wire: base waveform AND pod's PB7 open drain; base acks pod pulses"""
    def __init__(self, segs, acks=True):
        self.segs = segs
        self.acks = acks          # does the base acknowledge the pod's data pulses?          # list of (level, ticks)
        self.i, self.left = 0, segs[0][1] if segs else 0
        self.pb7 = 1
        self.pb7_low_since = None
        self.t = 0
        self.ack = None           # (start, end) tick window of the base's ack low

    def base(self):
        if self.ack and self.ack[0] <= self.t < self.ack[1]:
            return 0
        if self.i >= len(self.segs):
            return 1
        return self.segs[self.i][0]

    def level(self):
        return self.base() & self.pb7

    def tick(self):
        self.t += 1
        if self.i < len(self.segs):
            self.left -= 1
            if self.left <= 0:
                self.i += 1
                if self.i < len(self.segs):
                    self.left = self.segs[self.i][1]

    def write_pb7(self, v):
        v = 1 if v else 0
        if v == 0 and self.pb7 == 1:
            self.pb7_low_since = self.t
        if v == 1 and self.pb7 == 0 and self.pb7_low_since is not None:
            if self.acks and self.t - self.pb7_low_since > 50:   # a data pulse (> 5 ms): ack it
                self.ack = (self.t + 15, self.t + 35)
        self.pb7 = v


class StubEmu(E.Emu):
    def __init__(self, image):
        super().__init__(image)
        self.syms = SYMS[image]
        self.opts = {}
        self.cov = {}
        self.baseline = self.syms.get('main', 0) & ~1 == 0x080011b4
        if self.baseline:
            for lab, addr in COV.items():
                self.uc.hook_add(UC_HOOK_CODE, self._probe(lab), begin=addr, end=addr)
        for i, (name, desc) in enumerate(STUBS.items()):
            if name in self.syms:
                a = self.syms[name] & ~1
                self.uc.hook_add(UC_HOOK_CODE, self._stub(i, name, desc), begin=a, end=a)

    def _probe(self, lab):
        def cb(uc, addr, size, _):
            self.cov[lab] = self.cov.get(lab, 0) + 1
        return cb

    def _log(self, i, size, v):
        self.wlog.append((0xFFFF0000 + i, size, v))

    def _ret(self, uc, v):
        uc.reg_write(UC_ARM_REG_R0, v)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)

    def _stub(self, i, name, desc):
        def cb(uc, addr, size, _):
            if name in OPTIONAL and not self.opts.get(OPTIONAL[name]):
                return
            self._log(i, 0, 0)
            for k, d in enumerate(desc):
                v = uc.reg_read(ARGREG[k])
                if d == 'b':
                    self._log(i, 1, v & 0xFF)
                elif d == 'v':
                    self._log(i, 4, v)
                else:
                    blob = bytes(uc.mem_read(v, d[1]))
                    for o in range(0, d[1], 4):
                        self._log(i, 4, struct.unpack('<I', blob[o:o + 4])[0])
            r = self.srng
            if name in ('app_main', 'HAL_NVIC_SystemReset'):
                self.stopped = name
                uc.emu_stop()
                return
            if name == 'HAL_PWR_EnterSTOPMode':
                self.wakes += 1
                if self.wakes >= 6:
                    w32(uc, EXTI_PR, 0x04)
                    uc.reg_write(UC_ARM_REG_PC, self.syms['EXTI2_3_IRQHandler'] | 1)
                    return
                if r.random() < 0.5:
                    w32(uc, EXTI_PR, r.choice([0x04, 0x20, 0x40, 0x60, 0x00, r.getrandbits(16)]))
                    h = r.choice(['EXTI2_3_IRQHandler', 'EXTI4_15_IRQHandler', 'EXTI0_1_IRQHandler'])
                    uc.reg_write(UC_ARM_REG_PC, self.syms[h] | 1)
                    return
                self._ret(uc, 0)
                return
            if name == 'HAL_FLASHEx_Erase':
                w32(uc, uc.reg_read(UC_ARM_REG_R1), 0xFFFFFFFF if r.random() < 0.9 else r.getrandbits(32))
            if name == 'HAL_GPIO_ReadPin':
                self._ret(uc, self.line.level() if uc.reg_read(UC_ARM_REG_R1) == 0x40 else r.getrandbits(1))
                return
            if name == 'HAL_GPIO_WritePin':
                if uc.reg_read(UC_ARM_REG_R0) == 0x50000400 and uc.reg_read(UC_ARM_REG_R1) == 0x80:
                    self.line.write_pb7(uc.reg_read(UC_ARM_REG_R2))
                self._ret(uc, 0)
                return
            if name == 'fire_state_machine':
                self.loops += 1
                if self.plant_loop:
                    self.plant_loop(uc, r)
                if self.loops >= self.max_loops:
                    self.stopped = 'loops'
                    uc.emu_stop()
                    return
                self._ret(uc, 0)
                return
            if name in ('HAL_RCC_OscConfig', 'HAL_RCC_ClockConfig', 'HAL_RCCEx_PeriphCLKConfig',
                        'HAL_IWDG_Init', 'HAL_FLASHEx_Erase'):
                ret = 0 if r.random() < 0.97 else r.choice([1, 2, 3])
            elif name == 'Error_Handler':
                ret = 0
            else:
                ret = 0 if r.random() < 0.95 else r.choice([1, 2, 3])
            self._ret(uc, ret)
        return cb

    # ---- a trial = setup (random machine state as in equiv.py, handles valid) + calls -----
    def setup(self, seed, bias, plant=None, **opts):
        uc, r = self.uc, E.R(seed)
        self.srng = random.Random(seed * 7 + 3)
        self.opts = opts
        self.loops, self.wakes, self.stopped = 0, 0, None
        self.max_loops = opts.get('max_loops', 10 ** 9)
        self.plant_loop = opts.get('plant_loop')
        self.line = opts.get('line_obj')
        uc.mem_write(E.FLASH[0], self.image)
        uc.mem_write(0x1FFF0000, E.fill(r, 0x1000, False))
        uc.mem_write(0x20000000, E.fill(r, 0x2000, bias))
        r.random()
        for a_, v_ in E.HANDLE_FIXUPS.items():
            uc.mem_write(a_, struct.pack('<I', v_))
        blob = E.fill(r, 0x400 * len(self.BLOCKS), bias)
        for i, base in enumerate(self.BLOCKS):
            uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
        if plant:
            plant(uc, random.Random(seed ^ 0x3C3C))
        self.wlog, self.rlog = [], []
        self.end = 'return'

    def call(self, entry, args=(), limit=2_000_000):
        uc = self.uc
        for i, reg in enumerate(ARGREG):
            uc.reg_write(reg, args[i] if i < len(args) else 0)
        for reg in (UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7, UC_ARM_REG_R12):
            uc.reg_write(reg, 0xDEAD0000)
        uc.reg_write(UC_ARM_REG_SP, E.SP0)
        uc.reg_write(UC_ARM_REG_LR, E.RET_MAGIC | 1)
        try:
            uc.emu_start(entry | 1, E.RET_MAGIC, count=limit)
            if self.stopped:
                self.end = 'stop:' + self.stopped
            elif uc.reg_read(UC_ARM_REG_PC) & ~1 != E.RET_MAGIC:
                self.end = 'limit'
        except UcError as e:
            self.end = 'fault:%s@%08x' % (e, uc.reg_read(UC_ARM_REG_PC))
        return self.end == 'return'

    def ram(self):
        return bytes(self.uc.mem_read(E.RAM_CMP[0], E.RAM_CMP[1] - E.RAM_CMP[0]))


# ---- planting ----------------------------------------------------------------------------
def set_bit(uc, a, mask, on):
    v = u32(uc, a)
    w32(uc, a, (v | mask) if on else (v & ~mask))


def plant_common(uc, r):
    w16(uc, 0x20000248, r.choice([3000, 3500, 3700, 4100, 4270, 4271, 4300, r.randrange(2500, 4400)]))
    w8(uc, 0x20000239, r.choice([0, 0, 0, 1]))
    w8(uc, 0x200002D4, r.getrandbits(8))
    set_bit(uc, GPIOA_IDR, 0x04, r.random() < 0.5)
    set_bit(uc, GPIOB_IDR, 0x20, r.random() < 0.5)


def plant_loop(uc, r):
    ev = 0x02
    for b in (0x01, 0x04, 0x08, 0x10, 0x20, 0x40):
        if r.random() < 0.3:
            ev |= b
    w8(uc, G_EVENTS, (u8(uc, G_EVENTS) & 0x80) | ev)
    if r.random() < 0.2:
        set_bit(uc, GPIOA_IDR, 0x04, r.random() < 0.5)       # dock
    if r.random() < 0.2:
        set_bit(uc, GPIOB_IDR, 0x20, r.random() < 0.5)       # draw
    if r.random() < 0.1:
        w16(uc, 0x200001B8, r.choice([0, 4, 5, 6]))           # idle seconds
    if r.random() < 0.05:
        w16(uc, 0x200001B4, r.choice([1398, 1399, 1400]))     # draw hold
    if r.random() < 0.05:
        w8(uc, 0x200001AF, r.choice([0, 30, 31, 40]))         # PB5 edges
        w16(uc, 0x200001B2, r.choice([399, 400, 401, 699, 700, 701]))
    if r.random() < 0.1:
        w8(uc, 0x20000244, r.getrandbits(8))
    if r.random() < 0.05:
        w8(uc, 0x20000239, r.choice([0, 1]))


def plant_mainloop(uc, r):
    plant_common(uc, r)
    w8(uc, G_EVENTS, (r.getrandbits(8) & 0x7F) | 0x02)   # EV_200HZ: first iteration reaches the counter
    w32(uc, 0x40021060, r.getrandbits(32))                   # RCC_CSR


def plant_sleep(uc, r):
    plant_common(uc, r)
    w8(uc, G_EVENTS, r.getrandbits(8))
    w16(uc, 0x20000248, r.choice([1051, 1500, 3000, 3700, 4200, r.randrange(1100, 5000)]))


def plant_link(uc, r):
    w8(uc, 0x200002D4, r.getrandbits(8) & ~0x08 if r.random() < 0.7 else r.getrandbits(8))
    w8(uc, 0x200002D8, r.choice([0, 1, 1, 1, 2, 3, 4, 5, 6, 7, 9]))
    w8(uc, 0x200002D6, r.choice([0, 1, 2, 3]))
    w8(uc, 0x200002DA, r.choice([0, 0, 3, 4]))
    w16(uc, 0x200002DE, r.choice([0, 0, 50, 5004, 5005]))
    w16(uc, 0x200002E0, r.choice([0, 0, 50, 5004, 5005]))
    w16(uc, 0x2000023C, r.choice([0, 1, 300]))
    w16(uc, 0x20000240, r.choice([0, 1, 300]))
    w8(uc, 0x20000238, r.choice([0, 1, 2]))
    w32(uc, 0x200001C0, r.choice([0, 20000, 20001, r.getrandbits(32)]))


def plant_dfu(uc, r):
    plant_link(uc, r)
    w8(uc, 0x200002D4, 0)          # RX, line alive
    w8(uc, 0x200002D8, 1)
    w8(uc, 0x200002DA, 0)
    w16(uc, 0x200002DE, 200)
    w16(uc, 0x200002E0, 0)


def plant_guards(uc, r):
    plant_common(uc, r)
    for a in (0x20000245, 0x20000246, 0x200001B0, 0x200001AF):
        w8(uc, a, r.choice([0, 0, 2, 3, 4, 5, 6, 49, r.getrandbits(8)]))
    for a in (0x200001B2, 0x200001B4, 0x200002DC):
        w16(uc, a, r.choice([0, 0, 1, 10, 399, 700, 1390, r.getrandbits(16)]))


def plant_systick(uc, r):
    w16(uc, 0x200001B6, r.choice([0, 1, 3, 4, 9, 38, 98, 997, 998, 999, 1997, 9000, 9998, 9999,
                                  10000, 10001, 0x7FFF, 0xFFFE, 0xFFFF, r.getrandbits(16)]))


# ---- waveforms -----------------------------------------------------------------------------
def frame(r, data, valid=False):
    if valid:     # sync low 2..4 ms, gap high 2.5..3.5 ms (counted one tick short by the pod)
        return [(1, r.choice([60, 120, 200])), (0, r.choice([22, 30, 39])),
                (1, r.choice([27, 30, 34])), (0, data), (1, 80)]
    return [(1, r.choice([60, 120, 200])), (0, r.choice([25, 30, 35, r.randrange(15, 45)])),
            (1, r.choice([28, 30, 32, r.randrange(20, 40)])), (0, data), (1, 80)]


def link_wave(r):
    segs = [(1, r.choice([10, 1500]))]                      # quiet start: room for a no-ack TX
    for _ in range(r.randrange(4, 12)):
        k = r.random()
        if k < 0.6:
            segs += frame(r, r.choice([50, 100, 151, 150, 152, 200, 300, 399, 400, 401, 402, 600, r.randrange(5, 800)]), r.random() < 0.6)
        elif k < 0.75:
            segs.append((1, r.choice([100, 600, 5100])))      # idle high (>= 500 ms saturates)
        elif k < 0.85:
            segs.append((0, r.choice([300, 5100])))           # line dead
        else:
            segs.append((r.getrandbits(1), r.randrange(1, 60)))   # glitch
    return segs


def dfu_wave(r):
    segs = [(1, 150)]
    n = 0
    while n < 5:
        if n >= 2 and r.random() < 0.15:
            segs += frame(r, r.choice([100, 200]), True)      # short frame resets the count
            n = 0
            continue
        segs += frame(r, r.choice([402, 450, 1000, 4000, 4800]), True)
        n += 1
    return segs + [(1, 2000)]


# ---- scenarios -----------------------------------------------------------------------------
def scen_single(fname, plant=None, args=(), **opts):
    def run(em, seed, bias):
        em.setup(seed, bias, plant, **opts)
        em.call(em.syms[fname], args, limit=opts.get("limit", 4_000_000))
    return run


def scen_link(dfu):
    def run(em, seed, bias):
        r = random.Random(seed ^ 0x77)
        quiet = not dfu and r.random() < 0.25    # base silent: the pod's TX times out (no ack)
        line = Line(dfu_wave(r) if dfu else [(1, 6000)] if quiet else link_wave(r),
                    dfu or (not quiet and r.random() < 0.7))
        em.setup(seed, bias, plant_dfu if dfu else plant_link, line=True, line_obj=line)
        n = 40000 if dfu else 3000
        for t in range(n):
            if not dfu and ((not quiet and r.random() < 0.004) or (t == 0 and (quiet or r.random() < 0.5))):
                if not em.call(em.syms['fn_08004e38'], (r.choice([0, 1, 2, 3, 4, 5, 6, 7, 8, 9]),)):
                    return
            if not em.call(em.syms['pb6_gesture_task']):
                return
            line.tick()
            if dfu and line.i >= len(line.segs):
                return
    return run


def scen_guards(em, seed, bias):
    r = random.Random(seed ^ 0x99)
    em.setup(seed, bias, plant_guards, stub_sleep=True)
    uc = em.uc
    pa2, pb5, left_a, left_b = 1, 0, 0, 0
    for t in range(3000):
        if left_a <= 0:
            pa2 ^= 1
            left_a = r.choice([1, 2, 3, 4, 5, 6, 30, 200])
        if left_b <= 0:
            pb5 ^= 1
            left_b = r.choice([1, 2, 3, 10, 49, 50, 60, 1500])
        left_a -= 1; left_b -= 1
        set_bit(uc, GPIOA_IDR, 0x04, pa2)
        set_bit(uc, GPIOB_IDR, 0x20, pb5)
        if pb5 and r.random() < 0.3:
            w8(uc, 0x200001AF, (u8(uc, 0x200001AF) + 1) & 0xFF)   # EXTI edge counter
        if r.random() < 0.01:
            w16(uc, 0x20000248, r.choice([4000, 4270, 4271, 4300]))
        if not em.call(em.syms['iwdg_task']):
            return
        if t % 10 == 0 and not em.call(em.syms['input_debounce']):
            return


def scen_systick(em, seed, bias):
    em.setup(seed, bias, plant_systick)
    for _ in range(1500):
        if not em.call(em.syms['SysTick_Handler']):
            return


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-n', type=int, default=200)
    ap.add_argument('--loops', type=int, default=300)
    ap.add_argument('--seed', type=int, default=11)
    ap.add_argument('-v', action='store_true')
    ap.add_argument('scen', nargs='*')
    a = ap.parse_args()

    da, db = E.build('src/system.c')
    sa, sb = E.symbols(da + '/app.elf'), E.symbols(db + '/app.elf')
    ia, ib = E.load_image(da), E.load_image(db)
    SYMS[ia], SYMS[ib] = sa, sb
    ea, eb = StubEmu(ia), StubEmu(ib)
    rev_a = {v & ~1: k for k, v in sa.items() if 0x08001000 <= v < 0x08010000}
    rev_b = {v & ~1: k for k, v in sb.items() if 0x08001000 <= v < 0x08010000}

    def ram_diff(A, B):
        if A == B:
            return None
        for off in range(0, len(A), 4):
            x, y = A[off:off + 4], B[off:off + 4]
            if x != y:
                va, vb = struct.unpack('<I', x)[0], struct.unpack('<I', y)[0]
                if not E.same_symbol(va, vb, sa, rev_b, rev_a):
                    return 'RAM %08x: %08x vs %08x' % (0x20000000 + off, va, vb)
        return None

    def log_diff(kind, la, lb):
        if la == lb:
            return None
        k = next((i for i in range(min(len(la), len(lb))) if la[i] != lb[i]), min(len(la), len(lb)))
        fmt = (lambda e: '%08x/%d=%x' % e) if kind == 'write' else (lambda e: '%08x/%d' % e)
        return 'MMIO %s #%d: %s vs %s (of %d/%d)' % (kind, k, fmt(la[k]) if k < len(la) else '-',
                                                    fmt(lb[k]) if k < len(lb) else '-', len(la), len(lb))

    SCEN = {
        'init':     (scen_single('main', stub_app_main=True), ('stop',)),
        'mainloop': (scen_single('app_main', plant_mainloop, loopctl=True, max_loops=a.loops,
                                 plant_loop=plant_loop, limit=60_000_000), ("stop",)),
        'sleep':    (scen_single('enter_sleep', plant_sleep), ('return',)),
        'clocks':   (scen_single('board_init', plant_common), ('return',)),
        'link':     (scen_link(False), ('return', 'stop')),
        'dfu':      (scen_link(True), ('stop',)),
        'guards':   (scen_guards, ('return',)),
        'systick':  (scen_systick, ('return',)),
    }
    bad = 0
    for sc in (a.scen or list(SCEN)):
        run, okends = SCEN[sc]
        fails, ends, first, loops = 0, {}, None, 0
        ea.cov = {}
        n = a.n if sc not in ('dfu',) else max(20, a.n // 4)
        for t in range(n):
            seed = a.seed * 1000003 + t
            bias = t % 4 != 3
            run(ea, seed, bias)
            A = (ea.end, list(ea.wlog), list(ea.rlog), ea.ram(), ea.loops)
            run(eb, seed, bias)
            B = (eb.end, list(eb.wlog), list(eb.rlog), eb.ram(), eb.loops)
            loops += A[4]
            ends[A[0].split(':')[0]] = ends.get(A[0].split(':')[0], 0) + 1
            why = []
            if A[0] != B[0]:
                why.append('end %s vs %s' % (A[0], B[0]))
            if A[0].split(':')[0] not in okends:
                why.append('unexpected ending %s' % A[0])
            for d in (log_diff('write', A[1], B[1]), log_diff('read', A[2], B[2]), ram_diff(A[3], B[3])):
                if d:
                    why.append(d)
            if A[4] != B[4]:
                why.append('loops %d vs %d' % (A[4], B[4]))
            if why:
                fails += 1
                first = first or (t, seed, why)
                if a.v:
                    print('   trial %d: %s' % (t, ' | '.join(why)))
        extra = ('   loops/trial %.0f' % (loops / n)) if sc == 'mainloop' else ''
        print('%-10s %s %d/%d trials differ   endings %s%s' % (
            sc, 'OK  ' if not fails else 'FAIL', fails, n,
            ' '.join('%s=%d' % kv for kv in sorted(ends.items())), extra))
        if first:
            print('   first: trial %d (seed %d): %s' % (first[0], first[1], ' | '.join(first[2])))
        if ea.cov:
            print('   coverage: ' + ' '.join('%s=%d' % kv for kv in sorted(ea.cov.items())))
        bad += fails > 0
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()

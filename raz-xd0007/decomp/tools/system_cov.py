#!/usr/bin/env python3
"""
system_cov.py -- directed harness for src/system.c (complements tools/equiv.py).

    V=a $PY tools/system_cov.py [fn ...] [-n 2000] [-v] [--seed S]

Random state cannot reach most of the system code: main() hangs in wait_ms(500) (no tick ISR),
the sleep path hangs in RCC/SPI polling, an upload data block needs a matching checksum, the
tick ISR's slow-tick branch needs two prescalers at their limit, and the stock code reads stale
stack bytes (draw_exti_init: GPIO_Pull/Current + NVIC priority; sleep_park_pins: GPIO_Current; the
SPI deinit functions it calls: GPIO_Pull) whose value depends on the caller's register allocation.

This harness reuses equiv.py's builds/emulator/comparison and adds, per trial:
  * planted scenarios (RAM state near every threshold, valid/invalid upload frames, GPIO PID,
    TIM6/USART status bits),
  * stubs (code hooks on entry, looked up per build by symbol): the stub logs a pseudo-write
    (0xFFFF0000+i, args...) into the write log, so call order and arguments are compared, and
    returns a seeded value. GPIO_InitPeripheral / NVIC_Init are stubbed too and log their struct
    contents with the stale-stack fields masked (GPIO_Current always -- the C code never sets it
    except via GPIO_InitStruct --, GPIO_Pull for the PA0 IT_RISING call of draw_exti_init, NVIC
    priority of the EXTI0_1 enable). Those three are exactly tested by equiv.py in the functions
    that own the struct (draw_exti_init, sleep_wake_sources_init, swd_pins_init, ...).
  * a "world" model (stub on main-loop callees power_poll/ui_check_version_request, probe on upload_poll) that
    randomly moves the idle counter / button / UI state / upload mode / frames / watchdog feed, so
    the main loop's sleep and upload branches run; after a seeded number of passes it ends main as
    if returning, so the final SRAM is compared too (equiv.py skips SRAM on instruction-limit ends).
  * PLL lock (RCC_EnablePll stub sets PLLRDF) and STOP entry (WFI halts unicorn: stubbed, modelled
    as an EXTI0/EXTI2 wake).
Planted-bug check: 18 mutations of src/system.c, all detected (see notes_system.md).
Under this harness args_system.py's KNOWN list is empty (SYSTEM_COV=1).
"""
import sys, os, random, struct, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv
from equiv import R, fill, RET_MAGIC, SP0, RAM_CMP
from unicorn import UC_HOOK_CODE, UcError
from unicorn.arm_const import *

FUNCS = ['main', 'sys_sleep', 'board_gpio_init', 'sleep_park_pins', 'LPTIM_TIM6_IRQHandler', 'button_debounce_tick',
         'USART2_IRQHandler', 'uart_frame_gap_tick', 'upload_poll', 'uart_cmd_exit_upload', 'uart_cmd_enter_upload', 'uart_upload_block',
         'uart_send3', 'upload_timeout_tick', 'clock_config', 'wdt_check_loop_stall', 'wdt_check_tick_stall', 'draw_glitch_window_tick',
         'draw_event_window_tick', 'EXTI0_1_IRQHandler', 'meas_sample4', 'usart2_init']

# stub name -> (number of logged argument registers, return kind)
STUBS = {
    # other modules / heavy init (same asm in both builds; stubbed to get past polling loops)
    'lcd_spi_shutdown': (0, 0), 'flash_spi_power_down': (0, 0), 'backlight_idle_dim': (0, 0), 'tick_timer_init': (0, 0),
    'pwm_init': (0, 0), 'adc_start': (0, 0), 'flash_spi_init': (0, 0), 'lcd_spi_init': (0, 0),
    'lcd_power_on_blocking': (0, 0), 'batt_init_cold': (0, 0), 'flash_load_usage': (0, 0), 'ui_draw_home': (0, 0),
    'backlight_wake': (0, 0), 'power_poll': (0, 'world'), 'ui_dispatch': (0, 0), 'ui_check_version_request': (0, 'world'),
    'fire_draw_poll': (0, 0), 'lcd_power_state_reset': (0, 0), 'batt_init_wake': (0, 0), 'batt_update_empty_flag': (0, 0),
    'chg_disable': (0, 0), 'heater_measure_coil_ohms': (0, 'float'), 'heater_off': (0, 0), 'heater_duty_calc': (0, 0),
    'heater_set_duty': (1, 0), 'ui_anim_pace_reset': (0, 0), 'ui_anim_frame_reset': (0, 0), 'filter_trimmed_mean_u32': (2, 'samples'),
    'flash_sector_erase': (1, 0), 'flash_write': (3, 0), 'usart2_clock_enable': (0, 0), 'draw_idle_sample': (0, 0),
    'batt_ring_push': (0, 0), 'ui_screen_timer_tick': (0, 0), 'draw_debounce_tick': (0, 0), 'power_tick_set': (1, 0),
    'heater_stuck_watchdog': (0, 0), 'led_tick_count': (0, 0), 'ui_logo_pace_tick': (0, 0), 'led_fade_tick': (0, 0),
    'led_breathe_from_on': (0, 0), 'ui_enter_screen': (0, 0), 'ui_anim_pace_tick': (0, 0),
    # own functions that only wait (tested directly by equiv.py)
    'wait_ms': (1, 0), 'delay_loop': (1, 0),
    # library calls that poll hardware
    'PWR_EnterSTOPMode': (1, 'stop'), 'RCC_EnablePll': (1, 'pll'), 'RCC_DeInit': (0, 0), 'RCC_WaitHsiStable': (0, 'ok'), 'RCC_WaitHseStable': (0, 'ok'),
    'RCC_GetSysclkSrc': (0, 'sysclk'), 'USART_Init': (2, 0), 'USART_ClrFlag': (2, 0), 'ADC_DeInit': (1, 0), 'TIM_DeInit': (1, 0),
    # struct-logging stubs (stale-stack fields masked)
    'GPIO_InitPeripheral': (2, 'gpio'), 'NVIC_Init': (1, 'nvic'),
}
WORLD_PROBES = ['upload_poll']
NOSTUB_WHEN_TESTED = {'delay_loop', 'wait_ms'}
SYMS = {}


def w32(uc, a, v): uc.mem_write(a, struct.pack('<I', v & 0xFFFFFFFF))
def w16(uc, a, v): uc.mem_write(a, struct.pack('<H', v & 0xFFFF))
def w8(uc, a, v):  uc.mem_write(a, bytes([v & 0xFF]))
def r8(uc, a):     return uc.mem_read(a, 1)[0]
def r32(uc, a):    return struct.unpack('<I', uc.mem_read(a, 4))[0]


def near(r, lim, span=3):
    return r.choice([lim - 1, lim, lim + 1, r.randrange(max(0, lim - span), lim + span + 1), 0, 0xFFFA,
                     r.getrandbits(16)])


def plant_frame(uc, r, kind):
    """kind 1: data frame (128 B + len + u32 checksum), kind 2: 3-byte command"""
    buf = 0x20000194
    if kind == 2:
        cmd = r.choice([b'\x01\x01\xaa', b'\x01\x01\xee', b'\x01\x01\xab', b'\x01\x02\xaa', b'\x00\x01\xee'])
        uc.mem_write(buf, cmd)
    else:
        data = bytes(r.getrandbits(8) for _ in range(128))
        n = r.choice([0x80, 0x80, 0x80, 0, 1, 0x7F, 0xFF, r.getrandbits(8)])
        uc.mem_write(buf, data)
        w8(uc, buf + 0x80, n)
        whole = bytes(uc.mem_read(buf, 0x101))
        s = sum(whole[:n]) & 0xFFFF
        if r.random() < 0.25:
            s = r.choice([s ^ 1, s + 0x10000, r.getrandbits(32)])
        uc.mem_write(buf + 0x81, struct.pack('<I', s & 0xFFFFFFFF))


def plant(uc, r, name):
    """scenario per function under test (applied after the random fill)"""
    # USART2 STS: TXDE|TXC usually set so the transmit loop finishes
    if r.random() < 0.9:
        w16(uc, 0x40004400, 0xC0 | r.getrandbits(6))
    # RCC CTRL PLL ready
    if r.random() < 0.9:
        w32(uc, 0x40021000, r32(uc, 0x40021000) | (1 << 25))
    if r.random() < 0.5:   # GPIOA PID bit0 (draw) / GPIOB bit2 (button)
        w32(uc, 0x40010810, r.choice([0, 1, 0xFFFFFFFE, 0xFFFFFFFF]))
        w32(uc, 0x40010C10, r.choice([0, 4, 0xFFFFFFFB, 0xFFFFFFFF]))
    if name in ('uart_upload_block', 'uart_cmd_exit_upload', 'uart_cmd_enter_upload', 'upload_poll', 'main'):
        kind = r.choice([1, 1, 1, 2, 2, 0, r.getrandbits(8)])
        w8(uc, 0x20000060, kind)
        plant_frame(uc, r, 2 if kind == 2 or (kind != 1 and r.random() < 0.5) else 1)
        w8(uc, 0x200000A4, r.choice([0, 1, 0, r.getrandbits(8)]))
        w32(uc, 0x200000A8, r.choice([0, 31, 63, 0xFF, 0x11F, r.getrandbits(32)]))
        w32(uc, 0x200000A0, r.choice([0, 1, 255, r.getrandbits(32)]))
        w8(uc, 0x2000007E, r.getrandbits(8))
        if name == 'main':
            w8(uc, 0x2000007C, r.choice([0, 0, 1, 2]))
            w32(uc, 0x20000050, r.choice([0, 0, 0, 29990, r.getrandbits(32)]))
    if name in ('LPTIM_TIM6_IRQHandler',):
        w32(uc, 0x40001010, r.choice([1, 0xFFFF, 0, r.getrandbits(16)]))       # TIM6 STS
        w8(uc, 0x20000055, r.choice([1, 1, 0, 2, 0xFF]))
        w8(uc, 0x20000056, r.choice([10, 10, 9, 11, 0xFF]))
        w16(uc, 0x2000013C, near(r, 905))
        w16(uc, 0x20000142, near(r, 0xFFFA, 1))
        w16(uc, 0x20000058, near(r, 0xFFFA, 1))
        w16(uc, 0x2000004C, r.choice([50, 51, 500, 501, 0, r.getrandbits(16)]))
        w8(uc, 0x2000007F, r.getrandbits(8))
        w8(uc, 0x20000080, r.getrandbits(8))
    if name in ('wdt_check_loop_stall',):
        w16(uc, 0x2000004C, r.choice([50, 51, 500, 501, 0, r.getrandbits(16)]))
    if name in ('wdt_check_tick_stall',):
        w32(uc, 0x20000050, r.choice([29999, 30000, 30001, 0, r.getrandbits(32)]))
    if name in ('button_debounce_tick',):
        for a in (0x20000020, 0x20000022):
            w16(uc, a, r.choice([0, 1, 2, 3, r.getrandbits(16)]))
        w16(uc, 0x20000024, r.choice([0, 4, 5, 6, r.getrandbits(16)]))
        w16(uc, 0x20000026, near(r, 1000))
    if name in ('draw_glitch_window_tick', 'draw_event_window_tick'):
        w16(uc, 0x2000016A, near(r, 120))
        w16(uc, 0x2000016C, near(r, 30))
        w16(uc, 0x20000168, near(r, 2000))
        w16(uc, 0x2000016E, near(r, 50))
    if name in ('USART2_IRQHandler', 'uart_frame_gap_tick'):
        w16(uc, 0x20000068, r.choice([0, 1, 3, 4, 0x84, 0x85, 0x100, 0xFF, r.getrandbits(16)]))
        w8(uc, 0x20000070, r.choice([5, 6, 7, 0xFF, r.getrandbits(8)]))
        w8(uc, 0x2000007F, r.getrandbits(8) | (1 if r.random() < 0.7 else 0))
        w32(uc, 0x40004400, r.choice([0x20, 0xFFFF, 0, r.getrandbits(16)]))   # STS RXDNE
        w32(uc, 0x4000440C, r.choice([0x20, 0xFFFF, r.getrandbits(16)]))      # CTRL1 RXDNIEN
    if name == 'upload_timeout_tick':
        w8(uc, 0x2000007C, r.choice([1, 1, 0, 2]))
        w32(uc, 0x2000006C, r.choice([9999, 10000, 10001, 0, r.getrandbits(32)]))
    if name == 'sys_sleep' and r.random() < 0.6:
        w32(uc, 0x40010810, r.choice([1, 0xFFFFFFFF]))
    if name in ('sys_sleep', 'main'):
        w8(uc, 0x2000007F, r.choice([0, 0, 0, 0x20, 0x02, 0x08, 0x10, r.getrandbits(8)]))
        w8(uc, 0x20000080, r.choice([0, 0, 0x10, r.getrandbits(8)]))
    if name == 'EXTI0_1_IRQHandler':
        w8(uc, 0x20000082, r.getrandbits(8))


class CovEmu(equiv.Emu):
    def __init__(self, image):
        super().__init__(image)
        self.syms = SYMS[image]
        self.rev = {v & ~1: k for k, v in self.syms.items()}
        self.srng = random.Random(0)
        self.testing = None
        self.mask_pull = True
        for i, (nm, (na, kind)) in enumerate(STUBS.items()):
            if nm in self.syms:
                a = self.syms[nm] & ~1
                self.uc.hook_add(UC_HOOK_CODE, self._stub(i, nm, na, kind), begin=a, end=a)
        # world probes: mutate the world on entry but let the function run (upload-mode main loop)
        for nm in WORLD_PROBES:
            if nm in self.syms:
                a = self.syms[nm] & ~1
                self.uc.hook_add(UC_HOOK_CODE, lambda uc, addr, size, _, nm=nm:
                                 None if self.testing == nm else self._probe(uc), begin=a, end=a)

    def _world(self, uc):
        # main-loop world model: move idle counter, button, UI state, upload mode, g_ui_screen, frames
        rr = self.srng
        if rr.random() < 0.3:
            w16(uc, 0x20000142, rr.choice([0, 299, 500, 501, 1000]))
        if rr.random() < 0.3:
            w32(uc, 0x40010C10, rr.choice([0, 4]))
        if rr.random() < 0.2:
            w8(uc, 0x20000124, rr.choice([0, 2, 3]))
        if rr.random() < 0.2:
            w8(uc, 0x20000008, rr.choice([0, 0, 1]))
        if rr.random() < 0.1:
            w8(uc, 0x2000007C, rr.choice([0, 1]))
        if rr.random() < 0.2:
            w8(uc, 0x2000005E, rr.choice([0, 1]))
        if rr.random() < 0.2:
            w8(uc, 0x2000007E, rr.getrandbits(8))
            w8(uc, 0x20000060, rr.choice([0, 1, 2]))
            plant_frame(uc, rr, rr.choice([1, 2]))
        if rr.random() < 0.05:
            w16(uc, 0x20000010, 1)
        if rr.random() < 0.5:                         # slow tick fed the tick-stall watchdog
            w32(uc, 0x20000050, rr.choice([0] * 19 + [29999]))

    def _probe(self, uc):
        self._world(uc)
        self.world_calls += 1
        if self.world_calls >= self.world_limit:      # see 'world' stub: end main here
            uc.reg_write(UC_ARM_REG_R0, 0)
            uc.reg_write(UC_ARM_REG_PC, RET_MAGIC | 1)

    def _stub(self, i, nm, na, kind):
        def cb(uc, addr, size, _):
            if self.testing == nm or (self.testing in ('draw_exti_init',) and kind in ('gpio', 'nvic')):
                return
            if nm in NOSTUB_WHEN_TESTED and self.testing == nm:
                return
            regs = [uc.reg_read(x) for x in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)]
            self.wlog.append((0xFFFF0000 + i, 0, 0))
            if kind == 'gpio':
                p = regs[1]
                pin, mode, pull, speed, cur, alt = struct.unpack('<6I', uc.mem_read(p, 24))
                if pin == 1 and mode == 0x10110000:
                    pull = 0                       # draw_exti_init: stale stack
                cur = 0                            # stale in sleep_park_pins (and SPI deinits)
                if mode not in (2, 0x12):
                    alt = 0
                for v in (regs[0], pin, mode, pull, speed, alt):
                    self.wlog.append((0xFFFF0000 + i, 4, v))
            elif kind == 'nvic':
                ch, prio, cmd = uc.mem_read(regs[0], 3)
                if ch == 6 and cmd == 1:
                    prio = 0                       # draw_exti_init: stale stack
                self.wlog.append((0xFFFF0000 + i, 4, ch | prio << 8 | cmd << 16))
            elif kind == 'samples':           # (uint32_t *stack_array, n): log the 4 samples
                for v in struct.unpack('<4I', uc.mem_read(regs[0], 16)) + (regs[1],):
                    self.wlog.append((0xFFFF0000 + i, 4, v))
            else:
                for k in range(na):
                    self.wlog.append((0xFFFF0000 + i, 4, regs[k]))
            ret = self.srng.getrandbits(32)
            if kind == 'ok':
                ret = 1 if self.srng.random() < 0.99 else 0
            elif kind == 'sysclk':
                ret = 0x4000 if self.srng.random() < 0.8 else 0
            elif kind == 'float':
                f = self.srng.choice([0.5, 0.6, 0.6000001, 0.65, 0.7, 1.2, 2.999, 3.0, 3.5, float('nan'), -1.0])
                ret = struct.unpack('<I', struct.pack('<f', f))[0]
            elif kind == 'pll':                # PLL locks (95 %): RCC_CTRL.PLLRDF
                if self.srng.random() < 0.95:
                    w32(uc, 0x40021000, r32(uc, 0x40021000) | (1 << 25))
            elif kind == 'stop':
                # WFI would halt the emulator: model the wake-up ISR (EXTI0 or EXTI2) instead
                w8(uc, 0x20000000, self.srng.choice([1, 2]))
            elif kind == 'world':
                self._world(uc)
                self.world_calls += 1
                if self.world_calls >= self.world_limit:
                    # end the (endless) main loop here as if returning to the harness, so that
                    # the final SRAM state is compared too
                    uc.reg_write(UC_ARM_REG_R0, 0)
                    uc.reg_write(UC_ARM_REG_PC, RET_MAGIC | 1)
                    return
            uc.reg_write(UC_ARM_REG_R0, ret)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)
        return cb

    def run(self, seed, entry, args, limit, bias):
        uc, r = self.uc, R(seed)
        self.testing = self.rev.get(entry & ~1)
        self.srng = random.Random(seed * 7 + 3)
        self.world_calls = 0
        self.world_limit = self.srng.choice([5, 20, 60, 200, 1 << 30])
        uc.mem_write(0x08000000, self.image)
        uc.mem_write(0x1FFF0000, fill(r, 0x1000, False))
        uc.mem_write(0x20000000, fill(r, 0x2000, bias))
        blob = fill(r, 0x400 * len(self.BLOCKS), bias)
        for i, base in enumerate(self.BLOCKS):
            uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
        plant(uc, R(seed ^ 0x1234), self.testing)
        self.wlog, self.rlog = [], []
        for i, reg in enumerate((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)):
            uc.reg_write(reg, args[i] if i < len(args) else r.small())
        for reg in (UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7, UC_ARM_REG_R12):
            uc.reg_write(reg, 0xDEAD0000)
        uc.reg_write(UC_ARM_REG_SP, SP0)
        uc.reg_write(UC_ARM_REG_LR, RET_MAGIC | 1)
        end = 'return'
        try:
            uc.emu_start(entry | 1, RET_MAGIC, count=limit)
            if uc.reg_read(UC_ARM_REG_PC) & ~1 != RET_MAGIC:
                end = 'limit'
        except UcError as e:
            end = 'fault:%s@%08x' % (e, uc.reg_read(UC_ARM_REG_PC))
        res = type('Result', (), {})()
        res.end, res.wlog, res.rlog = end, self.wlog, self.rlog
        res.r0 = uc.reg_read(UC_ARM_REG_R0)
        res.ram = bytes(uc.mem_read(RAM_CMP[0], RAM_CMP[1] - RAM_CMP[0]))
        return res


_orig_load = equiv.load_image


def load_image(d):
    img = _orig_load(d)
    SYMS[img] = equiv.symbols(d + '/app.elf')
    return img


equiv.load_image = load_image
equiv.Emu = CovEmu
os.environ['SYSTEM_COV'] = '1'          # args_system.py: no KNOWN entries under this harness

if __name__ == '__main__':
    argv = sys.argv[1:]
    cfile = 'src/system.c'
    if argv and argv[0].endswith('.c'):
        cfile = argv.pop(0)
    if not any(not a.startswith('-') and not a.isdigit() for a in argv):
        argv = FUNCS + argv
    sys.argv[1:] = [cfile] + argv
    equiv.main()

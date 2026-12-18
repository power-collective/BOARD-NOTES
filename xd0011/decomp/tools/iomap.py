#!/usr/bin/env python3
"""
iomap.py -- IO census by emulation (Nations N32G031 StdPeriph build).

Every application function of the baseline build of variant V is called from many random machine
states (as in equiv.py). Every GPIO configuration (GPIO_InitPeripheral structs, GPIO_ConfigPinRemap
alternate functions, direct PMODE/AFL/AFH/PUPD writes), every pin write (GPIO_SetBits/ResetBits/
WriteBit, PBSC/PBC/POD stores) and every input read (GPIO_ReadInputDataBit, PID loads), every ADC
regular channel and every timer output-compare channel init is attributed to the application
function that caused it (the caller, if it is application code, else the function under test).

    V=a python3 tools/iomap.py [-n 200] [--funcs a,b]     (builds build/<V>/baseline itself)
"""
import sys, os, struct, argparse, collections, bisect, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_WRITE, UC_HOOK_MEM_READ, UcError
from unicorn.arm_const import *

PORTS = {0x40010800: 'A', 0x40010C00: 'B', 0x40011000: 'C', 0x40011C00: 'F'}
MODES = {0: 'in', 1: 'out-pp', 0x11: 'out-od', 2: 'af-pp', 0x12: 'af-od', 3: 'analog',
         0x10110000: 'exti-rise', 0x10210000: 'exti-fall', 0x10310000: 'exti-both',
         0x10132000: 'evt-rise', 0x10120000: 'evt-fall', 0x10320000: 'evt-both'}
PULL = {0: 'nopull', 1: 'pullup', 2: 'pulldown'}
TIMS = {0x40012C00: 'TIM1', 0x40013400: 'TIM8', 0x40000400: 'TIM3', 0x40001000: 'TIM6'}
LIB = re.compile(r'^(GPIO_|ADC_|DMA_|TIM_|RCC_|SPI_|USART_|EXTI_|NVIC_|PWR_|FLASH_|IWDG_|WWDG_|AFIO_|'
                 r'SysTick_|SystemInit|SetSysClock|SystemCoreClockUpdate|__|_|fn_080000|Reset_Handler|'
                 r'LPTIM_|COMP_|OPAMP_|RTC_|DBG_|I2C_|CRC_|HDIV_|SQRT_)')


def pins(mask):
    return [i for i in range(16) if mask >> i & 1]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-n', type=int, default=200)
    ap.add_argument('--funcs')
    ap.add_argument('--limit', type=int, default=200000)
    a = ap.parse_args()
    os.chdir(equiv.ROOT)
    base = 'build/%s/baseline' % equiv.VNAME
    equiv.sh('make --no-print-directory V=%s BASELINE=1 BUILD=%s %s/app.bin' % (equiv.VNAME, base, base))
    syms = equiv.symbols(base + '/app.elf')
    img = equiv.load_image(base)
    fnames = sorted((v & ~1, k) for k, v in syms.items()
                    if equiv.APP <= v < syms['__fw_rodata'] and not k.startswith(('L_', '$')))
    starts = [x for x, _ in fnames]
    libset = set(n for _, n in fnames if LIB.match(n))

    def owner(pc):
        i = bisect.bisect_right(starts, pc) - 1
        return fnames[i][1] if i >= 0 else '?'

    targets = [n for _, n in fnames if n not in libset] if not a.funcs else a.funcs.split(',')
    E = equiv.Emu(img)
    uc = E.uc
    ev = collections.defaultdict(set)       # (port, pin) -> {(func, what)}
    other = collections.defaultdict(set)
    cur = {'f': None}

    def caller(uc_):
        lr = owner(uc_.reg_read(UC_ARM_REG_LR) & ~1)
        return lr if lr not in libset else cur['f']

    def add(port, mask, who, what):
        for p in pins(mask):
            ev[(port, p)].add((who, what))

    def h_gpio_init(uc_, addr, size, _):
        port = uc_.reg_read(UC_ARM_REG_R0); st = uc_.reg_read(UC_ARM_REG_R1)
        try:
            f = struct.unpack('<6I', uc_.mem_read(st, 24))
        except UcError:
            return
        pin, mode, pull, speed, cur_, alt = f
        if port in PORTS and pin and pin < 0x10000:
            m = MODES.get(mode, 'mode%x' % mode)
            s = '%s %s' % (m, PULL.get(pull, 'pull=UNINIT'))
            if mode in (2, 0x12):
                s += (' AF%d' % alt) if alt < 16 else ' AF=UNINIT'
            add(PORTS[port], pin, caller(uc_), 'init ' + s)

    def h_pin_op(what):
        def h(uc_, addr, size, _):
            port = uc_.reg_read(UC_ARM_REG_R0); pin = uc_.reg_read(UC_ARM_REG_R1) & 0xFFFF
            if port in PORTS:
                w = what
                if what == 'WriteBit':
                    w = 'WriteBit ' + ('hi' if uc_.reg_read(UC_ARM_REG_R2) & 0xFF else 'lo')
                add(PORTS[port], pin, caller(uc_), w)
        return h

    def h_remap(uc_, addr, size, _):
        ps = uc_.reg_read(UC_ARM_REG_R0) & 0xFF; pn = uc_.reg_read(UC_ARM_REG_R1) & 0xFF
        af = uc_.reg_read(UC_ARM_REG_R2)
        port = {0: 'A', 1: 'B', 2: 'C', 5: 'F'}.get(ps, '?%d' % ps)
        if pn < 16:
            ev[(port, pn)].add((caller(uc_), ('PinRemap AF%d' % af) if af < 16 else 'PinRemap 0x%x' % af))

    def h_adc_ch(uc_, addr, size, _):
        ch = uc_.reg_read(UC_ARM_REG_R1) & 0xFF; rank = uc_.reg_read(UC_ARM_REG_R2) & 0xFF
        st = uc_.reg_read(UC_ARM_REG_R3) & 0xFF
        other['ADC regular channel'].add((caller(uc_), 'ch %d rank %d sample %d' % (ch, rank, st)))

    def h_tim_oc(n):
        def h(uc_, addr, size, _):
            t = uc_.reg_read(UC_ARM_REG_R0); st = uc_.reg_read(UC_ARM_REG_R1)
            try:
                f = struct.unpack('<8H', uc_.mem_read(st, 16))
            except UcError:
                f = ()
            other['TIM output compare'].add((caller(uc_), '%s CH%d %s' % (TIMS.get(t, '%08x' % t), n,
                                             ' '.join('%x' % x for x in f))))
        return h

    hooks = [('GPIO_InitPeripheral', h_gpio_init), ('GPIO_SetBits', h_pin_op('SetBits hi')),
             ('GPIO_ResetBits', h_pin_op('ResetBits lo')), ('GPIO_WriteBit', h_pin_op('WriteBit')),
             ('GPIO_TogglePin', h_pin_op('Toggle')), ('GPIO_ReadInputDataBit', h_pin_op('ReadInputBit')),
             ('GPIO_ReadOutputDataBit', h_pin_op('ReadOutputBit')), ('GPIO_ConfigPinRemap', h_remap),
             ('ADC_ConfigRegularChannel', h_adc_ch), ('ADC_ConfigInjectedChannel', h_adc_ch)]
    for n in range(1, 5):
        hooks.append(('TIM_InitOc%d' % n, h_tim_oc(n)))
    for name, fn in hooks:
        if name in syms:
            x = syms[name] & ~1
            uc.hook_add(UC_HOOK_CODE, fn, begin=x, end=x)
        else:
            sys.stderr.write('note: no symbol %s\n' % name)

    def h_mw(uc_, acc, addr, size, value, _):
        base = addr & ~0x3FF; reg = addr & 0x3FF
        if base not in PORTS:
            return
        who = owner(uc_.reg_read(UC_ARM_REG_PC) & ~1)
        if who in libset:
            return
        P = PORTS[base]
        v = value & ((1 << 8 * size) - 1)
        if reg == 0x18:
            add(P, v & 0xFFFF, who, 'PBSC set'); add(P, v >> 16, who, 'PBSC clr')
        elif reg == 0x28:
            add(P, v & 0xFFFF, who, 'PBC clr')
        elif reg == 0x14:
            other['POD write'].add((who, 'GPIO%s POD = %04x' % (P, v)))
        elif reg in (0x00, 0x04, 0x08, 0x0C, 0x20, 0x24, 0x2C):
            other['direct GPIO config'].add((who, 'GPIO%s +%02x <- %08x' % (P, reg, v)))

    def h_mr(uc_, acc, addr, size, value, _):
        base = addr & ~0x3FF; reg = addr & 0x3FF
        if base in PORTS and reg == 0x10:
            who = owner(uc_.reg_read(UC_ARM_REG_PC) & ~1)
            if who not in libset:
                other['PID read'].add((who, 'GPIO%s PID' % PORTS[base]))
    uc.hook_add(UC_HOOK_MEM_WRITE, h_mw, begin=0x40010800, end=0x40011FFF)
    uc.hook_add(UC_HOOK_MEM_READ, h_mr, begin=0x40010800, end=0x40011FFF)
    for f in targets:
        if f not in syms:
            continue
        cur['f'] = f
        for t in range(a.n):
            E.run(t * 7 + 1, syms[f] & ~1, [], a.limit, t % 4 != 3)
        sys.stderr.write('.')
    sys.stderr.write('\n')
    for (P, p) in sorted(ev):
        print('P%s%d' % (P, p))
        for who, what in sorted(ev[(P, p)], key=lambda x: (x[1], x[0])):
            print('    %-40s %s' % (what, who))
    for k, s in other.items():
        print(k)
        for who, what in sorted(s, key=lambda x: (x[1], x[0])):
            print('    %-50s %s' % (what, who))


if __name__ == '__main__':
    main()

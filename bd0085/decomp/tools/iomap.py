#!/usr/bin/env python3
"""
iomap.py -- IO census by emulation. Every function of the baseline build is called from many
random machine states (as in equiv.py); every GPIO configuration (HAL_GPIO_Init structs and direct
MODER/AFR/PUPDR writes), every pin write (BSRR/BRR/ODR, HAL_GPIO_WritePin) and every input read
(IDR, HAL_GPIO_ReadPin), ADC channel config and TIM PWM channel config is attributed to the
function that executed it.

    python3 tools/iomap.py [-n 200] [--funcs a,b]   (needs build/baseline: make verify)
"""
import sys, os, struct, argparse, collections, bisect
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_WRITE, UC_HOOK_MEM_READ, UcError
from unicorn.arm_const import *

PORTS = {0x50000000: 'A', 0x50000400: 'B', 0x50000800: 'C', 0x50001400: 'F'}
MODES = {0: 'in', 1: 'out-pp', 0x11: 'out-od', 2: 'af-pp', 0x12: 'af-od', 3: 'analog',
         0x10110000: 'exti-rise', 0x10210000: 'exti-fall', 0x10310000: 'exti-both',
         0x10120000: 'evt-rise', 0x10220000: 'evt-fall', 0x10320000: 'evt-both'}
PULL = {0: 'nopull', 1: 'pullup', 2: 'pulldown'}

def pins(mask):
    return [i for i in range(16) if mask >> i & 1]

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-n', type=int, default=200)
    ap.add_argument('--funcs')
    ap.add_argument('--limit', type=int, default=200000)
    a = ap.parse_args()
    os.chdir(equiv.ROOT)
    syms = equiv.symbols('build/baseline/app.elf')
    img = equiv.load_image('build/baseline')
    fnames = sorted((v & ~1, k) for k, v in syms.items() if equiv.APP <= v < syms['__fw_rodata'] and not k.startswith(('L_', '$')))
    starts = [x for x, _ in fnames]
    def owner(pc):
        i = bisect.bisect_right(starts, pc) - 1
        return fnames[i][1] if i >= 0 else '?'
    skip_prefix = ('HAL_', 'ADC_', 'DMA_', 'FLASH_', 'TIM_', '__', 'RCC_', 'NVIC_', 'LPTIM_')
    targets = [n for _, n in fnames if not n.startswith(skip_prefix)] if not a.funcs else a.funcs.split(',')
    E = equiv.Emu(img)
    uc = E.uc
    ev = collections.defaultdict(set)       # (port, pin) -> {(func, what)}
    other = collections.defaultdict(set)    # free-form findings
    ctx = {'top': None}
    def add(port, mask, who, what):
        for p in pins(mask):
            ev[(port, p)].add((who, what))
    def h_gpio_init(uc_, addr, size, _):
        port = uc_.reg_read(UC_ARM_REG_R0); st = uc_.reg_read(UC_ARM_REG_R1)
        try:
            pin, mode, pull, speed, alt = struct.unpack('<5I', uc_.mem_read(st, 20))
        except UcError:
            return
        who = owner(uc_.reg_read(UC_ARM_REG_LR) & ~1)
        if port in PORTS and pin and pin < 0x10000:
            m = MODES.get(mode, 'mode%x' % mode)
            s = '%s %s' % (m, PULL.get(pull, 'pull?%x' % pull))
            if mode in (2, 0x12): s += ' AF%d' % alt
            if mode in (1, 0x11, 2, 0x12): s += ' spd%d' % speed if speed < 4 else ' spd?'
            add(PORTS[port], pin, who, 'init ' + s)
    def h_write_pin(uc_, addr, size, _):
        port = uc_.reg_read(UC_ARM_REG_R0); pin = uc_.reg_read(UC_ARM_REG_R1); st = uc_.reg_read(UC_ARM_REG_R2)
        if port in PORTS:
            add(PORTS[port], pin & 0xFFFF, owner(uc_.reg_read(UC_ARM_REG_LR) & ~1), 'WritePin ' + ('hi' if st & 0xFF else 'lo'))
    def h_read_pin(uc_, addr, size, _):
        port = uc_.reg_read(UC_ARM_REG_R0); pin = uc_.reg_read(UC_ARM_REG_R1)
        if port in PORTS:
            add(PORTS[port], pin & 0xFFFF, owner(uc_.reg_read(UC_ARM_REG_LR) & ~1), 'ReadPin')
    def h_adc_ch(uc_, addr, size, _):
        st = uc_.reg_read(UC_ARM_REG_R1)
        try:
            ch, rank = struct.unpack('<2I', uc_.mem_read(st, 8))
        except UcError:
            return
        other['ADC channel'].add((owner(uc_.reg_read(UC_ARM_REG_LR) & ~1), 'ch %d (raw 0x%08x) rank 0x%x' % (ch & 0x1F, ch, rank)))
    def h_tim_ch(uc_, addr, size, _):
        h = uc_.reg_read(UC_ARM_REG_R0); ch = uc_.reg_read(UC_ARM_REG_R2)
        try:
            inst = struct.unpack('<I', uc_.mem_read(h, 4))[0]
        except UcError:
            return
        other['TIM PWM channel'].add((owner(uc_.reg_read(UC_ARM_REG_LR) & ~1), 'TIM@%08x CH%d' % (inst, ch // 4 + 1)))
    for name, fn in (('HAL_GPIO_Init', h_gpio_init), ('HAL_GPIO_WritePin', h_write_pin),
                     ('HAL_GPIO_ReadPin', h_read_pin), ('HAL_ADC_ConfigChannel', h_adc_ch),
                     ('HAL_TIM_PWM_ConfigChannel', h_tim_ch)):
        if name in syms:
            x = syms[name] & ~1
            uc.hook_add(UC_HOOK_CODE, fn, begin=x, end=x)
    hal_gpio = set(range(syms['HAL_GPIO_Init'] & ~1, (syms['HAL_GPIO_Init'] & ~1) + 0x1c6))
    def h_mw(uc_, acc, addr, size, value, _):
        base = addr & ~0x3FF; reg = addr & 0x3FF
        if base not in PORTS: return
        pc = uc_.reg_read(UC_ARM_REG_PC) & ~1
        who = owner(pc)
        if who in ('HAL_GPIO_Init', 'HAL_GPIO_WritePin', 'HAL_GPIO_TogglePin'): return
        P = PORTS[base]
        v = value & ((1 << 8 * size) - 1)
        if reg == 0x18:
            add(P, v & 0xFFFF, who, 'BSRR set'); add(P, v >> 16, who, 'BSRR clr')
        elif reg == 0x28: add(P, v, who, 'BRR clr')
        elif reg == 0x14: other['ODR write'].add((who, 'GPIO%s ODR = %04x' % (P, v)))
        elif reg in (0x00, 0x04, 0x08, 0x0C, 0x20, 0x24):
            other['direct GPIO config'].add((who, 'GPIO%s +%02x <- %08x' % (P, reg, v)))
    def h_mr(uc_, acc, addr, size, value, _):
        base = addr & ~0x3FF; reg = addr & 0x3FF
        if base in PORTS and reg == 0x10:
            who = owner(uc_.reg_read(UC_ARM_REG_PC) & ~1)
            if who != 'HAL_GPIO_ReadPin':
                other['IDR read'].add((who, 'GPIO%s IDR' % PORTS[base]))
    uc.hook_add(UC_HOOK_MEM_WRITE, h_mw, begin=0x50000000, end=0x50001FFF)
    uc.hook_add(UC_HOOK_MEM_READ, h_mr, begin=0x50000000, end=0x50001FFF)
    for f in targets:
        if f not in syms: continue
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
            print('    %-40s %s' % (what, who))

if __name__ == '__main__':
    main()

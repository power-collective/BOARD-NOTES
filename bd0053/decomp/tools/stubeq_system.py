#!/usr/bin/env python3
"""
stubeq_system.py -- equiv.py with HAL stubs, for the system.c functions whose stock code never
gets past a HAL polling loop on random hardware (clock config, IWDG init, ...).

    $PY tools/stubeq_system.py [fn ...] [-n 2000] [-v]

Reuses tools/equiv.py (build, emulator, comparison) and adds code hooks on the entry of the
functions in STUBS (looked up per build by symbol). A stubbed call returns at once with a
seeded random status (mostly HAL_OK) and is logged into the write list as a pseudo-entry
(0xFFFF0000 + index, args r0/r1) so call order and arguments are compared too.
HAL_PWR_EnterSTOPMode models a wake: with probability 1/3 it clears ram_0e4 bit4 (an EXTI
wake, as the EXTI IRQ handlers do), otherwise it returns with the bit still set (LPTIM wake).
So the whole enter_sleep sequence (enter_sleep: STOP loop + re-init) is exercised.
"""
import os, sys, struct, random
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_LR, UC_ARM_REG_PC

# name -> argument description: 'v' = plain value, 'b' = byte value, ('s', n) = pointer to an
# n-byte struct (logged by content, since stack addresses differ between the builds)
STUBS = {
    'HAL_RCC_OscConfig': [('s', 0x2c)], 'HAL_RCC_ClockConfig': [('s', 0x10), 'v'],
    'HAL_RCCEx_PeriphCLKConfig': [('s', 0x18)], 'HAL_IWDG_Init': ['v'], 'HAL_IWDG_Refresh': ['v'],
    'HAL_ADC_DeInit': ['v'], 'HAL_DMA_DeInit': ['v'], 'HAL_LPTIM_Init': ['v'],
    'HAL_TIM_Base_Init': ['v'], 'HAL_TIM_Base_Start_IT': ['v'], 'HAL_TIM_Base_DeInit': ['v'],
    'HAL_TIM_PWM_Stop': ['v', 'v'], 'HAL_TIM_PWM_DeInit': ['v'],
    'HAL_PWR_EnterSTOPMode': ['v', 'b'], 'app_main': [], 'adc_init': [], 'heater_tim1_init': [],
    'delay_loop': ['v'], 'HAL_ResumeTick': [], 'HAL_SuspendTick': [],
}
SYMS = {}          # image bytes -> symbol table (set in patched build())


class StubEmu(equiv.Emu):
    def __init__(self, image):
        super().__init__(image)
        self.srng = random.Random(0)
        syms = SYMS[image]
        for i, (name, desc) in enumerate(STUBS.items()):
            if name in syms:
                a = syms[name] & ~1
                self.uc.hook_add(UC_HOOK_CODE, self._stub(i, name, desc), begin=a, end=a)

    def _stub(self, i, name, desc):
        def cb(uc, addr, size, _):
            self.wlog.append((0xFFFF0000 + i, 0, 0))
            for k, d in enumerate(desc):
                v = uc.reg_read((UC_ARM_REG_R0, UC_ARM_REG_R1)[k])
                if d == 'b':
                    self.wlog.append((0xFFFF0000 + i, 1, v & 0xFF))
                elif d == 'v':
                    self.wlog.append((0xFFFF0000 + i, 4, v))
                else:
                    blob = bytes(uc.mem_read(v, d[1]))
                    for o in range(0, d[1], 4):
                        self.wlog.append((0xFFFF0000 + i, 4, struct.unpack('<I', blob[o:o + 4])[0]))
            if name == 'HAL_PWR_EnterSTOPMode':
                if self.srng.random() < 1 / 3:
                    v = struct.unpack('<I', uc.mem_read(0x200000E4, 4))[0] & ~0x10
                    uc.mem_write(0x200000E4, struct.pack('<I', v))
                ret = 0
            else:
                ret = 0 if self.srng.random() < 0.97 else self.srng.choice([1, 2, 3])
            uc.reg_write(UC_ARM_REG_R0, ret)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)
        return cb

    def run(self, seed, entry, args, limit, bias):
        self.srng = random.Random(seed * 7 + 3)
        return super().run(seed, entry, args, limit, bias)


_orig_load = equiv.load_image
_dirs = {}


def load_image(d):
    img = _orig_load(d)
    SYMS[img] = equiv.symbols(d + '/app.elf')
    return img


equiv.load_image = load_image
equiv.Emu = StubEmu

if __name__ == '__main__':
    sys.argv[1:1] = ['src/system.c']
    equiv.main()

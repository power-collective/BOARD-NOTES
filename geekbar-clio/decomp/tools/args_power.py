"""Argument generators for src/power.c (see tools/equiv_args.py for the helper API).

Pointers handed to the flash helpers stay inside the NVM store (0x0800D000..0x0800FFFF): a flash
"program" or "erase" write anywhere else would land in code that sits at different addresses in the
two builds (HAL_FLASHEx_Erase writes 0xFF to the page address, HAL_FLASH_Program writes the page)."""

HADC = 0x20000B20
NVM = 0x0800D000
WR_IMAGE = 0x200010B0
HDR_IMAGE = 0x200004EC
RD_IMAGE = 0x200010D0


def _slot(r):
    return NVM + 0x80 * r.choice([0, 1, 2, 3, 67, 68, 69, 92, 93, r.randrange(0, 94)])


def _mv(r):
    return r.choice([r.randrange(2500, 4500), r.randrange(0, 0x10000), 0, 1, 3520, 3570, 3571,
                     3600, 4000, 4100, 4269, 4270, 4271, 4320, 0xFFFF, 0x10000, 0x7FFFFFFF,
                     0x80000000, 0xFFFFFFFF, r.getrandbits(32)])


def _rec_ptr(r):
    return r.choice([WR_IMAGE, RD_IMAGE, HDR_IMAGE, NVM, NVM + 0x80, NVM + 68 * 0x80,
                     NVM + 93 * 0x80, r.ram_ptr(32), r.ram_ptr(32)])


ARGS = {
    'adc_calibrate': lambda r: [HADC],
    'HAL_ADC_ConvCpltCallback': lambda r: [HADC],
    'fn_0800067c': lambda r: [r.ram_ptr(64), r.choice([0, 1, 2, 3, 4, 5, 5, 5, 8, 16])],
    'batt_pct_from_mv': lambda r: [_mv(r)],
    'fn_080006ba': lambda r: [_slot(r)],
    'fn_0800070c': lambda r: [],
    'fn_0800073c': lambda r: [r.choice([NVM, NVM, 0x0800C000, 0x08000000])],
    'fn_0800075e': lambda r: [_rec_ptr(r), _rec_ptr(r)],
    'nvm_program_page': lambda r: [r.choice([WR_IMAGE, HDR_IMAGE, r.ram_ptr(128)]), _slot(r)],
    'nvm_load': lambda r: [_rec_ptr(r)],
}

KNOWN = {
    'adc_calibrate': 'in the ~10 % of trials without HAL handle fix-ups hadc.Instance is random and can '
                     'point into flash (seen: 0x080002B4); HAL_ADCEx_Calibration_Start then read-modify-'
                     'writes "ADC_CR" at a code address whose bytes differ between the two images; '
                     'tools/power_cov.py (valid Instance, calibration completes) passes',
    'batt_gauge_update': 'g_nvm_slot (0x200004E8) is random; when it points into code, nvm_load copies '
                         'eight code words that differ between the two images into 0x200010D0.. and the '
                         'following nvm_write programs them into the NVM slot (flash writes are compared); '
                         'tools/power_cov.py plants a real slot address and passes',
}

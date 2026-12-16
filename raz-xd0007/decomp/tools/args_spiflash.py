# args_spiflash.py -- argument generators for src/spiflash.c (see tools/equiv.py header)
# Arguments are passed already narrowed (AAPCS: the caller extends u8/u16 arguments).


def _addr(r):
    return r.choice([0, 0xF8000, 0xFFF00, 0x80, 0xFF, 0x100, 0x1234, r.getrandbits(24), r.getrandbits(24) & ~0xFF,
                     r.getrandbits(32)])


def _len(r):
    return r.choice([0, 1, 5, 0x80, 0xFF, 0x100, 0x101, 0x1FF, 0x200, 0x2FF, r.randrange(0, 0x300)])



def _a24(r):
    # also hit every page-split edge: n = room-in-first-page + k*256 + {-1,0,1,2}
    a = _addr(r)
    if r.random() < 0.5:
        a = (a & ~0xFF) | r.choice([0, 1, 0x80, 0xFF, r.getrandbits(8)])
        room = 0x100 - (a & 0xFF)
        n = max(0, room + 0x100 * r.randrange(0, 3) + r.choice([-1, 0, 1, 2, r.randrange(-8, 8)]))
    else:
        n = _len(r)
    return [r.ram_ptr(0x400), a, n & 0xFFFF]


ARGS = {
    'spi2_xfer': lambda r: [r.byte()],
    'flash_sector_erase': lambda r: [_addr(r)],
    # reads are capped at 0x140 bytes so a full read stays well inside equiv.py's 50000-instruction budget
    'flash_read': lambda r: [r.ram_ptr(0x300), _addr(r), min(_len(r), 0x140)],
    'flash_page_program': lambda r: [r.ram_ptr(0x300), _addr(r), _len(r)],
    'flash_write': lambda r: _a24(r),
}

_PIN = 'stock reads uninitialised stack here; the C port pins the value a real boot gives (measured by tools/boottrace.py, which is identical stock vs C over 40000 ticks incl. sleep/wake). Random-state stack therefore differs by design. %s'
KNOWN = {'flash_spi_power_down': _PIN % 'GPIO_Pull = 0x080010B5, GPIO_Current = 1 (sleep pin parking).'}

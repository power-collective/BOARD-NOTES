"""Per-function argument generators for tools/equiv.py (module-specific ones are in
tools/args_*.py).  r is a random.Random with helpers: r.small() (interesting ints), r.byte(),
r.ram_ptr(n) (pointer into scratch SRAM 0x20000C00+).

KNOWN lists functions whose rare equiv.py differences are artefacts of the random test itself;
each has a directed harness that passes (tools/ui_cov.py, tools/stubeq_system.py)."""
ARGS = {}
KNOWN = {
    'icon_retract_tick': 'random RAM puts g_sweep_step (0x20000158, really 0..8) past the end of '
                         'its table, so stock reads the scatter table (code addresses that move '
                         'when functions are replaced); tools/ui_cov.py with real ranges passes',
    'enter_sleep': 'without handle fix-ups hdma.Instance can point into flash, and HAL_DMA_DeInit '
                   'then read-modify-writes flash bytes that differ between images; '
                   'tools/stubeq_system.py passes',
}

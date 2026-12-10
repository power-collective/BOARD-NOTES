"""Argument generators for src/ui.c (tools/equiv.py). All seven handlers take no arguments and
return nothing, so ARGS is empty; the directed harness tools/ui_cov.py plants realistic SRAM
(tick flag set, g_scr_ticks near the thresholds, states 0..8, percentages 0..100)."""
ARGS = {}
KNOWN = {
    'ui_home': 'the sleep path calls enter_stop -> HAL_DMA_DeInit on the handle at 0x200012C0, whose '
               '.Instance pointer equiv.py does not fix up; when random RAM points it into flash, '
               'DeInit read-modify-writes a code word whose value differs between the two images '
               '(code moved). Same address, same sequence, image-dependent value; tools/ui_cov.py '
               'plants a valid DMA channel there and passes',
}

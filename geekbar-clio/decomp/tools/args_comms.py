"""Argument generators for the comms module (tools/equiv.py picks up every tools/args_*.py).

The deep paths of USART2_IRQHandler, pod_link_task and pod_power_task need planted state (a
valid frame in the receive buffer, a sane link state, counters near their thresholds); random
RAM reaches them only by accident.  tools/comms_cov.py does that and steps the ISR byte by byte.
"""


def _copy_args(r):
    n = r.choice([0, 1, 2, 13, 13, 13, 16, 100, 255, 256, 0x1000D, r.getrandbits(8)])
    return [r.ram_ptr(0x200), r.ram_ptr(0x200), n]


def _sum_args(r):
    # len > 255 never terminates (8-bit index, signed compare) in either build; keep it finite
    return [r.ram_ptr(0x100), r.choice([0, 1, 2, 3, 4, 4, 4, 5, 7, 8, 13, 16, 100, 255, -1, -5])
            & 0xFFFFFFFF]


def _handle(r):
    return [r.choice([0x200009E0, 0x200009E0, 0x200009E0, 0, r.ram_ptr(0x50)])]


ARGS = {
    'fn_080022d0': _copy_args,
    'fn_080079e0': _sum_args,
    'HAL_UART_ErrorCallback': _handle,
    'HAL_UART_RxCpltCallback': _handle,
    'HAL_UART_TxCpltCallback': _handle,
}

KNOWN = {}

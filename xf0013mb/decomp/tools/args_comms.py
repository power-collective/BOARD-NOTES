"""Argument generators for src/comms.c (see tools/equiv_args.py for the helper API)."""
HUART1 = 0x20000358          # FW_huart1; its .Instance is pre-set to USART1 in 90 % of trials

ARGS = {
    # flag-style argument: exercise both branches, plus odd non-zero values
    'pb5_drive':      lambda r: [r.choice([0, 1, 0, 1, r.small()])],
    'uart_gpio_init': lambda r: [r.choice([0, 1, 0, 1, r.small()])],
    # HAL callbacks get the handle; MspInit compares handle->Instance with USART1.
    # A scratch-RAM pointer gives random Instance values (the "other UART" branch).
    'HAL_UART_MspInit':        lambda r: [r.choice([HUART1, HUART1, r.ram_ptr(4)])],
    'HAL_UART_TxCpltCallback': lambda r: [HUART1],
}

"""Calls from the readable code into the SDK-protected region (0x08000000..0x080017FF).

ARGC: how many of r0-r3 each hidden function takes. tools/equiv.py compares only those arguments
(the rest is scratch the callee ignores). Decided per call site by the module ports (merged from tools/args_*.py; they agree).
EMULATE: addr -> (name, fn(uc, args) -> True) for hidden helpers whose effect matters to the caller.
"""
ARGC = {
    0x080000F4: 2,
    0x08000120: 2,
    0x08000148: 3,
    0x080002A0: 0,
    0x080002A4: 0,
    0x0800035C: 0,
    0x08000378: 0,
    0x080003A0: 0,
    0x08000580: 0,
    0x080005AC: 2,
    0x08000604: 0,
    0x080006B0: 0,
    0x08000718: 1,
    0x08000750: 0,
    0x08000778: 0,
    0x080009E8: 1,
    0x08000A20: 1,
    0x08000A58: 1,
    0x08000A90: 0,
    0x08000ABC: 0,
    0x08000AE8: 0,
    0x08000B40: 0,
    0x08000C00: 0,
    0x08000C40: 1,
    0x08000CF8: 1,
    0x08000DA8: 0,
    0x08000E04: 0,
    0x08000E60: 0,
    0x08000E88: 2,
    0x080010DC: 2,
    0x080013D4: 1,
    0x08001400: 2,
    0x080016D4: 2,
    0x080016E0: 1,
    0x08001738: 1,
    0x08001748: 0,
    0x08001760: 0,
    0x0800177C: 2,
    0x080017DE: 1,
}
EMULATE = {}

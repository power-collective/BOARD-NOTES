#!/bin/sh
# show.sh <addr> [ninstr]  -- raw Thumb-16 listing, no analysis needed
BIN="$(dirname "$0")/../lostbar.bin"
N="${2:-40}"
r2 -q -a arm -b 16 -m 0x00000000 -e asm.cpu=cortex -e scr.color=0 \
   -c "s $1; pd $N" "$BIN" 2>/dev/null

#!/bin/sh
# Compact per-function listing for alpha_led_m.bin (PY32F002B).
# Usage: ./r2_show_fn.sh 0x08000824 [more addrs...]
BIN="$(dirname "$0")/../alpha_led_m.bin"
for a in "$@"; do
  echo "=== $a ==="
  /opt/homebrew/bin/r2 -q -a arm -b 16 -m 0x08000000 -e asm.cpu=cortex -e scr.color=0 \
      -c "aaa; pdf @ $a" "$BIN" 2>/dev/null
done

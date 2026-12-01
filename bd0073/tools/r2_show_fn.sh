#!/bin/sh
# usage: show.sh addr...  -> compact disassembly from exported fn files
cd "$(dirname "$0")/fn"; for a in "$@"; do echo "=== $a"; grep -v "^ *;" $a.asm | grep -E "0x0800[0-9a-f]{4} +[0-9a-f]{4,8} " | sed -E 's/^[^0]*(0x0800)/\1/' | sed -E 's/ +[0-9a-f]{4,8} +/  /' | cut -c1-96; done

#!/usr/bin/env python3
"""replaces.py FILE.c... -- print the function names listed in each file's /* REPLACES: ... */ comment
(the list may span several lines)."""
import re, sys
names = []
for f in sys.argv[1:]:
    for m in re.finditer(r'REPLACES:(.*?)\*/', open(f).read(), re.S):
        names += m.group(1).split()
print(' '.join(names))

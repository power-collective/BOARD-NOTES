#!/usr/bin/env python3
"""Generate PLS916H test frames (288 hex chars) for the Glasgow display-pls916h applet.

Usage:
  gen_test_frames.py all                     # print the whole validation suite
  gen_test_frames.py group <name> [bright]   # light one channel group
  gen_test_frames.py digits <d1> <d2>        # show numbers on both 7-seg displays (0-100)
  gen_test_frames.py gauge <a_pct> <b_pct>   # fill gauge A (14-step) / gauge B (12-LED)
  gen_test_frames.py walk <start> <end>      # per-channel walk commands (uses applet 'led')

Groups: gaugeA gaugeB main48 icon30 extra8 d1 d2 seg7test
Pipe any frame to: glasgow run display-pls916h -V 3.3 frame <hex>
"""
import sys

GAUGE_A = [30,31,32,33,34,35,36,37,38,39,56,57,58,59]          # 14-step, fill order
GAUGE_B = [18,16,17,27,26,25,24,23,22,21,20,19]                # 12-LED, fill order
MAIN48  = [62,63,64,66,67,65,73,80,81,75,85,86,77,78,93,79,87,92,94,101,117,95,
           116,115,104,102,105,108,111,114,109,110,118,119,120,121,122,123,124,
           128,137,139,136,140,141,138,142,143]
ICON30  = [72,71,68,70,69,82,83,84,88,89,90,97,96,91,98,103,100,99,106,107,
           125,126,127,133,134,135,129,130,131,132]
EXTRA8  = [28,29,60,61,74,76,112,113]
D1      = list(range(0,16))    # display 1: tens 0-6, hundred-1 7, ones 8-14, hundred-1 15
D2      = list(range(40,56))   # display 2: tens 40-46, hundred-1 47, ones 48-54, hundred-1 55
SEG7    = [0x3F,0x06,0x5B,0x4F,0x66,0x6D,0x7D,0x07,0x7F,0x6F]  # bit0=A .. bit6=G
GAMMA   = [2,2,2,3,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13,14,14,15,15,
           16,17,17,18,19,20,20,21,22,23,24,25,26,27,28,29,30,31,33,34,35,37,38,40,
           41,43,45,47,49,51,53,55,57,59,62,64,67,69,72,75,78,81,84,88,91,95,99,103,
           107,111,116,120,125,130,136,141,147,153,159,165,172,179,186,193,201,209,
           218,227,236,245,255]

GROUPS = {"gaugeA": GAUGE_A, "gaugeB": GAUGE_B, "main48": MAIN48,
          "icon30": ICON30, "extra8": EXTRA8, "d1": D1, "d2": D2}


def frame(chans_vals):
    buf = bytearray(144)
    for ch, val in chans_vals:
        buf[ch] = val
    return buf.hex()


def group_frame(name, bright=0xFF):
    return frame((ch, bright) for ch in GROUPS[name])


def draw_digit(buf, base, digit, bright=0xFF):
    pat = SEG7[digit % 10]
    for seg in range(7):
        buf[base + seg] = bright if (pat >> seg) & 1 else 0


def digits_frame(v1, v2, bright=0xFF):
    buf = bytearray(144)
    for val, tens, ones, ha, hb in ((v1, 0, 8, 7, 15), (v2, 40, 48, 47, 55)):
        if val >= 100:
            buf[ha] = buf[hb] = bright
        draw_digit(buf, tens, (val // 10) % 10, bright)
        draw_digit(buf, ones, val % 10, bright)
    return buf.hex()


def gauge_frame(a_pct, b_pct):
    buf = bytearray(144)
    for gauge, pct in ((GAUGE_A, a_pct), (GAUGE_B, b_pct)):
        scaled = pct * len(gauge)
        for i, ch in enumerate(gauge):
            if i < scaled // 100:
                buf[ch] = 0xFF
            elif i == scaled // 100 and scaled % 100:
                buf[ch] = GAMMA[scaled % 100]
    return buf.hex()


CMD = "glasgow run display-pls916h -V 3.3 frame "

if __name__ == "__main__":
    args = sys.argv[1:]
    if not args or args[0] == "all":
        print("# --- channel groups (each should light exactly one functional block) ---")
        for name in GROUPS:
            print(f"# {name}:\n{CMD}{group_frame(name)}")
        print("# --- '42' and '87' on the two 7-seg displays ---")
        print(CMD + digits_frame(42, 87))
        print("# --- '100' on both (leading-1 elements) ---")
        print(CMD + digits_frame(100, 100))
        print("# --- 0..9 on both ones digits, iterate manually ---")
        print("# --- gauges at 50% / 75% ---")
        print(CMD + gauge_frame(50, 75))
    elif args[0] == "group":
        print(CMD + group_frame(args[1], int(args[2], 0) if len(args) > 2 else 0xFF))
    elif args[0] == "digits":
        print(CMD + digits_frame(int(args[1]), int(args[2])))
    elif args[0] == "gauge":
        print(CMD + gauge_frame(int(args[1]), int(args[2])))
    elif args[0] == "walk":
        for ch in range(int(args[1]), int(args[2]) + 1):
            print(f"glasgow run display-pls916h -V 3.3 led {ch} 255   # ch {ch}")
    else:
        sys.exit(__doc__)

#!/usr/bin/env python3
"""Capture a puff cycle on the BD0073 by polling over SWD.

Passive: never writes a peripheral register, only reads (plus the DBGMCU
watchdog freeze so halts are safe). Halts, samples, resumes, repeats — so the
firmware runs between samples and the puff proceeds normally.

  capture_puff.py [seconds]      default 45

Records per sample: uwTick, TIM1 CCR2/CCR4 (duty), gate pin levels, ADC slots
(battery / output monitors / switch), puff input, state + error flags, RGB.
Prints a table of every sample where anything heater-related is non-idle, plus
a summary. Raw samples go to puff_capture.json.
"""
import sys, os, time, json, struct
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", ".."))
import pyrsp_py32f003 as P

DUR = float(sys.argv[1]) if len(sys.argv) > 1 else 45.0

TIM1, GPIOA, GPIOB = 0x40012C00, 0x50000000, 0x50000400
m = P.PY32F003("/dev/cu.usbmodem1101", verbose=False)
m.halt()
m.enable_debug_clock()
m.write_u32(0x40015804, m.read_u32(0x40015804) | 2)
m.write_u32(0x40015808, m.read_u32(0x40015808) | (1 << 12))
print(f"attached, PC {m.read_pc():#x} — polling {DUR:.0f} s. Trigger the puff now.")
m.resume()

samples = []
t0 = time.time()
try:
    while time.time() - t0 < DUR:
        m.halt()
        dma = struct.unpack("<16H", m.dump_memory(0x20000388, 32))
        idra, idrb = m.read_u32(GPIOA + 0x10), m.read_u32(GPIOB + 0x10)
        s = {
            "t": round(time.time() - t0, 3),
            "tick": m.read_u32(0x20000238),
            "ccr2": m.read_u32(TIM1 + 0x38), "ccr4": m.read_u32(TIM1 + 0x40),
            "pb3": (idrb >> 3) & 1, "pa11": (idra >> 11) & 1,
            "pa3": (idra >> 3) & 1,
            "vref": dma[0], "ch9": dma[1], "ch8": dma[2], "ch2": dma[3],
            "mode": m.read_u8(0x200000f4), "pos": m.read_u8(0x200000f6),
            "err": m.read_u8(0x200000ec), "flags": m.read_u8(0x200000cc),
            "cum": m.read_u32(0x20000114),
            "rgb": [m.read_u32(0x40000434 + 4 * i) for i in range(3)],
        }
        s["mv"] = 4914000 // s["vref"] if s["vref"] else 0
        # duty per the two setters: CCR2 = 500-5*pct, CCR4 = 5*pct
        s["pctA"] = (500 - s["ccr2"]) / 5.0
        s["pctB"] = s["ccr4"] / 5.0
        samples.append(s)
        m.resume()
except KeyboardInterrupt:
    print("interrupted")
finally:
    try:
        m.resume()
    except Exception:
        pass
    m.close()

json.dump(samples, open(os.path.join(HERE, "..", "puff_capture.json"), "w"), indent=1)
active = [s for s in samples if s["pctA"] or s["pctB"] or s["ch8"] or s["ch9"] or s["pa3"] or s["mode"]]
print(f"\n{len(samples)} samples over {DUR:.0f} s ({len(samples)/DUR:.1f}/s), {len(active)} non-idle\n")
if active:
    print(f"{'t':>7} {'tick':>9} {'mode':>4} {'pa3':>3} {'A%':>6} {'B%':>6} "
          f"{'PB3':>3} {'PA11':>4} {'ch8':>5} {'ch9':>5} {'mV':>5} {'err':>4}")
    for s in active:
        print(f"{s['t']:7.3f} {s['tick']:9d} {s['mode']:4d} {s['pa3']:3d} "
              f"{s['pctA']:6.1f} {s['pctB']:6.1f} {s['pb3']:3d} {s['pa11']:4d} "
              f"{s['ch8']:5d} {s['ch9']:5d} {s['mv']:5d} {s['err']:#04x}")
    mvs = [s["mv"] for s in active]
    print(f"\nbattery during activity: {max(mvs)} -> {min(mvs)} mV (sag {max(mvs)-min(mvs)} mV)")
    print(f"cum puff ms: {samples[0]['cum']} -> {samples[-1]['cum']} (+{samples[-1]['cum']-samples[0]['cum']})")
else:
    print("nothing fired — no puff detected during the window.")

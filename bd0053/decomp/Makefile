# BD0053_v05 firmware -- rebuildable source
#
#   make            build build/app.bin (+ build/full.bin = new app + stock config page, 64 KB)
#   make verify     build with every C replacement off and check it is byte-identical to ../bd0053_v05.bin
#   make check      verify + tools/equiv.py on every C file + directed harnesses + whole-image boot traces
#                   (PY=python with unicorn + capstone)
#   make C_ONLY=... build with only the listed C replacements (space-separated asm symbol names)
#
# A C file replaces the asm version of every function it lists in its REPLACES line, e.g.
#   /* REPLACES: led_set_mode led_tick */
# The matching '#ifndef C_<name>' block in src/fw.S is then dropped from the build.

CROSS   ?= arm-none-eabi-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
STOCK   ?= ../bd0053_v05.bin
BUILD   ?= build

CSRC    ?= $(wildcard src/*.c)
# every symbol listed in a REPLACES: line of a C file (or the C_ONLY override)
REPLACED := $(if $(C_ONLY),$(C_ONLY),$(shell sed -n 's/.*REPLACES:\(.*\)\*\/.*/\1/p' $(CSRC) /dev/null))
CFILES  := $(if $(BASELINE),,$(CSRC))
DEFS    := $(if $(BASELINE),,$(addprefix -DC_,$(REPLACED)))

ARCH    := -mcpu=cortex-m0plus -mthumb
CFLAGS  := $(ARCH) -Os -g -Wall -Wextra -Wno-unused-parameter -ffreestanding -fno-common \
           -ffunction-sections -fdata-sections -Iinclude -std=gnu11
LDFLAGS := $(ARCH) -nostdlib -nostartfiles -T link.ld -Wl,--gc-sections -Wl,-Map=$(BUILD)/app.map -lgcc

OBJS := $(BUILD)/fw.o $(patsubst src/%.c,$(BUILD)/%.o,$(CFILES))

all: $(BUILD)/app.bin $(BUILD)/full.bin
	@python3 -c "import os;n=os.path.getsize('$(BUILD)/app.bin');print('app: %d bytes, 0x08000000..0x%08x (limit 0x0800F000)' % (n, 0x08000000 + n))"

$(BUILD):
	@mkdir -p $@

# fw.S is preprocessed: -DC_<name> removes that function's asm body
$(BUILD)/fw.o: src/fw.S $(MAKEFILE_LIST) $(if $(BASELINE),,$(CSRC)) | $(BUILD)
	$(CC) $(ARCH) $(DEFS) -c $< -o $@

$(BUILD)/%.o: src/%.c $(wildcard include/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/app.elf: $(OBJS) link.ld
	$(CC) $(OBJS) $(LDFLAGS) -o $@

$(BUILD)/app.bin: $(BUILD)/app.elf
	$(OBJCOPY) -O binary -j .text -j .data $< $@

# full 64 KB image: new app + stock config page at 0x0800F000
$(BUILD)/full.bin: $(BUILD)/app.bin
	python3 tools/mkfull.py $(STOCK) $< $@

verify:
	$(MAKE) --no-print-directory BASELINE=1 BUILD=build/baseline build/baseline/app.bin
	python3 tools/cmp.py build/baseline/app.bin $(STOCK)

# PY = a python with unicorn + capstone (pip install unicorn capstone)
PY ?= python3
check: verify all
	@for f in $(filter-out src/rt.c,$(CSRC)); do $(PY) tools/equiv.py $$f -n $${N:-2000} || exit 1; done
	$(PY) tools/ui_cov.py
	$(PY) tools/fire_cov.py src/fire.c -n 1000
	$(PY) tools/fire_cov.py src/power.c -n 1000
	$(PY) tools/stubeq_system.py
	$(PY) tools/boottrace.py build/full --ticks 8000 --seeds 4
	$(PY) tools/boottrace.py build/full --ticks 8000 --seeds 4 --idr-a 0x8
	$(PY) tools/boottrace.py build/full --ticks 8000 --seeds 4 --idr-f 0

regen:
	python3 tools/gen.py $(STOCK) src/fw.S tools/names.txt

clean:
	rm -rf build

.PHONY: all verify check regen clean

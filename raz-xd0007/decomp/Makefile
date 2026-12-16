# RAZ XD0007 (N32G031) firmware -- rebuildable source for three stock builds
#
#   make [V=a|g1|w]        build build/<V>/app.bin (+ full.bin, 64 KB padded)
#   make verify            baseline (no C) builds of all three variants, each byte-identical to stock
#   make check V=..        verify + equivalence tests (PY=python with unicorn + capstone)
#   make regen V=..        regenerate src/fw_<V>.S from the stock image + tools/names_<V>.txt
#
# V selects the stock image (tools/variants.py):
#   a   rz_a.bin   XD0007_MB_V0.6B  (= n32g031-tools/stock_firmware.bin, YK656-XD0007-A-V2.0 board)
#   g1  rz_g1.bin  XD0007_MB_V0.6G1
#   w   rz_w.bin   repaired n32g031-tools/stock_firmware_v2.bin (FLASH_FLAG 0xffffffff board)
#
# A C file replaces the asm version of every function it lists in its REPLACES line, e.g.
#   /* REPLACES: lcd_init lcd_fill */
# The matching '#ifndef C_<name>' block in src/fw_<V>.S is then dropped from the build.
# C files are shared by all variants; -DVARIANT_<V> selects per-build differences.

V       ?= a
CROSS   ?= arm-none-eabi-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
BUILD   ?= build/$(V)
VUP     := $(shell echo $(V) | tr a-z A-Z)

CSRC    ?= $(wildcard src/*.c)
REPLACED := $(if $(C_ONLY),$(C_ONLY),$(shell sed -n 's/.*REPLACES:\(.*\)\*\/.*/\1/p' $(CSRC) /dev/null))
CFILES  := $(if $(BASELINE),,$(CSRC))
DEFS    := $(if $(BASELINE),,$(addprefix -DC_,$(REPLACED)))

ARCH    := -mcpu=cortex-m0 -mthumb
CFLAGS  := $(ARCH) -Os -g -Wall -Wextra -Wno-unused-parameter -ffreestanding -fno-common \
           -ffunction-sections -fdata-sections -Iinclude -Iinclude/vendor -std=gnu11 -DVARIANT_$(VUP)
LDFLAGS := $(ARCH) -nostdlib -nostartfiles -T link.ld -Wl,--gc-sections -Wl,-Map=$(BUILD)/app.map -lgcc

OBJS := $(BUILD)/fw.o $(patsubst src/%.c,$(BUILD)/%.o,$(CFILES))

all: $(BUILD)/app.bin $(BUILD)/full.bin
	@python3 -c "import os;n=os.path.getsize('$(BUILD)/app.bin');print('[$(V)] app: %d bytes, 0x08000000..0x%08x (limit 0x08010000)' % (n, 0x08000000 + n))"

$(BUILD):
	@mkdir -p $@

$(BUILD)/fw.o: src/fw_$(V).S $(MAKEFILE_LIST) $(if $(BASELINE),,$(CSRC)) | $(BUILD)
	$(CC) $(ARCH) $(DEFS) -c $< -o $@

$(BUILD)/%.o: src/%.c $(wildcard include/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/app.elf: $(OBJS) link.ld
	$(CC) $(OBJS) $(LDFLAGS) -o $@

$(BUILD)/app.bin: $(BUILD)/app.elf
	$(OBJCOPY) -O binary -j .text -j .data $< $@

$(BUILD)/full.bin: $(BUILD)/app.bin
	python3 tools/mkfull.py $< $@

verify:
	@for v in a g1 w; do \
	  $(MAKE) --no-print-directory V=$$v BASELINE=1 BUILD=build/baseline_$$v build/baseline_$$v/app.bin >/dev/null && \
	  python3 tools/cmp.py $$v build/baseline_$$v/app.bin || exit 1; done

PY ?= python3
check: verify all
	@for f in $(filter-out src/rt.c,$(CSRC)); do V=$(V) $(PY) tools/equiv.py $$f -n $${N:-2000} || exit 1; done

regen:
	python3 tools/gen.py $(V) src/fw_$(V).S tools/names_$(V).txt

clean:
	rm -r build

.PHONY: all verify check regen clean

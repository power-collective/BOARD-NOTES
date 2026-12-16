# DXW-MN30 B V1.3 (PY32F030) -- rebuildable source for the readable firmware region
#
#   make             build build/app.bin: 0x08001800..0x08005FEF (pages 3.., never the protected pages 0-2)
#   make verify      asm-only build == stock bytes 0x08001800..0x08005A9B
#   make check       verify + equivalence tests (PY = python with unicorn + capstone)
#   make regen       regenerate src/fw.S, tools/slots.txt, tools/hidden_calls.txt from the dump
#
# PINNED LAYOUT: 0x08000000..0x080017FF is SDK read-protected and stays on the chip. It calls into this
# region at fixed addresses, so no stock byte moves. A C file replaces the functions in its REPLACES line,
#   /* REPLACES: ws2812_send_byte leds_show */
# the stock slot becomes a jump stub to the C version, and tools/pack.py packs C code into the free
# space of replaced slots and into the erased tail.

CROSS   ?= arm-none-eabi-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
BUILD   ?= build

CSRC    ?= $(wildcard src/*.c)
REPLACED := $(if $(BASELINE),,$(if $(C_ONLY),$(C_ONLY),$(shell python3 tools/replaces.py $(CSRC))))
CFILES  := $(if $(BASELINE),,$(CSRC))
DEFS    := $(addprefix -DC_,$(REPLACED))

ARCH    := -mcpu=cortex-m0plus -mthumb
CFLAGS  := $(ARCH) -Os -g -Wall -Wextra -Wno-unused-parameter -ffreestanding -fno-common \
           -ffunction-sections -fdata-sections -Iinclude -std=gnu11 $(EXTRA_CFLAGS)
LDFLAGS := $(ARCH) -nostdlib -nostartfiles -Wl,--gc-sections -Wl,-Map=$(BUILD)/app.map

COBJS := $(patsubst %.c,$(BUILD)/%.o,$(notdir $(CFILES)))
vpath %.c $(sort $(dir $(CFILES)))
OBJS  := $(BUILD)/fw.o $(COBJS)

all: $(BUILD)/app.bin
	@python3 -c "import os;n=os.path.getsize('$(BUILD)/app.bin');print('app: 0x08001800..0x%08x (%d bytes, limit 0x08005FF0)' % (0x08001800+n, n))"

$(BUILD):
	@mkdir -p $@

$(BUILD)/fw.o: src/fw.S $(MAKEFILE_LIST) $(CFILES) | $(BUILD)
	$(CC) -mcpu=cortex-m0 -mthumb $(DEFS) -x assembler-with-cpp -c $< -o $@

$(BUILD)/%.o: %.c $(wildcard include/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/holes.ld: $(OBJS) tools/pack.py tools/slots.txt
	python3 tools/pack.py $@ $(REPLACED) -- $(COBJS)

$(BUILD)/app.elf: $(OBJS) link.ld $(BUILD)/holes.ld
	$(CC) $(OBJS) $(LDFLAGS) -Wl,-T,link.ld -L$(BUILD) -o $@

$(BUILD)/app.bin: $(BUILD)/app.elf
	python3 tools/mkbin.py $< $@

verify:
	@$(MAKE) --no-print-directory BASELINE=1 BUILD=build/baseline build/baseline/app.bin >/dev/null && \
	  python3 tools/cmp.py build/baseline/app.bin

PY ?= python3
check: verify all
	@for f in $(CSRC); do $(PY) tools/equiv.py $$f -n $${N:-2000} || exit 1; done

regen:
	python3 tools/gen.py src/fw.S tools/names.txt

clean:
	rm -rf build

.PHONY: all verify check regen clean

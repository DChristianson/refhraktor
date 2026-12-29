# Proof of concept: the B' kernel as an ELF cartridge (no bus stuffing).
# The basis for the new game; see README.md.
#
#   make            the ROM: build/a26_elf_poc/refhraktor_poc.bin
#   make fuzz       host harness: every line's schedule over random play
#   make stella     scripted play in Stella: 262 line frames, snapshots

BUILD_DIR ?= ../../build
OUTDIR := $(BUILD_DIR)/a26_elf_poc

include ../../tools.mk

CFLAGS := -r -mlong-calls -fno-exceptions -march=armv6-m -O3 -Wall
ROM := $(OUTDIR)/refhraktor_poc.bin
HARNESS := $(OUTDIR)/harness
STELLA_OUT := $(OUTDIR)/stella

.PHONY: all build fuzz stella clean
all: build
build: $(ROM)

# the ELF loader resolves vcsLib functions, memset and memcpy; anything else
# left undefined (a libgcc divide, say) faults when called
$(ROM): main.c vcsLib.h
	$(call require_tool,$(ARM_CC))
	@mkdir -p $(OUTDIR)
	$(ARM_CC) $(CFLAGS) main.c -o $@ -lgcc
	$(ARM_STRIP) $@ -d -R.comment -R.ARM.attributes

$(HARNESS): test/harness.c main.c vcsLib.h
	$(call require_tool,$(HOST_CC))
	@mkdir -p $(OUTDIR)
	$(HOST_CC) -O2 -DHOST -o $@ test/harness.c

fuzz: $(HARNESS)
	$(HARNESS)

stella: $(ROM)
	$(call require_tool,$(STELLA))
	test/scenarios.sh $(abspath $(ROM)) $(abspath $(STELLA_OUT))

clean:
	rm -rf $(OUTDIR)

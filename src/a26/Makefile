# The original 2600 game (dasm, F6 bank switching), and motifs.
#
#   make            every ROM, NTSC and PAL60, into build/a26
#   make publish    also a dated copy of each ROM in publish/

BUILD_DIR ?= ../../build
OUTDIR := $(BUILD_DIR)/a26
PUBLISH_DIR ?= ../../publish

include ../../tools.mk

INCS := $(wildcard _*.asm) $(wildcard include/*.h) $(wildcard include/*.inc)
ASMS := refhraktor.asm motifs.asm
SYSTEMS := NTSC PAL60
ROMS := $(foreach A,$(ASMS:.asm=),$(foreach S,$(SYSTEMS),$(OUTDIR)/$(A)_$(S).bin))
TIMESTAMP := $(shell date +"%Y%m%d")

.PHONY: all build publish clean
all: build
build: $(ROMS)

# $(OUTDIR)/<asm>_<system>.bin, with its .sym, .lst, .log and Stella .script
$(OUTDIR)/%.bin: $(ASMS) $(INCS) NTSC.script PAL60.script
	$(call require_tool,$(DASM))
	@mkdir -p $(OUTDIR)
	$(eval NAME := $(notdir $*))
	$(eval ASM := $(firstword $(subst _, ,$(NAME))))
	$(eval SYSTEM := $(lastword $(subst _, ,$(NAME))))
	$(DASM) $(ASM).asm -Iinclude -p10 -f3 -v4 -o$@ -s$(@:.bin=.sym) -l$(@:.bin=.lst) -MSYSTEM=$(SYSTEM) > $(@:.bin=.log)
	cp $(SYSTEM).script $(@:.bin=.script)

publish: build
	@mkdir -p $(PUBLISH_DIR)
	for r in $(ROMS); do n=$$(basename $$r .bin); cp $$r $(PUBLISH_DIR)/$${n}_$(TIMESTAMP).bin; done

clean:
	rm -rf $(OUTDIR)

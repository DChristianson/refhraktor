# Refhraktor. Sources under src/<target>, outputs under build/<target>.
#
#   src/a26          the original 2600 game (dasm)     -> build/a26
#   src/a26_elf_poc  ELF proof of concept (C, vcsLib)  -> build/a26_elf_poc
#
#   make             build everything
#   make publish     also dated copies of the a26 ROMs in publish/
#   make test        the ELF POC's host harness and Stella scenarios
#   make clean
#
# Tools: see tools.mk.

.PHONY: all build build-a26 build-a26-elf-poc publish test fuzz stella clean

all: build

build: build-a26 build-a26-elf-poc

build-a26:
	$(MAKE) -C src/a26 build

build-a26-elf-poc:
	$(MAKE) -C src/a26_elf_poc build

publish:
	$(MAKE) -C src/a26 publish

fuzz:
	$(MAKE) -C src/a26_elf_poc fuzz

stella:
	$(MAKE) -C src/a26_elf_poc stella

test: fuzz stella

clean:
	rm -rf build

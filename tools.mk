# External tools, shared by every Makefile in this repo.
#
# Each tool is looked up on PATH. To use a different install, put overrides
# in local.mk next to this file (gitignored), or pass them on the command
# line: make DASM=/opt/dasm/dasm ARM_BIN=/opt/arm/bin
# Paths in local.mk must be absolute: this file is included from several
# directories.
#
#   dasm               the 2600 assembler (src/a26)
#   arm-none-eabi-gcc  Arm GNU Toolchain, for ELF cartridges (src/a26_elf_poc)
#   cc                 the host compiler, for the ELF test harness
#   stella             7.0 or newer, for the scripted play tests

TOOLS_MK_DIR := $(dir $(lastword $(MAKEFILE_LIST)))
-include $(TOOLS_MK_DIR)local.mk

ARM_BIN ?=
tool_path = $(if $(1),$(1)/)$(2)

DASM ?= dasm
ARM_CC ?= $(call tool_path,$(ARM_BIN),arm-none-eabi-gcc)
ARM_STRIP ?= $(call tool_path,$(ARM_BIN),arm-none-eabi-strip)
HOST_CC ?= cc
STELLA ?= stella

# $(call require_tool,<command>) as a recipe line: fails with a pointer here
require_tool = @command -v $(1) >/dev/null 2>&1 || { echo "$(1): not found. Install it, or set its location in local.mk (see tools.mk)" >&2; exit 1; }

# stage1/Makefile: boot stage 1, the first code after reset.
#
# Sits at the reset address in sectors 0 and 1, and is changed only with the
# J-Link. Normally run from the repo root with `make`; running `make` in
# this folder works too. Output goes to build/stage1/ at the repo root.
#
# See documentation/system_boot.md and documentation/build_system.md.

ROOT  := ..
STAGE := stage1

# First, so our settings below replace the generated ones
include $(ROOT)/mk/cube.mk
include $(ROOT)/mk/layout.mk

FLASH_ORIGIN := $(STAGE1_ORIGIN)
FLASH_LENGTH := $(STAGE1_LENGTH)

include $(ROOT)/mk/stage.mk

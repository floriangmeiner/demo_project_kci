# stage2/Makefile: stage 2, the main bootloader, started by stage 1.
#
# Linked after its image header in sector 4. Normally run from the repo root
# with `make`; running `make` in this folder works too. Output goes to
# build/stage2/ at the repo root.
#
# See documentation/system_boot.md and documentation/build_system.md.

ROOT  := ..
STAGE := stage2

# First, so our settings below replace the generated ones
include $(ROOT)/mk/cube.mk
include $(ROOT)/mk/layout.mk

FLASH_ORIGIN := $(STAGE2_ORIGIN)
FLASH_LENGTH := $(STAGE2_LENGTH)

# SystemInit sets VTOR to stage 2's own vector table, as in the application
FW_DEFS := -DUSER_VECT_TAB_ADDRESS -DVECT_TAB_OFFSET=$(STAGE2_VTOR_OFFSET)u

include $(ROOT)/mk/stage.mk

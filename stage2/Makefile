# stage2/Makefile: boot stage 2, the main bootloader, started by boot stage 1.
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

# SystemInit sets VTOR to boot stage 2's own vector table, as in the application
FW_DEFS := -DUSER_VECT_TAB_ADDRESS -DVECT_TAB_OFFSET=$(STAGE2_VTOR_OFFSET)u

# The demo hold: after a good check, boot stage 2 stays this many milliseconds,
# LEDs flashing, before starting the application. make BOOT_HOLD_MS=3000
# flash-boot for a demo; keep 0 otherwise. Holding B1 at reset works with
# any value.
BOOT_HOLD_MS ?= 0
FW_DEFS += -DBOOT_HOLD_MS=$(BOOT_HOLD_MS)u

# The QSPI flash self-test: make QSPI_TEST=1 flash-boot runs it at every
# boot, before the check. Bring-up only; see stage2/inc/qspi_test.h.
QSPI_TEST ?= 0
FW_DEFS += -DQSPI_TEST=$(QSPI_TEST)

include $(ROOT)/mk/stage.mk

# Boot stage 1 runs only a signed boot stage 2. Its version comes from the
# latest vX.Y.Z Git tag; STAGE2_VERSION=n on the command line sets another,
# which RELEASE=1 refuses. See mk/version.mk.
VERSION_OVERRIDE := $(STAGE2_VERSION)
include $(ROOT)/mk/version.mk
IMAGE_START    := $(STAGE2_IMAGE)
IMAGE_REGION   := $(STAGE2_REGION)
include $(ROOT)/mk/sign.mk

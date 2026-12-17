# app/Makefile: the application firmware.
#
# Builds the CubeMX code (HAL, FreeRTOS, lwIP, startup) plus our own code in
# app/src/, and SEGGER SystemView with RTT from the submodules in
# vendors/segger/. Normally run from the repo root with `make`; running
# `make` in this folder works too. Output goes to build/app/ at the repo root.
#
# Settings, on the command line:
#   FW_SYSVIEW=0   build without SystemView tracing and logging
#   MPU_TEST=n     build MPU violation test n (1 to 5) into defaultTask;
#                  0, the default, builds none. See app/inc/mpu_test.h
#   WATCHDOG_TEST=n  hang a thread 20 s after boot, so the watchdog resets
#                  the board: 1 defaultTask, 2 canOpenTask, 3 linkTask,
#                  4 tcpip_thread, or 5 defaultTask spinning, which starves
#                  watchDogTask. 0, the default, builds none. See
#                  app/src/watchdog_hw.c
#   ATECC_PROBE=1  run the read-only ATECC608 probe once in canOpenTask;
#                  0, the default, builds none. See app/inc/atecc_probe.h
#   CAN_SMOKE=1    run the CAN smoke test in canOpenTask; it never returns.
#                  0, the default, builds none. See app/inc/can_smoke.h
#   APP_VERSION=n  the version in the signed image's header, instead of
#                  the one from the latest vX.Y.Z Git tag. For test builds;
#                  RELEASE=1 refuses it. See mk/version.mk
#   RELEASE=1      stop unless HEAD is exactly on a vX.Y.Z tag and the tree
#                  is clean, untracked files included
#   APP_CONFIRM=0  build an image that never confirms itself after an
#                  update, so boot stage 2 rolls it back. 1, the default,
#                  confirms. See app/inc/update_confirm.h
#   LINK_TEST_KEY=0  build without the STM32's software test identity key,
#                  so it can't complete a link handshake. 1, the default
#                  until Slice 8, builds it in from keys/. See
#                  app/inc/identity.h
# Changing a setting rebuilds everything; see documentation/build_system.md.
#
# See documentation/build_system.md.

ROOT := ..

# First, so our settings below replace the generated ones. The generated
# Makefile sets TARGET, BUILD_DIR, CC and others, so nothing that shares a
# name with them may be set above this line.
include $(ROOT)/mk/cube.mk

include $(ROOT)/mk/layout.mk

OUT    := $(ROOT)/build/app
TARGET := kepler_demo_app

# Linked after its image header, so it starts only through boot stages 1
# and 2. SystemInit sets VTOR to the vector table there, before main.
FLASH_ORIGIN := $(APP_ORIGIN)
FLASH_LENGTH := $(APP_LENGTH)

# --- SEGGER SystemView and RTT ------------------------------------------------

FW_SYSVIEW ?= 1

SEGGER := $(ROOT)/vendors/segger

ifeq ($(FW_SYSVIEW),1)
  SEGGER_SRC := \
    $(SEGGER)/rtt/RTT/SEGGER_RTT.c \
    $(SEGGER)/rtt/RTT/SEGGER_RTT_ASM_ARMv7M.S \
    $(SEGGER)/systemview/SYSVIEW/SEGGER_SYSVIEW.c \
    $(SEGGER)/systemview/Sample/FreeRTOSV10/SEGGER_SYSVIEW_FreeRTOS.c

  # app/config/ comes first, so our SEGGER_SYSVIEW_Conf.h replaces the
  # submodule's.
  SEGGER_INC := \
    -I$(ROOT)/app/config \
    -I$(SEGGER)/systemview/SYSVIEW \
    -I$(SEGGER)/systemview/SEGGER \
    -I$(SEGGER)/systemview/Config \
    -I$(SEGGER)/systemview/Sample/FreeRTOSV10 \
    -I$(SEGGER)/rtt/RTT \
    -I$(SEGGER)/rtt/Config

  SEGGER_MISSING := $(filter-out $(wildcard $(SEGGER_SRC)),$(SEGGER_SRC))
  ifneq ($(SEGGER_MISSING),)
    $(error SEGGER sources missing: $(SEGGER_MISSING). Run: git submodule update --init)
  endif
endif

# --- Monocypher ---------------------------------------------------------------

# The link's cryptography. The optional file has the RFC 8032 Ed25519 and
# SHA-512 functions; see documentation/link_security.md#libraries.
MONO     := $(ROOT)/vendors/loupvaillant/monocypher/src
MONO_SRC := $(MONO)/monocypher.c $(MONO)/optional/monocypher-ed25519.c
MONO_INC := -I$(MONO) -I$(MONO)/optional

MONO_MISSING := $(filter-out $(wildcard $(MONO_SRC)),$(MONO_SRC))
ifneq ($(MONO_MISSING),)
  $(error Monocypher missing: $(MONO_MISSING). Run: git submodule update --init)
endif

# --- Firmware version -----------------------------------------------------------

# The image version and build ID come from Git, in mk/version.mk. FW_VERSION,
# git describe with -dirty, goes into a generated header that only changes
# when the version does. So a new commit rebuilds the one file that
# includes it, and an unchanged version rebuilds nothing.
VERSION_OVERRIDE := $(APP_VERSION)
include $(ROOT)/mk/version.mk
GEN        := $(OUT)/gen
$(shell mkdir -p $(GEN) && \
  printf '#define FW_VERSION "%s"\n' '$(FW_VERSION)' > $(GEN)/fw_version.h.new && \
  (cmp -s $(GEN)/fw_version.h.new $(GEN)/fw_version.h || \
   mv $(GEN)/fw_version.h.new $(GEN)/fw_version.h); \
  rm -f $(GEN)/fw_version.h.new)

# --- Sources -------------------------------------------------------------------

APP_C := $(wildcard $(ROOT)/app/src/*.c)

# Shared with the boot stages: the QSPI driver, the update metadata and the
# update rules for the confirm step (app/src/update_confirm.c), the slot
# matching for the slot LEDs (app/src/slot_leds.c), and the build ID
# reader (app/src/build_info.c)
BOOT_C := $(addprefix $(ROOT)/boot/src/,boot_qspi.c boot_meta.c \
            boot_meta_flash.c boot_update.c boot_slot.c boot_slot_flash.c \
            boot_build.c)

SRCS     := $(CUBE_C) $(APP_C) $(BOOT_C) $(MONO_SRC) $(SEGGER_SRC) $(CUBE_ASM)
INCLUDES := $(CUBE_INC) -I$(ROOT)/app/inc -I$(ROOT)/boot/inc -I$(GEN) \
            $(MONO_INC) $(SEGGER_INC)

# Defines for every file, CubeMX's included: FreeRTOSConfig.h, main.c and
# stm32f7xx_it.c only hook SystemView in when FW_SYSVIEW is 1.
FW_DEFS := -DFW_SYSVIEW=$(FW_SYSVIEW)

# The vector table's offset from the start of flash, for SystemInit in
# CubeMX's system_stm32f7xx.c
FW_DEFS += -DUSER_VECT_TAB_ADDRESS \
           -DVECT_TAB_OFFSET=$(APP_VTOR_OFFSET)u

# MPU violation tests: a debug aid only, never in a release build
MPU_TEST ?= 0
FW_DEFS  += -DMPU_TEST=$(MPU_TEST)

# Watchdog test: hangs a thread on purpose, a debug aid only
WATCHDOG_TEST ?= 0
FW_DEFS       += -DWATCHDOG_TEST=$(WATCHDOG_TEST)

# ATECC608 bring-up probe: read-only, a debug aid only
ATECC_PROBE ?= 0
FW_DEFS     += -DATECC_PROBE=$(ATECC_PROBE)

# CAN smoke test against the BK5120: a bring-up aid, replaced in Slice 5
CAN_SMOKE ?= 0
FW_DEFS   += -DCAN_SMOKE=$(CAN_SMOKE)

# The STM32's software test identity key: on until Slice 8 moves the key
# into the ATECC608B, and off in the release build
LINK_TEST_KEY ?= 1
FW_DEFS       += -DLINK_TEST_KEY=$(LINK_TEST_KEY)

# The confirm step: APP_CONFIRM=0 builds an image that never confirms itself,
# so boot stage 2 rolls it back at the next reset. For the recovery test.
APP_CONFIRM ?= 1
FW_DEFS     += -DAPP_CONFIRM=$(APP_CONFIRM)

# The QSPI slot and metadata addresses, for the boot/ code
FW_DEFS += $(LAYOUT_DEFS)

include $(ROOT)/mk/common.mk

# --- Link keys ----------------------------------------------------------------

# keys/ comes from `make keys`. The header holds the ground station's public
# key, plus the device's test seed when LINK_TEST_KEY=1; see
# tools/keys/gen_key_header.py. It's rebuilt when a key file or the flags
# change, so switching LINK_TEST_KEY adds or drops the seed.
KEYS := $(ROOT)/keys
KEY_FILES := $(KEYS)/ground.pub \
             $(if $(filter 1,$(LINK_TEST_KEY)),$(KEYS)/device_test.seed)
KEY_GEN   := $(ROOT)/tools/keys/gen_key_header.py

$(GEN)/link_keys.h: $(KEY_FILES) $(KEY_GEN) $(FW_FLAGS_FILE)
	python3 $(KEY_GEN) $(KEYS) $@ \
	  $(if $(filter 1,$(LINK_TEST_KEY)),--device-test-key)

$(KEYS)/%:
	@echo "$@ missing: run \`make keys\` from the repo root"; exit 1

# Only identity.c includes it. Stated here, because on a first build there
# are no dependency files yet to tell make.
$(OBJDIR)/app/src/identity.c.o: $(GEN)/link_keys.h

# Stricter warnings for our own code only. The HAL, lwIP and SEGGER code
# produce many -Wextra warnings that ours would get lost among.
$(OBJDIR)/app/%: FW_WARN := -Wextra
$(OBJDIR)/boot/%: FW_WARN := -Wextra

.DEFAULT_GOAL := firmware
.PHONY: firmware
firmware: $(OUT)/$(TARGET).elf $(OUT)/$(TARGET).hex $(OUT)/$(TARGET).bin

# --- Signed image ---------------------------------------------------------------

# Boot stage 2 runs only a signed image: header at APP_IMAGE, program at
# APP_ORIGIN. make flash loads kepler_demo_app_signed.hex.
IMAGE_START   := $(APP_IMAGE)
IMAGE_REGION  := $(APP_REGION)
include $(ROOT)/mk/sign.mk

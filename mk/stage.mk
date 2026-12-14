# mk/stage.mk: what stage 1 and stage 2 build alike.
#
# The including makefile sets ROOT and STAGE (stage1 or stage2), includes
# mk/cube.mk and mk/layout.mk, and sets FLASH_ORIGIN and FLASH_LENGTH.
#
# A stage is CubeMX's startup file and SystemInit, the shared boot code in
# boot/, and its own stageN/src/. It uses no HAL code, so no CubeMX init
# runs: reset leaves the clock on the 16 MHz internal oscillator, which is
# enough to check and jump. Both stages check signed images against the
# boot public key, built in from keys/ as build/<stage>/gen/boot_key.h.
# See documentation/build_system.md.

OUT    := $(ROOT)/build/$(STAGE)
TARGET := kepler_demo_$(STAGE)

CUBE_STARTUP := $(filter %/startup_stm32f746xx.s,$(CUBE_ASM))
# SystemInit, plus newlib's stubs as in the application. The stubs only keep
# the link free of "not implemented" warnings; --gc-sections drops them.
CUBE_SYSTEM  := $(filter %/system_stm32f7xx.c %/syscalls.c %/sysmem.c,$(CUBE_C))
ifeq ($(strip $(CUBE_STARTUP)),)
  $(error mk/stage.mk: startup_stm32f746xx.s not found in $(CUBE)/Makefile)
endif
ifneq ($(words $(CUBE_SYSTEM)),3)
  $(error mk/stage.mk: system_stm32f7xx.c, syscalls.c or sysmem.c not found in $(CUBE)/Makefile)
endif

BOOT_C  := $(wildcard $(ROOT)/boot/src/*.c)
STAGE_C := $(wildcard $(ROOT)/$(STAGE)/src/*.c)

# Monocypher, for the image signature check; --gc-sections keeps only
# Ed25519's check and SHA-512
MONO     := $(ROOT)/vendors/loupvaillant/monocypher/src
MONO_SRC := $(MONO)/monocypher.c $(MONO)/optional/monocypher-ed25519.c
MONO_INC := -I$(MONO) -I$(MONO)/optional
MONO_MISSING := $(filter-out $(wildcard $(MONO_SRC)),$(MONO_SRC))
ifneq ($(MONO_MISSING),)
  $(error Monocypher missing: $(MONO_MISSING). Run: git submodule update --init)
endif

# The boot public key: the .pub next to the seed mk/sign.mk signs with, so
# make BOOT_KEY=path changes both together
BOOT_KEY ?= $(ROOT)/keys/boot_test.seed
BOOT_PUB := $(BOOT_KEY:.seed=.pub)
GEN      := $(OUT)/gen

SRCS     := $(CUBE_SYSTEM) $(BOOT_C) $(MONO_SRC) $(STAGE_C) $(CUBE_STARTUP)
INCLUDES := $(CUBE_INC) -I$(ROOT)/boot/inc -I$(ROOT)/$(STAGE)/inc $(MONO_INC) \
            -I$(GEN)
FW_DEFS  += $(LAYOUT_DEFS)

# -O2, not the application's -Og: at -Og and 16 MHz, Monocypher's SHA-512
# and Ed25519 check made the boot take 6.3 s. Still with debug info.
FW_OPT ?= -O2

include $(ROOT)/mk/common.mk

$(GEN)/boot_key.h: $(BOOT_PUB) $(ROOT)/tools/keys/gen_boot_key_header.py \
                   $(ROOT)/tools/keys/gen_key_header.py
	python3 $(ROOT)/tools/keys/gen_boot_key_header.py $< $@

$(BOOT_PUB):
	@echo "$@ missing: run \`make keys\` from the repo root"; exit 1

# Only the stage's main.c includes it. Stated here, because on a first
# build there are no dependency files yet to tell make.
$(OBJDIR)/$(STAGE)/src/main.c.o: $(GEN)/boot_key.h

# Stricter warnings for our own code only, as in the application
$(OBJDIR)/boot/%: FW_WARN := -Wextra
$(OBJDIR)/$(STAGE)/%: FW_WARN := -Wextra

.DEFAULT_GOAL := firmware
.PHONY: firmware
firmware: $(OUT)/$(TARGET).elf $(OUT)/$(TARGET).hex $(OUT)/$(TARGET).bin

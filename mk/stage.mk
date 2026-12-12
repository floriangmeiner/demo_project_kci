# mk/stage.mk: what stage 1 and stage 2 build alike.
#
# The including makefile sets ROOT and STAGE (stage1 or stage2), includes
# mk/cube.mk and mk/layout.mk, and sets FLASH_ORIGIN and FLASH_LENGTH.
#
# A stage is CubeMX's startup file and SystemInit, the shared boot code in
# boot/, and its own stageN/src/. It uses no HAL code, so no CubeMX init
# runs: reset leaves the clock on the 16 MHz internal oscillator, which is
# enough to check and jump. See documentation/build_system.md.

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

SRCS     := $(CUBE_SYSTEM) $(BOOT_C) $(STAGE_C) $(CUBE_STARTUP)
INCLUDES := $(CUBE_INC) -I$(ROOT)/boot/inc -I$(ROOT)/$(STAGE)/inc
FW_DEFS  += $(LAYOUT_DEFS)

include $(ROOT)/mk/common.mk

# Stricter warnings for our own code only, as in the application
$(OBJDIR)/boot/%: FW_WARN := -Wextra
$(OBJDIR)/$(STAGE)/%: FW_WARN := -Wextra

.DEFAULT_GOAL := firmware
.PHONY: firmware
firmware: $(OUT)/$(TARGET).elf $(OUT)/$(TARGET).hex $(OUT)/$(TARGET).bin

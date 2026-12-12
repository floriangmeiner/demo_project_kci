# mk/common.mk: toolchain, flags and build rules shared by every program.
#
# The including makefile sets, before including this file:
#   ROOT       repo root, relative to the folder make runs in
#   OUT        output folder for this program
#   TARGET     output file name, without extension
#   SRCS       every .c, .s and .S file to build, as paths under $(ROOT)
#   INCLUDES   -I flags
#   FLASH_ORIGIN, FLASH_LENGTH
#              where the program goes in internal flash, from mk/layout.mk;
#              the linker script is CubeMX's with its FLASH line changed
#   FW_DEFS    optional -D flags for every file
# and includes mk/cube.mk first, for the CUBE_* variables.
#
# See documentation/build_system.md.

# Toolchain. GCC_PATH works as it does in the generated Makefile.
PREFIX  := $(if $(GCC_PATH),$(GCC_PATH)/)arm-none-eabi-
CC      := $(PREFIX)gcc
AS      := $(PREFIX)gcc -x assembler-with-cpp
OBJCOPY := $(PREFIX)objcopy
SIZE    := $(PREFIX)size

# Build type. Same as the generated Makefile's defaults: debug info, -Og.
FW_DEBUG ?= 1
FW_OPT   ?= -Og

OBJDIR := $(OUT)/obj

# Flags shared by C and assembly. The same as the generated Makefile, which
# also compiles the startup file with its C flags.
FW_COMMON := $(CUBE_MCU) $(CUBE_DEFS) $(FW_DEFS) $(FW_OPT) -Wall \
             -fdata-sections -ffunction-sections

# Shorten source paths in __FILE__, which lwIP's assert messages store in
# flash: CubeMX files show as in the generated build (LWIP/Target/...), and
# ours relative to the repo root (app/src/...). GCC checks the last map first.
FW_COMMON += -fmacro-prefix-map=$(ROOT)/= -fmacro-prefix-map=$(CUBE)/=
ifeq ($(FW_DEBUG),1)
  FW_COMMON += -g -gdwarf-2
endif

# gnu17 is GCC 13's default, so stating it changes nothing; it keeps the
# standard fixed if the compiler's default changes.
FW_CFLAGS  = $(FW_COMMON) -std=gnu17 $(FW_WARN) $(INCLUDES) -MMD -MP
FW_ASFLAGS = $(FW_COMMON) $(INCLUDES) -MMD -MP

# Extra warnings, set per folder by the including makefile, for example for
# our own code only.
FW_WARN ?=

# Each program's linker script is CubeMX's, with the FLASH region moved to
# FLASH_ORIGIN and cut to FLASH_LENGTH. So stack, heap and section changes
# made in CubeMX reach every program, and the generated file is never edited.
# The build stops if CubeMX ever changes the FLASH line, rather than linking
# a program at the wrong address.
ifeq ($(strip $(FLASH_ORIGIN)),)
  $(error mk/common.mk: FLASH_ORIGIN not set; see mk/layout.mk)
endif
LDSCRIPT_FILE := $(OUT)/$(TARGET).ld
CUBE_FLASH_LINE := ORIGIN = 0x8000000, LENGTH = 1024K

FW_LDFLAGS = $(CUBE_MCU) -specs=nano.specs -T$(LDSCRIPT_FILE) $(CUBE_LIBS) \
             -Wl,-Map=$(OUT)/$(TARGET).map,--cref -Wl,--gc-sections \
             -Wl,--print-memory-usage

# Object files mirror the source tree under $(OBJDIR), and keep the source
# extension (main.c -> main.c.o), so two files with the same name can't
# collide.
OBJS := $(patsubst $(ROOT)/%,$(OBJDIR)/%.o,$(SRCS))

# Rebuild everything if a makefile changes, including the generated one.
FW_MAKEFILES := $(MAKEFILE_LIST)

# Rebuild everything if the shared flags change, such as a setting given on
# the command line (make CAN_SMOKE=1). The flags are written to a file that
# is only replaced when they differ, so an unchanged build rebuilds nothing.
FW_FLAGS_FILE := $(OUT)/build_flags.txt
$(shell mkdir -p $(OUT) && \
  printf '%s\n' '$(FW_COMMON)' > $(FW_FLAGS_FILE).new && \
  (cmp -s $(FW_FLAGS_FILE).new $(FW_FLAGS_FILE) || \
   mv $(FW_FLAGS_FILE).new $(FW_FLAGS_FILE)); \
  rm -f $(FW_FLAGS_FILE).new)

$(OBJDIR)/%.c.o: $(ROOT)/%.c $(FW_MAKEFILES) $(FW_FLAGS_FILE)
	@mkdir -p $(@D)
	$(CC) -c $(FW_CFLAGS) $< -o $@

$(OBJDIR)/%.s.o: $(ROOT)/%.s $(FW_MAKEFILES) $(FW_FLAGS_FILE)
	@mkdir -p $(@D)
	$(AS) -c $(FW_ASFLAGS) $< -o $@

$(OBJDIR)/%.S.o: $(ROOT)/%.S $(FW_MAKEFILES) $(FW_FLAGS_FILE)
	@mkdir -p $(@D)
	$(AS) -c $(FW_ASFLAGS) $< -o $@

$(LDSCRIPT_FILE): $(CUBE_LDSCRIPT) $(FW_MAKEFILES)
	@mkdir -p $(@D)
	@grep -q '^FLASH (rx) *: *$(CUBE_FLASH_LINE)' $< || \
	  { echo "mk/common.mk: FLASH line '$(CUBE_FLASH_LINE)' not found in $<"; exit 1; }
	sed 's/$(CUBE_FLASH_LINE)/ORIGIN = $(FLASH_ORIGIN), LENGTH = $(FLASH_LENGTH)/' $< > $@

$(OUT)/$(TARGET).elf: $(OBJS) $(LDSCRIPT_FILE)
	$(CC) $(OBJS) $(FW_LDFLAGS) -o $@
	$(SIZE) $@

$(OUT)/%.hex: $(OUT)/%.elf
	$(OBJCOPY) -O ihex $< $@

$(OUT)/%.bin: $(OUT)/%.elf
	$(OBJCOPY) -O binary -S $< $@

-include $(OBJS:.o=.d)

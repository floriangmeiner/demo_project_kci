# mk/layout.mk: where each program sits in internal flash.
#
# The one place these addresses are set. The makefiles turn them into each
# program's linker script (see mk/common.mk) and into -D flags for the C
# code. See documentation/system_memory.md#internal-flash.
#
# Boot stage 2 and the application are signed images: a 512-byte header, the
# program as linked, then a 64-byte signature. So each program starts 512
# bytes into its sectors, and its length leaves room for the header and the
# signature. Boot stage 1 is plain code at the reset address.

IMAGE_HEADER_SIZE := 512
IMAGE_SIG_SIZE    := 64

# Sectors 0 and 1, 64 KB
STAGE1_ORIGIN := 0x08000000
STAGE1_LENGTH := 65536

# Sector 3, 32 KB: the version counter, see boot/inc/boot_counter.h.
# Erasable, so a demo, not production: see
# documentation/system_threat_model.md#10-version-counter
COUNTER_START  := 0x08018000
COUNTER_SIZE   := 32768
COUNTER_SECTOR := 3

# Sector 4, 128 KB: 131072 - 512 - 64
STAGE2_IMAGE  := 0x08020000
STAGE2_REGION := 131072
STAGE2_ORIGIN := 0x08020200
STAGE2_LENGTH := 130496

# Sectors 5 to 7, 768 KB: 786432 - 512 - 64
APP_IMAGE  := 0x08040000
APP_REGION := 786432
APP_ORIGIN := 0x08040200
APP_LENGTH := 785856

# QSPI flash, as offsets from its start; the CPU sees it at 0x90000000.
# 64 KB sector-aligned, so erasing one area never touches another. See
# documentation/system_memory.md#qspi-flash-images-a-and-b.
QSPI_SLOT_A := 0x000000
QSPI_SLOT_B := 0x100000
QSPI_SLOT_SIZE := 1048576
QSPI_META_1 := 0x200000
QSPI_META_2 := 0x210000

# Offsets from the start of flash, 0x08000000, for SystemInit's
# VECT_TAB_OFFSET
STAGE2_VTOR_OFFSET := 0x00020200
APP_VTOR_OFFSET    := 0x00040200

# For the C code in the stages, which checks and jumps to these
LAYOUT_DEFS := -DSTAGE2_IMAGE=$(STAGE2_IMAGE)u \
               -DSTAGE2_REGION=$(STAGE2_REGION)u \
               -DSTAGE2_ORIGIN=$(STAGE2_ORIGIN)u \
               -DSTAGE2_LENGTH=$(STAGE2_LENGTH)u \
               -DAPP_IMAGE=$(APP_IMAGE)u \
               -DAPP_REGION=$(APP_REGION)u \
               -DAPP_ORIGIN=$(APP_ORIGIN)u \
               -DAPP_LENGTH=$(APP_LENGTH)u \
               -DCOUNTER_START=$(COUNTER_START)u \
               -DCOUNTER_SIZE=$(COUNTER_SIZE)u \
               -DCOUNTER_SECTOR=$(COUNTER_SECTOR)u \
               -DQSPI_SLOT_A=$(QSPI_SLOT_A)u \
               -DQSPI_SLOT_B=$(QSPI_SLOT_B)u \
               -DQSPI_SLOT_SIZE=$(QSPI_SLOT_SIZE)u \
               -DQSPI_META_1=$(QSPI_META_1)u \
               -DQSPI_META_2=$(QSPI_META_2)u

# mk/sign.mk: sign a program into an image for the bootloader stages.
#
# Included after mk/common.mk by stage2/Makefile and app/Makefile, which
# set first:
#   IMAGE_START    where the image's header goes, e.g. $(APP_IMAGE)
#   IMAGE_REGION   bytes for header, program and signature
#   IMAGE_VERSION  the image's version, for the version counter
#   IMAGE_COMMIT   the commit hash and IMAGE_DIRTY the dirty flag, for the
#   IMAGE_DIRTY    build ID; mk/version.mk sets all three
# The program's load address is FLASH_ORIGIN, as for the linker script.
#
# Writes $(OUT)/$(TARGET)_signed.bin, the image, and _signed.hex, the same
# bytes at IMAGE_START for the J-Link. tools/boot/sign_image.py needs the
# cryptography package, so it runs in the ground station's environment
# through uv. See documentation/build_system.md#signing.

BOOT_KEY  ?= $(ROOT)/keys/boot_test.seed
SIGN_TOOL := $(ROOT)/tools/boot/sign_image.py
SIGNED    := $(OUT)/$(TARGET)_signed

# Re-sign when the version, the build ID or the key's path changes, as
# common.mk does for the compiler flags
SIGN_FLAGS_FILE := $(OUT)/sign_flags.txt
$(shell mkdir -p $(OUT) && \
  printf '%s\n' '$(BOOT_KEY) $(IMAGE_VERSION) $(IMAGE_COMMIT) $(IMAGE_DIRTY) $(IMAGE_START) $(IMAGE_REGION)' \
    > $(SIGN_FLAGS_FILE).new && \
  (cmp -s $(SIGN_FLAGS_FILE).new $(SIGN_FLAGS_FILE) || \
   mv $(SIGN_FLAGS_FILE).new $(SIGN_FLAGS_FILE)); \
  rm -f $(SIGN_FLAGS_FILE).new)

$(SIGNED).bin: $(OUT)/$(TARGET).bin $(BOOT_KEY) $(SIGN_TOOL) \
               $(SIGN_FLAGS_FILE)
	@command -v uv >/dev/null || \
	  { echo "uv not found: install it, see ground_station/README.md"; exit 1; }
	uv run --quiet --project $(ROOT)/ground_station python $(SIGN_TOOL) \
	  --key $(BOOT_KEY) --load-address $(FLASH_ORIGIN) \
	  --region-size $(IMAGE_REGION) --version $(IMAGE_VERSION) \
	  --commit $(IMAGE_COMMIT) $(if $(filter 1,$(IMAGE_DIRTY)),--dirty) $< $@

$(SIGNED).hex: $(SIGNED).bin
	$(OBJCOPY) -I binary -O ihex --change-addresses $(IMAGE_START) $< $@

$(BOOT_KEY):
	@echo "$@ missing: run \`make keys\` from the repo root"; exit 1

firmware: $(SIGNED).bin $(SIGNED).hex

# Top-level build for the STM32 Secure Telemetry Link firmware.
#
#   make          build boot stages 1 and 2 and the application into
#                 build/, and sign boot stage 2 and the application (needs
#                 uv and the boot test key from make keys)
#   make flash    build, then flash the application through the J-Link
#   make flash-boot
#                 build, then flash boot stages 1 and 2 through the J-Link;
#                 needed once per board, and after a stage changes
#   make counter-reset
#                 erase the version counter (sector 3) through the J-Link,
#                 so any application version starts again; needed once per
#                 board before boot stage 2 uses the counter
#   make size     show each program's section sizes
#   make test     run the C unit tests (into build/test/) and the ground
#                 station's Python tests (needs uv)
#   make keys     generate the link and boot test keys into keys/ (needs
#                 uv); keeps existing keys unless FORCE=1
#   make clean    delete build/
#
# The CubeMX-generated Makefile in kepler_demo_stm32f746g-disco/ is only read
# for its file lists, never run. See documentation/build_system.md.

ELFS := build/stage1/kepler_demo_stage1.elf \
        build/stage2/kepler_demo_stage2.elf \
        build/app/kepler_demo_app.elf

# Build in parallel by default, unless -j was given on the command line.
ifeq ($(filter -j%,$(MAKEFLAGS)),)
  JOBS := -j$(shell nproc)
endif

.PHONY: all stage1 stage2 app flash flash-boot counter-reset size test keys \
        clean

all: stage1 stage2 app

stage1 stage2 app:
	$(MAKE) -C $@ $(JOBS)

# Runs from the repo root, where the script's relative .hex path resolves.
flash: app
	JLinkExe -CommandFile tools/debug/flash_app.jlink

flash-boot: stage1 stage2
	JLinkExe -CommandFile tools/debug/flash_boot.jlink

counter-reset:
	JLinkExe -CommandFile tools/debug/counter_reset.jlink

size: all
	arm-none-eabi-size $(ELFS)

# Host unit tests: C with the PC's gcc (see tests/unit/Makefile), then the
# ground station's Python tests, in the environment uv keeps in
# ground_station/.venv
test:
	$(MAKE) -C tests/unit
	@command -v uv >/dev/null || \
	  { echo "uv not found: install it, see ground_station/README.md"; exit 1; }
	cd ground_station && uv run pytest -q

# Test keys for the link and the boot images; see
# tools/keys/make_test_keys.py. Runs in the ground station's environment,
# which has the cryptography package.
keys:
	@command -v uv >/dev/null || \
	  { echo "uv not found: install it, see ground_station/README.md"; exit 1; }
	uv run --project ground_station python tools/keys/make_test_keys.py \
	  $(if $(FORCE),--force)

clean:
	rm -rf build

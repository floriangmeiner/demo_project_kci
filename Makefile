# Top-level build for the STM32 Secure Telemetry Link firmware.
#
#   make          build the application into build/app/
#   make flash    build, then flash it through the J-Link
#   make size     show the application's section sizes
#   make test     run the C unit tests (into build/test/) and the ground
#                 station's Python tests (needs uv)
#   make keys     generate the link's test keys into keys/ (needs uv); keeps
#                 existing keys unless FORCE=1
#   make clean    delete build/
#
# The CubeMX-generated Makefile in kepler_demo_stm32f746g-disco/ is only read
# for its file lists, never run. See documentation/build_system.md.

APP_ELF := build/app/kepler_demo_app.elf

# Build in parallel by default, unless -j was given on the command line.
ifeq ($(filter -j%,$(MAKEFLAGS)),)
  JOBS := -j$(shell nproc)
endif

.PHONY: all app flash size test keys clean

all: app

app:
	$(MAKE) -C app $(JOBS)

# Runs from the repo root, where the script's relative .hex path resolves.
flash: app
	JLinkExe -CommandFile tools/debug/flash_app.jlink

size: app
	arm-none-eabi-size $(APP_ELF)

# Host unit tests: C with the PC's gcc (see tests/unit/Makefile), then the
# ground station's Python tests, in the environment uv keeps in
# ground_station/.venv
test:
	$(MAKE) -C tests/unit
	@command -v uv >/dev/null || \
	  { echo "uv not found: install it, see ground_station/README.md"; exit 1; }
	cd ground_station && uv run pytest -q

# Test identity keys for the link; see tools/keys/make_test_keys.py. Runs in
# the ground station's environment, which has the cryptography package.
keys:
	@command -v uv >/dev/null || \
	  { echo "uv not found: install it, see ground_station/README.md"; exit 1; }
	uv run --project ground_station python tools/keys/make_test_keys.py \
	  $(if $(FORCE),--force)

clean:
	rm -rf build

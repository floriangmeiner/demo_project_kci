# Build System

How the STM32F746G-DISCO firmware is built and flashed, how our makefiles work
with the one CubeMX generates, and which tools are used.

Last checked on Nov 30, 2026. The build gives no warnings, and flashing works
on the board. On Nov 27, before our own application code was added, the image
built with SystemView tracing off (`FW_SYSVIEW=0`) was byte-for-byte identical
to the one CubeMX's own Makefile produces, which showed our makefiles build
the generated code correctly. From Nov 29 to Dec 2 the CAN smoke test made the
two images differ. On Dec 2 it went behind a switch, off by default, and they
were identical again, until the UDP link code was added later that day. Now
they always differ; see [Checking our build matches
CubeMX's](#checking-our-build-matches-cubemxs).

## Getting the code

The repo uses five git submodules, so clone it with them:

| Submodule | From | Pinned to |
| --------- | ---- | --------- |
| `tools/embedded_dev_tooling/` | [floriangmeiner/embedded_dev_tooling](https://github.com/floriangmeiner/embedded_dev_tooling) | Its `master` branch, at the recorded commit |
| `vendors/segger/rtt/` | [SEGGERMicro/RTT](https://github.com/SEGGERMicro/RTT) | Tag V8.58.0 |
| `vendors/segger/systemview/` | [SEGGERMicro/SystemView](https://github.com/SEGGERMicro/SystemView) | Tag V4.10 |
| `vendors/throwtheswitch/unity/` | [ThrowTheSwitch/Unity](https://github.com/ThrowTheSwitch/Unity) | Tag v2.7.0 |
| `vendors/loupvaillant/monocypher/` | [LoupVaillant/Monocypher](https://github.com/LoupVaillant/Monocypher) | Tag 4.0.2 |

```bash
git clone --recurse-submodules <repo-url>
```

In an existing clone, or after pulling a change that moves a submodule:

```bash
git submodule update --init
```

A submodule records one exact commit. SystemView is pinned to V4.10 to match
the installed SystemView app (V4.10b), and RTT to V8.58.0 to match the J-Link
software's RTT (`toolchain.sh`'s `RTT_VERSION`). To move to a newer version,
update the tools first, then check out the matching tag inside the submodule
and commit the change. Unity is pinned to its latest release when it was
added, v2.7.0, and has no tool to match. Monocypher is pinned to 4.0.2, the
version [link_security.md](link_security.md#libraries) was written against.
The firmware and the host unit tests both build it, since Dec 7.

The firmware also needs the link's keys: run `make keys` once before the
first `make`. A build without them stops and says so; see [Link
keys](#link-keys).

## Quick commands

Run these from the repo root.

| Task | Command |
| ---- | ------- |
| Build boot stage 1, boot stage 2 and the application, and sign boot stage 2 and the application | `make`; see [Signing](#signing) |
| Sign with another version than the Git tag's, for a test | `make APP_VERSION=n` or `make STAGE2_VERSION=n`; see [Image versions](#image-versions) |
| Build a release: a clean tree on a `vX.Y.Z` tag | `make RELEASE=1`; see [Image versions](#image-versions) |
| Build and flash the application | `make flash` |
| Build and flash both bootloader stages | `make flash-boot`: once per board, and after a stage changes; see [Bootloader stages](#bootloader-stages) |
| Show section sizes | `make size` |
| Run the host unit tests | `make test`; see [Host unit tests](#host-unit-tests) |
| Generate the link's test keys | `make keys`; see [Keys](link_security.md#keys) |
| Delete the build output | `make clean` |
| Build without SystemView tracing | `make FW_SYSVIEW=0` |
| Flash MPU violation test n (1 to 5) | `make flash MPU_TEST=n`; see [Tests](core_cortexM7.md#tests) |
| Flash watchdog test n (1 to 5), a thread that hangs | `make flash WATCHDOG_TEST=n`; see [Tests](core_independent_watchdog.md#tests) |
| Flash the CAN smoke test | `make flash CAN_SMOKE=1`; see [Smoke test](peripheral_CAN.md#smoke-test) |
| Flash the read-only ATECC608 probe | `make flash ATECC_PROBE=1`; see [ATECC608 wiring](../PLAN.md#atecc608-wiring) |
| Build without the software test identity key | `make LINK_TEST_KEY=0`; see [Link keys](#link-keys) |
| Build an application that never confirms an update | `make APP_CONFIRM=0`; see [The confirm step](system_boot.md#the-confirm-step) |
| Load a slot or the update metadata | `tools/debug/slots.sh`; see [`slots.sh`](../tools/debug/README.md#slotssh) |
| Debug | Open `tools/debug/kepler_demo_ozone_setup.jdebug` in Ozone |
| Trace | Start SystemView; see [tracing_systemview.md](tracing_systemview.md) |
| Check the tools | `tools/embedded_dev_tooling/toolchain.sh verify stm32` |

`make` builds in parallel on all CPU cores unless you pass your own `-j`.
Every build prints the RAM and flash use at the end.

Flashing and debugging are explained in
[tools/debug/README.md](../tools/debug/README.md). For charts of how the
makefiles, targets, files and variables connect, see [Build Dependency
Map](build_dependency_map.md).

## Layout

```text
Makefile                    what you run: make, make flash, make test, ...
mk/
  cube.mk                   reads CubeMX's Makefile for its files and flags
  common.mk                 toolchain, flags and build rules, and each
                            program's linker script
  layout.mk                 where each program sits in internal flash
  stage.mk                  what boot stages 1 and 2 build alike
  sign.mk                   signs boot stage 2 and the application
stage1/
  Makefile                  boot stage 1, at the reset address
  src/main.c
stage2/
  Makefile                  boot stage 2, the main bootloader
  src/main.c
boot/                       code both stages share: the image check, the
                            version counter and the jump
app/
  Makefile                  the application: CubeMX, SEGGER and our code
  src/                      our code, such as link.c and link_packet.c
  inc/                      our headers
  config/                   our settings for SEGGER code
kepler_demo_stm32f746g-disco/
  Makefile                  generated by CubeMX: read, never run by us
  Core/, Drivers/, ...      generated code: HAL, FreeRTOS, lwIP, startup
vendors/segger/rtt/         SEGGER RTT, a git submodule
vendors/segger/systemview/  SEGGER SystemView, a git submodule
vendors/throwtheswitch/unity/  Unity, a git submodule, for the unit tests
vendors/loupvaillant/monocypher/  Monocypher, a git submodule, for the link
                            crypto
tests/unit/                 host unit tests and their Makefile
  fixtures/link_keys.h      RFC 8032 test keys in place of the generated
                            header, for test_identity.c
tests/vectors/              link, crypto and handshake test vectors, shared
                            by the C and Python tests, and their generators
ground_station/             the ground station, in Python; see its README
tools/debug/                flash script and Ozone project
tools/keys/                 make_test_keys.py, run by make keys, and
                            gen_key_header.py, run by app/Makefile
tools/boot/                 sign_image.py, run by mk/sign.mk
keys/                       link and boot test keys, ignored by git
build/stage1/, build/stage2/
                            output of the stages, ignored by git
build/app/                  output, ignored by git
  gen/fw_version.h          generated: the git describe version
  gen/link_keys.h           generated: the keys from keys/, owner-only
build/test/                 unit test programs, ignored by git
  gen/                      generated: the test vectors as a C header
```

## How it works with CubeMX's Makefile

**CubeMX's Makefile is a list we read, not a build we run.** CubeMX decides
*what* its code is: which files, include folders and chip flags. Our makefiles
decide *how* to build it, *what else* to add, and *where* the output goes.

```text
CubeMX writes ──> kepler_demo_stm32f746g-disco/Makefile
                    C_SOURCES, ASM_SOURCES, C_INCLUDES,
                    C_DEFS, MCU, LDSCRIPT, LIBS
                          │
                          │  include: read its variables only
                          v
mk/cube.mk       adds the folder prefix to every path,
                 and stops the build if a file is missing
                          │
                          v
app/Makefile     CubeMX lists + app/src/*.c
                 + SEGGER RTT and SystemView from the submodules
                          │  flags and rules from mk/common.mk
                          v
build/app/       kepler_demo_app.elf, .hex, .bin, .map
```

### Reading the variables

GNU Make's `include` reads another makefile as if its text were pasted in, so
all its variables become available. Its paths are relative to the CubeMX
folder, so [`mk/cube.mk`](../mk/cube.mk) puts that folder in front of each one
and copies the result into `CUBE_*` variables:

| Generated variable | Copied to | Holds |
| ------------------ | --------- | ----- |
| `C_SOURCES` | `CUBE_C` | The 125 C files: HAL, FreeRTOS, lwIP and `Core/Src` |
| `ASM_SOURCES`, `ASMM_SOURCES` | `CUBE_ASM` | `startup_stm32f746xx.s` |
| `C_INCLUDES` | `CUBE_INC` | 25 include folders |
| `C_DEFS` | `CUBE_DEFS` | `-DUSE_HAL_DRIVER -DSTM32F746xx` |
| `MCU` | `CUBE_MCU` | CPU and FPU flags |
| `LDSCRIPT` | `CUBE_LDSCRIPT` | `STM32F746xx_FLASH.ld` |
| `LIBS` | `CUBE_LIBS` | `-lc -lm -lnosys` |

Everything else in the generated Makefile is ignored: its rules, `CFLAGS`,
`LDFLAGS`, `BUILD_DIR`, `TARGET`, `OPT` and `DEBUG`.
[`mk/common.mk`](../mk/common.mk) sets our own.

### Keeping its rules out of the way

Including a makefile brings its rules along, not just its variables:

| Brought in | Why it doesn't interfere |
| ---------- | ------------------------ |
| `all`, its first target, would become the default | `mk/cube.mk` clears `.DEFAULT_GOAL`, and `app/Makefile` sets it to `firmware` |
| Rules for `build/%.o`, `.elf`, `.hex` and `.bin`, and `clean` | They refer to a `build/` folder inside `app/`, so they never match our output in `build/app/` at the repo root. Our `clean` is in the top-level `Makefile` |
| `-include build/*.d` | Finds nothing from `app/`, so it does nothing |
| Variables such as `TARGET`, `CC` and `BUILD_DIR` | Anything with the same name set *before* the include is overwritten. So `app/Makefile` includes `mk/cube.mk` first and sets its own values after it |

That last row isn't theoretical: the first version of `app/Makefile` set
`TARGET` above the include, and the output came out named after the CubeMX
project.

### Failing loudly

`mk/cube.mk` stops the build with an error if:
- the generated Makefile has no `C_SOURCES` or `MCU`, for example because a
  CubeMX version renamed them;
- a file it lists doesn't exist.

Without this, a renamed variable would give an empty file list and a confusing
link error, or a build missing half the HAL.

### When you use CubeMX

| You do | What changes in our build |
| ------ | ------------------------- |
| Change settings and click Generate Code | Nothing to do. The next `make` reads the new lists, and rebuilds everything because a makefile changed |
| Turn on a peripheral, such as I2C1 for the ATECC608 | CubeMX adds the HAL file to its list, and our build picks it up |
| Add a `.c` file to `app/src/` | Picked up automatically: `app/Makefile` builds every `.c` file there |
| Edit the generated Makefile | Don't. CubeMX overwrites it |

The generated Makefile still works on its own (`make` inside the CubeMX
folder), with its output in `kepler_demo_stm32f746g-disco/build/`. That's
useful for the check below.

## Checking our build matches CubeMX's

This check proved our makefiles equivalent to CubeMX's while both compiled the
same code. With SystemView tracing off, our build then compiled exactly the
code CubeMX's Makefile does, with the same flags: `trace.c` compiled to
nothing, and the hooks in CubeMX's files were left out. So the two images
were identical:

```bash
make clean
make FW_SYSVIEW=0
make -C kepler_demo_stm32f746g-disco -j$(nproc)
cmp build/app/kepler_demo_app.bin kepler_demo_stm32f746g-disco/build/kepler_demo_stm32f746g-disco.bin
make clean
make
```

`cmp` printing nothing means they're byte-for-byte the same. That was the case
on Nov 27, both before and after adding SystemView. The last two commands go
back to the normal build.

**It no longer applies.** From Nov 29, main.c called the CAN smoke test
whenever `FW_SYSVIEW` was defined, even as 0, so the images differed. On Dec 2
the smoke test, the MPU tests and the ATECC608 probe each went behind their
own switch (`CAN_SMOKE`, `MPU_TEST`, `ATECC_PROBE`), all 0 by default, and
`cmp` printed nothing again. Later that day `linkTask` started running the UDP
link (`app/src/link.c`). That is application code, built whatever the
switches say, so our image now always differs from CubeMX's. Two clean builds
of the same commit should still give identical images, which is a possible
regression check; see [TODO.md](../TODO.md).

The images only matched after adding `-fmacro-prefix-map`. Before that, our
build's lwIP assert messages, which contain the source file's path from
`__FILE__`, started with `../kepler_demo_stm32f746g-disco/`. That added 512
bytes of read-only data, though the code itself was already identical.

## Bootloader stages

Added Dec 11 for Slice 4. Boot stage 1, boot stage 2 and the application are
three programs, each with its own makefile, linker script and output folder in
`build/`. See [system_boot.md](system_boot.md) for what each does.

**One CubeMX project serves all three.** The stages build CubeMX's startup
file, `SystemInit` and newlib stubs, with its include folders and flags, but
no HAL or init code: they run on the 16 MHz internal oscillator that reset
leaves on. Their own code is in `stage1/src/`, `stage2/src/` and the shared
`boot/`. When boot stage 2 needs QSPI in Slice 6, it can build that HAL driver
from the same `Drivers/` folder.

**Addresses are set once,** in [`mk/layout.mk`](../mk/layout.mk):

| Program | `FLASH` starts | Length | Why |
| ------- | -------------- | ------ | --- |
| Boot stage 1 | `0x08000000` | 65,536 B | Sectors 0 and 1, the reset address |
| Boot stage 2 | `0x08020200` | 130,496 B | Sector 4, after the 512-byte image header, leaving 64 bytes for the signature |
| Application | `0x08040200` | 785,856 B | Sectors 5 to 7, the same way |

**Each linker script is CubeMX's, with one line changed.** `mk/common.mk`
copies `STM32F746xx_FLASH.ld` to `build/<program>/<program>.ld`, with the
`FLASH` region's origin and length from `mk/layout.mk`. So the generated file
is never edited, and stack or heap changes made in CubeMX still reach every
program. If CubeMX ever writes that line differently, the build stops instead
of linking a program at the wrong address.

**`VTOR` is set before `main`.** CubeMX's `SystemInit` sets it when
`USER_VECT_TAB_ADDRESS` is defined, and takes `VECT_TAB_OFFSET` from the
command line if given, so boot stage 2's and the application's makefiles pass
both. No generated file changes.

**Both stages start the next program the same way.** `boot_check()` in
`boot/src/boot_check.c` runs `boot_image_check()` on the next signed image
(see [Signing](#signing)) against the boot public key, timed, and records
the result in `stage1_report` or `stage2_report` for a debugger. If it
passes, `boot_jump()` sets `VTOR`, loads the stack pointer from the vector
table's first word, and branches to its second. If it fails, the stage
stops in a loop with the boot state LEDs flashing alternately
(`boot/src/boot_leds.c`; see [Boot state
LEDs](system_boot.md#boot-state-leds)). `make BOOT_HOLD_MS=n flash-boot`
builds boot stage 2 to stay n milliseconds after a good check, for a demo; it's
0 by default. `make QSPI_TEST=1 flash-boot` builds in the QSPI flash
self-test (see [Driver](peripheral_QSPI.md#driver)); also 0 by default.

**Boot stage 2 also checks the version counter.** It reads the counter from
sector 3 (`boot/src/boot_counter_flash.c`), refuses an older application,
and after a good check raises the counter to the application's version
before the jump. Sector 3 is erasable, a weakness kept on purpose for the
demo; see [Version
counter](system_threat_model.md#10-version-counter). `make counter-reset`
erases it with `tools/debug/counter_reset.jlink`, which a board needs once
before boot stage 2 first uses the counter, and which undoes a rollback test.
`make APP_VERSION=n flash` signs and flashes the application as version n.

**Boot stage 2 installs updates and recovers.** It reads the update
metadata in QSPI (`boot/src/boot_meta_flash.c`), and `boot/src/boot_update.c`
decides what to install: a pending slot, or the good slot to roll back an
unconfirmed trial or to restore a refused internal copy.
`boot/src/boot_install.c` checks the slot's image, copies it into internal
flash with `boot/src/boot_flash_hw.c` and checks the copy. The counter code
writes sector 3 through the same `boot_flash_hw.c`. See [Updates and
recovery](system_boot.md#updates-and-recovery).

**The application confirms updates** with `app/src/update_confirm.c`, and
shows its slot on the LEDs with `app/src/slot_leds.c`, so `app/Makefile`
also builds six files from `boot/`: the QSPI driver, the metadata code, the
update rules and the slot matching, with the addresses from
`mk/layout.mk`. `make APP_CONFIRM=0` builds an application that never
confirms, for the recovery test.

**The boot public key** is built into both stages from `keys/`:
`tools/keys/gen_boot_key_header.py` writes `build/<stage>/gen/boot_key.h`
from `keys/boot_test.pub`, the public half of the key `mk/sign.mk` signs
with. `make BOOT_KEY=path/to/key.seed` changes both, using the `.pub` next
to it.

**Flashing:** `make flash-boot` loads boot stage 1 and the signed boot stage 2
with `tools/debug/flash_boot.jlink`, and `make flash` loads only the signed
application. The J-Link erases only the sectors a file covers, so each leaves
the others in place. The application no longer starts from the reset address, so
a board needs `make flash-boot` once before the application runs.

The stages build at `-O2` (`FW_OPT ?= -O2` in `mk/stage.mk`), not the
application's `-Og`: the checks run at 16 MHz, and at `-Og` the boot took 6.3 s.
At `-O2` it took 2.8 s on Dec 13, most of it hashing the application; see [Boot
time](system_boot.md#boot-time). `tools/debug/boot_time.sh` measures it on the
board; see [tools/debug/README.md](../tools/debug/README.md). Sizes on Dec 13,
with the version counter and the LEDs: boot stage 1 12,904 bytes and boot stage
2 13,500 bytes, nearly all of it Monocypher's Ed25519 check and SHA-512.

### Signing

Added Dec 12. Boot stage 2 and the application are built as usual, then
[`mk/sign.mk`](../mk/sign.mk) turns each `.bin` into a signed image with
[`tools/boot/sign_image.py`](../tools/boot/sign_image.py): the 512-byte
header, the program, and the Ed25519 signature over both. The format is in
[The signed images](system_memory.md#the-signed-images).

| Output | What it is | Used by |
| ------ | ---------- | ------- |
| `build/stage2/kepler_demo_stage2_signed.bin` | The boot stage 2 image, from `0x08020000` | Later: updates |
| `build/stage2/kepler_demo_stage2_signed.hex` | The same bytes, with addresses | `make flash-boot` |
| `build/app/kepler_demo_app_signed.bin` | The application image, from `0x08040000` | Later: TFTP updates |
| `build/app/kepler_demo_app_signed.hex` | The same bytes, with addresses | `make flash` |

- **Every build is signed with the test boot key,** `keys/boot_test.seed`,
  which `make keys` writes next to the link's keys. If it's missing, the
  build stops with "run `make keys`". `make BOOT_KEY=path` signs with
  another key, which also needs that key's public half built into the
  stages.
- **The signer needs uv,** because it uses the `cryptography` package from
  the ground station's environment, as `make keys` does. Building the
  programs themselves still needs only the ARM compiler.
- **The version and build ID come from Git,** through `mk/version.mk`: the
  latest `vX.Y.Z` tag, the commit and the dirty flag. See [Image
  versions](#image-versions). Changing any of them, or the key's path,
  signs again without recompiling, through
  `build/<program>/sign_flags.txt`.
- **The script refuses what the bootloader would refuse,** so a bad build
  fails on the PC: a program too big for its region or too small for its two
  vectors, a stack pointer outside RAM, or a reset handler outside the
  program, which usually means the wrong load address.
- **The `.hex` is made from the `.bin`** with `objcopy -I binary`, at the
  image's start address. Its start-address record points at the header; the
  J-Link ignores it.

### Image versions

Added Dec 14. Every signed image says which version it is and which commit
it was built from. The version is what the version counter compares; the
build ID is for traceability, so an image on a board can be traced back to
its source.

**The version comes from the latest `vX.Y.Z` tag,** packed into the
header's 32-bit Version as `X << 24 | Y << 16 | Z` (8, 8 and 16 bits):

| Tag | Version in the header | Shown as |
| --- | --------------------- | -------- |
| `v0.0.1` | `0x00000001` | `0.0.1` |
| `v0.0.15` | `0x0000000F` | `0.0.15` |
| `v1.2.3` | `0x01020003` | `1.2.3` |
| `v255.255.65535`, the largest | `0xFFFFFFFF` | `255.255.65535` |

So a later release always packs to a higher number, and the version counter
works on it unchanged. Only tags of exactly that form count; others, such
as `two_staged_bootloader`, are ignored. With no such tag the version is 0.

**Builds between tags get the tag's version.** Boot stage 2 accepts a
version equal to the counter, so every development build after `v0.1.0`
runs on a board whose counter is at `0.1.0`. Which of two such builds runs
is decided by what you flash or install, not by the version.

**The build ID** is the commit hash and a dirty flag, in header format 2
after the load address; see [The signed
images](system_memory.md#the-signed-images). It's inside the signed part of
the header, so it can't be changed without breaking the signature.

- **Dirty** means `git status --porcelain` lists anything, untracked files
  included. The makefiles build every `.c` file in a folder, so a file not
  yet added to Git still ends up in the image. `build/` and `keys/` are
  ignored by Git, so they don't count. `git describe --dirty` misses
  untracked files, so `FW_VERSION` uses the same test.
- **The commit** is the full 40-digit hash. Outside a Git checkout it's all
  zeros and the version is 0.

**Three kinds of build:**

| Build | Version | Build ID | When it's refused |
| ----- | ------- | -------- | ----------------- |
| `make`, `make app`, `make flash` | The latest tag's | The commit, `-dirty` if the tree is | Never |
| `make APP_VERSION=n` or `STAGE2_VERSION=n` | `n`, as written: `4` is `0.0.4`, `0x00010000` is `0.1.0` | The same | Never |
| `make RELEASE=1` | The tag on `HEAD` | The commit, never dirty | Unless `HEAD` is exactly on a `vX.Y.Z` tag and the tree is clean, and with an `APP_VERSION` or `STAGE2_VERSION` |

The override is for test builds that need a version of their own, such as
the rollback test's `make APP_VERSION=4 APP_CONFIRM=0`. Without it, each
such test would need a throwaway tag in a public history. `RELEASE=1`
refuses it, so a release's version can only come from its tag. A refused
release stops the build before anything compiles:

```
../mk/version.mk:25: *** RELEASE=1 refused: HEAD (f09515e) isn't on a vX.Y.Z tag; the tree is dirty: commit or remove what git status --porcelain lists, untracked files included.  Stop.
```

For now `RELEASE=1` only adds these checks. The rest of a release build,
listed under [Planned](#planned), joins it later.

**To release:** commit everything, tag the commit, and build:

```bash
git status --porcelain        # prints nothing
git tag v0.1.0
make RELEASE=1
```

**Where the version and build ID show:**

| Where | Example |
| ----- | ------- |
| The signer's output, during the build | `version 0.0.1 (0x00000001), build f09515e-dirty` |
| `tools/debug/slots.sh show`, for internal flash and both slots | Version `0.0.1`, Build `f09515e-dirty`; see [Reading `slots.sh show`](../tools/debug/slots_show.md) |
| The application's log at start-up, in SystemView | `Image 0.0.1 f09515e-dirty` |
| The application's `build_info_text`, through the J-Link | `mem8 <address> 1C`, with the address from `arm-none-eabi-nm build/app/kepler_demo_app.elf` |
| SystemView's system description | `Kepler demo v0.0.1-16-gf09515e-dirty`, from `FW_VERSION` |

The application reads its own header at `0x08040000` with
`app/src/build_info.c`, which uses `boot/src/boot_build.c`. Images signed
before Dec 14 are header format 1, without a build ID: boot stage 2 still
accepts them, and they show Build `none`.

**The version counter and tags.** The counter holds the highest version
that has run, so it only goes up:

- A new tag raises it when its first build runs, or for an update when
  that's confirmed. After `v0.2.0` has run, builds from `v0.1.x` are refused.
- A test build with a high override raises it the same way. If you then go
  back to tag builds below it, they're refused: erase the counter with `make
  counter-reset`.
- `make counter-reset` resets the board afterwards, so the image in internal
  flash raises the counter straight back to its own version. To put a lower
  version on the board, erase the counter and load the image in one J-Link
  session, so the old image never boots in between:

  ```
  connect
  r
  erase 0x08018000 0x0801FFFF
  loadfile build/app/kepler_demo_app_signed.hex
  r
  g
  ```

  That's how the board moved from the old version 4 to `v0.0.1` on Dec 14.

The plain numbers used before tags, 1 to 4, read as `0.0.1` to `0.0.4`.

**Files:** `tools/boot/git_version.py` works out the version and build ID
and does the release checks, with `ground_station/tests/test_git_version.py`.
`mk/version.mk` runs it for `stage2/Makefile` and `app/Makefile`, and
`mk/sign.mk` passes the result to `tools/boot/sign_image.py`.

## Host unit tests

`make test` builds and runs the unit tests on the PC, with its own `gcc`, not
the ARM compiler. They cover code that doesn't touch hardware, so it can be
checked in seconds without the board.

- **One program per module.** Each `tests/unit/test_<name>.c` is linked with
  `app/src/<name>.c` and Unity, into `build/test/test_<name>`. A new test file
  is picked up automatically. Three have rules of their own:
  `test_crypto_primitives.c` tests Monocypher itself, so it's linked with
  Monocypher instead. `test_identity.c` is linked with Monocypher too, with
  `tests/unit/fixtures/link_keys.h` in place of the generated key header,
  `test_link_handshake.c` with all of those and `link_packet.c`,
  `test_link_secure.c` with Monocypher and the handshake vectors, and
  `test_link_hello.c` with the handshake's files, `rng.c` and a fake RNG.
- **Fakes for hardware.** A module that touches registers keeps them in a
  separate file, which the test replaces. `rng.c` holds the RNG wrapper's
  logic and `rng_hw.c` its registers, so `test_rng.c` fakes the two
  `rng_hw_*` functions and scripts the RNG's errors.
- **Sanitizers on.** AddressSanitizer and UndefinedBehaviorSanitizer stop a
  test at the first out-of-bounds access or undefined behaviour, even when the
  result happens to look right. Warnings are errors.
- **Exit status.** `make test` fails if any test fails, so CI can run it.
- **Python too.** After the C tests, `make test` runs the ground station's
  tests with `uv run pytest` in `ground_station/`. See
  [ground_station/README.md](../ground_station/README.md).

The first module is `link_packet.c`, tested against the vectors in
[link_protocol.md](link_protocol.md#test-vectors). Each of five deliberate
bugs in a copy of the code, such as an off-by-one length or a removed check,
made at least one test fail.

### Shared test vectors

Both ends of the link are tested against the same bytes, kept in
`tests/vectors/link_protocol.json`:

- `tests/unit/Makefile` runs `tests/vectors/gen_c_vectors.py`, standard
  library only, to turn the JSON into `build/test/gen/link_protocol_vectors.h`
  for the C tests. It reruns when the JSON or the script changes.
- `ground_station/tests/test_packets.py` reads the JSON directly.

The spec stays the authority: a change to a vector is made in
[link_protocol.md](link_protocol.md#test-vectors) first, then in the JSON.

On Dec 3, with the Keep-alive added, the 16 C tests and 40 Python tests
passed. Seven deliberate bugs in the C Keep-alive code and ten in the Python
code each made a test fail; the four that first didn't led to new tests.
Adding `kepler-ground watch` brought the Python tests to 58, checked the same
way.

### Crypto test vectors

`tests/vectors/crypto_primitives.json` holds published test vectors for each
primitive the link uses, so Monocypher on the STM32 and `cryptography` on the
ground station are checked against the same answers:

| Primitive | Source |
| --------- | ------ |
| X25519 | RFC 7748 sections 5.2 and 6.1, including 1,000 iterations |
| Ed25519 | RFC 8032 section 7.1: TEST 1, 2, 3, 1024 and SHA(abc) |
| ChaCha20-Poly1305 | RFC 8439 section 2.8.2 and appendix A.5 |
| HMAC-SHA-512 | RFC 4231 test cases 1 to 4, 6 and 7 (5 truncates its output) |
| HKDF-SHA-512 | RFC 5869's inputs, with outputs from `cryptography` |

The vectors were copied out of the RFC texts by script, not by hand. No RFC
publishes HKDF vectors for SHA-512, so those only show that the two libraries
agree, which the key schedule needs.

- `tests/vectors/gen_c_crypto_vectors.py` turns the JSON into
  `build/test/gen/crypto_primitives_vectors.h` for
  `tests/unit/test_crypto_primitives.c`.
- `ground_station/tests/test_crypto_primitives.py` reads the JSON directly.
- Both sides also check that a flipped bit in a signature, ciphertext, tag or
  associated data is rejected, as are another key and the next nonce.

On Dec 5, the 14 C tests and 29 Python tests passed. Changing one byte of an
expected value in each of the seven sections made at least one test fail on
each side.

### Firmware crypto tests

Added Dec 7, with the firmware's crypto layer:

- `test_identity.c` (7 tests) signs with RFC 8032 TEST 1's key as the
  device key and must produce the RFC's signature, twice in a row. It checks
  TEST 2's signature against TEST 2's key as the ground station's, and
  rejects any flipped signature bit, a changed message and a signature by
  the device's own key. It also checks that the fixture's key bytes match
  `crypto_primitives.json`.
- `test_rng.c` (10 tests) scripts a fake RNG. Every error, whether a seed
  error, a clock error, a timeout or a repeated word, and whether on the
  first word or after good ones, must return the error, leave the whole
  buffer zero and restart the RNG once, without retrying.
- `ground_station/tests/test_key_header.py` (5 tests) runs
  `gen_key_header.py`: the header holds the keys' bytes, holds no seed
  without `--device-test-key`, is readable by its owner only, and a missing
  key file stops it.

### Handshake tests

`tests/vectors/link_handshake.json` holds one complete handshake: the Hello,
Hello reply and Finish, the traffic keys, and the key schedule's
intermediate values, which show where two implementations part ways. Every
key in it is a published test key: RFC 8032 TEST 1 and TEST 2 for the
identities, the same as `fixtures/link_keys.h`, and RFC 7748 section 6.1's
for the ephemeral keys.

`tests/vectors/gen_handshake_vectors.py` writes it from the ground
station's `handshake.py`, so it isn't a published vector, except its shared
secret, which is RFC 7748's. Run it by hand when the handshake changes, and
commit the result:

```bash
uv run --project ground_station python tests/vectors/gen_handshake_vectors.py
```

`gen_c_crypto_vectors.py` turns it into
`build/test/gen/link_handshake_vectors.h`.

- `tests/unit/test_link_handshake.c` (15 tests): the C code reproduces the
  Hello reply byte for byte, and accepts the Finish with the same keys. Any
  flipped bit in the Finish's signature or MAC is rejected and wipes the
  pending handshake. A replayed Finish, a recorded Finish after a new Hello,
  a low-order ephemeral key, another Suite and a wrong length are rejected,
  and a rejected Hello leaves the pending handshake as it was. The
  ephemeral secret is wiped either way. The command decoder discards Hello
  and Finish.
- `ground_station/tests/test_handshake.py` (19 tests): the Python code
  reproduces every value in the file, on both sides. The ground station
  rejects any flipped bit in the Hello reply, a reply to another Hello,
  another signature algorithm, a low-order key, and a man in the middle who
  answers with their own identity key. The STM32's twin rejects any flipped
  bit in the Finish, a replayed Finish and a Finish signed by another key.

On Dec 7 every test passed, the C code matching the Python vector at the
first run. Seven deliberate bugs in `link_handshake.c`, such as the wrong
label for a key, the wrong length for `TH2`, a missing low-order check and
a pending handshake not wiped, each made a C test fail. Of three in
`handshake.py`, a removed algorithm check went unnoticed, because the MAC
fails too; a test now checks the reason given.

### Secured packet tests

The `secured` list in `link_handshake.json` holds four packets under the
handshake vector's session keys: a Status and a Command acknowledgement
under `tm_key`, and a Set outputs and a Keep-alive under `tc_key`. The
Keep-alive's sequence number is 2^40 + 5, so all eight of its bytes count.
ChaCha20-Poly1305 has no randomness, so these are fixed bytes too.

- `tests/unit/test_link_secure.c` (14 tests) and
  `ground_station/tests/test_secure.py` (17 tests) both: wrap each plain
  packet to the vector's bytes and unwrap it back; refuse any flipped bit,
  the other direction's key, a plain packet, a replay and an older packet;
  accept a gap in the numbers; give 1,000 packets in a row 1,000 different
  numbers and ciphertexts; and never send number 2^64 - 1.
- `ground_station/tests/test_daemon.py` runs the daemon against a fake
  STM32 that does the real handshake with `handshake.Responder` and secures
  its packets with `secure.py`. Beyond the Slice 2 tests, now in a session:
  the Hello comes first and is sent again every 2 s until answered; no
  Keep-alive goes without a session; a fake signing with another identity
  key, as a man in the middle would, gets no session and `set` is refused;
  after the fake restarts, the daemon ends the session and runs a new
  handshake; and a plain, replayed or flipped Status is refused and
  counted.

### Hello tests

`app/src/link_hello.c` holds what `linkTask` does with a Hello before and
around the handshake: the length and suite check, the 500 ms gap, the
ephemeral secret from `rng_fill()`, then `hs_respond()`. `link.c` only
sends the reply and logs. Split out on Dec 11, so an RNG error in the
middle of a handshake can be tested without the board.

`tests/unit/test_link_hello.c` (11 tests) links it with the real `rng.c`,
`link_handshake.c` and `identity.c`, and fakes the two `rng_hw_*`
functions. The fake hands out the ephemeral secret from
`link_handshake.json`, low byte first as `rng.c` reads words, so a good run
must give the vector's Hello reply byte for byte, which it does. Or it fails
on a chosen read. The tests check that:

- each RNG error (seed, clock, timeout, and a stuck generator) stops the
  handshake: no reply written, nothing pending, the RNG restarted, and the
  result counted as a failed handshake;
- an error on the last of the eight words stops it too, so a partial
  secret is never used;
- a Finish after an RNG error is refused, as there's nothing pending;
- an RNG error leaves an earlier pending handshake as it was;
- the next Hello after an RNG error, once the gap is over, is answered;
- a Hello that failed at the RNG still starts the gap, and a Hello inside
  the gap reads nothing from the RNG;
- the gap works across the tick counter wrapping;
- a Hello of the wrong length or suite reads nothing from the RNG and starts
  no gap.

On Dec 9 every test passed, the C code matching the Python vectors at the
first run. The daemon tests take about 20 s, mostly waiting out the 1.5 s
and 2 s timers.

### Boot tests

`tests/vectors/boot_image.json` holds two signed images, an application and
a boot stage 2, made by `tools/boot/sign_image.py` with RFC 8032 TEST 1's key.
`tests/vectors/gen_boot_image_vectors.py` writes it, run by hand like the
handshake's generator. Both the C check and the Python signer are tested
against it, so neither can change the format alone.

`ground_station/tests/test_sign_image.py` (16 tests): the signer reproduces
both vectors byte for byte; the header's fields sit at the documented
offsets with the reserved bytes zero; the signature covers the header, so a
changed version fails it; a program filling the region exactly is signed;
and each program the bootloader would refuse is refused, as is the boot stage 2
load address for an application, a short key and a version over 32 bits.
From the command line it writes the vector's bytes, and stops without
writing an image when the key is missing ("run `make keys`") or the program
is bad.

The unit test Makefile builds the tests for `boot/` with rules of their own,
because that code isn't in `app/`.

`tests/unit/test_boot_image.c` (32 tests) checks `boot_image_check()` with the
real Monocypher, on images it signs itself with RFC 8032 TEST 1's key. Each
image sits in a buffer exactly the region's size, so AddressSanitizer fails any
read past it. A good image passes, including one filling the region exactly;
then each check fails on its own: erased or zeroed flash and a wrong magic,
header version or header size; a program one byte too big, a size that would
wrap, or one too small for its two vectors; another load address, as when boot
stage 2's rules meet a boot stage 2 image; another key, a missing signature, and
every third bit of the header, program and signature flipped in turn, which
takes about 2.5 s; and a signed image with a bad stack pointer or reset handler.
A raised version, a changed reserved byte and a shrunk size each fail the
signature, because the header is signed. The version passes at the minimum and
is too old below it, with its version still reported; raising the version to get
past the minimum fails the signature, which is checked first. Then the shared
vectors: both images pass, Monocypher derives the same public key from the
vector's seed, and re-signs the application image to the signing script's exact
signature.

`tests/unit/test_boot_counter.c` (11 tests) checks how the version
counter's records are read: erased flash is 0, the highest version wins
even when a lower one was written later, an erased record in the middle is
ignored, and zeroed flash, such as old code, reads as the highest counter.
The next record follows the last one written, never a gap before it, and a
used last record means the sector is full. The flash writes run only on the
board.

`tests/unit/test_boot_meta.c` (22 tests) checks the update metadata's
record: CRC-32 against the standard check value, the fields at their
documented offsets, every slot combination read back, and each field
refused on its own when wrong, even with a correct CRC. Every flipped bit
is refused. Two buffers stand in for the two copies: writes alternate
between them, and a write cut short at any of the 20 bytes leaves the
previous record as the newest.

`tests/unit/test_boot_flash.c` (9 tests) checks how an install finds the
internal flash sectors to erase: the sector starts match RM0385, every
sector holds its first and last byte, and a range one byte past a sector
needs the next. A small application needs only sector 5 and the whole
application region sectors 5 to 7. No range in the application region can
reach the stages or the counter, and empty ranges or ranges past the flash
are refused.

`tests/unit/test_boot_slot.c` (8 tests) checks how the slot LEDs match
images: the signature follows the header and the program, an image that
fills the application region exactly fits and one byte more doesn't, a
huge program size can't wrap the sum, and erased flash or a wrong magic,
header format or header size isn't an image. Any changed byte in the
header fields or the signature makes a different image.

`tests/unit/test_boot_update.c` (21 tests) checks the update rules: a
pending slot is installed before anything else, an unconfirmed trial rolls
back to the good slot but never to itself, and nothing is rolled back or
restored without a good slot. Each action changes the metadata as
documented, and reports a write only when something changed. A confirm
makes the trial slot good. Two tests follow a whole update boot by boot,
one that confirms and one that is rolled back.

`ground_station/tests/test_meta_tool.py` (35 tests) checks
`tools/boot/meta.py` against the C record: the same bytes at the same
offsets, every slot combination read back, every flipped bit and an unknown
slot refused, the same choice of copy, and a load file that leaves copy 2
erased.

`tests/unit/test_boot_vectors.c` (8 tests) checks `boot_vectors_ok()`: a
linked program passes; erased or zeroed flash fails; the stack pointer must
be word-aligned and in RAM; and the reset handler must have the Thumb bit
and lie inside the program, past the first two words, without wrapping at
the top of the address space.

## Compiler and linker settings

Set in [`mk/common.mk`](../mk/common.mk) and [`app/Makefile`](../app/Makefile).
They match the generated Makefile's, with the additions marked **Added**.

| Setting | Value | Notes |
| ------- | ----- | ----- |
| CPU and FPU | `-mcpu=cortex-m7 -mthumb -mfpu=fpv5-sp-d16 -mfloat-abi=hard` | From CubeMX. The FPU is single precision only, so `double` maths runs in software |
| Defines | `USE_HAL_DRIVER`, `STM32F746xx` | From CubeMX |
| SystemView switch | `-DFW_SYSVIEW=1` | **Added**, in `app/Makefile`'s `FW_DEFS`, for every file. `make FW_SYSVIEW=0` turns tracing off |
| MPU test switch | `-DMPU_TEST=0` | **Added**, in `FW_DEFS`. `make MPU_TEST=n` builds violation test n; 0 builds none |
| Watchdog test switch | `-DWATCHDOG_TEST=0` | **Added**, in `FW_DEFS`. `make WATCHDOG_TEST=n` hangs one thread 20 s after boot; 0 builds none |
| CAN smoke test switch | `-DCAN_SMOKE=0` | **Added**, in `FW_DEFS`. `make CAN_SMOKE=1` runs the smoke test in `canOpenTask`; 0 builds none |
| ATECC608 probe switch | `-DATECC_PROBE=0` | **Added**, in `FW_DEFS`. `make ATECC_PROBE=1` runs the read-only probe once in `canOpenTask`; 0 builds none |
| Test identity key switch | `-DLINK_TEST_KEY=1` | **Added**, in `FW_DEFS`. 1 builds in the software test key; `make LINK_TEST_KEY=0` leaves it out. See [Link keys](#link-keys) |
| Optimization | `-Og` | `FW_OPT`; same as CubeMX's default. The bootloader stages use `-O2`; see [Bootloader stages](#bootloader-stages) |
| Debug info | `-g -gdwarf-2` | When `FW_DEBUG=1`, the default |
| Warnings | `-Wall` everywhere; also `-Wextra` for `app/` | **Added.** The HAL, lwIP and SEGGER code give many `-Wextra` warnings, which would hide ours |
| C standard | `-std=gnu17` | **Added.** It's GCC 13's default, so nothing changes; it just stays fixed |
| `__FILE__` paths | `-fmacro-prefix-map` | **Added.** CubeMX files show as `LWIP/Target/...`, ours as `app/src/...` |
| Dead code removal | `-fdata-sections -ffunction-sections`, `--gc-sections` | Unused functions and data are dropped at link time |
| C library | newlib-nano (`-specs=nano.specs`), `-lc -lm -lnosys` | From CubeMX |
| Linker script | `build/<program>/<program>.ld` | **Changed:** CubeMX's `STM32F746xx_FLASH.ld` with the FLASH region moved; see [Bootloader stages](#bootloader-stages) |
| Vector table | `-DUSER_VECT_TAB_ADDRESS -DVECT_TAB_OFFSET=...` | **Added** for boot stage 2 and the application, so CubeMX's `SystemInit` sets `VTOR` to their own table |
| Memory report | `-Wl,--print-memory-usage` | Printed on every link |
| Compiler path | `arm-none-eabi-gcc` from `PATH`, or `make GCC_PATH=...` | As in the generated Makefile |

**Object files mirror the source tree** under `build/app/obj/`, and keep the
source extension: `Core/Src/main.c` becomes `.../Core/Src/main.c.o`. The
generated Makefile puts every object in one folder, so two files with the same
name would collide. None do today, but our code and the vendored code make it
more likely.

**Dependencies:** `-MMD -MP` writes a `.d` file next to each object, so a
changed header rebuilds the files that include it. A changed makefile,
including the generated one, rebuilds everything.

**Firmware version:** `app/Makefile` runs `git describe --tags --always
--dirty` on every build and writes the result to `build/app/gen/fw_version.h`,
but only replaces the file when the version changed. So a new commit rebuilds
just `trace.c`, which includes it, and an unchanged version rebuilds nothing.
SystemView shows the version in the application name. A build from
uncommitted changes ends in `-dirty`.

**Settings on the command line, such as `FW_SYSVIEW=0` or `CAN_SMOKE=1`,
rebuild everything when they change.** Make only notices changed files, so
`mk/common.mk` writes the shared compiler flags to `build/app/build_flags.txt`,
and only replaces that file when the flags differ. Every object depends on it.
Before Dec 2 this was missing, and `make CAN_SMOKE=1` after a default build
did nothing. There's still one build folder, so switching settings back and
forth rebuilds each time.

### Link keys

`app/Makefile` runs `tools/keys/gen_key_header.py`, standard library only,
to write the keys from `keys/` into `build/app/gen/link_keys.h`, which only
`app/src/identity.c` includes:

- **Always:** the ground station's public key, `keys/ground.pub`, which the
  firmware pins.
- **With `LINK_TEST_KEY=1`, the default until Slice 8:** the STM32's private
  test seed, `keys/device_test.seed`. With `LINK_TEST_KEY=0` the seed isn't
  written into the header at all, so it can't reach the image, and
  `identity.c` refuses to compile if the header and the switch disagree.

The header is rebuilt when a key file or the flags change, and is readable
by its owner only, like the seed file. If a key file is missing, the build
stops with "run `make keys`".

Checked on Dec 7 by searching the `.bin` for the seed's 32 bytes: found once
in the default build, absent with `LINK_TEST_KEY=0`. The ground station's
public key isn't in the image yet either, because nothing calls
`identity_ground_verify()` until the handshake, so `--gc-sections` drops it.

### Monocypher in the firmware

`app/Makefile` builds `monocypher.c` and `optional/monocypher-ed25519.c`
with the rest of the firmware, at the same `-Og` and with `-Wall` only, like
the other vendored code. They compile without warnings. `--gc-sections`
keeps only the functions used, about 15.8 KB of flash on Dec 7 with X25519
and Ed25519 signing in use. The handshake will add more.

Stack: by `-fstack-usage`, Monocypher's largest frames on the paths the
link uses are `crypto_eddsa_check_equation` (1,232 bytes, in signature
checks) and `ge_scalarmult_base` (432 bytes, in key generation and
signing). Adding up the frames along the deepest chain gives roughly 2 KB,
an estimate, and `linkTask` had 7.2 KB free
before the crypto (Dec 3). The startup crypto check in `linkTask` runs these
paths once, so the stack log line shows the real figure.

The linker script gives the application two regions:

| Region | Start | Size | Holds |
| ------ | ----- | ---- | ----- |
| `FLASH` | `0x08040200` | 785,856 B | Code and constants, after the image header |
| `RAM` | `0x20000000` | 320 KB | Data, the FreeRTOS heap and the main stack |

### Build outputs

In `build/app/`, which `.gitignore` excludes:

| File | What it is | Used by |
| ---- | ---------- | ------- |
| `kepler_demo_app.elf` | Program with debug symbols | Ozone, `make size`, GDB |
| `kepler_demo_app.hex` | Intel HEX image, with addresses, unsigned | Nothing since Dec 12; boot stage 2 will refuse it |
| `kepler_demo_app.bin` | Raw image, no addresses | The signing script |
| `kepler_demo_app_signed.bin`, `.hex` | The signed image; see [Signing](#signing) | `tools/debug/flash_app.jlink`, later TFTP updates |
| `kepler_demo_app.map` | Linker map: where every symbol went | Checking memory placement |
| `obj/` | Objects and dependency files | `make` itself |

### Memory use

Printed at the end of every build. On Nov 27:

| Region | With SystemView | Without (`FW_SYSVIEW=0`) | Size |
| ------ | --------------- | ------------------------ | ---- |
| RAM | 82,736 B (25%) | 72,872 B (22%) | 320 KB |
| FLASH | 82,640 B (8%) | 75,124 B (7%) | 1 MB |

SystemView's 9.9 KB of RAM is mostly its 8 KB event buffer.

lwIP's heap isn't counted in RAM. `LWIP_RAM_HEAP_POINTER` fixes it at
`0x20048000` instead of letting the linker place it. See [Memory
placement](peripheral_ETH.md#memory-placement).

## CubeMX regeneration

Generate Code in CubeMX rewrites the `Makefile` and every generated source file.

- **The generated `Makefile` has no `USER CODE` blocks,** so any edit to it is
  lost. Our makefiles are where build changes go.
- **Source files keep their `USER CODE` blocks,** because the `.ioc` has
  `ProjectManager.KeepUserCode=true`. Code outside the blocks is overwritten.
- **`ProjectManager.DeletePrevious=true`** deletes generated files that CubeMX
  no longer generates, for example if a middleware is turned off. It doesn't
  touch our folders.

## Tools

| Tool | Version | From | Used for |
| ---- | ------- | ---- | -------- |
| `arm-none-eabi-gcc` | 13.2.1 | Ubuntu apt, `gcc-arm-none-eabi` | Compiling and linking |
| GNU Make | 4.3 | Ubuntu apt | Running the makefiles |
| STM32CubeMX | 6.18.1 | ST | Generating the HAL code and the Makefile we read |
| J-Link software | V978 | SEGGER | Flashing (`JLinkExe`), RTT viewer, GDB server |
| Ozone | V350a | SEGGER | Debugging |
| SystemView | V410b | SEGGER | Recording and viewing traces |
| SEGGER RTT source | V8.58.0 | SEGGER on GitHub | SystemView's transport; submodule at `vendors/segger/rtt/` |
| SEGGER SystemView source | V4.10 | SEGGER on GitHub | Tracing and logging; submodule at `vendors/segger/systemview/` |
| `gcc` (host) | 13.3.0 | Ubuntu apt | Building the unit tests |
| Unity | v2.7.0 | ThrowTheSwitch on GitHub | Unit test framework; submodule at `vendors/throwtheswitch/unity/` |
| Python | 3.11 or later | Ubuntu apt; Raspberry Pi OS | The ground station, and generating the C test vectors |
| uv | 0.13.12 | Astral; installed in `~/.local/bin` | The ground station's environment: `ground_station/.venv`, pinned by `ground_station/uv.lock` |
| pytest | 9.2.0 | PyPI, through uv (pinned in `uv.lock`) | The ground station's tests |

`tools/embedded_dev_tooling/toolchain.sh` installs and checks these versions,
and `configs/stm32.conf` lists them. See its
[README](../tools/embedded_dev_tooling/README.md). The SEGGER tools and CubeMX
are linked into `~/.embedded-tools/bin`, which `~/.bashrc` adds to `PATH`.

The board's on-board ST-LINK has been reflashed with J-Link firmware, so use
the SEGGER tools, not ST's.

## Planned

- **A release build:** `FW_DEBUG=0`, `FW_SYSVIEW=0` and higher optimization,
  without the test key or debug paths. `RELEASE=1` already refuses an
  untagged or dirty build; these join it. See [Image
  versions](#image-versions).
- **A firmware build in CI** (Slice 3).

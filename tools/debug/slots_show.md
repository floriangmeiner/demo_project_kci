# Reading `slots.sh show`

`tools/debug/slots.sh show` prints three parts: a plain-language summary of
the board state, the images in internal flash and in each QSPI slot, and
the raw update metadata that the summary is worked out from. This page
describes every field in all three. For the commands themselves, see
[`slots.sh`](README.md#slotssh).

An example, from the board on Dec 14, 2026, after a development build of
`v0.0.1` was flashed straight to internal flash, with the slots still
holding images signed before the build ID was added:

```
Board state
  Running:           version 0.0.1, not from a slot (flashed straight to internal flash)
  Version counter:   0.0.1, the lowest version boot stage 2 accepts
  Good slot:         none: nothing to roll back or restore to
  Pending:           nothing
  On trial:          nothing
  Boot stage 2 now:  checks and runs the image in internal flash as it is
  If it's refused:   stops with the LEDs alternating: there is no good slot

Images
  Image           At          Version   Build          Image size   Role
  -----           --          -------   -----          ----------   ----
  Internal flash  0x08040000  0.0.1     f09515e-dirty  134,800 B    running, not from a slot
  QSPI Slot A     0x90000000  0.0.3     none           134,236 B
  QSPI Slot B     0x90100000  0.0.4     none           134,236 B

Metadata records (raw)
  Record at   Sequence  Good  Pending  Trial
  ---------   --------  ----  -------  -----
  0x90200000  1         none  none     none   <- current
  0x90210000  not valid
```

Read the board state first. The other two parts are the detail behind it.

## When the values are read

`show` reads the board in two J-Link sessions:

1. Without a reset, it reads the start of the image header in internal
   flash, and the version counter's sector. Internal flash can be read
   while the application runs. The header says where the image's signature
   is, which the second session needs.
2. It resets the board and stops it in boot stage 2 at `boot_meta_load()`,
   before boot stage 2 reads or writes the metadata or installs anything.
   Then it reads both metadata records, each slot's image header, and the
   signatures of the internal image and of each slot.

So everything shows the state at that reset, before boot stage 2 acts on
it. `Running` is the image that was running when you typed `show`. After
the read the board runs on, and boot stage 2 does what `Boot stage 2 now`
says. A second `show` then shows the result.

## Where things are

All addresses are CPU addresses, the ones the J-Link's `mem32` and
`savebin` take. The 16 MB QSPI flash is mapped at `0x90000000`, so a QSPI
address is `0x90000000` plus the offset in `mk/layout.mk`.

```
Address       Layout name    What                     Size
0x08018000    COUNTER_START  Version counter          32 KB sector
0x08040000    APP_IMAGE      Application image        768 KB
0x90000000    QSPI_SLOT_A    QSPI Slot A              1 MB
0x90100000    QSPI_SLOT_B    QSPI Slot B              1 MB
0x90200000    QSPI_META_1    Metadata record 1        64 KB sector
0x90210000    QSPI_META_2    Metadata record 2        64 KB sector
0x90220000                   Unused                   about 13.9 MB
0x90FF0000                   QSPI self-test sector    64 KB, QSPI_TEST=1 only
```

`slots.sh meta`'s output and the J-Link scripts give QSPI addresses the
same way.

## The board state

One line per question, in this order. All of it comes from the metadata
record boot stage 2 uses, the one marked `<- current` in the raw records,
and from comparing the internal image with the slots.

| Line | Question it answers |
| ---- | ------------------- |
| Running | What's in internal flash, and which slot it came from |
| Version counter | The lowest version boot stage 2 accepts |
| Metadata | Only when neither record is valid: says no slot is in use |
| Good slot | Which slot boot stage 2 falls back to |
| Pending | Which slot is waiting to be installed |
| On trial | Which installed slot hasn't been confirmed yet |
| Boot stage 2 now | What boot stage 2 does as soon as `show` lets the board run on |
| If it's refused | Only when boot stage 2 installs nothing: what happens if the internal image fails its checks |

A slot is named with the version its header 1gives, such as `B (version
0.0.4)`, or with `erased` or `no image` in the brackets if it holds no
image. Versions read MAJOR.MINOR.PATCH, from the `vX.Y.Z` tag the image was
built from; see [Image
versions](../../documentation/build_system.md#image-versions).

### Running

| Text | Meaning |
| ---- | ------- |
| `version 0.0.4, the image in slot B` | Internal flash holds the same image as slot B. The LEDs show red |
| `version 0.0.4, the image in slot A` | The same, for slot A. The LEDs show green |
| `version 0.0.4, not from a slot (flashed straight to internal flash)` | The image matches neither slot, as after `make flash`. Both LEDs are on |
| `no valid image in internal flash` | Internal flash holds no signed image header |

An image is in a slot when its header and its 64-byte signature are the
same as the slot's. That's the test the application makes for the slot
LEDs, in `boot_slot_running()`. Two builds of the same version have
different signatures, so a rebuild flashed with `make flash` shows as not
from a slot, even if a slot holds the same version.

`Running` gives what the header says, the way the images table does. It
doesn't say whether boot stage 2 accepts the image: `If it's refused` covers
that.

### Version counter

The highest version written to the version counter's records in internal
flash sector 3, as `boot_counter_value()` works it out, or `0.0.0` when the
sector is erased.

Boot stage 2 refuses an image below the counter, in internal flash or in a
slot. So compare it with the versions in the Images table: an image below
it can't run, and a slot below it can't be installed or restored.

Boot stage 2 raises the counter to the version it starts, when that's
higher, unless a slot is on trial: then it waits until the application has
confirmed it. So `make flash` of a higher version raises it at once, and an
installed update on the boot after its confirm. See
[`counter_reset.jlink`](README.md#counter_resetjlink) to lower it again.

### Good slot, Pending and On trial

These are the Good, Pending and Trial fields of the current record, in
words:

| Line | Text when set | Text when none |
| ---- | ------------- | -------------- |
| Good slot | `B (version 0.0.4), the fallback for a rollback or restore` | `none: nothing to roll back or restore to` |
| Pending | `B (version 0.0.4), to be installed` | `nothing` |
| On trial | `B (version 0.0.4), waiting for the application to confirm it` | `nothing` |

The application confirms a trial 5 seconds after it starts, which turns the
trial slot into the good slot. A reset sooner, including any `slots.sh`
command, counts as not confirmed. See [The confirm
step](../../documentation/system_boot.md#the-confirm-step).

### Boot stage 2 now

The first thing boot stage 2 does with the record, as `boot_update_first()`
decides it:

| Text | When |
| ---- | ---- |
| `installs slot B (version 0.0.4) and puts it on trial` | A slot is pending |
| `rolls back: installs slot A (version 0.0.3) over the unconfirmed slot B` | Nothing is pending, a slot is on trial, and a different slot is good |
| `checks and runs the image in internal flash as it is` | Anything else, including no valid record |

An install or a rollback still checks the slot's image first, version
included. If the slot is refused, boot stage 2 keeps the image in internal
flash. See [What boot stage 2 does at each
boot](../../documentation/system_boot.md#what-boot-stage-2-does-at-each-boot).

### If it's refused

Shown only after `checks and runs the image in internal flash as it is`.
Boot stage 2 refuses the internal image if its signature is wrong, or if
its version is below the `Version counter`, as with `make flash` of an
older build:

| Text | Meaning |
| ---- | ------- |
| `restores slot B (version 0.0.4)` | Boot stage 2 installs the good slot over internal flash and runs that. The LEDs then show the good slot's colour |
| `stops with the LEDs alternating: there is no good slot` | Nothing to restore: boot stage 2 stops |

The board state doesn't check the internal image itself, so this line
says what would happen, not whether it will.

## The images table

The title says which kind of table it is:

| Title | Printed by | What was read |
| ----- | ---------- | ------------- |
| `Images` | `show` | The header fields and the signature of each image |
| `Images (signatures checked against keys/)` | `show --verify` | The whole internal image, and both whole slots, 1 MB each |

One row per place an image can be:

| Column | Meaning | Where it comes from |
| ------ | ------- | ------------------- |
| Image | `Internal flash`, where the application runs from, or `QSPI Slot A` or `QSPI Slot B`, where images wait to be installed | Fixed: the three places |
| At | Where the image starts: its header | `APP_IMAGE`, `QSPI_SLOT_A` and `QSPI_SLOT_B` in `mk/layout.mk` |
| Version | The version the image was signed as, as MAJOR.MINOR.PATCH: the latest `vX.Y.Z` tag when it was built, or `APP_VERSION` | Header bytes 12 to 15, packed as `X << 24 \| Y << 16 \| Z` |
| Build | The commit it was built from, as a short hash, with `-dirty` if the tree had changes Git didn't have. `none` for an image signed before the build ID was added, header format 1 | Header bytes 20 to 43 |
| Image size | The whole signed image: the 512-byte header, the program and the 64-byte signature | 512 + the program size in header bytes 8 to 11 + 64 |
| Signature | Only with `--verify`: the public keys in `keys/` the signature is valid with | Checked on the PC; see below |
| Role | What the image is doing | See below |

The header fields are little-endian, as `tools/boot/sign_image.py` writes
them. The full header format is in [The signed
images](../../documentation/system_memory.md#the-signed-images).

### Role

For `Internal flash`, the image that runs:

| Text | Meaning |
| ---- | ------- |
| `running, copy of QSPI Slot B` | The same image as slot B: installed or restored from it. The LEDs show red, or green for slot A |
| `running, not from a slot` | The same image as neither slot, as after `make flash`. Both LEDs are on |

For a slot, a comma-separated list, empty when the slot has none of these:

| Text | Meaning |
| ---- | ------- |
| `good` | It's the Good slot in the current record |
| `pending` | It's the Pending slot |
| `on trial` | It's the Trial slot |
| `in internal flash` | Internal flash holds the same image |

### When there is no image

The Version column reads one of these instead, and Build, Image size and
Role are empty:

| Text | Meaning |
| ---- | ------- |
| `erased` | All 44 header bytes read `FF`: never written, or erased |
| `no image` | The bytes aren't a signed image header: the first 4 aren't `KPLR`, the header format isn't 1 or 2, or the header size isn't 512 |

### What the version doesn't tell you

The version, build and size are only what the header says. Without
`--verify`, nothing checks that the rest of the image matches: an image
with a changed byte still shows its version. Boot stage 2 checks each image
fully before it installs it.

### The Signature column

`--verify` checks each image's Ed25519 signature on the PC, over the header
and the program, as boot stage 2 does. It tries every 32-byte `.pub` file in
`keys/`, because the header doesn't say which key signed the image.

| Text | Meaning |
| ---- | ------- |
| `valid: boot_test.pub` | The signature checks out with that public key. Several names, separated by commas, would mean several keys match, which only happens if the same key is in two files |
| `not valid with any key in keys/` | No key in `keys/` matches: the image was changed after signing, was cut short, or was signed with a key whose `.pub` isn't in `keys/` |

A row with no image has no Signature, because there is nothing to check.

A valid signature doesn't mean boot stage 2 will accept the image. Boot
stage 2 also checks the version against the version counter, and the load
address and the vector table. `--verify` checks only the signature.

## The raw metadata records

The update metadata is one 20-byte record, written twice, each copy in its
own 64 KB sector. Boot stage 2 writes the copy that isn't the newest, so a
power cut during a write leaves the other one intact. The record format is
in [The update
metadata](../../documentation/system_memory.md#the-update-metadata).

The board state is worked out from these. They're shown for checking it,
and for `slots.sh meta`, which writes them directly.

One row per copy:

| Column | Meaning | Where it comes from |
| ------ | ------- | ------------------- |
| Record at | Where the copy is | `QSPI_META_1` and `QSPI_META_2` in `mk/layout.mk`, plus `0x90000000` |
| Sequence | A write counter: each write is one higher than the newest valid copy before it. It only says which copy is newer | Record bytes 8 to 11 |
| Good | The slot holding the last image the application confirmed: the fallback for a rollback or a restore | Record byte 12 |
| Pending | A slot waiting for boot stage 2 to install it at the next boot | Record byte 13 |
| Trial | A slot boot stage 2 installed that the application hasn't confirmed yet | Record byte 14 |
| (mark) | `<- current` on the copy boot stage 2 uses, `(previous)` on the other valid one | Worked out by `meta.py`: the higher Sequence, or copy 1 if they're equal |

The slot fields read `A`, `B` or `none`. In the record they're `0`, `1` and
`FF`; `FF` is also what erased flash reads.

The Sequence has nothing to do with the version counter, which is the lowest
application version boot stage 2 accepts and lives in internal flash sector
3. See [`counter_reset.jlink`](README.md#counter_resetjlink).

Only the copy marked `<- current` matters. The `(previous)` copy is the
record before, kept only in case a write is cut short, so ignore it. In the
example, the previous record at `0x90210000` (Sequence 2) still shows slot
B on trial, from before the confirm that the current record at
`0x90200000` (Sequence 3) records.

### When a copy is `not valid`

A copy's row ends after `Record at` with `not valid` when boot stage 2 would
ignore it. That's normal for one copy:

- `slots.sh meta` writes copy 1 and erases copy 2, so copy 2 reads `not
  valid` until boot stage 2 next writes.
- A copy that was being written when the power was cut fails its CRC.

A copy is valid only if all of these are right: the magic `KPMD`, format 1,
size 20, the reserved byte 0, each slot field `0`, `1` or `FF`, and the
CRC-32 over the first 16 bytes.

If neither copy is valid, as on a new board, the board state says
`Metadata: no valid record, so no slot is in use`, and boot stage 2 runs
what internal flash holds, if it passes its checks.

## Reading Good, Pending and Trial together

The board state spells these out, but this is the whole set. See [What boot
stage 2 does at each
boot](../../documentation/system_boot.md#what-boot-stage-2-does-at-each-boot):

| Good | Pending | Trial | State | At the next boot |
| ---- | ------- | ----- | ----- | ---------------- |
| none | none | none | Nothing in use, as on a new board | Runs internal flash as it is |
| A | none | none | Settled: A is confirmed | Runs internal flash; restores A if that copy is refused |
| A | B | none | An update in B is waiting | Installs B and puts it on trial |
| A | none | B | B is installed but not confirmed | Rolls back to A: B didn't confirm before this reset |
| none | none | B | B is on trial with no fallback | Runs internal flash as it is: there is no good slot to roll back to |
| A | none | A | Inconsistent: the good slot on trial | Runs internal flash; the application's confirm clears the trial |

# Reading `slots.sh show`

`tools/debug/slots.sh show` prints two tables: what each QSPI slot holds, and
the update metadata that tells boot stage 2 what to do with the slots. This
page describes every field in both. For the commands themselves, see
[`slots.sh`](README.md#slotssh).

An example, from the board on Dec 14, 2026, with `show --verify`:

```
Slot images in QSPI flash (signatures checked against keys/)
Slot  At        Version  Image size   Load address  Signature
----  --        -------  ----------   ------------  ---------
A     0x000000  3        133,904 B    0x08040200    valid: boot_test.pub
B     0x100000  4        132,040 B    0x08040200    valid: boot_test.pub

Update metadata in QSPI flash
Record at  Sequence  Good  Pending  Trial
---------  --------  ----  -------  -----
0x200000   12        A     none     none
0x210000   11        A     none     B
Boot stage 2 uses: the record at 0x200000
```

## When the values are read

`show` resets the board and stops it in boot stage 2 at `boot_meta_load()`,
before boot stage 2 reads or writes the metadata, then reads the flash. So
both tables show the state at that reset, before boot stage 2 acts on it.
After the read the board runs on, and boot stage 2 acts as usual: a pending
slot is installed, and an unconfirmed trial is rolled back. A second `show`
then shows the result.

## Where things are in QSPI flash

All addresses in both tables are offsets from the start of the 16 MB QSPI
flash, as in `mk/layout.mk`. The CPU and the J-Link see offset 0 at
`0x90000000`.

```
QSPI offset   What                   Size
0x000000      Slot A                 1 MB
0x100000      Slot B                 1 MB
0x200000      Metadata record 1      64 KB sector
0x210000      Metadata record 2      64 KB sector
0x220000      Unused                 about 13.9 MB
0xFF0000      QSPI self-test sector  64 KB, only with QSPI_TEST=1
```

## The slot table

The title says which kind of table it is:

| Title | Printed by | What was read |
| ----- | ---------- | ------------- |
| `Slot images in QSPI flash (headers only, signatures not checked)` | `show` | The first 20 bytes of each slot |
| `Slot images in QSPI flash (signatures checked against keys/)` | `show --verify` | Both whole slots, 1 MB each |

One row per slot:

| Column | Meaning | Where it comes from |
| ------ | ------- | ------------------- |
| Slot | `A` or `B` | Fixed: the two slots |
| At | Where the slot starts in QSPI flash | `QSPI_SLOT_A` and `QSPI_SLOT_B` in `mk/layout.mk` |
| Version | The version the image was signed as: `APP_VERSION` when it was built | Header bytes 12 to 15 |
| Image size | The whole signed image: the 512-byte header, the program and the 64-byte signature | 512 + the program size in header bytes 8 to 11 + 64 |
| Load address | Where the program is linked to run: `0x08040200` for the application, just after its header in internal flash | Header bytes 16 to 19 |
| Signature | Only with `--verify`: the public keys in `keys/` the signature is valid with | Checked on the PC; see below |

The header fields are little-endian, as `tools/boot/sign_image.py` writes
them. The full header format is in [The signed
images](../../documentation/system_memory.md#the-signed-images).

### When a slot has no image

A slot's row ends after `At` with one of these instead of the columns:

| Text | Meaning |
| ---- | ------- |
| `erased` | All 20 bytes read `FF`: the slot was never written, or was erased |
| `no image` | The bytes aren't a signed image header: the first 4 aren't `KPLR`, the header format isn't 1, or the header size isn't 512 |

### What the version doesn't tell you

The version, size and load address are only what the header says. Without
`--verify`, nothing checks that the rest of the image matches: an image with
a changed byte still shows its version. Boot stage 2 checks each image fully
before it installs it.

### The Signature column

`--verify` checks each slot's Ed25519 signature on the PC, over the header
and the program, as boot stage 2 does. It tries every 32-byte `.pub` file in
`keys/`, because the header doesn't say which key signed the image.

| Text | Meaning |
| ---- | ------- |
| `valid: boot_test.pub` | The signature checks out with that public key. Several names, separated by commas, would mean several keys match, which only happens if the same key is in two files |
| `not valid with any key in keys/` | No key in `keys/` matches: the image was changed after signing, was cut short, or was signed with a key whose `.pub` isn't in `keys/` |

A slot shown as `erased` or `no image` has no Signature, because there is
nothing to check.

A valid signature doesn't mean boot stage 2 will accept the image. Boot
stage 2 also checks the version against the version counter, and the load
address and the vector table. `--verify` checks only the signature.

## The metadata table

The update metadata is one 20-byte record, written twice, each copy in its
own 64 KB sector. Boot stage 2 writes the copy that isn't the newest, so a
power cut during a write leaves the other one intact. The record format is
in [The update
metadata](../../documentation/system_memory.md#the-update-metadata).

One row per copy:

| Column | Meaning | Where it comes from |
| ------ | ------- | ------------------- |
| Record at | Where the copy is in QSPI flash | `QSPI_META_1` and `QSPI_META_2` in `mk/layout.mk` |
| Sequence | A write counter: each write is one higher than the newest valid copy before it. It only says which copy is newer | Record bytes 8 to 11 |
| Good | The slot holding the last image the application confirmed: the fallback for a rollback or a restore | Record byte 12 |
| Pending | A slot waiting for boot stage 2 to install it at the next boot | Record byte 13 |
| Trial | A slot boot stage 2 installed that the application hasn't confirmed yet | Record byte 14 |

The slot fields read `A`, `B` or `none`. In the record they're `0`, `1` and
`FF`; `FF` is also what erased flash reads.

The Sequence has nothing to do with the version counter, which is the lowest
application version boot stage 2 accepts and lives in internal flash sector
3. See [`counter_reset.jlink`](README.md#counter_resetjlink).

### When a copy is `not valid`

A copy's row ends after `Record at` with `not valid` when boot stage 2 would
ignore it. That's normal for one copy:

- `slots.sh meta` writes copy 1 and erases copy 2, so copy 2 reads `not
  valid` until boot stage 2 next writes.
- A copy that was being written when the power was cut fails its CRC.

A copy is valid only if all of these are right: the magic `KPMD`, format 1,
size 20, the reserved byte 0, each slot field `0`, `1` or `FF`, and the
CRC-32 over the first 16 bytes.

### The last line

| Text | Meaning |
| ---- | ------- |
| `Boot stage 2 uses: the record at 0x…` | The valid copy with the higher Sequence, or copy 1 if they're equal. That's the state boot stage 2 acts on |
| `Boot stage 2 uses: neither, so no slot is in use` | No valid copy, as on a new board. Boot stage 2 runs what internal flash holds, if it passes its checks |

Only the copy boot stage 2 uses matters. The other one is the record before
it: in the example, the record at `0x210000` (Sequence 11) still shows slot
B on trial, from before the rollback that the record at `0x200000`
(Sequence 12) records.

## Reading Good, Pending and Trial together

What the copy boot stage 2 uses means at the next boot. See [What boot stage
2 does at each
boot](../../documentation/system_boot.md#what-boot-stage-2-does-at-each-boot):

| Good | Pending | Trial | State | At the next boot |
| ---- | ------- | ----- | ----- | ---------------- |
| none | none | none | Nothing in use, as on a new board | Runs internal flash as it is |
| A | none | none | Settled: A is confirmed and running | Runs internal flash; restores A if that copy is refused |
| A | B | none | An update in B is waiting | Installs B and puts it on trial |
| A | none | B | B is installed but not confirmed | Rolls back to A: B didn't confirm before this reset |
| none | none | B | B is on trial with no fallback | Runs internal flash as it is: there is no good slot to roll back to |
| A | none | A | Inconsistent: the good slot on trial | Runs internal flash; the application's confirm clears the trial |

The application confirms a trial 5 seconds after it starts, which turns the
Trial slot into the Good slot. A reset sooner, including any `slots.sh`
command, counts as not confirmed. See [The confirm
step](../../documentation/system_boot.md#the-confirm-step).

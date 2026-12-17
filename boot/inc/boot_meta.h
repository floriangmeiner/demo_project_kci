/*
 * boot_meta.h: the update metadata in QSPI flash, which records which slot
 * holds the last good application, and whether an update is pending or on
 * trial.
 *
 * Two copies, each at the start of its own 64 KB sector (QSPI_META_1 and
 * QSPI_META_2 in mk/layout.mk). Every write goes to the copy that isn't the
 * newest valid one, with a sequence number one higher, so a power cut
 * during a write can only damage the copy being written. Reading takes the
 * valid copy with the higher sequence number. The 32-bit sequence can't
 * wrap in practice: each write erases a sector, rated for 100,000 erases.
 *
 * A record is BOOT_META_SIZE bytes, little-endian:
 *
 *   offset  size  field
 *        0     4  magic, "KPMD"
 *        4     2  format, 1
 *        6     2  size, 20
 *        8     4  sequence
 *       12     1  good slot: the last confirmed image
 *       13     1  pending slot: written, waiting for boot stage 2 to install it
 *       14     1  trial slot: installed, waiting for the application to
 *                 confirm it
 *       15     1  reserved, 0
 *       16     4  CRC-32 (IEEE) of bytes 0 to 15
 *
 * A slot field is BOOT_SLOT_A, BOOT_SLOT_B or BOOT_SLOT_NONE. NONE is 0xFF,
 * which is what erased flash reads as.
 *
 * QSPI isn't protected, so the metadata is only a hint: whatever it says,
 * boot stage 2 still checks an image's signature and version before running it.
 * See documentation/system_boot.md#updates-and-recovery.
 *
 * The encoding and the choice between copies are plain C, for the host unit
 * tests; boot_meta_flash.c reads and writes the copies on the board.
 */
#ifndef BOOT_META_H
#define BOOT_META_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BOOT_META_SIZE   20u
#define BOOT_META_MAGIC  0x444D504Bu  /* "KPMD" read as a little-endian word */
#define BOOT_META_FORMAT 1u

#define BOOT_SLOT_A    0u
#define BOOT_SLOT_B    1u
#define BOOT_SLOT_NONE 0xFFu

typedef struct {
  uint32_t sequence;
  uint8_t good_slot;
  uint8_t pending_slot;
  uint8_t trial_slot;
} boot_meta_t;

/* --- Plain C, for the host unit tests too --- */

/* CRC-32 as in zlib and Ethernet: reflected, polynomial 0xEDB88320,
 * starting and ending with all bits inverted */
uint32_t boot_crc32(const uint8_t *data, size_t length);

/* No slots in use: what a board with no valid copy starts from */
void boot_meta_default(boot_meta_t *meta);

void boot_meta_encode(const boot_meta_t *meta, uint8_t out[BOOT_META_SIZE]);

/* Checks the magic, format, size, reserved byte, CRC and each slot field.
 * Fills meta only if the record is valid. */
bool boot_meta_decode(const uint8_t in[BOOT_META_SIZE], boot_meta_t *meta);

/* Which copy to read: 0 or 1, the valid one with the higher sequence
 * number, or -1 if neither is valid. Copy 0 wins a tie. */
int boot_meta_newest(const bool valid[2], const boot_meta_t copies[2]);

/* Which copy the next write goes to: the one boot_meta_newest() didn't
 * choose, or copy 0 when neither is valid */
int boot_meta_write_target(int newest);

/* --- On the board, through boot_qspi.c (boot_meta_flash.c) --- */

typedef enum {
  BOOT_META_OK = 0,
  BOOT_META_EMPTY,        /* neither copy valid: meta holds the default */
  BOOT_META_QSPI_ERROR,   /* the read, erase or program failed */
  BOOT_META_VERIFY_ERROR, /* the copy written doesn't read back right */
} boot_meta_result_t;

/* Reads both copies and fills meta from the newest valid one, or with the
 * default. Leaves the QSPI peripheral in indirect mode. */
boot_meta_result_t boot_meta_load(boot_meta_t *meta);

/*
 * Writes meta as the next record: erases the copy that isn't the newest
 * valid one, programs the record with the next sequence number, and reads
 * it back. Sets meta->sequence to the number written. Takes about 0.25 s,
 * up to 0.8 s, for the erase of the record's 4 KB subsector.
 */
boot_meta_result_t boot_meta_store(boot_meta_t *meta);

#endif /* BOOT_META_H */

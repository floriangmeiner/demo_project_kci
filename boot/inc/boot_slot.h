/*
 * boot_slot.h: which QSPI slot the running application came from, for the
 * slot LEDs.
 *
 * Every image is linked for the same internal flash address, so the image
 * itself doesn't say which slot it was copied from. Its signature does: it
 * differs for every image, so the slot whose header and signature match
 * the ones in internal flash holds the same image. That holds after an
 * install, a rollback, a restore, or a J-Link flash of an image that is
 * also in a slot. An image in neither slot, such as a fresh development
 * build, matches none.
 *
 * The header and offset logic is plain C, for the host unit tests;
 * boot_slot_flash.c reads internal flash and the slots on the board. See
 * documentation/system_boot.md#boot-state-leds.
 */
#ifndef BOOT_SLOT_H
#define BOOT_SLOT_H

#include <stdbool.h>
#include <stdint.h>

#include "boot_image.h"
#include "boot_meta.h"

/* The header fields that identify an image: magic to load address */
#define BOOT_SLOT_HEADER_BYTES 20u

/* --- Plain C, for the host unit tests too --- */

/*
 * Where an image's signature starts, from the image's start: the header
 * size plus the program size. False if the header isn't a signed image's,
 * or the whole image wouldn't fit in region_size bytes.
 */
bool boot_slot_signature_offset(const uint8_t header[BOOT_SLOT_HEADER_BYTES],
                                uint32_t region_size, uint32_t *offset);

/* True if two images' identifying header bytes and signatures match */
bool boot_slot_same_image(const uint8_t header_a[BOOT_SLOT_HEADER_BYTES],
                          const uint8_t signature_a[BOOT_IMAGE_SIG_SIZE],
                          const uint8_t header_b[BOOT_SLOT_HEADER_BYTES],
                          const uint8_t signature_b[BOOT_IMAGE_SIG_SIZE]);

/* --- On the board: boot_slot_flash.c --- */

/*
 * BOOT_SLOT_A or BOOT_SLOT_B if that slot holds the image in internal
 * flash at APP_IMAGE, else BOOT_SLOT_NONE; A is tried first. Expects
 * qspi_init() called. Reads with indirect QSPI reads, so it works from
 * either QSPI mode.
 */
uint8_t boot_slot_running(void);

#endif /* BOOT_SLOT_H */

/*
 * boot_build.h: an image's version and build ID, read from its header.
 *
 * Header format 2 records the commit the image was built from and whether
 * the tree had changes Git didn't have, after the version; see
 * boot_image.h for the offsets and mk/version.mk for where they come from.
 * The application reads its own, to log it. Nothing here checks the
 * image: run boot_image_check() first if that matters.
 *
 * Plain C over a byte buffer, for the host unit tests too. See
 * documentation/build_system.md#image-versions.
 */
#ifndef BOOT_BUILD_H
#define BOOT_BUILD_H

#include <stdbool.h>
#include <stdint.h>

#include "boot_image.h"

/* Build flags, in the word at BOOT_IMAGE_BUILD_FLAGS_OFFSET */
#define BOOT_BUILD_DIRTY 0x1u

/* The header bytes boot_build_read() reads: up to the commit's end */
#define BOOT_BUILD_HEADER_BYTES \
  (BOOT_IMAGE_COMMIT_OFFSET + BOOT_IMAGE_COMMIT_SIZE)

/* Room for boot_build_text()'s longest text and its terminator:
 * "255.255.65535 0123456-dirty" */
#define BOOT_BUILD_TEXT_SIZE 28u

typedef struct {
  uint32_t version;   /* MAJOR << 24 | MINOR << 16 | PATCH */
  bool recorded;      /* false for format 1: no build ID */
  bool dirty;
  uint8_t commit[BOOT_IMAGE_COMMIT_SIZE];
} boot_build_t;

/*
 * Reads the version and build ID from an image's header. False if the
 * header isn't a signed image's: wrong magic, a format other than 1 or 2,
 * or the wrong header size.
 */
bool boot_build_read(const uint8_t header[BOOT_BUILD_HEADER_BYTES],
                     boot_build_t *build);

/*
 * Writes the version and build as text, such as "0.1.2 3f2a9c1-dirty",
 * with the first 7 hex digits of the commit, or "0.0.4 no build ID" for
 * format 1. text holds at least BOOT_BUILD_TEXT_SIZE bytes.
 */
void boot_build_text(const boot_build_t *build,
                     char text[BOOT_BUILD_TEXT_SIZE]);

#endif /* BOOT_BUILD_H */

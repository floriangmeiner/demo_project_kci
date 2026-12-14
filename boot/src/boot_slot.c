/*
 * boot_slot.c: the plain C part of finding the running image's slot. See
 * boot_slot.h.
 */
#include "boot_slot.h"

#include <string.h>

static uint32_t read_u32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static uint32_t read_u16(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

bool boot_slot_signature_offset(const uint8_t header[BOOT_SLOT_HEADER_BYTES],
                                uint32_t region_size, uint32_t *offset)
{
  if (read_u32(&header[BOOT_IMAGE_MAGIC_OFFSET]) != BOOT_IMAGE_MAGIC ||
      read_u16(&header[BOOT_IMAGE_HEADER_VERSION_OFFSET]) !=
          BOOT_IMAGE_HEADER_VERSION ||
      read_u16(&header[BOOT_IMAGE_HEADER_SIZE_OFFSET]) !=
          BOOT_IMAGE_HEADER_SIZE) {
    return false;
  }
  uint32_t program = read_u32(&header[BOOT_IMAGE_SIZE_OFFSET]);
  uint32_t room = BOOT_IMAGE_HEADER_SIZE + BOOT_IMAGE_SIG_SIZE;
  /* Written so a huge program size can't wrap the sum */
  if (region_size < room || program > region_size - room) {
    return false;
  }
  *offset = BOOT_IMAGE_HEADER_SIZE + program;
  return true;
}

bool boot_slot_same_image(const uint8_t header_a[BOOT_SLOT_HEADER_BYTES],
                          const uint8_t signature_a[BOOT_IMAGE_SIG_SIZE],
                          const uint8_t header_b[BOOT_SLOT_HEADER_BYTES],
                          const uint8_t signature_b[BOOT_IMAGE_SIG_SIZE])
{
  return memcmp(header_a, header_b, BOOT_SLOT_HEADER_BYTES) == 0 &&
         memcmp(signature_a, signature_b, BOOT_IMAGE_SIG_SIZE) == 0;
}

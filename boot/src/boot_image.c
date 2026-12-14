/*
 * boot_image.c: check a signed image before running it. See boot_image.h.
 */
#include "boot_image.h"

#include <stddef.h>

#include "boot_vectors.h"
#include "monocypher-ed25519.h"

static uint32_t get_u16(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t get_u32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

boot_image_result_t boot_image_check(const uint8_t *image,
                                     const boot_image_rules_t *rules,
                                     boot_image_info_t *info)
{
  const uint32_t overhead = BOOT_IMAGE_HEADER_SIZE + BOOT_IMAGE_SIG_SIZE;

  /* A region too small for even the header holds no image. Checked
   * before reading the header, so nothing past the region is read. */
  if (rules->region_size < overhead) {
    return BOOT_IMAGE_BAD_SIZE;
  }

  /* 1. Is this an image in the format we know? */
  if (get_u32(image + BOOT_IMAGE_MAGIC_OFFSET) != BOOT_IMAGE_MAGIC) {
    return BOOT_IMAGE_BAD_MAGIC;
  }
  if (!boot_image_format_known(
          get_u16(image + BOOT_IMAGE_HEADER_VERSION_OFFSET))) {
    return BOOT_IMAGE_BAD_HEADER_VERSION;
  }
  if (get_u16(image + BOOT_IMAGE_HEADER_SIZE_OFFSET) !=
      BOOT_IMAGE_HEADER_SIZE) {
    return BOOT_IMAGE_BAD_HEADER_SIZE;
  }

  /* 2. Does it fit? Compared by subtracting, so a huge size can't wrap.
   * The program must hold at least its stack pointer and reset handler,
   * which step 5 reads. */
  uint32_t program_size = get_u32(image + BOOT_IMAGE_SIZE_OFFSET);
  if (program_size < 8u || program_size > rules->region_size - overhead) {
    return BOOT_IMAGE_BAD_SIZE;
  }

  /* 3. Is it linked where it will run? */
  if (get_u32(image + BOOT_IMAGE_LOAD_ADDRESS_OFFSET) !=
      rules->load_address) {
    return BOOT_IMAGE_BAD_LOAD_ADDRESS;
  }

  /* 4. Is it ours, unchanged? From here on the header can be trusted. */
  size_t signed_size = (size_t)BOOT_IMAGE_HEADER_SIZE + program_size;
  if (crypto_ed25519_check(image + signed_size, rules->public_key, image,
                           signed_size) != 0) {
    return BOOT_IMAGE_BAD_SIGNATURE;
  }

  /* 5. Can it be started? A signed image could still be built wrong. */
  const uint8_t *program = image + BOOT_IMAGE_HEADER_SIZE;
  if (!boot_vectors_ok(get_u32(program), get_u32(program + 4),
                       rules->load_address, program_size)) {
    return BOOT_IMAGE_BAD_VECTORS;
  }

  /* 6. Is it at least as new as the newest image started before? Read
   * only now, once the signature shows the header is ours. info is filled
   * first, so a refused image's version can be reported too. */
  uint32_t version = get_u32(image + BOOT_IMAGE_VERSION_OFFSET);
  if (info != NULL) {
    info->program_size = program_size;
    info->version = version;
  }
  if (version < rules->min_version) {
    return BOOT_IMAGE_TOO_OLD;
  }
  return BOOT_IMAGE_OK;
}

const char *boot_image_result_name(boot_image_result_t result)
{
  switch (result) {
  case BOOT_IMAGE_OK:
    return "ok";
  case BOOT_IMAGE_BAD_MAGIC:
    return "bad magic";
  case BOOT_IMAGE_BAD_HEADER_VERSION:
    return "bad header version";
  case BOOT_IMAGE_BAD_HEADER_SIZE:
    return "bad header size";
  case BOOT_IMAGE_BAD_SIZE:
    return "bad image size";
  case BOOT_IMAGE_BAD_LOAD_ADDRESS:
    return "bad load address";
  case BOOT_IMAGE_BAD_SIGNATURE:
    return "bad signature";
  case BOOT_IMAGE_BAD_VECTORS:
    return "bad vector table";
  case BOOT_IMAGE_TOO_OLD:
    return "too old";
  }
  return "unknown";
}

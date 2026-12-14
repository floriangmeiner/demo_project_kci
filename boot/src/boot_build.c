/*
 * boot_build.c: an image's version and build ID. See boot_build.h.
 */
#include "boot_build.h"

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

bool boot_build_read(const uint8_t header[BOOT_BUILD_HEADER_BYTES],
                     boot_build_t *build)
{
  uint32_t format = read_u16(&header[BOOT_IMAGE_HEADER_VERSION_OFFSET]);
  if (read_u32(&header[BOOT_IMAGE_MAGIC_OFFSET]) != BOOT_IMAGE_MAGIC ||
      !boot_image_format_known(format) ||
      read_u16(&header[BOOT_IMAGE_HEADER_SIZE_OFFSET]) !=
          BOOT_IMAGE_HEADER_SIZE) {
    return false;
  }
  memset(build, 0, sizeof *build);
  build->version = read_u32(&header[BOOT_IMAGE_VERSION_OFFSET]);
  if (format == BOOT_IMAGE_HEADER_VERSION_1) {
    return true;
  }
  build->recorded = true;
  build->dirty = (read_u32(&header[BOOT_IMAGE_BUILD_FLAGS_OFFSET]) &
                  BOOT_BUILD_DIRTY) != 0u;
  memcpy(build->commit, &header[BOOT_IMAGE_COMMIT_OFFSET],
         BOOT_IMAGE_COMMIT_SIZE);
  return true;
}

/* Appends value in decimal at text[at], returning the new end */
static uint32_t put_decimal(char *text, uint32_t at, uint32_t value)
{
  char digits[10];
  uint32_t n = 0;
  do {
    digits[n++] = (char)('0' + value % 10u);
    value /= 10u;
  } while (value != 0u);
  while (n > 0u) {
    text[at++] = digits[--n];
  }
  return at;
}

static uint32_t put_text(char *text, uint32_t at, const char *s)
{
  while (*s != '\0') {
    text[at++] = *s++;
  }
  return at;
}

void boot_build_text(const boot_build_t *build,
                     char text[BOOT_BUILD_TEXT_SIZE])
{
  static const char hex[] = "0123456789abcdef";
  uint32_t at = put_decimal(text, 0u, build->version >> 24);
  text[at++] = '.';
  at = put_decimal(text, at, (build->version >> 16) & 0xFFu);
  text[at++] = '.';
  at = put_decimal(text, at, build->version & 0xFFFFu);
  text[at++] = ' ';
  if (!build->recorded) {
    at = put_text(text, at, "no build ID");
  } else {
    /* 7 hex digits, as git shows a short hash */
    for (uint32_t i = 0; i < 7u; i++) {
      uint8_t byte = build->commit[i / 2u];
      text[at++] = hex[(i % 2u == 0u) ? (byte >> 4) : (byte & 0x0Fu)];
    }
    if (build->dirty) {
      at = put_text(text, at, "-dirty");
    }
  }
  text[at] = '\0';
}

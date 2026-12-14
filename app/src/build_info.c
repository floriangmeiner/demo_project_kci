/*
 * build_info.c: the running application's version and build ID. See
 * build_info.h.
 */
#include "build_info.h"

#include <string.h>

boot_build_t build_info;
char build_info_text[BOOT_BUILD_TEXT_SIZE] = "unknown";

bool build_info_read(void)
{
  const uint8_t *header = (const uint8_t *)APP_IMAGE;
  if (!boot_build_read(header, &build_info)) {
    strcpy(build_info_text, "unknown");
    return false;
  }
  boot_build_text(&build_info, build_info_text);
  return true;
}

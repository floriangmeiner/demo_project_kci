/*
 * build_info.h: the running application's version and build ID.
 *
 * Read from the application's own signed header in internal flash, at
 * APP_IMAGE: the version from the latest vX.Y.Z tag, the commit it was
 * built from, and whether the tree had changes Git didn't have. Logged at
 * start-up, and readable with the J-Link through build_info and
 * build_info_text. See documentation/build_system.md#image-versions.
 */
#ifndef BUILD_INFO_H
#define BUILD_INFO_H

#include <stdbool.h>

#include "boot_build.h"

/* Valid once build_info_read() returns true */
extern boot_build_t build_info;

/* Such as "0.1.2 3f2a9c1-dirty"; "unknown" if the header couldn't be
 * read */
extern char build_info_text[BOOT_BUILD_TEXT_SIZE];

/* Reads the header. False if internal flash holds no image header, which
 * can't happen once boot stage 2 has started the application. */
bool build_info_read(void);

#endif /* BUILD_INFO_H */

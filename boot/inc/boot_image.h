/*
 * boot_image.h: check a signed image before running it.
 *
 * Boot stage 1 checks the boot stage 2 image with this, and boot stage 2
 * the application image. An image is a 512-byte header, the program as
 * linked, then a 64-byte Ed25519 signature over the header and the
 * program. See
 * documentation/system_memory.md#the-signed-images for the format and the
 * order of the checks.
 *
 * Plain C over a byte buffer, with no hardware access, so the host unit
 * tests run it too. The header is read before the signature is checked, so
 * every field is treated as untrusted until then.
 */
#ifndef BOOT_IMAGE_H
#define BOOT_IMAGE_H

#include <stdbool.h>
#include <stdint.h>

#define BOOT_IMAGE_HEADER_SIZE 512u
#define BOOT_IMAGE_SIG_SIZE    64u
#define BOOT_IMAGE_KEY_SIZE    32u

/* Header fields: offsets, all little-endian */
#define BOOT_IMAGE_MAGIC_OFFSET          0u   /* 4 bytes, "KPLR" */
#define BOOT_IMAGE_HEADER_VERSION_OFFSET 4u   /* 2 bytes */
#define BOOT_IMAGE_HEADER_SIZE_OFFSET    6u   /* 2 bytes */
#define BOOT_IMAGE_SIZE_OFFSET           8u   /* 4 bytes, program only */
#define BOOT_IMAGE_VERSION_OFFSET        12u  /* 4 bytes */
#define BOOT_IMAGE_LOAD_ADDRESS_OFFSET   16u  /* 4 bytes */
/* Format 2 only: the build ID, read with boot_build.h */
#define BOOT_IMAGE_BUILD_FLAGS_OFFSET    20u  /* 4 bytes */
#define BOOT_IMAGE_COMMIT_OFFSET         24u  /* 20 bytes */
#define BOOT_IMAGE_COMMIT_SIZE           20u

/* "KPLR" read as a little-endian word */
#define BOOT_IMAGE_MAGIC          0x524c504bu
/* The header format sign_image.py writes: 2, with the build ID. Format 1,
 * without it, is still accepted, so images signed before format 2 still
 * install; its bytes 20 to 43 are reserved zeros. */
#define BOOT_IMAGE_HEADER_VERSION   2u
#define BOOT_IMAGE_HEADER_VERSION_1 1u

/* True for a header format this code reads */
static inline bool boot_image_format_known(uint32_t header_version)
{
  return header_version == BOOT_IMAGE_HEADER_VERSION ||
         header_version == BOOT_IMAGE_HEADER_VERSION_1;
}

/* Each result names the first check that failed, in the order they run */
typedef enum {
  BOOT_IMAGE_OK = 0,
  BOOT_IMAGE_BAD_MAGIC,
  BOOT_IMAGE_BAD_HEADER_VERSION,
  BOOT_IMAGE_BAD_HEADER_SIZE,
  BOOT_IMAGE_BAD_SIZE,          /* program and signature don't fit */
  BOOT_IMAGE_BAD_LOAD_ADDRESS,
  BOOT_IMAGE_BAD_SIGNATURE,
  BOOT_IMAGE_BAD_VECTORS,       /* see boot_vectors_ok() */
  BOOT_IMAGE_TOO_OLD,           /* version below rules->min_version */
} boot_image_result_t;

/* Where an image may be, and what it must say about itself */
typedef struct {
  uint32_t region_size;   /* bytes for header, program and signature */
  uint32_t load_address;  /* the only Load address accepted */
  const uint8_t *public_key;  /* BOOT_IMAGE_KEY_SIZE bytes */
  uint32_t min_version;   /* the lowest version accepted; 0 accepts any */
} boot_image_rules_t;

/* What a good image says about itself, valid only after BOOT_IMAGE_OK or
 * BOOT_IMAGE_TOO_OLD */
typedef struct {
  uint32_t program_size;
  uint32_t version;
} boot_image_info_t;

/*
 * Checks the image starting at image, which may run to
 * rules->region_size bytes, in this order:
 *   1. magic, header version (1 or 2) and header size;
 *   2. image size: the program and the signature fit in the region, and
 *      the program holds at least a stack pointer and a reset handler;
 *   3. load address: rules->load_address;
 *   4. the Ed25519 signature over the header and the program;
 *   5. the program's vector table, with boot_vectors_ok();
 *   6. the version: at least rules->min_version. Boot stage 2 sets it from the
 *      version counter (see boot_counter.h); boot stage 1 leaves it 0.
 * info may be NULL. Reads no byte past the region.
 */
boot_image_result_t boot_image_check(const uint8_t *image,
                                     const boot_image_rules_t *rules,
                                     boot_image_info_t *info);

/* A short name for a result, for logs: "ok", "bad magic", ... */
const char *boot_image_result_name(boot_image_result_t result);

#endif /* BOOT_IMAGE_H */

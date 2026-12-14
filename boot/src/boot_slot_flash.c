/*
 * boot_slot_flash.c: finding the running image's slot on the board, by
 * reading internal flash and the QSPI slots. See boot_slot.h.
 */
#include "boot_slot.h"
#include "boot_qspi.h"

static const uint32_t SLOT_OFFSET[2] = { QSPI_SLOT_A, QSPI_SLOT_B };

uint8_t boot_slot_running(void)
{
  /* Internal flash is memory-mapped: read the image in place */
  const uint8_t *image = (const uint8_t *)APP_IMAGE;
  uint32_t sig_offset;
  if (!boot_slot_signature_offset(image, APP_REGION, &sig_offset)) {
    return BOOT_SLOT_NONE;
  }

  for (uint8_t slot = BOOT_SLOT_A; slot <= BOOT_SLOT_B; slot++) {
    uint8_t header[BOOT_SLOT_HEADER_BYTES];
    uint8_t signature[BOOT_IMAGE_SIG_SIZE];
    if (qspi_read(SLOT_OFFSET[slot], header, sizeof header) != QSPI_OK ||
        qspi_read(SLOT_OFFSET[slot] + sig_offset, signature,
                  sizeof signature) != QSPI_OK) {
      continue;
    }
    if (boot_slot_same_image(image, &image[sig_offset], header, signature)) {
      return slot;
    }
  }
  return BOOT_SLOT_NONE;
}

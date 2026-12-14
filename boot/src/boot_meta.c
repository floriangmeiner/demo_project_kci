/*
 * boot_meta.c: encoding the update metadata and choosing between its two
 * copies. See boot_meta.h. No hardware access; boot_meta_flash.c reads and
 * writes the copies on the board.
 */
#include "boot_meta.h"

#define OFFSET_MAGIC    0u
#define OFFSET_FORMAT   4u
#define OFFSET_SIZE     6u
#define OFFSET_SEQUENCE 8u
#define OFFSET_GOOD     12u
#define OFFSET_PENDING  13u
#define OFFSET_TRIAL    14u
#define OFFSET_RESERVED 15u
#define OFFSET_CRC      16u

uint32_t boot_crc32(const uint8_t *data, size_t length)
{
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < length; i++) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; bit++) {
      crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
  }
  return ~crc;
}

static void put_u16(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
}

static void put_u32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

static uint32_t get_u16(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t get_u32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static bool slot_ok(uint8_t slot)
{
  return slot == BOOT_SLOT_A || slot == BOOT_SLOT_B || slot == BOOT_SLOT_NONE;
}

void boot_meta_default(boot_meta_t *meta)
{
  meta->sequence = 0u;
  meta->good_slot = BOOT_SLOT_NONE;
  meta->pending_slot = BOOT_SLOT_NONE;
  meta->trial_slot = BOOT_SLOT_NONE;
}

void boot_meta_encode(const boot_meta_t *meta, uint8_t out[BOOT_META_SIZE])
{
  put_u32(out + OFFSET_MAGIC, BOOT_META_MAGIC);
  put_u16(out + OFFSET_FORMAT, BOOT_META_FORMAT);
  put_u16(out + OFFSET_SIZE, BOOT_META_SIZE);
  put_u32(out + OFFSET_SEQUENCE, meta->sequence);
  out[OFFSET_GOOD] = meta->good_slot;
  out[OFFSET_PENDING] = meta->pending_slot;
  out[OFFSET_TRIAL] = meta->trial_slot;
  out[OFFSET_RESERVED] = 0u;
  put_u32(out + OFFSET_CRC, boot_crc32(out, OFFSET_CRC));
}

bool boot_meta_decode(const uint8_t in[BOOT_META_SIZE], boot_meta_t *meta)
{
  if (get_u32(in + OFFSET_MAGIC) != BOOT_META_MAGIC ||
      get_u16(in + OFFSET_FORMAT) != BOOT_META_FORMAT ||
      get_u16(in + OFFSET_SIZE) != BOOT_META_SIZE ||
      in[OFFSET_RESERVED] != 0u ||
      get_u32(in + OFFSET_CRC) != boot_crc32(in, OFFSET_CRC) ||
      !slot_ok(in[OFFSET_GOOD]) || !slot_ok(in[OFFSET_PENDING]) ||
      !slot_ok(in[OFFSET_TRIAL])) {
    return false;
  }
  meta->sequence = get_u32(in + OFFSET_SEQUENCE);
  meta->good_slot = in[OFFSET_GOOD];
  meta->pending_slot = in[OFFSET_PENDING];
  meta->trial_slot = in[OFFSET_TRIAL];
  return true;
}

int boot_meta_newest(const bool valid[2], const boot_meta_t copies[2])
{
  if (valid[0] && valid[1]) {
    return copies[1].sequence > copies[0].sequence ? 1 : 0;
  }
  if (valid[0]) {
    return 0;
  }
  if (valid[1]) {
    return 1;
  }
  return -1;
}

int boot_meta_write_target(int newest)
{
  return newest == 0 ? 1 : 0;
}

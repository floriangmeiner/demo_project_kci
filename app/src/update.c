/*
 * update.c: the update rules, in plain C. See update.h.
 */
#include "update.h"

#include <strings.h>   /* strcasecmp */

uint8_t update_target_slot(const boot_meta_t *meta)
{
  if (meta->trial_slot != BOOT_SLOT_NONE) {
    return BOOT_SLOT_NONE;
  }
  return meta->good_slot == BOOT_SLOT_A ? BOOT_SLOT_B : BOOT_SLOT_A;
}

static bool busy(const update_t *u)
{
  return u->phase == UPDATE_ERASING || u->phase == UPDATE_READY ||
         u->phase == UPDATE_RECEIVING || u->phase == UPDATE_CLOSED;
}

pkt_result_t update_begin(update_t *u, uint32_t length,
                          const boot_meta_t *meta)
{
  if (busy(u)) {
    return PKT_RESULT_REFUSED;
  }
  if (length == 0u || length > PKT_UPDATE_MAX_BYTES) {
    return PKT_RESULT_BAD_VALUE;
  }
  uint8_t slot = update_target_slot(meta);
  if (slot == BOOT_SLOT_NONE) {
    return PKT_RESULT_REFUSED;
  }
  *u = (update_t){
    .phase = UPDATE_ERASING,
    .slot = slot,
    .length = length,
  };
  return PKT_RESULT_ACCEPTED;
}

bool update_erase_next(const update_t *u, uint32_t *offset)
{
  if (u->phase != UPDATE_ERASING || u->erased >= u->length) {
    return false;
  }
  *offset = u->erased;
  return true;
}

void update_erased(update_t *u)
{
  u->erased += UPDATE_ERASE_SIZE;
}

bool update_open(update_t *u, const char *mode, bool write)
{
  if (u->phase != UPDATE_READY || !write ||
      strcasecmp(mode, "octet") != 0) {
    return false;
  }
  u->phase = UPDATE_RECEIVING;
  return true;
}

bool update_write(update_t *u, uint32_t n, uint32_t *offset)
{
  if (u->phase != UPDATE_RECEIVING) {
    return false;
  }
  /* received <= length always, so this can't wrap */
  if (n > u->length - u->received) {
    u->too_long = true;
    return false;
  }
  *offset = u->received;
  u->received += n;
  return true;
}

void update_close(update_t *u)
{
  if (u->phase == UPDATE_RECEIVING) {
    u->phase = UPDATE_CLOSED;
  }
}

pkt_update_state_t update_outcome(const update_t *u)
{
  if (u->write_failed) {
    return PKT_UPDATE_WRITE_FAILED;
  }
  if (u->too_long) {
    return PKT_UPDATE_TOO_LONG;
  }
  if (u->received != u->length) {
    return PKT_UPDATE_INCOMPLETE;
  }
  return PKT_UPDATE_RECEIVED;
}

bool update_ready_expired(const update_t *u, uint32_t now_ms)
{
  /* Ticks wrap, so the age is now - ready */
  return u->phase == UPDATE_READY &&
         now_ms - u->ready_ms >= UPDATE_READY_TIMEOUT_MS;
}

pkt_result_t update_install_check(const update_t *u, uint8_t slot)
{
  if (u->phase != UPDATE_RECEIVED || slot != u->slot) {
    return PKT_RESULT_REFUSED;
  }
  return PKT_RESULT_ACCEPTED;
}

/*
 * update_hw.c: firmware updates on the board. See update.h.
 *
 * linkTask calls update_start(), update_install() and update_poll(). The
 * TFTP callbacks run in tcpip_thread. Both use the state in upd, so every
 * access to it is in a FreeRTOS critical section, a few loads and stores
 * long.
 *
 * Only one thread uses the QSPI flash at a time: linkTask erases before the
 * TFTP server goes on, tcpip_thread programs while a transfer runs, and
 * linkTask reads back once the transfer has closed. The confirm step uses
 * it too, so Update is refused until that has run.
 *
 * The TFTP server can't see who sends a write request before it opens the
 * file, so any host on the network can send the image while the server is
 * on. Nothing is installed without Install over the secured link, after
 * the ground station has checked the hash, and boot stage 2 checks the
 * signature in any case.
 */
#include "update.h"

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "cmsis_os.h"
#include "lwip/apps/tftp_server.h"
#include "lwip/pbuf.h"
#include "lwip/tcpip.h"
#include "monocypher-ed25519.h"
#include "stm32f7xx.h"   /* NVIC_SystemReset */

#include "boot_qspi.h"
#include "log.h"
#include "update_confirm.h"

/* Long enough for Install's acknowledgement to leave before the reset */
#define RESTART_DELAY_MS 100u

_Static_assert(UPDATE_ERASE_SIZE == QSPI_SUBSECTOR_SIZE,
               "an erase step is one QSPI subsector");
_Static_assert(PKT_UPDATE_MAX_BYTES == QSPI_SLOT_SIZE,
               "Update's largest Length is a slot");
_Static_assert(QSPI_SLOT_A % QSPI_SUBSECTOR_SIZE == 0u &&
               QSPI_SLOT_B % QSPI_SUBSECTOR_SIZE == 0u,
               "slots start on a subsector");
_Static_assert(PKT_SLOT_A == BOOT_SLOT_A && PKT_SLOT_B == BOOT_SLOT_B,
               "the link and the metadata number the slots alike");

static update_t upd;

static bool tftp_running;                    /* tcpip_thread only */
static uint8_t block[UPDATE_BLOCK_SIZE];     /* tcpip_thread only */
static uint8_t readback[UPDATE_BLOCK_SIZE];  /* linkTask only */
static uint32_t erase_start_ms;              /* linkTask only */

static uint32_t slot_base(uint8_t slot)
{
  return slot == BOOT_SLOT_A ? QSPI_SLOT_A : QSPI_SLOT_B;
}

static const char *slot_name(uint8_t slot)
{
  return slot == BOOT_SLOT_A ? "A" : "B";
}

static update_t snapshot(void)
{
  taskENTER_CRITICAL();
  update_t copy = upd;
  taskEXIT_CRITICAL();
  return copy;
}

static void set_phase(update_phase_t phase)
{
  taskENTER_CRITICAL();
  upd.phase = phase;
  taskEXIT_CRITICAL();
}

/* --- The TFTP server's callbacks, in tcpip_thread --- */

static void *tftp_open(const char *fname, const char *mode, u8_t write)
{
  (void)fname;   /* any name: the image is checked, not its name */
  taskENTER_CRITICAL();
  bool ok = update_open(&upd, mode, write != 0u);
  taskEXIT_CRITICAL();
  if (!ok) {
    /* The name and mode came from the network, so they're not logged */
    LOG_WARN("Update: TFTP request refused, only an octet write after "
             "Update");
    return NULL;
  }
  LOG("Update: TFTP write started");
  return &upd;
}

static void tftp_close(void *handle)
{
  (void)handle;
  taskENTER_CRITICAL();
  update_close(&upd);
  taskEXIT_CRITICAL();
}

/* Never called: tftp_open() refuses reads */
static int tftp_read(void *handle, void *buf, int bytes)
{
  (void)handle;
  (void)buf;
  (void)bytes;
  return -1;
}

static void write_failed(void)
{
  taskENTER_CRITICAL();
  upd.write_failed = true;
  taskEXIT_CRITICAL();
}

/* Programs one block. A negative return makes the server send an error and
 * close the transfer. Each 512 bytes is two QSPI pages, about 1 ms, up to
 * 10 ms, which other network traffic waits for. */
static int tftp_write(void *handle, struct pbuf *p)
{
  (void)handle;
  uint32_t n = p->tot_len;
  uint32_t offset = 0u;
  taskENTER_CRITICAL();
  bool ok = n <= UPDATE_BLOCK_SIZE && update_write(&upd, n, &offset);
  uint8_t slot = upd.slot;
  taskEXIT_CRITICAL();
  if (!ok) {
    return -1;
  }
  if (n == 0u) {
    return 0;   /* the empty block that ends a multiple of 512 */
  }
  if (pbuf_copy_partial(p, block, (u16_t)n, 0u) != n ||
      qspi_program(slot_base(slot) + offset, block, n) != QSPI_OK) {
    write_failed();
    return -1;
  }
  return 0;
}

static const struct tftp_context tftp_ctx = {
  .open = tftp_open,
  .close = tftp_close,
  .read = tftp_read,
  .write = tftp_write,
};

static void tftp_on(void *arg)
{
  (void)arg;
  if (!tftp_running) {
    err_t err = tftp_init(&tftp_ctx);
    tftp_running = err == ERR_OK;
    if (!tftp_running) {
      LOG_ERROR("Update: TFTP server didn't start, lwIP error %d", (int)err);
    }
  }
}

static void tftp_off(void *arg)
{
  (void)arg;
  if (tftp_running) {
    tftp_cleanup();
    tftp_running = false;
  }
}

/* lwIP's raw API belongs to tcpip_thread, so linkTask asks it */
static void in_tcpip_thread(tcpip_callback_fn fn)
{
  if (tcpip_callback(fn, NULL) != ERR_OK) {
    LOG_ERROR("Update: tcpip_thread didn't take a callback");
  }
}

/* --- linkTask --- */

static bool busy(update_phase_t phase)
{
  return phase == UPDATE_ERASING || phase == UPDATE_READY ||
         phase == UPDATE_RECEIVING || phase == UPDATE_CLOSED;
}

pkt_result_t update_start(uint32_t length)
{
  if (update_confirm_report.result == UPDATE_CONFIRM_NOT_YET) {
    LOG_WARN("Update: refused, the confirm step hasn't run yet");
    return PKT_RESULT_REFUSED;
  }
  /* Checked before touching the flash: tcpip_thread may be writing it */
  if (busy(snapshot().phase)) {
    LOG_WARN("Update: refused, an update is already running");
    return PKT_RESULT_REFUSED;
  }

  qspi_init(APP_QSPI_PRESCALER);
  boot_meta_t meta;
  if (boot_meta_load(&meta) == BOOT_META_QSPI_ERROR) {
    LOG_ERROR("Update: refused, the update metadata couldn't be read");
    return PKT_RESULT_REFUSED;
  }

  taskENTER_CRITICAL();
  pkt_result_t r = update_begin(&upd, length, &meta);
  uint8_t slot = upd.slot;
  taskEXIT_CRITICAL();

  if (r != PKT_RESULT_ACCEPTED) {
    LOG_WARN("Update: refused, result %u%s", (unsigned)r,
             meta.trial_slot != BOOT_SLOT_NONE ?
             ", an image is on trial" : "");
    return r;
  }
  erase_start_ms = osKernelGetTickCount();
  LOG("Update: %u bytes for slot %s, erasing %u subsectors",
      (unsigned)length, slot_name(slot),
      (unsigned)((length + UPDATE_ERASE_SIZE - 1u) / UPDATE_ERASE_SIZE));
  (void)slot;   /* only read by LOG, which FW_SYSVIEW=0 removes */
  return r;
}

/* SHA-512 of the slot's first length bytes, read back from the flash */
static bool hash_slot(const update_t *u, uint8_t sha512[PKT_SHA512_LEN])
{
  crypto_sha512_ctx ctx;
  crypto_sha512_init(&ctx);
  uint32_t base = slot_base(u->slot);
  for (uint32_t off = 0u; off < u->length; off += sizeof(readback)) {
    uint32_t n = u->length - off;
    if (n > sizeof(readback)) {
      n = sizeof(readback);
    }
    if (qspi_read(base + off, readback, n) != QSPI_OK) {
      return false;
    }
    crypto_sha512_update(&ctx, readback, n);
  }
  crypto_sha512_final(&ctx, sha512);
  return true;
}

static void fill(pkt_update_report_t *report, pkt_update_state_t state,
                 const update_t *u)
{
  report->uptime_ms = osKernelGetTickCount();
  report->state = state;
  report->slot = u->slot;
  report->bytes_received = u->received;
}

static bool poll_erase(const update_t *u, pkt_update_report_t *report)
{
  uint32_t offset;
  if (update_erase_next(u, &offset)) {
    if (qspi_erase_subsector(slot_base(u->slot) + offset) != QSPI_OK) {
      set_phase(UPDATE_IDLE);
      LOG_ERROR("Update: erase of slot %s failed at offset 0x%x",
                slot_name(u->slot), (unsigned)offset);
      fill(report, PKT_UPDATE_ERASE_FAILED, u);
      return true;
    }
    taskENTER_CRITICAL();
    update_erased(&upd);
    taskEXIT_CRITICAL();
    return false;   /* one subsector per pass of linkTask's loop */
  }

  uint32_t now = osKernelGetTickCount();
  taskENTER_CRITICAL();
  upd.phase = UPDATE_READY;
  upd.ready_ms = now;
  taskEXIT_CRITICAL();
  in_tcpip_thread(tftp_on);
  LOG("Update: slot %s erased in %u ms, TFTP server on for %u s",
      slot_name(u->slot), (unsigned)(now - erase_start_ms),
      (unsigned)(UPDATE_READY_TIMEOUT_MS / 1000u));
  fill(report, PKT_UPDATE_READY, u);
  return true;
}

static bool poll_ready(pkt_update_report_t *report)
{
  uint32_t now = osKernelGetTickCount();
  taskENTER_CRITICAL();
  bool expired = update_ready_expired(&upd, now);
  if (expired) {
    upd.phase = UPDATE_IDLE;   /* tftp_open() refuses from here on */
  }
  update_t u = upd;
  taskEXIT_CRITICAL();
  if (!expired) {
    return false;
  }
  in_tcpip_thread(tftp_off);
  LOG_WARN("Update: no TFTP write within %u s, server off",
           (unsigned)(UPDATE_READY_TIMEOUT_MS / 1000u));
  fill(report, PKT_UPDATE_TIMED_OUT, &u);
  return true;
}

/* The transfer has closed, so tcpip_thread no longer writes the flash */
static bool poll_closed(const update_t *u, pkt_update_report_t *report)
{
  in_tcpip_thread(tftp_off);
  pkt_update_state_t state = update_outcome(u);
  uint8_t sha512[PKT_SHA512_LEN] = { 0 };
  if (state == PKT_UPDATE_RECEIVED && !hash_slot(u, sha512)) {
    state = PKT_UPDATE_WRITE_FAILED;
  }
  set_phase(state == PKT_UPDATE_RECEIVED ? UPDATE_RECEIVED : UPDATE_IDLE);

  if (state == PKT_UPDATE_RECEIVED) {
    LOG("Update: %u bytes in slot %s, read back and hashed",
        (unsigned)u->received, slot_name(u->slot));
  } else {
    LOG_WARN("Update: transfer ended with state %u, %u of %u bytes",
             (unsigned)state, (unsigned)u->received, (unsigned)u->length);
  }
  fill(report, state, u);
  memcpy(report->sha512, sha512, sizeof(sha512));
  return true;
}

bool update_poll(pkt_update_report_t *report)
{
  update_t u = snapshot();
  switch (u.phase) {
  case UPDATE_ERASING:
    return poll_erase(&u, report);
  case UPDATE_READY:
    return poll_ready(report);
  case UPDATE_CLOSED:
    return poll_closed(&u, report);
  default:
    return false;
  }
}

pkt_result_t update_install(uint8_t slot)
{
  update_t u = snapshot();
  pkt_result_t r = update_install_check(&u, slot);
  if (r != PKT_RESULT_ACCEPTED) {
    LOG_WARN("Update: Install of slot %s refused, no image received for it",
             slot_name(slot));
    return r;
  }

  boot_meta_t meta;
  if (boot_meta_load(&meta) == BOOT_META_QSPI_ERROR) {
    LOG_ERROR("Update: Install refused, the metadata couldn't be read");
    return PKT_RESULT_REFUSED;
  }
  meta.pending_slot = slot;
  boot_meta_result_t m = boot_meta_store(&meta);
  if (m != BOOT_META_OK) {
    LOG_ERROR("Update: Install refused, metadata write failed, result %u",
              (unsigned)m);
    return PKT_RESULT_REFUSED;
  }
  LOG("Update: slot %s pending, restarting into boot stage 2",
      slot_name(slot));
  return PKT_RESULT_ACCEPTED;
}

void update_restart(void)
{
  osDelay(RESTART_DELAY_MS);
  NVIC_SystemReset();
}

/*
 * update.h: firmware updates over TFTP (Slice 7).
 *
 * The ground station sends Update with the image's length. linkTask
 * erases just enough 4 KB subsectors of the slot that doesn't hold the
 * good image, one per pass of its loop, so it checks in with the watchdog
 * and keeps sending Status in between. It then turns on lwIP's TFTP
 * server, whose callbacks run in tcpip_thread and write each 512-byte
 * block to the slot. When the transfer ends, linkTask turns the server off,
 * reads the slot back, hashes it with SHA-512 and reports. The ground
 * station compares the hash with its own and sends Install, which marks
 * the slot pending and restarts into boot stage 2.
 *
 *   IDLE -> ERASING -> READY -> RECEIVING -> CLOSED -> RECEIVED -> Install
 *             |          |                     |
 *             +----------+---------------------+--> IDLE, with a report
 *
 * The rules are plain C, for the host unit tests; update_hw.c runs them on
 * the board. See documentation/link_protocol.md#0x023-update and
 * documentation/peripheral_ETH.md#loading-firmware-images-with-tftp.
 */
#ifndef UPDATE_H
#define UPDATE_H

#include <stdbool.h>
#include <stdint.h>

#include "boot_meta.h"
#include "link_packet.h"

/* The erase step: one QSPI subsector, at most 0.8 s */
#define UPDATE_ERASE_SIZE        4096u

/* TFTP's block size: every block but the last is this long */
#define UPDATE_BLOCK_SIZE        512u

/* How long the TFTP server waits for a write request after Ready */
#define UPDATE_READY_TIMEOUT_MS  60000u

typedef enum {
  UPDATE_IDLE = 0,
  UPDATE_ERASING,    /* linkTask erases a subsector per pass */
  UPDATE_READY,      /* TFTP on, waiting for the write request */
  UPDATE_RECEIVING,  /* tcpip_thread writes the blocks */
  UPDATE_CLOSED,     /* the transfer ended; linkTask checks it */
  UPDATE_RECEIVED,   /* checked and hashed, waiting for Install */
} update_phase_t;

typedef struct {
  update_phase_t phase;
  uint8_t  slot;          /* BOOT_SLOT_A or BOOT_SLOT_B */
  uint32_t length;        /* from Update */
  uint32_t erased;        /* bytes erased from the start of the slot */
  uint32_t received;      /* bytes written from the start of the slot */
  bool     write_failed;  /* programming the flash failed */
  bool     too_long;      /* the sender went past length */
  uint32_t ready_ms;      /* when the TFTP server went on */
} update_t;

/* --- Plain C, for the host unit tests too --- */

/* The slot an update writes: the one that isn't the good slot, or A when
 * there is no good slot. BOOT_SLOT_NONE while a slot is on trial: the
 * running image may be in the other slot, unconfirmed. */
uint8_t update_target_slot(const boot_meta_t *meta);

/* Starts an update of length bytes. Refused while one is between Update
 * and its report, or while a slot is on trial. An image received but not
 * yet installed is dropped. */
pkt_result_t update_begin(update_t *u, uint32_t length,
                          const boot_meta_t *meta);

/* The next subsector to erase, as an offset in the slot. False once
 * enough is erased for length bytes. */
bool update_erase_next(const update_t *u, uint32_t *offset);

/* Records that the subsector update_erase_next() gave is erased */
void update_erased(update_t *u);

/* The TFTP server's open: true, and RECEIVING, for a write in octet mode
 * while READY. Anything else is refused. */
bool update_open(update_t *u, const char *mode, bool write);

/* A block of n bytes arrived. Sets *offset to where it goes in the slot,
 * or returns false, and sets too_long, if it would pass length. */
bool update_write(update_t *u, uint32_t n, uint32_t *offset);

/* The TFTP server closed the transfer, for whatever reason */
void update_close(update_t *u);

/* How a closed transfer ended. PKT_UPDATE_RECEIVED means length bytes were
 * written with no error; the caller still reads them back. */
pkt_update_state_t update_outcome(const update_t *u);

/* True if READY has waited UPDATE_READY_TIMEOUT_MS for a write request */
bool update_ready_expired(const update_t *u, uint32_t now_ms);

/* Install: accepted only for the slot of an image RECEIVED */
pkt_result_t update_install_check(const update_t *u, uint8_t slot);

/* --- On the board (update_hw.c) --- */

/* Update and Install, from linkTask */
pkt_result_t update_start(uint32_t length);
pkt_result_t update_install(uint8_t slot);

/* Runs in linkTask on every pass of its loop: one erase step, the Ready
 * timeout, or the check of a closed transfer. Returns true when it filled
 * *report, to send. */
bool update_poll(pkt_update_report_t *report);

/* After Install's acknowledgement has gone out: restarts into boot
 * stage 2, which installs the pending slot */
void update_restart(void);

#endif /* UPDATE_H */

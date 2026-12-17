/*
 * UDP link to the ground station. See link.h,
 * documentation/link_protocol.md and documentation/link_security.md.
 *
 * Received datagrams go three ways, by APID: Hello and Finish to the
 * handshake (link_handshake.c), everything else through sec_unwrap()
 * (link_secure.c) to the command handling, which sees plain packets as in
 * Slice 2. Everything sent but the Hello reply goes through sec_wrap().
 * The session's keys live only in the static tx and rx below.
 *
 * Uses lwIP's socket API, which runs in the calling thread and hands the
 * work to the tcpip thread. select() gives the receive timeout, so lwIP's
 * LWIP_SO_RCVTIMEO option can stay at its default (off).
 */
#include "link.h"

#include <stdbool.h>
#include <stdint.h>

#include "cmsis_os.h"
#include "identity.h"
#include "io_state.h"
#include "link_handshake.h"
#include "link_hello.h"
#include "link_packet.h"
#include "link_secure.h"
#include "lwip/netif.h"
#include "lwip/sockets.h"
#include "log.h"
#include "watchdog.h"
#include "monocypher.h"
#include "rng.h"
#include "update.h"

#define RX_BUF_SIZE    128u  /* larger than any valid TC: Finish is 102 */
#define TX_BUF_SIZE    (PKT_MAX_LEN + SEC_OVERHEAD)
#define NET_WAIT_MS    10u
#define RETRY_MS       1000u

/* How often to look for input changes between packets. The CANopen cycle
 * is 20 ms, so checking faster gains nothing. */
#define POLL_MS        20u

/* Defined in LWIP/App/lwip.c, which has no header declaring it */
extern struct netif gnetif;

static int sock;
static struct sockaddr_in gs;

static uint8_t rx_buf[RX_BUF_SIZE];

/* One sequence count per APID the STM32 sends */
static uint16_t seq_status;
static uint16_t seq_ack;
static uint16_t seq_hello_reply;
static uint16_t seq_update_report;

/* The handshake waiting for its Finish, and the session: one key and
 * sequence number per direction. Static, so they're wiped in one place. */
static hs_pending_t pending;
static bool session;
static sec_tx_t tx;   /* tm_key */
static sec_rx_t rx;   /* tc_key */

/* When the last Hello reached the RNG, for LINK_HELLO_GAP_MS */
static hello_gap_t hello_gap;

/* Security events since boot, logged and sent in Status, which stops each
 * at 65535. 32 bits here, so they can't wrap first. */
static uint32_t bad_tags;
static uint32_t replays;
static uint32_t failed_handshakes;

/* When the next Status is due. Starting a session makes it due at once,
 * since the first Status tells the ground station the session is up. */
static uint32_t next_status;

static uint16_t cmds_accepted;
static uint16_t cmds_rejected;

/* When the last valid TC arrived, and whether the ground station counts as
 * there. Starts lost, so the first Keep-alive logs that it was found. */
static uint32_t last_valid_tc_ms;
static bool gs_present;

/* MX_LWIP_Init runs in defaultTask. Sockets can't be used before it has
 * started the tcpip thread, and it brings the interface up as its last
 * step. */
static void wait_for_lwip(void)
{
  while (!netif_is_up(&gnetif)) {
    watchdog_checkin(WATCHDOG_LINK);
    osDelay(NET_WAIT_MS);
  }
}

static void open_socket(void)
{
  for (;;) {
    sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock >= 0) {
      struct sockaddr_in local = {
        .sin_len = sizeof(local),
        .sin_family = AF_INET,
        .sin_port = htons(LINK_UDP_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
      };
      if (bind(sock, (struct sockaddr *)&local, sizeof(local)) == 0) {
        return;
      }
      LOG_ERROR("Link: bind to port %u failed", LINK_UDP_PORT);
      (void)closesocket(sock);
    } else {
      LOG_ERROR("Link: no socket");
    }
    watchdog_checkin(WATCHDOG_LINK);
    osDelay(RETRY_MS);
  }
}

/* Waits up to timeout_ms for a datagram. Returns true if one is waiting. */
static bool wait_readable(uint32_t timeout_ms)
{
  fd_set readable;
  FD_ZERO(&readable);
  FD_SET(sock, &readable);
  struct timeval tv = {
    .tv_sec = (long)(timeout_ms / 1000u),
    .tv_usec = (long)((timeout_ms % 1000u) * 1000u),
  };
  return select(sock + 1, &readable, NULL, NULL, &tv) > 0;
}

static void send_packet(const uint8_t *buf, size_t len)
{
  if (len == 0u ||
      sendto(sock, buf, len, 0, (const struct sockaddr *)&gs,
             sizeof(gs)) < 0) {
    LOG_WARN("Link: send failed");
  }
}

static void end_session(void)
{
  sec_tx_wipe(&tx);
  sec_rx_wipe(&rx);
  session = false;
}

/* A valid TC: an authentic secured one, or a Finish that checked out */
static void valid_tc(void)
{
  last_valid_tc_ms = osKernelGetTickCount();
  if (!gs_present) {
    gs_present = true;
    LOG("Link: ground station found");
  }
}

/* Secures a plain packet and sends it. Only in a session. */
static void send_secured(const uint8_t *plain, size_t plain_len)
{
  if (!session || plain_len == 0u) {
    return;
  }
  uint8_t wire[TX_BUF_SIZE];
  size_t len = sec_wrap(&tx, plain, plain_len, wire, sizeof(wire));
  if (len == 0u) {
    /* Sequence numbers used up: at two packets a second, never */
    LOG_ERROR("Link: session ended, sequence numbers used up");
    end_session();
    return;
  }
  send_packet(wire, len);
}

static void send_status(const io_snapshot_t *io)
{
  if (!session) {
    return;   /* nothing but Hello replies until a handshake completes */
  }
  pkt_status_t s = {
    .uptime_ms = osKernelGetTickCount(),
    .inputs = io->inputs,
    .outputs = io->outputs,
    .cmds_accepted = cmds_accepted,
    .cmds_rejected = cmds_rejected,
    .bad_tags = bad_tags,
    .replays = replays,
    .failed_handshakes = failed_handshakes,
  };
  uint8_t buf[PKT_MAX_LEN];
  send_secured(buf, pkt_encode_status(buf, sizeof(buf), seq_status++, &s));
}

/* Answers a Hello through hello_answer(), which link_hello.c keeps
 * testable on the host, and sends the reply */
static void handle_hello(size_t len)
{
  uint32_t now = osKernelGetTickCount();
  uint8_t reply[HS_REPLY_LEN];
  unsigned why;
  hello_result_t r = hello_answer(&hello_gap, LINK_HELLO_GAP_MS, rx_buf, len,
                                  now, seq_hello_reply, reply, &pending,
                                  &why);
  if (hello_failed(r)) {
    failed_handshakes++;
  }
  switch (r) {
  case HELLO_ANSWERED:
    seq_hello_reply++;
    send_packet(reply, sizeof(reply));
    LOG("Link: Hello answered in %u ms", osKernelGetTickCount() - now);
    break;
  case HELLO_DROPPED:
    LOG_WARN("Link: dropped a Hello of %u bytes or another suite",
             (unsigned)len);
    break;
  case HELLO_TOO_SOON:
    LOG_WARN("Link: Hello ignored, less than %u ms after the last",
             (unsigned)LINK_HELLO_GAP_MS);
    break;
  case HELLO_RNG_ERROR:
    LOG_ERROR("Link: handshake failed, RNG error %u, %u so far", why,
              (unsigned)failed_handshakes);
    break;
  default:
    LOG_WARN("Link: handshake failed on the Hello, result %u, %u so far",
             why, (unsigned)failed_handshakes);
    break;
  }
  (void)why;   /* only read by the logs, which FW_SYSVIEW=0 removes */
}

static void handle_finish(size_t len)
{
  hs_keys_t keys;
  hs_result_t r = hs_finish(&pending, rx_buf, len, &keys);
  if (r == HS_BAD_PACKET) {
    LOG_WARN("Link: dropped a Finish of %u bytes", (unsigned)len);
    return;
  }
  if (r != HS_OK) {
    failed_handshakes++;
    LOG_WARN("Link: handshake failed on the Finish, result %u, %u so far",
             (unsigned)r, (unsigned)failed_handshakes);
    return;
  }

  /* A new session replaces the current one, if any */
  end_session();
  sec_tx_init(&tx, keys.tm_key);
  sec_rx_init(&rx, keys.tc_key);
  crypto_wipe(&keys, sizeof(keys));
  session = true;
  next_status = osKernelGetTickCount();
  LOG("Link: session started");
  valid_tc();
}

/* Carries out a plain TC, unwrapped from a secured one, and acknowledges
 * it unless the spec says to drop it */
static void handle_command(const uint8_t *plain, size_t len)
{
  pkt_tc_t tc;
  if (!pkt_decode_tc(plain, len, &tc)) {
    LOG_WARN("Link: dropped a malformed TC of %u bytes", (unsigned)len);
    return;
  }

  /* It's authentic, so the ground station is there, whatever the result */
  valid_tc();

  if (!pkt_tc_needs_ack(&tc)) {
    return;   /* a valid Keep-alive: nothing else to do */
  }

  /* Update and Install can still be refused here, as not possible now */
  bool restart = false;
  if (tc.result == PKT_RESULT_ACCEPTED) {
    switch (tc.apid) {
    case PKT_APID_UPDATE:
      tc.result = update_start(tc.length);
      break;
    case PKT_APID_INSTALL:
      tc.result = update_install(tc.slot);
      restart = tc.result == PKT_RESULT_ACCEPTED;
      break;
    default:   /* Set outputs is the only other TC */
      io_request_outputs(tc.mask, tc.value);
      LOG("Link: set outputs mask 0x%02x value 0x%02x, seq %u", tc.mask,
          tc.value, tc.seq);
      break;
    }
  }

  if (tc.result == PKT_RESULT_ACCEPTED) {
    cmds_accepted++;
  } else {
    cmds_rejected++;
    LOG_WARN("Link: rejected TC APID 0x%03x seq %u, result %u", tc.apid,
             tc.seq, (unsigned)tc.result);
  }

  pkt_cmd_ack_t ack = {
    .uptime_ms = osKernelGetTickCount(),
    .tc_apid = tc.apid,
    .tc_seq = tc.seq,
    .result = tc.result,
  };
  uint8_t buf[PKT_MAX_LEN];
  send_secured(buf, pkt_encode_cmd_ack(buf, sizeof(buf), seq_ack++, &ack));

  if (restart) {
    end_session();
    update_restart();   /* never returns */
  }
}

/* Any TC but the handshake's must be secured, so a plain command is
 * refused like a forged one */
static void handle_secured(uint16_t apid, size_t len)
{
  (void)apid;   /* only read by LOG_WARN, which FW_SYSVIEW=0 removes */
  if (!session) {
    LOG_WARN("Link: dropped TC APID 0x%03x, no session", apid);
    return;
  }
  uint8_t plain[RX_BUF_SIZE];
  size_t plain_len = 0u;
  switch (sec_unwrap(&rx, rx_buf, len, plain, sizeof(plain), &plain_len)) {
  case SEC_OK:
    handle_command(plain, plain_len);
    break;
  case SEC_REPLAY:
    replays++;
    LOG_WARN("Link: replayed TC APID 0x%03x refused, %u so far", apid,
             (unsigned)replays);
    break;
  default:   /* too short to be secured, or the tag is wrong */
    bad_tags++;
    LOG_WARN("Link: TC APID 0x%03x failed its tag, %u so far", apid,
             (unsigned)bad_tags);
    break;
  }
  crypto_wipe(plain, sizeof(plain));
}

/* Checks 2 to 5 of the spec, then routes by APID */
static void handle_datagram(size_t len)
{
  uint16_t apid;
  uint16_t seq;
  if (!pkt_check_tc_frame(rx_buf, len, &apid, &seq)) {
    LOG_WARN("Link: dropped a malformed datagram of %u bytes",
             (unsigned)len);
    return;
  }
  if (apid == PKT_APID_HELLO) {
    handle_hello(len);
  } else if (apid == PKT_APID_FINISH) {
    handle_finish(len);
  } else {
    handle_secured(apid, len);
  }
}

/* Runs the crypto layer once at startup, before the handshake uses it: an
 * ephemeral X25519 key from the RNG and an identity signature, as the
 * Hello reply will need. Logs the identity in use and the time each step
 * takes, never a key. Also shows the crypto's stack use in the next stack
 * log line. */
static void check_crypto(void)
{
  switch (identity_device_alg()) {
  case IDENTITY_ALG_ED25519:
    LOG_WARN("Link: software TEST identity key built in (LINK_TEST_KEY=1)");
    break;
  case IDENTITY_ALG_NONE:
    LOG_ERROR("Link: no device identity key, can't handshake");
    break;
  default:
    break;
  }

  uint8_t secret[32];
  uint8_t public_key[32];
  uint8_t sig[IDENTITY_SIG_LEN];
  rng_result_t rng = rng_fill(secret, sizeof(secret));
  if (rng != RNG_OK) {
    LOG_ERROR("Link: RNG error %u", (unsigned)rng);
    return;
  }

  uint32_t t0 = osKernelGetTickCount();
  crypto_x25519_public_key(public_key, secret);
  crypto_wipe(secret, sizeof(secret));
  uint32_t t1 = osKernelGetTickCount();
  bool signed_ok = identity_device_sign(sig, public_key, sizeof(public_key));
  uint32_t t2 = osKernelGetTickCount();
  /* Only read by LOG, which FW_SYSVIEW=0 removes */
  (void)t0;
  (void)t1;
  (void)t2;

  if (signed_ok) {
    LOG("Link: crypto check OK, X25519 key %u ms, signature %u ms",
        t1 - t0, t2 - t1);
  } else {
    LOG("Link: crypto check, X25519 key %u ms, no signature", t1 - t0);
  }
}

/* lwIP's EthLink thread polls the PHY and sets the netif's link flag. Reading
 * one flag byte from another task is safe: at worst it's a poll late. */
bool link_ethernet_up(void)
{
  return netif_is_link_up(&gnetif);
}

void link_run(void)
{
  gs = (struct sockaddr_in){
    .sin_len = sizeof(gs),
    .sin_family = AF_INET,
    .sin_port = htons(LINK_UDP_PORT),
    .sin_addr.s_addr = htonl((LINK_GS_IP0 << 24) | (LINK_GS_IP1 << 16) |
                             (LINK_GS_IP2 << 8) | LINK_GS_IP3),
  };

  wait_for_lwip();
  open_socket();
  LOG("Link: UDP port %u, ground station %u.%u.%u.%u", LINK_UDP_PORT,
      LINK_GS_IP0, LINK_GS_IP1, LINK_GS_IP2, LINK_GS_IP3);
  check_crypto();

  uint32_t dropped = 0u;
  (void)dropped;   /* only read by LOG_WARN, which FW_SYSVIEW=0 removes */
  uint32_t last_changes = 0u;
  next_status = osKernelGetTickCount();

  for (;;) {
    watchdog_checkin(WATCHDOG_LINK);
    /* The tick is 1 ms, so ticks and milliseconds are the same */
    uint32_t now = osKernelGetTickCount();
    int32_t until_status = (int32_t)(next_status - now);
    uint32_t wait_ms = until_status <= 0 ? 0u :
                       (uint32_t)until_status < POLL_MS ?
                       (uint32_t)until_status : POLL_MS;

    if (wait_readable(wait_ms)) {
      struct sockaddr_in from;
      socklen_t from_len = sizeof(from);
      int n = recvfrom(sock, rx_buf, sizeof(rx_buf), 0,
                       (struct sockaddr *)&from, &from_len);
      if (n >= 0) {
        /* Check 1 of the spec: only the ground station's address */
        if (from.sin_addr.s_addr == gs.sin_addr.s_addr) {
          handle_datagram((size_t)n);
        } else {
          LOG_WARN("Link: dropped datagram %u from another address",
                   (unsigned)++dropped);
        }
      }
    }

    /* Status every LINK_STATUS_MS, and at once when an input changes */
    io_snapshot_t io;
    io_get(&io);
    now = osKernelGetTickCount();
    if ((int32_t)(now - next_status) >= 0 || io.input_changes != last_changes) {
      last_changes = io.input_changes;
      send_status(&io);
      next_status = now + LINK_STATUS_MS;
    }

    /* An update in progress: one erase step, or a report to send */
    pkt_update_report_t report;
    if (update_poll(&report)) {
      uint8_t buf[PKT_MAX_LEN];
      send_secured(buf, pkt_encode_update_report(buf, sizeof(buf),
                                                 seq_update_report++,
                                                 &report));
    }

    if (gs_present && now - last_valid_tc_ms >= LINK_GS_TIMEOUT_MS) {
      gs_present = false;
      end_session();
      LOG_WARN("Link: ground station lost, no valid TC for %u ms; "
               "session ended", (unsigned)LINK_GS_TIMEOUT_MS);
    }
  }
}

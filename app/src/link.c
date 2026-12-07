/*
 * UDP link to the ground station. See link.h and
 * documentation/link_protocol.md.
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
#include "link_packet.h"
#include "lwip/netif.h"
#include "lwip/sockets.h"
#include "log.h"
#include "monocypher.h"
#include "rng.h"

#define RX_BUF_SIZE    64u   /* larger than any valid TC */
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

static void send_status(const io_snapshot_t *io)
{
  pkt_status_t s = {
    .uptime_ms = osKernelGetTickCount(),
    .inputs = io->inputs,
    .outputs = io->outputs,
    .cmds_accepted = cmds_accepted,
    .cmds_rejected = cmds_rejected,
  };
  uint8_t buf[PKT_MAX_LEN];
  send_packet(buf, pkt_encode_status(buf, sizeof(buf), seq_status++, &s));
}

/* Checks one datagram from the ground station, carries it out if it's a
 * valid command, and acknowledges it unless the spec says to drop it. */
static void handle_datagram(size_t len)
{
  pkt_tc_t tc;
  if (!pkt_decode_tc(rx_buf, len, &tc)) {
    LOG_WARN("Link: dropped a malformed datagram of %u bytes",
             (unsigned)len);
    return;
  }

  if (tc.result == PKT_RESULT_ACCEPTED) {
    last_valid_tc_ms = osKernelGetTickCount();
    if (!gs_present) {
      gs_present = true;
      LOG("Link: ground station found");
    }
  }

  if (!pkt_tc_needs_ack(&tc)) {
    return;   /* a valid Keep-alive: nothing else to do */
  }

  if (tc.result == PKT_RESULT_ACCEPTED) {
    /* Set outputs is the only other TC */
    io_request_outputs(tc.mask, tc.value);
    cmds_accepted++;
    LOG("Link: set outputs mask 0x%02x value 0x%02x, seq %u", tc.mask,
        tc.value, tc.seq);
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
  send_packet(buf, pkt_encode_cmd_ack(buf, sizeof(buf), seq_ack++, &ack));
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
  uint32_t next_status = osKernelGetTickCount();

  for (;;) {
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

    if (gs_present && now - last_valid_tc_ms >= LINK_GS_TIMEOUT_MS) {
      gs_present = false;
      LOG_WARN("Link: ground station lost, no valid TC for %u ms",
               (unsigned)LINK_GS_TIMEOUT_MS);
    }
  }
}

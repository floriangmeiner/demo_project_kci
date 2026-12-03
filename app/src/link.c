/*
 * UDP link to the ground station. See link.h.
 *
 * Uses lwIP's socket API, which runs in the calling thread and hands the
 * work to the tcpip thread. select() gives the receive timeout, so lwIP's
 * LWIP_SO_RCVTIMEO option can stay at its default (off).
 */
#include "link.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "cmsis_os.h"
#include "lwip/netif.h"
#include "lwip/sockets.h"
#include "log.h"

#define RX_BUF_SIZE    512u
#define NET_WAIT_MS    10u
#define RETRY_MS       1000u

/* Defined in LWIP/App/lwip.c, which has no header declaring it */
extern struct netif gnetif;

static uint8_t rx_buf[RX_BUF_SIZE];

/* MX_LWIP_Init runs in defaultTask. Sockets can't be used before it has
 * started the tcpip thread, and it brings the interface up as its last
 * step. */
static void wait_for_lwip(void)
{
  while (!netif_is_up(&gnetif)) {
    osDelay(NET_WAIT_MS);
  }
}

static int open_socket(void)
{
  for (;;) {
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock >= 0) {
      struct sockaddr_in local = {
        .sin_len = sizeof(local),
        .sin_family = AF_INET,
        .sin_port = htons(LINK_UDP_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
      };
      if (bind(sock, (struct sockaddr *)&local, sizeof(local)) == 0) {
        return sock;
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
static bool wait_readable(int sock, uint32_t timeout_ms)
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

void link_run(void)
{
  wait_for_lwip();
  int sock = open_socket();
  LOG("Link: listening on UDP port %u", LINK_UDP_PORT);

  const struct sockaddr_in gs = {
    .sin_len = sizeof(gs),
    .sin_family = AF_INET,
    .sin_port = htons(LINK_UDP_PORT),
    .sin_addr.s_addr = htonl((LINK_GS_IP0 << 24) | (LINK_GS_IP1 << 16) |
                             (LINK_GS_IP2 << 8) | LINK_GS_IP3),
  };
  LOG("Link: ground station is %u.%u.%u.%u port %u", LINK_GS_IP0,
      LINK_GS_IP1, LINK_GS_IP2, LINK_GS_IP3, LINK_UDP_PORT);

  uint32_t dropped = 0;
  uint32_t heartbeats = 0;
  uint32_t next_hb = osKernelGetTickCount() + LINK_HEARTBEAT_MS;

  for (;;) {
    /* The tick is 1 ms, so ticks and milliseconds are the same */
    uint32_t now = osKernelGetTickCount();
    uint32_t wait_ms = ((int32_t)(next_hb - now) > 0) ? next_hb - now : 0u;

    if (wait_readable(sock, wait_ms)) {
      struct sockaddr_in from;
      socklen_t from_len = sizeof(from);
      int n = recvfrom(sock, rx_buf, sizeof(rx_buf), 0,
                       (struct sockaddr *)&from, &from_len);
      if (n >= 0) {
        if (from.sin_addr.s_addr == gs.sin_addr.s_addr) {
          (void)sendto(sock, rx_buf, (size_t)n, 0,
                       (const struct sockaddr *)&gs, sizeof(gs));
        } else {
          LOG_WARN("Link: dropped datagram %u from another address",
                   (unsigned)++dropped);
        }
      }
    }

    now = osKernelGetTickCount();
    if ((int32_t)(now - next_hb) >= 0) {
      next_hb += LINK_HEARTBEAT_MS;
      /* After a long stall, skip the missed beats instead of bursting */
      if ((int32_t)(now - next_hb) >= 0) {
        next_hb = now + LINK_HEARTBEAT_MS;
      }
      char line[32];
      int len = snprintf(line, sizeof(line), "kepler hb %lu\n",
                         (unsigned long)heartbeats++);
      if (sendto(sock, line, (size_t)len, 0, (const struct sockaddr *)&gs,
                 sizeof(gs)) < 0) {
        LOG_WARN("Link: heartbeat send failed");
      }
    }
  }
}

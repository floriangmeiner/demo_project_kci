/*
 * UDP link to the ground station (Slice 2, unencrypted).
 *
 * The STM32 (10.1.1.123, set in CubeMX) uses UDP port LINK_UDP_PORT on both
 * ends, with the packets in documentation/link_protocol.md:
 *   - Status every LINK_STATUS_MS, and at once when a module input changes.
 *   - Set outputs from the ground station is passed to canOpenTask, and
 *     every TC is acknowledged as the spec says.
 * Datagrams from any address but the ground station's are dropped.
 *
 * The ground station is the laptop on the home network for now. Change
 * LINK_GS_IP to the Pi's address when the direct cable comes back.
 *
 * See documentation/peripheral_ETH.md.
 */
#ifndef LINK_H
#define LINK_H

/* Ground station address, as four decimal bytes */
#define LINK_GS_IP0  10u
#define LINK_GS_IP1  1u
#define LINK_GS_IP2  1u
#define LINK_GS_IP3  214u

/* The same port on both ends */
#define LINK_UDP_PORT   5005u
#define LINK_STATUS_MS  500u

#include <stdbool.h>

/* Run from linkTask. Waits for lwIP to start, then never returns. */
void link_run(void);

/* True while the Ethernet PHY reports a link (cable in, peer powered).
 * Safe to call from any task. */
bool link_ethernet_up(void);

#endif /* LINK_H */

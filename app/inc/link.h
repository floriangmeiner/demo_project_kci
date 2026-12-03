/*
 * UDP link to the ground station (Slice 2 bring-up, unencrypted).
 *
 * The STM32 (10.1.1.123, set in CubeMX) uses UDP port LINK_UDP_PORT. It sends
 * a heartbeat line to the ground station every LINK_HEARTBEAT_MS:
 *
 *   kepler hb <n>
 *
 * and answers every datagram from the ground station with an exact copy.
 * Datagrams from any other address are dropped. The telemetry packet format
 * replaces the heartbeat line.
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
#define LINK_UDP_PORT      5005u
#define LINK_HEARTBEAT_MS  1000u

/* Run from linkTask. Waits for lwIP to start, then never returns. */
void link_run(void);

#endif /* LINK_H */

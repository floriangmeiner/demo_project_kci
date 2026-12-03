/*
 * Minimal CANopen master for the Beckhoff BK5120 coupler at node ID 4.
 *
 * Every CANOPEN_CYCLE_MS it sends the outputs on RxPDO1, then a SYNC. This
 * coupler's PDOs are synchronous: at each SYNC it applies the outputs and
 * answers with its inputs on TxPDO1. Inputs and outputs are shared with
 * linkTask through io_state.h.
 *
 * No SDO and no saved configuration: NMT start is all the coupler needs.
 * It's sent at start, whenever the coupler sends a boot-up frame, and every
 * second while no inputs arrive, so a coupler powered up late, or restarted,
 * is picked up without a reset.
 *
 * Polled from canOpenTask; no CAN interrupts are used.
 *
 * See documentation/peripheral_CAN.md.
 */
#ifndef CANOPEN_MASTER_H
#define CANOPEN_MASTER_H

#include "main.h"   /* HAL CAN handle type */

#define CANOPEN_NODE_ID       4u
#define CANOPEN_CYCLE_MS      20u

/* The coupler counts as offline after this long without inputs */
#define CANOPEN_OFFLINE_MS    200u

/* Run from canOpenTask. Never returns. */
void canopen_master_run(CAN_HandleTypeDef *hcan);

#endif /* CANOPEN_MASTER_H */

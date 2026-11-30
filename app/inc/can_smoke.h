/*
 * CAN smoke test: talks to the Beckhoff BK5120 CANopen coupler on CAN1.
 *
 * Prints every step and every frame to the virtual COM port (/dev/ttyACM0,
 * 115200 8N1), and to SystemView's Terminal while it records. Temporary:
 * the CANopen master in Slice 5 replaces it.
 *
 * See documentation/peripheral_CAN.md.
 */
#ifndef CAN_SMOKE_H
#define CAN_SMOKE_H

#include "main.h"   /* HAL handle types */

/* Run from canOpenTask after the scheduler has started. Never returns. */
void can_smoke_run(CAN_HandleTypeDef *hcan, UART_HandleTypeDef *huart);

#endif /* CAN_SMOKE_H */

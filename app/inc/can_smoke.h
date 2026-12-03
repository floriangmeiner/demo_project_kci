/*
 * CAN smoke test: talks to the Beckhoff BK5120 CANopen coupler on CAN1.
 *
 * Prints every step and every frame to the virtual COM port (/dev/ttyACM0,
 * 115200 8N1), and to SystemView's Terminal while it records. Temporary:
 * the CANopen master in Slice 5 replaces it.
 *
 * Build it in with `make CAN_SMOKE=1`. The default, CAN_SMOKE=0, builds no
 * smoke test code, so canOpenTask is free for the application.
 *
 * See documentation/peripheral_CAN.md.
 */
#ifndef CAN_SMOKE_H
#define CAN_SMOKE_H

#include "main.h"   /* HAL handle types */

#ifndef CAN_SMOKE
#define CAN_SMOKE 0
#endif

#if CAN_SMOKE

/* Run from canOpenTask after the scheduler has started. Never returns. */
void can_smoke_run(CAN_HandleTypeDef *hcan, UART_HandleTypeDef *huart);

#else

static inline void can_smoke_run(CAN_HandleTypeDef *hcan,
                                 UART_HandleTypeDef *huart)
{
  (void)hcan;
  (void)huart;
}

#endif /* CAN_SMOKE */

#endif /* CAN_SMOKE_H */

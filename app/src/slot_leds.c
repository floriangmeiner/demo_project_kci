/*
 * slot_leds.c: the slot LEDs. See slot_leds.h.
 */
#include "slot_leds.h"

#include "main.h"
#include "boot_qspi.h"
#include "boot_slot.h"

/* QSPI clock = 216 MHz / (7 + 1) = 27 MHz, as update_confirm.c */
#define QSPI_PRESCALER 7u

uint8_t slot_leds_slot = BOOT_SLOT_NONE;

void slot_leds_show(void)
{
  qspi_init(QSPI_PRESCALER);
  slot_leds_slot = boot_slot_running();

  bool red = slot_leds_slot != BOOT_SLOT_A;
  bool green = slot_leds_slot != BOOT_SLOT_B;
  HAL_GPIO_WritePin(EXT_LD_RD_GPIO_Port, EXT_LD_RD_Pin,
                    red ? GPIO_PIN_SET : GPIO_PIN_RESET);
  HAL_GPIO_WritePin(EXT_LD_GN_GPIO_Port, EXT_LD_GN_Pin,
                    green ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

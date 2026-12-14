/*
 * boot_start.c: check the next signed image and start its program. See
 * boot_start.h.
 */
#include "boot_start.h"

#include "boot_jump.h"
#include "stm32f7xx.h"

/* The Cortex-M7's DWT registers are locked until this key is written to
 * the lock access register */
#define DWT_UNLOCK_KEY 0xC5ACCE55u

static void cycle_counter_on(void)
{
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->LAR = DWT_UNLOCK_KEY;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

boot_image_result_t boot_start(uint32_t image_start,
                               const boot_image_rules_t *rules,
                               boot_report_t *report)
{
  cycle_counter_on();

  boot_image_info_t info = {0};
  uint32_t start = DWT->CYCCNT;
  boot_image_result_t result =
      boot_image_check((const uint8_t *)image_start, rules, &info);
  report->check_cycles = DWT->CYCCNT - start;
  report->result = result;
  report->version = info.version;

  if (result == BOOT_IMAGE_OK) {
    boot_jump(rules->load_address);
  }
  return result;
}

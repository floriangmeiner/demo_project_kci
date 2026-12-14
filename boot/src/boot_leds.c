/*
 * boot_leds.c: the boot state LEDs and the blue button. See boot_leds.h.
 *
 * Plain register code, because the stages use no HAL. Both LEDs are on port
 * I, so one write to GPIOI's bit set/reset register switches both at the
 * same instant.
 */
#include "boot_leds.h"

#include "stm32f7xx.h"

#define LED_RED   (1u << 3)   /* PI3 */
#define LED_GREEN (1u << 2)   /* PI2 */
#define LEDS      (LED_RED | LED_GREEN)
#define BUTTON    GPIO_IDR_ID11

/* Writing a bit's upper half to BSRR turns that pin off */
#define OFF(pins) ((uint32_t)(pins) << 16)

static volatile uint32_t ms;
static volatile boot_leds_mode_t mode;

static void show(void)
{
  bool on = ((ms / BOOT_LEDS_HALF_PERIOD_MS) & 1u) == 0u;

  switch (mode) {
  case BOOT_LEDS_TOGETHER:
    GPIOI->BSRR = on ? LEDS : OFF(LEDS);
    break;
  case BOOT_LEDS_ALTERNATE:
    GPIOI->BSRR = on ? (LED_RED | OFF(LED_GREEN)) : (LED_GREEN | OFF(LED_RED));
    break;
  case BOOT_LEDS_OFF:
  default:
    GPIOI->BSRR = OFF(LEDS);
    break;
  }
}

/* Replaces the startup file's weak SysTick_Handler */
void SysTick_Handler(void)
{
  ms++;
  if (ms % BOOT_LEDS_HALF_PERIOD_MS == 0u) {
    show();
  }
}

void boot_leds_start(boot_leds_mode_t new_mode)
{
  RCC->AHB1ENR |= RCC_AHB1ENR_GPIOIEN;
  (void)RCC->AHB1ENR;  /* the clock is on before the first GPIO access */

  /* LEDs off, then PI2 and PI3 as push-pull outputs; PI11 as an input,
   * which R19 on the board pulls down */
  GPIOI->BSRR = OFF(LEDS);
  GPIOI->MODER = (GPIOI->MODER & ~(GPIO_MODER_MODER2 | GPIO_MODER_MODER3 |
                                   GPIO_MODER_MODER11)) |
                 GPIO_MODER_MODER2_0 | GPIO_MODER_MODER3_0;

  ms = 0u;
  mode = new_mode;
  show();

  /* SystemCoreClock is the 16 MHz the stages run at */
  SysTick->LOAD = SystemCoreClock / 1000u - 1u;
  SysTick->VAL = 0u;
  SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_TICKINT_Msk |
                  SysTick_CTRL_ENABLE_Msk;
}

void boot_leds_set(boot_leds_mode_t new_mode)
{
  mode = new_mode;
  show();
}

uint32_t boot_leds_ms(void)
{
  return ms;
}

bool boot_button_held(void)
{
  return (GPIOI->IDR & BUTTON) != 0u;
}

void boot_leds_stop(void)
{
  SysTick->CTRL = 0u;
  SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
  GPIOI->BSRR = OFF(LEDS);
}

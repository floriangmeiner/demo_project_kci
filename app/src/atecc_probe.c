/*
 * ATECC608 probe. See app/inc/atecc_probe.h for what it does and how to
 * build it in.
 *
 * Protocol, from the ATECC608 datasheet's I2C section:
 * - Wake: hold SDA low for at least 60 us, then wait at least 1.5 ms. At
 *   100 kHz, addressing 0x00 sends eight zero bits, which holds SDA low for
 *   about 80 us. Nothing acknowledges address 0x00, so that error is expected.
 * - The first read after a wake returns 04 11 33 43: count, status 0x11
 *   ("awake"), and the CRC.
 * - A command is written after word address 0x03: count, opcode, param1,
 *   param2 (2 bytes, little-endian), data, CRC (2 bytes, little-endian). The
 *   count covers itself through the CRC.
 * - While the chip executes a command it doesn't acknowledge its address,
 *   so the response is polled for.
 * - Writing word address 0x01 puts it to sleep.
 */
#include "atecc_probe.h"

#if ATECC_PROBE

#include <stdbool.h>
#include <stdint.h>

#include "cmsis_os.h"
#include "log.h"

#define ATECC_ADDR        (0x60u << 1)   /* HAL wants the 8-bit form */
#define WORD_SLEEP        0x01u
#define WORD_COMMAND      0x03u
#define OPCODE_INFO       0x30u
#define INFO_MODE_REVISION 0x00u
#define STATUS_AWAKE      0x11u

#define I2C_TIMEOUT_MS    10u
#define WAKE_WAIT_MS      3u     /* datasheet minimum 1.5 ms */
#define EXEC_POLL_MS      1u
#define EXEC_POLL_TRIES   20u    /* Info takes about 1 ms */
#define WAKE_TRIES        3u

static I2C_HandleTypeDef *i2c;
static UART_HandleTypeDef *uart;

/* --- Output --------------------------------------------------------------- */

typedef struct {
  char text[96];
  uint32_t len;
} line_t;

static void put_str(line_t *l, const char *s)
{
  while (*s != '\0' && l->len < sizeof(l->text) - 3u)
  {
    l->text[l->len++] = *s++;
  }
}

static void put_hex(line_t *l, uint32_t value, uint32_t digits)
{
  static const char hex[] = "0123456789ABCDEF";
  while (digits-- > 0u && l->len < sizeof(l->text) - 3u)
  {
    l->text[l->len++] = hex[(value >> (digits * 4u)) & 0xFu];
  }
}

static void put_bytes(line_t *l, const uint8_t *b, uint32_t n)
{
  for (uint32_t i = 0u; i < n; i++)
  {
    put_str(l, " ");
    put_hex(l, b[i], 2u);
  }
}

/* Sends the line to the UART and SystemView, then empties it */
static void emit(line_t *l)
{
  l->text[l->len] = '\0';
  LOG("%s", l->text);
  l->text[l->len++] = '\r';
  l->text[l->len++] = '\n';
  (void)HAL_UART_Transmit(uart, (const uint8_t *)l->text, (uint16_t)l->len,
                          50u);
  l->len = 0u;
}

static void say(const char *s)
{
  line_t l = { .len = 0u };
  put_str(&l, s);
  emit(&l);
}

static void say_i2c_error(const char *what)
{
  line_t l = { .len = 0u };
  put_str(&l, "  ");
  put_str(&l, what);
  put_str(&l, " failed, HAL I2C error 0x");
  put_hex(&l, HAL_I2C_GetError(i2c), 8u);
  emit(&l);
}

/* --- Protocol ------------------------------------------------------------- */

/* CRC-16, polynomial 0x8005, data bits taken LSB first, initial value 0.
 * The same algorithm as CryptoAuthLib's atCRC. Result is little-endian. */
static void atecc_crc(const uint8_t *data, uint32_t len, uint8_t crc[2])
{
  uint16_t reg = 0u;
  for (uint32_t i = 0u; i < len; i++)
  {
    for (uint8_t mask = 0x01u; mask != 0u; mask = (uint8_t)(mask << 1))
    {
      uint8_t data_bit = ((data[i] & mask) != 0u) ? 1u : 0u;
      uint8_t crc_bit = (uint8_t)(reg >> 15);
      reg = (uint16_t)(reg << 1);
      if (data_bit != crc_bit)
      {
        reg ^= 0x8005u;
      }
    }
  }
  crc[0] = (uint8_t)(reg & 0xFFu);
  crc[1] = (uint8_t)(reg >> 8);
}

/* A response packet is count, data, CRC; check the count and the CRC */
static bool packet_ok(const uint8_t *p, uint32_t expected_count)
{
  uint8_t crc[2];
  if (p[0] != expected_count)
  {
    return false;
  }
  atecc_crc(p, expected_count - 2u, crc);
  return crc[0] == p[expected_count - 2u] && crc[1] == p[expected_count - 1u];
}

static bool wake(void)
{
  uint8_t zero = 0x00u;
  uint8_t resp[4];

  /* Expected to fail: nothing answers address 0x00 */
  (void)HAL_I2C_Master_Transmit(i2c, 0x00u, &zero, 1u, I2C_TIMEOUT_MS);
  osDelay(WAKE_WAIT_MS);

  if (HAL_I2C_Master_Receive(i2c, ATECC_ADDR, resp, sizeof(resp),
                             I2C_TIMEOUT_MS) != HAL_OK)
  {
    say_i2c_error("Wake response read");
    return false;
  }

  line_t l = { .len = 0u };
  put_str(&l, "  Wake response:");
  put_bytes(&l, resp, sizeof(resp));
  bool ok = packet_ok(resp, 4u) && resp[1] == STATUS_AWAKE;
  put_str(&l, ok ? "  OK" : "  unexpected (want 04 11 33 43)");
  emit(&l);
  return ok;
}

static void sleep_chip(void)
{
  uint8_t word = WORD_SLEEP;
  if (HAL_I2C_Master_Transmit(i2c, ATECC_ADDR, &word, 1u, I2C_TIMEOUT_MS)
      != HAL_OK)
  {
    say_i2c_error("Sleep");
  }
}

static bool info_revision(void)
{
  uint8_t cmd[8] = {
    WORD_COMMAND,
    7u,                   /* count: itself, opcode, 3 param bytes, 2 CRC */
    OPCODE_INFO,
    INFO_MODE_REVISION,
    0x00u, 0x00u,         /* param2 */
    0u, 0u                /* CRC, filled in below */
  };
  atecc_crc(&cmd[1], 5u, &cmd[6]);

  if (HAL_I2C_Master_Transmit(i2c, ATECC_ADDR, cmd, sizeof(cmd),
                              I2C_TIMEOUT_MS) != HAL_OK)
  {
    say_i2c_error("Info command write");
    return false;
  }

  /* Revision response: count 7, 4 data bytes, CRC. An error response is
   * count 4, a status byte and the CRC, so 7 bytes covers both. */
  uint8_t resp[7];
  uint32_t tries = 0u;
  HAL_StatusTypeDef st;
  do
  {
    osDelay(EXEC_POLL_MS);
    st = HAL_I2C_Master_Receive(i2c, ATECC_ADDR, resp, sizeof(resp),
                                I2C_TIMEOUT_MS);
  } while (st != HAL_OK && ++tries < EXEC_POLL_TRIES);

  if (st != HAL_OK)
  {
    say_i2c_error("Info response read");
    return false;
  }

  line_t l = { .len = 0u };
  if (packet_ok(resp, 4u))
  {
    put_str(&l, "  Info returned error status 0x");
    put_hex(&l, resp[1], 2u);
    emit(&l);
    return false;
  }
  if (!packet_ok(resp, 7u))
  {
    put_str(&l, "  Info response bad count or CRC:");
    put_bytes(&l, resp, sizeof(resp));
    emit(&l);
    return false;
  }

  put_str(&l, "  Revision:");
  put_bytes(&l, &resp[1], 4u);
  if (resp[1] == 0x00u && resp[2] == 0x00u && resp[3] == 0x60u)
  {
    put_str(&l, "  (ATECC608 family)");
  }
  else
  {
    put_str(&l, "  (not an ATECC608 revision)");
  }
  emit(&l);
  return true;
}

/* --- Entry point ---------------------------------------------------------- */

void atecc_probe_run(I2C_HandleTypeDef *hi2c, UART_HandleTypeDef *huart)
{
  i2c = hi2c;
  uart = huart;

  say("");
  say("ATECC608 probe: I2C1, SCL PB8, SDA PB9, address 0x60, read-only");

  bool awake = false;
  for (uint32_t i = 0u; i < WAKE_TRIES && !awake; i++)
  {
    awake = wake();
    if (!awake)
    {
      /* In case it was already awake and mid-command: reset and retry */
      sleep_chip();
      osDelay(WAKE_WAIT_MS);
    }
  }

  bool pass = awake && info_revision();
  if (awake)
  {
    sleep_chip();
  }

  say(pass ? "ATECC608 probe: PASS" : "ATECC608 probe: FAIL");
  say("");
}

#endif /* ATECC_PROBE */

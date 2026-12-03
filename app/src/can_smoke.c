/*
 * CAN smoke test: talks to the Beckhoff BK5120 CANopen coupler on CAN1.
 *
 * Steps, repeated every few seconds until the coupler answers:
 *   1. Listen for a second and print whatever is on the bus.
 *   2. NMT "reset communication" to the node. It answers with a boot-up
 *      frame, about 3.8 s later, so a coupler that was already powered
 *      also shows up.
 *   3. SDO reads: device type (0x1000), and the number of digital input
 *      bytes, digital output bytes and analog outputs (0x6000, 0x6200,
 *      0x6411, sub-index 0).
 *   4. NMT "start", then node guarding to confirm the NMT state, then SDO
 *      reads of the RxPDO1 and TxPDO1 settings and the error register.
 * Then, forever: walk one digital output bit along the outputs every
 * 500 ms on RxPDO1, each followed by a SYNC (the terminals' LEDs show
 * it), and print every frame received. Every 10 s, print the CAN error
 * counters and the NMT state, and read back the outputs the coupler holds.
 *
 * This coupler's PDOs are synchronous (transmission type 1): it applies
 * outputs and sends its inputs on TxPDO1 only when a SYNC arrives.
 *
 * Output goes to the virtual COM port, and to SystemView while it records.
 * Polled throughout: no CAN interrupts are enabled.
 *
 * See documentation/peripheral_CAN.md.
 */
#include "can_smoke.h"

#if CAN_SMOKE

#include <stdbool.h>
#include <stdint.h>

#include "cmsis_os.h"
#include "log.h"

/* The coupler's node ID, set with DIP switches 1 to 6 */
#define NODE_ID             4u

/* Digital outputs on the rail: KL2012 (2) and 2 x KL2032 (4) */
#define DO_COUNT            6u

/* CANopen identifiers (CiA 301 predefined connection set) */
#define COB_NMT             0x000u
#define COB_SYNC            0x080u
#define COB_EMCY            (0x080u + NODE_ID)
#define COB_TXPDO1          (0x180u + NODE_ID)
#define COB_RXPDO1          (0x200u + NODE_ID)
#define COB_SDO_RESPONSE    (0x580u + NODE_ID)
#define COB_SDO_REQUEST     (0x600u + NODE_ID)
#define COB_BOOTUP          (0x700u + NODE_ID)

#define NMT_START           0x01u
#define NMT_RESET_COMM      0x82u

/* What the BK5120 manual says 0x1000 holds with digital inputs, digital
 * outputs and analog outputs fitted: CiA 401 (0x191), bits z, y and w. */
#define EXPECTED_DEVICE_TYPE 0x000B0191u

#define BOOTUP_TIMEOUT_MS   10000u
#define RETRY_MS            5000u
#define OUTPUT_STEP_MS      500u
#define STATUS_MS           10000u

static CAN_HandleTypeDef *can;
static UART_HandleTypeDef *uart;

/* --- Output --------------------------------------------------------------- */

typedef struct {
  char text[112];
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

static void put_dec(line_t *l, uint32_t value)
{
  char digits[10];
  uint32_t n = 0u;
  do
  {
    digits[n++] = (char)('0' + value % 10u);
    value /= 10u;
  } while (value != 0u);
  while (n > 0u && l->len < sizeof(l->text) - 3u)
  {
    l->text[l->len++] = digits[--n];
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

/* What a frame from or to this node is, for the printout */
static const char *describe(uint32_t id, uint32_t dlc, const uint8_t *d)
{
  if (id == COB_NMT && dlc == 2u)
  {
    return d[0] == NMT_START      ? "NMT start" :
           d[0] == NMT_RESET_COMM ? "NMT reset communication" : "NMT";
  }
  if (id == COB_BOOTUP)
  {
    return (dlc == 1u && d[0] == 0x00u) ? "boot-up" : "heartbeat or guarding";
  }
  if (id == COB_SYNC)         return "SYNC";
  if (id == COB_EMCY)         return "EMCY (emergency)";
  if (id == COB_TXPDO1)       return "TxPDO1: digital inputs";
  if (id == COB_RXPDO1)       return "RxPDO1: digital outputs";
  if (id == COB_SDO_REQUEST)  return "SDO request";
  if (id == COB_SDO_RESPONSE)
  {
    return d[0] == 0x80u ? "SDO abort" : "SDO response";
  }
  return "";
}

static void print_frame(const char *dir, uint32_t id, bool extended,
                        uint32_t dlc, const uint8_t *d)
{
  line_t l = { .len = 0u };
  put_str(&l, dir);
  put_str(&l, " ");
  put_hex(&l, id, extended ? 8u : 3u);
  put_str(&l, " [");
  put_dec(&l, dlc);
  put_str(&l, "]");
  for (uint32_t i = 0u; i < dlc && i < 8u; i++)
  {
    put_str(&l, " ");
    put_hex(&l, d[i], 2u);
  }
  if (!extended)
  {
    const char *what = describe(id, dlc, d);
    if (*what != '\0')
    {
      put_str(&l, "  ");
      put_str(&l, what);
    }
  }
  emit(&l);
}

/* Error status register: last error code, error counters, bus-off */
static void print_status(void)
{
  static const char *const lec_names[] = {
    "none", "stuff", "form", "ack", "recessive bit", "dominant bit", "CRC",
    "set by software"
  };
  uint32_t esr = can->Instance->ESR;
  line_t l = { .len = 0u };
  put_str(&l, "Status: TEC ");
  put_dec(&l, (esr & CAN_ESR_TEC) >> CAN_ESR_TEC_Pos);
  put_str(&l, ", REC ");
  put_dec(&l, (esr & CAN_ESR_REC) >> CAN_ESR_REC_Pos);
  put_str(&l, ", last error ");
  put_str(&l, lec_names[(esr & CAN_ESR_LEC) >> CAN_ESR_LEC_Pos]);
  if ((esr & CAN_ESR_BOFF) != 0u)       put_str(&l, ", BUS-OFF");
  else if ((esr & CAN_ESR_EPVF) != 0u)  put_str(&l, ", error passive");
  else if ((esr & CAN_ESR_EWGF) != 0u)  put_str(&l, ", error warning");
  emit(&l);
}

/* --- CAN ------------------------------------------------------------------- */

/* Takes one frame from FIFO 0 and prints it. False if the FIFO is empty. */
static bool receive(uint32_t *id, uint32_t *dlc, uint8_t d[8])
{
  CAN_RxHeaderTypeDef h;
  if (HAL_CAN_GetRxFifoFillLevel(can, CAN_RX_FIFO0) == 0u ||
      HAL_CAN_GetRxMessage(can, CAN_RX_FIFO0, &h, d) != HAL_OK)
  {
    return false;
  }
  bool extended = (h.IDE == CAN_ID_EXT);
  *id = extended ? h.ExtId : h.StdId;
  *dlc = h.DLC;
  if (h.RTR == CAN_RTR_REMOTE)
  {
    *dlc = 0u;
    print_frame("RX remote", *id, extended, h.DLC, d);
  }
  else
  {
    print_frame("RX", *id, extended, h.DLC, d);
  }
  if (extended)
  {
    *id |= 0x80000000u;   /* so it can't match a standard ID */
  }
  return true;
}

/* Prints every frame for timeout_ms, or until one with want_id arrives.
 * Pass want_id 0xFFFFFFFF to just listen. */
static bool wait_for(uint32_t want_id, uint32_t timeout_ms, uint8_t d[8],
                     uint32_t *dlc)
{
  uint32_t start = HAL_GetTick();
  do
  {
    uint32_t id;
    uint32_t n;
    uint8_t buf[8];
    while (receive(&id, &n, buf))
    {
      if (id == want_id)
      {
        for (uint32_t i = 0u; i < 8u; i++)
        {
          d[i] = buf[i];
        }
        *dlc = n;
        return true;
      }
    }
    osDelay(1);
  } while (HAL_GetTick() - start < timeout_ms);
  return false;
}

static void listen(uint32_t ms)
{
  uint8_t d[8];
  uint32_t dlc;
  (void)wait_for(0xFFFFFFFFu, ms, d, &dlc);
}

/* Sends a standard frame and waits up to 100 ms for it to go out. Without
 * an acknowledging node the controller retries forever, so abort then. */
static bool send(uint32_t id, const uint8_t *d, uint32_t dlc)
{
  CAN_TxHeaderTypeDef h = {
    .StdId = id,
    .IDE = CAN_ID_STD,
    .RTR = CAN_RTR_DATA,
    .DLC = dlc,
    .TransmitGlobalTime = DISABLE,
  };
  uint32_t mailbox;
  print_frame("TX", id, false, dlc, d);
  if (HAL_CAN_AddTxMessage(can, &h, (uint8_t *)d, &mailbox) != HAL_OK)
  {
    say("  TX failed: no free mailbox");
    return false;
  }
  uint32_t start = HAL_GetTick();
  while (HAL_CAN_IsTxMessagePending(can, mailbox) != 0u)
  {
    if (HAL_GetTick() - start >= 100u)
    {
      (void)HAL_CAN_AbortTxRequest(can, mailbox);
      say("  TX not acknowledged: is the coupler powered, wired and "
          "terminated?");
      print_status();
      return false;
    }
    osDelay(1);
  }
  return true;
}

static bool sdo_read(uint16_t index, uint8_t sub, uint32_t *value);
static void report(const char *what, uint32_t value, bool as_hex);

/* Node guarding: a remote frame on 0x704 asks the node for its NMT state.
 * The answer's low 7 bits are the state; bit 7 toggles each time. */
static void print_nmt_state(void)
{
  CAN_TxHeaderTypeDef h = {
    .StdId = COB_BOOTUP,
    .IDE = CAN_ID_STD,
    .RTR = CAN_RTR_REMOTE,
    .DLC = 1u,
    .TransmitGlobalTime = DISABLE,
  };
  uint8_t none[8] = { 0u };
  uint32_t mailbox;
  say("TX remote 704 [1]  node guarding: NMT state?");
  if (HAL_CAN_AddTxMessage(can, &h, none, &mailbox) != HAL_OK)
  {
    say("  TX failed: no free mailbox");
    return;
  }
  uint8_t d[8];
  uint32_t dlc;
  if (!wait_for(COB_BOOTUP, 500u, d, &dlc) || dlc < 1u)
  {
    say("  No node guarding answer");
    return;
  }
  uint8_t state = d[0] & 0x7Fu;
  say(state == 0x05u ? "  NMT state: operational" :
      state == 0x7Fu ? "  NMT state: pre-operational" :
      state == 0x04u ? "  NMT state: stopped" : "  NMT state: unknown");
}

/* Reads back the output byte the coupler holds (0x6200 sub-index 1) */
static void print_outputs_held(void)
{
  uint32_t v;
  if (sdo_read(0x6200u, 1u, &v))
  {
    report("Outputs held by the coupler (0x6200 sub 1)", v, true);
  }
}

static bool nmt(uint8_t command)
{
  const uint8_t d[2] = { command, (uint8_t)NODE_ID };
  return send(COB_NMT, d, 2u);
}

/* Expedited SDO upload (read) of up to 4 bytes */
static bool sdo_read(uint16_t index, uint8_t sub, uint32_t *value)
{
  const uint8_t req[8] = {
    0x40u, (uint8_t)index, (uint8_t)(index >> 8), sub, 0u, 0u, 0u, 0u
  };
  uint8_t r[8];
  uint32_t dlc;
  if (!send(COB_SDO_REQUEST, req, 8u) ||
      !wait_for(COB_SDO_RESPONSE, 500u, r, &dlc))
  {
    say("  No SDO response");
    return false;
  }
  uint32_t v = (uint32_t)r[4] | ((uint32_t)r[5] << 8) |
               ((uint32_t)r[6] << 16) | ((uint32_t)r[7] << 24);
  if (dlc != 8u || r[0] == 0x80u || (r[0] & 0xE2u) != 0x42u)
  {
    line_t l = { .len = 0u };
    put_str(&l, "  SDO read failed");
    if (r[0] == 0x80u)
    {
      put_str(&l, ", abort code 0x");
      put_hex(&l, v, 8u);
    }
    emit(&l);
    return false;
  }
  /* Bit 0 (s) set: bits 3..2 (n) say how many of the 4 bytes are unused */
  if ((r[0] & 0x01u) != 0u)
  {
    uint32_t unused = (r[0] >> 2) & 0x3u;
    v &= 0xFFFFFFFFu >> (8u * unused);
  }
  *value = v;
  return true;
}

static void report(const char *what, uint32_t value, bool as_hex)
{
  line_t l = { .len = 0u };
  put_str(&l, "  ");
  put_str(&l, what);
  put_str(&l, ": ");
  if (as_hex)
  {
    put_str(&l, "0x");
    put_hex(&l, value, 8u);
  }
  else
  {
    put_dec(&l, value);
  }
  emit(&l);
}

/* Steps 1 to 4. Returns the number of digital output bytes, or -1 if the
 * coupler didn't answer. */
static int32_t bring_up(void)
{
  uint8_t d[8];
  uint32_t dlc;
  uint32_t v;

  say("Listening for 1 s");
  listen(1000u);

  say("Resetting the node's communication; expect boot-up on 0x704");
  if (!nmt(NMT_RESET_COMM))
  {
    return -1;
  }
  /* The BK5120 takes several seconds to answer: it restarts the terminal
   * bus before reaching pre-operational and sending its boot-up frame. */
  uint32_t sent = HAL_GetTick();
  if (!wait_for(COB_BOOTUP, BOOTUP_TIMEOUT_MS, d, &dlc))
  {
    say("  No boot-up frame");
    return -1;
  }
  report("Boot-up after (ms)", HAL_GetTick() - sent, false);

  say("Reading the object dictionary");
  if (!sdo_read(0x1000u, 0u, &v))
  {
    return -1;
  }
  report("Device type (0x1000)", v, true);
  if (v != EXPECTED_DEVICE_TYPE)
  {
    say("  Not the expected 0x000B0191 (CiA 401 with DI, DO and AO)");
  }
  if (sdo_read(0x6000u, 0u, &v))
  {
    report("Digital input bytes (0x6000)", v, false);
  }
  uint32_t do_bytes = 0u;
  if (sdo_read(0x6200u, 0u, &v))
  {
    do_bytes = v;
    report("Digital output bytes (0x6200)", v, false);
  }
  if (sdo_read(0x6411u, 0u, &v))
  {
    report("Analog outputs (0x6411)", v, false);
  }

  say("Starting the node; expect its inputs on 0x184");
  if (!nmt(NMT_START))
  {
    return -1;
  }
  listen(500u);
  print_nmt_state();

  /* Diagnostics: how RxPDO1 is set up, and the coupler's error state */
  static const struct { uint16_t index; uint8_t sub; const char *name; }
  diag[] = {
    { 0x1400u, 1u, "RxPDO1 COB-ID (0x1400 sub 1)" },
    { 0x1400u, 2u, "RxPDO1 transmission type (0x1400 sub 2)" },
    { 0x1600u, 0u, "RxPDO1 mapped objects (0x1600 sub 0)" },
    { 0x1600u, 1u, "RxPDO1 first mapping (0x1600 sub 1)" },
    { 0x1800u, 1u, "TxPDO1 COB-ID (0x1800 sub 1)" },
    { 0x1800u, 2u, "TxPDO1 transmission type (0x1800 sub 2)" },
    { 0x1001u, 0u, "Error register (0x1001)" },
    { 0x1002u, 0u, "Manufacturer status (0x1002)" },
  };
  for (uint32_t i = 0u; i < sizeof(diag) / sizeof(diag[0]); i++)
  {
    if (sdo_read(diag[i].index, diag[i].sub, &v))
    {
      report(diag[i].name, v, true);
    }
  }
  return (int32_t)(do_bytes > 8u ? 8u : do_bytes);
}

void can_smoke_run(CAN_HandleTypeDef *hcan, UART_HandleTypeDef *huart)
{
  can = hcan;
  uart = huart;

  /* Let defaultTask send its boot line first; the UART isn't shared safely */
  osDelay(200);

  /* Accept every frame into FIFO 0: mask mode with an all-zero mask.
   * CAN1 owns filter banks 0 to 13; CAN2, unused, gets the rest. */
  CAN_FilterTypeDef f = {
    .FilterBank = 0u,
    .FilterMode = CAN_FILTERMODE_IDMASK,
    .FilterScale = CAN_FILTERSCALE_32BIT,
    .FilterIdHigh = 0u,
    .FilterIdLow = 0u,
    .FilterMaskIdHigh = 0u,
    .FilterMaskIdLow = 0u,
    .FilterFIFOAssignment = CAN_RX_FIFO0,
    .FilterActivation = CAN_FILTER_ENABLE,
    .SlaveStartFilterBank = 14u,
  };
  if (HAL_CAN_ConfigFilter(can, &f) != HAL_OK || HAL_CAN_Start(can) != HAL_OK)
  {
    say("CAN smoke test: CAN1 failed to start");
    for (;;)
    {
      osDelay(1000);
    }
  }
  say("CAN smoke test: CAN1 at 500 kbit/s, coupler at node ID 4");

  int32_t do_bytes;
  while ((do_bytes = bring_up()) < 0)
  {
    say("Coupler not answering; retrying in 5 s");
    listen(RETRY_MS);
  }

  if (do_bytes == 0)
  {
    say("No digital outputs reported; only printing frames");
  }
  else
  {
    say("Walking one output bit every 500 ms on 0x204, each followed by "
        "a SYNC on 0x080");
  }

  uint32_t bit = 0u;
  uint32_t last_step = HAL_GetTick();
  uint32_t last_status = last_step;
  for (;;)
  {
    listen(10u);
    uint32_t now = HAL_GetTick();
    if (do_bytes > 0 && now - last_step >= OUTPUT_STEP_MS)
    {
      last_step = now;
      uint8_t d[8] = { 0u };
      d[bit / 8u] = (uint8_t)(1u << (bit % 8u));
      (void)send(COB_RXPDO1, d, (uint32_t)do_bytes);
      /* This coupler's PDOs are set to synchronous (transmission type 1):
       * it applies outputs, and sends inputs, only when a SYNC arrives. */
      (void)send(COB_SYNC, d, 0u);
      bit = (bit + 1u) % DO_COUNT;
    }
    if (now - last_status >= STATUS_MS)
    {
      last_status = now;
      print_status();
      print_nmt_state();
      print_outputs_held();
    }
  }
}

#endif /* CAN_SMOKE */

/*
 * Minimal CANopen master. See canopen_master.h.
 */
#include "canopen_master.h"

#include <stdbool.h>
#include <stdint.h>

#include "cmsis_os.h"
#include "io_state.h"
#include "link_packet.h"   /* PKT_IO_ALL */
#include "log.h"
#include "watchdog.h"

/* CANopen identifiers (CiA 301 predefined connection set) */
#define COB_NMT          0x000u
#define COB_SYNC         0x080u
#define COB_EMCY         (0x080u + CANOPEN_NODE_ID)
#define COB_TXPDO1       (0x180u + CANOPEN_NODE_ID)
#define COB_RXPDO1       (0x200u + CANOPEN_NODE_ID)
#define COB_NMT_ERRCTL   (0x700u + CANOPEN_NODE_ID)  /* boot-up, heartbeat */

#define NMT_START        0x01u
#define NMT_START_RETRY_MS 1000u

static CAN_HandleTypeDef *can;

/* Receive only the frames we use, so FIFO 0's three slots can't be filled by
 * other traffic: 16-bit list mode, four standard IDs per filter bank. Each
 * entry is the 11-bit ID shifted left by 5, with RTR and IDE 0. CAN1 owns
 * banks 0 to 13; CAN2, unused, gets the rest. */
static bool start_can(void)
{
  CAN_FilterTypeDef f = {
    .FilterBank = 0u,
    .FilterMode = CAN_FILTERMODE_IDLIST,
    .FilterScale = CAN_FILTERSCALE_16BIT,
    .FilterIdHigh = COB_TXPDO1 << 5,
    .FilterIdLow = COB_NMT_ERRCTL << 5,
    .FilterMaskIdHigh = COB_EMCY << 5,
    .FilterMaskIdLow = COB_TXPDO1 << 5,
    .FilterFIFOAssignment = CAN_RX_FIFO0,
    .FilterActivation = CAN_FILTER_ENABLE,
    .SlaveStartFilterBank = 14u,
  };
  return HAL_CAN_ConfigFilter(can, &f) == HAL_OK &&
         HAL_CAN_Start(can) == HAL_OK;
}

/* Queues a standard data frame without waiting for it to go out. With no
 * node to acknowledge, frames stay in the mailboxes and are retried; abort
 * them so a missing coupler can't block the master once it comes back. */
static void send(uint32_t id, const uint8_t *d, uint32_t dlc)
{
  if (HAL_CAN_GetTxMailboxesFreeLevel(can) == 0u) {
    (void)HAL_CAN_AbortTxRequest(can, CAN_TX_MAILBOX0 | CAN_TX_MAILBOX1 |
                                      CAN_TX_MAILBOX2);
  }
  CAN_TxHeaderTypeDef h = {
    .StdId = id,
    .IDE = CAN_ID_STD,
    .RTR = CAN_RTR_DATA,
    .DLC = dlc,
    .TransmitGlobalTime = DISABLE,
  };
  uint32_t mailbox;
  uint8_t data[8] = { 0u };
  for (uint32_t i = 0u; i < dlc && i < 8u; i++) {
    data[i] = d[i];
  }
  (void)HAL_CAN_AddTxMessage(can, &h, data, &mailbox);
}

static void nmt_start(void)
{
  const uint8_t d[2] = { NMT_START, (uint8_t)CANOPEN_NODE_ID };
  send(COB_NMT, d, 2u);
}

void canopen_master_run(CAN_HandleTypeDef *hcan)
{
  can = hcan;
  if (!start_can()) {
    LOG_ERROR("CANopen: CAN1 failed to start");
    /* Not a hang: keep checking in, so the watchdog doesn't reset the
     * board over a fault a reset wouldn't fix */
    for (;;) {
      watchdog_checkin(WATCHDOG_CANOPEN);
      osDelay(100);
    }
  }
  LOG("CANopen: master started, node %u, cycle %u ms", CANOPEN_NODE_ID,
      CANOPEN_CYCLE_MS);

  uint8_t inputs = 0u;
  uint8_t outputs = 0u;
  bool online = false;
  uint32_t last_inputs_at = osKernelGetTickCount();
  uint32_t last_start_at = last_inputs_at;
  nmt_start();
  io_publish(inputs, outputs, online);

  uint32_t wake = osKernelGetTickCount();
  for (;;) {
    wake += CANOPEN_CYCLE_MS;
    (void)osDelayUntil(wake);
    watchdog_checkin(WATCHDOG_CANOPEN);
    uint32_t now = osKernelGetTickCount();

    /* Frames that arrived since the last cycle */
    CAN_RxHeaderTypeDef h;
    uint8_t d[8];
    while (HAL_CAN_GetRxFifoFillLevel(can, CAN_RX_FIFO0) > 0u &&
           HAL_CAN_GetRxMessage(can, CAN_RX_FIFO0, &h, d) == HAL_OK) {
      if (h.RTR != CAN_RTR_DATA) {
        continue;
      }
      if (h.StdId == COB_TXPDO1 && h.DLC >= 1u) {
        inputs = (uint8_t)(d[0] & PKT_IO_ALL);
        last_inputs_at = now;
        if (!online) {
          online = true;
          LOG("CANopen: module online, inputs 0x%02x", inputs);
        }
      } else if (h.StdId == COB_NMT_ERRCTL && h.DLC >= 1u && d[0] == 0x00u) {
        LOG_WARN("CANopen: module booted; starting it");
        nmt_start();
        last_start_at = now;
      } else if (h.StdId == COB_EMCY) {
        LOG_WARN("CANopen: EMCY %02x %02x, error register %02x", d[1], d[0],
                 d[2]);
      }
    }

    if (online && now - last_inputs_at > CANOPEN_OFFLINE_MS) {
      online = false;
      LOG_WARN("CANopen: module offline, no inputs for %u ms",
               CANOPEN_OFFLINE_MS);
    }
    if (!online && now - last_start_at >= NMT_START_RETRY_MS) {
      nmt_start();
      last_start_at = now;
    }

    (void)io_take_output_requests(&outputs);
    io_publish(inputs, outputs, online);

    /* Outputs first, so the coupler applies them at this SYNC. Sent every
     * cycle, so a restarted coupler gets them back within one cycle. */
    send(COB_RXPDO1, &outputs, 1u);
    send(COB_SYNC, d, 0u);
  }
}

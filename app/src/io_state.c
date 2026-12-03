/*
 * I/O state shared between canOpenTask and linkTask. See io_state.h.
 */
#include "io_state.h"

#include "FreeRTOS.h"
#include "task.h"

static io_snapshot_t state;
static uint8_t req_mask;
static uint8_t req_value;

void io_publish(uint8_t inputs, uint8_t outputs, bool module_online)
{
  taskENTER_CRITICAL();
  if (inputs != state.inputs) {
    state.input_changes++;
  }
  state.inputs = inputs;
  state.outputs = outputs;
  state.module_online = module_online;
  taskEXIT_CRITICAL();
}

bool io_take_output_requests(uint8_t *outputs)
{
  taskENTER_CRITICAL();
  uint8_t mask = req_mask;
  uint8_t value = req_value;
  req_mask = 0u;
  req_value = 0u;
  taskEXIT_CRITICAL();

  if (mask == 0u) {
    return false;
  }
  *outputs = (uint8_t)((*outputs & (uint8_t)~mask) | (value & mask));
  return true;
}

void io_get(io_snapshot_t *snap)
{
  taskENTER_CRITICAL();
  *snap = state;
  taskEXIT_CRITICAL();
}

void io_request_outputs(uint8_t mask, uint8_t value)
{
  taskENTER_CRITICAL();
  /* A later request wins for the outputs it names */
  req_value = (uint8_t)((req_value & (uint8_t)~mask) | (value & mask));
  req_mask |= mask;
  taskEXIT_CRITICAL();
}

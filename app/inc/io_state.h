/*
 * I/O state shared between canOpenTask and linkTask.
 *
 * canOpenTask owns the CAN module. It publishes the inputs the module last
 * sent and the outputs it last commanded, and takes output requests.
 * linkTask reads the published state for telemetry, and posts the output
 * requests it receives from the ground station.
 *
 * Output requests merge instead of queueing: a request sets the outputs in
 * its mask and leaves the others alone, so applying several at once gives
 * the same result as applying them one by one. The buffer can't fill up,
 * and canOpenTask applies everything pending at its next cycle.
 *
 * Every function takes a short critical section, so any task may call it.
 */
#ifndef IO_STATE_H
#define IO_STATE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
  uint8_t  inputs;         /* the module's TxPDO1 byte, PKT_IO bits */
  uint8_t  outputs;        /* the RxPDO1 byte last sent, PKT_IO bits */
  bool     module_online;  /* inputs arrived recently */
  uint32_t input_changes;  /* goes up each time inputs changes */
} io_snapshot_t;

/* canOpenTask */
void io_publish(uint8_t inputs, uint8_t outputs, bool module_online);
/* Applies pending requests to *outputs. Returns true if there were any. */
bool io_take_output_requests(uint8_t *outputs);

/* linkTask */
void io_get(io_snapshot_t *snap);
void io_request_outputs(uint8_t mask, uint8_t value);

#endif /* IO_STATE_H */

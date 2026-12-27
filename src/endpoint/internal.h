#ifndef RECO_ENDPOINT_INTERNAL_H
#define RECO_ENDPOINT_INTERNAL_H

#include "core/wire/control.h"
#include "endpoint/handler.h"

uint64_t endpoint_retry_time(uint64_t now);

size_t endpoint_send_control(struct endpoint *endpoint, const struct control_message *message,
                             struct endpoint_output *out);

size_t pairing_handle_packet(struct endpoint *endpoint, const struct packet_header *header,
                             const uint8_t *data, uint64_t now, struct endpoint_output *out);

size_t pairing_handle_control(struct endpoint *endpoint, const struct control_message *message,
                              uint64_t now);

size_t pairing_send_start(struct endpoint *endpoint, struct endpoint_output *out);

size_t pairing_tick(struct endpoint *endpoint, uint64_t now, struct endpoint_output *out);

size_t pairing_approve(struct endpoint *endpoint, bool yes, uint64_t now,
                       struct endpoint_output *out);

uint64_t pairing_next_tick(const struct endpoint *endpoint);

#endif

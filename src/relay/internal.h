#ifndef RECO_RELAY_INTERNAL_H
#define RECO_RELAY_INTERNAL_H

#include "core/wire/control.h"
#include "relay/relay.h"

struct relay_member *relay_find_member(struct relay *relay, const uint8_t *public_key);

bool relay_write_control(struct relay_output *out, struct relay_endpoint *to,
                         const struct control_message *message);

bool relay_same_address(const struct sockaddr_in *first, const struct sockaddr_in *second);

void relay_new_window(struct relay *relay, uint64_t now);

bool relay_within_limit(struct relay *relay, const struct sockaddr_in *from, uint64_t now);

bool relay_admit(struct relay *relay, const struct packet_header *header,
                 const struct sockaddr_in *from, uint64_t now, struct relay_output *out,
                 size_t *replies);

size_t relay_handle_join(struct relay *relay, const struct packet_header *header,
                         const uint8_t *data, const struct sockaddr_in *from, uint64_t now,
                         struct relay_output *out);

size_t relay_handle_pair(struct relay *relay, const struct packet_header *header,
                         const uint8_t *data, size_t len, const struct sockaddr_in *from,
                         uint64_t now, struct relay_output *out);

size_t relay_offer(struct relay *relay, struct relay_endpoint *sender, uint64_t now,
                   struct relay_output *out);

size_t relay_allow(struct relay *relay, struct relay_endpoint *sender,
                   const struct control_message *message, struct relay_output *out);

size_t relay_revoke(struct relay *relay, struct relay_endpoint *sender,
                    const struct control_message *message, struct relay_output *out);

#endif

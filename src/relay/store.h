#ifndef RECO_RELAY_STORE_H
#define RECO_RELAY_STORE_H

#include "relay/relay.h"

#define STORE_DEFAULT_PORT 51820
#define STORE_LOWEST_PORT 1024

int store_load(struct relay *relay, const char *path);

int store_save(const struct relay *relay, const char *path);

int store_write_invite(const char *path, const struct code *code, uint64_t until_wall_ms,
                       const char *name);

int store_read_invite(const char *path, struct code *code, uint64_t *until_wall_ms, char *name);

bool store_parse_port(const char *text, uint16_t *port);

int store_write_port(const char *path, uint16_t port);

int store_read_port(const char *path, uint16_t *port);

#endif

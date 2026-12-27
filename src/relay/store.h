#ifndef RECO_RELAY_STORE_H
#define RECO_RELAY_STORE_H

#include "relay/relay.h"

int store_load(struct relay *relay, const char *path);

int store_save(const struct relay *relay, const char *path);

int store_write_invite(const char *path, const struct code *code, uint64_t until_wall_ms,
                       const char *name);

int store_read_invite(const char *path, struct code *code, uint64_t *until_wall_ms, char *name);

#endif

#ifndef RECO_PLATFORM_VAULT_H
#define RECO_PLATFORM_VAULT_H

#include "platform/keystore.h"

#include <stddef.h>

#define VAULT_PLAIN_SIZE 512

int vault_read(const char *path, char *out, size_t cap);

int vault_write(const char *path, const char *content);

int vault_migrate(const char *path);

void vault_use(const struct keystore *keystore);

void vault_forget(void);

#endif

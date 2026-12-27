#ifndef RECO_CORE_CRYPTO_CODE_H
#define RECO_CORE_CRYPTO_CODE_H

#include <stdbool.h>
#include <stdint.h>

#define CODE_SECRET_SIZE 8
#define CODE_TICKET_LIMIT (1u << 20)
#define CODE_TEXT_SIZE 15

struct code {
    uint32_t ticket;
    char secret[CODE_SECRET_SIZE + 1];
};

void code_new_secret(struct code *code);

uint32_t code_new_ticket(void);

bool code_format(const struct code *code, char *text);

bool code_parse(const char *text, struct code *code);

void code_wipe(struct code *code);

#endif

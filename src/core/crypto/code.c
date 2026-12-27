#include "core/crypto/code.h"

#include <sodium.h>
#include <string.h>

#define TICKET_DIGITS 4
#define ALL_DIGITS (TICKET_DIGITS + CODE_SECRET_SIZE)
#define BITS_PER_DIGIT 5

static const char alphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

static int digit_value(char c) {
    if (c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }
    if (c == 'O') {
        c = '0';
    }
    if (c == 'I' || c == 'L') {
        c = '1';
    }
    const char *found = c == '\0' ? NULL : strchr(alphabet, c);
    return found == NULL ? -1 : (int)(found - alphabet);
}

void code_new_secret(struct code *code) {
    for (size_t i = 0; i < CODE_SECRET_SIZE; i++) {
        code->secret[i] = alphabet[randombytes_uniform(sizeof alphabet - 1)];
    }
    code->secret[CODE_SECRET_SIZE] = '\0';
}

uint32_t code_new_ticket(void) {
    return 1 + randombytes_uniform(CODE_TICKET_LIMIT - 1);
}

bool code_format(const struct code *code, char *text) {
    if (code->ticket == 0 || code->ticket >= CODE_TICKET_LIMIT ||
        strlen(code->secret) != CODE_SECRET_SIZE) {
        return false;
    }
    size_t at = 0;
    for (size_t i = 0; i < TICKET_DIGITS; i++) {
        size_t shift = BITS_PER_DIGIT * (TICKET_DIGITS - 1 - i);
        text[at++] = alphabet[(code->ticket >> shift) & 31u];
    }
    for (size_t i = 0; i < CODE_SECRET_SIZE; i++) {
        if (i % TICKET_DIGITS == 0) {
            text[at++] = '-';
        }
        text[at++] = code->secret[i];
    }
    text[at] = '\0';
    return true;
}

bool code_parse(const char *text, struct code *code) {
    *code = (struct code){0};
    size_t count = 0;
    for (; *text != '\0'; text++) {
        if (*text == '-' || *text == ' ') {
            continue;
        }
        int value = digit_value(*text);
        if (value < 0 || count >= ALL_DIGITS) {
            code_wipe(code);
            return false;
        }
        if (count < TICKET_DIGITS) {
            code->ticket = (code->ticket << BITS_PER_DIGIT) | (uint32_t)value;
        } else {
            code->secret[count - TICKET_DIGITS] = alphabet[value];
        }
        count++;
    }
    if (count != ALL_DIGITS || code->ticket == 0) {
        code_wipe(code);
        return false;
    }
    return true;
}

void code_wipe(struct code *code) {
    sodium_memzero(code, sizeof *code);
}

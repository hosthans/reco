#ifndef RECO_CORE_TOTP_H
#define RECO_CORE_TOTP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Codes of authenticator apps: RFC 6238 with SHA-1, 6 digits and steps of 30 seconds.
#define TOTP_SECRET_SIZE 20
#define TOTP_TEXT_SIZE 33
#define TOTP_DIGITS 6
#define TOTP_STEP_SECONDS 30

void totp_code(const uint8_t *secret, uint64_t step, char *out);

// Also takes the step before and after. A step counts once: only later ones than *last pass.
bool totp_check(const uint8_t *secret, uint64_t seconds, const uint8_t *digits, uint64_t *last);

// The secret in Base32, as authenticator apps expect it.
void totp_text(const uint8_t *secret, char *out);

#endif

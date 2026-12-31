#include "endpoint/access.h"

#include "platform/log.h"

#include <sodium.h>
#include <string.h>

#define HEADER_SIZE 2
#define CODE_RANGE 1000000

static void start_message(struct access_message *out, uint8_t kind, size_t content) {
    memset(out->data, 0, sizeof out->data);
    out->data[1] = kind;
    out->len = HEADER_SIZE + content;
}

static bool is_message(const uint8_t *data, size_t len, uint8_t kind, size_t content) {
    return len == HEADER_SIZE + content && data[0] == 0 && data[1] == kind;
}

static void drop_code(struct access *access) {
    sodium_memzero(access->code, sizeof access->code);
    access->code_channel = 0;
}

void access_new_keys(struct access *access) {
    access->verified = false;
    access->code_needed = false;
}

void access_forget(struct access *access) {
    access_new_keys(access);
    sodium_memzero(access->token, sizeof access->token);
    access->token_channel = 0;
    drop_code(access);
}

void access_hello(const struct access *access, uint32_t channel, struct access_message *out) {
    start_message(out, ACCESS_CONTINUE, ACCESS_TOKEN_SIZE);
    if (access->token_channel == channel) {
        memcpy(out->data + HEADER_SIZE, access->token, ACCESS_TOKEN_SIZE);
    }
}

bool access_enter(struct access *access, const char *digits, struct access_message *out) {
    if (!access->code_needed || strlen(digits) != ACCESS_CODE_DIGITS ||
        strspn(digits, "0123456789") != ACCESS_CODE_DIGITS) {
        return false;
    }
    start_message(out, ACCESS_CODE, ACCESS_CODE_DIGITS);
    memcpy(out->data + HEADER_SIZE, digits, ACCESS_CODE_DIGITS);
    access->code_needed = false;
    return true;
}

enum access_result access_client(struct access *access, uint32_t channel, const uint8_t *data,
                                 size_t len) {
    if (is_message(data, len, ACCESS_ACCEPTED, ACCESS_TOKEN_SIZE)) {
        bool first = !access->verified;
        memcpy(access->token, data + HEADER_SIZE, ACCESS_TOKEN_SIZE);
        access->token_channel = channel;
        access->verified = true;
        access->code_needed = false;
        return first ? ACCESS_GRANTED : ACCESS_IGNORE;
    }
    if (access->verified) {
        return ACCESS_IGNORE;
    }
    if (is_message(data, len, ACCESS_WRONG, 1)) {
        log_warn("wrong code, %u attempts left", data[HEADER_SIZE]);
    } else if (!is_message(data, len, ACCESS_NEEDED, 0) || access->code_needed) {
        return ACCESS_IGNORE;
    }
    access->code_needed = true;
    return ACCESS_PROMPT;
}

static enum access_result grant(const struct access *access, struct access_message *out) {
    start_message(out, ACCESS_ACCEPTED, ACCESS_TOKEN_SIZE);
    memcpy(out->data + HEADER_SIZE, access->token, ACCESS_TOKEN_SIZE);
    return ACCESS_REPLY;
}

static enum access_result refuse(struct access *access, uint32_t channel) {
    drop_code(access);
    access->refused_channel = channel;
    return ACCESS_REFUSE;
}

static void create_code(struct access *access, uint32_t channel, uint64_t now) {
    uint32_t value = randombytes_uniform(CODE_RANGE);
    for (size_t i = ACCESS_CODE_DIGITS; i > 0; i--) {
        access->code[i - 1] = (char)('0' + value % 10);
        value /= 10;
    }
    access->code[ACCESS_CODE_DIGITS] = '\0';
    access->code_channel = channel;
    access->code_until = now + ACCESS_CODE_LIFETIME_MS;
    access->attempts = ACCESS_ATTEMPTS;
    log_info("code for this connection: %.3s %.3s", access->code, access->code + 3);
    log_event("connection-code", access->code);
}

bool access_expired(struct access *access, uint32_t channel, uint64_t now) {
    if (channel == 0 || access->code_channel != channel || now < access->code_until) {
        return false;
    }
    log_warn("the code was not entered in time");
    refuse(access, channel);
    return true;
}

static enum access_result need_code(struct access *access, uint32_t channel, uint64_t now,
                                    struct access_message *out) {
    if (access_expired(access, channel, now)) {
        return ACCESS_REFUSE;
    }
    if (now < access->paired_until) {
        access->paired_until = 0;
        randombytes_buf(access->token, sizeof access->token);
        access->token_channel = channel;
        access->verified = true;
        log_info("accepted without a code, directly after pairing");
        return grant(access, out);
    }
    if (access->app && access->failures >= ACCESS_MAX_FAILURES && now >= access->locked_until) {
        access->failures = 0;
    }
    if (access->code_channel != channel) {
        if (access->failures >= ACCESS_MAX_FAILURES) {
            log_warn(access->app ? "too many wrong codes, codes are locked for a while"
                                 : "too many wrong codes, restart to accept codes again");
            return refuse(access, channel);
        }
        create_code(access, channel, now);
    }
    start_message(out, ACCESS_NEEDED, 0);
    return ACCESS_REPLY;
}

static enum access_result check_code(struct access *access, uint32_t channel, uint64_t now,
                                     const uint8_t *digits, struct access_message *out) {
    if (access->code_channel != channel || access_expired(access, channel, now)) {
        return need_code(access, channel, now, out);
    }
    bool shown = sodium_memcmp(digits, access->code, ACCESS_CODE_DIGITS) == 0;
    bool from_app = access->app && totp_check(access->app_secret, access->wall_ms / 1000, digits,
                                              &access->app_step);
    if (shown || from_app) {
        drop_code(access);
        randombytes_buf(access->token, sizeof access->token);
        access->token_channel = channel;
        access->failures = 0;
        access->locks = 0;
        access->verified = true;
        log_info("code accepted");
        return grant(access, out);
    }
    access->failures++;
    access->attempts--;
    log_warn("wrong code entered");
    if (access->app && access->failures >= ACCESS_MAX_FAILURES) {
        access->locked_until = now + ((uint64_t)ACCESS_LOCK_MS << access->locks);
        access->locks += access->locks < ACCESS_MAX_LOCK_DOUBLINGS ? 1u : 0u;
    }
    if (access->attempts == 0 || access->failures >= ACCESS_MAX_FAILURES) {
        return refuse(access, channel);
    }
    start_message(out, ACCESS_WRONG, 1);
    out->data[HEADER_SIZE] = (uint8_t)access->attempts;
    return ACCESS_REPLY;
}

enum access_result access_host(struct access *access, uint32_t channel, uint64_t now,
                               const uint8_t *data, size_t len, struct access_message *out) {
    if (channel == 0) {
        return ACCESS_IGNORE;
    }
    if (access->refused_channel == channel) {
        return ACCESS_REFUSE;
    }
    if (is_message(data, len, ACCESS_CONTINUE, ACCESS_TOKEN_SIZE)) {
        if (access->token_channel == channel &&
            (access->verified ||
             sodium_memcmp(data + HEADER_SIZE, access->token, ACCESS_TOKEN_SIZE) == 0)) {
            access->verified = true;
            return grant(access, out);
        }
        return need_code(access, channel, now, out);
    }
    if (is_message(data, len, ACCESS_CODE, ACCESS_CODE_DIGITS)) {
        if (access->verified) {
            return grant(access, out);
        }
        return check_code(access, channel, now, data + HEADER_SIZE, out);
    }
    return ACCESS_IGNORE;
}

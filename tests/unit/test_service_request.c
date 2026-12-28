#include "platform/service_request.h"
#include "reco/reco.h"
#include "test.h"

#include <string.h>

#define USER_DIR "C:\\data\\reco\\S-1-5-21"
#define SIZE 2048

static bool resolve(const char *path, char *out, size_t cap) {
    int n = snprintf(out, cap, "C:\\work\\%s", path);
    return n > 0 && (size_t)n < cap;
}

static enum request_result pack(const char *const *words, bool debug, char *out, size_t *len) {
    static char copies[16][128];
    char *argv[17] = {0};
    int argc = 0;
    while (words[argc] != NULL) {
        snprintf(copies[argc], sizeof copies[argc], "%s", words[argc]);
        argv[argc] = copies[argc];
        argc++;
    }
    return request_pack(argc, argv, debug, resolve, out, SIZE, len);
}

static bool command_line(const char *const *words, bool debug, char *out) {
    char request[SIZE];
    size_t len = 0;
    return pack(words, debug, request, &len) == REQUEST_SERVICE &&
           request_worker_arguments(request, len, USER_DIR, out, SIZE);
}

#define WORDS(...) ((const char *const[]){"reco", __VA_ARGS__, NULL})

static void order_and_spelling_do_not_matter(void) {
    char first[SIZE];
    char second[SIZE];
    CHECK(command_line(WORDS("host", "--events", "--listen", "0"), false, first));
    CHECK(command_line(WORDS("--events", "--listen=0", "host"), false, second));
    CHECK(strcmp(first, second) == 0);
    CHECK(strcmp(first, " \"--events\" \"--listen\" \"0\" \"host\" \"--state\" \"" USER_DIR
                        "\\default\"") == 0);
    CHECK(command_line(WORDS("--route", "192.168.1.0/24", "connect", "relay:1", "code"), false,
                       first));
    CHECK(strstr(first, "\"--route\" \"192.168.1.0/24\" \"connect\" \"relay:1\" \"code\"") != NULL);
}

static void each_directory_has_its_own_keys(void) {
    char host[SIZE];
    char again[SIZE];
    char client[SIZE];
    CHECK(command_line(WORDS("status", "--state", "my keys\\host"), false, host));
    CHECK(command_line(WORDS("--state=my keys\\host", "status"), false, again));
    CHECK(command_line(WORDS("status", "--state", "other\\host"), false, client));
    CHECK(strcmp(host, again) == 0);
    CHECK(strcmp(host, client) != 0);
    CHECK(strstr(host, "my keys") == NULL);
    CHECK(strstr(host, USER_DIR "\\") != NULL);
}

static void debug_log_and_device_name_are_passed_on(void) {
    char out[SIZE];
    CHECK(command_line(WORDS("host", "--tun", "reco1"), true, out));
    CHECK(strncmp(out, " \"--debug-log\" \"--tun\" \"reco1\" \"host\"", 36) == 0);
    CHECK(!command_line(WORDS("host", "--tun", "Ethernet"), false, out));
}

static void other_calls_stay_local(void) {
    char out[SIZE];
    size_t len = 0;
    CHECK(pack(WORDS("--version"), false, out, &len) == REQUEST_LOCAL);
    CHECK(pack(WORDS("host", "--help"), false, out, &len) == REQUEST_LOCAL);
    CHECK(pack(WORDS("host", "--unknown"), false, out, &len) == REQUEST_LOCAL);
    CHECK(pack(WORDS("nothing"), false, out, &len) == REQUEST_LOCAL);
    CHECK(pack(WORDS("--events"), false, out, &len) == REQUEST_LOCAL);
}

static bool accepted(const char *request, size_t len) {
    char out[SIZE];
    return request_worker_arguments(request, len, USER_DIR, out, sizeof out);
}

#define ACCEPTED(text) accepted(text, sizeof text)

static void the_service_refuses_what_is_not_allowed(void) {
    CHECK(ACCEPTED("status"));
    CHECK(!ACCEPTED("service-install"));
    CHECK(!ACCEPTED("--events"));
    CHECK(!ACCEPTED("status\0--worker"));
    CHECK(!ACCEPTED("status\0-x"));
    CHECK(!ACCEPTED("status\0a b"));
    CHECK(!ACCEPTED("status\0a\"b"));
    CHECK(!ACCEPTED("status\0--route\0a b"));
    CHECK(!ACCEPTED("status\0--route"));
    CHECK(!ACCEPTED("status\0--state"));
    CHECK(!ACCEPTED("status\0--help"));
    CHECK(!accepted("status", 6));
}

int main(void) {
    CHECK(reco_init() == RECO_OK);
    order_and_spelling_do_not_matter();
    each_directory_has_its_own_keys();
    debug_log_and_device_name_are_passed_on();
    other_calls_stay_local();
    the_service_refuses_what_is_not_allowed();
    return TEST_RESULT();
}

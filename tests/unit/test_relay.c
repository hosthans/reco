#include "relay/relay.h"
#include "test.h"

#include <string.h>

int main(void) {
    struct relay relay = {0};
    struct sockaddr_in first = {.sin_family = AF_INET, .sin_port = htons(1000)};
    struct sockaddr_in second = {.sin_family = AF_INET, .sin_port = htons(2000)};
    uint8_t key[RELAY_KEY_SIZE];

    // empty relay
    memset(key, 1, sizeof key);
    CHECK(relay_find(&relay, key) == NULL);

    // new entry
    struct relay_endpoint *endpoint = relay_register(&relay, key, &first, 7);
    CHECK(endpoint != NULL);
    CHECK(relay_find(&relay, key) == endpoint);

    // same key again: same entry, new values
    CHECK(relay_register(&relay, key, &second, 8) == endpoint);
    CHECK(endpoint->address.sin_port == htons(2000));
    CHECK(endpoint->key_id == 8);

    // fill the remaining entries
    for (int i = 2; i <= RELAY_MAX_ENDPOINTS; i++) {
        memset(key, i, sizeof key);
        CHECK(relay_register(&relay, key, &first, 1) != NULL);
    }

    // full table: unknown key is rejected, known key can still be updated
    memset(key, RELAY_MAX_ENDPOINTS + 1, sizeof key);
    CHECK(relay_register(&relay, key, &first, 1) == NULL);
    memset(key, 1, sizeof key);
    CHECK(relay_register(&relay, key, &first, 9) == endpoint);

    return TEST_RESULT();
}

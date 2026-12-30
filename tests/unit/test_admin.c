#include "world.h"

#include "relay/store.h"

#include <sodium.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char reply[4096];

static int admin(struct world *world, const char *a, const char *b, const char *c) {
    char first[64], second[64], third[64];
    snprintf(first, sizeof first, "%s", a);
    snprintf(second, sizeof second, "%s", b == NULL ? "" : b);
    snprintf(third, sizeof third, "%s", c == NULL ? "" : c);
    char *argv[] = {first, second, third};
    size_t argc = b == NULL ? 1 : c == NULL ? 2 : 3;
    memset(reply, 0, sizeof reply);
    FILE *text = fmemopen(reply, sizeof reply - 1, "w");
    CHECK(text != NULL);
    struct relay_output out[RELAY_ADMIN_MAX_OUTPUTS];
    size_t count = 0;
    int result = relay_admin(&world->relay, argc, argv, world->now, text, out, &count);
    fclose(text);
    for (size_t i = 0; i < count; i++) {
        push(&world->queue, &out[i], 1);
    }
    drain(world);
    return result;
}

static struct world connected_world(void) {
    struct world world = make_world(CLIENT_SEED, 0);
    world.client.tunnel = world.host.tunnel = true;
    run(&world, 3000);
    CHECK(world.client.connected && world.host.connected);
    CHECK(admin(&world, "rename", "host", "nobody") != 0);
    char id[17];
    sodium_bin2hex(id, sizeof id, world.host.identity.public_key, 8);
    CHECK(admin(&world, "rename", id, "office") == 0);
    sodium_bin2hex(id, sizeof id, world.client.identity.public_key, 8);
    id[6] = '\0';
    CHECK(admin(&world, "rename", id, "laptop") == 0);
    return world;
}

static void test_list_and_status_show_names(void) {
    struct world world = connected_world();
    CHECK(admin(&world, "list", NULL, NULL) == 0);
    CHECK(strstr(reply, "office") != NULL && strstr(reply, "laptop") != NULL);
    CHECK(strstr(reply, "online") != NULL);
    CHECK(admin(&world, "status", NULL, NULL) == 0);
    CHECK(strstr(reply, "office") != NULL && strstr(reply, "laptop") != NULL);
}

static void test_names_are_checked_and_unique(void) {
    struct world world = connected_world();
    CHECK(admin(&world, "rename", "laptop", "office") != 0);
    CHECK(admin(&world, "rename", "laptop", "a/b") != 0);
    CHECK(admin(&world, "rename", "laptop", "-x") != 0);
    CHECK(admin(&world, "rename", "laptop", "a-name-that-is-much-too-long-to-keep") != 0);
    CHECK(admin(&world, "remove", "unknown", NULL) != 0);
    CHECK(admin(&world, "remove", "", NULL) != 0);
}

static void test_a_removed_client_is_gone_at_once(void) {
    struct world world = connected_world();
    CHECK(admin(&world, "remove", "laptop", NULL) == 0);
    CHECK(relay_find(&world.relay, world.client.identity.public_key) == NULL);
    CHECK(!relay_pair_allowed(&world.relay, world.client.identity.public_key,
                              world.host.identity.public_key));
    CHECK(!world.host.connected);
    run(&world, 60000);
    CHECK(!world.client.connected && !world.host.connected);
    CHECK(relay_find(&world.relay, world.client.identity.public_key) == NULL);
    CHECK(relay_find(&world.relay, world.host.identity.public_key) != NULL);
}

static void test_a_removed_host_takes_its_clients_with_it(void) {
    struct world world = connected_world();
    CHECK(admin(&world, "remove", "office", NULL) == 0);
    run(&world, 60000);
    CHECK(!world.client.connected && !world.host.connected);
    CHECK(relay_find(&world.relay, world.host.identity.public_key) == NULL);
    CHECK(admin(&world, "list", NULL, NULL) == 0);
    CHECK(strstr(reply, "no hosts yet") != NULL);
    for (size_t i = 0; i < RELAY_MAX_MEMBERS; i++) {
        CHECK(!world.relay.members[i].used);
    }
}

static void test_names_are_stored(void) {
    struct world world = connected_world();
    char dir[] = "/tmp/reco-admin-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    char path[64];
    snprintf(path, sizeof path, "%s/relay.list", dir);
    CHECK(store_save(&world.relay, path) == 0);
    static struct relay loaded;
    CHECK(store_load(&loaded, path) == 0);
    bool office = false;
    for (size_t i = 0; i < RELAY_MAX_MEMBERS; i++) {
        office = office || strcmp(loaded.members[i].name, "office") == 0;
    }
    CHECK(office);
    CHECK(unlink(path) == 0 && rmdir(dir) == 0);
}

static void test_the_port_is_stored(void) {
    char dir[] = "/tmp/reco-port-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    char path[64];
    snprintf(path, sizeof path, "%s/port", dir);

    uint16_t port = 0;
    CHECK(store_read_port(path, &port) == 0 && port == STORE_DEFAULT_PORT);
    CHECK(store_write_port(path, 40000) == 0);
    CHECK(store_read_port(path, &port) == 0 && port == 40000);

    const char *refused[] = {"", "0", "1023", "65536", "123456", "40000x", "-1", " 4000"};
    for (size_t i = 0; i < sizeof refused / sizeof *refused; i++) {
        CHECK(!store_parse_port(refused[i], &port));
    }
    CHECK(store_parse_port("1024", &port) && port == 1024);
    CHECK(store_parse_port("65535", &port) && port == 65535);

    unlink(path);
    rmdir(dir);
}

int main(void) {
    CHECK(reco_init() == RECO_OK);
    test_list_and_status_show_names();
    test_names_are_checked_and_unique();
    test_a_removed_client_is_gone_at_once();
    test_a_removed_host_takes_its_clients_with_it();
    test_names_are_stored();
    test_the_port_is_stored();
    return TEST_RESULT();
}

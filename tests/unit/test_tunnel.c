#include "world.h"

#include <string.h>

static struct in_addr ip(const char *text) {
    struct in_addr result;
    CHECK(inet_pton(AF_INET, text, &result) == 1);
    return result;
}

static struct world tunnel_world(void) {
    struct world world = make_world(CLIENT_SEED, 0);
    world.client.tunnel = world.host.tunnel = true;
    world.client.own_address = world.host.peer_address = ip("10.77.0.2");
    world.host.own_address = world.client.peer_address = ip("10.77.0.1");
    run(&world, 3000);
    CHECK(world.client.connected && world.host.connected);
    return world;
}

enum { TCP = 6, UDP = 17, ICMP = 1, GRE = 47 };
enum { FIN = 0x01, SYN = 0x02, RST = 0x04, PSH = 0x08, ACK = 0x10, URG = 0x20 };

static void make_packet(uint8_t *packet, size_t len, const char *source, const char *destination) {
    memset(packet, 0, len);
    packet[0] = 0x45;
    packet[2] = (uint8_t)(len >> 8);
    packet[3] = (uint8_t)len;
    packet[9] = TCP;
    packet[33] = ACK;
    struct in_addr from = ip(source), to = ip(destination);
    memcpy(packet + 12, &from.s_addr, 4);
    memcpy(packet + 16, &to.s_addr, 4);
}

static void test_packets_cross_in_both_directions(void) {
    struct world world = tunnel_world();
    uint8_t packet[SESSION_MAX_PLAIN_SIZE];
    struct endpoint_output out, answer;

    make_packet(packet, sizeof packet, "10.77.0.2", "10.77.0.1");
    CHECK(endpoint_send_packet(&world.client, packet, sizeof packet, world.now, &out) == 1);
    CHECK(endpoint_handle(&world.host, out.data, out.len, &world.relay_address, world.now,
                          &answer) == 0);
    CHECK(world.host.inbound_len == sizeof packet);
    CHECK(memcmp(world.host.inbound, packet, sizeof packet) == 0);

    make_packet(packet, 40, "10.77.0.1", "10.77.0.2");
    CHECK(endpoint_send_packet(&world.host, packet, 40, world.now, &out) == 1);
    CHECK(endpoint_handle(&world.client, out.data, out.len, &world.relay_address, world.now,
                          &answer) == 0);
    CHECK(world.client.inbound_len == 40);
}

static void test_foreign_addresses_are_dropped(void) {
    struct world world = tunnel_world();
    uint8_t packet[40];
    struct endpoint_output out, answer;

    make_packet(packet, sizeof packet, "10.77.0.2", "192.168.1.1");
    CHECK(endpoint_send_packet(&world.client, packet, sizeof packet, world.now, &out) == 0);
    make_packet(packet, sizeof packet, "10.77.0.9", "10.77.0.1");
    CHECK(endpoint_send_packet(&world.client, packet, sizeof packet, world.now, &out) == 0);

    world.client.peer_address = ip("192.168.1.1");
    make_packet(packet, sizeof packet, "10.77.0.2", "192.168.1.1");
    CHECK(endpoint_send_packet(&world.client, packet, sizeof packet, world.now, &out) == 1);
    CHECK(endpoint_handle(&world.host, out.data, out.len, &world.relay_address, world.now,
                          &answer) == 0);
    CHECK(world.host.inbound_len == 0);
}

static void test_an_idle_tunnel_stays_connected(void) {
    struct world world = tunnel_world();
    uint32_t channel = world.client.channel;
    run(&world, 600000);
    CHECK(world.client.connected && world.host.connected && !world.client.failed);
    CHECK(world.client.channel == channel);
}

static bool crosses(struct world *world, struct endpoint *from, struct endpoint *to,
                    const char *source, const char *destination) {
    uint8_t packet[40];
    struct endpoint_output out, answer;
    make_packet(packet, sizeof packet, source, destination);
    if (endpoint_send_packet(from, packet, sizeof packet, world->now, &out) != 1) {
        return false;
    }
    to->inbound_len = 0;
    CHECK(endpoint_handle(to, out.data, out.len, &world->relay_address, world->now, &answer) == 0);
    return to->inbound_len == sizeof packet;
}

static void share(struct endpoint *endpoint, const char *network, uint8_t prefix) {
    endpoint->routes[endpoint->route_count++] =
        (struct route){.network = ip(network), .prefix = prefix};
}

static void test_only_shared_devices_are_reachable(void) {
    struct world world = tunnel_world();
    share(&world.host, "192.168.1.50", 32);
    share(&world.host, "192.168.2.0", 24);
    share(&world.client, "192.168.0.0", 16);

    CHECK(crosses(&world, &world.client, &world.host, "10.77.0.2", "192.168.1.50"));
    CHECK(crosses(&world, &world.host, &world.client, "192.168.1.50", "10.77.0.2"));
    CHECK(crosses(&world, &world.client, &world.host, "10.77.0.2", "192.168.2.200"));
    // the client asks for more than the host shares
    CHECK(!crosses(&world, &world.client, &world.host, "10.77.0.2", "192.168.1.51"));
    CHECK(!crosses(&world, &world.client, &world.host, "10.77.0.2", "192.168.3.1"));
    // nobody may pretend to be a shared device towards the host
    CHECK(!crosses(&world, &world.client, &world.host, "192.168.1.50", "10.77.0.1"));
}

static bool arrives(struct world *world, const char *destination, uint8_t protocol, uint16_t port,
                    uint16_t offset) {
    uint8_t packet[40];
    struct endpoint_output out, answer;
    make_packet(packet, sizeof packet, "10.77.0.2", destination);
    packet[9] = protocol;
    packet[6] = (uint8_t)((offset / 8) >> 8);
    packet[7] = (uint8_t)(offset / 8);
    packet[22] = (uint8_t)(port >> 8);
    packet[23] = (uint8_t)port;
    if (endpoint_send_packet(&world->client, packet, sizeof packet, world->now, &out) != 1) {
        return false;
    }
    world->host.inbound_len = 0;
    CHECK(endpoint_handle(&world->host, out.data, out.len, &world->relay_address, world->now,
                          &answer) == 0);
    return world->host.inbound_len == sizeof packet;
}

static void limit(struct endpoint *endpoint, uint16_t port) {
    struct route *route = &endpoint->routes[endpoint->route_count - 1];
    route->ports[route->port_count++] = port;
}

static void test_only_shared_ports_are_reachable(void) {
    struct world world = tunnel_world();
    share(&world.host, "192.168.1.0", 24);
    share(&world.host, "192.168.1.50", 32);
    limit(&world.host, 22);
    limit(&world.host, 3389);
    share(&world.client, "192.168.0.0", 16);

    CHECK(arrives(&world, "192.168.1.50", TCP, 22, 0));
    CHECK(arrives(&world, "192.168.1.50", UDP, 3389, 0));
    CHECK(arrives(&world, "192.168.1.50", ICMP, 0, 0));
    CHECK(!arrives(&world, "192.168.1.50", TCP, 80, 0));
    CHECK(!arrives(&world, "192.168.1.50", UDP, 53, 0));
    CHECK(!arrives(&world, "192.168.1.50", GRE, 22, 0));
    // a later fragment may not reach back into the header with the ports
    CHECK(!arrives(&world, "192.168.1.50", TCP, 22, 8));
    // the rest of the network has all its ports, and so has the host
    CHECK(arrives(&world, "192.168.1.51", TCP, 80, 0));
    CHECK(arrives(&world, "10.77.0.1", TCP, 80, 0));

    share(&world.host, "10.77.0.1", 32);
    limit(&world.host, 22);
    CHECK(arrives(&world, "10.77.0.1", TCP, 22, 0));
    CHECK(!arrives(&world, "10.77.0.1", TCP, 80, 0));
    CHECK(arrives(&world, "192.168.1.51", TCP, 80, 0));
}

static void test_a_host_cannot_send_from_elsewhere(void) {
    struct world world = tunnel_world();
    share(&world.host, "192.168.0.0", 16);
    CHECK(!crosses(&world, &world.host, &world.client, "192.168.1.50", "10.77.0.2"));
}

struct probe {
    const char *from;
    uint8_t protocol;
    uint8_t type;
    uint16_t source_port;
    uint16_t destination_port;
    uint16_t offset;
    uint16_t total;
};

static bool sends(struct world *world, bool from_host, const struct probe *probe) {
    uint8_t packet[64];
    struct endpoint_output out, answer;
    struct endpoint *from = from_host ? &world->host : &world->client;
    struct endpoint *to = from_host ? &world->client : &world->host;
    size_t len = probe->total != 0 ? probe->total : sizeof packet;
    make_packet(packet, sizeof packet, from_host ? probe->from : "10.77.0.2",
                from_host ? "10.77.0.2" : probe->from);
    packet[3] = (uint8_t)len;
    packet[6] = (uint8_t)(probe->offset / 8 >> 8);
    packet[7] = (uint8_t)(probe->offset / 8);
    packet[9] = probe->protocol;
    packet[33] = 0;
    if (probe->protocol == TCP) {
        packet[33] = probe->type;
    } else if (probe->protocol == ICMP) {
        packet[20] = probe->type;
    }
    if (probe->protocol != ICMP) {
        packet[20] = (uint8_t)(probe->source_port >> 8);
        packet[21] = (uint8_t)probe->source_port;
        packet[22] = (uint8_t)(probe->destination_port >> 8);
        packet[23] = (uint8_t)probe->destination_port;
    }
    CHECK(endpoint_send_packet(from, packet, sizeof packet, world->now, &out) == 1);
    to->inbound_len = 0;
    CHECK(endpoint_handle(to, out.data, out.len, &world->relay_address, world->now, &answer) == 0);
    return to->inbound_len != 0;
}

static bool reaches_client(struct world *world, struct probe probe) {
    probe.from = probe.from != NULL ? probe.from : "10.77.0.1";
    return sends(world, true, &probe);
}

static void test_the_host_cannot_open_a_connection(void) {
    struct world world = tunnel_world();
    const uint8_t refused[] = {SYN, 0, FIN, FIN | PSH | URG, SYN | RST, SYN | FIN, PSH};
    for (size_t i = 0; i < sizeof refused; i++) {
        CHECK(!reaches_client(&world, (struct probe){.protocol = TCP, .type = refused[i]}));
    }
    const uint8_t answers[] = {SYN | ACK, ACK, PSH | ACK, FIN | ACK, RST, RST | ACK};
    for (size_t i = 0; i < sizeof answers; i++) {
        CHECK(reaches_client(&world, (struct probe){.protocol = TCP, .type = answers[i]}));
    }
    struct probe syn = {.from = "10.77.0.1", .protocol = TCP, .type = SYN};
    CHECK(sends(&world, false, &syn));
    CHECK(!reaches_client(&world, (struct probe){.protocol = ICMP, .type = 8}));
    CHECK(!reaches_client(&world, (struct probe){.protocol = ICMP, .type = 5}));
    CHECK(!reaches_client(&world, (struct probe){.protocol = ICMP, .type = 13}));
    CHECK(reaches_client(&world, (struct probe){.protocol = ICMP, .type = 0}));
    CHECK(reaches_client(&world, (struct probe){.protocol = ICMP, .type = 3}));
    CHECK(!reaches_client(&world, (struct probe){.protocol = GRE}));
}

static void test_udp_only_answers(void) {
    struct world world = tunnel_world();
    struct probe answer = {.protocol = UDP, .source_port = 3389, .destination_port = 50000};
    CHECK(!reaches_client(&world, answer));

    struct probe question = {
        .from = "10.77.0.1", .protocol = UDP, .source_port = 50000, .destination_port = 3389};
    CHECK(sends(&world, false, &question));
    CHECK(reaches_client(&world, answer));
    CHECK(!reaches_client(
        &world, (struct probe){.protocol = UDP, .source_port = 3389, .destination_port = 50001}));
    CHECK(!reaches_client(
        &world, (struct probe){.protocol = UDP, .source_port = 3390, .destination_port = 50000}));

    for (unsigned minute = 1; minute < 5; minute++) {
        run(&world, 60000);
        CHECK(reaches_client(&world, answer));
    }
    run(&world, 70000);
    CHECK(!reaches_client(&world, answer));

    share(&world.host, "192.168.2.0", 24);
    share(&world.client, "192.168.2.0", 24);
    CHECK(sends(&world, false, &question));
    CHECK(reaches_client(&world, answer));
    answer.from = "192.168.2.7";
    CHECK(!reaches_client(&world, answer));
}

static void test_fragments_cannot_hide_a_connection(void) {
    struct world world = tunnel_world();
    CHECK(!reaches_client(&world, (struct probe){.protocol = TCP, .type = ACK, .total = 28}));
    CHECK(!reaches_client(&world, (struct probe){.protocol = TCP, .offset = 8}));
    CHECK(!reaches_client(&world, (struct probe){.protocol = TCP, .offset = 16}));
    CHECK(reaches_client(&world, (struct probe){.protocol = TCP, .offset = 1256}));
    CHECK(reaches_client(&world, (struct probe){.protocol = UDP, .offset = 1256}));
    CHECK(!reaches_client(&world, (struct probe){.protocol = TCP, .type = ACK, .total = 19}));
}

static void test_shared_devices_cannot_open_a_connection(void) {
    struct world world = tunnel_world();
    share(&world.host, "192.168.2.0", 24);
    share(&world.client, "192.168.2.0", 24);
    CHECK(!reaches_client(&world,
                          (struct probe){.from = "192.168.2.7", .protocol = TCP, .type = SYN}));
    CHECK(reaches_client(&world,
                         (struct probe){.from = "192.168.2.7", .protocol = TCP, .type = ACK}));
}

static void test_a_full_table_forgets_the_oldest(void) {
    struct world world = tunnel_world();
    for (unsigned port = 0; port <= FILTER_FLOWS; port++) {
        struct probe question = {.from = "10.77.0.1",
                                 .protocol = UDP,
                                 .source_port = (uint16_t)(40000 + port),
                                 .destination_port = 53};
        CHECK(sends(&world, false, &question));
        world.now += 1;
    }
    CHECK(!reaches_client(
        &world, (struct probe){.protocol = UDP, .source_port = 53, .destination_port = 40000}));
    CHECK(reaches_client(
        &world, (struct probe){.protocol = UDP, .source_port = 53, .destination_port = 40001}));
}

int main(void) {
    CHECK(reco_init() == RECO_OK);
    test_packets_cross_in_both_directions();
    test_foreign_addresses_are_dropped();
    test_an_idle_tunnel_stays_connected();
    test_only_shared_devices_are_reachable();
    test_only_shared_ports_are_reachable();
    test_a_host_cannot_send_from_elsewhere();
    test_the_host_cannot_open_a_connection();
    test_udp_only_answers();
    test_fragments_cannot_hide_a_connection();
    test_shared_devices_cannot_open_a_connection();
    test_a_full_table_forgets_the_oldest();
    return TEST_RESULT();
}

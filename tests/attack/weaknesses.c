#include "storm.h"

#include "core/wire/control.h"
#include "endpoint/internal.h"

#include "relay/internal.h"

#include <sodium.h>
#include <string.h>

#define ATTACKERS RELAY_MAX_SOURCES

static int confirmed;

static void report(bool found, const char *what) {
    printf("%s  %s\n", found ? "CONFIRMED" : "not reproduced:", what);
    confirmed += found ? 1 : 0;
}

static void limit(bool shown, const char *what) {
    printf("%s  %s\n", shown ? "LIMIT    " : "not reproduced:", what);
}

static struct sockaddr_in machine(uint32_t number) {
    struct sockaddr_in result = address(4000);
    result.sin_addr.s_addr = htonl(0xc6336400u + number);
    return result;
}

static uint64_t cookies[ATTACKERS];

static size_t junk_init(struct world *world, const struct sockaddr_in *from, uint64_t cookie,
                        struct relay_output *out) {
    uint8_t junk[PACKET_INIT_SIZE] = {0};
    struct packet_header header = {.type = PACKET_REGISTER_INIT, .key_id = 1, .counter = cookie};
    CHECK(packet_write_header(&header, junk, sizeof junk) == RECO_OK);
    return relay_handle(&world->relay, junk, sizeof junk, from, world->now, out);
}

static unsigned long attack_packets;

static void occupy_the_relay(struct world *world) {
    static uint64_t window;
    if (world->now - window < 1000) {
        return;
    }
    window = world->now;
    struct relay_output out[RELAY_MAX_OUTPUTS];
    for (uint32_t i = 0; i < RELAY_FREE_INITS; i++) {
        struct sockaddr_in faked = machine(1000 + i);
        junk_init(world, &faked, 0, out);
        attack_packets++;
    }
    for (uint32_t i = 0; i < ATTACKERS; i++) {
        struct sockaddr_in own = machine(i);
        if (junk_init(world, &own, cookies[i], out) == 1 && out[0].data[0] == PACKET_COOKIE) {
            cookies[i] = read_u64(out[0].data + 8);
        }
        attack_packets++;
    }
}

static void attack_for(struct world *world, uint64_t duration) {
    for (uint64_t end = world->now + duration; world->now < end;) {
        occupy_the_relay(world);
        run(world, 500);
    }
}

static void a_few_addresses_lock_everybody_out(void) {
    static struct world world;
    world = make_world(CLIENT_SEED, 0);
    world.client.tunnel = world.host.tunnel = true;
    run(&world, 3000);
    CHECK(world.client.connected && world.host.connected);

    attack_packets = 0;
    attack_for(&world, 400000);
    bool cut = !world.client.current.active || !world.host.current.active ||
               world.client.state != ENDPOINT_CONNECTED || world.host.state != ENDPOINT_CONNECTED;
    report(cut,
           "64 addresses, one packet per second each, timed to the second, end a running tunnel");
    printf("           client state %d, host state %d, %lu attack packets in 400 s\n",
           world.client.state, world.host.state, attack_packets);
    run(&world, 60000);
    printf("           60 s after the attack the tunnel is %s\n",
           world.client.current.active && world.host.current.active ? "back" : "still down");
}

static const struct code invite = {.ticket = 4711, .secret = "K7QM4TXR"};

static void one_packet_takes_an_invite(void) {
    static struct world world;
    world = make_world(CLIENT_SEED, 0);
    memset(world.relay.members, 0, sizeof world.relay.members);
    relay_invite(&world.relay, &invite, world.now + RELAY_INVITE_MS);

    struct code guessed = invite;
    memcpy(guessed.secret, "00000000", CODE_SECRET_SIZE);
    static struct exchange stranger;
    CHECK(exchange_start(&stranger, EXCHANGE_JOIN, &guessed, keypair(STRANGER_SEED).public_key) ==
          RECO_OK);
    struct sockaddr_in from = machine(7);
    struct relay_output out[RELAY_MAX_OUTPUTS];
    CHECK(relay_handle(&world.relay, stranger.start, PACKET_EXCHANGE_SIZE, &from, world.now, out) ==
          1);

    endpoint_start_join(&world.host, &invite);
    run(&world, 90000);
    limit(world.host.failed && relay_find(&world.relay, world.host.identity.public_key) == NULL,
          "one packet with the right ticket (20 bits) and no secret burns an invite");
}

static void three_packets_end_the_offer_of_a_host(void) {
    static struct world world;
    world = make_world(CLIENT_SEED, 0);
    memset(world.host.peer, 0, NOISE_KEY_SIZE);
    world.client.state = ENDPOINT_CLOSED;
    endpoint_start_offer(&world.host);

    unsigned taken = 0;
    static struct exchange stranger;
    for (int i = 0; i < 2000 && world.host.state != ENDPOINT_CLOSED; i++) {
        run(&world, 1000);
        uint32_t ticket = world.host.pairing.code.ticket;
        if (ticket == 0 || world.host.pairing.exchange.answered) {
            continue;
        }
        struct code guessed = {.ticket = ticket, .secret = "00000000"};
        exchange_wipe(&stranger);
        CHECK(exchange_start(&stranger, EXCHANGE_PAIR, &guessed,
                             keypair(STRANGER_SEED).public_key) == RECO_OK);
        struct sockaddr_in from = machine(7);
        struct relay_output out[RELAY_MAX_OUTPUTS];
        push(&world.queue, out,
             relay_handle(&world.relay, stranger.start, PACKET_EXCHANGE_SIZE, &from, world.now,
                          out));
        struct relay_output reply = world.queue.packets[world.queue.first];
        world.queue.count = 0;
        struct endpoint_output answer;
        CHECK(endpoint_handle(&world.host, reply.data, reply.len, &world.relay_address, world.now,
                              &answer) == 1);
        taken++;
    }
    limit(world.host.failed && taken <= ENDPOINT_MAX_PAIR_FAILURES,
          "a stranger who hits the tickets makes the host give up offering");
    printf("           %u packets, but the demonstration is handed each ticket\n", taken);
}

static void a_held_back_packet_moves_the_address(void) {
    static struct world world;
    world = make_world(CLIENT_SEED, 0);
    world.client.tunnel = world.host.tunnel = true;
    run(&world, 3000);
    struct control_message ping = {.kind = CONTROL_PING};
    struct endpoint_output held;
    CHECK(endpoint_send_control(&world.client, &ping, &held) == 1);

    struct sockaddr_in thief = machine(9);
    struct relay_output out[RELAY_MAX_OUTPUTS];
    CHECK(relay_handle(&world.relay, held.data, held.len, &thief, world.now, out) == 1);
    const struct relay_endpoint *client =
        relay_find(&world.relay, world.client.identity.public_key);
    limit(relay_same_address(&client->address, &thief),
          "who can hold back one packet of a client redirects what the relay sends to it");
    run(&world, 60000);
    printf("           after 60 s the client is %s, content stayed encrypted\n",
           relay_same_address(&client->address, &thief) ? "still redirected" : "back");
}

static double chance_to_hit(unsigned per_second, unsigned seconds) {
    double share = (double)per_second * seconds / (CODE_TICKET_LIMIT - 1);
    return 100 * (share < 1 ? share : 1);
}

static void odds_of_hitting_a_ticket(void) {
    unsigned one = RELAY_FREE_INITS + RELAY_INITS_PER_SOURCE;
    unsigned many = RELAY_FREE_INITS + RELAY_MAX_SOURCES * RELAY_INITS_PER_SOURCE;
    unsigned invite_seconds = RELAY_INVITE_MS / 1000;
    unsigned offer_seconds = RELAY_OFFER_MS / 1000;
    printf("           chance to hit an invite: 1 address %.1f %%, 64 addresses %.0f %%\n",
           chance_to_hit(one, invite_seconds), chance_to_hit(many, invite_seconds));
    printf("           chance to hit an offer:  1 address %.1f %%, 64 addresses %.0f %%\n",
           chance_to_hit(one, offer_seconds), chance_to_hit(many, offer_seconds));
}

static void unsynchronised_senders(unsigned per_second) {
    static struct world world;
    world = make_world(CLIENT_SEED, 0);
    struct relay_output out[RELAY_MAX_OUTPUTS];
    unsigned period = 1000 / per_second;
    unsigned phase[ATTACKERS];
    for (uint32_t i = 0; i < ATTACKERS; i++) {
        struct sockaddr_in own = machine(i);
        phase[i] = randombytes_uniform(period);
        world.relay.free_inits = RELAY_FREE_INITS;
        world.relay.rate_window = world.now;
        CHECK(junk_init(&world, &own, 0, out) == 1 && out[0].data[0] == PACKET_COOKIE);
        cookies[i] = read_u64(out[0].data + 8);
    }
    struct sockaddr_in honest = machine(500);
    CHECK(junk_init(&world, &honest, 0, out) == 1);
    uint64_t honest_cookie = read_u64(out[0].data + 8);

    unsigned tried = 0;
    unsigned refused = 0;
    uint64_t next = world.now + 1000;
    for (uint64_t end = world.now + 100000; world.now < end; world.now++) {
        for (uint32_t i = 0; i < ATTACKERS; i++) {
            if (world.now % period == phase[i]) {
                struct sockaddr_in own = machine(i);
                junk_init(&world, &own, cookies[i], out);
            }
        }
        if (world.now == next) {
            struct packet_header header = {.type = PACKET_REGISTER_INIT, .counter = honest_cookie};
            size_t replies = 0;
            tried++;
            refused +=
                relay_admit(&world.relay, &header, &honest, world.now, out, &replies) ? 0u : 1u;
            next += 1000 + randombytes_uniform(1000);
        }
    }
    printf("           %3u packets/s per address, not synchronised: %u of %u honest tries "
           "refused\n",
           per_second, refused, tried);
}

static void forged_cookies_make_a_pairing_client_talk(void) {
    static struct world world;
    world = make_world(CLIENT_SEED, 0);
    static const struct code code = {.ticket = 5, .secret = "K7QM4TXR"};
    endpoint_start_pair(&world.client, &code);
    struct endpoint_output start;
    CHECK(endpoint_tick(&world.client, world.now, &start) == 1);
    size_t in = 0;
    size_t sent = 0;
    for (uint64_t value = 1; value <= 100; value++) {
        struct packet_header header = {.type = PACKET_COOKIE, .channel = 5, .counter = value};
        uint8_t cookie[PACKET_HEADER_SIZE];
        CHECK(packet_write_header(&header, cookie, sizeof cookie) == RECO_OK);
        struct endpoint_output out;
        if (endpoint_handle(&world.client, cookie, sizeof cookie, &world.relay_address, world.now,
                            &out) == 1) {
            sent += out.len;
        }
        in += sizeof cookie;
    }
    limit(sent > in, "forged cookies with the address of the relay make a pairing client send");
    printf("           %zu bytes in, %zu bytes out to the real relay\n", in, sent);
}

static void a_relay_can_hide_the_pair_code(void) {
    static struct world world;
    world = make_world(CLIENT_SEED, 0);
    world.client.state = ENDPOINT_CLOSED;
    run(&world, 1000);
    endpoint_start_offer(&world.host);
    struct control_message slot = {.kind = CONTROL_SLOT, .channel = CODE_TICKET_LIMIT};
    struct relay_endpoint *host = relay_find(&world.relay, world.host.identity.public_key);
    CHECK(host != NULL);
    struct relay_output packet;
    CHECK(relay_write_control(&packet, host, &slot));
    struct endpoint_output out;
    CHECK(endpoint_handle(&world.host, packet.data, packet.len, &world.relay_address, world.now,
                          &out) == 0);
    bool hidden = world.host.pairing.code.ticket == CODE_TICKET_LIMIT;
    limit(hidden, "a hostile relay can name a ticket that no code can show");
    run(&world, ENDPOINT_OFFER_MS + 10000);
    printf("           after 5 minutes the host %s a usable ticket again\n",
           world.host.pairing.code.ticket != 0 && world.host.pairing.code.ticket < CODE_TICKET_LIMIT
               ? "has"
               : "has no");
}

int main(void) {
    CHECK(reco_init() == RECO_OK);
    a_few_addresses_lock_everybody_out();
    unsynchronised_senders(1);
    unsynchronised_senders(10);
    unsynchronised_senders(100);
    one_packet_takes_an_invite();
    three_packets_end_the_offer_of_a_host();
    odds_of_hitting_a_ticket();
    a_held_back_packet_moves_the_address();
    forged_cookies_make_a_pairing_client_talk();
    a_relay_can_hide_the_pair_code();
    if (checks_failed != 0) {
        fprintf(stderr, "the demonstration itself is broken\n");
        return 2;
    }
    printf("%d fixable weaknesses confirmed, limits do not count\n", confirmed);
    return confirmed != 0;
}

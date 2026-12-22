/*
 * Cardboard Engine - networking: in-process network simulator, non-blocking
 * UDP transport, reliable ordered channels with fragmentation, RPCs and
 * server-authoritative replication.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

#if !defined(CE_PLATFORM_PS5) && !defined(CE_NO_SOCKETS)
#define NET_USE_SOCKETS 1
#include <errno.h>
#include <fcntl.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#else
#define NET_USE_SOCKETS 0
#endif

#define NET_VERSION 1
#define NET_PKT_CONNECT 1
#define NET_PKT_ACCEPT 2
#define NET_PKT_DATA 3
#define NET_PKT_DISCONNECT 4
#define NET_PKT_PING 5
#define NET_PKT_PONG 6
#define NET_PKT_ACK 7

#define NET_FLAG_RELIABLE 0x01
#define NET_MSG_USER 0
#define NET_MSG_RPC 1
#define NET_MSG_REPLICATION 2
#define NET_MSG_FLAG_FRAGMENTED 0x02

#define NET_PKT_HDR 15     /* ver, type, flags, seq, ack, ack_bits */
#define NET_UNREL_HDR 7    /* ver, type, flags, seq */
#define NET_MSG_HDR 9      /* kind, channel, flags, chan_seq, len */
#define NET_FRAG_HDR 12    /* frag_id, frag_index, frag_count, total_size */
#define NET_MAX_PAYLOAD (CE_NET_MTU - NET_PKT_HDR)
#define NET_MAX_FRAG_DATA (NET_MAX_PAYLOAD - NET_MSG_HDR - NET_FRAG_HDR)
#define NET_MAX_UNREL_DATA (CE_NET_MTU - NET_UNREL_HDR - NET_MSG_HDR)

#define NET_SIM_NAME 64
#define NET_ENDPOINT_CAP 128
#define NET_SIM_QUEUE_CAP 1024
#define NET_INBOX_CAP 256
#define NET_SENT_CAP 256
#define NET_REORDER_CAP 128
#define NET_REASSEMBLY_CAP 32
#define NET_RPC_CAP 64
#define NET_RPC_NAME 64
#define NET_ACK_HDR 11 /* ver, type, ack, ack_bits */

#define NET_PEER_TIMEOUT 10.0
#define NET_CONNECT_TIMEOUT 10.0
#define NET_CONNECT_RETRY 0.15
#define NET_PING_INTERVAL 0.5
#define NET_RTO_MIN 0.08
#define NET_RTO_MAX 1.0

/* --- little-endian helpers ----------------------------------------------- */

static void net_put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void net_put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t net_get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static uint16_t net_get_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint64_t net_get_u64(const uint8_t *p)
{
    return (uint64_t)net_get_u32(p) | ((uint64_t)net_get_u32(p + 4) << 32);
}

static float net_get_f32(const uint8_t *p)
{
    uint32_t bits = net_get_u32(p);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static bool net_finite(float v)
{
    return isfinite(v);
}

static float net_clampf(float v, float lo, float hi)
{
    if (!net_finite(v))
        return lo;
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

/* --- simulator ----------------------------------------------------------- */

typedef struct net_sim_packet {
    bool used;
    double due;
    char to[NET_SIM_NAME];
    char from[NET_SIM_NAME];
    uint16_t size;
    uint8_t data[CE_NET_MTU];
} net_sim_packet;

typedef struct net_endpoint {
    bool used;
    char name[NET_SIM_NAME];
    ce_net_node *node;
} net_endpoint;

struct ce_netsim {
    double time;
    float latency;
    float jitter;
    float loss;
    float duplicate;
    uint32_t rng;
    net_endpoint endpoints[NET_ENDPOINT_CAP];
    net_sim_packet queue[NET_SIM_QUEUE_CAP];
};

static uint32_t net_rand(ce_netsim *sim)
{
    uint32_t x = sim->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    sim->rng = x;
    return x;
}

static float net_rand_unit(ce_netsim *sim)
{
    return (float)(net_rand(sim) >> 8) * (1.0f / 16777216.0f);
}

ce_netsim *ce_netsim_create(uint32_t seed)
{
    ce_netsim *sim = (ce_netsim *)calloc(1, sizeof(*sim));
    if (sim == NULL) {
        CE_ERROR("net: failed to allocate simulator");
        return NULL;
    }
    sim->latency = 0.05f;
    sim->rng = seed != 0u ? seed : 0x9E3779B9u;
    return sim;
}

void ce_netsim_destroy(ce_netsim *sim)
{
    free(sim);
}

void ce_netsim_set_latency(ce_netsim *sim, float seconds)
{
    if (sim != NULL && net_finite(seconds))
        sim->latency = net_clampf(seconds, 0.0f, 10.0f);
}

void ce_netsim_set_jitter(ce_netsim *sim, float seconds)
{
    if (sim != NULL && net_finite(seconds))
        sim->jitter = net_clampf(seconds, 0.0f, 10.0f);
}

void ce_netsim_set_loss(ce_netsim *sim, float probability)
{
    if (sim != NULL && net_finite(probability))
        sim->loss = net_clampf(probability, 0.0f, 1.0f);
}

void ce_netsim_set_duplicate(ce_netsim *sim, float probability)
{
    if (sim != NULL && net_finite(probability))
        sim->duplicate = net_clampf(probability, 0.0f, 1.0f);
}

float ce_netsim_latency(const ce_netsim *sim)
{
    return sim != NULL ? sim->latency : 0.0f;
}

static void net_sim_enqueue(ce_netsim *sim, const char *to, const char *from,
                            const uint8_t *data, size_t size, double due)
{
    if (size > CE_NET_MTU)
        return;
    for (int i = 0; i < NET_SIM_QUEUE_CAP; ++i) {
        net_sim_packet *pkt = &sim->queue[i];
        if (pkt->used)
            continue;
        pkt->used = true;
        pkt->due = due;
        snprintf(pkt->to, sizeof(pkt->to), "%s", to);
        snprintf(pkt->from, sizeof(pkt->from), "%s", from);
        pkt->size = (uint16_t)size;
        if (size > 0)
            memcpy(pkt->data, data, size);
        return;
    }
}

/* Called by a node to put a packet on the simulated network. */
static void net_sim_send(ce_netsim *sim, const char *to, const char *from,
                         const uint8_t *data, size_t size)
{
    if (size == 0 || size > CE_NET_MTU)
        return;
    bool target_exists = false;
    for (int i = 0; i < NET_ENDPOINT_CAP; ++i) {
        if (sim->endpoints[i].used && strcmp(sim->endpoints[i].name, to) == 0) {
            target_exists = true;
            break;
        }
    }
    if (!target_exists)
        return;
    if (sim->loss > 0.0f && net_rand_unit(sim) < sim->loss)
        return;
    float delay = sim->latency;
    if (sim->jitter > 0.0f)
        delay += net_rand_unit(sim) * sim->jitter;
    double due = sim->time + (double)delay;
    net_sim_enqueue(sim, to, from, data, size, due);
    if (sim->duplicate > 0.0f && net_rand_unit(sim) < sim->duplicate)
        net_sim_enqueue(sim, to, from, data, size, due + 0.005);
}

static void net_node_push_inbox(ce_net_node *node, const char *from,
                                const uint8_t *data, size_t size);

void ce_netsim_advance(ce_netsim *sim, float dt)
{
    if (sim == NULL || !net_finite(dt) || dt <= 0.0f)
        return;
    sim->time += (double)dt;
    for (int i = 0; i < NET_SIM_QUEUE_CAP; ++i) {
        net_sim_packet *pkt = &sim->queue[i];
        if (!pkt->used || pkt->due > sim->time)
            continue;
        for (int e = 0; e < NET_ENDPOINT_CAP; ++e) {
            net_endpoint *ep = &sim->endpoints[e];
            if (ep->used && ep->node != NULL && strcmp(ep->name, pkt->to) == 0) {
                net_node_push_inbox(ep->node, pkt->from, pkt->data, pkt->size);
                break;
            }
        }
        pkt->used = false;
    }
}

/* --- node structures ----------------------------------------------------- */

typedef struct net_inbox_packet {
    char from[NET_SIM_NAME];
    uint16_t size;
    uint8_t data[CE_NET_MTU];
} net_inbox_packet;

typedef struct net_peer {
    bool active;
    int id;
    char name[NET_SIM_NAME];
    double last_recv;
    double last_ping;
    uint32_t ping_id;
    float rtt;
    uint32_t recv_seq;
    uint32_t recv_bits;
    bool have_recv;
    uint32_t recv_unrel;
    bool have_unrel;
    uint32_t next_chan_seq[CE_NET_CHANNEL_COUNT];
    uint32_t out_chan_seq[CE_NET_CHANNEL_COUNT];
    float rto;
#if NET_USE_SOCKETS
    struct sockaddr_in addr;
    bool have_addr;
#endif
} net_peer;

typedef struct net_sent {
    bool active;
    int peer;
    uint32_t seq;
    double sent_time;
    double last_send;
    uint16_t payload_size;
    uint8_t payload[NET_MAX_PAYLOAD];
} net_sent;

typedef struct net_reorder {
    bool used;
    int peer;
    int channel;
    uint32_t seq;
    uint8_t kind;
    size_t size;
    uint8_t *data;
} net_reorder;

typedef struct net_frag {
    bool used;
    int peer;
    uint32_t frag_id;
    int channel;
    uint8_t kind;
    uint32_t chan_seq;
    uint32_t total_size;
    uint16_t frag_count;
    uint16_t received;
    uint64_t bitmap;
    uint8_t *data;
} net_frag;

typedef struct net_rpc_entry {
    bool used;
    char name[NET_RPC_NAME];
    ce_net_rpc_fn fn;
    void *user;
} net_rpc_entry;

struct ce_net_replication {
    ce_net_node *node;
    int property_count;
    size_t property_sizes[CE_NET_REPLICATION_MAX_PROPERTIES];
    ce_net_rep_spawn_fn on_spawn;
    ce_net_rep_despawn_fn on_despawn;
    ce_net_rep_state_fn on_state;
    void *user;
    uint32_t next_entity;
    struct {
        bool used;
        uint32_t id;
        int type;
        uint8_t *values[CE_NET_REPLICATION_MAX_PROPERTIES];
        bool stored[CE_NET_REPLICATION_MAX_PROPERTIES];
        bool dirty[CE_NET_REPLICATION_MAX_PROPERTIES];
        bool spawn_pending;
    } entities[CE_NET_REPLICATION_MAX_ENTITIES];
};

struct ce_net_node {
    ce_netsim *sim;
    char address[NET_SIM_NAME];
    ce_net_event_fn events;
    void *user;
    bool is_server;
    bool listening;
    bool connecting;
    bool connected;
    int local_id;
    int next_client_id;
    double time;
    double created_at;

    char target_name[NET_SIM_NAME];
    uint32_t connect_nonce;
    double connect_started;
    double connect_last_send;

    net_peer peers[CE_NET_MAX_PEERS + 1];
    net_inbox_packet inbox[NET_INBOX_CAP];
    int inbox_head;
    int inbox_count;

    uint32_t out_packet_seq;
    uint32_t out_unrel_seq;
    uint32_t next_frag_id;
    net_sent sent[NET_SENT_CAP];
    net_reorder reorder[NET_REORDER_CAP];
    net_frag frags[NET_REASSEMBLY_CAP];
    net_rpc_entry rpcs[NET_RPC_CAP];
    ce_net_replication *replication;
    ce_net_stats stats;

#if NET_USE_SOCKETS
    int sock;
    int bound_port;
    struct sockaddr_in server_addr;
    bool have_server_addr;
#endif
};

/* Forward declarations. */
static void net_peer_reset(ce_net_node *node, int peer_id);
static void net_peer_clear_streams(ce_net_node *node, int peer_id);
static bool net_send_kind(ce_net_node *node, int peer, int channel, uint8_t kind,
                          const uint8_t *data, size_t size, bool reliable);
static void net_rep_handle(ce_net_node *node, const uint8_t *data, size_t size);

/* --- socket helpers ------------------------------------------------------ */

#if NET_USE_SOCKETS
static bool net_parse_host_port(const char *address, struct sockaddr_in *out, int *out_port)
{
    if (address == NULL)
        return false;
    char host[128];
    int port = 0;
    const char *colon = strrchr(address, ':');
    if (colon == NULL) {
        /* Bare port number. */
        port = atoi(address);
        host[0] = '\0';
    } else {
        size_t hlen = (size_t)(colon - address);
        if (hlen >= sizeof(host))
            return false;
        memcpy(host, address, hlen);
        host[hlen] = '\0';
        port = atoi(colon + 1);
    }
    if (port < 0 || port > 65535)
        return false;
    memset(out, 0, sizeof(*out));
    out->sin_family = AF_INET;
    out->sin_port = htons((uint16_t)port);
    if (host[0] == '\0' || strcmp(host, "*") == 0) {
        out->sin_addr.s_addr = htonl(INADDR_ANY);
    } else if (inet_pton(AF_INET, host, &out->sin_addr) != 1) {
        struct hostent *he = gethostbyname(host);
        if (he == NULL || he->h_addrtype != AF_INET || he->h_addr_list == NULL)
            return false;
        memcpy(&out->sin_addr, he->h_addr_list[0], sizeof(out->sin_addr));
    }
    if (out_port != NULL)
        *out_port = port;
    return true;
}

static int net_open_udp_socket(const struct sockaddr_in *bind_addr)
{
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0)
        return -1;
    int flags = fcntl(sock, F_GETFL, 0);
    if (flags >= 0)
        fcntl(sock, F_SETFL, flags | O_NONBLOCK);
    int one = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (bind(sock, (const struct sockaddr *)bind_addr, sizeof(*bind_addr)) != 0) {
        close(sock);
        return -1;
    }
    return sock;
}

static int net_socket_bound_port(int sock)
{
    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    if (getsockname(sock, (struct sockaddr *)&addr, &len) != 0)
        return 0;
    return (int)ntohs(addr.sin_port);
}
#endif

/* --- node lifecycle ------------------------------------------------------ */

static void net_clear_streams(ce_net_node *node)
{
    for (int i = 0; i < NET_SENT_CAP; ++i)
        node->sent[i].active = false;
    for (int i = 0; i < NET_REORDER_CAP; ++i) {
        if (node->reorder[i].used)
            free(node->reorder[i].data);
        node->reorder[i].used = false;
    }
    for (int i = 0; i < NET_REASSEMBLY_CAP; ++i) {
        if (node->frags[i].used)
            free(node->frags[i].data);
        node->frags[i].used = false;
    }
}

static void net_peer_clear_streams(ce_net_node *node, int peer_id)
{
    for (int i = 0; i < NET_SENT_CAP; ++i) {
        if (node->sent[i].active && node->sent[i].peer == peer_id)
            node->sent[i].active = false;
    }
    for (int i = 0; i < NET_REORDER_CAP; ++i) {
        if (node->reorder[i].used && node->reorder[i].peer == peer_id) {
            free(node->reorder[i].data);
            node->reorder[i].used = false;
        }
    }
    for (int i = 0; i < NET_REASSEMBLY_CAP; ++i) {
        if (node->frags[i].used && node->frags[i].peer == peer_id) {
            free(node->frags[i].data);
            node->frags[i].used = false;
        }
    }
}

static void net_peer_reset(ce_net_node *node, int peer_id)
{
    if (peer_id <= 0 || peer_id > CE_NET_MAX_PEERS)
        return;
    net_peer_clear_streams(node, peer_id);
    memset(&node->peers[peer_id], 0, sizeof(node->peers[peer_id]));
}

static void net_emit(ce_net_node *node, ce_net_event_type type, int peer, int channel,
                     bool reliable, const uint8_t *data, size_t size)
{
    if (node->events == NULL)
        return;
    ce_net_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.peer = peer;
    ev.channel = channel;
    ev.reliable = reliable;
    ev.data = data;
    ev.size = size;
    node->events(node, &ev, node->user);
}

static void net_node_push_inbox(ce_net_node *node, const char *from,
                                const uint8_t *data, size_t size)
{
    if (node == NULL || size > CE_NET_MTU)
        return;
    if (node->inbox_count >= NET_INBOX_CAP) {
        node->stats.packets_dropped++;
        return;
    }
    int slot = (node->inbox_head + node->inbox_count) % NET_INBOX_CAP;
    net_inbox_packet *pkt = &node->inbox[slot];
    snprintf(pkt->from, sizeof(pkt->from), "%s", from != NULL ? from : "");
    pkt->size = (uint16_t)size;
    memcpy(pkt->data, data, size);
    node->inbox_count++;
}

ce_net_node *ce_net_node_create(ce_netsim *sim, const char *address, ce_net_event_fn events,
                                void *user)
{
    ce_net_node *node = (ce_net_node *)calloc(1, sizeof(*node));
    if (node == NULL) {
        CE_ERROR("net: failed to allocate node");
        return NULL;
    }
    node->sim = sim;
    node->events = events;
    node->user = user;
    node->local_id = 0;
    node->next_client_id = 2;
    node->out_packet_seq = 1;
    node->out_unrel_seq = 1;
    node->next_frag_id = 1;
    for (int i = 0; i <= CE_NET_MAX_PEERS; ++i)
        node->peers[i].rto = 0.2f;

    if (sim != NULL) {
        if (address == NULL || address[0] == '\0' || strlen(address) >= NET_SIM_NAME) {
            free(node);
            return NULL;
        }
        bool duplicate = false;
        int free_slot = -1;
        for (int i = 0; i < NET_ENDPOINT_CAP; ++i) {
            if (sim->endpoints[i].used) {
                if (strcmp(sim->endpoints[i].name, address) == 0)
                    duplicate = true;
            } else if (free_slot < 0) {
                free_slot = i;
            }
        }
        if (duplicate || free_slot < 0) {
            free(node);
            return NULL;
        }
        snprintf(node->address, sizeof(node->address), "%s", address);
        net_endpoint *ep = &sim->endpoints[free_slot];
        ep->used = true;
        snprintf(ep->name, sizeof(ep->name), "%s", address);
        ep->node = node;
        return node;
    }

#if NET_USE_SOCKETS
    const char *bind_text = (address == NULL || address[0] == '\0') ? "0.0.0.0:0" : address;
    struct sockaddr_in bind_addr;
    if (!net_parse_host_port(bind_text, &bind_addr, NULL)) {
        free(node);
        return NULL;
    }
    node->sock = net_open_udp_socket(&bind_addr);
    if (node->sock < 0) {
        free(node);
        return NULL;
    }
    node->bound_port = net_socket_bound_port(node->sock);
    if (address != NULL && strchr(address, ':') != NULL)
        snprintf(node->address, sizeof(node->address), "%s", address);
    else
        snprintf(node->address, sizeof(node->address), "0.0.0.0:%d", node->bound_port);
    return node;
#else
    (void)address;
    free(node);
    return NULL;
#endif
}

void ce_net_node_destroy(ce_net_node *node)
{
    if (node == NULL)
        return;
    if (node->sim != NULL) {
        for (int i = 0; i < NET_ENDPOINT_CAP; ++i) {
            if (node->sim->endpoints[i].used && node->sim->endpoints[i].node == node) {
                node->sim->endpoints[i].used = false;
                node->sim->endpoints[i].node = NULL;
                break;
            }
        }
    }
#if NET_USE_SOCKETS
    if (node->sock >= 0)
        close(node->sock);
#endif
    net_clear_streams(node);
    if (node->replication != NULL) {
        node->replication->node = NULL;
        node->replication = NULL;
    }
    free(node);
}

static net_peer *net_find_peer_by_name(ce_net_node *node, const char *name)
{
    if (name == NULL)
        return NULL;
    for (int i = 1; i <= CE_NET_MAX_PEERS; ++i) {
        if (node->peers[i].active && strcmp(node->peers[i].name, name) == 0)
            return &node->peers[i];
    }
    return NULL;
}

static int net_peer_count(const ce_net_node *node)
{
    int count = 0;
    for (int i = 1; i <= CE_NET_MAX_PEERS; ++i) {
        if (node->peers[i].active)
            count++;
    }
    return count;
}

/* --- packet transport ---------------------------------------------------- */

static void net_raw_send(ce_net_node *node, net_peer *peer, const uint8_t *data, size_t size)
{
    if (peer == NULL || !peer->active)
        return;
    node->stats.packets_sent++;
    node->stats.bytes_sent += size;
    if (node->sim != NULL) {
        net_sim_send(node->sim, peer->name, node->address, data, size);
#if NET_USE_SOCKETS
    } else if (node->sock >= 0 && peer->have_addr) {
        ssize_t ignored = sendto(node->sock, data, size, 0,
                                 (const struct sockaddr *)&peer->addr, sizeof(peer->addr));
        (void)ignored;
#endif
    }
}

static void net_transmit_reliable(ce_net_node *node, net_peer *peer, uint32_t seq,
                                  const uint8_t *payload, uint16_t payload_size,
                                  bool retransmit)
{
    uint8_t buf[CE_NET_MTU];
    buf[0] = NET_VERSION;
    buf[1] = NET_PKT_DATA;
    buf[2] = NET_FLAG_RELIABLE;
    net_put_u32(buf + 3, seq);
    net_put_u32(buf + 7, peer->recv_seq);
    net_put_u32(buf + 11, peer->recv_bits);
    if (payload_size > 0 && payload != NULL)
        memcpy(buf + NET_PKT_HDR, payload, payload_size);
    if (retransmit)
        node->stats.packets_retransmitted++;
    net_raw_send(node, peer, buf, (size_t)NET_PKT_HDR + payload_size);
}

static void net_send_ack_packet(ce_net_node *node, net_peer *peer)
{
    uint8_t buf[NET_ACK_HDR];
    buf[0] = NET_VERSION;
    buf[1] = NET_PKT_ACK;
    net_put_u32(buf + 3, peer->recv_seq);
    net_put_u32(buf + 7, peer->recv_bits);
    net_raw_send(node, peer, buf, sizeof(buf));
}

static bool net_queue_reliable_packet(ce_net_node *node, net_peer *peer,
                                      const uint8_t *payload, uint16_t payload_size)
{
    int slot = -1;
    for (int i = 0; i < NET_SENT_CAP; ++i) {
        if (!node->sent[i].active) {
            slot = i;
            break;
        }
    }
    if (slot < 0)
        return false;
    uint32_t seq = node->out_packet_seq++;
    if (node->out_packet_seq == 0u)
        node->out_packet_seq = 1u;
    net_sent *s = &node->sent[slot];
    s->active = true;
    s->peer = peer->id;
    s->seq = seq;
    s->sent_time = node->time;
    s->last_send = node->time;
    s->payload_size = payload_size;
    if (payload_size > 0)
        memcpy(s->payload, payload, payload_size);
    net_transmit_reliable(node, peer, seq, payload, payload_size, false);
    return true;
}

/* Writes the message header (and fragment header when fragmented) at out.
 * Returns the header length. */
static size_t net_encode_msg_header(uint8_t *out, uint8_t kind, int channel, uint8_t flags,
                                    uint32_t chan_seq, uint32_t frag_id, uint16_t frag_index,
                                    uint16_t frag_count, uint32_t total_size, uint16_t length)
{
    out[0] = kind;
    out[1] = (uint8_t)channel;
    out[2] = flags;
    net_put_u32(out + 3, chan_seq);
    size_t off = 7;
    if (flags & NET_MSG_FLAG_FRAGMENTED) {
        net_put_u32(out + off, frag_id);
        net_put_u16(out + off + 4, frag_index);
        net_put_u16(out + off + 6, frag_count);
        net_put_u32(out + off + 8, total_size);
        off += NET_FRAG_HDR;
    }
    net_put_u16(out + off, length);
    return off + 2;
}

static bool net_send_reliable_message(ce_net_node *node, net_peer *peer, int channel,
                                      uint8_t kind, const uint8_t *data, size_t size)
{
    uint32_t chan_seq = peer->out_chan_seq[channel]++;
    if (size <= (size_t)(NET_MAX_PAYLOAD - NET_MSG_HDR)) {
        uint8_t payload[NET_MAX_PAYLOAD];
        size_t hdr = net_encode_msg_header(payload, kind, channel, 0u, chan_seq, 0u, 0u, 0u,
                                           0u, (uint16_t)size);
        if (size > 0)
            memcpy(payload + hdr, data, size);
        return net_queue_reliable_packet(node, peer, payload, (uint16_t)(hdr + size));
    }
    uint32_t total = (uint32_t)size;
    uint16_t count = (uint16_t)((size + NET_MAX_FRAG_DATA - 1) / NET_MAX_FRAG_DATA);
    if (count == 0 || count > 64)
        return false;
    uint32_t frag_id = node->next_frag_id++;
    if (node->next_frag_id == 0u)
        node->next_frag_id = 1u;
    for (uint16_t i = 0; i < count; ++i) {
        size_t offset = (size_t)i * NET_MAX_FRAG_DATA;
        size_t piece = size - offset;
        if (piece > NET_MAX_FRAG_DATA)
            piece = NET_MAX_FRAG_DATA;
        uint8_t payload[NET_MAX_PAYLOAD];
        size_t hdr = net_encode_msg_header(payload, kind, channel, NET_MSG_FLAG_FRAGMENTED,
                                           chan_seq, frag_id, i, count, total,
                                           (uint16_t)piece);
        memcpy(payload + hdr, data + offset, piece);
        if (!net_queue_reliable_packet(node, peer, payload, (uint16_t)(hdr + piece)))
            return false;
    }
    return true;
}

static void net_send_unreliable_packet(ce_net_node *node, net_peer *peer, int channel,
                                       uint8_t kind, const uint8_t *data, size_t size)
{
    uint8_t buf[CE_NET_MTU];
    uint32_t seq = node->out_unrel_seq++;
    if (node->out_unrel_seq == 0u)
        node->out_unrel_seq = 1u;
    buf[0] = NET_VERSION;
    buf[1] = NET_PKT_DATA;
    buf[2] = 0u;
    net_put_u32(buf + 3, seq);
    size_t hdr = net_encode_msg_header(buf + NET_UNREL_HDR, kind, channel, 0u, 0u, 0u, 0u, 0u,
                                       0u, (uint16_t)size);
    if (size > 0)
        memcpy(buf + NET_UNREL_HDR + hdr, data, size);
    net_raw_send(node, peer, buf, NET_UNREL_HDR + hdr + size);
}

/* --- RPC and incoming message dispatch ----------------------------------- */

static void net_deliver_reliable(ce_net_node *node, int peer_id, int channel, uint32_t seq,
                                 uint8_t kind, const uint8_t *data, size_t size);

static void net_dispatch_kind(ce_net_node *node, int from, int channel, uint8_t kind,
                              const uint8_t *data, size_t size, bool reliable)
{
    if (kind == NET_MSG_USER) {
        net_emit(node, CE_NET_EVENT_MESSAGE, from, channel, reliable, data, size);
        return;
    }
    if (kind == NET_MSG_RPC) {
        if (size < 4)
            return;
        uint16_t name_len = net_get_u16(data);
        if ((size_t)4 + name_len > size)
            return;
        char name[NET_RPC_NAME];
        if (name_len >= sizeof(name))
            return;
        memcpy(name, data + 2, name_len);
        name[name_len] = '\0';
        uint16_t data_len = net_get_u16(data + 2 + name_len);
        if ((size_t)4 + name_len + data_len > size)
            return;
        const uint8_t *payload = data + 4 + name_len;
        for (int i = 0; i < NET_RPC_CAP; ++i) {
            net_rpc_entry *e = &node->rpcs[i];
            if (e->used && strcmp(e->name, name) == 0 && e->fn != NULL) {
                e->fn(node, from, payload, data_len, e->user);
                break;
            }
        }
        return;
    }
    if (kind == NET_MSG_REPLICATION)
        net_rep_handle(node, data, size);
}

static void net_deliver_reliable(ce_net_node *node, int peer_id, int channel, uint32_t seq,
                                 uint8_t kind, const uint8_t *data, size_t size)
{
    net_peer *peer = &node->peers[peer_id];
    uint32_t expected = peer->next_chan_seq[channel];
    if (seq < expected)
        return;
    if (seq > expected) {
        for (int i = 0; i < NET_REORDER_CAP; ++i) {
            net_reorder *r = &node->reorder[i];
            if (r->used)
                continue;
            r->used = true;
            r->peer = peer_id;
            r->channel = channel;
            r->seq = seq;
            r->kind = kind;
            r->size = size;
            r->data = NULL;
            if (size > 0) {
                r->data = (uint8_t *)malloc(size);
                if (r->data == NULL) {
                    r->used = false;
                    return;
                }
                memcpy(r->data, data, size);
            }
            return;
        }
        return;
    }
    /* In order: deliver, then drain consecutive buffered messages. */
    net_dispatch_kind(node, peer_id, channel, kind, data, size, true);
    peer->next_chan_seq[channel] = expected + 1u;
    bool progress = true;
    while (progress) {
        progress = false;
        for (int i = 0; i < NET_REORDER_CAP; ++i) {
            net_reorder *r = &node->reorder[i];
            if (!r->used || r->peer != peer_id || r->channel != channel)
                continue;
            if (r->seq == peer->next_chan_seq[channel]) {
                uint32_t rseq = r->seq;
                uint8_t rkind = r->kind;
                uint8_t *rdata = r->data;
                size_t rsize = r->size;
                r->used = false;
                r->data = NULL;
                peer->next_chan_seq[channel] = rseq + 1u;
                net_dispatch_kind(node, peer_id, channel, rkind, rdata, rsize, true);
                free(rdata);
                progress = true;
            } else if (r->seq < peer->next_chan_seq[channel]) {
                free(r->data);
                r->used = false;
                r->data = NULL;
            }
        }
    }
}

/* --- reliable packet receive / ack --------------------------------------- */

static void net_peer_apply_ack(ce_net_node *node, net_peer *peer, uint32_t ack,
                               uint32_t ack_bits)
{
    if (ack == 0u)
        return;
    for (int i = 0; i < NET_SENT_CAP; ++i) {
        net_sent *s = &node->sent[i];
        if (!s->active || s->peer != peer->id)
            continue;
        bool acked = false;
        if (s->seq == ack) {
            acked = true;
        } else if (ack > s->seq && ack - s->seq <= 32u) {
            uint32_t bit = ack - s->seq - 1u;
            if ((ack_bits >> bit) & 1u)
                acked = true;
        }
        if (!acked)
            continue;
        double sample = node->time - s->sent_time;
        if (sample >= 0.0 && sample < 5.0) {
            if (peer->rtt <= 0.0f)
                peer->rtt = (float)sample;
            else
                peer->rtt = 0.875f * peer->rtt + 0.125f * (float)sample;
            float rto = peer->rtt * 2.0f + 0.05f;
            if (rto < NET_RTO_MIN)
                rto = NET_RTO_MIN;
            if (rto > NET_RTO_MAX)
                rto = NET_RTO_MAX;
            peer->rto = rto;
        }
        s->active = false;
    }
}

static bool net_peer_mark_seq(net_peer *peer, uint32_t seq)
{
    /* Returns true when seq was not seen before. */
    if (!peer->have_recv) {
        peer->have_recv = true;
        peer->recv_seq = seq;
        peer->recv_bits = 0u;
        return true;
    }
    if (seq > peer->recv_seq) {
        uint32_t shift = seq - peer->recv_seq;
        if (shift >= 32u)
            peer->recv_bits = 0u;
        else
            peer->recv_bits = (peer->recv_bits << shift) | (1u << (shift - 1u));
        peer->recv_seq = seq;
        return true;
    }
    if (seq == peer->recv_seq)
        return false;
    uint32_t diff = peer->recv_seq - seq;
    if (diff <= 32u) {
        uint32_t bit = diff - 1u;
        if ((peer->recv_bits >> bit) & 1u)
            return false;
        peer->recv_bits |= (1u << bit);
    }
    return true;
}

static void net_handle_fragment(ce_net_node *node, int peer_id, int channel, uint8_t kind,
                                uint32_t chan_seq, const uint8_t *hdr_ptr,
                                const uint8_t *data, uint16_t data_len)
{
    uint32_t frag_id = net_get_u32(hdr_ptr);
    uint16_t index = net_get_u16(hdr_ptr + 4);
    uint16_t count = net_get_u16(hdr_ptr + 6);
    uint32_t total = net_get_u32(hdr_ptr + 8);
    if (count == 0 || count > 64 || index >= count || total == 0 ||
        total > CE_NET_MAX_MESSAGE_SIZE)
        return;
    if ((size_t)index * NET_MAX_FRAG_DATA + data_len > total)
        return;
    net_frag *f = NULL;
    for (int i = 0; i < NET_REASSEMBLY_CAP; ++i) {
        if (node->frags[i].used && node->frags[i].peer == peer_id &&
            node->frags[i].frag_id == frag_id) {
            f = &node->frags[i];
            break;
        }
    }
    if (f == NULL) {
        for (int i = 0; i < NET_REASSEMBLY_CAP; ++i) {
            if (!node->frags[i].used) {
                f = &node->frags[i];
                break;
            }
        }
        if (f == NULL)
            return;
        memset(f, 0, sizeof(*f));
        f->data = (uint8_t *)malloc(total);
        if (f->data == NULL)
            return;
        f->used = true;
        f->peer = peer_id;
        f->frag_id = frag_id;
        f->channel = channel;
        f->kind = kind;
        f->chan_seq = chan_seq;
        f->total_size = total;
        f->frag_count = count;
    }
    if (f->frag_count != count || f->total_size != total) {
        free(f->data);
        f->used = false;
        return;
    }
    uint64_t mask = 1ull << index;
    if (!(f->bitmap & mask)) {
        f->bitmap |= mask;
        f->received++;
        memcpy(f->data + (size_t)index * NET_MAX_FRAG_DATA, data, data_len);
    }
    if (f->received == f->frag_count) {
        uint32_t cseq = f->chan_seq;
        uint8_t fkind = f->kind;
        uint8_t *fdata = f->data;
        size_t fsize = f->total_size;
        int fchan = f->channel;
        f->used = false;
        f->data = NULL;
        net_deliver_reliable(node, peer_id, fchan, cseq, fkind, fdata, fsize);
        free(fdata);
    }
}

static void net_handle_data(ce_net_node *node, net_peer *peer, const uint8_t *data,
                            size_t size, double now)
{
    if (size < NET_UNREL_HDR)
        return;
    uint8_t flags = data[2];
    bool reliable = (flags & NET_FLAG_RELIABLE) != 0u;
    peer->last_recv = now;
    if (reliable) {
        if (size < NET_PKT_HDR)
            return;
        uint32_t seq = net_get_u32(data + 3);
        uint32_t ack = net_get_u32(data + 7);
        uint32_t ack_bits = net_get_u32(data + 11);
        net_peer_apply_ack(node, peer, ack, ack_bits);
        bool fresh = net_peer_mark_seq(peer, seq);
        /* Acknowledge every reliable packet (including duplicates, since our
         * previous ack may have been lost). */
        net_send_ack_packet(node, peer);
        if (!fresh)
            return;
        size_t off = NET_PKT_HDR;
        while (off + NET_MSG_HDR <= size) {
            const uint8_t *m = data + off;
            uint8_t kind = m[0];
            int channel = (int)m[1];
            uint8_t mflags = m[2];
            uint32_t chan_seq = net_get_u32(m + 3);
            size_t hdr = 7;
            const uint8_t *frag_hdr = NULL;
            if (mflags & NET_MSG_FLAG_FRAGMENTED) {
                if (off + hdr + NET_FRAG_HDR + 2 > size)
                    break;
                frag_hdr = m + hdr;
                hdr += NET_FRAG_HDR;
            }
            if (off + hdr + 2 > size)
                break;
            uint16_t len = net_get_u16(m + hdr);
            hdr += 2;
            if (off + hdr + len > size)
                break;
            if (channel >= 0 && channel < CE_NET_CHANNEL_COUNT) {
                if (frag_hdr != NULL)
                    net_handle_fragment(node, peer->id, channel, kind, chan_seq, frag_hdr,
                                        m + hdr, len);
                else
                    net_deliver_reliable(node, peer->id, channel, chan_seq, kind, m + hdr, len);
            }
            off += hdr + len;
        }
        return;
    }
    /* Unreliable sequenced packet. */
    uint32_t seq = net_get_u32(data + 3);
    if (peer->have_unrel) {
        int32_t diff = (int32_t)(seq - peer->recv_unrel);
        if (diff <= 0)
            return;
    }
    peer->have_unrel = true;
    peer->recv_unrel = seq;
    size_t off = NET_UNREL_HDR;
    while (off + NET_MSG_HDR <= size) {
        const uint8_t *m = data + off;
        uint8_t kind = m[0];
        int channel = (int)m[1];
        if (m[2] & NET_MSG_FLAG_FRAGMENTED)
            break;
        uint16_t len = net_get_u16(m + 7);
        if (off + NET_MSG_HDR + len > size)
            break;
        if (kind != NET_MSG_REPLICATION)
            net_dispatch_kind(node, peer->id, channel, kind, m + NET_MSG_HDR, len, false);
        off += NET_MSG_HDR + len;
    }
}

/* --- packet receive ------------------------------------------------------ */

static void net_send_accept(ce_net_node *node, net_peer *peer, uint32_t nonce)
{
    uint8_t buf[10];
    buf[0] = NET_VERSION;
    buf[1] = NET_PKT_ACCEPT;
    net_put_u32(buf + 2, nonce);
    net_put_u32(buf + 6, (uint32_t)peer->id);
    net_raw_send(node, peer, buf, sizeof(buf));
}

static void net_handle_packet(ce_net_node *node, const char *from_name,
#if NET_USE_SOCKETS
                              const struct sockaddr_in *from_addr,
#else
                              const void *from_addr,
#endif
                              const uint8_t *data, size_t size)
{
    (void)from_addr;
    node->stats.packets_received++;
    node->stats.bytes_received += size;
    if (size < 2 || data[0] != NET_VERSION)
        return;
    uint8_t type = data[1];
    net_peer *peer = NULL;
    if (node->is_server) {
        peer = net_find_peer_by_name(node, from_name);
    } else if (node->connected || node->connecting) {
        peer = &node->peers[CE_NET_SERVER_ID];
        if (!peer->active)
            peer = NULL;
    }

    if (type == NET_PKT_CONNECT) {
        if (!node->is_server || !node->listening || size < 6)
            return;
        uint32_t nonce = net_get_u32(data + 2);
        if (peer == NULL) {
            int id = -1;
            for (int tries = 0; tries < CE_NET_MAX_PEERS; ++tries) {
                int cand = node->next_client_id++;
                if (node->next_client_id > CE_NET_MAX_PEERS)
                    node->next_client_id = 2;
                if (!node->peers[cand].active) {
                    id = cand;
                    break;
                }
            }
            if (id < 0)
                return;
            net_peer_reset(node, id);
            peer = &node->peers[id];
            peer->active = true;
            peer->id = id;
            snprintf(peer->name, sizeof(peer->name), "%s", from_name != NULL ? from_name : "");
            peer->last_recv = node->time;
            peer->rto = 0.2f;
#if NET_USE_SOCKETS
            if (from_addr != NULL) {
                peer->addr = *(const struct sockaddr_in *)from_addr;
                peer->have_addr = true;
                if (peer->name[0] == '\0' || node->sim == NULL) {
                    char text[NET_SIM_NAME];
                    snprintf(text, sizeof(text), "%s:%u", inet_ntoa(peer->addr.sin_addr),
                             (unsigned)ntohs(peer->addr.sin_port));
                    snprintf(peer->name, sizeof(peer->name), "%s", text);
                }
            }
#endif
            net_send_accept(node, peer, nonce);
            net_emit(node, CE_NET_EVENT_CONNECTED, peer->id, 0, true, NULL, 0);
        } else {
            peer->last_recv = node->time;
            net_send_accept(node, peer, nonce);
        }
        return;
    }

    if (type == NET_PKT_ACCEPT) {
        if (node->is_server || !node->connecting || node->connected || size < 10)
            return;
        uint32_t nonce = net_get_u32(data + 2);
        uint32_t id = net_get_u32(data + 6);
        if (nonce != node->connect_nonce || id < 2u || id > (uint32_t)CE_NET_MAX_PEERS)
            return;
        if (node->sim != NULL && (from_name == NULL ||
                                  strcmp(from_name, node->target_name) != 0))
            return;
        int server_id = CE_NET_SERVER_ID;
        net_peer_reset(node, server_id);
        peer = &node->peers[server_id];
        peer->active = true;
        peer->id = server_id;
        snprintf(peer->name, sizeof(peer->name), "%s", node->target_name);
        peer->last_recv = node->time;
        peer->rto = 0.2f;
#if NET_USE_SOCKETS
        if (node->have_server_addr) {
            peer->addr = node->server_addr;
            peer->have_addr = true;
        }
#endif
        node->local_id = (int)id;
        node->connected = true;
        node->connecting = false;
        net_emit(node, CE_NET_EVENT_CONNECTED, CE_NET_SERVER_ID, 0, true, NULL, 0);
        return;
    }

    if (peer == NULL || !peer->active)
        return;
    if (type == NET_PKT_DISCONNECT) {
        int id = peer->id;
        bool was_connected = node->is_server ? true : node->connected;
        net_peer_reset(node, id);
        if (node->is_server)
            node->peers[id].active = false;
        else {
            node->connected = false;
            node->connecting = false;
            node->local_id = 0;
        }
        (void)was_connected;
        net_emit(node, CE_NET_EVENT_DISCONNECTED, node->is_server ? id : CE_NET_SERVER_ID, 0,
                 true, NULL, 0);
        return;
    }
    if (!node->is_server && !node->connected)
        return;
    peer->last_recv = node->time;
    if (type == NET_PKT_PING && size >= 7) {
        uint8_t buf[7];
        buf[0] = NET_VERSION;
        buf[1] = NET_PKT_PONG;
        memcpy(buf + 2, data + 2, 4);
        net_raw_send(node, peer, buf, sizeof(buf));
        return;
    }
    if (type == NET_PKT_PONG && size >= 7) {
        uint32_t id = net_get_u32(data + 2);
        if (peer->ping_id != 0u && id == peer->ping_id) {
            double sample = node->time - peer->last_ping;
            if (sample >= 0.0 && sample < 5.0) {
                if (peer->rtt <= 0.0f)
                    peer->rtt = (float)sample;
                else
                    peer->rtt = 0.875f * peer->rtt + 0.125f * (float)sample;
            }
            peer->ping_id = 0u;
        }
        return;
    }
    if (type == NET_PKT_ACK && size >= NET_ACK_HDR) {
        net_peer_apply_ack(node, peer, net_get_u32(data + 3), net_get_u32(data + 7));
        return;
    }
    if (type == NET_PKT_DATA) {
        net_handle_data(node, peer, data, size, node->time);
    }
}

/* --- node mode / sending API -------------------------------------------- */

bool ce_net_node_listen(ce_net_node *node)
{
    if (node == NULL || node->is_server || node->connected || node->connecting)
        return false;
    node->is_server = true;
    node->listening = true;
    node->local_id = CE_NET_SERVER_ID;
    return true;
}

bool ce_net_node_connect(ce_net_node *node, const char *address)
{
    if (node == NULL || address == NULL || address[0] == '\0' || node->is_server ||
        node->listening || node->connected || node->connecting)
        return false;
    if (strlen(address) >= NET_SIM_NAME)
        return false;
    if (node->sim == NULL) {
#if NET_USE_SOCKETS
        struct sockaddr_in addr;
        if (!net_parse_host_port(address, &addr, NULL))
            return false;
        node->server_addr = addr;
        node->have_server_addr = true;
#else
        return false;
#endif
    }
    snprintf(node->target_name, sizeof(node->target_name), "%s", address);
    uint32_t nonce_src = node->sim != NULL ? net_rand(node->sim) : 0x6D2B79F5u;
    node->connect_nonce = (uint32_t)(nonce_src ^ 0xA5C3F00Du);
    if (node->connect_nonce == 0u)
        node->connect_nonce = 1u;
    node->connect_started = node->time;
    node->connect_last_send = node->time - NET_CONNECT_RETRY; /* send now */
    node->connecting = true;
    node->connected = false;
    node->local_id = 0;
    return true;
}

static bool net_send_connect_request(ce_net_node *node)
{
    uint8_t buf[6];
    buf[0] = NET_VERSION;
    buf[1] = NET_PKT_CONNECT;
    net_put_u32(buf + 2, node->connect_nonce);
    node->stats.packets_sent++;
    node->stats.bytes_sent += sizeof(buf);
    if (node->sim != NULL) {
        net_sim_send(node->sim, node->target_name, node->address, buf, sizeof(buf));
        return true;
    }
#if NET_USE_SOCKETS
    if (node->sock >= 0 && node->have_server_addr) {
        ssize_t ignored = sendto(node->sock, buf, sizeof(buf), 0,
                                 (const struct sockaddr *)&node->server_addr,
                                 sizeof(node->server_addr));
        (void)ignored;
        return true;
    }
#endif
    return false;
}

static void net_clear_peer_local(ce_net_node *node, int peer_id)
{
    bool was_active = peer_id > 0 && peer_id <= CE_NET_MAX_PEERS && node->peers[peer_id].active;
    if (peer_id > 0 && peer_id <= CE_NET_MAX_PEERS)
        net_peer_reset(node, peer_id);
    if (!was_active)
        return;
    if (node->is_server)
        net_emit(node, CE_NET_EVENT_DISCONNECTED, peer_id, 0, true, NULL, 0);
    else {
        node->connected = false;
        node->connecting = false;
        node->local_id = 0;
        net_emit(node, CE_NET_EVENT_DISCONNECTED, CE_NET_SERVER_ID, 0, true, NULL, 0);
    }
}

void ce_net_node_disconnect(ce_net_node *node, int peer)
{
    if (node == NULL)
        return;
    if (node->is_server) {
        if (peer == CE_NET_BROADCAST) {
            for (int i = 1; i <= CE_NET_MAX_PEERS; ++i) {
                if (!node->peers[i].active)
                    continue;
                uint8_t buf[3] = {NET_VERSION, NET_PKT_DISCONNECT, 0};
                net_raw_send(node, &node->peers[i], buf, sizeof(buf));
                net_clear_peer_local(node, i);
            }
            return;
        }
        if (peer <= 0 || peer > CE_NET_MAX_PEERS || !node->peers[peer].active)
            return;
        uint8_t buf[3] = {NET_VERSION, NET_PKT_DISCONNECT, 0};
        net_raw_send(node, &node->peers[peer], buf, sizeof(buf));
        net_clear_peer_local(node, peer);
        return;
    }
    if (!node->connected && !node->connecting)
        return;
    net_peer *server = &node->peers[CE_NET_SERVER_ID];
    if (server->active && node->connected) {
        uint8_t buf[3] = {NET_VERSION, NET_PKT_DISCONNECT, 0};
        net_raw_send(node, server, buf, sizeof(buf));
    }
    net_peer_reset(node, CE_NET_SERVER_ID);
    bool was_connected = node->connected;
    node->connected = false;
    node->connecting = false;
    node->local_id = 0;
    if (was_connected)
        net_emit(node, CE_NET_EVENT_DISCONNECTED, CE_NET_SERVER_ID, 0, true, NULL, 0);
}

bool ce_net_node_is_server(const ce_net_node *node)
{
    return node != NULL && node->is_server;
}

bool ce_net_node_listening(const ce_net_node *node)
{
    return node != NULL && node->listening;
}

bool ce_net_node_is_connected(const ce_net_node *node)
{
    return node != NULL && node->connected;
}

int ce_net_node_local_id(const ce_net_node *node)
{
    return node != NULL ? node->local_id : 0;
}

int ce_net_node_peer_count(const ce_net_node *node)
{
    if (node == NULL)
        return 0;
    if (!node->is_server)
        return node->connected ? 1 : 0;
    return net_peer_count(node);
}

bool ce_net_node_peer_connected(const ce_net_node *node, int peer)
{
    if (node == NULL || peer <= 0 || peer > CE_NET_MAX_PEERS)
        return false;
    return node->peers[peer].active;
}

int ce_net_node_local_port(const ce_net_node *node)
{
#if NET_USE_SOCKETS
    return node != NULL ? node->bound_port : 0;
#else
    (void)node;
    return 0;
#endif
}

float ce_net_node_rtt(const ce_net_node *node)
{
    if (node == NULL)
        return 0.0f;
    if (node->is_server) {
        float best = 0.0f;
        int seen = 0;
        for (int i = 1; i <= CE_NET_MAX_PEERS; ++i) {
            if (!node->peers[i].active || node->peers[i].rtt <= 0.0f)
                continue;
            if (!seen || node->peers[i].rtt < best)
                best = node->peers[i].rtt;
            seen++;
        }
        return seen ? best : 0.0f;
    }
    return node->peers[CE_NET_SERVER_ID].rtt;
}

const char *ce_net_node_address(const ce_net_node *node)
{
    return node != NULL ? node->address : "";
}

void ce_net_node_stats(const ce_net_node *node, ce_net_stats *out)
{
    if (out == NULL)
        return;
    if (node == NULL) {
        memset(out, 0, sizeof(*out));
        return;
    }
    *out = node->stats;
}

static bool net_peer_target_ready(const ce_net_node *node, int peer_id)
{
    if (peer_id <= 0 || peer_id > CE_NET_MAX_PEERS)
        return false;
    if (!node->peers[peer_id].active)
        return false;
    if (!node->is_server && !node->connected)
        return false;
    return true;
}

static bool net_send_kind(ce_net_node *node, int peer, int channel, uint8_t kind,
                          const uint8_t *data, size_t size, bool reliable)
{
    if (node == NULL || channel < 0 || channel >= CE_NET_CHANNEL_COUNT)
        return false;
    if (size > 0 && data == NULL)
        return false;
    if (size > CE_NET_MAX_MESSAGE_SIZE)
        return false;
    if (!reliable && size > CE_NET_MAX_UNRELIABLE_SIZE)
        return false;
    if (!node->is_server) {
        if (!node->connected)
            return false;
        if (!net_peer_target_ready(node, CE_NET_SERVER_ID))
            return false;
        net_peer *p = &node->peers[CE_NET_SERVER_ID];
        if (reliable)
            return net_send_reliable_message(node, p, channel, kind, data, size);
        net_send_unreliable_packet(node, p, channel, kind, data, size);
        return true;
    }
    if (peer == CE_NET_BROADCAST) {
        int sent = 0;
        for (int i = 1; i <= CE_NET_MAX_PEERS; ++i) {
            if (!node->peers[i].active)
                continue;
            net_peer *p = &node->peers[i];
            bool ok = reliable ? net_send_reliable_message(node, p, channel, kind, data, size)
                               : (net_send_unreliable_packet(node, p, channel, kind, data, size),
                                  true);
            if (ok)
                sent++;
        }
        return sent > 0;
    }
    if (!net_peer_target_ready(node, peer))
        return false;
    net_peer *p = &node->peers[peer];
    if (reliable)
        return net_send_reliable_message(node, p, channel, kind, data, size);
    net_send_unreliable_packet(node, p, channel, kind, data, size);
    return true;
}

bool ce_net_node_send(ce_net_node *node, int peer, int channel, const void *data, size_t size,
                      bool reliable)
{
    if (node == NULL)
        return false;
    if (node->is_server && peer == CE_NET_BROADCAST) {
        /* handled by net_send_kind */
    } else if (!node->is_server && (peer == CE_NET_BROADCAST || peer == CE_NET_SERVER_ID)) {
        peer = CE_NET_SERVER_ID;
    }
    return net_send_kind(node, peer, channel, NET_MSG_USER, (const uint8_t *)data, size,
                         reliable);
}

/* --- RPCs ---------------------------------------------------------------- */

bool ce_net_rpc_register(ce_net_node *node, const char *name, ce_net_rpc_fn fn, void *user)
{
    if (node == NULL || name == NULL || name[0] == '\0' || fn == NULL ||
        strlen(name) >= NET_RPC_NAME)
        return false;
    int slot = -1;
    for (int i = 0; i < NET_RPC_CAP; ++i) {
        if (node->rpcs[i].used && strcmp(node->rpcs[i].name, name) == 0) {
            node->rpcs[i].fn = fn;
            node->rpcs[i].user = user;
            return true;
        }
        if (!node->rpcs[i].used && slot < 0)
            slot = i;
    }
    if (slot < 0)
        return false;
    snprintf(node->rpcs[slot].name, sizeof(node->rpcs[slot].name), "%s", name);
    node->rpcs[slot].fn = fn;
    node->rpcs[slot].user = user;
    node->rpcs[slot].used = true;
    return true;
}

bool ce_net_rpc_unregister(ce_net_node *node, const char *name)
{
    if (node == NULL || name == NULL)
        return false;
    for (int i = 0; i < NET_RPC_CAP; ++i) {
        if (node->rpcs[i].used && strcmp(node->rpcs[i].name, name) == 0) {
            node->rpcs[i].used = false;
            return true;
        }
    }
    return false;
}

bool ce_net_rpc_call(ce_net_node *node, int peer, const char *name, const void *data,
                     size_t size, bool reliable)
{
    if (node == NULL || name == NULL || name[0] == '\0' || strlen(name) >= NET_RPC_NAME ||
        (size > 0 && data == NULL))
        return false;
    size_t name_len = strlen(name);
    if (name_len > 0xFFFFu || size > 0xFFFFu || 4 + name_len + size > CE_NET_MAX_MESSAGE_SIZE)
        return false;
    uint8_t *buf = (uint8_t *)malloc(4 + name_len + size);
    if (buf == NULL)
        return false;
    net_put_u16(buf, (uint16_t)name_len);
    memcpy(buf + 2, name, name_len);
    net_put_u16(buf + 2 + name_len, (uint16_t)size);
    if (size > 0)
        memcpy(buf + 4 + name_len, data, size);
    if (node->is_server && peer == CE_NET_BROADCAST) {
        bool any = false;
        for (int i = 1; i <= CE_NET_MAX_PEERS; ++i) {
            if (node->peers[i].active &&
                net_send_kind(node, i, 0, NET_MSG_RPC, buf, 4 + name_len + size, reliable))
                any = true;
        }
        free(buf);
        return any;
    }
    if (!node->is_server && (peer == CE_NET_BROADCAST || peer == CE_NET_SERVER_ID))
        peer = CE_NET_SERVER_ID;
    bool ok = net_send_kind(node, peer, 0, NET_MSG_RPC, buf, 4 + name_len + size, reliable);
    free(buf);
    return ok;
}

/* --- poll ---------------------------------------------------------------- */

static void net_send_ping(ce_net_node *node, net_peer *peer)
{
    uint8_t buf[7];
    peer->ping_id = (peer->ping_id % 1000000u) + 1u;
    peer->last_ping = node->time;
    buf[0] = NET_VERSION;
    buf[1] = NET_PKT_PING;
    net_put_u32(buf + 2, peer->ping_id);
    net_raw_send(node, peer, buf, sizeof(buf));
}

static void net_process_inbox(ce_net_node *node)
{
    while (node->inbox_count > 0) {
        int slot = node->inbox_head;
        net_inbox_packet pkt = node->inbox[slot];
        node->inbox_head = (node->inbox_head + 1) % NET_INBOX_CAP;
        node->inbox_count--;
        net_handle_packet(node, pkt.from, NULL, pkt.data, pkt.size);
    }
}

#if NET_USE_SOCKETS
static void net_poll_socket(ce_net_node *node)
{
    if (node->sock < 0)
        return;
    uint8_t buf[CE_NET_MTU + 64];
    for (int guard = 0; guard < 128; ++guard) {
        struct sockaddr_in from;
        socklen_t from_len = sizeof(from);
        ssize_t got = recvfrom(node->sock, buf, sizeof(buf), 0,
                               (struct sockaddr *)&from, &from_len);
        if (got < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
                break;
            break;
        }
        if ((size_t)got > CE_NET_MTU)
            continue;
        char text[NET_SIM_NAME];
        snprintf(text, sizeof(text), "%s:%u", inet_ntoa(from.sin_addr),
                 (unsigned)ntohs(from.sin_port));
        net_handle_packet(node, text, &from, buf, (size_t)got);
    }
}
#endif

void ce_net_node_poll(ce_net_node *node, float dt)
{
    if (node == NULL)
        return;
    if (!net_finite(dt) || dt <= 0.0f)
        dt = 0.0f;
    node->time += (double)dt;
    double now = node->time;

    if (node->sim != NULL)
        net_process_inbox(node);
#if NET_USE_SOCKETS
    else
        net_poll_socket(node);
#endif

    /* Handshake retries and timeout. */
    if (node->connecting && !node->connected) {
        if (now - node->connect_last_send >= NET_CONNECT_RETRY) {
            net_send_connect_request(node);
            node->connect_last_send = now;
        }
        if (now - node->connect_started >= NET_CONNECT_TIMEOUT) {
            node->connecting = false;
            net_emit(node, CE_NET_EVENT_ERROR, 0, 0, false, NULL, 0);
        }
    }

    /* Retransmissions, pings and timeouts. */
    for (int i = 1; i <= CE_NET_MAX_PEERS; ++i) {
        net_peer *peer = &node->peers[i];
        if (!peer->active)
            continue;
        for (int s = 0; s < NET_SENT_CAP; ++s) {
            net_sent *sp = &node->sent[s];
            if (!sp->active || sp->peer != i)
                continue;
            float rto = peer->rto;
            if (rto < NET_RTO_MIN)
                rto = NET_RTO_MIN;
            if (now - sp->last_send >= (double)rto) {
                sp->last_send = now;
                net_transmit_reliable(node, peer, sp->seq, sp->payload, sp->payload_size, true);
            }
        }
        if (now - peer->last_ping >= NET_PING_INTERVAL &&
            (node->is_server || node->connected))
            net_send_ping(node, peer);
        if (now - peer->last_recv >= NET_PEER_TIMEOUT) {
            if (node->is_server) {
                net_clear_peer_local(node, i);
            } else {
                int id = peer->id;
                net_peer_reset(node, id);
                node->connected = false;
                node->connecting = false;
                node->local_id = 0;
                net_emit(node, CE_NET_EVENT_DISCONNECTED, CE_NET_SERVER_ID, 0, true, NULL, 0);
            }
        }
    }
}

/* --- blob serialization -------------------------------------------------- */

void ce_blob_writer_init(ce_blob_writer *writer, void *buffer, size_t capacity)
{
    if (writer == NULL)
        return;
    writer->data = (uint8_t *)buffer;
    writer->capacity = buffer != NULL ? capacity : 0;
    writer->size = 0;
    writer->ok = buffer != NULL || capacity == 0;
}

static bool net_blob_reserve(ce_blob_writer *writer, size_t extra)
{
    if (writer == NULL || !writer->ok)
        return false;
    if (extra > writer->capacity - writer->size) {
        writer->ok = false;
        return false;
    }
    return true;
}

bool ce_blob_write_u8(ce_blob_writer *writer, uint8_t value)
{
    if (!net_blob_reserve(writer, 1))
        return false;
    writer->data[writer->size++] = value;
    return true;
}

bool ce_blob_write_u16(ce_blob_writer *writer, uint16_t value)
{
    if (!net_blob_reserve(writer, 2))
        return false;
    net_put_u16(writer->data + writer->size, value);
    writer->size += 2;
    return true;
}

bool ce_blob_write_u32(ce_blob_writer *writer, uint32_t value)
{
    if (!net_blob_reserve(writer, 4))
        return false;
    net_put_u32(writer->data + writer->size, value);
    writer->size += 4;
    return true;
}

bool ce_blob_write_u64(ce_blob_writer *writer, uint64_t value)
{
    if (!net_blob_reserve(writer, 8))
        return false;
    net_put_u32(writer->data + writer->size, (uint32_t)(value & 0xFFFFFFFFu));
    net_put_u32(writer->data + writer->size + 4, (uint32_t)(value >> 32));
    writer->size += 8;
    return true;
}

bool ce_blob_write_f32(ce_blob_writer *writer, float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return ce_blob_write_u32(writer, bits);
}

bool ce_blob_write_v2(ce_blob_writer *writer, ce_v2 value)
{
    return ce_blob_write_f32(writer, value.x) && ce_blob_write_f32(writer, value.y);
}

bool ce_blob_write_v3(ce_blob_writer *writer, ce_v3 value)
{
    return ce_blob_write_f32(writer, value.x) && ce_blob_write_f32(writer, value.y) &&
           ce_blob_write_f32(writer, value.z);
}

bool ce_blob_write_string(ce_blob_writer *writer, const char *text)
{
    if (text == NULL)
        text = "";
    size_t len = strlen(text);
    if (len > 0xFFFFu)
        return false;
    if (!net_blob_reserve(writer, 2 + len)) {
        return false;
    }
    net_put_u16(writer->data + writer->size, (uint16_t)len);
    writer->size += 2;
    memcpy(writer->data + writer->size, text, len);
    writer->size += len;
    return true;
}

bool ce_blob_write_bytes(ce_blob_writer *writer, const void *data, size_t size)
{
    if (size > 0 && data == NULL)
        return false;
    if (!net_blob_reserve(writer, size))
        return false;
    if (size > 0)
        memcpy(writer->data + writer->size, data, size);
    writer->size += size;
    return true;
}

size_t ce_blob_writer_size(const ce_blob_writer *writer)
{
    return writer != NULL ? writer->size : 0;
}

void ce_blob_reader_init(ce_blob_reader *reader, const void *data, size_t size)
{
    if (reader == NULL)
        return;
    reader->data = (const uint8_t *)data;
    reader->size = data != NULL ? size : 0;
    reader->offset = 0;
    reader->ok = data != NULL || size == 0;
}

static bool net_blob_take(ce_blob_reader *reader, size_t bytes, const uint8_t **out)
{
    if (reader == NULL || !reader->ok)
        return false;
    if (bytes > reader->size - reader->offset) {
        reader->ok = false;
        return false;
    }
    *out = reader->data + reader->offset;
    reader->offset += bytes;
    return true;
}

uint8_t ce_blob_read_u8(ce_blob_reader *reader)
{
    const uint8_t *p = NULL;
    if (!net_blob_take(reader, 1, &p))
        return 0;
    return p[0];
}

uint16_t ce_blob_read_u16(ce_blob_reader *reader)
{
    const uint8_t *p = NULL;
    if (!net_blob_take(reader, 2, &p))
        return 0;
    return net_get_u16(p);
}

uint32_t ce_blob_read_u32(ce_blob_reader *reader)
{
    const uint8_t *p = NULL;
    if (!net_blob_take(reader, 4, &p))
        return 0;
    return net_get_u32(p);
}

uint64_t ce_blob_read_u64(ce_blob_reader *reader)
{
    const uint8_t *p = NULL;
    if (!net_blob_take(reader, 8, &p))
        return 0;
    return net_get_u64(p);
}

float ce_blob_read_f32(ce_blob_reader *reader)
{
    const uint8_t *p = NULL;
    if (!net_blob_take(reader, 4, &p))
        return 0.0f;
    return net_get_f32(p);
}

ce_v2 ce_blob_read_v2(ce_blob_reader *reader)
{
    float x = ce_blob_read_f32(reader);
    float y = ce_blob_read_f32(reader);
    return ce_v2_make(x, y);
}

ce_v3 ce_blob_read_v3(ce_blob_reader *reader)
{
    float x = ce_blob_read_f32(reader);
    float y = ce_blob_read_f32(reader);
    float z = ce_blob_read_f32(reader);
    return ce_v3_make(x, y, z);
}

const char *ce_blob_read_string(ce_blob_reader *reader, char *buffer, size_t capacity)
{
    const uint8_t *p = NULL;
    if (!net_blob_take(reader, 2, &p))
        return NULL;
    uint16_t len = net_get_u16(p);
    const uint8_t *text = NULL;
    if (!net_blob_take(reader, len, &text))
        return NULL;
    if (buffer == NULL || capacity == 0 || (size_t)len >= capacity)
        return NULL;
    memcpy(buffer, text, len);
    buffer[len] = '\0';
    return buffer;
}

bool ce_blob_read_bytes(ce_blob_reader *reader, void *out, size_t size)
{
    if (size > 0 && out == NULL)
        return false;
    const uint8_t *p = NULL;
    if (!net_blob_take(reader, size, &p))
        return false;
    if (size > 0)
        memcpy(out, p, size);
    return true;
}

bool ce_blob_reader_ok(const ce_blob_reader *reader)
{
    return reader != NULL && reader->ok;
}

/* --- replication --------------------------------------------------------- */

static int net_rep_find_entity(ce_net_replication *rep, uint32_t entity)
{
    if (rep == NULL || entity == 0u)
        return -1;
    for (int i = 0; i < CE_NET_REPLICATION_MAX_ENTITIES; ++i) {
        if (rep->entities[i].used && rep->entities[i].id == entity)
            return i;
    }
    return -1;
}

static int net_rep_property_index(const ce_net_replication *rep, int property)
{
    if (rep == NULL || property < 0 || property >= rep->property_count)
        return -1;
    return property;
}

ce_net_replication *ce_net_replication_create(ce_net_node *node, int property_count,
                                              const size_t *property_sizes,
                                              ce_net_rep_spawn_fn on_spawn,
                                              ce_net_rep_despawn_fn on_despawn,
                                              ce_net_rep_state_fn on_state, void *user)
{
    if (node == NULL || property_count < 1 || property_count > CE_NET_REPLICATION_MAX_PROPERTIES ||
        property_sizes == NULL || node->replication != NULL)
        return NULL;
    for (int i = 0; i < property_count; ++i) {
        if (property_sizes[i] < 1 || property_sizes[i] > CE_NET_REPLICATION_MAX_PROPERTY_SIZE)
            return NULL;
    }
    ce_net_replication *rep = (ce_net_replication *)calloc(1, sizeof(*rep));
    if (rep == NULL)
        return NULL;
    rep->node = node;
    rep->property_count = property_count;
    for (int i = 0; i < property_count; ++i)
        rep->property_sizes[i] = property_sizes[i];
    rep->on_spawn = on_spawn;
    rep->on_despawn = on_despawn;
    rep->on_state = on_state;
    rep->user = user;
    rep->next_entity = 1;
    node->replication = rep;
    return rep;
}

void ce_net_replication_destroy(ce_net_replication *rep)
{
    if (rep == NULL)
        return;
    for (int i = 0; i < CE_NET_REPLICATION_MAX_ENTITIES; ++i) {
        for (int p = 0; p < CE_NET_REPLICATION_MAX_PROPERTIES; ++p)
            free(rep->entities[i].values[p]);
    }
    if (rep->node != NULL && rep->node->replication == rep)
        rep->node->replication = NULL;
    free(rep);
}

uint32_t ce_net_replication_spawn(ce_net_replication *rep, int type)
{
    if (rep == NULL || rep->node == NULL || !rep->node->is_server)
        return 0;
    int slot = -1;
    for (int i = 0; i < CE_NET_REPLICATION_MAX_ENTITIES; ++i) {
        if (!rep->entities[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0)
        return 0;
    uint32_t id = rep->next_entity++;
    if (rep->next_entity == 0u)
        rep->next_entity = 1u;
    memset(&rep->entities[slot], 0, sizeof(rep->entities[slot]));
    rep->entities[slot].used = true;
    rep->entities[slot].id = id;
    rep->entities[slot].type = type;
    for (int p = 0; p < rep->property_count; ++p) {
        rep->entities[slot].values[p] = (uint8_t *)calloc(1, rep->property_sizes[p]);
        if (rep->entities[slot].values[p] == NULL) {
            for (int q = 0; q < p; ++q)
                free(rep->entities[slot].values[q]);
            memset(&rep->entities[slot], 0, sizeof(rep->entities[slot]));
            return 0;
        }
    }
    rep->entities[slot].spawn_pending = true;
    return id;
}

static bool net_rep_send_spawn(ce_net_replication *rep, uint32_t entity, int type)
{
    uint8_t buf[11];
    buf[0] = 0; /* spawn */
    net_put_u32(buf + 1, entity);
    net_put_u16(buf + 5, (uint16_t)(type & 0xFFFF));
    net_put_u32(buf + 7, (uint32_t)rep->property_count);
    return net_send_kind(rep->node, CE_NET_BROADCAST, CE_NET_REPLICATION_CHANNEL,
                         NET_MSG_REPLICATION, buf, 11, true);
}

static void net_rep_handle(ce_net_node *node, const uint8_t *data, size_t size)
{
    ce_net_replication *rep = node->replication;
    if (rep == NULL || data == NULL || size < 1)
        return;
    if (!node->is_server) {
        uint8_t sub = data[0];
        if (sub == 0 && size >= 11) {
            uint32_t entity = net_get_u32(data + 1);
            int type = (int)net_get_u16(data + 5);
            if (net_rep_find_entity(rep, entity) >= 0)
                return;
            int slot = -1;
            for (int i = 0; i < CE_NET_REPLICATION_MAX_ENTITIES; ++i) {
                if (!rep->entities[i].used) {
                    slot = i;
                    break;
                }
            }
            if (slot < 0)
                return;
            memset(&rep->entities[slot], 0, sizeof(rep->entities[slot]));
            rep->entities[slot].used = true;
            rep->entities[slot].id = entity;
            rep->entities[slot].type = type;
            for (int p = 0; p < rep->property_count; ++p) {
                rep->entities[slot].values[p] =
                    (uint8_t *)calloc(1, rep->property_sizes[p]);
                if (rep->entities[slot].values[p] == NULL) {
                    for (int q = 0; q < p; ++q)
                        free(rep->entities[slot].values[q]);
                    memset(&rep->entities[slot], 0, sizeof(rep->entities[slot]));
                    return;
                }
            }
            if (rep->on_spawn != NULL)
                rep->on_spawn(node, entity, type, rep->user);
            return;
        }
        if (sub == 1 && size >= 5) {
            uint32_t entity = net_get_u32(data + 1);
            int slot = net_rep_find_entity(rep, entity);
            if (slot < 0)
                return;
            if (rep->on_despawn != NULL)
                rep->on_despawn(node, entity, rep->user);
            for (int p = 0; p < CE_NET_REPLICATION_MAX_PROPERTIES; ++p)
                free(rep->entities[slot].values[p]);
            memset(&rep->entities[slot], 0, sizeof(rep->entities[slot]));
            return;
        }
        if (sub == 2 && size >= 8) {
            uint32_t entity = net_get_u32(data + 1);
            int property = (int)data[5];
            int pidx = net_rep_property_index(rep, property);
            if (pidx < 0)
                return;
            uint16_t plen = net_get_u16(data + 6);
            if ((size_t)8 + plen > size || plen != rep->property_sizes[pidx])
                return;
            int slot = net_rep_find_entity(rep, entity);
            if (slot < 0)
                return;
            memcpy(rep->entities[slot].values[pidx], data + 8, plen);
            rep->entities[slot].stored[pidx] = true;
            if (rep->on_state != NULL)
                rep->on_state(node, entity, pidx, data + 8, plen, rep->user);
        }
    }
}

bool ce_net_replication_despawn(ce_net_replication *rep, uint32_t entity)
{
    if (rep == NULL || rep->node == NULL || !rep->node->is_server)
        return false;
    int slot = net_rep_find_entity(rep, entity);
    if (slot < 0)
        return false;
    uint8_t buf[5];
    buf[0] = 1;
    net_put_u32(buf + 1, entity);
    for (int p = 0; p < CE_NET_REPLICATION_MAX_PROPERTIES; ++p)
        free(rep->entities[slot].values[p]);
    memset(&rep->entities[slot], 0, sizeof(rep->entities[slot]));
    net_send_kind(rep->node, CE_NET_BROADCAST, CE_NET_REPLICATION_CHANNEL, NET_MSG_REPLICATION,
                  buf, sizeof(buf), true);
    return true;
}

bool ce_net_replication_has_entity(const ce_net_replication *rep, uint32_t entity)
{
    if (rep == NULL || entity == 0u)
        return false;
    for (int i = 0; i < CE_NET_REPLICATION_MAX_ENTITIES; ++i) {
        if (rep->entities[i].used && rep->entities[i].id == entity)
            return true;
    }
    return false;
}

bool ce_net_replication_set(ce_net_replication *rep, uint32_t entity, int property,
                            const void *data, size_t size)
{
    if (rep == NULL || rep->node == NULL || !rep->node->is_server || (size > 0 && data == NULL))
        return false;
    int pidx = net_rep_property_index(rep, property);
    if (pidx < 0 || size != rep->property_sizes[pidx])
        return false;
    int slot = net_rep_find_entity(rep, entity);
    if (slot < 0 || rep->entities[slot].values[pidx] == NULL)
        return false;
    if (memcmp(rep->entities[slot].values[pidx], data, size) == 0 &&
        rep->entities[slot].stored[pidx])
        return true;
    memcpy(rep->entities[slot].values[pidx], data, size);
    rep->entities[slot].stored[pidx] = true;
    rep->entities[slot].dirty[pidx] = true;
    return true;
}

static bool net_rep_set_scalar(ce_net_replication *rep, uint32_t entity, int property,
                               const void *data, size_t size)
{
    return ce_net_replication_set(rep, entity, property, data, size);
}

bool ce_net_replication_set_i32(ce_net_replication *rep, uint32_t entity, int property,
                                int32_t value)
{
    uint8_t buf[4];
    net_put_u32(buf, (uint32_t)value);
    return net_rep_set_scalar(rep, entity, property, buf, sizeof(buf));
}

bool ce_net_replication_set_f32(ce_net_replication *rep, uint32_t entity, int property,
                                float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    uint8_t buf[4];
    net_put_u32(buf, bits);
    return net_rep_set_scalar(rep, entity, property, buf, sizeof(buf));
}

bool ce_net_replication_set_v2(ce_net_replication *rep, uint32_t entity, int property,
                               ce_v2 value)
{
    uint8_t buf[8];
    uint32_t bx, by;
    memcpy(&bx, &value.x, sizeof(bx));
    memcpy(&by, &value.y, sizeof(by));
    net_put_u32(buf, bx);
    net_put_u32(buf + 4, by);
    return net_rep_set_scalar(rep, entity, property, buf, sizeof(buf));
}

bool ce_net_replication_set_v3(ce_net_replication *rep, uint32_t entity, int property,
                               ce_v3 value)
{
    uint8_t buf[12];
    uint32_t bx, by, bz;
    memcpy(&bx, &value.x, sizeof(bx));
    memcpy(&by, &value.y, sizeof(by));
    memcpy(&bz, &value.z, sizeof(bz));
    net_put_u32(buf, bx);
    net_put_u32(buf + 4, by);
    net_put_u32(buf + 8, bz);
    return net_rep_set_scalar(rep, entity, property, buf, sizeof(buf));
}

bool ce_net_replication_get(const ce_net_replication *rep, uint32_t entity, int property,
                            void *out, size_t out_size)
{
    if (rep == NULL || (out == NULL && out_size > 0))
        return false;
    int pidx = net_rep_property_index(rep, property);
    if (pidx < 0 || out_size < rep->property_sizes[pidx])
        return false;
    for (int i = 0; i < CE_NET_REPLICATION_MAX_ENTITIES; ++i) {
        if (rep->entities[i].used && rep->entities[i].id == entity) {
            if (rep->entities[i].values[pidx] == NULL)
                return false;
            memcpy(out, rep->entities[i].values[pidx], rep->property_sizes[pidx]);
            return true;
        }
    }
    return false;
}

bool ce_net_replication_get_i32(const ce_net_replication *rep, uint32_t entity, int property,
                                int32_t *out)
{
    uint8_t buf[4];
    if (rep == NULL || out == NULL || property < 0 || property >= rep->property_count ||
        rep->property_sizes[property] != 4)
        return false;
    if (!ce_net_replication_get(rep, entity, property, buf, sizeof(buf)))
        return false;
    *out = (int32_t)net_get_u32(buf);
    return true;
}

bool ce_net_replication_get_f32(const ce_net_replication *rep, uint32_t entity, int property,
                                float *out)
{
    uint8_t buf[4];
    if (rep == NULL || out == NULL || property < 0 || property >= rep->property_count ||
        rep->property_sizes[property] != 4)
        return false;
    if (!ce_net_replication_get(rep, entity, property, buf, sizeof(buf)))
        return false;
    *out = net_get_f32(buf);
    return true;
}

bool ce_net_replication_get_v2(const ce_net_replication *rep, uint32_t entity, int property,
                               ce_v2 *out)
{
    uint8_t buf[8];
    if (rep == NULL || out == NULL || property < 0 || property >= rep->property_count ||
        rep->property_sizes[property] != 8)
        return false;
    if (!ce_net_replication_get(rep, entity, property, buf, sizeof(buf)))
        return false;
    uint32_t bx = net_get_u32(buf);
    uint32_t by = net_get_u32(buf + 4);
    float x, y;
    memcpy(&x, &bx, sizeof(x));
    memcpy(&y, &by, sizeof(y));
    *out = ce_v2_make(x, y);
    return true;
}

bool ce_net_replication_get_v3(const ce_net_replication *rep, uint32_t entity, int property,
                               ce_v3 *out)
{
    uint8_t buf[12];
    if (rep == NULL || out == NULL || property < 0 || property >= rep->property_count ||
        rep->property_sizes[property] != 12)
        return false;
    if (!ce_net_replication_get(rep, entity, property, buf, sizeof(buf)))
        return false;
    uint32_t bx = net_get_u32(buf);
    uint32_t by = net_get_u32(buf + 4);
    uint32_t bz = net_get_u32(buf + 8);
    float x, y, z;
    memcpy(&x, &bx, sizeof(x));
    memcpy(&y, &by, sizeof(y));
    memcpy(&z, &bz, sizeof(z));
    *out = ce_v3_make(x, y, z);
    return true;
}

int ce_net_replication_tick(ce_net_replication *rep)
{
    if (rep == NULL || rep->node == NULL || !rep->node->is_server)
        return 0;
    int sent = 0;
    for (int i = 0; i < CE_NET_REPLICATION_MAX_ENTITIES; ++i) {
        if (!rep->entities[i].used)
            continue;
        uint32_t entity = rep->entities[i].id;
        if (rep->entities[i].spawn_pending) {
            if (!net_rep_send_spawn(rep, entity, rep->entities[i].type))
                continue;
            rep->entities[i].spawn_pending = false;
            for (int p = 0; p < rep->property_count; ++p)
                rep->entities[i].dirty[p] = true;
        }
        for (int p = 0; p < rep->property_count; ++p) {
            if (!rep->entities[i].dirty[p] || rep->entities[i].values[p] == NULL)
                continue;
            size_t plen = rep->property_sizes[p];
            uint8_t buf[8 + CE_NET_REPLICATION_MAX_PROPERTY_SIZE];
            buf[0] = 2;
            net_put_u32(buf + 1, entity);
            buf[5] = (uint8_t)p;
            net_put_u16(buf + 6, (uint16_t)plen);
            memcpy(buf + 8, rep->entities[i].values[p], plen);
            if (net_send_kind(rep->node, CE_NET_BROADCAST, CE_NET_REPLICATION_CHANNEL,
                              NET_MSG_REPLICATION, buf, 8 + plen, true)) {
                rep->entities[i].dirty[p] = false;
                sent++;
            }
        }
    }
    return sent;
}

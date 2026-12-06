/*
 * wifi_flood.c - raw WiFi mesh throughput and delivery on the simulator
 * (NFR4, NFR5, tribunal test T1).
 *
 * Node E (5) sends numbered packets to the bridge, node A (1), straight
 * through the simulated WiFi mesh (host/sim/sim_mesh.c), with no ALFP and
 * therefore no resends. The neighbour table is the one the boards use
 * (third_party/wifi_mesh/wifi_mesh_config.h): E hears only C and D, so every
 * packet needs 2 hops and flooding gives it two paths.
 *
 * The simulator models the 115 200 baud Pico to ESP-01 UART, ESP-NOW
 * listen-before-talk, collisions, half duplex, the 5-30 ms relay delay, the
 * 30 s duplicate cache, hop limit 4 and random loss on every link. It is a
 * model of the mesh with the same rules, not wifi_mesh.c itself.
 *
 *   ./wifi_flood [loss=0.2] [packets=200] [len=240] [gap=0] [trials=20]
 *                [seed=1] [chain=0]
 *
 * loss = chance each link drops each packet. gap = ms between the sender's
 * packets; 0 = as fast as its send queue takes them (the most the mesh can
 * carry). chain=1 links only E-C-A (one relay, no second path) for comparison.
 * For each trial and on average it prints:
 *   delivered = packets that reached A, of those sent (no resends)
 *   rate      = delivered packets per second over the whole run, from the
 *               first send to the last send or delivery, whichever is later
 * and the last trial's mesh counters for every node (rxerr = frames lost to a
 * collision or to the receiver transmitting at the same time).
 */
#include "float_types.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sim_mesh.h"
#include "wifi_mesh_config.h"

#define FLOOD_SENDER      5u
#define FLOOD_NODES       5u
#define FLOOD_MAX_PACKETS 4096u
#define FLOOD_MAX_LEN     240u    /* 245 B ESP-NOW frame minus 5 B header */
#define FLOOD_SETTLE_MS   500u    /* heartbeats start before the first packet */
#define FLOOD_DRAIN_MS    3000u   /* time for the last packets to arrive */
#define FLOOD_LIMIT_MS    600000u /* a trial never runs longer than this */

typedef struct
{
    float32_t loss;
    uint32_t  packets;
    uint32_t  len;
    uint32_t  gap_ms;
    uint32_t  trials;
    uint32_t  seed;
    bool      b_chain;
} flood_cfg_t;

typedef struct
{
    uint32_t sent;
    uint32_t delivered;
    uint32_t first_send_ms;
    uint32_t last_send_ms;
    uint32_t last_rx_ms;
} flood_result_t;

static bool s_seen[FLOOD_MAX_PACKETS];

static void parse_arg (flood_cfg_t* p_cfg, const char* p_arg)
{
    char      key[16];
    float64_t value = 0.0;

    if (2 != sscanf(p_arg, "%15[^=]=%lf", key, &value))
    {
        fprintf(stderr, "ignored: %s (expected key=value)\n", p_arg);
    }
    else if (0 == strcmp(key, "loss"))
    {
        p_cfg->loss = (float32_t)value;
    }
    else if (0 == strcmp(key, "packets"))
    {
        p_cfg->packets = (uint32_t)value;
    }
    else if (0 == strcmp(key, "len"))
    {
        p_cfg->len = (uint32_t)value;
    }
    else if (0 == strcmp(key, "gap"))
    {
        p_cfg->gap_ms = (uint32_t)value;
    }
    else if (0 == strcmp(key, "trials"))
    {
        p_cfg->trials = (uint32_t)value;
    }
    else if (0 == strcmp(key, "seed"))
    {
        p_cfg->seed = (uint32_t)value;
    }
    else if (0 == strcmp(key, "chain"))
    {
        p_cfg->b_chain = (0.0 != value);
    }
    else
    {
        fprintf(stderr, "ignored: unknown key %s\n", key);
    }
}

/* Links from the boards' WiFi neighbour table (topology filter on), or the
 * single path E-C-A. */
static void build_topology (sim_cfg_t* p_cfg, bool b_chain)
{
    if (b_chain)
    {
        sim_link(p_cfg, SIM_WIFI, FLOOD_SENDER, 3u);
        sim_link(p_cfg, SIM_WIFI, 3u, WIFI_MESH_BRIDGE_NODE);
        return;
    }
    for (uint8_t node = 1u; node <= FLOOD_NODES; node++)
    {
        for (uint8_t peer = 1u; peer <= FLOOD_NODES; peer++)
        {
            if (0u != (wifi_mesh_neighbours[node] & (1u << peer)))
            {
                sim_link(p_cfg, SIM_WIFI, node, peer);
            }
        }
    }
}

/* Read everything node `node` has received; count E's packets at A once. */
static void drain (uint8_t node, flood_result_t* p_res)
{
    uint8_t src = 0u;
    uint8_t buf[256];

    for (;;)
    {
        int len = g_sim_wifi.p_recv(&src, buf, (uint16_t)sizeof(buf));
        if (len < 2)
        {
            break; /* nothing left (MESH_RECV_NONE) or not one of ours */
        }
        uint32_t seq = (uint32_t)buf[0] | ((uint32_t)buf[1] << 8);
        if ((WIFI_MESH_BRIDGE_NODE == node) && (FLOOD_SENDER == src) &&
            (seq < FLOOD_MAX_PACKETS) && (!s_seen[seq]))
        {
            s_seen[seq] = true;
            p_res->delivered++;
            p_res->last_rx_ms = sim_now();
        }
    }
}

/* One simulated millisecond: radios, then every node's main loop. */
static void step_ms (flood_result_t* p_res)
{
    sim_tick();
    for (uint8_t node = 1u; node <= FLOOD_NODES; node++)
    {
        sim_set_current(node);
        g_sim_wifi.p_poll();
        drain(node, p_res);
    }
}

static void try_send (const flood_cfg_t* p_cfg, flood_result_t* p_res,
                      uint32_t* p_next_ms)
{
    uint8_t payload[FLOOD_MAX_LEN];

    if ((int32_t)(sim_now() - *p_next_ms) < 0)
    {
        return;
    }
    memset(payload, (int)(p_res->sent & 0xFFu), sizeof(payload));
    payload[0] = (uint8_t)(p_res->sent & 0xFFu);
    payload[1] = (uint8_t)(p_res->sent >> 8);
    sim_set_current(FLOOD_SENDER);
    if (g_sim_wifi.p_send(WIFI_MESH_BRIDGE_NODE, payload, (uint16_t)p_cfg->len))
    {
        p_res->sent++;
        p_res->last_send_ms = sim_now();
        *p_next_ms          = sim_now() + p_cfg->gap_ms;
    }
}

static flood_result_t run_trial (const flood_cfg_t* p_cfg, uint32_t trial)
{
    sim_cfg_t      cfg;
    flood_result_t res;

    memset(&res, 0, sizeof(res));
    memset(s_seen, 0, sizeof(s_seen));
    sim_default_cfg(&cfg, (uint8_t)FLOOD_NODES);
    cfg.seed = (p_cfg->seed * 1000u) + trial;
    build_topology(&cfg, p_cfg->b_chain);
    cfg.kind[SIM_WIFI].link_loss = p_cfg->loss;
    sim_init(&cfg);

    for (uint32_t tick = 0u; tick < FLOOD_SETTLE_MS; tick++)
    {
        step_ms(&res);
    }
    res.first_send_ms = sim_now();
    uint32_t next_ms  = sim_now();
    while ((res.sent < p_cfg->packets) &&
           ((sim_now() - res.first_send_ms) < FLOOD_LIMIT_MS))
    {
        try_send(p_cfg, &res, &next_ms);
        step_ms(&res);
    }
    for (uint32_t tick = 0u; tick < FLOOD_DRAIN_MS; tick++)
    {
        step_ms(&res);
    }
    return res;
}

static void print_counters (void)
{
    for (uint8_t node = 1u; node <= FLOOD_NODES; node++)
    {
        mesh_stats_t stats;
        sim_get_stats(node, SIM_WIFI, &stats);
        printf("  node %u: sent %u, relayed %u, delivered %u, duplicates %u, "
               "rxerr %u, queue full %u\n",
               node, stats.tx_count, stats.relayed, stats.delivered,
               stats.dup_dropped, stats.rx_error,
               stats.rx_overflow + stats.relay_overflow);
    }
}

static float64_t rate_of (const flood_result_t* p_res)
{
    uint32_t end_ms  = (p_res->last_rx_ms > p_res->last_send_ms)
                           ? p_res->last_rx_ms
                           : p_res->last_send_ms;
    uint32_t span_ms = end_ms - p_res->first_send_ms;
    return (0u == span_ms) ? 0.0 : (p_res->delivered * 1000.0) / span_ms;
}

int main (int argc, char** pp_argv)
{
    flood_cfg_t cfg = {0.2f, 200u, FLOOD_MAX_LEN, 0u, 20u, 1u, false};
    for (int idx = 1; idx < argc; idx++)
    {
        parse_arg(&cfg, pp_argv[idx]);
    }
    if ((0u == cfg.packets) || (cfg.packets > FLOOD_MAX_PACKETS) ||
        (cfg.len < 2u) || (cfg.len > FLOOD_MAX_LEN) || (0u == cfg.trials))
    {
        fprintf(stderr, "packets 1-%u, len 2-%u, trials >= 1\n",
                FLOOD_MAX_PACKETS, FLOOD_MAX_LEN);
        return 2;
    }
    printf("wifi_flood: E -> A over %s, loss=%.2f per link, %u x %u B, "
           "gap=%u ms, %u trials, seed=%u\n",
           cfg.b_chain ? "E-C-A only" : "the boards' WiFi neighbour table",
           (float64_t)cfg.loss, cfg.packets, cfg.len, cfg.gap_ms, cfg.trials,
           cfg.seed);

    float64_t sum_pct  = 0.0;
    float64_t sum_rate = 0.0;
    float64_t min_pct  = 100.0;
    float64_t min_rate = 1e9;
    for (uint32_t trial = 0u; trial < cfg.trials; trial++)
    {
        flood_result_t res  = run_trial(&cfg, trial);
        float64_t      pct  = (100.0 * res.delivered) / cfg.packets;
        float64_t      rate = rate_of(&res);
        printf("trial %2u: sent %u, delivered %u (%.1f%%), %.1f packets/s\n",
               trial, res.sent, res.delivered, pct, rate);
        sum_pct += pct;
        sum_rate += rate;
        min_pct  = (pct < min_pct) ? pct : min_pct;
        min_rate = (rate < min_rate) ? rate : min_rate;
    }
    printf("summary: delivered mean %.1f%% (worst %.1f%%), rate mean %.1f "
           "packets/s (worst %.1f) = %.1f KB/s of payload\n",
           sum_pct / cfg.trials, min_pct, sum_rate / cfg.trials, min_rate,
           (sum_rate / cfg.trials) * cfg.len / 1000.0);
    printf("mesh counters, last trial:\n");
    print_counters();
    return 0;
}

/*** end of file ***/


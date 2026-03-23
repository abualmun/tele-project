#ifndef STACK_H
#define STACK_H

#include "ip_generator.h"
#include "pdcp.h"
#include "rlc.h"
#include "mac.h"
#include "loopback.h"

/* =========================================================
 * stack.h  —  Full L2 Stack Orchestrator
 * OWNER: P5 (integration, Day 3)
 *
 * Wires all layers together for one complete UL→loopback→DL
 * round trip. Used by main.c and the profiling harness.
 * ========================================================= */

/* Complete stack context — one instance per test run */
typedef struct {
    /* Config */
    IPGenConfig     ip_config;
    PDCPConfig      pdcp_config;

    /* Layer entities */
    PDCPEntity      pdcp;
    RLCEntity       rlc;
    MACEntity       mac;
    LoopbackQueue   loopback;

    /* Profiling timestamps (filled by stack_run) */
    double          t_ip_us;     /* IP generation time  (microseconds) */
    double          t_pdcp_us;   /* PDCP TX+RX time     (microseconds) */
    double          t_rlc_us;    /* RLC TX+RX time      (microseconds) */
    double          t_mac_us;    /* MAC TX+RX time      (microseconds) */
    double          t_total_us;  /* end-to-end time     (microseconds) */
} StackContext;

/* ----- Lifecycle ---------------------------------------- */

/*
 * stack_init()
 * Initialises all layers with the provided configs.
 * Call once before stack_run().
 * Returns: 0 on success, -1 on any layer init failure
 */
int stack_init(StackContext* ctx,
               const IPGenConfig*  ip_cfg,
               const PDCPConfig*   pdcp_cfg,
               uint32_t            tb_size);

/*
 * stack_destroy()
 * Tears down all layers cleanly.
 */
void stack_destroy(StackContext* ctx);

/* ----- Run one full round trip -------------------------- */

/*
 * stack_run_once()
 *
 * Executes one complete UL → loopback → DL cycle:
 *
 *   1. IP:   generate one IP packet
 *   2. PDCP: pdcp_tx_process()
 *   3. RLC:  rlc_tx_process()   (may produce multiple PDUs)
 *   4. MAC:  mac_tx_build_transport_block()
 *   5. Loop: loopback_push() → loopback_pop()
 *   6. MAC:  mac_rx_parse_transport_block()
 *   7. RLC:  rlc_rx_process()
 *   8. PDCP: pdcp_rx_process()
 *   9. Verify output IP packet matches input
 *
 * Profiling timestamps are recorded into ctx->t_*_us.
 *
 * Returns:
 *    0  — round trip successful, output matches input
 *   -1  — processing error in one of the layers
 *   -2  — output packet does not match input (data corruption)
 */
int stack_run_once(StackContext* ctx);

/*
 * stack_run_n()
 *
 * Runs stack_run_once() n times and accumulates timing.
 * Used for profiling across varying packet sizes.
 *
 * Returns: number of successful round trips
 */
int stack_run_n(StackContext* ctx, int n);

/* ----- Profiling report --------------------------------- */

/*
 * stack_print_profile()
 *
 * Prints a formatted timing table for each sublayer.
 * P6 uses this output directly in the report.
 *
 * Example output:
 *   Layer    |  Time (us) |  % of total
 *   ---------|------------|------------
 *   IP Gen   |       12.3 |        2.1%
 *   PDCP TX  |      245.1 |       42.0%
 *   RLC TX   |       98.4 |       16.9%
 *   MAC TX   |       44.2 |        7.6%
 *   MAC RX   |       41.8 |        7.2%
 *   RLC RX   |       89.7 |       15.4%
 *   PDCP RX  |       51.3 |        8.8%
 *   ---------|------------|------------
 *   TOTAL    |      582.8 |      100.0%
 */
void stack_print_profile(const StackContext* ctx);

#endif /* STACK_H */

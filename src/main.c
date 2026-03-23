/*
 * main.c  —  5G NR Layer 2 Stack Demo + Profiling
 * =================================================
 * OWNER: P5 (integration lead)
 *
 * Runs the full stack across multiple packet sizes and
 * prints the profiling table that P6 uses in the report.
 *
 * Compile:
 *   gcc -Wall -g -I./include src/*.c -o 5g_l2_stack -lm
 *
 * Run:
 *   ./5g_l2_stack
 */

#include "stack.h"
#include <stdio.h>
#include <string.h>

/* Packet sizes to test (bytes of IP payload) */
static const uint16_t TEST_SIZES[] = { 64, 256, 512, 1024, 4096, 8192 };
#define NUM_SIZES (sizeof(TEST_SIZES) / sizeof(TEST_SIZES[0]))

#define RUNS_PER_SIZE  100   /* average over N runs for stable timing */

int main(void)
{
    printf("=========================================\n");
    printf("  5G NR Layer 2 Stack  —  UE Simulator\n");
    printf("=========================================\n\n");

    /* ---- Default configs -------------------------------- */

    IPGenConfig ip_cfg = {
        .src_ip       = 0xC0A80101,   /* 192.168.1.1 */
        .dst_ip       = 0xC0A80102,   /* 192.168.1.2 */
        .src_port     = 5000,
        .dst_port     = 5001,
        .payload_size = 1024,
        .bearer_id    = 1
    };

    PDCPConfig pdcp_cfg = {
        .bearer_id    = 1,
        .cipher_algo  = PDCP_CIPHER_NULL,  /* change to AES_128 if mbedTLS available */
        .integ_algo   = PDCP_INTEG_NULL,
        .sn_size      = 12,
        /* keys are all-zero for testing */
        .cipher_key   = {0},
        .integ_key    = {0}
    };

    /* ---- Single run demo -------------------------------- */
    printf("--- Single round trip demo (1024-byte payload) ---\n\n");

    StackContext ctx;
    if (stack_init(&ctx, &ip_cfg, &pdcp_cfg, 50000) != 0) {
        fprintf(stderr, "Stack init failed\n");
        return 1;
    }

    if (stack_run_once(&ctx) == 0) {
        stack_print_profile(&ctx);
        pdcp_print_stats(&ctx.pdcp);
        rlc_print_stats(&ctx.rlc);
        mac_print_stats(&ctx.mac);
        loopback_print_stats(&ctx.loopback);
    }

    stack_destroy(&ctx);

    /* ---- Profiling across payload sizes ----------------- */
    printf("\n--- Profiling: %d runs per payload size ---\n\n",
           RUNS_PER_SIZE);
    printf("%-12s %-12s %-12s %-12s %-12s %-12s\n",
           "Payload(B)", "IP(µs)", "PDCP(µs)", "RLC(µs)",
           "MAC(µs)", "Total(µs)");
    printf("%-12s %-12s %-12s %-12s %-12s %-12s\n",
           "----------", "------", "--------", "------",
           "------", "---------");

    for (size_t s = 0; s < NUM_SIZES; s++) {
        ip_cfg.payload_size = TEST_SIZES[s];

        StackContext c;
        stack_init(&c, &ip_cfg, &pdcp_cfg, 50000);
        int ok = stack_run_n(&c, RUNS_PER_SIZE);

        if (ok > 0) {
            printf("%-12u %-12.2f %-12.2f %-12.2f %-12.2f %-12.2f\n",
                   TEST_SIZES[s],
                   c.t_ip_us,
                   c.t_pdcp_us,
                   c.t_rlc_us,
                   c.t_mac_us,
                   c.t_total_us);
        }
        stack_destroy(&c);
    }

    printf("\nDone.\n");
    return 0;
}

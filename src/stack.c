/*
 * stack.c  —  Full L2 Stack Orchestrator + Profiling
 * ====================================================
 * OWNER: P5 (integration lead)
 *
 * Wires all layers together into one UL→loopback→DL round trip.
 * Records per-layer timing for the profiling report.
 */

#include "stack.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

/* ---- Portable microsecond timer ----------------------- */
static double now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec / 1e3;
}

/* =========================================================
 * PUBLIC API
 * ========================================================= */

int stack_init(StackContext* ctx,
               const IPGenConfig*  ip_cfg,
               const PDCPConfig*   pdcp_cfg,
               uint32_t            tb_size)
{
    if (!ctx || !ip_cfg || !pdcp_cfg) return -1;
    memset(ctx, 0, sizeof(StackContext));

    memcpy(&ctx->ip_config,   ip_cfg,   sizeof(IPGenConfig));
    memcpy(&ctx->pdcp_config, pdcp_cfg, sizeof(PDCPConfig));

    /* PDCP */
    if (pdcp_init(&ctx->pdcp, pdcp_cfg) != 0) return -1;

    /* RLC: 1500-byte PDU limit, 12-bit SN */
    if (rlc_init(&ctx->rlc, 1500, 12) != 0) return -1;

    /* MAC: one DTCH logical channel */
    MACLogicalChannelConfig lc = {
        .lcid           = MAC_LCID_DTCH,
        .priority       = 1,
        .pbr            = 8000,
        .bucket_size_dur= 100
    };
    if (mac_init(&ctx->mac, &lc, 1) != 0) return -1;

    loopback_init(&ctx->loopback);

    (void)tb_size;
    printf("[Stack] Initialised.\n");
    return 0;
}

void stack_destroy(StackContext* ctx)
{
    if (!ctx) return;
    pdcp_destroy(&ctx->pdcp);
    rlc_destroy(&ctx->rlc);
    mac_destroy(&ctx->mac);
    printf("[Stack] Destroyed.\n");
}

/*
 * stack_run_once()
 *
 * Full round trip:
 *   IP → PDCP TX → RLC TX → MAC TX → Loopback
 *                                          ↓
 *   Verify  ← PDCP RX ← RLC RX ← MAC RX ←
 *
 * Timing is measured per layer using clock_gettime.
 */
int stack_run_once(StackContext* ctx)
{
    double t0, t1;
    int    ret;

    printf("[Stack] --- UPLINK ---\n");

    /* ===== UPLINK ===================================== */

    /* 1. IP: generate one dummy packet */
    printf("[Stack] Step 1: Generating IP packet (%u-byte payload)...\n",
           ctx->ip_config.payload_size);
    t0 = now_us();
    Packet* ul_ip = packet_alloc(DIR_UPLINK, ctx->ip_config.bearer_id);
    ret = ip_generate_packet(ul_ip, &ctx->ip_config);
    if (ret != 0) { packet_free(ul_ip); return -1; }
    t1 = now_us();
    ctx->t_ip_us += (t1 - t0);
    printf("[Stack] Step 1 DONE: IP packet ready, %u bytes (%.2f µs)\n",
           ul_ip->length, t1 - t0);

    /* Save original payload for verification at the end */
    uint8_t  orig_payload[MAX_PACKET_SIZE];
    uint16_t orig_len = ul_ip->length;
    memcpy(orig_payload, packet_data(ul_ip), orig_len);

    /* 2. PDCP TX */
    printf("[Stack] Step 2: PDCP TX — adding header, cipher, integrity...\n");
    t0 = now_us();
    ret = pdcp_tx_process(&ctx->pdcp, ul_ip);
    if (ret != 0) { packet_free(ul_ip); return -1; }
    t1 = now_us();
    ctx->t_pdcp_us += (t1 - t0);
    printf("[Stack] Step 2 DONE: PDCP TX complete, %u bytes (%.2f µs)\n",
           ul_ip->length, t1 - t0);

    /* 3. RLC TX: may produce multiple PDUs */
    printf("[Stack] Step 3: RLC TX — segmenting into PDUs...\n");
    t0 = now_us();
    Packet* rlc_pdus[64];
    int num_pdus = rlc_tx_process(&ctx->rlc, ul_ip, rlc_pdus, 64);
    if (num_pdus <= 0) { packet_free(ul_ip); return -1; }
    t1 = now_us();
    ctx->t_rlc_us += (t1 - t0);
    printf("[Stack] Step 3 DONE: RLC TX produced %d PDU(s) (%.2f µs)\n",
           num_pdus, t1 - t0);

    /* 4. MAC TX: multiplex into transport block */
    printf("[Stack] Step 4: MAC TX — multiplexing PDUs into transport block...\n");
    t0 = now_us();
    TransportBlock ul_tb;
    ret = mac_tx_build_transport_block(&ctx->mac,
                                        rlc_pdus, num_pdus,
                                        50000, &ul_tb);
    if (ret < 0) goto cleanup_ul;
    t1 = now_us();
    ctx->t_mac_us += (t1 - t0);
    printf("[Stack] Step 4 DONE: MAC TX transport block built (%.2f µs)\n",
           t1 - t0);

    /* 5. Loopback: UL TB → DL TB */
    printf("[Stack] Step 5: Loopback — sending UL transport block to DL...\n");
    loopback_push(&ctx->loopback, &ul_tb);
    printf("[Stack] Step 5 DONE: Transport block is now in the loopback queue\n");

    printf("[Stack] --- DOWNLINK ---\n");

    /* ===== DOWNLINK =================================== */

    TransportBlock dl_tb;
    if (loopback_pop(&ctx->loopback, &dl_tb) != 0) goto cleanup_ul;
    printf("[Stack] Transport block popped from loopback queue\n");

    /* 6. MAC RX: demultiplex */
    printf("[Stack] Step 6: MAC RX — demultiplexing transport block...\n");
    t0 = now_us();
    Packet* dl_pdus[64];
    int     dl_count = 0;
    ret = mac_rx_parse_transport_block(&ctx->mac, &dl_tb,
                                        dl_pdus, 64, &dl_count);
    if (ret < 0) goto cleanup_ul;
    ctx->t_mac_us += (now_us() - t0);
    printf("[Stack] Step 6 DONE: MAC RX extracted %d PDU(s) (%.2f µs)\n",
           dl_count, now_us() - t0);

    /* 7. RLC RX: reassemble (may need multiple PDUs) */
    printf("[Stack] Step 7: RLC RX — reassembling SDU from %d PDU(s)...\n",
           dl_count);
    t0 = now_us();
    Packet* dl_sdu = packet_alloc(DIR_DOWNLINK, ctx->ip_config.bearer_id);
    int complete = 0;
    for (int i = 0; i < dl_count; i++) {
        int r = rlc_rx_process(&ctx->rlc, dl_pdus[i], dl_sdu);
        if (r == 1) { complete = 1; break; }
    }
    ctx->t_rlc_us += (now_us() - t0);

    if (!complete) {
        fprintf(stderr, "[Stack] RLC RX: SDU not complete\n");
        goto cleanup_dl;
    }
    printf("[Stack] Step 7 DONE: RLC RX reassembled %u bytes\n", dl_sdu->length);

    /* 8. PDCP RX: decrypt and verify */
    printf("[Stack] Step 8: PDCP RX — stripping header, decipher, check integrity...\n");
    t0 = now_us();
    ret = pdcp_rx_process(&ctx->pdcp, dl_sdu);
    ctx->t_pdcp_us += (now_us() - t0);
    if (ret != 0) { goto cleanup_dl; }
    printf("[Stack] Step 8 DONE: PDCP RX complete, %u bytes\n", dl_sdu->length);

    /* 9. Verify: output packet must match original IP packet */
    printf("[Stack] Step 9: Verifying output matches original input...\n");
    if (dl_sdu->length != orig_len ||
        memcmp(packet_data(dl_sdu), orig_payload, orig_len) != 0) {
        fprintf(stderr, "[Stack] VERIFICATION FAILED: "
                        "output does not match input!\n");
        goto cleanup_dl;
    }

    printf("[Stack] Step 9 DONE: VERIFICATION PASSED\n");
    printf("[Stack] Round trip OK: %u bytes verified\n", orig_len);
    ctx->t_total_us = ctx->t_ip_us + ctx->t_pdcp_us
                    + ctx->t_rlc_us + ctx->t_mac_us;

    /* Cleanup */
    packet_free(ul_ip);
    packet_free(dl_sdu);
    for (int i = 0; i < num_pdus; i++) packet_free(rlc_pdus[i]);
    for (int i = 0; i < dl_count; i++) packet_free(dl_pdus[i]);
    return 0;

cleanup_dl:
    packet_free(dl_sdu);
    for (int i = 0; i < dl_count; i++) packet_free(dl_pdus[i]);
cleanup_ul:
    packet_free(ul_ip);
    for (int i = 0; i < num_pdus; i++) packet_free(rlc_pdus[i]);
    return -1;
}

int stack_run_n(StackContext* ctx, int n)
{
    int ok = 0;
    /* Reset timers */
    ctx->t_ip_us = ctx->t_pdcp_us = ctx->t_rlc_us
                 = ctx->t_mac_us  = ctx->t_total_us = 0.0;

    for (int i = 0; i < n; i++) {
        if (stack_run_once(ctx) == 0) ok++;
    }

    /* Average the timers */
    if (ok > 0) {
        ctx->t_ip_us   /= ok;
        ctx->t_pdcp_us /= ok;
        ctx->t_rlc_us  /= ok;
        ctx->t_mac_us  /= ok;
        ctx->t_total_us = ctx->t_ip_us + ctx->t_pdcp_us
                        + ctx->t_rlc_us + ctx->t_mac_us;
    }

    printf("[Stack] %d / %d runs successful\n", ok, n);
    return ok;
}

void stack_print_profile(const StackContext* ctx)
{
    double total = ctx->t_total_us;
    if (total == 0) total = 1;   /* avoid division by zero */

    printf("\n╔══════════════════════════════════════════════╗\n");
    printf("║      Protocol Stack Profiling Results        ║\n");
    printf("╠══════════════╦═══════════════╦═══════════════╣\n");
    printf("║ Layer        ║  Time (µs)    ║  %% of Total   ║\n");
    printf("╠══════════════╬═══════════════╬═══════════════╣\n");
    printf("║ IP Generator ║  %10.2f   ║  %10.1f%%  ║\n",
           ctx->t_ip_us,   100.0 * ctx->t_ip_us   / total);
    printf("║ PDCP TX+RX   ║  %10.2f   ║  %10.1f%%  ║\n",
           ctx->t_pdcp_us, 100.0 * ctx->t_pdcp_us / total);
    printf("║ RLC TX+RX    ║  %10.2f   ║  %10.1f%%  ║\n",
           ctx->t_rlc_us,  100.0 * ctx->t_rlc_us  / total);
    printf("║ MAC TX+RX    ║  %10.2f   ║  %10.1f%%  ║\n",
           ctx->t_mac_us,  100.0 * ctx->t_mac_us  / total);
    printf("╠══════════════╬═══════════════╬═══════════════╣\n");
    printf("║ TOTAL        ║  %10.2f   ║       100.0%%  ║\n", total);
    printf("╚══════════════╩═══════════════╩═══════════════╝\n\n");
}

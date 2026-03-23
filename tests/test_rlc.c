/*
 * test_rlc.c  —  Unit Tests for RLC TX (P1)
 * ==========================================
 * Run these after every change to rlc.c.
 * Each test prints PASS or FAIL clearly.
 *
 * Compile: gcc test_rlc.c rlc.c -I../include -o test_rlc
 * Run:     ./test_rlc
 */

#include "rlc.h"
#include "packet.h"
#include <stdio.h>
#include <string.h>
#include <assert.h>

/* ---- Test helpers --------------------------------------- */

#define TEST(name)   printf("\n[TEST] %s\n", name)
#define PASS()       printf("  --> PASS\n")
#define FAIL(msg)    printf("  --> FAIL: %s\n", msg)
#define CHECK(cond, msg) do { if (!(cond)) { FAIL(msg); return 0; } } while(0)

static int tests_run    = 0;
static int tests_passed = 0;

#define RUN_TEST(fn) do {                    \
    tests_run++;                             \
    if (fn()) tests_passed++;                \
} while(0)

/* =========================================================
 * TEST 1: Initialisation
 * Verifies that rlc_init sets all counters to 0 and
 * accepts valid configurations.
 * ========================================================= */
static int test_init_valid(void)
{
    TEST("rlc_init: valid config (12-bit SN, 1000-byte PDU)");
    RLCEntity e;
    int ret = rlc_init(&e, 1000, 12);
    CHECK(ret == 0,           "rlc_init returned error");
    CHECK(e.tx_next     == 0, "tx_next should start at 0");
    CHECK(e.tx_next_ack == 0, "tx_next_ack should start at 0");
    CHECK(e.rx_next     == 0, "rx_next should start at 0");
    CHECK(e.max_pdu_size == 1000, "max_pdu_size not stored");
    CHECK(e.sn_field_length == 12, "sn_field_length not stored");
    rlc_destroy(&e);
    PASS();
    return 1;
}

static int test_init_bad_sn(void)
{
    TEST("rlc_init: invalid SN bits (should return -1)");
    RLCEntity e;
    int ret = rlc_init(&e, 1000, 7);   /* 7 is not valid */
    CHECK(ret == -1, "should reject SN bits != 12 or 18");
    PASS();
    return 1;
}

static int test_init_bad_pdu_size(void)
{
    TEST("rlc_init: PDU size 0 (should return -1)");
    RLCEntity e;
    int ret = rlc_init(&e, 0, 12);
    CHECK(ret == -1, "should reject PDU size of 0");
    PASS();
    return 1;
}

/* =========================================================
 * TEST 2: No segmentation (small SDU)
 * SDU fits entirely in one PDU → SI should be 0x00.
 * ========================================================= */
static int test_tx_no_segmentation(void)
{
    TEST("rlc_tx_process: small SDU fits in one PDU (SI=00)");

    RLCEntity e;
    rlc_init(&e, 1500, 12);

    /* Create a small 100-byte SDU */
    Packet* sdu = packet_alloc(DIR_UPLINK, 1);
    uint8_t payload[100];
    memset(payload, 0xAB, sizeof(payload));
    packet_set_payload(sdu, payload, sizeof(payload));

    Packet* pdus[16];
    int count = rlc_tx_process(&e, sdu, pdus, 16);

    CHECK(count == 1, "should produce exactly 1 PDU for small SDU");

    /* Check SN was incremented */
    CHECK(e.tx_next == 1, "tx_next should be 1 after one SDU");

    /* The PDU header byte 0: D/C=1 (bit7), P=1 (bit6), SI=00 (bits5-4) */
    uint8_t* hdr = packet_data(pdus[0]);
    uint8_t  dc  = (hdr[0] >> 7) & 0x01;
    uint8_t  si  = (hdr[0] >> 4) & 0x03;

    CHECK(dc == 1,    "D/C bit should be 1 (data PDU)");
    CHECK(si == 0x00, "SI should be 00 (no segmentation)");

    packet_free(sdu);
    packet_free(pdus[0]);
    rlc_destroy(&e);
    PASS();
    return 1;
}

/* =========================================================
 * TEST 3: Segmentation (large SDU)
 * SDU is 3000 bytes, PDU max is 1000 → expect 3 PDUs.
 * SI pattern must be: 01, 11, 10.
 * ========================================================= */
static int test_tx_segmentation(void)
{
    TEST("rlc_tx_process: large SDU (3000 bytes) → 3 PDUs with SI 01,11,10");

    RLCEntity e;
    rlc_init(&e, 1000, 12);

    /* 3000-byte SDU */
    Packet* sdu = packet_alloc(DIR_UPLINK, 1);
    uint8_t payload[3000];
    for (int i = 0; i < 3000; i++) payload[i] = (uint8_t)(i & 0xFF);
    packet_set_payload(sdu, payload, 3000);

    Packet* pdus[16];
    int count = rlc_tx_process(&e, sdu, pdus, 16);

    CHECK(count == 3, "should produce exactly 3 PDUs");
    CHECK(e.tx_next == 3, "tx_next should be 3");

    /* Check SI fields */
    uint8_t si0 = (packet_data(pdus[0])[0] >> 4) & 0x03;
    uint8_t si1 = (packet_data(pdus[1])[0] >> 4) & 0x03;
    uint8_t si2 = (packet_data(pdus[2])[0] >> 4) & 0x03;

    CHECK(si0 == 0x01, "first  segment: SI should be 01");
    CHECK(si1 == 0x03, "middle segment: SI should be 11");
    CHECK(si2 == 0x02, "last   segment: SI should be 10");

    /* Poll bit should only be set on the last segment */
    uint8_t poll0 = (packet_data(pdus[0])[0] >> 6) & 0x01;
    uint8_t poll2 = (packet_data(pdus[2])[0] >> 6) & 0x01;
    CHECK(poll0 == 0, "poll bit should be 0 on first segment");
    CHECK(poll2 == 1, "poll bit should be 1 on last segment");

    /* SNs should be 0, 1, 2 */
    uint32_t sn0 = (uint32_t)(((packet_data(pdus[0])[0] & 0x0F) << 8) | packet_data(pdus[0])[1]);
    uint32_t sn1 = (uint32_t)(((packet_data(pdus[1])[0] & 0x0F) << 8) | packet_data(pdus[1])[1]);
    uint32_t sn2 = (uint32_t)(((packet_data(pdus[2])[0] & 0x0F) << 8) | packet_data(pdus[2])[1]);

    CHECK(sn0 == 0, "first PDU SN should be 0");
    CHECK(sn1 == 1, "second PDU SN should be 1");
    CHECK(sn2 == 2, "third PDU SN should be 2");

    packet_free(sdu);
    for (int i = 0; i < count; i++) packet_free(pdus[i]);
    rlc_destroy(&e);
    PASS();
    return 1;
}

/* =========================================================
 * TEST 4: Sequence number increments across multiple SDUs
 * Send 3 separate small SDUs. SNs should be 0, 1, 2.
 * ========================================================= */
static int test_tx_sn_increments(void)
{
    TEST("rlc_tx_process: SN increments correctly across 3 SDUs");

    RLCEntity e;
    rlc_init(&e, 1500, 12);

    for (int i = 0; i < 3; i++) {
        Packet* sdu = packet_alloc(DIR_UPLINK, 1);
        uint8_t payload[50];
        memset(payload, (uint8_t)i, sizeof(payload));
        packet_set_payload(sdu, payload, 50);

        Packet* pdus[4];
        int count = rlc_tx_process(&e, sdu, pdus, 4);
        CHECK(count == 1, "each small SDU should produce 1 PDU");

        uint32_t sn = (uint32_t)(((packet_data(pdus[0])[0] & 0x0F) << 8)
                                  | packet_data(pdus[0])[1]);
        CHECK(sn == (uint32_t)i, "SN should equal loop index");

        packet_free(sdu);
        packet_free(pdus[0]);
    }

    CHECK(e.tx_next == 3, "tx_next should be 3 after 3 SDUs");

    rlc_destroy(&e);
    PASS();
    return 1;
}

/* =========================================================
 * TEST 5: ACK processing frees retx buffer
 * Send 3 PDUs, then receive STATUS ACK_SN=3.
 * tx_next_ack should advance to 3.
 * ========================================================= */
static int test_tx_acknowledge(void)
{
    TEST("rlc_tx_acknowledge: ACK_SN=3 advances tx_next_ack");

    RLCEntity e;
    rlc_init(&e, 1500, 12);

    /* Send 3 SDUs */
    for (int i = 0; i < 3; i++) {
        Packet* sdu = packet_alloc(DIR_UPLINK, 1);
        uint8_t payload[50];
        memset(payload, 0xCC, 50);
        packet_set_payload(sdu, payload, 50);
        Packet* pdus[4];
        int count = rlc_tx_process(&e, sdu, pdus, 4);
        packet_free(sdu);
        for (int j = 0; j < count; j++) packet_free(pdus[j]);
    }

    CHECK(e.tx_next_ack == 0, "tx_next_ack should still be 0 before ACK");

    /* Build a fake STATUS PDU: ACK_SN=3, no NACKs
     * Byte 0: CPT=000 (bits7-5), ACK_SN[11:8]=0 (bits3-0) → 0x00
     * Byte 1: ACK_SN[7:0] = 3 → 0x03                              */
    Packet* status = packet_alloc(DIR_DOWNLINK, 1);
    uint8_t status_buf[2] = { 0x00, 0x03 };
    packet_set_payload(status, status_buf, 2);

    int ret = rlc_tx_acknowledge(&e, status);
    CHECK(ret == 0, "rlc_tx_acknowledge should return 0");
    CHECK(e.tx_next_ack == 3, "tx_next_ack should advance to 3");

    packet_free(status);
    rlc_destroy(&e);
    PASS();
    return 1;
}

/* =========================================================
 * TEST 6: Segment Offset (SO) correctness
 * For a 3-segment SDU with PDU size 1000:
 *   segment 0: SO = 0
 *   segment 1: SO = 1000
 *   segment 2: SO = 2000
 * ========================================================= */
static int test_tx_segment_offsets(void)
{
    TEST("rlc_tx_process: segment offsets (SO) are correct");

    RLCEntity e;
    rlc_init(&e, 1000, 12);

    Packet* sdu = packet_alloc(DIR_UPLINK, 1);
    uint8_t payload[2500];
    memset(payload, 0x55, sizeof(payload));
    packet_set_payload(sdu, payload, 2500);

    Packet* pdus[16];
    int count = rlc_tx_process(&e, sdu, pdus, 16);
    CHECK(count == 3, "expect 3 segments");

    /* For segmented PDUs (SI != 00), SO is at bytes [2] and [3]
     * of the header (12-bit SN case) */
    for (int i = 0; i < count; i++) {
        uint8_t* hdr = packet_data(pdus[i]);
        uint8_t  si  = (hdr[0] >> 4) & 0x03;
        if (si != 0x00) {
            uint16_t so = (uint16_t)((hdr[2] << 8) | hdr[3]);
            uint16_t expected_so = (uint16_t)(i * 1000);
            if (so != expected_so) {
                char msg[64];
                snprintf(msg, sizeof(msg),
                         "segment %d SO=%u expected %u", i, so, expected_so);
                FAIL(msg);
                return 0;
            }
        }
    }

    packet_free(sdu);
    for (int i = 0; i < count; i++) packet_free(pdus[i]);
    rlc_destroy(&e);
    PASS();
    return 1;
}

/* =========================================================
 * MAIN
 * ========================================================= */
int main(void)
{
    printf("========================================\n");
    printf("  RLC TX Unit Tests  (P1)\n");
    printf("========================================\n");

    RUN_TEST(test_init_valid);
    RUN_TEST(test_init_bad_sn);
    RUN_TEST(test_init_bad_pdu_size);
    RUN_TEST(test_tx_no_segmentation);
    RUN_TEST(test_tx_segmentation);
    RUN_TEST(test_tx_sn_increments);
    RUN_TEST(test_tx_acknowledge);
    RUN_TEST(test_tx_segment_offsets);

    printf("\n========================================\n");
    printf("  Results: %d / %d passed\n", tests_passed, tests_run);
    printf("========================================\n");

    return (tests_passed == tests_run) ? 0 : 1;
}

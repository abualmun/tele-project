/*
 * rlc.c  —  RLC Acknowledged Mode (AM) Full Implementation
 * ==========================================================
 * P1 owns: rlc_init, rlc_destroy, rlc_tx_process, rlc_tx_acknowledge
 * P2 owns: rlc_rx_process, rlc_rx_build_status
 * Spec ref: 3GPP TS 38.322
 */

#include "rlc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RETX_BUFFER_SIZE    RLC_WINDOW_SIZE
#define REASM_BUFFER_SIZE   256

/* ---- Retransmission buffer entry (TX, P1) --------------- */
typedef struct {
    Packet*  pkt;
    uint32_t sn;
    uint8_t  retx_count;
    uint8_t  nackd;
} RetxEntry;

/* ---- Reassembly buffer entry (RX, P2) ------------------- */
typedef struct {
    uint8_t  in_use;
    uint32_t sn;
    uint8_t  data[RLC_MAX_SDU_SIZE];
    uint16_t total_len;
    uint16_t expected_len;
    uint8_t  last_seg_arrived;
} ReasmEntry;

static RetxEntry  g_retx_buf[RETX_BUFFER_SIZE];
static ReasmEntry g_reasm_buf[REASM_BUFFER_SIZE];
static int        g_init = 0;

static void storage_init(void)
{
    memset(g_retx_buf,  0, sizeof(g_retx_buf));
    memset(g_reasm_buf, 0, sizeof(g_reasm_buf));
    g_init = 1;
}

/* =========================================================
 * INTERNAL HELPERS
 * ========================================================= */

static uint32_t rlc_mod(const RLCEntity* e)
{
    return (uint32_t)(1 << e->sn_field_length);
}

static int rlc_in_window(uint32_t sn, uint32_t start,
                          uint32_t size, uint32_t mod)
{
    return ((sn - start + mod) % mod) < size;
}

/*
 * rlc_write_am_header()
 *
 * RLC AM PDU header format (12-bit SN):
 *
 *  +-7-+-6-+-5-+-4-+-3-+-2-+-1-+-0-+
 *  |D/C| P |  SI   |   SN[11:8]   |  byte 0
 *  +---+---+---+---+---+---+---+---+
 *  |           SN[7:0]             |  byte 1
 *  +---+---+---+---+---+---+---+---+
 *  |          SO[15:8]             |  byte 2 (only if SI != 00)
 *  +---+---+---+---+---+---+---+---+
 *  |          SO[7:0]              |  byte 3 (only if SI != 00)
 *  +---+---+---+---+---+---+---+---+
 *
 *  D/C = 1 (data PDU)
 *  P   = poll bit
 *  SI  = segmentation info: 00=full, 01=first, 10=last, 11=middle
 *  SN  = sequence number
 *  SO  = segment offset (byte position in original SDU)
 */
static int rlc_write_am_header(Packet* pkt, const RLCSegmentInfo* seg,
                                uint16_t sn_bits)
{
    int hdr = (sn_bits == 12) ? 2 : 3;
    if (seg->si != 0x00) hdr += 2;

    uint8_t* h = packet_push_header(pkt, (uint16_t)hdr);

    if (sn_bits == 12) {
        h[0] = (uint8_t)(0x80 | (seg->poll << 6) | (seg->si << 4)
                               | ((seg->sn >> 8) & 0x0F));
        h[1] = (uint8_t)(seg->sn & 0xFF);
    } else {
        h[0] = (uint8_t)(0x80 | (seg->poll << 6) | (seg->si << 4)
                               | ((seg->sn >> 14) & 0x0F));
        h[1] = (uint8_t)((seg->sn >> 6) & 0xFF);
        h[2] = (uint8_t)((seg->sn & 0x3F) << 2);
    }

    if (seg->si != 0x00) {
        int o = (sn_bits == 12) ? 2 : 3;
        h[o]   = (uint8_t)((seg->so >> 8) & 0xFF);
        h[o+1] = (uint8_t)( seg->so       & 0xFF);
    }
    return hdr;
}

/*
 * rlc_parse_am_header()
 * Reads and strips the RLC AM header from a received PDU.
 */
static int rlc_parse_am_header(Packet* pkt, RLCSegmentInfo* seg,
                                uint16_t sn_bits)
{
    uint8_t* h = packet_data(pkt);
    int hdr;

    if ((h[0] & 0x80) == 0) {
        fprintf(stderr, "[RLC RX] D/C=0, control PDU\n");
        return -1;
    }

    seg->poll = (h[0] >> 6) & 0x01;
    seg->si   = (h[0] >> 4) & 0x03;
    seg->so   = 0;

    if (sn_bits == 12) {
        seg->sn = (uint32_t)(((h[0] & 0x0F) << 8) | h[1]);
        hdr = 2;
    } else {
        seg->sn = (uint32_t)(((h[0] & 0x0F) << 14) | (h[1] << 6)
                            | ((h[2] >> 2) & 0x3F));
        hdr = 3;
    }

    if (seg->si != 0x00) {
        seg->so = (uint16_t)((h[hdr] << 8) | h[hdr+1]);
        hdr += 2;
    }

    packet_pop_header(pkt, (uint16_t)hdr);
    return hdr;
}

/* ---- Retransmission buffer (P1) ------------------------- */

static int retx_store(uint32_t sn, Packet* pkt)
{
    for (int i = 0; i < RETX_BUFFER_SIZE; i++) {
        if (!g_retx_buf[i].pkt) {
            g_retx_buf[i].pkt        = packet_alloc(pkt->direction, pkt->bearer_id);
            g_retx_buf[i].sn         = sn;
            g_retx_buf[i].retx_count = 0;
            g_retx_buf[i].nackd      = 0;
            memcpy(g_retx_buf[i].pkt, pkt, sizeof(Packet));
            return 0;
        }
    }
    fprintf(stderr, "[RLC TX] retx buffer full\n");
    return -1;
}

static void retx_free(uint32_t sn)
{
    uint32_t s = sn % RETX_BUFFER_SIZE;
    if (g_retx_buf[s].pkt) {
        packet_free(g_retx_buf[s].pkt);
        g_retx_buf[s].pkt = NULL;
    }
}

/* ---- Reassembly buffer (P2) ----------------------------- */

static ReasmEntry* reasm_get(uint32_t sn)
{
    for (int i = 0; i < REASM_BUFFER_SIZE; i++)
        if (g_reasm_buf[i].in_use && g_reasm_buf[i].sn == sn)
            return &g_reasm_buf[i];
    for (int i = 0; i < REASM_BUFFER_SIZE; i++) {
        if (!g_reasm_buf[i].in_use) {
            memset(&g_reasm_buf[i], 0, sizeof(ReasmEntry));
            g_reasm_buf[i].in_use = 1;
            g_reasm_buf[i].sn     = sn;
            return &g_reasm_buf[i];
        }
    }
    fprintf(stderr, "[RLC RX] Reassembly buffer full\n");
    return NULL;
}

static void reasm_free(uint32_t sn)
{
    for (int i = 0; i < REASM_BUFFER_SIZE; i++)
        if (g_reasm_buf[i].in_use && g_reasm_buf[i].sn == sn) {
            g_reasm_buf[i].in_use = 0;
            return;
        }
}

/* =========================================================
 * PUBLIC: LIFECYCLE
 * ========================================================= */

int rlc_init(RLCEntity* entity, uint16_t max_pdu_size, uint16_t sn_bits)
{
    if (!entity) return -1;
    if (sn_bits != 12 && sn_bits != 18) {
        fprintf(stderr, "[RLC] Bad SN bits: %u\n", sn_bits); return -1;
    }
    if (!max_pdu_size || max_pdu_size > RLC_MAX_PDU_SIZE) {
        fprintf(stderr, "[RLC] Bad PDU size: %u\n", max_pdu_size); return -1;
    }

    memset(entity, 0, sizeof(RLCEntity));
    entity->max_pdu_size    = max_pdu_size;
    entity->sn_field_length = sn_bits;

    if (!g_init) storage_init();

    printf("[RLC] Init: SN=%u-bit  maxPDU=%u  window=%u\n",
           sn_bits, max_pdu_size, RLC_WINDOW_SIZE);
    return 0;
}

void rlc_destroy(RLCEntity* entity)
{
    if (!entity) return;
    for (int i = 0; i < RETX_BUFFER_SIZE; i++)
        if (g_retx_buf[i].pkt) {
            packet_free(g_retx_buf[i].pkt);
            g_retx_buf[i].pkt = NULL;
        }
    printf("[RLC] Destroyed.\n");
}

/* =========================================================
 * PUBLIC: TX SIDE  (THIS IS P1 — YOUR CODE)
 * ========================================================= */

/*
 * rlc_tx_process()
 *
 * Segments the SDU and produces RLC PDUs ready for MAC.
 *
 * Why we segment:
 *   MAC grants a fixed transport block size each TTI (1ms).
 *   If the PDCP PDU is 5000 bytes but the grant is 1500 bytes,
 *   we must split it. The receiver reassembles using SN + SO.
 *
 * Why we store in retx buffer:
 *   If the receiver NACKs a PDU (reports it missing),
 *   we need to send it again. We keep the copy until ACK'd.
 */
int rlc_tx_process(RLCEntity* entity, Packet* sdu,
                   Packet** out_pdus, int max_pdus)
{
    if (!entity || !sdu || !out_pdus || max_pdus <= 0) return -1;

    uint32_t mod      = rlc_mod(entity);
    uint16_t sdu_len  = sdu->length;
    uint8_t* sdu_data = packet_data(sdu);
    int      num_segs = (sdu_len + entity->max_pdu_size - 1)
                        / entity->max_pdu_size;

    if (num_segs > max_pdus) {
        fprintf(stderr, "[RLC TX] Need %d PDUs, only %d slots\n",
                num_segs, max_pdus);
        return -1;
    }

    /* Window check: stall if TX window is full */
    if (!rlc_in_window(entity->tx_next, entity->tx_next_ack,
                       RLC_WINDOW_SIZE, mod)) {
        fprintf(stderr, "[RLC TX] Window full, stalling\n");
        return 0;
    }

    uint16_t remaining = sdu_len;
    uint16_t offset    = 0;
    int      produced  = 0;

    for (int i = 0; i < num_segs; i++) {
        uint16_t seg_len = (remaining > entity->max_pdu_size)
                         ? entity->max_pdu_size : remaining;

        /* SI field tells the receiver where this chunk fits */
        uint8_t si = (num_segs == 1)          ? 0x00  /* complete    */
                   : (i == 0)                 ? 0x01  /* first       */
                   : (i == num_segs - 1)      ? 0x02  /* last        */
                   :                            0x03; /* middle      */

        /* Request STATUS PDU (ACK) on last segment */
        uint8_t poll = (i == num_segs - 1) ? 1 : 0;

        RLCSegmentInfo seg = { entity->tx_next, offset, si, poll };

        Packet* pdu = packet_alloc(sdu->direction, sdu->bearer_id);
        packet_set_payload(pdu, sdu_data + offset, seg_len);
        rlc_write_am_header(pdu, &seg, entity->sn_field_length);
        retx_store(entity->tx_next, pdu);

        out_pdus[produced++] = pdu;

        printf("[RLC TX] sn=%-4u si=%u so=%-5u len=%u\n",
               seg.sn, si, offset, seg_len);

        offset    += seg_len;
        remaining -= seg_len;
    }

    entity->tx_next = (entity->tx_next + 1) % mod;
    return produced;
}

/*
 * rlc_tx_acknowledge()
 *
 * Processes a STATUS PDU from the receiver.
 *   ACK_SN → free all retx entries below this SN
 *   NACK list → mark those SNs for retransmission
 */
int rlc_tx_acknowledge(RLCEntity* entity, Packet* status_pdu)
{
    if (!entity || !status_pdu) return -1;

    uint8_t* buf = packet_data(status_pdu);
    uint16_t len = status_pdu->length;
    if (len < 2) return -1;
    if (((buf[0] >> 5) & 0x07) != 0) return -1; /* not STATUS PDU */

    uint32_t mod    = rlc_mod(entity);
    uint32_t ack_sn = (uint32_t)(((buf[0] & 0x0F) << 8) | buf[1]);

    printf("[RLC TX] STATUS: ACK_SN=%u\n", ack_sn);

    /* Free all ACK'd PDUs */
    uint32_t sn = entity->tx_next_ack;
    while (sn != ack_sn) {
        retx_free(sn);
        printf("[RLC TX] ACK'd sn=%u\n", sn);
        sn = (sn + 1) % mod;
    }
    entity->tx_next_ack = ack_sn;

    /* Mark NACKs for retransmission */
    for (uint16_t off = 2; off + 1 < len; off += 2) {
        uint32_t nack = (uint32_t)(((buf[off] & 0x0F) << 8) | buf[off+1]);
        uint32_t slot = nack % RETX_BUFFER_SIZE;
        if (g_retx_buf[slot].pkt && g_retx_buf[slot].sn == nack) {
            g_retx_buf[slot].nackd = 1;
            g_retx_buf[slot].retx_count++;
            if (g_retx_buf[slot].retx_count >= RLC_MAX_RETX)
                fprintf(stderr, "[RLC TX] sn=%u: max retx exceeded!\n", nack);
            else
                printf("[RLC TX] NACK sn=%u retx=%u\n", nack,
                       g_retx_buf[slot].retx_count);
        }
    }
    return 0;
}

/* =========================================================
 * PUBLIC: RX SIDE  (P2 — YOUR PARTNER'S CODE)
 * ========================================================= */

/*
 * rlc_rx_process()
 *
 * Receives one PDU from MAC, stores its payload in the
 * reassembly buffer at the correct byte offset (seg.so).
 * When the last segment arrives and all bytes are present,
 * copies the complete SDU into out_sdu and returns 1.
 */
int rlc_rx_process(RLCEntity* entity, Packet* pdu, Packet* out_sdu)
{
    if (!entity || !pdu || !out_sdu) return -1;

    uint32_t mod = rlc_mod(entity);

    RLCSegmentInfo seg;
    if (rlc_parse_am_header(pdu, &seg, entity->sn_field_length) < 0)
        return -1;

    printf("[RLC RX] sn=%-4u si=%u so=%-5u len=%u\n",
           seg.sn, seg.si, seg.so, pdu->length);

    /* Drop if outside RX window */
    if (!rlc_in_window(seg.sn, entity->rx_next,
                       RLC_WINDOW_SIZE, mod)) {
        fprintf(stderr, "[RLC RX] sn=%u out of window\n", seg.sn);
        return -2;
    }

    /* Track highest SN seen */
    if (((seg.sn - entity->rx_next + mod) % mod) >
        ((entity->rx_highest_rcvd - entity->rx_next + mod) % mod))
        entity->rx_highest_rcvd = seg.sn;

    ReasmEntry* slot = reasm_get(seg.sn);
    if (!slot) return -1;

    /* Copy segment bytes into reassembly buffer at the right offset */
    uint16_t seg_len = pdu->length;
    uint8_t* seg_data = packet_data(pdu);

    if ((uint32_t)seg.so + seg_len > RLC_MAX_SDU_SIZE) return -1;

    memcpy(slot->data + seg.so, seg_data, seg_len);

    /* Track total bytes and whether the last segment arrived */
    if (seg.so + seg_len > slot->total_len)
        slot->total_len = (uint16_t)(seg.so + seg_len);

    if (seg.si == 0x00 || seg.si == 0x02) {
        /* SI=00 (complete SDU) or SI=10 (last segment) */
        slot->last_seg_arrived = 1;
        slot->expected_len     = (uint16_t)(seg.so + seg_len);
    }

    /* SDU is complete when: last segment arrived AND all bytes present */
    if (slot->last_seg_arrived && slot->total_len == slot->expected_len) {
        printf("[RLC RX] SDU sn=%u complete (%u bytes)\n",
               seg.sn, slot->total_len);
        packet_set_payload(out_sdu, slot->data, slot->total_len);
        out_sdu->direction = DIR_DOWNLINK;
        out_sdu->bearer_id = pdu->bearer_id;
        entity->rx_next    = (seg.sn + 1) % mod;
        reasm_free(seg.sn);
        return 1;
    }

    return 0;
}

/*
 * rlc_rx_build_status()
 *
 * Builds a STATUS PDU:
 *   ACK_SN = rx_next (contiguous boundary)
 *   NACKs  = gaps in reassembly buffer
 *
 * FORMAT:
 *   [CPT=000 | ACK_SN high] [ACK_SN low]
 *   [NACK_SN high] [NACK_SN low]  (repeated per missing SN)
 */
int rlc_rx_build_status(RLCEntity* entity, Packet* out_status)
{
    if (!entity || !out_status) return -1;

    uint8_t  buf[256];
    uint16_t off    = 0;
    uint32_t mod    = rlc_mod(entity);
    uint32_t ack_sn = entity->rx_next;

    /* Write ACK_SN into first 2 bytes (CPT=000 implicit in bits 7-5 = 0) */
    buf[off++] = (uint8_t)((ack_sn >> 8) & 0x0F);
    buf[off++] = (uint8_t)( ack_sn       & 0xFF);

    /* Scan for NACKs: SNs between rx_next_status and rx_next
     * that are NOT in the reassembly buffer                   */
    uint32_t sn = entity->rx_next_status;
    while (sn != ack_sn && off + 2 <= sizeof(buf)) {
        int found = 0;
        for (int i = 0; i < REASM_BUFFER_SIZE; i++)
            if (g_reasm_buf[i].in_use && g_reasm_buf[i].sn == sn) {
                found = 1; break;
            }
        if (!found) {
            buf[off++] = (uint8_t)((sn >> 8) & 0x0F);
            buf[off++] = (uint8_t)( sn       & 0xFF);
            printf("[RLC RX] NACK sn=%u\n", sn);
        }
        sn = (sn + 1) % mod;
    }

    entity->rx_next_status = ack_sn;
    packet_set_payload(out_status, buf, off);
    printf("[RLC RX] STATUS built: ACK_SN=%u  NACKs=%u\n",
           ack_sn, (off - 2) / 2);
    return 0;
}

/* =========================================================
 * UTILITY
 * ========================================================= */

void rlc_print_stats(const RLCEntity* entity)
{
    if (!entity) return;
    uint32_t mod  = rlc_mod(entity);
    uint32_t used = (entity->tx_next - entity->tx_next_ack + mod) % mod;

    printf("\n[RLC] ===== Stats =====\n");
    printf("  TX next=%-5u  ack=%-5u  win=%u/%u\n",
           entity->tx_next, entity->tx_next_ack, used, RLC_WINDOW_SIZE);
    printf("  RX next=%-5u  high=%-5u\n",
           entity->rx_next, entity->rx_highest_rcvd);
    printf("[RLC] ==================\n\n");
}

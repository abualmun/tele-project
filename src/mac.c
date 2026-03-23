/*
 * mac.c  —  MAC Protocol Implementation
 * =======================================
 * OWNER: P4
 *
 * Handles: logical channel prioritisation, multiplexing,
 * transport block assembly, BSR, demultiplexing on RX.
 *
 * Spec ref: 3GPP TS 38.321
 *
 * ---- MAC PDU structure (one transport block) ----
 *
 * A MAC PDU is a sequence of:
 *   [Subheader 1][Subheader 2]...[Subheader N]
 *   [Payload 1]  [Payload 2] ...[Payload N]
 *   [Padding]
 *
 * Each subheader identifies the LCID and length of its payload.
 *
 * MAC Subheader format (fixed-size SDU, 2-byte length):
 *
 *  +-R-+-F-+---LCID---+
 *  | 0 | 1 |  lcid    |   byte 0  (F=1 means 2-byte length field)
 *  +---+---+----------+
 *  |      L[15:8]     |   byte 1  (MSB of length)
 *  +------------------+
 *  |      L[7:0]      |   byte 2  (LSB of length)
 *  +------------------+
 */

#include "mac.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define MAC_SUBHDR_SMALL  2    /* 1-byte length field (L < 128)    */
#define MAC_SUBHDR_LARGE  3    /* 2-byte length field (L >= 128)   */

/* =========================================================
 * INTERNAL HELPERS
 * ========================================================= */

/*
 * mac_write_subheader()
 *
 * Writes one MAC subheader into `buf`.
 * Returns number of bytes written.
 *
 * For SDUs shorter than 128 bytes: F=0, 2-byte subheader
 * For SDUs 128 bytes or longer:    F=1, 3-byte subheader
 */
static int mac_write_subheader(uint8_t* buf, uint8_t lcid, uint16_t length)
{
    if (length < 128) {
        buf[0] = lcid & 0x3F;          /* R=0, F=0, LCID             */
        buf[1] = (uint8_t)(length);    /* L (1 byte)                 */
        return 2;
    } else {
        buf[0] = (uint8_t)(0x40 | (lcid & 0x3F)); /* R=0, F=1, LCID */
        buf[1] = (uint8_t)((length >> 8) & 0xFF); /* L[15:8]        */
        buf[2] = (uint8_t)( length       & 0xFF); /* L[7:0]         */
        return 3;
    }
}

/*
 * mac_read_subheader()
 *
 * Parses one MAC subheader from `buf`.
 * Fills lcid and length.
 * Returns number of header bytes consumed.
 */
static int mac_read_subheader(const uint8_t* buf, uint8_t* lcid,
                               uint16_t* length)
{
    *lcid = buf[0] & 0x3F;
    uint8_t f = (buf[0] >> 6) & 0x01;

    if (f == 0) {
        *length = buf[1];
        return 2;
    } else {
        *length = (uint16_t)((buf[1] << 8) | buf[2]);
        return 3;
    }
}

/* =========================================================
 * PUBLIC API: LIFECYCLE (P4)
 * ========================================================= */

int mac_init(MACEntity* entity,
             const MACLogicalChannelConfig* lc_configs,
             uint8_t num_channels)
{
    if (!entity || !lc_configs || num_channels == 0 ||
        num_channels > MAC_MAX_LOGICAL_CHANNELS)
        return -1;

    memset(entity, 0, sizeof(MACEntity));
    memcpy(entity->lc_config, lc_configs,
           num_channels * sizeof(MACLogicalChannelConfig));
    entity->num_channels = num_channels;

    printf("[MAC] Init: %u logical channels\n", num_channels);
    return 0;
}

void mac_destroy(MACEntity* entity)
{
    if (!entity) return;
    printf("[MAC] Destroyed. TX=%llu RX=%llu bytes\n",
           (unsigned long long)entity->tx_bytes,
           (unsigned long long)entity->rx_bytes);
}

/* =========================================================
 * PUBLIC API: TX (P4)
 * ========================================================= */

/*
 * mac_tx_build_transport_block()
 *
 * Multiplexes RLC PDUs into one transport block.
 *
 * Algorithm (simplified Logical Channel Prioritisation):
 *   1. Sort PDUs by logical channel priority (already done by RLC).
 *   2. For each PDU:
 *      a. Check if it fits in remaining TB space.
 *      b. Write its subheader into the subheader region.
 *      c. Copy its payload into the payload region.
 *   3. Fill any remaining space with a padding subheader.
 *
 * TB layout after assembly:
 *   [subhdr1][subhdr2]...[pad subhdr][payload1][payload2]...[padding]
 */
int mac_tx_build_transport_block(MACEntity*     entity,
                                 Packet**       in_pdus,
                                 int            num_pdus,
                                 uint32_t       tb_size,
                                 TransportBlock* out_tb)
{
    if (!entity || !in_pdus || !out_tb || tb_size == 0) return -1;
    if (tb_size > MAC_MAX_TB_SIZE) tb_size = MAC_MAX_TB_SIZE;

    memset(out_tb, 0, sizeof(TransportBlock));

    /* We build subheaders and payloads into separate regions,
     * then concatenate them. This avoids needing two passes. */
    uint8_t  subhdr_buf[MAC_MAX_SUBHEADERS * 3];  /* max 3 bytes each */
    uint8_t  payload_buf[MAC_MAX_TB_SIZE];
    uint16_t subhdr_off  = 0;
    uint32_t payload_off = 0;
    int      num_shdr    = 0;

    for (int i = 0; i < num_pdus && num_shdr < MAC_MAX_SUBHEADERS; i++) {
        Packet*  pdu     = in_pdus[i];
        uint8_t* pdu_data = packet_data(pdu);
        uint16_t pdu_len  = pdu->length;
        uint8_t  lcid     = MAC_LCID_DTCH;   /* user data LCID */

        /* Space check: subheader (up to 3 bytes) + payload must fit */
        uint16_t shdr_size = (pdu_len < 128) ? 2 : 3;
        if (subhdr_off + shdr_size + payload_off + pdu_len > tb_size) {
            printf("[MAC TX] PDU %d does not fit in TB, stopping\n", i);
            break;
        }

        /* Write subheader */
        subhdr_off += (uint16_t)mac_write_subheader(
            subhdr_buf + subhdr_off, lcid, pdu_len);

        /* Copy payload */
        memcpy(payload_buf + payload_off, pdu_data, pdu_len);
        payload_off += pdu_len;

        /* Record subheader metadata */
        out_tb->subheaders[num_shdr].lcid   = lcid;
        out_tb->subheaders[num_shdr].length = pdu_len;
        out_tb->subheaders[num_shdr].f_bit  = (pdu_len >= 128) ? 1 : 0;
        num_shdr++;

        printf("[MAC TX] Added PDU: lcid=%u len=%u\n", lcid, pdu_len);
    }

    /* Padding: fill remaining TB space */
    uint32_t used    = subhdr_off + payload_off;
    uint32_t padding = (tb_size > used) ? (tb_size - used - 1) : 0;
    /* Padding subheader: LCID=63, no length field */
    if (padding > 0 && num_shdr < MAC_MAX_SUBHEADERS) {
        subhdr_buf[subhdr_off++] = MAC_LCID_PADDING & 0x3F;
    }

    /* Assemble final TB: [subheaders][payloads][padding] */
    uint32_t total = subhdr_off + payload_off + padding;
    if (total > MAC_MAX_TB_SIZE) total = MAC_MAX_TB_SIZE;

    memcpy(out_tb->data,                subhdr_buf,  subhdr_off);
    memcpy(out_tb->data + subhdr_off,   payload_buf, payload_off);
    if (padding > 0)
        memset(out_tb->data + subhdr_off + payload_off, 0x00, padding);

    out_tb->size            = total;
    out_tb->num_subheaders  = (uint8_t)num_shdr;

    entity->tx_bytes += total;

    printf("[MAC TX] TB built: %u bytes (%u PDUs + %u pad)\n",
           total, num_shdr, (unsigned)padding);
    return (int)total;
}

int mac_tx_build_bsr(MACEntity* entity, Packet* out_pkt)
{
    /* Simplified BSR — reports a fixed pending buffer size.
     * A full implementation would sum bytes across all LCGs. */
    uint8_t bsr[2] = { 0x3E, 0x00 }; /* Short BSR, LCG=0, index=62 */
    packet_set_payload(out_pkt, bsr, sizeof(bsr));
    entity->bsr = 0;
    return 0;
}

/* =========================================================
 * PUBLIC API: RX (P4)
 * ========================================================= */

/*
 * mac_rx_parse_transport_block()
 *
 * Parses an incoming TB, extracts each PDU according to
 * its subheader (LCID + length), returns array of Packets.
 */
int mac_rx_parse_transport_block(MACEntity*      entity,
                                 TransportBlock* tb,
                                 Packet**        out_pdus,
                                 int             max_pdus,
                                 int*            out_count)
{
    if (!entity || !tb || !out_pdus || !out_count || max_pdus <= 0) return -1;

    *out_count = 0;
    const uint8_t* buf = tb->data;
    uint32_t       off = 0;

    /* First pass: read all subheaders to know where payloads start */
    typedef struct { uint8_t lcid; uint16_t len; } ShdrInfo;
    ShdrInfo shdrs[MAC_MAX_SUBHEADERS];
    int      num_sh = 0;

    /* Parse subheader region until we hit a DTCH or padding LCID */
    while (off < tb->size && num_sh < MAC_MAX_SUBHEADERS) {
        uint8_t  lcid;
        uint16_t length;
        int sh_len = mac_read_subheader(buf + off, &lcid, &length);

        if (lcid == MAC_LCID_PADDING) { off++; break; }

        shdrs[num_sh].lcid = lcid;
        shdrs[num_sh].len  = length;
        num_sh++;
        off += (uint16_t)sh_len;
    }

    /* Second pass: extract payloads */
    for (int i = 0; i < num_sh && *out_count < max_pdus; i++) {
        if (off + shdrs[i].len > tb->size) {
            fprintf(stderr, "[MAC RX] Payload overrun\n");
            break;
        }

        Packet* pdu = packet_alloc(DIR_DOWNLINK, 1);
        packet_set_payload(pdu, buf + off, shdrs[i].len);
        out_pdus[(*out_count)++] = pdu;

        printf("[MAC RX] Extracted: lcid=%u len=%u\n",
               shdrs[i].lcid, shdrs[i].len);

        off += shdrs[i].len;
    }

    entity->rx_bytes += tb->size;
    return *out_count;
}

void mac_print_stats(const MACEntity* entity)
{
    if (!entity) return;
    printf("\n[MAC] ===== Stats =====\n");
    printf("  TX bytes: %llu\n", (unsigned long long)entity->tx_bytes);
    printf("  RX bytes: %llu\n", (unsigned long long)entity->rx_bytes);
    printf("[MAC] ==================\n\n");
}

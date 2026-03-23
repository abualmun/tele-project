/*
 * ip_generator.c  —  IP Dummy Packet Generator
 * =============================================
 * OWNER: P5
 *
 * Generates synthetic IPv4/UDP packets to feed the uplink stack.
 * This simulates an application sending data over the 5G UE.
 *
 * IPv4 header structure (20 bytes, no options):
 *
 *  0                   1                   2                   3
 *  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |Version|  IHL  |    DSCP   |ECN|          Total Length         |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |         Identification        |Flags|      Fragment Offset    |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |  Time to Live |    Protocol   |         Header Checksum       |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                       Source Address                          |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                    Destination Address                        |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 *
 * UDP header (8 bytes) follows immediately after IP header.
 */

#include "ip_generator.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>

/* =========================================================
 * INTERNAL HELPERS
 * ========================================================= */

#define IPV4_HDR_LEN   20    /* bytes, no IP options used         */
#define UDP_HDR_LEN     8    /* bytes                             */
#define IP_PROTO_UDP   17    /* protocol number for UDP           */
#define IPV4_VERSION    4
#define IPV4_IHL        5    /* header length in 32-bit words     */
#define DEFAULT_TTL   64

/*
 * ip_checksum()
 *
 * Computes the standard Internet checksum (RFC 1071).
 * Used for the IPv4 header checksum field.
 *
 * Algorithm:
 *   1. Sum all 16-bit words of the header.
 *   2. Add any carry bits back into the low 16 bits.
 *   3. Take the one's complement (bitwise NOT).
 *
 * A correct header will produce checksum 0x0000 when you
 * re-run this over the header INCLUDING the checksum field.
 */
static uint16_t ip_checksum(const uint8_t* data, uint16_t len)
{
    uint32_t sum = 0;
    const uint16_t* ptr = (const uint16_t*)data;

    /* Sum 16-bit words */
    while (len > 1) {
        sum += *ptr++;
        len -= 2;
    }

    /* Handle odd byte at the end */
    if (len == 1) {
        sum += *(const uint8_t*)ptr;
    }

    /* Fold 32-bit sum to 16 bits: add carry */
    while (sum >> 16) {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }

    return (uint16_t)(~sum);
}

/*
 * write_uint16_be() / write_uint32_be()
 *
 * Write multi-byte integers in network byte order (big-endian).
 * Network protocols always use big-endian — x86 CPUs are little-endian,
 * so we must swap bytes manually.
 */
static void write_uint16_be(uint8_t* buf, uint16_t val)
{
    buf[0] = (uint8_t)(val >> 8);
    buf[1] = (uint8_t)(val & 0xFF);
}

static void write_uint32_be(uint8_t* buf, uint32_t val)
{
    buf[0] = (uint8_t)((val >> 24) & 0xFF);
    buf[1] = (uint8_t)((val >> 16) & 0xFF);
    buf[2] = (uint8_t)((val >>  8) & 0xFF);
    buf[3] = (uint8_t)( val        & 0xFF);
}

/* =========================================================
 * PUBLIC API
 * ========================================================= */

/*
 * ip_generate_packet()
 *
 * Builds a complete IPv4/UDP packet into pkt->data.
 *
 * Layout in memory after this call:
 *   [20 bytes IPv4 header][8 bytes UDP header][payload_size bytes dummy data]
 *
 * The dummy payload is filled with a repeating byte pattern (0xAB)
 * so it is easy to visually spot in a hex dump.
 */
int ip_generate_packet(Packet* pkt, const IPGenConfig* config)
{
    if (!pkt || !config) return -1;

    uint16_t total_len = IPV4_HDR_LEN + UDP_HDR_LEN + config->payload_size;

    /* Safety check: does it fit in our buffer? */
    if (total_len > MAX_PACKET_SIZE - HEADER_ROOM) {
        fprintf(stderr, "[IP] Payload too large: %u bytes "
                        "(max %u)\n",
                config->payload_size,
                (uint16_t)(MAX_PACKET_SIZE - HEADER_ROOM
                           - IPV4_HDR_LEN - UDP_HDR_LEN));
        return -1;
    }

    /* Point to where our packet data starts */
    uint8_t* buf = pkt->data + pkt->head_offset;

    /* ---- IPv4 Header (20 bytes) ------------------------- */
    buf[0]  = (uint8_t)((IPV4_VERSION << 4) | IPV4_IHL); /* Ver + IHL   */
    buf[1]  = 0x00;                                        /* DSCP + ECN  */
    write_uint16_be(buf + 2,  total_len);                  /* Total length*/
    write_uint16_be(buf + 4,  0x0001);                     /* Ident       */
    write_uint16_be(buf + 6,  0x4000);                     /* Flags=DF    */
    buf[8]  = DEFAULT_TTL;                                 /* TTL         */
    buf[9]  = IP_PROTO_UDP;                                /* Protocol    */
    write_uint16_be(buf + 10, 0x0000);                     /* Checksum=0 first */
    write_uint32_be(buf + 12, config->src_ip);             /* Source IP   */
    write_uint32_be(buf + 16, config->dst_ip);             /* Dest IP     */

    /* Calculate and fill in the checksum (over the 20-byte header) */
    uint16_t csum = ip_checksum(buf, IPV4_HDR_LEN);
    write_uint16_be(buf + 10, csum);

    /* ---- UDP Header (8 bytes) --------------------------- */
    uint8_t* udp = buf + IPV4_HDR_LEN;
    write_uint16_be(udp + 0, config->src_port);            /* Src port    */
    write_uint16_be(udp + 2, config->dst_port);            /* Dst port    */
    write_uint16_be(udp + 4, (uint16_t)(UDP_HDR_LEN
                              + config->payload_size));     /* UDP length  */
    write_uint16_be(udp + 6, 0x0000);                      /* Checksum=0  */

    /* ---- Dummy Payload ---------------------------------- */
    uint8_t* payload = udp + UDP_HDR_LEN;
    /* Fill with repeating 0xAB pattern — easy to recognise in hex dumps */
    memset(payload, 0xAB, config->payload_size);

    /* Update packet length */
    pkt->length     = total_len;
    pkt->bearer_id  = config->bearer_id;
    pkt->direction  = DIR_UPLINK;

    return 0;
}

/*
 * ip_print_header()
 *
 * Parses and pretty-prints the IPv4 and UDP header fields.
 * Useful during debugging to confirm packets are well-formed.
 */
void ip_print_header(const Packet* pkt)
{
    if (!pkt || pkt->length < IPV4_HDR_LEN) {
        printf("[IP] Packet too short to contain IPv4 header\n");
        return;
    }

    const uint8_t* buf = pkt->data + pkt->head_offset;

    uint8_t  version  =  (buf[0] >> 4) & 0x0F;
    uint8_t  ihl      =  (buf[0] & 0x0F) * 4;
    uint16_t total_len = (uint16_t)((buf[2] << 8) | buf[3]);
    uint8_t  protocol =  buf[9];
    uint8_t  ttl      =  buf[8];
    uint32_t src_ip   = ((uint32_t)buf[12] << 24) | ((uint32_t)buf[13] << 16)
                       | ((uint32_t)buf[14] << 8)  |  (uint32_t)buf[15];
    uint32_t dst_ip   = ((uint32_t)buf[16] << 24) | ((uint32_t)buf[17] << 16)
                       | ((uint32_t)buf[18] << 8)  |  (uint32_t)buf[19];

    printf("[IP] Version=%u IHL=%u TTL=%u Proto=%u Total=%u\n",
           version, ihl, ttl, protocol, total_len);
    printf("[IP] Src=%u.%u.%u.%u  Dst=%u.%u.%u.%u\n",
           (src_ip >> 24) & 0xFF, (src_ip >> 16) & 0xFF,
           (src_ip >>  8) & 0xFF,  src_ip        & 0xFF,
           (dst_ip >> 24) & 0xFF, (dst_ip >> 16) & 0xFF,
           (dst_ip >>  8) & 0xFF,  dst_ip        & 0xFF);

    if (protocol == IP_PROTO_UDP && pkt->length >= (uint16_t)(ihl + UDP_HDR_LEN)) {
        const uint8_t* udp = buf + ihl;
        uint16_t sport = (uint16_t)((udp[0] << 8) | udp[1]);
        uint16_t dport = (uint16_t)((udp[2] << 8) | udp[3]);
        uint16_t udplen= (uint16_t)((udp[4] << 8) | udp[5]);
        printf("[IP] UDP  SrcPort=%u  DstPort=%u  UDPLen=%u\n",
               sport, dport, udplen);
    }
}

/*
 * ip_validate_checksum()
 *
 * Recomputes the IPv4 header checksum and compares it against
 * the stored value. A valid header produces checksum 0x0000.
 */
int ip_validate_checksum(const Packet* pkt)
{
    if (!pkt || pkt->length < IPV4_HDR_LEN) return 0;
    const uint8_t* buf = pkt->data + pkt->head_offset;
    uint16_t result = ip_checksum(buf, IPV4_HDR_LEN);
    return (result == 0x0000) ? 1 : 0;
}

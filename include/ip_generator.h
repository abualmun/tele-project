#ifndef IP_GENERATOR_H
#define IP_GENERATOR_H

#include "packet.h"
#include <stdint.h>

/* =========================================================
 * ip_generator.h  —  IP Dummy Packet Generator Interface
 * OWNER: P5
 * Generates fake IPv4 packets to feed the uplink stack.
 * ========================================================= */

/* Configuration for the generator */
typedef struct {
    uint32_t src_ip;          /* source IP in network byte order      */
    uint32_t dst_ip;          /* destination IP in network byte order */
    uint16_t src_port;        /* UDP source port                      */
    uint16_t dst_port;        /* UDP destination port                 */
    uint16_t payload_size;    /* bytes of dummy payload to generate   */
    uint32_t bearer_id;       /* which bearer to tag the packet with  */
} IPGenConfig;

/* Default config — good for quick testing */
#define IP_GEN_DEFAULT_CONFIG { \
    .src_ip       = 0xC0A80101, /* 192.168.1.1  */  \
    .dst_ip       = 0xC0A80102, /* 192.168.1.2  */  \
    .src_port     = 5000,                             \
    .dst_port     = 5001,                             \
    .payload_size = 1024,                             \
    .bearer_id    = 1                                 \
}

/* ----- Functions ---------------------------------------- */

/*
 * ip_generate_packet()
 *
 * Fills `pkt` with a valid IPv4/UDP header + dummy payload.
 * The packet is ready to be passed to pdcp_tx_process().
 *
 * Parameters:
 *   pkt    — pre-allocated Packet (call packet_alloc() first)
 *   config — generator settings
 *
 * Returns:
 *    0 on success
 *   -1 if payload_size exceeds buffer limits
 */
int ip_generate_packet(Packet* pkt, const IPGenConfig* config);

/*
 * ip_print_header()
 *
 * Parses and prints the IPv4 header fields of a packet.
 * Useful for debugging.
 *
 * Parameters:
 *   pkt — packet to inspect
 */
void ip_print_header(const Packet* pkt);

/*
 * ip_validate_checksum()
 *
 * Verifies the IPv4 header checksum.
 *
 * Returns:
 *    1 if checksum is valid
 *    0 if checksum is wrong (packet corrupted)
 */
int ip_validate_checksum(const Packet* pkt);

#endif /* IP_GENERATOR_H */

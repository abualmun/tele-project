#ifndef PDCP_H
#define PDCP_H

#include "packet.h"
#include <stdint.h>

/* =========================================================
 * pdcp.h  —  PDCP Protocol Interface
 * OWNER: P3
 * Handles: header compression, encryption, integrity check.
 * Spec ref: 3GPP TS 38.323
 * ========================================================= */

/* Cipher algorithms supported */
typedef enum {
    PDCP_CIPHER_NULL    = 0,   /* no encryption (testing only) */
    PDCP_CIPHER_AES_128 = 1,   /* AES-128-CTR (recommended)    */
    PDCP_CIPHER_SNOW3G  = 2    /* SNOW 3G (optional)           */
} PDCPCipherAlgo;

/* Integrity algorithms supported */
typedef enum {
    PDCP_INTEG_NULL     = 0,   /* no integrity (testing only)  */
    PDCP_INTEG_AES_128  = 1,   /* AES-128-CMAC (recommended)   */
} PDCPIntegAlgo;

/* Per-bearer PDCP configuration */
typedef struct {
    uint32_t       bearer_id;
    PDCPCipherAlgo cipher_algo;
    PDCPIntegAlgo  integ_algo;
    uint8_t        cipher_key[16];   /* 128-bit key */
    uint8_t        integ_key[16];    /* 128-bit key */
    uint8_t        sn_size;          /* sequence number bits: 12 or 18 */
} PDCPConfig;

/* Internal PDCP entity state (one per bearer) */
typedef struct {
    PDCPConfig config;
    uint32_t   tx_next;   /* next SN to assign on TX     */
    uint32_t   rx_next;   /* next expected SN on RX      */
    uint32_t   rx_deliv;  /* lowest SN not yet delivered */
} PDCPEntity;

/* ----- Lifecycle ---------------------------------------- */

/*
 * pdcp_init()
 * Initialise a PDCP entity for one bearer.
 * Must be called before any TX/RX on this bearer.
 *
 * Returns: 0 on success, -1 on bad config
 */
int pdcp_init(PDCPEntity* entity, const PDCPConfig* config);

/*
 * pdcp_destroy()
 * Free any internal resources held by the entity.
 */
void pdcp_destroy(PDCPEntity* entity);

/* ----- Uplink (TX) -------------------------------------- */

/*
 * pdcp_tx_process()
 *
 * Takes an IP packet from the IP generator.
 * Applies header compression, assigns SN, encrypts,
 * computes integrity MAC, prepends PDCP header.
 * Output packet is ready to pass to rlc_tx_process().
 *
 * Parameters:
 *   entity — the PDCP entity for this bearer
 *   pkt    — packet to process (modified in place)
 *
 * Returns: 0 on success, -1 on error
 */
int pdcp_tx_process(PDCPEntity* entity, Packet* pkt);

/* ----- Downlink (RX) ------------------------------------ */

/*
 * pdcp_rx_process()
 *
 * Takes a packet arriving from RLC (downlink).
 * Strips PDCP header, verifies integrity MAC,
 * decrypts, decompresses header, delivers IP packet upward.
 *
 * Parameters:
 *   entity — the PDCP entity for this bearer
 *   pkt    — packet to process (modified in place)
 *
 * Returns:
 *    0  — success, pkt now contains plain IP packet
 *   -1  — integrity check failed (drop packet)
 *   -2  — duplicate SN detected (drop packet)
 */
int pdcp_rx_process(PDCPEntity* entity, Packet* pkt);

/* ----- Utility ------------------------------------------ */

/*
 * pdcp_print_stats()
 * Prints TX/RX counters and current sequence numbers.
 * Used by P6 for the profiling report.
 */
void pdcp_print_stats(const PDCPEntity* entity);

#endif /* PDCP_H */

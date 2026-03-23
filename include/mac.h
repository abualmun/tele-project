#ifndef MAC_H
#define MAC_H

#include "packet.h"
#include <stdint.h>

/* =========================================================
 * mac.h  —  MAC Protocol Interface
 * OWNER: P4
 * Handles: multiplexing, scheduling, transport block assembly.
 * Spec ref: 3GPP TS 38.321
 * ========================================================= */

#define MAC_MAX_LOGICAL_CHANNELS  11    /* per 3GPP spec                */
#define MAC_MAX_TB_SIZE           50000 /* max transport block bytes    */
#define MAC_MAX_SUBHEADERS        16    /* max MAC subheaders per TB    */

/* Logical channel priorities (lower = higher priority) */
typedef enum {
    MAC_LCID_CCCH    = 0,   /* Common Control Channel               */
    MAC_LCID_DCCH    = 1,   /* Dedicated Control Channel            */
    MAC_LCID_DTCH    = 2,   /* Dedicated Traffic Channel (data)     */
    MAC_LCID_PADDING = 63   /* Padding — fills leftover TB space    */
} MACLogicalChannelID;

/* One MAC subheader — prepended per logical channel in a TB */
typedef struct {
    uint8_t  lcid;          /* logical channel ID                   */
    uint16_t length;        /* payload length in bytes              */
    uint8_t  f_bit;         /* 0=1-byte length, 1=2-byte length     */
} MACSubheader;

/* Logical channel configuration */
typedef struct {
    uint8_t  lcid;
    uint8_t  priority;          /* 1 (highest) to 16 (lowest)       */
    uint32_t pbr;               /* prioritised bit rate (bytes/TTI) */
    uint32_t bucket_size_dur;   /* token bucket duration (ms)       */
} MACLogicalChannelConfig;

/* MAC entity state */
typedef struct {
    MACLogicalChannelConfig lc_config[MAC_MAX_LOGICAL_CHANNELS];
    uint8_t  num_channels;
    uint32_t bsr;               /* buffer status report (bytes)     */
    uint64_t tx_bytes;          /* total bytes transmitted          */
    uint64_t rx_bytes;          /* total bytes received             */
} MACEntity;

/* A fully assembled transport block */
typedef struct {
    uint8_t  data[MAC_MAX_TB_SIZE];
    uint32_t size;              /* bytes used                       */
    uint8_t  num_subheaders;
    MACSubheader subheaders[MAC_MAX_SUBHEADERS];
} TransportBlock;

/* ----- Lifecycle ---------------------------------------- */

/*
 * mac_init()
 * Initialise the MAC entity with logical channel configs.
 * Returns: 0 on success, -1 on bad config
 */
int mac_init(MACEntity* entity,
             const MACLogicalChannelConfig* lc_configs,
             uint8_t num_channels);

/*
 * mac_destroy()
 * Free internal resources.
 */
void mac_destroy(MACEntity* entity);

/* ----- Uplink TX ---------------------------------------- */

/*
 * mac_tx_build_transport_block()
 *
 * Accepts an array of RLC PDUs (from one or many bearers).
 * Runs the logical channel prioritisation algorithm.
 * Multiplexes PDUs into a single Transport Block.
 * Adds MAC subheaders and padding if needed.
 * Writes result into out_tb.
 *
 * in_pdus    — array of RLC PDU packets to multiplex
 * num_pdus   — count of PDUs
 * tb_size    — granted TB size in bytes (from scheduler)
 * out_tb     — output transport block to fill
 *
 * Returns: bytes written into TB, -1 on error
 */
int mac_tx_build_transport_block(MACEntity*     entity,
                                 Packet**        in_pdus,
                                 int             num_pdus,
                                 uint32_t        tb_size,
                                 TransportBlock* out_tb);

/*
 * mac_tx_build_bsr()
 *
 * Builds a Buffer Status Report MAC CE reporting how many
 * bytes are pending in each logical channel.
 * Appended into the TB by mac_tx_build_transport_block().
 *
 * out_pkt — packet to write BSR CE into
 * Returns: 0 on success
 */
int mac_tx_build_bsr(MACEntity* entity, Packet* out_pkt);

/* ----- Downlink RX -------------------------------------- */

/*
 * mac_rx_parse_transport_block()
 *
 * Parses an incoming Transport Block from the loopback.
 * Strips MAC subheaders, demultiplexes into individual PDUs.
 * Writes each PDU into out_pdus array.
 *
 * tb        — transport block to parse
 * out_pdus  — caller-allocated array to write demuxed PDUs
 * max_pdus  — size of out_pdus array
 * out_count — how many PDUs were extracted
 *
 * Returns: number of PDUs extracted, -1 on error
 */
int mac_rx_parse_transport_block(MACEntity*      entity,
                                 TransportBlock* tb,
                                 Packet**        out_pdus,
                                 int             max_pdus,
                                 int*            out_count);

/* ----- Utility ------------------------------------------ */

/*
 * mac_print_stats()
 * Prints TX/RX byte counts and BSR.
 */
void mac_print_stats(const MACEntity* entity);

#endif /* MAC_H */

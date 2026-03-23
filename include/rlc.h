#ifndef RLC_H
#define RLC_H

#include "packet.h"
#include <stdint.h>

/* =========================================================
 * rlc.h  —  RLC Protocol Interface
 * OWNER: P1 (segmentation + SN) | P2 (ARQ + reassembly)
 * Handles: segmentation, reassembly, retransmission (ARQ).
 * Mode implemented: Acknowledged Mode (AM) — most complex,
 *                   most realistic for user data bearers.
 * Spec ref: 3GPP TS 38.322
 * ========================================================= */

#define RLC_MAX_RETX        4       /* max retransmission attempts      */
#define RLC_WINDOW_SIZE     2048    /* AM window size                   */
#define RLC_MAX_SDU_SIZE    9000    /* max SDU size in bytes            */
#define RLC_MAX_PDU_SIZE    1500    /* max segment size (one TB slot)   */

/* RLC AM state — P1 owns TX side, P2 owns RX side */
typedef struct {
    /* TX state (P1) */
    uint32_t tx_next;           /* next SN to assign                */
    uint32_t tx_next_ack;       /* oldest unacknowledged SN         */
    uint8_t  retx_count;        /* retransmission counter           */

    /* RX state (P2) */
    uint32_t rx_next;           /* next expected SN                 */
    uint32_t rx_highest_rcvd;   /* highest SN received              */
    uint32_t rx_next_status;    /* next SN for status report        */

    /* Config */
    uint16_t max_pdu_size;      /* segment size limit in bytes      */
    uint16_t sn_field_length;   /* SN bits: 12 or 18               */
} RLCEntity;

/* Segment info attached to each PDU */
typedef struct {
    uint32_t sn;            /* sequence number of this PDU          */
    uint16_t so;            /* segment offset (bytes from SDU start)*/
    uint8_t  si;            /* segmentation info:                   */
                            /*   00 = full SDU (no segmentation)    */
                            /*   01 = first segment                 */
                            /*   10 = last segment                  */
                            /*   11 = middle segment                */
    uint8_t  poll;          /* 1 = request a status report         */
} RLCSegmentInfo;

/* ----- Lifecycle ---------------------------------------- */

/*
 * rlc_init()
 * Initialise an RLC AM entity.
 * Returns: 0 on success, -1 on bad config
 */
int rlc_init(RLCEntity* entity, uint16_t max_pdu_size, uint16_t sn_bits);

/*
 * rlc_destroy()
 * Free any internal reassembly buffers.
 */
void rlc_destroy(RLCEntity* entity);

/* ----- Uplink TX (P1 owns these) ----------------------- */

/*
 * rlc_tx_process()
 *
 * Accepts a PDCP PDU (one packet).
 * Segments it if larger than max_pdu_size.
 * Assigns sequence numbers and sets SI field.
 * Prepends RLC AM header to each segment.
 * Stores segments in retransmission buffer.
 *
 * out_pdus     — caller-allocated array of Packet* to fill
 * out_count    — how many PDUs were produced
 * max_pdus     — size of the out_pdus array
 *
 * Returns: number of PDUs produced, -1 on error
 */
int rlc_tx_process(RLCEntity*  entity,
                   Packet*     sdu,
                   Packet**    out_pdus,
                   int         max_pdus);

/*
 * rlc_tx_acknowledge()
 *
 * Process an ACK/NACK status report received from peer.
 * Frees ACK'd segments from retx buffer.
 * Marks NACK'd segments for retransmission.
 *
 * status_pdu — the STATUS PDU packet received from RX side
 *
 * Returns: 0 on success, -1 on malformed status PDU
 */
int rlc_tx_acknowledge(RLCEntity* entity, Packet* status_pdu);

/* ----- Downlink RX (P2 owns these) --------------------- */

/*
 * rlc_rx_process()
 *
 * Accepts one RLC AM PDU from MAC (downlink).
 * Strips RLC header, stores segment in reassembly buffer.
 * When all segments of an SDU arrive, reassembles and
 * writes the complete SDU into out_sdu.
 *
 * out_sdu  — output packet to write reassembled SDU into
 *            (pass NULL if you only want to check readiness)
 *
 * Returns:
 *    1  — SDU is complete, out_sdu is ready
 *    0  — segment stored, SDU not yet complete
 *   -1  — duplicate segment, dropped
 *   -2  — out of window, dropped
 */
int rlc_rx_process(RLCEntity* entity, Packet* pdu, Packet* out_sdu);

/*
 * rlc_rx_build_status()
 *
 * Builds an RLC STATUS PDU reporting which SNs are
 * missing (NACK) or received (ACK).
 * Should be called periodically or on poll bit receipt.
 *
 * out_status — packet to write the STATUS PDU into
 *
 * Returns: 0 on success
 */
int rlc_rx_build_status(RLCEntity* entity, Packet* out_status);

/* ----- Utility ------------------------------------------ */

/*
 * rlc_print_stats()
 * Prints TX/RX window state and retransmission counters.
 */
void rlc_print_stats(const RLCEntity* entity);

#endif /* RLC_H */

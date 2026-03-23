#ifndef PACKET_H
#define PACKET_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* =========================================================
 * packet.h  —  Shared buffer structure
 * ALL layers use this. Do NOT modify without team consensus.
 * ========================================================= */

#define MAX_PACKET_SIZE  9000   /* bytes — covers jumbo frames      */
#define HEADER_ROOM      512    /* bytes reserved at front for hdrs */

/* Direction tag — set once at creation, never changed */
typedef enum {
    DIR_UPLINK   = 0,
    DIR_DOWNLINK = 1
} Direction;

/* One packet travelling through the stack */
typedef struct {
    uint8_t   data[MAX_PACKET_SIZE]; /* raw byte buffer                  */
    uint16_t  length;                /* valid bytes currently in buffer  */
    uint16_t  head_offset;           /* index where current header starts*/
    Direction direction;             /* UL or DL                         */
    uint32_t  bearer_id;             /* which radio bearer this belongs  */
} Packet;

/* ----- Lifecycle ---------------------------------------- */

/* Allocate and zero a fresh packet */
static inline Packet* packet_alloc(Direction dir, uint32_t bearer_id) {
    Packet* p       = (Packet*)calloc(1, sizeof(Packet));
    p->head_offset  = HEADER_ROOM;   /* leave room for headers above     */
    p->length       = 0;
    p->direction    = dir;
    p->bearer_id    = bearer_id;
    return p;
}

static inline void packet_free(Packet* p) {
    free(p);
}

/* ----- Data access -------------------------------------- */

/* Pointer to the start of the current payload */
static inline uint8_t* packet_data(Packet* p) {
    return p->data + p->head_offset;
}

/* ----- Header operations (downlink = strip, uplink = push) */

/* Called going DOWN: prepend a header of header_size bytes.
 * Returns pointer to newly claimed header space to write into. */
static inline uint8_t* packet_push_header(Packet* p, uint16_t header_size) {
    p->head_offset -= header_size;
    p->length      += header_size;
    return packet_data(p);
}

/* Called going UP: remove a header of header_size bytes.
 * Returns pointer to the payload that follows. */
static inline uint8_t* packet_pop_header(Packet* p, uint16_t header_size) {
    p->head_offset += header_size;
    p->length      -= header_size;
    return packet_data(p);
}

/* ----- Payload write (used by IP generator) ------------- */

/* Write raw bytes as the payload (must be called before any push_header) */
static inline void packet_set_payload(Packet* p, const uint8_t* src, uint16_t len) {
    memcpy(p->data + p->head_offset, src, len);
    p->length = len;
}

#endif /* PACKET_H */

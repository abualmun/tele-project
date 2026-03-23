#ifndef LOOPBACK_H
#define LOOPBACK_H

#include "mac.h"
#include <stdint.h>

/* =========================================================
 * loopback.h  —  Transport Block Loopback Interface
 * OWNER: P5
 * Takes UL transport blocks and feeds them to the DL path,
 * simulating the network echoing data back to the UE.
 * ========================================================= */

#define LOOPBACK_QUEUE_SIZE  64    /* max TBs buffered in loopback     */

/* Loopback queue state */
typedef struct {
    TransportBlock queue[LOOPBACK_QUEUE_SIZE];
    int            head;           /* read index                       */
    int            tail;           /* write index                      */
    int            count;          /* current items in queue           */
    uint64_t       total_looped;   /* total TBs ever looped            */
} LoopbackQueue;

/* ----- Lifecycle ---------------------------------------- */

/*
 * loopback_init()
 * Initialise the loopback queue.
 */
void loopback_init(LoopbackQueue* lb);

/* ----- Feed UL → DL ------------------------------------ */

/*
 * loopback_push()
 *
 * Copies a completed UL transport block into the queue.
 * This simulates the network receiving and echoing the TB.
 *
 * Returns:
 *    0  — TB queued successfully
 *   -1  — queue full, TB dropped
 */
int loopback_push(LoopbackQueue* lb, const TransportBlock* tb);

/*
 * loopback_pop()
 *
 * Retrieves the next TB to feed into the DL path.
 * Called by the DL MAC to get its next transport block.
 *
 * out_tb — pointer to TransportBlock to write into
 *
 * Returns:
 *    0  — TB available and written to out_tb
 *   -1  — queue empty
 */
int loopback_pop(LoopbackQueue* lb, TransportBlock* out_tb);

/*
 * loopback_available()
 * Returns number of TBs currently waiting in the queue.
 */
int loopback_available(const LoopbackQueue* lb);

/* ----- Utility ------------------------------------------ */

/*
 * loopback_print_stats()
 * Prints queue depth and total TBs looped.
 */
void loopback_print_stats(const LoopbackQueue* lb);

#endif /* LOOPBACK_H */

/*
 * loopback.c  —  Transport Block Loopback
 * =========================================
 * OWNER: P5
 *
 * Simulates the network receiving UL transport blocks
 * and echoing them back as DL transport blocks.
 *
 * In a real system: UL TB → gNB → core network → gNB → DL TB.
 * Here: UL TB → loopback queue → DL TB.
 */

#include "loopback.h"
#include <stdio.h>
#include <string.h>

void loopback_init(LoopbackQueue* lb)
{
    if (!lb) return;
    memset(lb, 0, sizeof(LoopbackQueue));
    printf("[Loopback] Initialised (queue capacity=%d)\n", LOOPBACK_QUEUE_SIZE);
}

int loopback_push(LoopbackQueue* lb, const TransportBlock* tb)
{
    if (!lb || !tb) return -1;
    if (lb->count >= LOOPBACK_QUEUE_SIZE) {
        fprintf(stderr, "[Loopback] Queue full, TB dropped\n");
        return -1;
    }
    memcpy(&lb->queue[lb->tail], tb, sizeof(TransportBlock));
    lb->tail  = (lb->tail + 1) % LOOPBACK_QUEUE_SIZE;
    lb->count++;
    lb->total_looped++;
    printf("[Loopback] Push: TB %llu queued (%u bytes)\n",
           (unsigned long long)lb->total_looped, tb->size);
    return 0;
}

int loopback_pop(LoopbackQueue* lb, TransportBlock* out_tb)
{
    if (!lb || !out_tb) return -1;
    if (lb->count == 0) return -1;

    memcpy(out_tb, &lb->queue[lb->head], sizeof(TransportBlock));
    lb->head  = (lb->head + 1) % LOOPBACK_QUEUE_SIZE;
    lb->count--;
    printf("[Loopback] Pop: TB dequeued (%u bytes)\n", out_tb->size);
    return 0;
}

int loopback_available(const LoopbackQueue* lb)
{
    return lb ? lb->count : 0;
}

void loopback_print_stats(const LoopbackQueue* lb)
{
    if (!lb) return;
    printf("\n[Loopback] ===== Stats =====\n");
    printf("  Total looped: %llu\n", (unsigned long long)lb->total_looped);
    printf("  Queue depth:  %d / %d\n", lb->count, LOOPBACK_QUEUE_SIZE);
    printf("[Loopback] ==================\n\n");
}

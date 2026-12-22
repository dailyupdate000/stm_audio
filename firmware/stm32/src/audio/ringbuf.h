/*
 * ringbuf.h -- single-producer / single-consumer FIFO of int16 samples.
 * Safe between one ISR and the main loop without locks, because head is only
 * written by the producer and tail only by the consumer (32-bit stores are
 * atomic on Cortex-M). Capacity must be a power of two.
 * ringbuf.h —— int16 样本的单生产者 / 单消费者 FIFO（环形缓冲区，ring buffer）。
 * 在一个 ISR 与主循环之间无需加锁即可安全使用，因为 head 只由生产者写入，
 * tail 只由消费者写入（在 Cortex-M 上 32 位存储是原子操作）。容量必须是 2 的幂。
 */
#ifndef RINGBUF_H
#define RINGBUF_H

#include "platform.h"

typedef struct {
    int16_t *buf;
    uint32_t mask;                  /* capacity - 1 / 容量 - 1 */
    volatile uint32_t head;         /* producer writes / 由生产者写入 */
    volatile uint32_t tail;         /* consumer writes / 由消费者写入 */
} ringbuf_t;

static inline void rb_init(ringbuf_t *rb, int16_t *storage, uint32_t capacity_pow2)
{
    rb->buf = storage; rb->mask = capacity_pow2 - 1u; rb->head = 0; rb->tail = 0;
}
static inline uint32_t rb_count(const ringbuf_t *rb) { return rb->head - rb->tail; }
static inline uint32_t rb_space(const ringbuf_t *rb) { return rb->mask + 1u - (rb->head - rb->tail); }
static inline void     rb_clear(ringbuf_t *rb)       { rb->tail = rb->head; }

static inline uint32_t rb_write(ringbuf_t *rb, const int16_t *src, uint32_t n)
{
    uint32_t space = rb_space(rb);
    if (n > space) n = space;
    uint32_t h = rb->head;
    for (uint32_t i = 0; i < n; i++) rb->buf[(h + i) & rb->mask] = src[i];
    rb->head = h + n;               /* publish after the data is written / 数据写完后再发布 */
    return n;
}

static inline uint32_t rb_read(ringbuf_t *rb, int16_t *dst, uint32_t n)
{
    uint32_t cnt = rb_count(rb);
    if (n > cnt) n = cnt;
    uint32_t t = rb->tail;
    for (uint32_t i = 0; i < n; i++) dst[i] = rb->buf[(t + i) & rb->mask];
    rb->tail = t + n;
    return n;
}

#endif

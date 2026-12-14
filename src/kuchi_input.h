/* Internal: OS-independent input byte stream -> KuchiEvent state machine. */
#ifndef KUCHI_INPUT_H
#define KUCHI_INPUT_H

#include "kuchi/kuchi.h"

/* Longest CSI parameter/intermediate run that is kept; longer sequences are discarded. */
#define KUCHI_INPUT_MAX_SEQ 32
/* One input byte yields at most this many events. */
#define KUCHI_INPUT_MAX_EVENTS 2

typedef struct KuchiInputParser {
    unsigned char state;
    unsigned char alt;                    /* ESC prefix applies to the next key */
    unsigned char seq[KUCHI_INPUT_MAX_SEQ];
    unsigned      seq_len;
    uint32_t      cp;                     /* UTF-8 accumulator */
    unsigned      utf8_left;
    uint32_t      utf8_min;               /* smallest legal value for the sequence length */
} KuchiInputParser;

void kuchi_input_init(KuchiInputParser *p);

/*
 * Feed one byte. Writes 0..KUCHI_INPUT_MAX_EVENTS events to out[] and returns
 * the count. Pure state machine: no I/O, no allocation, bounded memory.
 */
int  kuchi_input_feed(KuchiInputParser *p, unsigned char byte, KuchiEvent out[KUCHI_INPUT_MAX_EVENTS]);

/*
 * The caller saw no further bytes within the escape timeout: resolve a pending
 * lone ESC (-> Esc key), ESC [ / ESC O (-> Alt+[ / Alt+O), or drop an
 * incomplete sequence. Returns 0 or 1 events.
 */
int  kuchi_input_flush(KuchiInputParser *p, KuchiEvent *out);

/* Non-zero while in the middle of a multi-byte sequence (flush may be needed). */
int  kuchi_input_pending(const KuchiInputParser *p);

/*
 * NULL handling (0.4.0): every function accepts p == NULL (init does nothing, feed / flush
 * return 0, pending returns 0). out == NULL in feed / flush advances the state machine and
 * drops the events (returns 0).
 *
 * Invariant checker for tests and the fuzz harness: 1 when the parser state is internally
 * consistent (state in range, stored sequence within KUCHI_INPUT_MAX_SEQ and made only of
 * parameter / intermediate bytes, counters in range), 0 otherwise (also for NULL).
 */
int  kuchi_input_state_valid(const KuchiInputParser *p);

#endif /* KUCHI_INPUT_H */

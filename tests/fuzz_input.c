/*
 * Fuzz harness for the input parser (M2). Label: unit (no terminal, no platform code, fixed
 * seed, runs in about a second); the same program runs for as long as you like:
 *
 *     fuzz_input [bytes [seed]]        default: 8000000 bytes, seed 1
 *     fuzz_input 500000000 7           a long run (CI runs one with a time budget)
 *
 * It needs no fuzzing engine and no extra dependency: a deterministic generator (xorshift,
 * seeded from the command line) feeds the byte-in / event-out state machine that kuchi_poll()
 * uses, and EVERY byte is checked against these invariants:
 *
 *   - at most KUCHI_INPUT_MAX_EVENTS events per byte, every event well formed (a key event, a
 *     defined key, modifiers within the three bits, a Unicode scalar value for characters);
 *   - the parser state is valid after every byte (kuchi_input_state_valid(): stored sequence
 *     within the cap and made of parameter bytes only, counters in range);
 *   - flush() resolves a pending sequence with at most one event and leaves nothing pending;
 *   - RECOVERY: after any input followed by flush(), a plain 'x' decodes as exactly one plain
 *     'x' (no leftover Alt flag, no swallowed byte);
 *   - determinism: the same seed gives the same event digest.
 *
 * A failure prints the seed, the case and the last bytes fed (hex) so it can be replayed as a
 * unit-test fixture. The cases are independent functions; "no findings" means exit code 0.
 * It is C17 with no OS headers: it builds with MSVC as well.
 */
#include "kuchi_test.h"
#include "kuchi_input.h"

#include <stdlib.h>
#include <string.h>

/* ---- deterministic generator ---- */

static uint64_t g_rng;

static void rng_seed(uint64_t seed)
{
    g_rng = seed * 0x9E3779B97F4A7C15ull + 0x1234567ull;
    if (g_rng == 0) {
        g_rng = 0x2545F4914F6CDD1Dull;
    }
}

static uint32_t rnd(void)
{
    uint64_t x = g_rng;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    g_rng = x;
    return (uint32_t)((x * 0x2545F4914F6CDD1Dull) >> 32);
}

/* ---- state shared by the cases ---- */

static KuchiInputParser g_p;
static const char      *g_case = "";
static uint64_t         g_seed_used;
static unsigned long    g_bytes;
static unsigned long    g_events;
static uint32_t         g_digest;

#define HIST 48
static unsigned char g_hist[HIST];
static unsigned      g_hist_len; /* bytes since the last reset, saturating at HIST (ring) */
static unsigned      g_hist_pos;
static int           g_reported;

static void hist_add(unsigned char b)
{
    g_hist[g_hist_pos] = b;
    g_hist_pos = (g_hist_pos + 1u) % HIST;
    if (g_hist_len < HIST) {
        g_hist_len++;
    }
}

static void fz_reset(void)
{
    kuchi_input_init(&g_p);
    g_hist_len = 0;
    g_hist_pos = 0;
}

static void finding(const char *what)
{
    unsigned i;
    unsigned start = g_hist_len < HIST ? 0u : g_hist_pos;
    kt_checks++;
    kt_failures++;
    if (g_reported < 5) { /* the first few are enough to reproduce */
        g_reported++;
        fprintf(stderr, "FINDING (case %s, seed %lu): %s\n  last %u bytes fed: ", g_case,
                (unsigned long)g_seed_used, what, g_hist_len);
        for (i = 0; i < g_hist_len; i++) {
            fprintf(stderr, "%02x ", g_hist[(start + i) % HIST]);
        }
        fputc('\n', stderr);
    }
}

static void digest_add(uint32_t v)
{
    g_digest = (g_digest ^ v) * 16777619u;
}

static int event_ok(const KuchiEvent *e)
{
    if (e->type != KUCHI_EVENT_KEY || e->key == KUCHI_KEY_NONE || e->key > KUCHI_KEY_F12 ||
        e->mods > 7u || e->cols != 0 || e->rows != 0) {
        return 0;
    }
    if (e->key == KUCHI_KEY_CHAR) {
        return e->codepoint != 0 && e->codepoint <= 0x10FFFFu &&
               !(e->codepoint >= 0xD800u && e->codepoint <= 0xDFFFu);
    }
    return e->codepoint == 0;
}

static void note_event(const KuchiEvent *e)
{
    if (!event_ok(e)) {
        finding("malformed event");
        return;
    }
    g_events++;
    digest_add((uint32_t)e->key);
    digest_add(e->codepoint);
    digest_add(e->mods);
}

/* Feed one byte and check the per-byte invariants. Returns the event count. */
static int step(unsigned char b, KuchiEvent *last)
{
    KuchiEvent evs[KUCHI_INPUT_MAX_EVENTS];
    int n, k;

    hist_add(b);
    g_bytes++;
    n = kuchi_input_feed(&g_p, b, evs);
    if (n < 0 || n > KUCHI_INPUT_MAX_EVENTS) {
        finding("event count out of range");
        return 0;
    }
    if (!kuchi_input_state_valid(&g_p)) {
        finding("parser state invalid");
    }
    for (k = 0; k < n; k++) {
        note_event(&evs[k]);
        if (last != NULL) {
            *last = evs[k];
        }
    }
    return n;
}

/* The timeout fires: pending sequences resolve, nothing stays pending. */
static void timeout(void)
{
    KuchiEvent e;
    const int was_pending = kuchi_input_pending(&g_p);
    int n = kuchi_input_flush(&g_p, &e);

    if (n < 0 || n > 1 || (!was_pending && n != 0)) {
        finding("flush returned an impossible count");
    }
    if (n == 1) {
        note_event(&e);
    }
    if (kuchi_input_pending(&g_p) || !kuchi_input_state_valid(&g_p)) {
        finding("flush left the parser pending or invalid");
    }
}

/* After a timeout the parser must be clean: 'x' is exactly one plain 'x'. */
static void check_recovery(void)
{
    KuchiEvent e;
    int n;

    timeout();
    memset(&e, 0, sizeof e);
    n = step('x', &e);
    if (n != 1 || e.key != KUCHI_KEY_CHAR || e.codepoint != 'x' || e.mods != 0) {
        finding("parser did not recover (plain 'x' was not a plain 'x')");
    }
    if (kuchi_input_pending(&g_p)) {
        finding("pending after a complete character");
    }
}

/* Bytes that matter to the parser: introducers, parameters, finals, UTF-8 leads / tails. */
static const unsigned char k_interesting[] = {
    0x1B, '[', 'O', ';', ':', '0', '1', '5', '9', '~', 'A', 'Z', 'P', '?', '<', ' ', 'm',
    0x00, 0x01, 0x08, 0x0D, 0x1F, 0x7F, 0x80, 0xBF, 0xC0, 0xC2, 0xDF, 0xE0, 0xED, 0xEF,
    0xF0, 0xF4, 0xF5, 0xFF
};
#define NINTERESTING ((unsigned)(sizeof k_interesting))

static unsigned char random_byte(void)
{
    uint32_t r = rnd();
    switch (r & 7u) {
    case 0: case 1: case 2:
        return k_interesting[(r >> 8) % NINTERESTING];
    case 3:
        return (unsigned char)(0x1B);
    case 4:
        return (unsigned char)('0' + ((r >> 8) % 10u));
    default:
        return (unsigned char)(r >> 16);
    }
}

/* ---- cases ---- */

/* 1. Every single byte, every pair of bytes, then every string over the interesting alphabet. */
static void case_exhaustive(void)
{
    unsigned a, b;
    unsigned long count[6] = {0, 0, 0, 0, 0, 0};
    unsigned idx[5];
    unsigned len;
    g_case = "exhaustive";

    for (a = 0; a < 256; a++) {
        fz_reset();
        step((unsigned char)a, NULL);
        check_recovery();
        count[1]++;
    }
    for (a = 0; a < 256; a++) {
        for (b = 0; b < 256; b++) {
            fz_reset();
            step((unsigned char)a, NULL);
            step((unsigned char)b, NULL);
            check_recovery();
            count[2]++;
        }
    }
    /* all strings of length 3 and 4 over the whole alphabet, 5 over a quarter of it */
    for (len = 3; len <= 5; len++) {
        const unsigned alpha = len == 5 ? 20u : NINTERESTING;
        unsigned long total = 1;
        unsigned long s;
        unsigned i;
        for (i = 0; i < len; i++) {
            total *= alpha;
        }
        for (s = 0; s < total; s++) {
            unsigned long v = s;
            fz_reset();
            for (i = 0; i < len; i++) {
                idx[i] = (unsigned)(v % alpha);
                v /= alpha;
                step(k_interesting[idx[i]], NULL);
            }
            check_recovery();
            count[len]++;
        }
    }
    KT_CHECK_EQ(count[1], 256);
    KT_CHECK_EQ(count[2], 65536);
    KT_CHECK(count[3] > 0 && count[4] > 0 && count[5] > 0);
}

/* 2. Long random streams through one parser instance (state carries over), occasional timeouts. */
static unsigned long run_random(unsigned long budget)
{
    unsigned long fed = 0;
    fz_reset();
    while (fed < budget) {
        unsigned long run = 1u + (rnd() % 512u);
        unsigned long i;
        for (i = 0; i < run && fed < budget; i++, fed++) {
            step(random_byte(), NULL);
        }
        if ((rnd() & 3u) == 0) {
            check_recovery();
        } else if ((rnd() & 7u) == 0) {
            timeout();
        }
    }
    check_recovery();
    return fed;
}

static void case_random_streams(unsigned long budget)
{
    g_case = "random";
    KT_CHECK(run_random(budget) >= budget);
}

/* 3. Valid sequences, mutated: bit flips, drops, duplicates, truncations, splices. */
static const char *const k_corpus[] = {
    "\x1b[A", "\x1b[1;5C", "\x1b[15~", "\x1b[3;2~", "\x1b[Z", "\x1bOP", "\x1bOH", "\x1b" "x",
    "\x1b[<0;10;20M", "\x1b[?25h", "\x1b[200~paste\x1b[201~", "\x1b]0;title\x07",
    "\xe2\x82\xac", "\xf0\x9f\x98\x80", "\xc3\xa9", "\x1b\x1b[A", "\x1b[99999999999A",
    "\x1b[1;2;3;4;5;6;7;8A", "hello, world\r\n", "\x03\x1a\x1c\x00"
};
#define NCORPUS ((unsigned)(sizeof k_corpus / sizeof k_corpus[0]))

static void case_mutated_corpus(unsigned long budget)
{
    unsigned char buf[96];
    unsigned long fed = 0;
    g_case = "mutated";
    fz_reset();
    while (fed < budget) {
        const char *src = k_corpus[rnd() % NCORPUS];
        size_t len = strlen(src);
        size_t i, m;
        unsigned muts = 1u + (rnd() % 4u);

        if (len > sizeof buf - 8) {
            len = sizeof buf - 8;
        }
        memcpy(buf, src, len);
        for (m = 0; m < muts; m++) {
            switch (rnd() % 6u) {
            case 0: /* flip a bit */
                if (len > 0) {
                    buf[rnd() % len] ^= (unsigned char)(1u << (rnd() % 8u));
                }
                break;
            case 1: /* replace a byte */
                if (len > 0) {
                    buf[rnd() % len] = random_byte();
                }
                break;
            case 2: /* drop a byte */
                if (len > 0) {
                    size_t at = rnd() % len;
                    memmove(buf + at, buf + at + 1, len - at - 1);
                    len--;
                }
                break;
            case 3: /* duplicate a byte several times */
                if (len > 0 && len + 4 < sizeof buf) {
                    size_t at = rnd() % len;
                    memmove(buf + at + 4, buf + at, len - at);
                    memset(buf + at, buf[at + 4], 4);
                    len += 4;
                }
                break;
            case 4: /* truncate */
                if (len > 0) {
                    len = rnd() % len;
                }
                break;
            default: /* insert an interesting byte */
                if (len + 1 < sizeof buf) {
                    size_t at = len == 0 ? 0 : rnd() % (len + 1);
                    memmove(buf + at + 1, buf + at, len - at);
                    buf[at] = random_byte();
                    len++;
                }
                break;
            }
        }
        for (i = 0; i < len; i++) {
            step(buf[i], NULL);
            fed++;
        }
        if ((rnd() & 3u) == 0) {
            check_recovery();
        }
    }
    check_recovery();
}

/* 4. A timeout after almost any byte: every prefix of every stream is a possible stopping point. */
static void case_timeouts_everywhere(unsigned long budget)
{
    unsigned long fed;
    g_case = "timeouts";
    fz_reset();
    for (fed = 0; fed < budget; fed++) {
        step(random_byte(), NULL);
        if ((rnd() & 7u) == 0) {
            check_recovery();
        }
    }
    check_recovery();
}

/* 5. Same seed, same events; and a different seed does something different. */
static void case_determinism(void)
{
    uint32_t d1, d2, d3;
    unsigned long e1, e2, base;
    g_case = "determinism";

    g_digest = 2166136261u;
    base = g_events;
    rng_seed(g_seed_used);
    run_random(300000);
    d1 = g_digest;
    e1 = g_events - base;

    g_digest = 2166136261u;
    base = g_events;
    rng_seed(g_seed_used);
    run_random(300000);
    d2 = g_digest;
    e2 = g_events - base;

    g_digest = 2166136261u;
    rng_seed(g_seed_used + 1000003u);
    run_random(300000);
    d3 = g_digest;

    KT_CHECK(d1 == d2);
    KT_CHECK(e1 == e2);
    KT_CHECK(e1 > 0);
    KT_CHECK(d3 != d1);
}

static unsigned encode_utf8(uint32_t cp, unsigned char *o)
{
    if (cp < 0x80u) {
        o[0] = (unsigned char)cp;
        return 1;
    }
    if (cp < 0x800u) {
        o[0] = (unsigned char)(0xC0u | (cp >> 6));
        o[1] = (unsigned char)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    if (cp < 0x10000u) {
        o[0] = (unsigned char)(0xE0u | (cp >> 12));
        o[1] = (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu));
        o[2] = (unsigned char)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    o[0] = (unsigned char)(0xF0u | (cp >> 18));
    o[1] = (unsigned char)(0x80u | ((cp >> 12) & 0x3Fu));
    o[2] = (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu));
    o[3] = (unsigned char)(0x80u | (cp & 0x3Fu));
    return 4;
}

/* 6. UTF-8: every valid scalar round-trips; surrogates and overlong forms never become characters. */
static void case_utf8(void)
{
    uint32_t cp;
    unsigned long ok = 0;
    g_case = "utf8";
    fz_reset();

    for (cp = 0x80u; cp <= 0x10FFFFu; cp++) {
        unsigned char enc[4];
        unsigned n = encode_utf8(cp, enc);
        unsigned i;
        int events = 0;
        KuchiEvent e;
        memset(&e, 0, sizeof e);
        if (cp >= 0xD800u && cp <= 0xDFFFu) {
            for (i = 0; i < n; i++) {
                events += step(enc[i], &e);
            }
            if (events != 1 || e.codepoint != 0xFFFDu) {
                finding("surrogate was not replaced by U+FFFD");
            }
            continue;
        }
        for (i = 0; i < n; i++) {
            events += step(enc[i], &e);
        }
        if (events != 1 || e.key != KUCHI_KEY_CHAR || e.codepoint != cp || e.mods != 0) {
            finding("valid scalar did not round-trip");
        } else {
            ok++;
        }
        if (kuchi_input_pending(&g_p)) {
            finding("pending after a complete scalar");
        }
    }
    KT_CHECK_EQ(ok, 0x10FFFFul - 0x80ul + 1ul - 2048ul);

    /* overlong: a 3-byte form of a 2-byte scalar, a 4-byte form of a 3-byte scalar */
    for (cp = 0x80u; cp < 0x800u; cp++) {
        unsigned char o[3];
        int events = 0;
        KuchiEvent e;
        memset(&e, 0, sizeof e);
        o[0] = (unsigned char)(0xE0u | (cp >> 12));
        o[1] = (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu));
        o[2] = (unsigned char)(0x80u | (cp & 0x3Fu));
        events += step(o[0], &e);
        events += step(o[1], &e);
        events += step(o[2], &e);
        if (events != 1 || e.codepoint != 0xFFFDu) {
            finding("overlong 3-byte form accepted");
        }
    }
    for (cp = 0x800u; cp < 0x10000u; cp++) {
        unsigned char o[4];
        int events = 0;
        KuchiEvent e;
        memset(&e, 0, sizeof e);
        o[0] = (unsigned char)(0xF0u | (cp >> 18));
        o[1] = (unsigned char)(0x80u | ((cp >> 12) & 0x3Fu));
        o[2] = (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu));
        o[3] = (unsigned char)(0x80u | (cp & 0x3Fu));
        events += step(o[0], &e);
        events += step(o[1], &e);
        events += step(o[2], &e);
        events += step(o[3], &e);
        if (events != 1 || e.codepoint != 0xFFFDu) {
            finding("overlong 4-byte form accepted");
        }
    }
    check_recovery();
}

/* 7. The flush contract: a pending parser always resolves with <= 1 event; an idle one never does. */
static void case_flush_contract(unsigned long budget)
{
    unsigned long fed;
    unsigned long pend = 0, idle = 0;
    g_case = "flush-contract";
    fz_reset();
    for (fed = 0; fed < budget; fed++) {
        step(random_byte(), NULL);
        if ((rnd() & 3u) == 0) {
            if (kuchi_input_pending(&g_p)) {
                pend++;
            } else {
                idle++;
            }
            timeout(); /* checks both halves of the contract */
        }
    }
    KT_CHECK(pend > 0);
    KT_CHECK(idle > 0);
}

/* 8. One parser, a long hostile stream: the state never grows (checked every byte by step()). */
static void case_long_stream_flat(unsigned long budget)
{
    unsigned long i;
    g_case = "long-stream";
    fz_reset();
    for (i = 0; i < budget; i++) {
        /* three hostile shapes in rotation, 4096 bytes each: an unterminated CSI with an endless
         * parameter run, an ESC storm, and a flood of stray UTF-8 continuation / lead bytes */
        const unsigned long pos = i % 4096ul;
        unsigned char b;
        switch ((i >> 12) % 3u) {
        case 0:
            b = pos == 0 ? (unsigned char)0x1B : (pos == 1 ? (unsigned char)'[' : (unsigned char)'9');
            break;
        case 1:
            b = 0x1B;
            break;
        default:
            b = (unsigned char)(0x80u + (unsigned)(i % 96ul));
            break;
        }
        step(b, NULL);
    }
    check_recovery();
    KT_CHECK(g_p.seq_len <= KUCHI_INPUT_MAX_SEQ);
}

int main(int argc, char **argv)
{
    unsigned long budget = 8000000ul;
    unsigned long seed = 1ul;

    if (argc > 1) {
        budget = strtoul(argv[1], NULL, 10);
    }
    if (argc > 2) {
        seed = strtoul(argv[2], NULL, 10);
    }
    if (budget < 4000ul) {
        budget = 4000ul;
    }
    g_seed_used = seed;
    g_digest = 2166136261u;
    rng_seed(g_seed_used);

    case_exhaustive();
    case_random_streams(budget / 2);
    case_mutated_corpus(budget / 4);
    case_timeouts_everywhere(budget / 8);
    case_flush_contract(budget / 8);
    case_long_stream_flat(budget / 4);
    case_utf8();
    case_determinism();

    printf("fuzz_input: seed=%lu bytes=%lu events=%lu findings=%d\n", seed, g_bytes, g_events,
           kt_failures);
    return kt_finish("fuzz_input");
}

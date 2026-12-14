/*
 * Unit tests (label: unit): input buffer caps and hostile / overlong / truncated escape
 * sequences against the byte-in / event-out parser (M2). No terminal, no platform code.
 *
 * What is pinned down here:
 *   - the CSI parameter cap (KUCHI_INPUT_MAX_SEQ): at the cap a sequence is decoded, one byte
 *     over it is skipped to its final byte and yields nothing, in every flavour of parameter or
 *     intermediate byte, and the parser recovers;
 *   - ESC storms and floods never grow any state, and every byte yields at most
 *     KUCHI_INPUT_MAX_EVENTS events;
 *   - a sequence cut at EVERY byte boundary is never decoded as its complete self, is resolved
 *     by flush() (the escape timeout) and leaves the parser clean;
 *   - NULL arguments are harmless.
 */
#include "kuchi_test.h"
#include "kuchi_input.h"

#include <string.h>

#define MAX_EV 4096

static KuchiInputParser g_p;
static KuchiEvent       g_ev[MAX_EV];
static int              g_n;

static void reset(void)
{
    kuchi_input_init(&g_p);
    g_n = 0;
}

/* Feeds b[0..len); returns the number of events produced by these bytes (stored up to MAX_EV).
 * Every byte must keep the parser state valid and yield at most KUCHI_INPUT_MAX_EVENTS. */
static long feed(const void *data, size_t len)
{
    const unsigned char *b = (const unsigned char *)data;
    long total = 0;
    size_t i;

    for (i = 0; i < len; i++) {
        KuchiEvent evs[KUCHI_INPUT_MAX_EVENTS];
        int n = kuchi_input_feed(&g_p, b[i], evs);
        int k;
        if (n < 0 || n > KUCHI_INPUT_MAX_EVENTS || !kuchi_input_state_valid(&g_p)) {
            KT_CHECK(0);
            return total;
        }
        for (k = 0; k < n; k++) {
            if (g_n < MAX_EV) {
                g_ev[g_n++] = evs[k];
            }
        }
        total += n;
    }
    return total;
}

static long flush(void)
{
    KuchiEvent e;
    int n = kuchi_input_flush(&g_p, &e);
    KT_CHECK(n == 0 || n == 1);
    if (n == 1 && g_n < MAX_EV) {
        g_ev[g_n++] = e;
    }
    KT_CHECK(kuchi_input_state_valid(&g_p));
    KT_CHECK(!kuchi_input_pending(&g_p));
    return n;
}

#define FEED(lit) feed((lit), sizeof(lit) - 1)

static void expect_key(int idx, KuchiKey key, uint32_t cp, unsigned mods)
{
    KT_CHECK(idx >= 0 && idx < g_n);
    if (idx >= 0 && idx < g_n) {
        KT_CHECK_EQ(g_ev[idx].type, KUCHI_EVENT_KEY);
        KT_CHECK_EQ(g_ev[idx].key, key);
        KT_CHECK_EQ(g_ev[idx].codepoint, cp);
        KT_CHECK_EQ(g_ev[idx].mods, mods);
    }
}

/* After whatever happened: the parser must decode a plain 'x' as a plain 'x'. */
static void expect_recovered(void)
{
    int before = g_n;
    long got = FEED("x");
    KT_CHECK_EQ(got, 1);
    KT_CHECK_EQ(g_n, before + 1);
    expect_key(before, KUCHI_KEY_CHAR, 'x', 0);
    KT_CHECK(!kuchi_input_pending(&g_p));
}

/* ---- 1. the cap, at every length ---- */

static void test_csi_cap_every_length(void)
{
    unsigned char buf[KUCHI_INPUT_MAX_SEQ + 64];
    unsigned len;

    for (len = 0; len <= KUCHI_INPUT_MAX_SEQ + 40; len++) {
        size_t n = 0;
        unsigned i;
        buf[n++] = 0x1B;
        buf[n++] = '[';
        for (i = 0; i < len; i++) {
            buf[n++] = '1';
        }
        buf[n++] = 'A';

        reset();
        feed(buf, n);
        if (len <= KUCHI_INPUT_MAX_SEQ) {
            /* up to the cap: decoded (parameter 0 is the huge clamped number, final 'A' = Up) */
            KT_CHECK_EQ(g_n, 1);
            if (g_n == 1) {
                KT_CHECK_EQ(g_ev[0].key, KUCHI_KEY_UP);
            }
        } else {
            KT_CHECK_EQ(g_n, 0); /* one byte over the cap: skipped to the final byte */
        }
        KT_CHECK(!kuchi_input_pending(&g_p));
        expect_recovered();
    }
}

/* ---- 2. every flavour of byte that is stored ---- */

static void test_overlong_every_parameter_byte_class(void)
{
    static const unsigned char fills[] = { '0', '9', ';', ':', '<', '=', '>', '?', ' ', '!', '/' };
    static const unsigned char finals[] = { 'A', '~', 'Z', 'u', 'm', 'M', '@' };
    unsigned char buf[KUCHI_INPUT_MAX_SEQ + 16];
    size_t f, e;

    for (f = 0; f < sizeof fills; f++) {
        for (e = 0; e < sizeof finals; e++) {
            size_t n = 0;
            unsigned i;
            buf[n++] = 0x1B;
            buf[n++] = '[';
            for (i = 0; i < KUCHI_INPUT_MAX_SEQ + 1; i++) {
                buf[n++] = fills[f];
            }
            buf[n++] = finals[e];
            reset();
            feed(buf, n);
            KT_CHECK_EQ(g_n, 0);
            KT_CHECK(!kuchi_input_pending(&g_p));
            expect_recovered();
        }
    }
}

/* ---- 3. what ends a discarded sequence ---- */

static void test_overlong_then_esc_restarts(void)
{
    unsigned char over[KUCHI_INPUT_MAX_SEQ + 8];
    size_t n = 0, i;

    over[n++] = 0x1B;
    over[n++] = '[';
    for (i = 0; i < KUCHI_INPUT_MAX_SEQ + 4; i++) {
        over[n++] = '7';
    }

    reset(); /* a new ESC [ A inside the discarded run is honoured */
    feed(over, n);
    FEED("\x1b[A");
    KT_CHECK_EQ(g_n, 1);
    expect_key(0, KUCHI_KEY_UP, 0, 0);

    reset(); /* ESC + letter: Alt+letter */
    feed(over, n);
    FEED("\x1b" "k");
    KT_CHECK_EQ(g_n, 1);
    expect_key(0, KUCHI_KEY_CHAR, 'k', KUCHI_MOD_ALT);

    reset(); /* a control byte ends the discard and is handled as itself */
    feed(over, n);
    FEED("\x01");
    KT_CHECK_EQ(g_n, 1);
    expect_key(0, KUCHI_KEY_CHAR, 'a', KUCHI_MOD_CTRL);
    expect_recovered();

    reset(); /* a high byte ends the discard too, and starts UTF-8 */
    feed(over, n);
    FEED("\xc3\xa9");
    KT_CHECK_EQ(g_n, 1);
    expect_key(0, KUCHI_KEY_CHAR, 0xE9, 0);
}

static void test_overlong_without_final_is_resolved_by_flush(void)
{
    unsigned char over[KUCHI_INPUT_MAX_SEQ * 3];
    size_t n = 0, i;

    over[n++] = 0x1B;
    over[n++] = '[';
    for (i = 0; i < KUCHI_INPUT_MAX_SEQ * 2; i++) {
        over[n++] = '5';
    }
    reset();
    feed(over, n);
    KT_CHECK_EQ(g_n, 0);
    KT_CHECK(kuchi_input_pending(&g_p)); /* still skipping: the escape timeout has to resolve it */
    KT_CHECK_EQ(flush(), 0);              /* dropped, nothing reported */
    KT_CHECK_EQ(g_n, 0);
    FEED("\x1b[B"); /* the next sequence is not swallowed by the old discard */
    KT_CHECK_EQ(g_n, 1);
    expect_key(0, KUCHI_KEY_DOWN, 0, 0);
}

/* ---- 4. floods ---- */

static void test_esc_storm_bounded(void)
{
    long i;
    long events = 0;

    reset();
    for (i = 0; i < 1000000L; i++) {
        events += feed("\x1b", 1);
        if ((i & 0xFFFF) == 0) {
            KT_CHECK(g_p.seq_len == 0);
        }
    }
    KT_CHECK_EQ(events, 999999); /* each ESC after the first reports the previous one as Esc */
    KT_CHECK(kuchi_input_pending(&g_p));
    KT_CHECK_EQ(flush(), 1);
    expect_key(0, KUCHI_KEY_ESC, 0, 0);
}

static void test_esc_storm_then_sequence(void)
{
    long i;

    reset();
    for (i = 0; i < 500; i++) {
        feed("\x1b", 1);
    }
    FEED("[A");
    KT_CHECK_EQ(g_n, 500); /* 499 Esc keys, then the last ESC starts "ESC [ A" = Up */
    expect_key(0, KUCHI_KEY_ESC, 0, 0);
    expect_key(498, KUCHI_KEY_ESC, 0, 0);
    expect_key(499, KUCHI_KEY_UP, 0, 0);
}

static void test_one_mebibyte_of_parameters_is_one_discard(void)
{
    long i;

    reset();
    FEED("\x1b[");
    for (i = 0; i < (1L << 20); i++) {
        feed(";", 1);
    }
    KT_CHECK_EQ(g_n, 0);
    KT_CHECK(g_p.seq_len <= KUCHI_INPUT_MAX_SEQ);
    FEED("~");
    KT_CHECK_EQ(g_n, 0);
    KT_CHECK(!kuchi_input_pending(&g_p));
    expect_recovered();
}

static void test_utf8_floods(void)
{
    long i;
    long events = 0;

    reset(); /* a million stray continuation bytes: one U+FFFD each, no state */
    for (i = 0; i < 1000000L; i++) {
        events += feed("\x80", 1);
    }
    KT_CHECK_EQ(events, 1000000);
    KT_CHECK(!kuchi_input_pending(&g_p));

    reset(); /* a run of 4-byte lead bytes: each truncates the previous one */
    events = 0;
    for (i = 0; i < 100000L; i++) {
        events += feed("\xf0", 1);
    }
    KT_CHECK_EQ(events, 99999);
    KT_CHECK(kuchi_input_pending(&g_p));
    KT_CHECK_EQ(flush(), 1);
    expect_key(0, KUCHI_KEY_CHAR, 0xFFFD, 0);
}

/* ---- 5. parameter parsing limits ---- */

static void test_parameter_clamping_and_count(void)
{
    reset(); /* absurdly large numbers clamp to 65535: no overflow, modifiers stay in range */
    FEED("\x1b[99999999999999;99999999999999A"); /* 14 + 1 + 14 bytes: under the 32-byte cap */
    KT_CHECK_EQ(g_n, 1);
    expect_key(0, KUCHI_KEY_UP, 0, (65535u - 1u) & 7u);

    reset(); /* four parameters are the most that are parsed */
    FEED("\x1b[1;1;1;1A");
    KT_CHECK_EQ(g_n, 1);
    expect_key(0, KUCHI_KEY_UP, 0, 0);

    reset();
    FEED("\x1b[;;;A"); /* empty parameters count as 0 */
    KT_CHECK_EQ(g_n, 1);
    expect_key(0, KUCHI_KEY_UP, 0, 0);

    reset(); /* a fifth one drops the sequence */
    FEED("\x1b[1;1;1;1;1A");
    KT_CHECK_EQ(g_n, 0);
    expect_recovered();

    reset();
    FEED("\x1b[;;;;;;;;;;;;;;;;;;;;A");
    KT_CHECK_EQ(g_n, 0);
    expect_recovered();
}

/* ---- 6. truncation at every byte boundary ---- */

typedef struct {
    const char *bytes;
    size_t      len;
    KuchiKey    key;
    uint32_t    cp;
    unsigned    mods;
} Fixture;

#define FIX(lit, key, cp, mods) { (lit), sizeof(lit) - 1, (key), (cp), (mods) }

static const Fixture k_fixtures[] = {
    FIX("\x1b[A", KUCHI_KEY_UP, 0, 0),
    FIX("\x1b[B", KUCHI_KEY_DOWN, 0, 0),
    FIX("\x1b[H", KUCHI_KEY_HOME, 0, 0),
    FIX("\x1b[3~", KUCHI_KEY_DELETE, 0, 0),
    FIX("\x1b[15~", KUCHI_KEY_F5, 0, 0),
    FIX("\x1b[24~", KUCHI_KEY_F12, 0, 0),
    FIX("\x1b[1;5C", KUCHI_KEY_RIGHT, 0, KUCHI_MOD_CTRL),
    FIX("\x1b[1;7D", KUCHI_KEY_LEFT, 0, KUCHI_MOD_CTRL | KUCHI_MOD_ALT),
    FIX("\x1b[3;5~", KUCHI_KEY_DELETE, 0, KUCHI_MOD_CTRL),
    FIX("\x1b[Z", KUCHI_KEY_TAB, 0, KUCHI_MOD_SHIFT),
    FIX("\x1bOA", KUCHI_KEY_UP, 0, 0),
    FIX("\x1bOP", KUCHI_KEY_F1, 0, 0),
    FIX("\x1b" "x", KUCHI_KEY_CHAR, 'x', KUCHI_MOD_ALT),
    FIX("\x1b\x7f", KUCHI_KEY_BACKSPACE, 0, KUCHI_MOD_ALT),
    FIX("\xc3\xa9", KUCHI_KEY_CHAR, 0xE9, 0),
    FIX("\xe2\x82\xac", KUCHI_KEY_CHAR, 0x20AC, 0),
    FIX("\xf0\x9f\x98\x80", KUCHI_KEY_CHAR, 0x1F600, 0),
    FIX("\x1b\xc3\xa9", KUCHI_KEY_CHAR, 0xE9, KUCHI_MOD_ALT)
};
#define NFIX ((int)(sizeof k_fixtures / sizeof k_fixtures[0]))

static void test_fixtures_decode_whole(void)
{
    int i;
    for (i = 0; i < NFIX; i++) {
        const Fixture *f = &k_fixtures[i];
        reset();
        feed(f->bytes, f->len);
        KT_CHECK_EQ(g_n, 1);
        expect_key(0, f->key, f->cp, f->mods);
        KT_CHECK(!kuchi_input_pending(&g_p));
    }
}

static void test_truncation_at_every_boundary(void)
{
    int i;
    for (i = 0; i < NFIX; i++) {
        const Fixture *f = &k_fixtures[i];
        size_t k;
        for (k = 0; k < f->len; k++) { /* prefix of k bytes, k < len: the sequence is cut */
            int j;
            reset();
            feed(f->bytes, k);
            flush(); /* the escape timeout fires; no input arrives any more */
            for (j = 0; j < g_n; j++) {
                /* a cut sequence is never reported as the complete one */
                KT_CHECK(!(g_ev[j].key == f->key && g_ev[j].codepoint == f->cp &&
                           g_ev[j].mods == f->mods));
            }
            KT_CHECK(kuchi_input_state_valid(&g_p));
            expect_recovered();
        }
    }
}

static void test_truncation_then_full_sequence(void)
{
    int i;
    for (i = 0; i < NFIX; i++) {
        const Fixture *f = &k_fixtures[i];
        size_t k;
        for (k = 1; k < f->len; k++) {
            reset();
            feed(f->bytes, k);
            flush();
            g_n = 0; /* ignore whatever the cut produced */
            feed(f->bytes, f->len);
            KT_CHECK_EQ(g_n, 1); /* after the timeout the full sequence decodes normally */
            expect_key(0, f->key, f->cp, f->mods);
        }
    }
}

static void test_truncation_without_flush_then_new_input(void)
{
    int i;
    for (i = 0; i < NFIX; i++) {
        const Fixture *f = &k_fixtures[i];
        size_t k;
        for (k = 1; k < f->len; k++) {
            /* cut, and NO timeout: the next sequence follows immediately. It must still be
             * decoded (the cut one is abandoned, reported or merged as documented) and the
             * parser must stay consistent. */
            reset();
            feed(f->bytes, k);
            feed("\x1b[A", 3);
            KT_CHECK(g_n >= 1);
            if (g_n >= 1) {
                KT_CHECK_EQ(g_ev[g_n - 1].key, KUCHI_KEY_UP);
            }
            KT_CHECK(kuchi_input_state_valid(&g_p));
        }
    }
}

/* ---- 7. state is small and constant ---- */

static void test_parser_state_is_small(void)
{
    KT_CHECK(sizeof(KuchiInputParser) <= 64);
    KT_CHECK(KUCHI_INPUT_MAX_SEQ >= 8 && KUCHI_INPUT_MAX_SEQ <= 256);
    KT_CHECK_EQ(KUCHI_INPUT_MAX_EVENTS, 2);
}

/* ---- 8. NULL / invalid arguments ---- */

static void test_null_arguments(void)
{
    KuchiEvent evs[KUCHI_INPUT_MAX_EVENTS];
    KuchiEvent e;

    kuchi_input_init(NULL); /* no crash */
    KT_CHECK_EQ(kuchi_input_feed(NULL, 'a', evs), 0);
    KT_CHECK_EQ(kuchi_input_flush(NULL, &e), 0);
    KT_CHECK_EQ(kuchi_input_pending(NULL), 0);
    KT_CHECK_EQ(kuchi_input_state_valid(NULL), 0);

    reset(); /* out == NULL: the byte is consumed and the state advances, nothing is reported */
    KT_CHECK_EQ(kuchi_input_feed(&g_p, 0x1B, NULL), 0);
    KT_CHECK(kuchi_input_pending(&g_p));
    KT_CHECK_EQ(kuchi_input_flush(&g_p, NULL), 0);
    KT_CHECK(!kuchi_input_pending(&g_p));
    KT_CHECK_EQ(kuchi_input_feed(&g_p, 'a', NULL), 0);
    KT_CHECK(kuchi_input_state_valid(&g_p));
    expect_recovered();
}

static void test_state_validity_detects_corruption(void)
{
    reset();
    KT_CHECK(kuchi_input_state_valid(&g_p));
    g_p.seq_len = KUCHI_INPUT_MAX_SEQ + 1;
    KT_CHECK(!kuchi_input_state_valid(&g_p));
    reset();
    g_p.state = 200;
    KT_CHECK(!kuchi_input_state_valid(&g_p));
    reset();
    g_p.seq[0] = 'A'; /* a final byte is never stored */
    g_p.seq_len = 1;
    KT_CHECK(!kuchi_input_state_valid(&g_p));
    reset();
    g_p.alt = 2;
    KT_CHECK(!kuchi_input_state_valid(&g_p));
}

int main(void)
{
    test_csi_cap_every_length();
    test_overlong_every_parameter_byte_class();
    test_overlong_then_esc_restarts();
    test_overlong_without_final_is_resolved_by_flush();
    test_esc_storm_bounded();
    test_esc_storm_then_sequence();
    test_one_mebibyte_of_parameters_is_one_discard();
    test_utf8_floods();
    test_parameter_clamping_and_count();
    test_fixtures_decode_whole();
    test_truncation_at_every_boundary();
    test_truncation_then_full_sequence();
    test_truncation_without_flush_then_new_input();
    test_parser_state_is_small();
    test_null_arguments();
    test_state_validity_detects_corruption();
    return kt_finish("test_input_limits");
}

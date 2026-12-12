/* Unit tests (label: unit): the input parser driven by byte fixtures. No tty needed. */
#include "kuchi_test.h"
#include "kuchi_input.h"

#include <string.h>

#define MAX_OUT 4096

typedef struct {
    KuchiEvent ev[MAX_OUT];
    int        n;
} Out;

static Out g_out;
static KuchiInputParser g_p;

static void reset(void)
{
    kuchi_input_init(&g_p);
    g_out.n = 0;
}

static void feed(const void *data, size_t len)
{
    const unsigned char *b = (const unsigned char *)data;
    size_t i;
    for (i = 0; i < len; i++) {
        KuchiEvent evs[KUCHI_INPUT_MAX_EVENTS];
        int n = kuchi_input_feed(&g_p, b[i], evs);
        int k;
        KT_CHECK(n >= 0 && n <= KUCHI_INPUT_MAX_EVENTS);
        for (k = 0; k < n && g_out.n < MAX_OUT; k++) {
            g_out.ev[g_out.n++] = evs[k];
        }
    }
}

static void flush(void)
{
    KuchiEvent e;
    if (kuchi_input_flush(&g_p, &e) > 0 && g_out.n < MAX_OUT) {
        g_out.ev[g_out.n++] = e;
    }
}

#define FEED(lit) feed((lit), sizeof(lit) - 1)

static void expect_key(int idx, KuchiKey key, uint32_t cp, unsigned mods)
{
    KT_CHECK(idx < g_out.n);
    if (idx < g_out.n) {
        const KuchiEvent *e = &g_out.ev[idx];
        KT_CHECK_EQ(e->type, KUCHI_EVENT_KEY);
        KT_CHECK_EQ(e->key, key);
        KT_CHECK_EQ(e->codepoint, cp);
        KT_CHECK_EQ(e->mods, mods);
    }
}

static void test_printable(void)
{
    reset();
    FEED("aZ ~");
    KT_CHECK_EQ(g_out.n, 4);
    expect_key(0, KUCHI_KEY_CHAR, 'a', 0);
    expect_key(1, KUCHI_KEY_CHAR, 'Z', 0);
    expect_key(2, KUCHI_KEY_CHAR, ' ', 0);
    expect_key(3, KUCHI_KEY_CHAR, '~', 0);
    KT_CHECK(!kuchi_input_pending(&g_p));
}

static void test_simple_keys(void)
{
    reset();
    FEED("\r\n\t\x7f\x08");
    KT_CHECK_EQ(g_out.n, 5);
    expect_key(0, KUCHI_KEY_ENTER, 0, 0);
    expect_key(1, KUCHI_KEY_ENTER, 0, 0);
    expect_key(2, KUCHI_KEY_TAB, 0, 0);
    expect_key(3, KUCHI_KEY_BACKSPACE, 0, 0);
    expect_key(4, KUCHI_KEY_BACKSPACE, 0, 0);
}

static void test_ctrl_keys(void)
{
    reset();
    FEED("\x03\x01\x1a\x1c\x1f");
    KT_CHECK_EQ(g_out.n, 5);
    expect_key(0, KUCHI_KEY_CHAR, 'c', KUCHI_MOD_CTRL); /* Ctrl+C is a key, not a signal */
    expect_key(1, KUCHI_KEY_CHAR, 'a', KUCHI_MOD_CTRL);
    expect_key(2, KUCHI_KEY_CHAR, 'z', KUCHI_MOD_CTRL);
    expect_key(3, KUCHI_KEY_CHAR, '\\', KUCHI_MOD_CTRL);
    expect_key(4, KUCHI_KEY_CHAR, '_', KUCHI_MOD_CTRL);
    reset();
    feed("\x00", 1);
    KT_CHECK_EQ(g_out.n, 1);
    expect_key(0, KUCHI_KEY_CHAR, ' ', KUCHI_MOD_CTRL);
}

static void test_esc_alone_vs_sequence(void)
{
    reset();
    FEED("\x1b");
    KT_CHECK_EQ(g_out.n, 0);
    KT_CHECK(kuchi_input_pending(&g_p)); /* undecided until the timeout */
    flush();
    KT_CHECK_EQ(g_out.n, 1);
    expect_key(0, KUCHI_KEY_ESC, 0, 0);
    KT_CHECK(!kuchi_input_pending(&g_p));

    reset();
    FEED("\x1b[A");
    KT_CHECK_EQ(g_out.n, 1);
    expect_key(0, KUCHI_KEY_UP, 0, 0);
    KT_CHECK(!kuchi_input_pending(&g_p));

    /* flush with nothing pending does nothing */
    flush();
    KT_CHECK_EQ(g_out.n, 1);
}

static void test_arrows(void)
{
    reset();
    FEED("\x1b[A\x1b[B\x1b[C\x1b[D");
    KT_CHECK_EQ(g_out.n, 4);
    expect_key(0, KUCHI_KEY_UP, 0, 0);
    expect_key(1, KUCHI_KEY_DOWN, 0, 0);
    expect_key(2, KUCHI_KEY_RIGHT, 0, 0);
    expect_key(3, KUCHI_KEY_LEFT, 0, 0);

    reset(); /* application cursor mode (SS3) */
    FEED("\x1bOA\x1bOB\x1bOC\x1bOD");
    KT_CHECK_EQ(g_out.n, 4);
    expect_key(0, KUCHI_KEY_UP, 0, 0);
    expect_key(1, KUCHI_KEY_DOWN, 0, 0);
    expect_key(2, KUCHI_KEY_RIGHT, 0, 0);
    expect_key(3, KUCHI_KEY_LEFT, 0, 0);
}

static void test_navigation_and_function_keys(void)
{
    reset();
    FEED("\x1b[H\x1b[F\x1b[1~\x1b[4~\x1b[7~\x1b[8~\x1bOH\x1bOF");
    KT_CHECK_EQ(g_out.n, 8);
    expect_key(0, KUCHI_KEY_HOME, 0, 0);
    expect_key(1, KUCHI_KEY_END, 0, 0);
    expect_key(2, KUCHI_KEY_HOME, 0, 0);
    expect_key(3, KUCHI_KEY_END, 0, 0);
    expect_key(4, KUCHI_KEY_HOME, 0, 0);
    expect_key(5, KUCHI_KEY_END, 0, 0);
    expect_key(6, KUCHI_KEY_HOME, 0, 0);
    expect_key(7, KUCHI_KEY_END, 0, 0);

    reset();
    FEED("\x1b[2~\x1b[3~\x1b[5~\x1b[6~");
    KT_CHECK_EQ(g_out.n, 4);
    expect_key(0, KUCHI_KEY_INSERT, 0, 0);
    expect_key(1, KUCHI_KEY_DELETE, 0, 0);
    expect_key(2, KUCHI_KEY_PAGE_UP, 0, 0);
    expect_key(3, KUCHI_KEY_PAGE_DOWN, 0, 0);

    reset();
    FEED("\x1bOP\x1bOQ\x1bOR\x1bOS\x1b[11~\x1b[15~\x1b[17~\x1b[21~\x1b[23~\x1b[24~");
    KT_CHECK_EQ(g_out.n, 10);
    expect_key(0, KUCHI_KEY_F1, 0, 0);
    expect_key(1, KUCHI_KEY_F2, 0, 0);
    expect_key(2, KUCHI_KEY_F3, 0, 0);
    expect_key(3, KUCHI_KEY_F4, 0, 0);
    expect_key(4, KUCHI_KEY_F1, 0, 0);
    expect_key(5, KUCHI_KEY_F5, 0, 0);
    expect_key(6, KUCHI_KEY_F6, 0, 0);
    expect_key(7, KUCHI_KEY_F10, 0, 0);
    expect_key(8, KUCHI_KEY_F11, 0, 0);
    expect_key(9, KUCHI_KEY_F12, 0, 0);
}

static void test_modifiers(void)
{
    reset();
    FEED("\x1b[1;5C\x1b[1;2A\x1b[3;5~\x1b[1;7D\x1b[Z");
    KT_CHECK_EQ(g_out.n, 5);
    expect_key(0, KUCHI_KEY_RIGHT, 0, KUCHI_MOD_CTRL);
    expect_key(1, KUCHI_KEY_UP, 0, KUCHI_MOD_SHIFT);
    expect_key(2, KUCHI_KEY_DELETE, 0, KUCHI_MOD_CTRL);
    expect_key(3, KUCHI_KEY_LEFT, 0, KUCHI_MOD_CTRL | KUCHI_MOD_ALT);
    expect_key(4, KUCHI_KEY_TAB, 0, KUCHI_MOD_SHIFT);
}

static void test_alt_prefix(void)
{
    reset();
    FEED("\x1b" "x\x1b\x7f\x1b\r");
    KT_CHECK_EQ(g_out.n, 3);
    expect_key(0, KUCHI_KEY_CHAR, 'x', KUCHI_MOD_ALT);
    expect_key(1, KUCHI_KEY_BACKSPACE, 0, KUCHI_MOD_ALT);
    expect_key(2, KUCHI_KEY_ENTER, 0, KUCHI_MOD_ALT);

    reset(); /* Alt+[ and Alt+O only resolve on the timeout */
    FEED("\x1b[");
    KT_CHECK_EQ(g_out.n, 0);
    flush();
    expect_key(0, KUCHI_KEY_CHAR, '[', KUCHI_MOD_ALT);
    reset();
    FEED("\x1bO");
    flush();
    expect_key(0, KUCHI_KEY_CHAR, 'O', KUCHI_MOD_ALT);

    reset(); /* ESC ESC: first is a plain Esc, second stays pending */
    FEED("\x1b\x1b");
    KT_CHECK_EQ(g_out.n, 1);
    expect_key(0, KUCHI_KEY_ESC, 0, 0);
    flush();
    KT_CHECK_EQ(g_out.n, 2);
    expect_key(1, KUCHI_KEY_ESC, 0, 0);
}

static void test_utf8(void)
{
    reset();
    FEED("\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80");
    KT_CHECK_EQ(g_out.n, 3);
    expect_key(0, KUCHI_KEY_CHAR, 0xE9, 0);
    expect_key(1, KUCHI_KEY_CHAR, 0x20AC, 0);
    expect_key(2, KUCHI_KEY_CHAR, 0x1F600, 0);

    reset(); /* Alt + multibyte */
    FEED("\x1b\xc3\xa9");
    KT_CHECK_EQ(g_out.n, 1);
    expect_key(0, KUCHI_KEY_CHAR, 0xE9, KUCHI_MOD_ALT);
}

static void test_utf8_invalid(void)
{
    reset();
    FEED("\x80");                 /* lone continuation */
    FEED("\xc0\x80");             /* overlong 2-byte: C0 is never valid */
    FEED("\xe0\x80\x80");         /* overlong 3-byte */
    FEED("\xed\xa0\x80");         /* UTF-16 surrogate */
    FEED("\xf4\x90\x80\x80");     /* > U+10FFFF */
    FEED("\xf5");                 /* invalid lead */
    KT_CHECK_EQ(g_out.n, 7);
    {
        int i;
        for (i = 0; i < g_out.n; i++) {
            expect_key(i, KUCHI_KEY_CHAR, 0xFFFD, 0);
        }
    }

    reset(); /* truncated sequence followed by ASCII: both are reported, in order */
    FEED("\xe2\x82" "a");
    KT_CHECK_EQ(g_out.n, 2);
    expect_key(0, KUCHI_KEY_CHAR, 0xFFFD, 0);
    expect_key(1, KUCHI_KEY_CHAR, 'a', 0);

    reset(); /* truncated sequence followed by ESC: the ESC is still honoured */
    FEED("\xe2\x82\x1b[A");
    KT_CHECK_EQ(g_out.n, 2);
    expect_key(0, KUCHI_KEY_CHAR, 0xFFFD, 0);
    expect_key(1, KUCHI_KEY_UP, 0, 0);

    reset(); /* incomplete UTF-8 at timeout */
    FEED("\xe2\x82");
    KT_CHECK(kuchi_input_pending(&g_p));
    flush();
    KT_CHECK_EQ(g_out.n, 1);
    expect_key(0, KUCHI_KEY_CHAR, 0xFFFD, 0);
}

static void test_split_reads(void)
{
    static const unsigned char seq[] = {0x1b, '[', '1', ';', '5', 'C'};
    size_t i;

    reset();
    for (i = 0; i < sizeof seq; i++) {
        feed(&seq[i], 1);
        if (i + 1 < sizeof seq) {
            KT_CHECK_EQ(g_out.n, 0);
            KT_CHECK(kuchi_input_pending(&g_p));
        }
    }
    KT_CHECK_EQ(g_out.n, 1);
    expect_key(0, KUCHI_KEY_RIGHT, 0, KUCHI_MOD_CTRL);
    KT_CHECK(!kuchi_input_pending(&g_p));

    reset(); /* UTF-8 split byte by byte */
    feed("\xe2", 1);
    feed("\x82", 1);
    KT_CHECK_EQ(g_out.n, 0);
    feed("\xac", 1);
    KT_CHECK_EQ(g_out.n, 1);
    expect_key(0, KUCHI_KEY_CHAR, 0x20AC, 0);

    reset(); /* split between "ESC" and the rest */
    feed("\x1b", 1);
    feed("OA", 2);
    KT_CHECK_EQ(g_out.n, 1);
    expect_key(0, KUCHI_KEY_UP, 0, 0);
}

static void test_garbage_sequences(void)
{
    reset();
    FEED("\x1b[?25h");          /* private mode: unsupported, dropped */
    FEED("\x1b[99~");           /* unknown tilde code */
    FEED("\x1b[1;2;3;4;5;6A");  /* too many parameters */
    FEED("\x1b[<0;10;20M");     /* SGR mouse report: not supported in M0 */
    FEED("\x1b[ q");            /* intermediate byte */
    FEED("\x1bOz");             /* unknown SS3 */
    KT_CHECK_EQ(g_out.n, 0);
    KT_CHECK(!kuchi_input_pending(&g_p));
    FEED("k");                  /* parser still healthy */
    KT_CHECK_EQ(g_out.n, 1);
    expect_key(0, KUCHI_KEY_CHAR, 'k', 0);

    reset(); /* ESC inside a CSI restarts: ESC [ 1 ESC [ A -> Up */
    FEED("\x1b[1\x1b[A");
    KT_CHECK_EQ(g_out.n, 1);
    expect_key(0, KUCHI_KEY_UP, 0, 0);

    reset(); /* control byte inside CSI abandons it and is handled normally */
    FEED("\x1b[1\x01");
    KT_CHECK_EQ(g_out.n, 1);
    expect_key(0, KUCHI_KEY_CHAR, 'a', KUCHI_MOD_CTRL);

    reset(); /* incomplete CSI parameters at timeout are dropped */
    FEED("\x1b[1");
    KT_CHECK(kuchi_input_pending(&g_p));
    flush();
    KT_CHECK_EQ(g_out.n, 0);
    KT_CHECK(!kuchi_input_pending(&g_p));
}

static void test_overlong_sequences(void)
{
    char buf[KUCHI_INPUT_MAX_SEQ + 8];
    size_t i;

    /* exactly at the cap: still accepted */
    memset(buf, '1', sizeof buf);
    buf[0] = 0x1b;
    buf[1] = '[';
    for (i = 2; i < 2 + KUCHI_INPUT_MAX_SEQ; i++) {
        buf[i] = '1';
    }
    buf[i++] = 'A';
    reset();
    feed(buf, i);
    KT_CHECK_EQ(g_out.n, 1);
    expect_key(0, KUCHI_KEY_UP, 0, 0);

    /* one over: skipped to the final byte, no event, parser recovers */
    buf[2 + KUCHI_INPUT_MAX_SEQ] = '1';
    buf[3 + KUCHI_INPUT_MAX_SEQ] = 'A';
    reset();
    feed(buf, 4 + KUCHI_INPUT_MAX_SEQ);
    KT_CHECK_EQ(g_out.n, 0);
    KT_CHECK(!kuchi_input_pending(&g_p));
    FEED("x");
    KT_CHECK_EQ(g_out.n, 1);
    expect_key(0, KUCHI_KEY_CHAR, 'x', 0);

    /* a huge run of digits never grows state and never produces events */
    reset();
    FEED("\x1b[");
    for (i = 0; i < 100000; i++) {
        feed("9", 1);
    }
    KT_CHECK_EQ(g_out.n, 0);
    KT_CHECK(g_p.seq_len <= KUCHI_INPUT_MAX_SEQ);
    FEED("~");
    KT_CHECK_EQ(g_out.n, 0);
    FEED("y");
    KT_CHECK_EQ(g_out.n, 1);
}

static void test_esc_storm(void)
{
    int i;
    reset();
    for (i = 0; i < 1000; i++) {
        feed("\x1b", 1);
    }
    KT_CHECK_EQ(g_out.n, 999); /* each ESC after the first reports the previous one */
    KT_CHECK(kuchi_input_pending(&g_p));
    flush();
    KT_CHECK_EQ(g_out.n, 1000);
    KT_CHECK(!kuchi_input_pending(&g_p));
}

/* Deterministic pseudo-random bytes: invariants must hold for any input. */
static void test_random_bytes(void)
{
    uint32_t x = 12345u;
    long i;
    long events = 0;

    reset();
    for (i = 0; i < 200000; i++) {
        unsigned char b;
        KuchiEvent evs[KUCHI_INPUT_MAX_EVENTS];
        int n;
        int k;

        x = x * 1664525u + 1013904223u;
        b = (unsigned char)(x >> 24);
        if ((x & 0x00F00000u) == 0) {
            b = 0x1b; /* make escapes common */
        }
        n = kuchi_input_feed(&g_p, b, evs);
        if (n < 0 || n > KUCHI_INPUT_MAX_EVENTS || g_p.seq_len > KUCHI_INPUT_MAX_SEQ) {
            KT_CHECK(0);
            return;
        }
        for (k = 0; k < n; k++) {
            if (evs[k].type != KUCHI_EVENT_KEY || evs[k].key == KUCHI_KEY_NONE ||
                (evs[k].key == KUCHI_KEY_CHAR &&
                 (evs[k].codepoint > 0x10FFFFu ||
                  (evs[k].codepoint >= 0xD800u && evs[k].codepoint <= 0xDFFFu)))) {
                KT_CHECK(0);
                return;
            }
        }
        events += n;
        if ((i % 1000) == 999) {
            KuchiEvent e;
            (void)kuchi_input_flush(&g_p, &e);
            KT_CHECK(!kuchi_input_pending(&g_p));
        }
    }
    KT_CHECK(events > 0);
}

int main(void)
{
    test_printable();
    test_simple_keys();
    test_ctrl_keys();
    test_esc_alone_vs_sequence();
    test_arrows();
    test_navigation_and_function_keys();
    test_modifiers();
    test_alt_prefix();
    test_utf8();
    test_utf8_invalid();
    test_split_reads();
    test_garbage_sequences();
    test_overlong_sequences();
    test_esc_storm();
    test_random_bytes();
    return kt_finish("test_input");
}

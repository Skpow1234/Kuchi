/*
 * Unit tests (label: unit): kuchi_poll() on a KuchiTerm that was never opened, driven through
 * the internal read / clock / size hooks (M2: input caps, hostile input, resize edge cases).
 * Scripted byte chunks, a fake clock, fake sizes: no terminal, no sleeping, deterministic.
 */
#include "kuchi_test.h"
#include "kuchi_internal.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

/* ---- the fake terminal ---- */

static unsigned char *g_script;     /* bytes the "terminal" will deliver */
static size_t         g_script_len;
static size_t         g_script_pos;
static size_t         g_chunk;      /* at most this many bytes per read (0 = as many as fit) */
static int64_t        g_clock;      /* fake monotonic clock, ms */
static int            g_step;       /* clock advance per delivered chunk, ms */
static int            g_reads;      /* number of kuchi_core_read calls */
static int            g_blocked;    /* a read with no data and timeout < 0 (would block forever) */
static int            g_fail_read;  /* the next read returns this (negative) value */
static size_t         g_over;       /* nonzero: report cap + g_over bytes (a broken backend) */
static int            g_size_ok;    /* fake query_size succeeds */
static int            g_cols, g_rows;
static int            g_raise_resize; /* a delivered chunk also sets t->resize_pending */
static size_t         g_max_chunk_seen;

static int fake_read(KuchiTerm *t, unsigned char *buf, size_t cap, int timeout_ms)
{
    size_t n, left;

    g_reads++;
    if (g_fail_read != 0) {
        int rc = g_fail_read;
        g_fail_read = 0;
        return rc;
    }
    if (g_over != 0) {
        return (int)(cap + g_over);
    }
    left = g_script_len - g_script_pos;
    if (left == 0) {
        if (timeout_ms < 0) {
            g_blocked = 1;
            return -1;
        }
        g_clock += timeout_ms; /* a real wait for new input that never comes */
        return 0;
    }
    if (timeout_ms >= 0 && g_step > timeout_ms) {
        g_clock += timeout_ms; /* the next chunk arrives after the caller stopped waiting */
        return 0;
    }
    n = left < cap ? left : cap;
    if (g_chunk != 0 && n > g_chunk) {
        n = g_chunk;
    }
    memcpy(buf, g_script + g_script_pos, n);
    g_script_pos += n;
    g_clock += g_step;
    if (n > g_max_chunk_seen) {
        g_max_chunk_seen = n;
    }
    if (g_raise_resize) {
        t->resize_pending = 1;
    }
    return (int)n;
}

static int64_t fake_now(void)
{
    return g_clock;
}

static int fake_size(int *cols, int *rows)
{
    if (!g_size_ok) {
        return -1;
    }
    *cols = g_cols;
    *rows = g_rows;
    return 0;
}

static KuchiTerm *make(const void *script, size_t len)
{
    KuchiIoHooks h;
    KuchiTerm *t = (KuchiTerm *)calloc(1, sizeof *t);

    free(g_script);
    g_script = NULL;
    if (len != 0) {
        g_script = (unsigned char *)malloc(len);
        memcpy(g_script, script, len);
    }
    g_script_len = len;
    g_script_pos = 0;
    g_chunk = 0;
    g_clock = 1000;
    g_step = 0;
    g_reads = 0;
    g_blocked = 0;
    g_fail_read = 0;
    g_over = 0;
    g_size_ok = 1;
    g_cols = 80;
    g_rows = 24;
    g_raise_resize = 0;
    g_max_chunk_seen = 0;

    memset(&h, 0, sizeof h);
    h.read = fake_read;
    h.now_ms = fake_now;
    h.query_size = fake_size;
    kuchi_core_set_io_hooks(&h);

    t->cols = 80;
    t->rows = 24;
    t->last_byte_ms = g_clock;
    kuchi_input_init(&t->parser);
    return t;
}

static void drop(KuchiTerm *t)
{
    kuchi_core_set_io_hooks(NULL);
    free(t->out);
    free(t);
    free(g_script);
    g_script = NULL;
}

#define MAKE_LIT(lit) make((lit), sizeof(lit) - 1)

static void expect_key(const KuchiEvent *e, KuchiKey key, uint32_t cp, unsigned mods)
{
    KT_CHECK_EQ(e->type, KUCHI_EVENT_KEY);
    KT_CHECK_EQ(e->key, key);
    KT_CHECK_EQ(e->codepoint, cp);
    KT_CHECK_EQ(e->mods, mods);
}

/* ---- basic flow ---- */

static void test_poll_decodes_scripted_keys(void)
{
    KuchiEvent e;
    KuchiTerm *t = MAKE_LIT("a\x1b[A\r");

    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 1);
    expect_key(&e, KUCHI_KEY_CHAR, 'a', 0);
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 1);
    expect_key(&e, KUCHI_KEY_UP, 0, 0);
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 1);
    expect_key(&e, KUCHI_KEY_ENTER, 0, 0);
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 0); /* nothing more: timeout */
    drop(t);
}

static void test_poll_chunking_does_not_change_events(void)
{
    static const char script[] = "ab\x1b[1;5C\xe2\x82\xac\x1bOP\x1b" "z\x7f";
    const size_t sizes[] = { 1, 2, 3, 5, 7, 64, 256 };
    KuchiEvent first[16];
    int nfirst = 0;
    size_t s;

    memset(first, 0, sizeof first);

    for (s = 0; s < sizeof sizes / sizeof sizes[0]; s++) {
        KuchiTerm *t = make(script, sizeof script - 1);
        KuchiEvent e;
        int n = 0;
        g_chunk = sizes[s];
        g_step = 1; /* the clock moves, but far less than the escape timeout per chunk */
        /* timeout > 0: a chunk that ends inside a sequence must not end the loop early */
        while (kuchi_poll(t, &e, 1000) == 1 && n < 16) {
            if (s == 0) {
                first[n] = e;
            } else if (n < nfirst) {
                KT_CHECK_EQ(e.key, first[n].key);
                KT_CHECK_EQ(e.codepoint, first[n].codepoint);
                KT_CHECK_EQ(e.mods, first[n].mods);
            }
            n++;
        }
        if (s == 0) {
            nfirst = n;
        }
        KT_CHECK_EQ(n, 7); /* a, b, Ctrl+Right, euro, F1, Alt+z, Backspace */
        KT_CHECK_EQ(n, nfirst);
        drop(t);
    }
}

static void test_poll_two_events_from_one_byte(void)
{
    KuchiEvent e;
    KuchiTerm *t = MAKE_LIT("\xe2\x82" "a"); /* truncated euro, then 'a' */

    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 1);
    expect_key(&e, KUCHI_KEY_CHAR, 0xFFFD, 0);
    KT_CHECK_EQ(t->has_queued, 1); /* the 'a' is queued behind it, not lost */
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 1);
    expect_key(&e, KUCHI_KEY_CHAR, 'a', 0);
    KT_CHECK_EQ(t->has_queued, 0);
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 0);
    drop(t);
}

/* ---- caps ---- */

static void test_poll_overlong_csi_across_read_boundaries(void)
{
    size_t len = 2 + 1000 + 1 + 1;
    unsigned char *buf = (unsigned char *)malloc(len);
    KuchiEvent e;
    KuchiTerm *t;

    buf[0] = 0x1B;
    buf[1] = '[';
    memset(buf + 2, '8', 1000);
    buf[2 + 1000] = '~';
    buf[3 + 1000] = 'x';
    t = make(buf, len);
    free(buf);
    g_chunk = 7; /* reads that cut the sequence at awkward places */
    KT_CHECK_EQ(kuchi_poll(t, &e, 1000), 1); /* the overlong sequence yields nothing; 'x' is next */
    expect_key(&e, KUCHI_KEY_CHAR, 'x', 0);
    KT_CHECK(g_reads > 100);
    KT_CHECK(t->parser.seq_len <= KUCHI_INPUT_MAX_SEQ);
    drop(t);
}

static void test_poll_rejects_backend_that_breaks_the_read_cap(void)
{
    KuchiEvent e;
    KuchiTerm *t = MAKE_LIT("a");

    g_over = 1; /* the backend claims one byte more than the buffer it was given */
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), KUCHI_ERR_IO);
    g_over = 4096;
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), KUCHI_ERR_IO);
    KT_CHECK_EQ(t->in_len, 0); /* nothing from the bad read was accepted */
    g_over = 0;
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 1); /* and the terminal is still usable */
    expect_key(&e, KUCHI_KEY_CHAR, 'a', 0);
    drop(t);
}

static void test_poll_read_size_never_exceeds_buffer(void)
{
    KuchiEvent e;
    size_t len = 100000;
    unsigned char *buf = (unsigned char *)malloc(len);
    long events = 0;
    KuchiTerm *t;

    memset(buf, 'p', len);
    t = make(buf, len);
    free(buf);
    while (kuchi_poll(t, &e, 0) == 1) {
        events++;
    }
    KT_CHECK_EQ(events, 100000);
    KT_CHECK(g_max_chunk_seen <= KUCHI_IN_BUF_SIZE);
    KT_CHECK(t->in_len <= sizeof t->in);
    drop(t);
}

static void test_poll_paste_storm_is_flat(void)
{
    const size_t len = (size_t)1 << 20; /* 1 MiB "pasted" in one go */
    unsigned char *buf = (unsigned char *)malloc(len);
    KuchiEvent e;
    long events = 0;
    size_t i;
    KuchiTerm *t;

    for (i = 0; i < len; i++) {
        buf[i] = (unsigned char)('a' + (i % 26));
    }
    t = make(buf, len);
    free(buf);
    while (kuchi_poll(t, &e, 0) == 1) {
        events++;
        KT_CHECK(e.key == KUCHI_KEY_CHAR);
    }
    KT_CHECK_EQ((long long)events, (long long)len); /* one event per byte, none lost or queued up */
    KT_CHECK(t->out == NULL);          /* polling never allocates */
    KT_CHECK_EQ(t->has_queued, 0);
    KT_CHECK(t->in_head == t->in_len); /* the 256-byte buffer is empty at the end */
    drop(t);
}

static void test_poll_event_flood_without_events_is_bounded_per_call(void)
{
    size_t len = (size_t)1 << 18;
    unsigned char *buf = (unsigned char *)malloc(len);
    KuchiEvent e;
    int calls = 0;
    KuchiTerm *t;

    buf[0] = 0x1B;
    buf[1] = '[';
    memset(buf + 2, '9', len - 3); /* one endless overlong CSI: never an event, never a final byte */
    buf[len - 1] = '~';
    t = make(buf, len);
    free(buf);
    for (;;) {
        int before = g_reads;
        int rc = kuchi_poll(t, &e, 0); /* "do not block": must return after at most one read */
        KT_CHECK_EQ(rc, 0);
        KT_CHECK(g_reads - before <= 1);
        calls++;
        if (g_script_pos == g_script_len || calls > 5000) {
            break;
        }
    }
    KT_CHECK(calls > 100 && calls <= 5000);
    KT_CHECK(t->parser.seq_len <= KUCHI_INPUT_MAX_SEQ);
    drop(t);
}

static void test_poll_timeout_is_honoured_under_a_flood(void)
{
    const size_t len = (size_t)1 << 20;
    unsigned char *buf = (unsigned char *)malloc(len);
    KuchiEvent e;
    int64_t t0;
    KuchiTerm *t;

    buf[0] = 0x1B;
    buf[1] = '[';
    memset(buf + 2, '3', len - 2);
    t = make(buf, len);
    free(buf);
    g_step = 10; /* every delivered chunk takes 10 ms of the fake clock */
    t0 = g_clock;
    KT_CHECK_EQ(kuchi_poll(t, &e, 50), 0); /* endless junk: gives up at the deadline */
    KT_CHECK(g_clock - t0 >= 50);
    KT_CHECK(g_clock - t0 <= 70);
    KT_CHECK(g_reads <= 8);
    drop(t);
}

/* ---- the escape timeout ---- */

static void test_poll_lone_esc_resolves_after_the_timeout(void)
{
    KuchiEvent e;
    KuchiTerm *t = MAKE_LIT("\x1b");
    int64_t t0 = g_clock;

    KT_CHECK_EQ(kuchi_poll(t, &e, 1000), 1);
    expect_key(&e, KUCHI_KEY_ESC, 0, 0);
    KT_CHECK(g_clock - t0 >= KUCHI_ESC_TIMEOUT_MS);
    KT_CHECK(g_clock - t0 < KUCHI_ESC_TIMEOUT_MS + 5);
    KT_CHECK(!kuchi_input_pending(&t->parser));
    drop(t);
}

static void test_poll_partial_csi_is_dropped_at_the_timeout(void)
{
    KuchiEvent e;
    KuchiTerm *t = MAKE_LIT("\x1b[1");

    KT_CHECK_EQ(kuchi_poll(t, &e, 200), 0); /* no event, and it returns */
    KT_CHECK(!kuchi_input_pending(&t->parser));
    KT_CHECK(!g_blocked);
    drop(t);
}

static void test_poll_esc_timeout_waits_while_bytes_keep_coming(void)
{
    KuchiEvent e;
    KuchiTerm *t = MAKE_LIT("\x1b[A");

    g_chunk = 1;
    g_step = 10; /* 10 ms between bytes: under the 25 ms silence limit */
    KT_CHECK_EQ(kuchi_poll(t, &e, 1000), 1);
    expect_key(&e, KUCHI_KEY_UP, 0, 0);
    drop(t);
}

static void test_poll_esc_split_by_a_long_pause_is_two_keys(void)
{
    KuchiEvent e;
    KuchiTerm *t = MAKE_LIT("\x1b[A");

    g_chunk = 1;
    g_step = KUCHI_ESC_TIMEOUT_MS + 5; /* longer than the silence limit between bytes */
    KT_CHECK_EQ(kuchi_poll(t, &e, 1000), 1);
    expect_key(&e, KUCHI_KEY_ESC, 0, 0); /* the ESC was resolved on its own */
    drop(t);
}

/* ---- resize ---- */

static void test_poll_resize_event_on_change(void)
{
    KuchiEvent e;
    int c = 0, r = 0;
    KuchiTerm *t = make("", 0);

    g_cols = 100;
    g_rows = 30;
    t->resize_pending = 1;
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 1);
    KT_CHECK_EQ(e.type, KUCHI_EVENT_RESIZE);
    KT_CHECK_EQ(e.cols, 100);
    KT_CHECK_EQ(e.rows, 30);
    kuchi_size(t, &c, &r);
    KT_CHECK_EQ(c, 100);
    KT_CHECK_EQ(r, 30);
    KT_CHECK_EQ(t->resize_pending, 0);
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 0);
    drop(t);
}

static void test_poll_resize_to_same_size_is_silent(void)
{
    KuchiEvent e;
    KuchiTerm *t = make("", 0);

    t->resize_pending = 1; /* SIGWINCH, but the size is the same */
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 0);
    KT_CHECK_EQ(t->resize_pending, 0);
    KT_CHECK_EQ(t->cols, 80);
    drop(t);
}

static void test_poll_resize_query_failure_keeps_old_size(void)
{
    KuchiEvent e;
    KuchiTerm *t = make("", 0);

    g_size_ok = 0;
    g_cols = 10;
    t->resize_pending = 1;
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 0);
    KT_CHECK_EQ(t->cols, 80);
    KT_CHECK_EQ(t->rows, 24);
    drop(t);
}

static void test_poll_resize_nonsense_sizes_are_ignored(void)
{
    KuchiEvent e;
    KuchiTerm *t = make("", 0);
    static const int bad[][2] = { {0, 0}, {0, 24}, {80, 0}, {-1, 24}, {80, -5}, {INT_MIN, INT_MIN} };
    size_t i;

    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        g_cols = bad[i][0];
        g_rows = bad[i][1];
        t->resize_pending = 1;
        KT_CHECK_EQ(kuchi_poll(t, &e, 0), 0);
        KT_CHECK_EQ(t->cols, 80);
        KT_CHECK_EQ(t->rows, 24);
    }
    drop(t);
}

static void test_poll_resize_extreme_sizes_are_reported(void)
{
    KuchiEvent e;
    KuchiTerm *t = make("", 0);
    static const int sz[][2] = { {1, 1}, {1, 500}, {65535, 65535}, {80, 24} };
    size_t i;

    for (i = 0; i < sizeof sz / sizeof sz[0]; i++) {
        g_cols = sz[i][0];
        g_rows = sz[i][1];
        t->resize_pending = 1;
        KT_CHECK_EQ(kuchi_poll(t, &e, 0), 1);
        KT_CHECK_EQ(e.type, KUCHI_EVENT_RESIZE);
        KT_CHECK_EQ(e.cols, sz[i][0]);
        KT_CHECK_EQ(e.rows, sz[i][1]);
    }
    drop(t);
}

static void test_poll_resize_storm_is_coalesced(void)
{
    KuchiEvent e;
    KuchiTerm *t = make("zzzzzzzzzz", 10);
    int resizes = 0;
    int keys = 0;

    g_raise_resize = 1; /* every delivered chunk also flags a resize; the size changes each time */
    g_chunk = 1;
    g_cols = 81;
    while (kuchi_poll(t, &e, 0) == 1) {
        if (e.type == KUCHI_EVENT_RESIZE) {
            resizes++;
            g_cols++; /* the window keeps being dragged */
        } else {
            keys++;
        }
    }
    KT_CHECK_EQ(keys, 10);
    KT_CHECK(resizes >= 1 && resizes <= 11); /* bounded: at most one per notification */
    drop(t);
}

static void test_poll_resize_is_reported_before_buffered_keys(void)
{
    KuchiEvent e;
    KuchiTerm *t = MAKE_LIT("ab");

    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 1); /* 'a' (buffer now holds 'b') */
    expect_key(&e, KUCHI_KEY_CHAR, 'a', 0);
    g_cols = 90;
    t->resize_pending = 1;
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 1);
    KT_CHECK_EQ(e.type, KUCHI_EVENT_RESIZE); /* order: resize first, the buffered key stays */
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 1);
    expect_key(&e, KUCHI_KEY_CHAR, 'b', 0);
    drop(t);
}

/* ---- errors and arguments ---- */

static void test_poll_read_error_is_reported(void)
{
    KuchiEvent e;
    KuchiTerm *t = MAKE_LIT("a");

    g_fail_read = -1;
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), KUCHI_ERR_IO);
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 1); /* transient: the next call works */
    expect_key(&e, KUCHI_KEY_CHAR, 'a', 0);
    drop(t);
}

static void test_poll_null_arguments(void)
{
    KuchiEvent e;
    KuchiTerm *t = MAKE_LIT("a");

    KT_CHECK_EQ(kuchi_poll(NULL, &e, 0), KUCHI_ERR_ARG);
    KT_CHECK_EQ(kuchi_poll(t, NULL, 0), KUCHI_ERR_ARG);
    KT_CHECK_EQ(kuchi_poll(NULL, NULL, 0), KUCHI_ERR_ARG);
    KT_CHECK_EQ(g_reads, 0); /* argument errors do no I/O */
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 1);
    drop(t);
}

static void test_poll_huge_timeout_does_not_overflow(void)
{
    KuchiEvent e;
    KuchiTerm *t = MAKE_LIT("q");

    KT_CHECK_EQ(kuchi_poll(t, &e, INT_MAX), 1);
    expect_key(&e, KUCHI_KEY_CHAR, 'q', 0);
    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 0);
    drop(t);
}

static void test_poll_zero_timeout_with_no_input_reads_once(void)
{
    KuchiEvent e;
    KuchiTerm *t = make("", 0);

    KT_CHECK_EQ(kuchi_poll(t, &e, 0), 0);
    KT_CHECK_EQ(g_reads, 1);
    KT_CHECK(!g_blocked);
    drop(t);
}

static void test_io_hooks_reset_restores_the_platform(void)
{
    int64_t a, b;
    KuchiIoHooks h;

    memset(&h, 0, sizeof h);
    h.now_ms = fake_now;
    g_clock = 12345;
    kuchi_core_set_io_hooks(&h);
    KT_CHECK_EQ(kuchi_core_now_ms(), 12345); /* hooked */
    kuchi_core_set_io_hooks(NULL);
    a = kuchi_core_now_ms(); /* the real monotonic clock again, never the fake one */
    b = kuchi_core_now_ms();
    KT_CHECK(a != 12345 || b != 12345);
    KT_CHECK(b >= a);
}

int main(void)
{
    test_poll_decodes_scripted_keys();
    test_poll_chunking_does_not_change_events();
    test_poll_two_events_from_one_byte();
    test_poll_overlong_csi_across_read_boundaries();
    test_poll_rejects_backend_that_breaks_the_read_cap();
    test_poll_read_size_never_exceeds_buffer();
    test_poll_paste_storm_is_flat();
    test_poll_event_flood_without_events_is_bounded_per_call();
    test_poll_timeout_is_honoured_under_a_flood();
    test_poll_lone_esc_resolves_after_the_timeout();
    test_poll_partial_csi_is_dropped_at_the_timeout();
    test_poll_esc_timeout_waits_while_bytes_keep_coming();
    test_poll_esc_split_by_a_long_pause_is_two_keys();
    test_poll_resize_event_on_change();
    test_poll_resize_to_same_size_is_silent();
    test_poll_resize_query_failure_keeps_old_size();
    test_poll_resize_nonsense_sizes_are_ignored();
    test_poll_resize_extreme_sizes_are_reported();
    test_poll_resize_storm_is_coalesced();
    test_poll_resize_is_reported_before_buffered_keys();
    test_poll_read_error_is_reported();
    test_poll_null_arguments();
    test_poll_huge_timeout_does_not_overflow();
    test_poll_zero_timeout_with_no_input_reads_once();
    test_io_hooks_reset_restores_the_platform();
    return kt_finish("test_poll");
}

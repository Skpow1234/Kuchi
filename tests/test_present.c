/*
 * Unit tests (label: unit): the 0.3.0 byte-level behavior of kuchi_cursor_show(),
 * kuchi_present() (with and without synchronized update) and kuchi_caps(). No terminal:
 * a KuchiTerm that was never opened (calloc'd, caps set by hand) is driven through the
 * core, and every byte the core would write is captured by the internal write hook.
 */
#include "kuchi_test.h"
#include "kuchi_internal.h"

#include <stdlib.h>
#include <string.h>

#define CAP_SIZE (1u << 20)

static char   g_cap[CAP_SIZE];
static size_t g_cap_len;
static int    g_writes;
static int    g_fail_with;        /* nonzero: the hook returns this error and writes nothing */
static KuchiTerm *g_watch;        /* if set, the hook records g_watch->in_sync at write time */
static int    g_in_sync_during;

static int capture(const char *buf, size_t len)
{
    g_writes++;
    if (g_watch != NULL) {
        g_in_sync_during = g_watch->in_sync;
    }
    if (g_fail_with != 0) {
        return g_fail_with;
    }
    if (g_cap_len + len > CAP_SIZE) {
        return KUCHI_ERR_NOMEM;
    }
    memcpy(g_cap + g_cap_len, buf, len);
    g_cap_len += len;
    return KUCHI_OK;
}

static void reset_capture(void)
{
    g_cap_len = 0;
    g_writes = 0;
    g_fail_with = 0;
    g_watch = NULL;
    g_in_sync_during = -1;
}

static KuchiTerm *fake_term(int sync)
{
    KuchiTerm *t = (KuchiTerm *)calloc(1, sizeof *t);
    if (t != NULL) {
        t->caps.color = KUCHI_COLOR_256;
        t->caps.sync_update = sync;
    }
    reset_capture();
    kuchi_core_set_write_hook(capture);
    return t;
}

static void drop_term(KuchiTerm *t)
{
    kuchi_core_set_write_hook(NULL);
    if (t != NULL) {
        free(t->out);
        free(t);
    }
}

static int captured_is(const char *s)
{
    return g_cap_len == strlen(s) && memcmp(g_cap, s, g_cap_len) == 0;
}

static int captured_contains(const char *s)
{
    const size_t n = strlen(s);
    size_t i;
    for (i = 0; i + n <= g_cap_len; i++) {
        if (memcmp(g_cap + i, s, n) == 0) {
            return 1;
        }
    }
    return 0;
}

/* ---- cursor show / hide ---- */

static void test_cursor_hide_and_show_bytes(void)
{
    KuchiTerm *t = fake_term(0);
    KT_CHECK_EQ(kuchi_cursor_show(t, 0), KUCHI_OK);
    KT_CHECK(captured_is("\x1b[?25l"));
    g_cap_len = 0;
    KT_CHECK_EQ(kuchi_cursor_show(t, 1), KUCHI_OK);
    KT_CHECK(captured_is("\x1b[?25h"));
    drop_term(t);
}

static void test_cursor_any_nonzero_is_visible(void)
{
    KuchiTerm *t = fake_term(0);
    KT_CHECK_EQ(kuchi_cursor_show(t, 7), KUCHI_OK);
    KT_CHECK(captured_is("\x1b[?25h"));
    g_cap_len = 0;
    KT_CHECK_EQ(kuchi_cursor_show(t, -1), KUCHI_OK);
    KT_CHECK(captured_is("\x1b[?25h"));
    drop_term(t);
}

static void test_cursor_null_term(void)
{
    reset_capture();
    kuchi_core_set_write_hook(capture);
    KT_CHECK_EQ(kuchi_cursor_show(NULL, 0), KUCHI_ERR_ARG);
    KT_CHECK_EQ(kuchi_cursor_show(NULL, 1), KUCHI_ERR_ARG);
    KT_CHECK_EQ(g_writes, 0); /* nothing is written for a bad argument */
    kuchi_core_set_write_hook(NULL);
}

static void test_cursor_repeated_calls_always_write(void)
{
    KuchiTerm *t = fake_term(0);
    int i;
    for (i = 0; i < 3; i++) {
        KT_CHECK_EQ(kuchi_cursor_show(t, 0), KUCHI_OK);
    }
    KT_CHECK_EQ(g_writes, 3); /* no state shortcut: the terminal may have changed under us */
    KT_CHECK_EQ(g_cap_len, 3 * strlen("\x1b[?25l"));
    drop_term(t);
}

static void test_cursor_write_error_propagates(void)
{
    KuchiTerm *t = fake_term(0);
    g_fail_with = KUCHI_ERR_IO;
    KT_CHECK_EQ(kuchi_cursor_show(t, 0), KUCHI_ERR_IO);
    KT_CHECK_EQ(kuchi_cursor_show(t, 1), KUCHI_ERR_IO);
    KT_CHECK_EQ(g_cap_len, 0);
    drop_term(t);
}

static void test_cursor_restore_sequences_show_the_cursor(void)
{
    /* The restore strings used by every exit path (close, atexit, signal handlers, console
     * control handler) must end up with a visible cursor, hidden or not. */
    const char *reset = KUCHI_SEQ_RESET;
    const char *alt = KUCHI_SEQ_RESTORE_ALT;
    size_t n = strlen(alt);
    KT_CHECK(strstr(reset, "\x1b[?25h") != NULL);
    KT_CHECK(strstr(alt, "\x1b[?1049l") != NULL);
    KT_CHECK(n >= 6 && strcmp(alt + n - 6, "\x1b[?25h") == 0); /* cursor shown after leaving alt */
    KT_CHECK(strstr(KUCHI_SEQ_RESET, "\x1b[?25l") == NULL);
}

static void test_cursor_independent_of_alt_screen(void)
{
    KuchiTerm *t = fake_term(1);
    KT_CHECK_EQ(kuchi_enter_alt(t), KUCHI_OK);
    KT_CHECK_EQ(kuchi_cursor_show(t, 0), KUCHI_OK);
    KT_CHECK_EQ(kuchi_enter_alt(t), KUCHI_OK); /* idempotent: no second write */
    KT_CHECK_EQ(g_writes, 2);
    KT_CHECK_EQ(kuchi_leave_alt(t), KUCHI_OK);
    KT_CHECK_EQ(g_writes, 3);
    KT_CHECK(!captured_contains("\x1b[?2026")); /* alt/cursor writes never carry sync markers */
    drop_term(t);
}

/* ---- present framing ---- */

static void test_present_without_sync_is_unchanged(void)
{
    KuchiTerm *t = fake_term(0);
    KT_CHECK_EQ(kuchi_present(t, "abc", 3), KUCHI_OK);
    KT_CHECK(captured_is("\x1b[Habc")); /* byte-identical to 0.1.0 / 0.2.0 */
    KT_CHECK_EQ(g_writes, 1);
    KT_CHECK_EQ(t->in_sync, 0);
    drop_term(t);
}

static void test_present_with_sync_wraps_in_one_write(void)
{
    KuchiTerm *t = fake_term(1);
    KT_CHECK_EQ(kuchi_present(t, "abc", 3), KUCHI_OK);
    KT_CHECK(captured_is("\x1b[?2026h\x1b[Habc\x1b[?2026l"));
    KT_CHECK_EQ(g_writes, 1); /* one write: the block cannot be split by Kuchi */
    drop_term(t);
}

static void test_present_in_sync_flag_lifecycle(void)
{
    KuchiTerm *t = fake_term(1);
    g_watch = t;
    KT_CHECK_EQ(kuchi_present(t, "x", 1), KUCHI_OK);
    KT_CHECK_EQ(g_in_sync_during, 1); /* set before the write, so a signal mid-write closes it */
    KT_CHECK_EQ(t->in_sync, 0);       /* cleared after a successful write */
    g_in_sync_during = -1;
    g_fail_with = KUCHI_ERR_IO;
    KT_CHECK_EQ(kuchi_present(t, "x", 1), KUCHI_ERR_IO);
    KT_CHECK_EQ(t->in_sync, 1);       /* failed write: stays set so that restore ends the block */
    g_fail_with = 0;
    KT_CHECK_EQ(kuchi_present(t, "y", 1), KUCHI_OK);
    KT_CHECK_EQ(t->in_sync, 0);
    drop_term(t);
}

static void test_present_no_sync_never_sets_flag(void)
{
    KuchiTerm *t = fake_term(0);
    g_watch = t;
    KT_CHECK_EQ(kuchi_present(t, "x", 1), KUCHI_OK);
    KT_CHECK_EQ(g_in_sync_during, 0);
    g_fail_with = KUCHI_ERR_IO;
    KT_CHECK_EQ(kuchi_present(t, "x", 1), KUCHI_ERR_IO);
    KT_CHECK_EQ(t->in_sync, 0);
    drop_term(t);
}

static void test_present_empty_frame(void)
{
    KuchiTerm *t = fake_term(1);
    KT_CHECK_EQ(kuchi_present(t, NULL, 0), KUCHI_OK);
    KT_CHECK(captured_is("\x1b[?2026h\x1b[H\x1b[?2026l"));
    t->caps.sync_update = 0;
    g_cap_len = 0;
    KT_CHECK_EQ(kuchi_present(t, "", 0), KUCHI_OK);
    KT_CHECK(captured_is("\x1b[H"));
    drop_term(t);
}

static void test_present_invalid_arguments(void)
{
    KuchiTerm *t = fake_term(1);
    KT_CHECK_EQ(kuchi_present(NULL, "x", 1), KUCHI_ERR_ARG);
    KT_CHECK_EQ(kuchi_present(t, NULL, 1), KUCHI_ERR_ARG);
    KT_CHECK_EQ(kuchi_present(t, "x", (size_t)-1), KUCHI_ERR_ARG);
    KT_CHECK_EQ(kuchi_present(t, "x", ((size_t)-1) / 2), KUCHI_ERR_ARG);
    KT_CHECK_EQ(g_writes, 0);
    KT_CHECK_EQ(t->in_sync, 0);
    drop_term(t);
}

static void test_present_large_and_binary_frame_verbatim(void)
{
    KuchiTerm *t = fake_term(1);
    enum { N = 200000 };
    char *frame = (char *)malloc(N);
    size_t i;
    const size_t head = strlen("\x1b[?2026h\x1b[H");
    const size_t tail = strlen("\x1b[?2026l");
    KT_CHECK(frame != NULL);
    if (frame == NULL) {
        drop_term(t);
        return;
    }
    for (i = 0; i < N; i++) {
        frame[i] = (char)(i % 251); /* includes NUL, ESC and the marker bytes: no parsing */
    }
    KT_CHECK_EQ(kuchi_present(t, frame, N), KUCHI_OK);
    KT_CHECK_EQ(g_cap_len, head + N + tail);
    KT_CHECK(memcmp(g_cap, "\x1b[?2026h\x1b[H", head) == 0);
    KT_CHECK(memcmp(g_cap + head, frame, N) == 0);
    KT_CHECK(memcmp(g_cap + head + N, "\x1b[?2026l", tail) == 0);
    KT_CHECK_EQ(g_writes, 1);
    free(frame);
    drop_term(t);
}

static void test_present_repeated_frames_do_not_nest(void)
{
    KuchiTerm *t = fake_term(1);
    int i, begins = 0, ends = 0;
    size_t p;
    for (i = 0; i < 4; i++) {
        KT_CHECK_EQ(kuchi_present(t, "f", 1), KUCHI_OK);
    }
    for (p = 0; p + 8 <= g_cap_len; p++) {
        if (memcmp(g_cap + p, "\x1b[?2026h", 8) == 0) {
            begins++;
            KT_CHECK_EQ(begins, ends + 1); /* strictly alternating: never nested */
        } else if (memcmp(g_cap + p, "\x1b[?2026l", 8) == 0) {
            ends++;
            KT_CHECK_EQ(ends, begins);
        }
    }
    KT_CHECK_EQ(begins, 4);
    KT_CHECK_EQ(ends, 4);
    drop_term(t);
}

static void test_present_follows_caps_toggle(void)
{
    /* The decision is per KuchiTerm (made at open): flipping it flips the framing. */
    KuchiTerm *t = fake_term(0);
    KT_CHECK_EQ(kuchi_present(t, "a", 1), KUCHI_OK);
    t->caps.sync_update = 1;
    KT_CHECK_EQ(kuchi_present(t, "b", 1), KUCHI_OK);
    KT_CHECK(g_cap_len == strlen("\x1b[Ha") + strlen("\x1b[?2026h\x1b[Hb\x1b[?2026l"));
    KT_CHECK(memcmp(g_cap, "\x1b[Ha\x1b[?2026h", 12) == 0);
    drop_term(t);
}

/* ---- kuchi_caps() ---- */

static void test_caps_query_fills_struct(void)
{
    KuchiTerm *t = fake_term(1);
    KuchiCaps c = {KUCHI_COLOR_NONE, 0};
    t->caps.color = KUCHI_COLOR_TRUE;
    KT_CHECK_EQ(kuchi_caps(t, &c), KUCHI_OK);
    KT_CHECK_EQ(c.color, KUCHI_COLOR_TRUE);
    KT_CHECK_EQ(c.sync_update, 1);
    KT_CHECK_EQ(kuchi_color_level(t), c.color); /* the two queries agree */
    drop_term(t);
}

static void test_caps_query_invalid_arguments(void)
{
    KuchiTerm *t = fake_term(1);
    KuchiCaps c = {KUCHI_COLOR_16, 42};
    KT_CHECK_EQ(kuchi_caps(NULL, &c), KUCHI_ERR_ARG);
    KT_CHECK_EQ(c.color, KUCHI_COLOR_16); /* untouched on error */
    KT_CHECK_EQ(c.sync_update, 42);
    KT_CHECK_EQ(kuchi_caps(t, NULL), KUCHI_ERR_ARG);
    KT_CHECK_EQ(kuchi_caps(NULL, NULL), KUCHI_ERR_ARG);
    drop_term(t);
}

static void test_caps_query_repeatable_and_const(void)
{
    KuchiTerm *t = fake_term(0);
    KuchiCaps a, b;
    const KuchiTerm *ct = t; /* the query takes a const handle and has no side effect */
    KT_CHECK_EQ(kuchi_caps(ct, &a), KUCHI_OK);
    KT_CHECK_EQ(kuchi_caps(ct, &b), KUCHI_OK);
    KT_CHECK(memcmp(&a, &b, sizeof a) == 0);
    KT_CHECK_EQ(g_writes, 0); /* never talks to the terminal */
    KT_CHECK_EQ(a.sync_update, 0);
    drop_term(t);
}

static void test_caps_color_level_zero_term(void)
{
    KuchiCaps c;
    KT_CHECK_EQ(kuchi_color_level(NULL), KUCHI_COLOR_NONE);
    memset(&c, 0, sizeof c);
    KT_CHECK_EQ(c.color, KUCHI_COLOR_NONE); /* a zeroed KuchiCaps means "nothing known" */
    KT_CHECK_EQ(c.sync_update, 0);
}

int main(void)
{
    test_cursor_hide_and_show_bytes();
    test_cursor_any_nonzero_is_visible();
    test_cursor_null_term();
    test_cursor_repeated_calls_always_write();
    test_cursor_write_error_propagates();
    test_cursor_restore_sequences_show_the_cursor();
    test_cursor_independent_of_alt_screen();

    test_present_without_sync_is_unchanged();
    test_present_with_sync_wraps_in_one_write();
    test_present_in_sync_flag_lifecycle();
    test_present_no_sync_never_sets_flag();
    test_present_empty_frame();
    test_present_invalid_arguments();
    test_present_large_and_binary_frame_verbatim();
    test_present_repeated_frames_do_not_nest();
    test_present_follows_caps_toggle();

    test_caps_query_fills_struct();
    test_caps_query_invalid_arguments();
    test_caps_query_repeatable_and_const();
    test_caps_color_level_zero_term();
    return kt_finish("test_present");
}

/*
 * Unit tests (label: unit): the restore string every exit path writes (M2: restore the
 * terminal on all exit paths). kuchi_restore_sequence() is a pure function of two flags
 * (alt screen active, synchronized-update block possibly open), shared by the POSIX and the
 * Windows backend, so it can be checked byte for byte without a terminal. The state flags it
 * reads are driven through the core with a capturing write hook.
 */
#include "kuchi_test.h"
#include "kuchi_internal.h"

#include <stdlib.h>
#include <string.h>

#define SYNC_END   "\x1b[?2026l"
#define RESET      "\x1b[0m\x1b[?25h"
#define ALT_LEAVE  "\x1b[?1049l"
#define SHOW       "\x1b[?25h"

static int    g_fail;      /* the write hook returns this when nonzero */
static int    g_writes;
static int    g_alt_at_write = -1;
static int    g_sync_at_write = -1;
static KuchiTerm *g_watch;

static int hook(const char *buf, size_t len)
{
    (void)buf;
    (void)len;
    g_writes++;
    if (g_watch != NULL) {
        g_alt_at_write = g_watch->alt_active;
        g_sync_at_write = g_watch->in_sync;
    }
    return g_fail;
}

static KuchiTerm *fake(int sync)
{
    KuchiTerm *t = (KuchiTerm *)calloc(1, sizeof *t);
    g_fail = 0;
    g_writes = 0;
    g_alt_at_write = -1;
    g_sync_at_write = -1;
    g_watch = t;
    if (t != NULL) {
        t->caps.sync_update = sync;
    }
    kuchi_core_set_write_hook(hook);
    return t;
}

static void drop(KuchiTerm *t)
{
    kuchi_core_set_write_hook(NULL);
    g_watch = NULL;
    if (t != NULL) {
        free(t->out);
        free(t);
    }
}

static KuchiTerm *state(int alt, int sync)
{
    KuchiTerm *t = (KuchiTerm *)calloc(1, sizeof *t);
    if (t != NULL) {
        t->alt_active = alt;
        t->in_sync = sync;
    }
    return t;
}

static int is(const char *buf, size_t n, const char *want)
{
    return n == strlen(want) && memcmp(buf, want, n) == 0;
}

static int contains(const char *buf, size_t n, const char *needle)
{
    const size_t m = strlen(needle);
    size_t i;
    for (i = 0; i + m <= n; i++) {
        if (memcmp(buf + i, needle, m) == 0) {
            return 1;
        }
    }
    return 0;
}

/* ---- exact bytes ---- */

static void test_restore_plain(void)
{
    char buf[KUCHI_RESTORE_MAX];
    KuchiTerm *t = state(0, 0);
    size_t n = kuchi_restore_sequence(t, buf, sizeof buf);
    KT_CHECK(is(buf, n, RESET)); /* reset attributes, cursor visible: nothing about screens */
    free(t);
}

static void test_restore_alt_screen(void)
{
    char buf[KUCHI_RESTORE_MAX];
    KuchiTerm *t = state(1, 0);
    size_t n = kuchi_restore_sequence(t, buf, sizeof buf);
    /* reset + cursor, leave the alt screen, cursor shown AGAIN after leaving it */
    KT_CHECK(is(buf, n, RESET ALT_LEAVE SHOW));
    free(t);
}

static void test_restore_sync_block_in_flight(void)
{
    char buf[KUCHI_RESTORE_MAX];
    KuchiTerm *t = state(0, 1);
    size_t n = kuchi_restore_sequence(t, buf, sizeof buf);
    KT_CHECK(is(buf, n, SYNC_END RESET)); /* the block is closed FIRST */
    free(t);
}

static void test_restore_alt_and_sync(void)
{
    char buf[KUCHI_RESTORE_MAX];
    KuchiTerm *t = state(1, 1);
    size_t n = kuchi_restore_sequence(t, buf, sizeof buf);
    KT_CHECK(is(buf, n, SYNC_END RESET ALT_LEAVE SHOW));
    KT_CHECK_EQ(n, KUCHI_RESTORE_MAX); /* the worst case is exactly what the buffers are sized for */
    free(t);
}

static void test_restore_without_a_terminal_state(void)
{
    char buf[KUCHI_RESTORE_MAX];
    size_t n = kuchi_restore_sequence(NULL, buf, sizeof buf);
    KT_CHECK(is(buf, n, RESET)); /* NULL: the minimum that is always safe */
}

/* ---- properties across all four states ---- */

static void test_restore_properties_for_every_state(void)
{
    int alt, sync;
    for (alt = 0; alt <= 1; alt++) {
        for (sync = 0; sync <= 1; sync++) {
            char buf[KUCHI_RESTORE_MAX];
            KuchiTerm *t = state(alt, sync);
            size_t n = kuchi_restore_sequence(t, buf, sizeof buf);
            KT_CHECK(n > 0 && n <= KUCHI_RESTORE_MAX);
            KT_CHECK_EQ(contains(buf, n, SYNC_END), sync);
            KT_CHECK_EQ(contains(buf, n, ALT_LEAVE), alt);
            KT_CHECK(contains(buf, n, SHOW)); /* the cursor is visible again in every case */
            KT_CHECK(n >= sizeof SHOW - 1 && memcmp(buf + n - (sizeof SHOW - 1), SHOW, sizeof SHOW - 1) == 0);
            if (sync) {
                KT_CHECK(memcmp(buf, SYNC_END, sizeof SYNC_END - 1) == 0);
            }
            free(t);
        }
    }
}

static void test_restore_any_nonzero_flag_counts(void)
{
    char buf[KUCHI_RESTORE_MAX];
    KuchiTerm *t = state(7, -3);
    size_t n = kuchi_restore_sequence(t, buf, sizeof buf);
    KT_CHECK(is(buf, n, SYNC_END RESET ALT_LEAVE SHOW));
    free(t);
}

/* ---- buffer limits ---- */

static void test_restore_small_buffers_are_refused(void)
{
    int alt, sync;
    for (alt = 0; alt <= 1; alt++) {
        for (sync = 0; sync <= 1; sync++) {
            char full[KUCHI_RESTORE_MAX];
            char buf[KUCHI_RESTORE_MAX + 8];
            KuchiTerm *t = state(alt, sync);
            size_t need = kuchi_restore_sequence(t, full, sizeof full);
            size_t cap;

            for (cap = 0; cap < need; cap++) {
                memset(buf, 0xAA, sizeof buf);
                KT_CHECK_EQ(kuchi_restore_sequence(t, buf, cap), 0);
                KT_CHECK((unsigned char)buf[0] == 0xAA); /* nothing written, not even partly */
            }
            memset(buf, 0xAA, sizeof buf);
            KT_CHECK_EQ(kuchi_restore_sequence(t, buf, need), need); /* exact fit works */
            KT_CHECK(memcmp(buf, full, need) == 0);
            KT_CHECK((unsigned char)buf[need] == 0xAA); /* and not a byte past it */
            free(t);
        }
    }
}

static void test_restore_null_buffer(void)
{
    KuchiTerm *t = state(1, 1);
    KT_CHECK_EQ(kuchi_restore_sequence(t, NULL, 100), 0);
    KT_CHECK_EQ(kuchi_restore_sequence(NULL, NULL, 0), 0);
    free(t);
}

static void test_restore_does_not_modify_state(void)
{
    char a[KUCHI_RESTORE_MAX], b[KUCHI_RESTORE_MAX];
    KuchiTerm *t = state(1, 1);
    size_t n1 = kuchi_restore_sequence(t, a, sizeof a);
    size_t n2 = kuchi_restore_sequence(t, b, sizeof b); /* calling twice gives the same answer */
    KT_CHECK_EQ(t->alt_active, 1);
    KT_CHECK_EQ(t->in_sync, 1);
    KT_CHECK_EQ(n1, n2);
    KT_CHECK(memcmp(a, b, n1) == 0);
    free(t);
}

/* ---- the flags the restore string depends on, as the core drives them ---- */

static void test_alt_flag_is_set_before_the_write(void)
{
    KuchiTerm *t = fake(0);
    char buf[KUCHI_RESTORE_MAX];
    size_t n;

    KT_CHECK_EQ(kuchi_enter_alt(t), KUCHI_OK);
    KT_CHECK_EQ(g_alt_at_write, 1); /* a signal during the write would already restore the screen */
    n = kuchi_restore_sequence(t, buf, sizeof buf);
    KT_CHECK(contains(buf, n, ALT_LEAVE));
    KT_CHECK_EQ(kuchi_leave_alt(t), KUCHI_OK);
    n = kuchi_restore_sequence(t, buf, sizeof buf);
    KT_CHECK(!contains(buf, n, ALT_LEAVE));
    drop(t);
}

static void test_failed_enter_alt_leaves_no_restore_debt(void)
{
    KuchiTerm *t = fake(0);
    char buf[KUCHI_RESTORE_MAX];
    size_t n;

    g_fail = KUCHI_ERR_IO;
    KT_CHECK_EQ(kuchi_enter_alt(t), KUCHI_ERR_IO);
    KT_CHECK_EQ(t->alt_active, 0);
    n = kuchi_restore_sequence(t, buf, sizeof buf);
    KT_CHECK(is(buf, n, RESET));
    drop(t);
}

static void test_failed_present_keeps_the_sync_debt(void)
{
    KuchiTerm *t = fake(1);
    char buf[KUCHI_RESTORE_MAX];
    size_t n;

    g_fail = KUCHI_ERR_IO;
    KT_CHECK_EQ(kuchi_present(t, "frame", 5), KUCHI_ERR_IO);
    KT_CHECK_EQ(g_sync_at_write, 1);
    n = kuchi_restore_sequence(t, buf, sizeof buf); /* the block may be open: restore must end it */
    KT_CHECK(memcmp(buf, SYNC_END, sizeof SYNC_END - 1) == 0);

    g_fail = KUCHI_OK;
    KT_CHECK_EQ(kuchi_present(t, "frame", 5), KUCHI_OK); /* a good frame clears it */
    KT_CHECK_EQ(t->in_sync, 0);
    n = kuchi_restore_sequence(t, buf, sizeof buf);
    KT_CHECK(is(buf, n, RESET));
    drop(t);
}

/* ---- closing ---- */

static void test_close_null_is_a_no_op(void)
{
    kuchi_close(NULL);
    kuchi_close(NULL);
    KT_CHECK(1);
}

static void test_close_of_a_never_opened_term_writes_nothing(void)
{
    KuchiTerm *t = fake(1);

    t->alt_active = 1; /* flags that WOULD make a live restore write something */
    t->in_sync = 1;
    g_watch = NULL;
    kuchi_close(t); /* frees t: no platform terminal is attached, so there is nothing to restore */
    KT_CHECK_EQ(g_writes, 0);
    kuchi_core_set_write_hook(NULL);
}

int main(void)
{
    test_restore_plain();
    test_restore_alt_screen();
    test_restore_sync_block_in_flight();
    test_restore_alt_and_sync();
    test_restore_without_a_terminal_state();
    test_restore_properties_for_every_state();
    test_restore_any_nonzero_flag_counts();
    test_restore_small_buffers_are_refused();
    test_restore_null_buffer();
    test_restore_does_not_modify_state();
    test_alt_flag_is_set_before_the_write();
    test_failed_enter_alt_leaves_no_restore_debt();
    test_failed_present_keeps_the_sync_debt();
    test_close_null_is_a_no_op();
    test_close_of_a_never_opened_term_writes_nothing();
    return kt_finish("test_restore");
}

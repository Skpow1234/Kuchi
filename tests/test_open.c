/*
 * Unit tests (label: unit) for kuchi_open_ex() and KUCHI_ERR_NO_TTY: option validation,
 * error mapping and "a failed open leaves nothing behind". No terminal is needed: the
 * POSIX controlling-terminal path is pointed at fixture paths through the internal
 * kuchi_plat_set_tty_path() seam, and the explicit-fd path is fed pipes, /dev/null and
 * closed descriptors. The success paths (a real tty) are covered by the pty integration
 * tests (test_pty_tty).
 */
#include "kuchi_test.h"
#include "kuchi_internal.h"

#include <string.h>

#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

/* A zero-initialised options struct with the given flags. */
static KuchiOpenOptions opts_with(unsigned flags, int in_fd, int out_fd)
{
    KuchiOpenOptions o;
    memset(&o, 0, sizeof o);
    o.flags = flags;
    o.in_fd = in_fd;
    o.out_fd = out_fd;
    return o;
}

/* ---- API shape: values and messages ---- */

static void test_error_codes_stable(void)
{
    /* v0.1.0 values must never change; the new code is appended. */
    KT_CHECK_EQ(KUCHI_OK, 0);
    KT_CHECK_EQ(KUCHI_ERR_ARG, -1);
    KT_CHECK_EQ(KUCHI_ERR_NOT_TTY, -2);
    KT_CHECK_EQ(KUCHI_ERR_NOMEM, -3);
    KT_CHECK_EQ(KUCHI_ERR_IO, -4);
    KT_CHECK_EQ(KUCHI_ERR_UNSUPPORTED, -5);
    KT_CHECK_EQ(KUCHI_ERR_STATE, -6);
    KT_CHECK_EQ(KUCHI_ERR_NO_TTY, -7);
    KT_CHECK(KUCHI_ERR_NO_TTY != KUCHI_ERR_NOT_TTY);
}

static void test_strerror_no_tty(void)
{
    const char *a = kuchi_strerror(KUCHI_ERR_NO_TTY);
    const char *b = kuchi_strerror(KUCHI_ERR_NOT_TTY);
    KT_CHECK(a != NULL && strstr(a, "controlling terminal") != NULL);
    KT_CHECK(b != NULL && strcmp(a, b) != 0);
    KT_CHECK(strstr(kuchi_strerror(-12345), "unknown") != NULL); /* still the fallback */
}

static void test_flag_values(void)
{
    KT_CHECK_EQ(KUCHI_OPEN_CONTROLLING_TTY, 1);
    KT_CHECK_EQ(KUCHI_OPEN_FDS, 2);
    KT_CHECK_EQ(KUCHI_OPEN_CONTROLLING_TTY & KUCHI_OPEN_FDS, 0);
}

/* ---- argument validation (no terminal involved, runs on every platform) ---- */

static void test_ex_null_out(void)
{
    KuchiOpenOptions o = opts_with(KUCHI_OPEN_CONTROLLING_TTY, 0, 0);
    KT_CHECK_EQ(kuchi_open_ex(NULL, &o), KUCHI_ERR_ARG);
    KT_CHECK_EQ(kuchi_open_ex(NULL, NULL), KUCHI_ERR_ARG);
}

static void test_ex_unknown_flags(void)
{
    KuchiTerm *t = (KuchiTerm *)1;
    KuchiOpenOptions o = opts_with(4u, 0, 0);
    KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_ARG);
    KT_CHECK(t == NULL); /* the out-parameter is always cleared */

    t = (KuchiTerm *)1;
    o = opts_with(0x80000000u, 0, 0);
    KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_ARG);
    KT_CHECK(t == NULL);

    t = (KuchiTerm *)1;
    o = opts_with(KUCHI_OPEN_FDS | 8u, 0, 1);
    KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_ARG);
    KT_CHECK(t == NULL);
}

static void test_ex_exclusive_flags(void)
{
    KuchiTerm *t = (KuchiTerm *)1;
    KuchiOpenOptions o = opts_with(KUCHI_OPEN_CONTROLLING_TTY | KUCHI_OPEN_FDS, 0, 1);
    KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_ARG);
    KT_CHECK(t == NULL);
}

static void test_ex_negative_fds(void)
{
    KuchiTerm *t = (KuchiTerm *)1;
    KuchiOpenOptions o = opts_with(KUCHI_OPEN_FDS, -1, 1);
    KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_ARG);
    KT_CHECK(t == NULL);
    o = opts_with(KUCHI_OPEN_FDS, 0, -1);
    KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_ARG);
    o = opts_with(KUCHI_OPEN_FDS, -7, -7);
    KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_ARG);
}

static void test_ex_default_matches_open(void)
{
    /* NULL options and flags == 0 mean "exactly kuchi_open()", whatever the environment. */
    KuchiTerm *a = NULL, *b = NULL, *c = NULL;
    KuchiOpenOptions o = opts_with(0u, -1, -1); /* fds are ignored without KUCHI_OPEN_FDS */
    int rc_open = kuchi_open(&a);
    if (rc_open == KUCHI_OK) {
        kuchi_close(a);
        printf("test_open: stdin/stdout is a terminal, skipping the default-equivalence check\n");
        return;
    }
    KT_CHECK_EQ(rc_open, KUCHI_ERR_NOT_TTY);
    KT_CHECK_EQ(kuchi_open_ex(&b, NULL), rc_open);
    KT_CHECK(b == NULL);
    KT_CHECK_EQ(kuchi_open_ex(&c, &o), rc_open);
    KT_CHECK(c == NULL);
}

#ifndef _WIN32

static int count_open_fds(void)
{
    int n = 0, fd;
    for (fd = 0; fd < 256; fd++) {
        if (fcntl(fd, F_GETFD) != -1) {
            n++;
        }
    }
    return n;
}

/* ---- KUCHI_OPEN_FDS error mapping ---- */

static void test_fds_not_tty(void)
{
    KuchiTerm *t = (KuchiTerm *)1;
    int p[2];
    int devnull = open("/dev/null", O_RDWR);
    KuchiOpenOptions o;

    KT_CHECK(pipe(p) == 0 && devnull >= 0);
    o = opts_with(KUCHI_OPEN_FDS, p[0], p[1]); /* pipes */
    KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_NOT_TTY);
    KT_CHECK(t == NULL);
    t = (KuchiTerm *)1;
    o = opts_with(KUCHI_OPEN_FDS, devnull, devnull); /* a character device that is no tty */
    KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_NOT_TTY);
    KT_CHECK(t == NULL);
    close(p[0]);
    close(p[1]);
    close(devnull);
}

static void test_fds_closed_descriptor(void)
{
    KuchiTerm *t = (KuchiTerm *)1;
    int p[2];
    KuchiOpenOptions o;
    KT_CHECK(pipe(p) == 0);
    close(p[0]);
    close(p[1]);
    o = opts_with(KUCHI_OPEN_FDS, p[0], p[1]); /* valid numbers, but not open */
    KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_NOT_TTY);
    KT_CHECK(t == NULL);
}

static void test_fds_one_side_not_tty(void)
{
    /* Both ends must be terminals: the same pipe fd on either side is rejected. */
    KuchiTerm *t = (KuchiTerm *)1;
    int p[2];
    KuchiOpenOptions o;
    KT_CHECK(pipe(p) == 0);
    o = opts_with(KUCHI_OPEN_FDS, p[0], p[0]);
    KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_NOT_TTY);
    o = opts_with(KUCHI_OPEN_FDS, p[1], p[1]);
    KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_NOT_TTY);
    close(p[0]);
    close(p[1]);
}

static void test_fds_caller_keeps_ownership(void)
{
    /* A failed open must neither close nor modify the caller's descriptors. */
    KuchiTerm *t = NULL;
    int p[2];
    int before = count_open_fds();
    int fl;
    KuchiOpenOptions o;
    KT_CHECK(pipe(p) == 0);
    fl = fcntl(p[0], F_GETFL);
    o = opts_with(KUCHI_OPEN_FDS, p[0], p[1]);
    KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_NOT_TTY);
    KT_CHECK(fcntl(p[0], F_GETFD) != -1 && fcntl(p[1], F_GETFD) != -1);
    KT_CHECK_EQ(fcntl(p[0], F_GETFL), fl);
    KT_CHECK_EQ(count_open_fds(), before + 2);
    close(p[0]);
    close(p[1]);
    KT_CHECK_EQ(count_open_fds(), before);
}

/* ---- KUCHI_OPEN_CONTROLLING_TTY error mapping (through the path seam) ---- */

static void test_ctty_missing_path(void)
{
    KuchiTerm *t = (KuchiTerm *)1;
    KuchiOpenOptions o = opts_with(KUCHI_OPEN_CONTROLLING_TTY, 0, 0);
    kuchi_plat_set_tty_path("/nonexistent-kuchi-test-device");
    KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_NO_TTY);
    KT_CHECK(t == NULL);
    kuchi_plat_set_tty_path(NULL);
}

static void test_ctty_not_a_tty_device(void)
{
    /* /dev/null opens fine but is not a terminal: NO_TTY, and the fd is closed again. */
    KuchiTerm *t = (KuchiTerm *)1;
    KuchiOpenOptions o = opts_with(KUCHI_OPEN_CONTROLLING_TTY, 0, 0);
    int before = count_open_fds();
    kuchi_plat_set_tty_path("/dev/null");
    KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_NO_TTY);
    KT_CHECK(t == NULL);
    KT_CHECK_EQ(count_open_fds(), before);
    kuchi_plat_set_tty_path(NULL);
}

static void test_ctty_directory_path(void)
{
    KuchiTerm *t = (KuchiTerm *)1;
    KuchiOpenOptions o = opts_with(KUCHI_OPEN_CONTROLLING_TTY, 0, 0);
    kuchi_plat_set_tty_path("/");
    KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_NO_TTY);
    KT_CHECK(t == NULL);
    kuchi_plat_set_tty_path(NULL);
}

static void test_ctty_failure_is_repeatable(void)
{
    /* A failed open does not leave the process "open": no KUCHI_ERR_STATE, no leaked fd. */
    KuchiTerm *t = NULL;
    KuchiOpenOptions o = opts_with(KUCHI_OPEN_CONTROLLING_TTY, 0, 0);
    int before = count_open_fds();
    int i;
    kuchi_plat_set_tty_path("/dev/null");
    for (i = 0; i < 5; i++) {
        KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_NO_TTY);
    }
    KT_CHECK_EQ(count_open_fds(), before);
    kuchi_plat_set_tty_path(NULL);
}

static void test_ctty_ignores_stdio_and_fd_fields(void)
{
    /* With CONTROLLING_TTY, in_fd/out_fd (even garbage) are not looked at, and the
     * outcome does not depend on fds 0/1: it is NO_TTY, never NOT_TTY or ARG. */
    KuchiTerm *t = (KuchiTerm *)1;
    KuchiOpenOptions o = opts_with(KUCHI_OPEN_CONTROLLING_TTY, -5, 12345);
    kuchi_plat_set_tty_path("/dev/null");
    KT_CHECK_EQ(kuchi_open_ex(&t, &o), KUCHI_ERR_NO_TTY);
    KT_CHECK(t == NULL);
    kuchi_plat_set_tty_path(NULL);
}

static void test_ctty_seam_reset(void)
{
    /* kuchi_plat_set_tty_path(NULL) restores "/dev/tty": the outcome is then either a
     * real terminal (when run by hand; closed again) or NO_TTY, never anything else. */
    KuchiTerm *t = NULL;
    KuchiOpenOptions o = opts_with(KUCHI_OPEN_CONTROLLING_TTY, 0, 0);
    int rc;
    kuchi_plat_set_tty_path("/nonexistent-kuchi-test-device");
    kuchi_plat_set_tty_path(NULL);
    rc = kuchi_open_ex(&t, &o);
    if (rc == KUCHI_OK) {
        kuchi_close(t);
        printf("test_open: a controlling terminal exists, opened and closed it\n");
        return;
    }
    KT_CHECK_EQ(rc, KUCHI_ERR_NO_TTY);
    KT_CHECK(t == NULL);
}

#endif /* !_WIN32 */

int main(void)
{
    test_error_codes_stable();
    test_strerror_no_tty();
    test_flag_values();
    test_ex_null_out();
    test_ex_unknown_flags();
    test_ex_exclusive_flags();
    test_ex_negative_fds();
    test_ex_default_matches_open();
#ifndef _WIN32
    test_fds_not_tty();
    test_fds_closed_descriptor();
    test_fds_one_side_not_tty();
    test_fds_caller_keeps_ownership();
    test_ctty_missing_path();
    test_ctty_not_a_tty_device();
    test_ctty_directory_path();
    test_ctty_failure_is_repeatable();
    test_ctty_ignores_stdio_and_fd_fields();
    test_ctty_seam_reset();
#endif
    return kt_finish("test_open");
}

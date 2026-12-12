/*
 * Unit tests (label: unit): public-API argument handling and the "refuse when not a tty"
 * rule. CTest captures stdout, so kuchi_open must fail with KUCHI_ERR_NOT_TTY here; if the
 * binary is run by hand on a real terminal the open check is skipped.
 */
#include "kuchi_test.h"
#include <kuchi/kuchi.h>

static void test_args(void)
{
    int cols = -1, rows = -1;

    KT_CHECK_EQ(kuchi_open(NULL), KUCHI_ERR_ARG);
    kuchi_close(NULL); /* must not crash */
    KT_CHECK_EQ(kuchi_enter_alt(NULL), KUCHI_ERR_ARG);
    KT_CHECK_EQ(kuchi_leave_alt(NULL), KUCHI_ERR_ARG);
    KT_CHECK_EQ(kuchi_present(NULL, "x", 1), KUCHI_ERR_ARG);
    KT_CHECK_EQ(kuchi_poll(NULL, NULL, 0), KUCHI_ERR_ARG);
    KT_CHECK_EQ(kuchi_color_level(NULL), KUCHI_COLOR_NONE);
    kuchi_size(NULL, &cols, &rows);
    KT_CHECK_EQ(cols, 0);
    KT_CHECK_EQ(rows, 0);
    kuchi_size(NULL, NULL, NULL);
}

static void test_not_a_tty(void)
{
    KuchiTerm *t = (KuchiTerm *)1;
    int rc = kuchi_open(&t);

    if (rc == KUCHI_OK) {
        printf("test_core: stdin/stdout is a terminal, skipping the not-a-tty check\n");
        kuchi_close(t);
        return;
    }
    KT_CHECK_EQ(rc, KUCHI_ERR_NOT_TTY);
    KT_CHECK(t == NULL);
}

static void test_version(void)
{
    /* The header macros must match project(Kuchi VERSION ...) (passed in by CMake). */
    KT_CHECK_EQ(KUCHI_VERSION_MAJOR, KUCHI_EXPECT_MAJOR);
    KT_CHECK_EQ(KUCHI_VERSION_MINOR, KUCHI_EXPECT_MINOR);
    KT_CHECK_EQ(KUCHI_VERSION_PATCH, KUCHI_EXPECT_PATCH);
}

int main(void)
{
    test_args();
    test_not_a_tty();
    test_version();
    return kt_finish("test_core");
}

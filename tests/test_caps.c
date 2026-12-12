/* Unit tests (label: unit): basic color-level inference from fixture values. No tty needed. */
#include "kuchi_test.h"
#include "kuchi_internal.h"

#include <string.h>

static KuchiColorLevel infer(const char *no_color, const char *term, const char *colorterm,
                             const char *wt, int win)
{
    return kuchi_caps_infer_color(no_color, term, colorterm, wt, win);
}

static void test_unix_fixtures(void)
{
    KT_CHECK_EQ(infer(NULL, "xterm-256color", NULL, NULL, 0), KUCHI_COLOR_256);
    KT_CHECK_EQ(infer(NULL, "xterm-256color", "truecolor", NULL, 0), KUCHI_COLOR_TRUE);
    KT_CHECK_EQ(infer(NULL, "xterm", "24bit", NULL, 0), KUCHI_COLOR_TRUE);
    KT_CHECK_EQ(infer(NULL, "xterm-direct", NULL, NULL, 0), KUCHI_COLOR_TRUE);
    KT_CHECK_EQ(infer(NULL, "xterm", NULL, NULL, 0), KUCHI_COLOR_16);
    KT_CHECK_EQ(infer(NULL, "linux", NULL, NULL, 0), KUCHI_COLOR_16);
    KT_CHECK_EQ(infer(NULL, "dumb", NULL, NULL, 0), KUCHI_COLOR_NONE);
    KT_CHECK_EQ(infer(NULL, NULL, NULL, NULL, 0), KUCHI_COLOR_NONE);
    KT_CHECK_EQ(infer(NULL, "", NULL, NULL, 0), KUCHI_COLOR_NONE);
}

static void test_no_color(void)
{
    KT_CHECK_EQ(infer("1", "xterm-256color", "truecolor", NULL, 0), KUCHI_COLOR_NONE);
    KT_CHECK_EQ(infer("1", NULL, NULL, "guid", 1), KUCHI_COLOR_NONE);
    KT_CHECK_EQ(infer("", "xterm-256color", NULL, NULL, 0), KUCHI_COLOR_256); /* empty = unset */
}

static void test_windows_fixtures(void)
{
    KT_CHECK_EQ(infer(NULL, NULL, NULL, "some-guid", 1), KUCHI_COLOR_TRUE); /* Windows Terminal */
    KT_CHECK_EQ(infer(NULL, NULL, NULL, NULL, 1), KUCHI_COLOR_256);         /* plain conhost */
    KT_CHECK_EQ(infer(NULL, NULL, "truecolor", NULL, 1), KUCHI_COLOR_TRUE);
}

static void test_strerror(void)
{
    KT_CHECK(strcmp(kuchi_strerror(KUCHI_OK), "ok") == 0);
    KT_CHECK(kuchi_strerror(KUCHI_ERR_NOT_TTY) != NULL);
    KT_CHECK(kuchi_strerror(-12345) != NULL);
}

int main(void)
{
    test_unix_fixtures();
    test_no_color();
    test_windows_fixtures();
    test_strerror();
    return kt_finish("test_caps");
}

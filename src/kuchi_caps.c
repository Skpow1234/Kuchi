/* Basic color-level inference (M0). Full capability matrix is M1. */
#include "kuchi_internal.h"

#include <stdlib.h>
#include <string.h>

static int nonempty(const char *s)
{
    return s != NULL && s[0] != '\0';
}

KuchiColorLevel kuchi_caps_infer_color(const char *no_color, const char *term,
                                       const char *colorterm, const char *wt_session,
                                       int is_windows)
{
    if (nonempty(no_color)) { /* https://no-color.org: any non-empty value */
        return KUCHI_COLOR_NONE;
    }
    if (nonempty(colorterm) && (strstr(colorterm, "truecolor") != NULL ||
                                strstr(colorterm, "24bit") != NULL)) {
        return KUCHI_COLOR_TRUE;
    }
    if (nonempty(wt_session)) { /* Windows Terminal */
        return KUCHI_COLOR_TRUE;
    }
    if (!nonempty(term)) {
        /* Windows consoles do not set TERM; VT processing is on by the time we ask. */
        return is_windows ? KUCHI_COLOR_256 : KUCHI_COLOR_NONE;
    }
    if (strcmp(term, "dumb") == 0) {
        return KUCHI_COLOR_NONE;
    }
    if (strstr(term, "truecolor") != NULL || strstr(term, "-direct") != NULL) {
        return KUCHI_COLOR_TRUE;
    }
    if (strstr(term, "256color") != NULL) {
        return KUCHI_COLOR_256;
    }
    return KUCHI_COLOR_16;
}

KuchiColorLevel kuchi_caps_detect_color(void)
{
#ifdef _WIN32
    const int is_windows = 1;
#else
    const int is_windows = 0;
#endif
    return kuchi_caps_infer_color(getenv("NO_COLOR"), getenv("TERM"),
                                  getenv("COLORTERM"), getenv("WT_SESSION"), is_windows);
}

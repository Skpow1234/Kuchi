/*
 * Capability inference (M1): color level and synchronized-update support, from the
 * environment only (no terminal query is ever sent, no terminfo). Everything is a pure
 * function of a KuchiEnv, so tests feed fixture values; the environment is read in one
 * place (kuchi_caps_env_read) through a replaceable getenv hook.
 *
 * The rules are documented in include/kuchi/kuchi.h, docs/contract.md and
 * docs/support-matrix.md. Keep the three in sync when changing anything here.
 */
#include "kuchi_internal.h"

#include <stdlib.h>
#include <string.h>

static int nonempty(const char *s)
{
    return s != NULL && s[0] != '\0';
}

static int eq(const char *a, const char *b)
{
    return a != NULL && b != NULL && strcmp(a, b) == 0;
}

static int eq_ci(const char *a, const char *b)
{
    if (a == NULL || b == NULL) {
        return 0;
    }
    for (; *a != '\0' && *b != '\0'; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') {
            x = (char)(x - 'A' + 'a');
        }
        if (y >= 'A' && y <= 'Z') {
            y = (char)(y - 'A' + 'a');
        }
        if (x != y) {
            return 0;
        }
    }
    return *a == '\0' && *b == '\0';
}

static int starts_with(const char *s, const char *prefix)
{
    return s != NULL && strncmp(s, prefix, strlen(prefix)) == 0;
}

static int ends_with(const char *s, const char *suffix)
{
    size_t ls, lx;
    if (s == NULL) {
        return 0;
    }
    ls = strlen(s);
    lx = strlen(suffix);
    return ls >= lx && strcmp(s + ls - lx, suffix) == 0;
}

/* A terminal multiplexer sits between us and the real terminal: the identity hints that the
 * outer terminal exports (WT_SESSION, TERM_PROGRAM, KITTY_WINDOW_ID) are inherited by the
 * session but describe a different device than the one we talk to. */
static int in_multiplexer(const KuchiEnv *e)
{
    return nonempty(e->tmux) || nonempty(e->sty) || starts_with(e->term, "screen") ||
           starts_with(e->term, "tmux");
}

/* ---- color level ---- */

/* KUCHI_COLOR: 1 and *out set when the value is recognised. */
static int parse_color_override(const char *v, KuchiColorLevel *out)
{
    if (eq_ci(v, "none") || eq_ci(v, "0") || eq_ci(v, "off")) {
        *out = KUCHI_COLOR_NONE;
    } else if (eq_ci(v, "16")) {
        *out = KUCHI_COLOR_16;
    } else if (eq_ci(v, "256")) {
        *out = KUCHI_COLOR_256;
    } else if (eq_ci(v, "truecolor") || eq_ci(v, "24bit")) {
        *out = KUCHI_COLOR_TRUE;
    } else {
        return 0;
    }
    return 1;
}

static int term_is_truecolor(const char *term)
{
    return strstr(term, "truecolor") != NULL || ends_with(term, "-direct") ||
           eq(term, "xterm-kitty") || eq(term, "xterm-ghostty") || eq(term, "wezterm") ||
           eq(term, "alacritty") || eq(term, "foot") || eq(term, "foot-extra");
}

KuchiColorLevel kuchi_caps_infer_color_env(const KuchiEnv *e)
{
    KuchiColorLevel forced;
    KuchiColorLevel floor_level = KUCHI_COLOR_NONE;
    KuchiColorLevel lvl;
    const int mux = in_multiplexer(e);

    if (parse_color_override(e->kuchi_color, &forced)) {
        return forced;
    }
    if (nonempty(e->no_color)) { /* https://no-color.org: any non-empty value */
        return KUCHI_COLOR_NONE;
    }
    if (e->is_windows && !e->win_vt) {
        return KUCHI_COLOR_NONE; /* escape sequences would be printed literally */
    }
    if (eq(e->term, "dumb")) {
        return KUCHI_COLOR_NONE;
    }
    if (nonempty(e->colorterm) &&
        (strstr(e->colorterm, "truecolor") != NULL || strstr(e->colorterm, "24bit") != NULL)) {
        return KUCHI_COLOR_TRUE;
    }
    if (!mux) {
        if (nonempty(e->wt_session)) { /* Windows Terminal */
            return KUCHI_COLOR_TRUE;
        }
        if (eq(e->term_program, "iTerm.app") || eq(e->term_program, "WezTerm") ||
            eq(e->term_program, "ghostty") || eq(e->term_program, "vscode")) {
            return KUCHI_COLOR_TRUE;
        }
        if (eq(e->term_program, "Apple_Terminal")) {
            floor_level = KUCHI_COLOR_256; /* Terminal.app: 256 colors, no truecolor */
        }
    }
    if (!nonempty(e->term)) {
        /* Windows consoles do not set TERM; VT processing is on (checked above). */
        lvl = e->is_windows ? KUCHI_COLOR_256 : KUCHI_COLOR_NONE;
    } else if (term_is_truecolor(e->term)) {
        lvl = KUCHI_COLOR_TRUE;
    } else if (strstr(e->term, "256color") != NULL) {
        lvl = KUCHI_COLOR_256;
    } else {
        lvl = KUCHI_COLOR_16;
    }
    return lvl < floor_level ? floor_level : lvl;
}

KuchiColorLevel kuchi_caps_infer_color(const char *no_color, const char *term,
                                       const char *colorterm, const char *wt_session,
                                       int is_windows)
{
    KuchiEnv e;
    memset(&e, 0, sizeof e);
    e.no_color = no_color;
    e.term = term;
    e.colorterm = colorterm;
    e.wt_session = wt_session;
    e.is_windows = is_windows;
    e.win_vt = 1;
    return kuchi_caps_infer_color_env(&e);
}

/* ---- synchronized update (CSI ?2026) ---- */

int kuchi_caps_infer_sync(const KuchiEnv *e, KuchiSyncWhy *why)
{
    KuchiSyncWhy w;
    int on;

    if (eq(e->kuchi_sync, "1")) {
        w = KUCHI_SYNC_FORCED_ON;
        on = 1;
    } else if (eq(e->kuchi_sync, "0")) {
        w = KUCHI_SYNC_FORCED_OFF;
        on = 0;
    } else if (eq(e->term, "dumb") || starts_with(e->term, "linux") || in_multiplexer(e) ||
               eq(e->term_program, "Apple_Terminal")) {
        /* Deny-list: no capability, or a multiplexer between us and the terminal (the outer
         * terminal's identity variables are inherited and must not be trusted). */
        w = KUCHI_SYNC_DENIED;
        on = 0;
    } else if (nonempty(e->wt_session) || nonempty(e->kitty_window_id) ||
               eq(e->term, "xterm-kitty") || eq(e->term, "xterm-ghostty") ||
               eq(e->term, "alacritty") || eq(e->term, "foot") || eq(e->term, "foot-extra") ||
               eq(e->term, "wezterm") || eq(e->term, "contour") ||
               eq(e->term_program, "WezTerm") || eq(e->term_program, "iTerm.app") ||
               eq(e->term_program, "ghostty") || eq(e->term_program, "contour")) {
        w = KUCHI_SYNC_ALLOWED;
        on = 1;
    } else {
        w = KUCHI_SYNC_UNKNOWN; /* safe default: unknown terminals get no sync */
        on = 0;
    }
    if (why != NULL) {
        *why = w;
    }
    return on;
}

void kuchi_caps_infer(const KuchiEnv *e, KuchiCaps *out)
{
    out->color = kuchi_caps_infer_color_env(e);
    out->sync_update = kuchi_caps_infer_sync(e, NULL);
}

/* ---- reading the environment ---- */

static const char *default_getenv(const char *name)
{
    return getenv(name);
}

static KuchiGetenvFn g_getenv = default_getenv;

void kuchi_caps_set_getenv(KuchiGetenvFn fn)
{
    g_getenv = fn != NULL ? fn : default_getenv;
}

void kuchi_caps_env_read(KuchiEnv *e, int win_vt)
{
    memset(e, 0, sizeof *e);
    e->no_color = g_getenv("NO_COLOR");
    e->term = g_getenv("TERM");
    e->colorterm = g_getenv("COLORTERM");
    e->term_program = g_getenv("TERM_PROGRAM");
    e->wt_session = g_getenv("WT_SESSION");
    e->kitty_window_id = g_getenv("KITTY_WINDOW_ID");
    e->tmux = g_getenv("TMUX");
    e->sty = g_getenv("STY");
    e->kuchi_color = g_getenv("KUCHI_COLOR");
    e->kuchi_sync = g_getenv("KUCHI_SYNC");
#ifdef _WIN32
    e->is_windows = 1;
#else
    e->is_windows = 0;
#endif
    e->win_vt = win_vt;
}

KuchiColorLevel kuchi_caps_detect_color(void)
{
    KuchiEnv e;
    kuchi_caps_env_read(&e, 1);
    return kuchi_caps_infer_color_env(&e);
}

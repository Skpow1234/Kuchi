/*
 * Unit tests (label: unit): capability inference - color level and synchronized-update
 * support - from fixture environments. No tty and no real environment: values are passed in
 * a KuchiEnv, or injected through the getenv hook (kuchi_caps_set_getenv).
 */
#include "kuchi_test.h"
#include "kuchi_internal.h"

#include <string.h>

/* ---- the M0 wrapper (kept stable since 0.1.0) ---- */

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

/* ---- color level from a full environment (0.3.0) ---- */

static KuchiEnv env0(void)
{
    KuchiEnv e;
    memset(&e, 0, sizeof e);
    e.win_vt = 1;
    return e;
}

static KuchiColorLevel color(const KuchiEnv *e)
{
    return kuchi_caps_infer_color_env(e);
}

static void test_color_term_matrix(void)
{
    static const struct { const char *term; KuchiColorLevel want; } rows[] = {
        {"xterm-256color", KUCHI_COLOR_256}, {"screen-256color", KUCHI_COLOR_256},
        {"rxvt-unicode-256color", KUCHI_COLOR_256}, {"xterm", KUCHI_COLOR_16},
        {"vt100", KUCHI_COLOR_16}, {"linux", KUCHI_COLOR_16}, {"dumb", KUCHI_COLOR_NONE},
        {"xterm-direct", KUCHI_COLOR_TRUE}, {"xterm-truecolor", KUCHI_COLOR_TRUE},
        {"xterm-kitty", KUCHI_COLOR_TRUE}, {"xterm-ghostty", KUCHI_COLOR_TRUE},
        {"wezterm", KUCHI_COLOR_TRUE}, {"alacritty", KUCHI_COLOR_TRUE},
        {"foot", KUCHI_COLOR_TRUE}, {"foot-extra", KUCHI_COLOR_TRUE},
        {"alacritty-direct", KUCHI_COLOR_TRUE}, {"", KUCHI_COLOR_NONE}
    };
    size_t i;
    for (i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        KuchiEnv e = env0();
        e.term = rows[i].term;
        KT_CHECK_EQ(color(&e), rows[i].want);
    }
    {
        KuchiEnv e = env0(); /* nothing set at all */
        KT_CHECK_EQ(color(&e), KUCHI_COLOR_NONE);
    }
}

static void test_color_colorterm_rules(void)
{
    KuchiEnv e = env0();
    e.term = "xterm";
    e.colorterm = "truecolor";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_TRUE);
    e.colorterm = "24bit";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_TRUE);
    e.colorterm = "gnome-terminal"; /* says nothing about depth: TERM decides */
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_16);
    e.colorterm = "";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_16);
    e.term = "xterm-256color";
    e.colorterm = "yes";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_256);
    e.term = NULL; /* COLORTERM alone is enough */
    e.colorterm = "truecolor";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_TRUE);
}

static void test_color_dumb_and_no_color_win(void)
{
    KuchiEnv e = env0();
    e.term = "dumb";
    e.colorterm = "truecolor"; /* a dumb terminal cannot do colour whatever COLORTERM says */
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_NONE);

    e = env0();
    e.term = "xterm-256color";
    e.colorterm = "truecolor";
    e.no_color = "1";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_NONE);
    e.no_color = "";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_TRUE); /* NO_COLOR must be non-empty */
}

static void test_color_term_program_and_wt(void)
{
    static const struct { const char *prog; KuchiColorLevel want; } rows[] = {
        {"iTerm.app", KUCHI_COLOR_TRUE}, {"WezTerm", KUCHI_COLOR_TRUE},
        {"ghostty", KUCHI_COLOR_TRUE}, {"vscode", KUCHI_COLOR_TRUE},
        {"Apple_Terminal", KUCHI_COLOR_256}, {"unknown-term", KUCHI_COLOR_16}
    };
    size_t i;
    KuchiEnv e;
    for (i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        e = env0();
        e.term = "xterm";
        e.term_program = rows[i].prog;
        KT_CHECK_EQ(color(&e), rows[i].want);
    }
    e = env0();
    e.term = "xterm-256color";
    e.term_program = "Apple_Terminal"; /* the floor never lowers a higher TERM result */
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_256);
    e = env0();
    e.term = "xterm";
    e.wt_session = "{guid}"; /* Windows Terminal, also under WSL */
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_TRUE);
}

static void test_color_multiplexer_ignores_outer_hints(void)
{
    KuchiEnv e = env0();
    e.term = "screen-256color";
    e.term_program = "iTerm.app"; /* inherited from the outer terminal */
    e.wt_session = "{guid}";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_256);
    e = env0();
    e.term = "xterm-256color";
    e.tmux = "/tmp/tmux-1000/default,1,0";
    e.term_program = "WezTerm";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_256);
    e.colorterm = "truecolor"; /* an explicit COLORTERM still counts inside tmux */
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_TRUE);
    e = env0();
    e.term = "tmux-256color";
    e.sty = "123.pts-0.host";
    e.wt_session = "{guid}";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_256);
}

static void test_color_force_override(void)
{
    KuchiEnv e = env0();
    e.term = "xterm-256color";
    e.kuchi_color = "none";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_NONE);
    e.kuchi_color = "16";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_16);
    e.kuchi_color = "256";
    e.term = "dumb";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_256);
    e.kuchi_color = "TrueColor"; /* case-insensitive, beats NO_COLOR */
    e.no_color = "1";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_TRUE);
    e.kuchi_color = "24bit";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_TRUE);
    e.kuchi_color = "0";
    e.no_color = NULL;
    e.term = "xterm-kitty";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_NONE);
    e.kuchi_color = "bogus"; /* unknown value: ignored */
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_TRUE);
    e.kuchi_color = "";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_TRUE);
}

static void test_color_windows_vt_result(void)
{
    KuchiEnv e = env0();
    e.is_windows = 1;
    e.win_vt = 0; /* VT processing could not be enabled: nothing we draw would render */
    e.wt_session = "{guid}";
    e.colorterm = "truecolor";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_NONE);
    e.win_vt = 1;
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_TRUE);
    e = env0();
    e.is_windows = 1; /* conhost: no TERM, VT on */
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_256);
    e.win_vt = 0;
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_NONE);
    e = env0();
    e.is_windows = 0; /* win_vt is only consulted on Windows */
    e.win_vt = 0;
    e.term = "xterm-256color";
    KT_CHECK_EQ(color(&e), KUCHI_COLOR_256);
}

/* ---- synchronized update decision (0.3.0) ---- */

static int sync_of(const KuchiEnv *e, KuchiSyncWhy *why)
{
    return kuchi_caps_infer_sync(e, why);
}

static void test_sync_allow_list(void)
{
    static const struct { const char *term, *prog; } by_name[] = {
        {"xterm-kitty", NULL}, {"xterm-ghostty", NULL}, {"alacritty", NULL}, {"foot", NULL},
        {"foot-extra", NULL}, {"wezterm", NULL}, {"contour", NULL},
        {"xterm-256color", "WezTerm"}, {"xterm-256color", "iTerm.app"},
        {"xterm-256color", "ghostty"}, {"xterm-256color", "contour"}
    };
    size_t i;
    KuchiEnv e;
    KuchiSyncWhy why = KUCHI_SYNC_UNKNOWN;
    for (i = 0; i < sizeof by_name / sizeof by_name[0]; i++) {
        e = env0();
        e.term = by_name[i].term;
        e.term_program = by_name[i].prog;
        why = KUCHI_SYNC_UNKNOWN;
        KT_CHECK_EQ(sync_of(&e, &why), 1);
        KT_CHECK_EQ(why, KUCHI_SYNC_ALLOWED);
    }
    e = env0(); /* Windows Terminal, with and without a TERM */
    e.wt_session = "{guid}";
    KT_CHECK_EQ(sync_of(&e, NULL), 1);
    e.term = "xterm-256color";
    KT_CHECK_EQ(sync_of(&e, NULL), 1);
    e = env0(); /* kitty child shells keep KITTY_WINDOW_ID even with another TERM */
    e.term = "xterm-256color";
    e.kitty_window_id = "3";
    KT_CHECK_EQ(sync_of(&e, NULL), 1);
}

static void test_sync_deny_list(void)
{
    static const char *const denied[] = {"dumb", "linux", "screen", "screen-256color", "tmux",
                                         "tmux-256color"};
    size_t i;
    KuchiEnv e;
    KuchiSyncWhy why;
    for (i = 0; i < sizeof denied / sizeof denied[0]; i++) {
        e = env0();
        e.term = denied[i];
        why = KUCHI_SYNC_ALLOWED;
        KT_CHECK_EQ(sync_of(&e, &why), 0);
        KT_CHECK_EQ(why, KUCHI_SYNC_DENIED);
    }
    e = env0(); /* multiplexer variables beat every allow-list signal */
    e.term = "xterm-kitty";
    e.kitty_window_id = "1";
    e.wt_session = "{guid}";
    e.tmux = "/tmp/tmux-1000/default,1,0";
    why = KUCHI_SYNC_ALLOWED;
    KT_CHECK_EQ(sync_of(&e, &why), 0);
    KT_CHECK_EQ(why, KUCHI_SYNC_DENIED);
    e.tmux = NULL;
    e.sty = "123.pts-0.host";
    KT_CHECK_EQ(sync_of(&e, NULL), 0);
    e = env0();
    e.term = "xterm-256color";
    e.term_program = "Apple_Terminal";
    why = KUCHI_SYNC_ALLOWED;
    KT_CHECK_EQ(sync_of(&e, &why), 0);
    KT_CHECK_EQ(why, KUCHI_SYNC_DENIED);
}

static void test_sync_unknown_is_off(void)
{
    static const char *const unknown[] = {"xterm", "xterm-256color", "vt100", "rxvt-unicode",
                                          "konsole", "ansi", "cygwin"};
    size_t i;
    KuchiEnv e;
    KuchiSyncWhy why;
    for (i = 0; i < sizeof unknown / sizeof unknown[0]; i++) {
        e = env0();
        e.term = unknown[i];
        e.colorterm = "truecolor"; /* colour depth says nothing about sync support */
        why = KUCHI_SYNC_ALLOWED;
        KT_CHECK_EQ(sync_of(&e, &why), 0);
        KT_CHECK_EQ(why, KUCHI_SYNC_UNKNOWN);
    }
    e = env0(); /* empty environment, plain conhost-like */
    e.is_windows = 1;
    why = KUCHI_SYNC_ALLOWED;
    KT_CHECK_EQ(sync_of(&e, &why), 0);
    KT_CHECK_EQ(why, KUCHI_SYNC_UNKNOWN);
    e = env0();
    e.term_program = "vscode"; /* recognised for colour, not for sync */
    KT_CHECK_EQ(sync_of(&e, NULL), 0);
}

static void test_sync_override(void)
{
    KuchiEnv e = env0();
    KuchiSyncWhy why = KUCHI_SYNC_UNKNOWN;
    e.term = "xterm-256color"; /* unknown -> forced on */
    e.kuchi_sync = "1";
    KT_CHECK_EQ(sync_of(&e, &why), 1);
    KT_CHECK_EQ(why, KUCHI_SYNC_FORCED_ON);
    e.term = "dumb"; /* even on the deny-list */
    KT_CHECK_EQ(sync_of(&e, &why), 1);
    e.term = "xterm-kitty"; /* allow-listed -> forced off */
    e.kuchi_sync = "0";
    KT_CHECK_EQ(sync_of(&e, &why), 0);
    KT_CHECK_EQ(why, KUCHI_SYNC_FORCED_OFF);
    e.tmux = "x";
    e.kuchi_sync = "1";
    KT_CHECK_EQ(sync_of(&e, NULL), 1);
    e.kuchi_sync = "yes"; /* only exactly "0" and "1" are recognised: falls back to detection */
    KT_CHECK_EQ(sync_of(&e, NULL), 0);
    e.tmux = NULL;
    e.kuchi_sync = "";
    KT_CHECK_EQ(sync_of(&e, NULL), 1); /* kitty again */
}

static void test_infer_combined(void)
{
    KuchiEnv e = env0();
    KuchiCaps c = {KUCHI_COLOR_16, 7};
    e.term = "xterm-kitty";
    kuchi_caps_infer(&e, &c);
    KT_CHECK_EQ(c.color, KUCHI_COLOR_TRUE);
    KT_CHECK_EQ(c.sync_update, 1);
    e = env0();
    e.term = "xterm-256color";
    kuchi_caps_infer(&e, &c);
    KT_CHECK_EQ(c.color, KUCHI_COLOR_256);
    KT_CHECK_EQ(c.sync_update, 0);
    e.no_color = "1"; /* NO_COLOR does not touch sync */
    e.kuchi_sync = "1";
    kuchi_caps_infer(&e, &c);
    KT_CHECK_EQ(c.color, KUCHI_COLOR_NONE);
    KT_CHECK_EQ(c.sync_update, 1);
}

/* ---- reading the environment through the injectable hook ---- */

static const char *g_fake_env[16][2];
static size_t g_fake_n;

static const char *fake_getenv(const char *name)
{
    size_t i;
    for (i = 0; i < g_fake_n; i++) {
        if (strcmp(g_fake_env[i][0], name) == 0) {
            return g_fake_env[i][1];
        }
    }
    return NULL;
}

static void fake_set(const char *name, const char *value)
{
    g_fake_env[g_fake_n][0] = name;
    g_fake_env[g_fake_n][1] = value;
    g_fake_n++;
}

static void test_env_read_through_hook(void)
{
    KuchiEnv e;
    g_fake_n = 0;
    fake_set("TERM", "xterm-kitty");
    fake_set("COLORTERM", "truecolor");
    fake_set("TERM_PROGRAM", "WezTerm");
    fake_set("WT_SESSION", "w");
    fake_set("KITTY_WINDOW_ID", "9");
    fake_set("TMUX", "t");
    fake_set("STY", "s");
    fake_set("NO_COLOR", "1");
    fake_set("KUCHI_COLOR", "256");
    fake_set("KUCHI_SYNC", "0");
    kuchi_caps_set_getenv(fake_getenv);
    kuchi_caps_env_read(&e, 1);
    kuchi_caps_set_getenv(NULL);
    KT_CHECK(strcmp(e.term, "xterm-kitty") == 0);
    KT_CHECK(strcmp(e.colorterm, "truecolor") == 0);
    KT_CHECK(strcmp(e.term_program, "WezTerm") == 0);
    KT_CHECK(e.wt_session != NULL && e.kitty_window_id != NULL && e.tmux != NULL && e.sty != NULL);
    KT_CHECK(strcmp(e.no_color, "1") == 0);
    KT_CHECK(strcmp(e.kuchi_color, "256") == 0);
    KT_CHECK(strcmp(e.kuchi_sync, "0") == 0);
    KT_CHECK_EQ(e.win_vt, 1);
}

static void test_env_read_missing_and_reset(void)
{
    KuchiEnv e;
    g_fake_n = 0; /* nothing set */
    kuchi_caps_set_getenv(fake_getenv);
    kuchi_caps_env_read(&e, 0);
    KT_CHECK(e.term == NULL && e.colorterm == NULL && e.no_color == NULL);
    KT_CHECK(e.kuchi_color == NULL && e.kuchi_sync == NULL && e.tmux == NULL);
    KT_CHECK_EQ(e.win_vt, 0);
    {
        KuchiCaps c;
        kuchi_caps_infer(&e, &c);
        KT_CHECK_EQ(c.color, KUCHI_COLOR_NONE);
        KT_CHECK_EQ(c.sync_update, 0);
    }
    kuchi_caps_set_getenv(NULL); /* back to the real getenv: must not crash, whatever it returns */
    kuchi_caps_env_read(&e, 1);
    (void)kuchi_caps_detect_color();
    KT_CHECK(1);
}

int main(void)
{
    test_unix_fixtures();
    test_no_color();
    test_windows_fixtures();
    test_strerror();

    test_color_term_matrix();
    test_color_colorterm_rules();
    test_color_dumb_and_no_color_win();
    test_color_term_program_and_wt();
    test_color_multiplexer_ignores_outer_hints();
    test_color_force_override();
    test_color_windows_vt_result();

    test_sync_allow_list();
    test_sync_deny_list();
    test_sync_unknown_is_off();
    test_sync_override();
    test_infer_combined();

    test_env_read_through_hook();
    test_env_read_missing_and_reset();
    return kt_finish("test_caps");
}

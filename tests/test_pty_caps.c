/*
 * Integration test (label: integration, Linux) for the 0.3.0 capability features, run in a
 * pseudo-terminal the test creates itself. The child gets a CLEARED environment plus exactly
 * the variables of the scenario, so the outcome never depends on the machine running the test.
 *
 *  1. Color level: examples/hello_alt_screen reports "color: <level>" for given
 *     TERM / COLORTERM / NO_COLOR / KUCHI_COLOR / ... values.
 *  2. Synchronized update: CSI ?2026 h / l markers are present in the byte stream for
 *     allow-listed terminals and for KUCHI_SYNC=1, and absent for unknown / denied terminals
 *     and for KUCHI_SYNC=0; blocks are balanced and never nested; a block that is in flight
 *     when the process dies is closed by the restore path (SIGTERM and exit()).
 *  3. Cursor: visible after open, hidden on request, and ALWAYS visible again after a normal
 *     exit, exit() without kuchi_close, SIGTERM, SIGHUP and SIGSEGV.
 *
 * Only the byte stream a real terminal emulator WOULD receive is checked; no terminal
 * emulator is involved, so nothing here proves how a real terminal reacts.
 *
 * Deterministic by construction: every step waits for specific output (with a generous
 * timeout) before sending the next input.
 *
 * usage: test_pty_caps <hello_alt_screen> <helper_open>
 */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L

#include "kuchi_test.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define EXPECT_TIMEOUT_MS 8000
#define ALT_ENTER   "\x1b[?1049h"
#define ALT_LEAVE   "\x1b[?1049l"
#define SYNC_BEGIN  "\x1b[?2026h"
#define SYNC_END    "\x1b[?2026l"
#define CURSOR_SHOW "\x1b[?25h"
#define CURSOR_HIDE "\x1b[?25l"

typedef struct {
    int            master;
    int            slave;
    pid_t          pid;
    unsigned char  buf[1 << 18];
    size_t         len;
    size_t         mark;
    struct termios orig;
    int            reaped;
    int            status;
} Session;

static Session S;
static const char *g_demo;
static const char *g_helper;

/* Scenario environments (NULL-terminated "NAME=value" lists; nothing else is set). */
static const char *const ENV_256[]      = {"TERM=xterm-256color", NULL};
static const char *const ENV_256_TC[]   = {"TERM=xterm-256color", "COLORTERM=truecolor", NULL};
static const char *const ENV_XTERM[]    = {"TERM=xterm", NULL};
static const char *const ENV_DUMB[]     = {"TERM=dumb", "COLORTERM=truecolor", NULL};
static const char *const ENV_NO_COLOR[] = {"TERM=xterm-256color", "COLORTERM=truecolor",
                                           "NO_COLOR=1", NULL};
static const char *const ENV_KITTY[]    = {"TERM=xterm-kitty", NULL};
static const char *const ENV_FORCE_16[] = {"TERM=xterm-kitty", "KUCHI_COLOR=16", NULL};
static const char *const ENV_WT[]       = {"TERM=xterm-256color", "WT_SESSION=guid", NULL};
static const char *const ENV_UNSET[]    = {NULL};
static const char *const ENV_SYNC_ON[]  = {"TERM=xterm-256color", "KUCHI_SYNC=1", NULL};
static const char *const ENV_SYNC_OFF[] = {"TERM=xterm-kitty", "KUCHI_SYNC=0", NULL};
static const char *const ENV_TMUX[]     = {"TERM=xterm-kitty", "TMUX=/tmp/tmux-0/default,1,0",
                                           NULL};
static const char *const ENV_SCREEN[]   = {"TERM=screen-256color", "WT_SESSION=guid", NULL};

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void dump_tail(void)
{
    size_t i = S.len > 400 ? S.len - 400 : 0;
    fprintf(stderr, "  last output bytes: ");
    for (; i < S.len; i++) {
        unsigned char c = S.buf[i];
        if (c >= 0x20 && c < 0x7F) {
            fputc(c, stderr);
        } else {
            fprintf(stderr, "\\x%02x", c);
        }
    }
    fputc('\n', stderr);
}

static void apply_env(const char *const *env)
{
    size_t i;
    /* Keep the sanitizer settings (they do not describe a terminal; docs/development.md needs
     * ASAN_OPTIONS=handle_segv=0 for the SIGSEGV scenarios) and drop everything else. */
    static const char *const keep[] = {"ASAN_OPTIONS", "UBSAN_OPTIONS", "LSAN_OPTIONS"};
    char saved[3][512];
    int have[3] = {0, 0, 0};
    for (i = 0; i < 3; i++) {
        const char *v = getenv(keep[i]);
        if (v != NULL && strlen(v) < sizeof saved[i]) {
            strcpy(saved[i], v);
            have[i] = 1;
        }
    }
    clearenv();
    for (i = 0; i < 3; i++) {
        if (have[i]) {
            setenv(keep[i], saved[i], 1);
        }
    }
    for (i = 0; env[i] != NULL; i++) {
        char tmp[256];
        char *eq;
        strncpy(tmp, env[i], sizeof tmp - 1);
        tmp[sizeof tmp - 1] = '\0';
        eq = strchr(tmp, '=');
        if (eq != NULL) {
            *eq = '\0';
            setenv(tmp, eq + 1, 1);
        }
    }
}

static int start(const char *prog, const char *arg1, const char *const *env)
{
    struct winsize ws;
    memset(&S, 0, sizeof S);
    memset(&ws, 0, sizeof ws);
    ws.ws_col = 80;
    ws.ws_row = 24;
    if (openpty(&S.master, &S.slave, NULL, NULL, &ws) != 0) {
        perror("openpty");
        return -1;
    }
    if (tcgetattr(S.slave, &S.orig) != 0) {
        perror("tcgetattr");
        return -1;
    }
    S.pid = fork();
    if (S.pid < 0) {
        perror("fork");
        return -1;
    }
    if (S.pid == 0) {
        struct rlimit nocore = {0, 0};
        sigset_t none;
        close(S.master);
        setsid();
        if (ioctl(S.slave, TIOCSCTTY, 0) != 0) {
            _exit(125);
        }
        dup2(S.slave, 0);
        dup2(S.slave, 1);
        dup2(S.slave, 2);
        if (S.slave > 2) {
            close(S.slave);
        }
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        setrlimit(RLIMIT_CORE, &nocore);
        apply_env(env);
        execl(prog, prog, arg1, (char *)NULL);
        _exit(127);
    }
    return 0;
}

static void pump(int ms)
{
    struct pollfd p;
    p.fd = S.master;
    p.events = POLLIN;
    p.revents = 0;
    if (poll(&p, 1, ms) > 0 && (p.revents & POLLIN) && S.len < sizeof S.buf) {
        ssize_t n = read(S.master, S.buf + S.len, sizeof S.buf - S.len);
        if (n > 0) {
            S.len += (size_t)n;
        }
    }
}

static int find_from(const char *needle, size_t from, size_t *pos)
{
    size_t nl = strlen(needle);
    size_t i;
    if (S.len < nl) {
        return 0;
    }
    for (i = from; i + nl <= S.len; i++) {
        if (memcmp(S.buf + i, needle, nl) == 0) {
            *pos = i;
            return 1;
        }
    }
    return 0;
}

static int expect(const char *needle)
{
    const int64_t deadline = now_ms() + EXPECT_TIMEOUT_MS;
    size_t pos;
    for (;;) {
        if (find_from(needle, S.mark, &pos)) {
            S.mark = pos + strlen(needle);
            return 1;
        }
        if (now_ms() >= deadline) {
            fprintf(stderr, "  timed out waiting for output: \"%s\"\n", needle);
            dump_tail();
            return 0;
        }
        pump(50);
    }
}

static int contains(const char *needle)
{
    size_t pos;
    return find_from(needle, 0, &pos);
}

/* Offset of the last occurrence of needle in the whole stream, or -1. */
static long last_pos(const char *needle)
{
    size_t nl = strlen(needle);
    size_t i;
    if (S.len < nl) {
        return -1;
    }
    for (i = S.len - nl + 1; i-- > 0;) {
        if (memcmp(S.buf + i, needle, nl) == 0) {
            return (long)i;
        }
    }
    return -1;
}

static long first_pos(const char *needle)
{
    size_t pos;
    return find_from(needle, 0, &pos) ? (long)pos : -1;
}

static void send_keys(const char *s)
{
    size_t n = strlen(s);
    if (write(S.master, s, n) != (ssize_t)n) {
        perror("write master");
    }
}

static int wait_exit(void)
{
    const int64_t deadline = now_ms() + EXPECT_TIMEOUT_MS;
    while (!S.reaped) {
        pid_t r = waitpid(S.pid, &S.status, WNOHANG);
        if (r == S.pid) {
            S.reaped = 1;
            break;
        }
        if (now_ms() >= deadline) {
            fprintf(stderr, "  child did not exit; killing it\n");
            kill(S.pid, SIGKILL);
            waitpid(S.pid, &S.status, 0);
            S.reaped = 1;
            return 0;
        }
        pump(20);
    }
    while (S.len < sizeof S.buf) { /* collect output written just before exit */
        size_t before = S.len;
        pump(0);
        if (S.len == before) {
            break;
        }
    }
    return 1;
}

static void finish_session(void)
{
    if (!S.reaped && S.pid > 0) {
        kill(S.pid, SIGKILL);
        waitpid(S.pid, &S.status, 0);
        S.reaped = 1;
    }
    close(S.master);
    close(S.slave);
}

static int termios_restored(void)
{
    struct termios now;
    if (tcgetattr(S.slave, &now) != 0) {
        return 0;
    }
    return now.c_iflag == S.orig.c_iflag && now.c_oflag == S.orig.c_oflag &&
           now.c_cflag == S.orig.c_cflag && now.c_lflag == S.orig.c_lflag &&
           memcmp(now.c_cc, S.orig.c_cc, sizeof now.c_cc) == 0;
}

/* Sync blocks in the whole stream: strictly alternating begin/end, nothing left open.
 * Returns the number of complete blocks, or -1 if nested / unmatched / left open. */
static int sync_blocks(void)
{
    const size_t n = strlen(SYNC_BEGIN);
    int open = 0, blocks = 0;
    size_t i;
    for (i = 0; i + n <= S.len; i++) {
        if (memcmp(S.buf + i, SYNC_BEGIN, n) == 0) {
            if (open) {
                return -1;
            }
            open = 1;
        } else if (memcmp(S.buf + i, SYNC_END, n) == 0) {
            if (!open) {
                return -1;
            }
            open = 0;
            blocks++;
        }
    }
    return open ? -1 : blocks;
}

/* ---- 1. color level reported by the demo ---- */

static void scenario_color(const char *name, const char *const *env, const char *needle)
{
    fprintf(stderr, "[color: %s]\n", name);
    if (start(g_demo, NULL, env) != 0 || !expect(ALT_ENTER) || !expect(needle)) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    send_keys("q");
    KT_CHECK(expect("hello_alt_screen: done ("));
    KT_CHECK(wait_exit());
    KT_CHECK(WIFEXITED(S.status) && WEXITSTATUS(S.status) == 0);
    KT_CHECK(termios_restored());
    finish_session();
}

/* ---- 2. synchronized update in the byte stream ---- */

/* Run the demo, press a key (second frame), quit; return the number of complete blocks. */
static int run_demo_count_blocks(const char *name, const char *const *env, const char *sync_text)
{
    int blocks = -2;
    fprintf(stderr, "[sync: %s]\n", name);
    if (start(g_demo, NULL, env) != 0 || !expect(ALT_ENTER) || !expect(sync_text) ||
        !expect("pos=0,0")) {
        KT_CHECK(0);
        finish_session();
        return -2;
    }
    send_keys("\x1b[C"); /* Right: a second frame */
    KT_CHECK(expect("pos=1,0"));
    send_keys("q");
    KT_CHECK(expect("hello_alt_screen: done ("));
    KT_CHECK(wait_exit());
    KT_CHECK(WIFEXITED(S.status) && WEXITSTATUS(S.status) == 0);
    blocks = sync_blocks();
    KT_CHECK(termios_restored());
    return blocks;
}

static void scenario_sync_present(const char *name, const char *const *env)
{
    int blocks = run_demo_count_blocks(name, env, "sync: on");
    KT_CHECK(blocks >= 2);                  /* both frames were wrapped, never nested */
    KT_CHECK(contains(SYNC_BEGIN "\x1b[H")); /* begin, then cursor-home, then the frame */
    KT_CHECK(first_pos(SYNC_BEGIN) < first_pos("size: 80x24"));
    KT_CHECK(first_pos(SYNC_END) > first_pos("pos=0,0"));
    KT_CHECK(last_pos(SYNC_END) > last_pos(SYNC_BEGIN)); /* the stream does not end inside a block */
    finish_session();
}

static void scenario_sync_absent(const char *name, const char *const *env)
{
    run_demo_count_blocks(name, env, "sync: off");
    KT_CHECK(!contains("\x1b[?2026")); /* no marker of any kind */
    KT_CHECK(contains("\x1b[H"));      /* frames are still drawn, with cursor-home only */
    finish_session();
}

/* A block "in flight" when the process dies must be closed by the restore path. */
static void scenario_sync_closed_on_death(const char *name, const char *key, int by_signal)
{
    fprintf(stderr, "[sync closed on death: %s]\n", name);
    if (start(g_helper, "old", ENV_KITTY) != 0 || !expect(ALT_ENTER) || !expect("sync: 1") ||
        !expect(SYNC_END)) {            /* the first, complete frame */
        KT_CHECK(0);
        finish_session();
        return;
    }
    send_keys(key); /* helper marks a frame as in flight, then raise(SIGTERM) / exit(0) */
    KT_CHECK(expect(SYNC_END)); /* a second end marker can only come from the restore path */
    KT_CHECK(expect(ALT_LEAVE));
    KT_CHECK(wait_exit());
    if (by_signal) {
        KT_CHECK(WIFSIGNALED(S.status) && WTERMSIG(S.status) == SIGTERM);
    } else {
        KT_CHECK(WIFEXITED(S.status) && WEXITSTATUS(S.status) == 0);
    }
    KT_CHECK(first_pos(SYNC_END) < last_pos(SYNC_END));
    KT_CHECK(last_pos(SYNC_END) < last_pos(ALT_LEAVE)); /* the block is ended before leaving */
    KT_CHECK(termios_restored());
    finish_session();
}

/* ---- 3. cursor visibility ---- */

typedef enum { EXIT_Q, EXIT_NO_CLOSE, EXIT_SIGNAL } ExitKind;

static void scenario_cursor_restore(const char *name, ExitKind kind, int sig)
{
    long hide, show;
    fprintf(stderr, "[cursor: %s]\n", name);
    if (start(g_helper, "old", ENV_256) != 0 || !expect(ALT_ENTER) || !expect("ttyfds:")) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    KT_CHECK(!contains(CURSOR_HIDE)); /* visible by default: open never hides it */
    send_keys("h");
    KT_CHECK(expect("state: cursor hidden"));
    hide = last_pos(CURSOR_HIDE);
    KT_CHECK(hide >= 0);                 /* kuchi_cursor_show(t, 0) emitted ESC[?25l */
    KT_CHECK(last_pos(CURSOR_SHOW) < hide); /* and nothing showed it again so far */

    if (kind == EXIT_Q) {
        send_keys("q");
    } else if (kind == EXIT_NO_CLOSE) {
        send_keys("x");
    } else {
        KT_CHECK(kill(S.pid, sig) == 0);
    }
    KT_CHECK(expect(ALT_LEAVE));
    KT_CHECK(wait_exit());
    if (kind == EXIT_SIGNAL) {
        KT_CHECK(WIFSIGNALED(S.status) && WTERMSIG(S.status) == sig);
    } else {
        KT_CHECK(WIFEXITED(S.status) && WEXITSTATUS(S.status) == 0);
    }
    show = last_pos(CURSOR_SHOW);
    KT_CHECK(show > hide);                 /* the LAST cursor sequence is "show" */
    KT_CHECK(last_pos(CURSOR_HIDE) == hide); /* and nothing hid it again afterwards */
    KT_CHECK(termios_restored());
    finish_session();
}

static void scenario_demo_cursor(const char *name, int sig)
{
    long hide, show;
    fprintf(stderr, "[demo cursor: %s]\n", name);
    if (start(g_demo, NULL, ENV_256) != 0 || !expect(ALT_ENTER) || !expect("pos=0,0")) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    hide = first_pos(CURSOR_HIDE);
    KT_CHECK(hide >= 0);                       /* the demo hides the cursor while it runs */
    KT_CHECK(hide > first_pos(ALT_ENTER));
    if (sig == 0) {
        send_keys("q");
    } else {
        KT_CHECK(kill(S.pid, sig) == 0);
    }
    KT_CHECK(expect(ALT_LEAVE));
    KT_CHECK(wait_exit());
    show = last_pos(CURSOR_SHOW);
    KT_CHECK(show > hide);
    KT_CHECK(last_pos(CURSOR_HIDE) == hide);
    KT_CHECK(termios_restored());
    finish_session();
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: %s <hello_alt_screen> <helper_open>\n", argv[0]);
        return 2;
    }
    g_demo = argv[1];
    g_helper = argv[2];

    scenario_color("TERM=xterm-256color", ENV_256, "color: 256   sync: off");
    scenario_color("TERM=xterm-256color COLORTERM=truecolor", ENV_256_TC, "color: truecolor");
    scenario_color("TERM=xterm", ENV_XTERM, "color: 16 ");
    scenario_color("TERM=dumb COLORTERM=truecolor", ENV_DUMB, "color: none");
    scenario_color("NO_COLOR=1 beats COLORTERM=truecolor", ENV_NO_COLOR, "color: none");
    scenario_color("TERM=xterm-kitty", ENV_KITTY, "color: truecolor   sync: on");
    scenario_color("KUCHI_COLOR=16 overrides kitty", ENV_FORCE_16, "color: 16 ");
    scenario_color("WT_SESSION set", ENV_WT, "color: truecolor   sync: on");
    scenario_color("empty environment (no TERM)", ENV_UNSET, "color: none   sync: off");

    scenario_sync_present("kitty allow-list", ENV_KITTY);
    scenario_sync_present("KUCHI_SYNC=1 on an unknown terminal", ENV_SYNC_ON);
    scenario_sync_present("Windows Terminal variable", ENV_WT);
    scenario_sync_absent("unknown terminal xterm-256color", ENV_256);
    scenario_sync_absent("KUCHI_SYNC=0 on kitty", ENV_SYNC_OFF);
    scenario_sync_absent("kitty inside tmux (deny)", ENV_TMUX);
    scenario_sync_absent("screen with inherited WT_SESSION (deny)", ENV_SCREEN);
    scenario_sync_closed_on_death("frame in flight, SIGTERM", "s", 1);
    scenario_sync_closed_on_death("frame in flight, exit() without close", "S", 0);

    scenario_cursor_restore("normal exit (kuchi_close)", EXIT_Q, 0);
    scenario_cursor_restore("exit() without kuchi_close (atexit)", EXIT_NO_CLOSE, 0);
    scenario_cursor_restore("SIGTERM", EXIT_SIGNAL, SIGTERM);
    scenario_cursor_restore("SIGHUP", EXIT_SIGNAL, SIGHUP);
    scenario_cursor_restore("SIGSEGV", EXIT_SIGNAL, SIGSEGV);
    scenario_demo_cursor("demo, q", 0);
    scenario_demo_cursor("demo, SIGTERM", SIGTERM);
    scenario_demo_cursor("demo, SIGHUP", SIGHUP);
    return kt_finish("test_pty_caps");
}

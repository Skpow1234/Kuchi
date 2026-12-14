/*
 * Integration test (label: integration, Linux): the crash / kill restore checklist (M2) and
 * hostile input through a real pseudo-terminal, using tests/helper_open in "old" mode (its
 * stdin/stdout are the pty, so the helper can also wedge its own output queue).
 *
 * Scenarios:
 *   kill matrix        every signal Kuchi handles, sent from outside: SIGINT SIGQUIT SIGTERM SIGHUP
 *                      SIGABRT SIGBUS SIGFPE SIGILL SIGSEGV -> alt screen left, cursor shown,
 *                      termios restored, and the process still dies of that signal
 *   crashes            abort(), a write to an unmapped page, a stack overflow (alternate signal stack)
 *   cannot be restored SIGKILL and _exit(): the terminal stays raw (documented, asserted)
 *   restore races      a second signal while the first one's restore is blocked on a full pty;
 *                      restore on a non-blocking tty whose queue is full (EAGAIN), with and
 *                      without a signal arriving meanwhile
 *   hostile input      megabytes of overlong CSI, ESC storms, truncated UTF-8 and pastes through
 *                      the pty: exact event count, flat memory, still responsive, clean exit
 *   resize edge cases  0x0, 1x1, 65535x65535 and a burst of resizes
 *
 * Every wait is on specific output with a generous timeout; the few fixed sleeps only give the
 * helper time to reach a blocking state (the assertions do not depend on them being long).
 *
 * usage: test_pty_kill <path-to-helper_open>
 */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L

#include "kuchi_test.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define EXPECT_TIMEOUT_MS 10000
#define ALT_ENTER "\x1b[?1049h"
#define ALT_LEAVE "\x1b[?1049l"
#define CURSOR_SHOW "\x1b[?25h"
#define CURSOR_HIDE "\x1b[?25l"
#define SYNC_END "\x1b[?2026l"

#define BUF_SIZE (4u << 20)

typedef struct {
    int            master;
    int            slave;   /* kept open by the parent: stable termios view, no EIO */
    pid_t          pid;
    unsigned char *buf;
    size_t         len;
    size_t         mark;    /* expectations match after this offset, in order */
    struct termios orig;
    int            reaped;
    int            status;
} Session;

static Session S;
static const char *g_helper;

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void sleep_ms(int ms)
{
    (void)poll(NULL, 0, ms); /* a sleep that does NOT read the pty master */
}

static void dump_tail(void)
{
    size_t i = S.len > 300 ? S.len - 300 : 0;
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

static int start(int cols, int rows, const char *sync)
{
    struct winsize ws;
    if (S.buf == NULL) {
        S.buf = (unsigned char *)malloc(BUF_SIZE);
    }
    {
        unsigned char *keep = S.buf;
        memset(&S, 0, sizeof S);
        S.buf = keep;
    }
    memset(&ws, 0, sizeof ws);
    ws.ws_col = (unsigned short)cols;
    ws.ws_row = (unsigned short)rows;
    if (S.buf == NULL || openpty(&S.master, &S.slave, NULL, NULL, &ws) != 0) {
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
        setenv("TERM", "xterm-256color", 1);
        unsetenv("COLORTERM");
        unsetenv("NO_COLOR");
        unsetenv("KUCHI_SYNC");
        unsetenv("KUCHI_COLOR");
        if (sync != NULL) {
            setenv("KUCHI_SYNC", sync, 1);
        }
        execl(g_helper, g_helper, "old", (char *)NULL);
        _exit(127);
    }
    return 0;
}

/* Read what the master has, waiting up to ms. Output beyond the buffer is discarded. */
static void pump(int ms)
{
    struct pollfd p;
    p.fd = S.master;
    p.events = POLLIN;
    p.revents = 0;
    if (poll(&p, 1, ms) > 0 && (p.revents & POLLIN)) {
        unsigned char scratch[16384];
        size_t room = BUF_SIZE - S.len;
        if (room >= sizeof scratch) {
            ssize_t n = read(S.master, S.buf + S.len, room);
            if (n > 0) {
                S.len += (size_t)n;
            }
        } else {
            ssize_t dropped = read(S.master, scratch, sizeof scratch);
            (void)dropped; /* output is discarded on purpose; assigning keeps warn_unused_result quiet */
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

static void send_keys(const char *s)
{
    size_t n = strlen(s);
    if (write(S.master, s, n) != (ssize_t)n) {
        perror("write master");
    }
}

/* Write a large buffer into the pty without deadlocking on the output direction. */
static int send_big(const unsigned char *data, size_t len)
{
    const int64_t deadline = now_ms() + 120000;
    size_t off = 0;
    int fl = fcntl(S.master, F_GETFL);
    fcntl(S.master, F_SETFL, fl | O_NONBLOCK);
    while (off < len) {
        struct pollfd p;
        p.fd = S.master;
        p.events = POLLIN | POLLOUT;
        p.revents = 0;
        if (now_ms() > deadline) {
            fprintf(stderr, "  send_big: timed out at %lu of %lu bytes\n", (unsigned long)off,
                    (unsigned long)len);
            fcntl(S.master, F_SETFL, fl);
            return 0;
        }
        if (poll(&p, 1, 1000) <= 0) {
            continue;
        }
        if (p.revents & POLLIN) {
            pump(0);
        }
        if (p.revents & POLLOUT) {
            size_t chunk = len - off < 4096 ? len - off : 4096;
            ssize_t n = write(S.master, data + off, chunk);
            if (n > 0) {
                off += (size_t)n;
            }
        }
    }
    fcntl(S.master, F_SETFL, fl);
    return 1;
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
    for (;;) { /* output written just before exit */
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

static int termios_is_raw(void)
{
    struct termios now;
    if (tcgetattr(S.slave, &now) != 0) {
        return 0;
    }
    return (now.c_lflag & (ICANON | ECHO | ISIG)) == 0 && (now.c_iflag & ICRNL) == 0;
}

/* The last cursor show/hide sequence in the output is "show". */
static int last_cursor_is_show(void)
{
    size_t i;
    int show = -1;
    for (i = 0; i + 6 <= S.len; i++) {
        if (memcmp(S.buf + i, CURSOR_SHOW, 6) == 0) {
            show = 1;
        } else if (memcmp(S.buf + i, CURSOR_HIDE, 6) == 0) {
            show = 0;
        }
    }
    return show == 1;
}

static int output_has_after(const char *needle, size_t from)
{
    size_t pos;
    return find_from(needle, from, &pos);
}

static int first_frame(const char *name, const char *sync)
{
    if (start(80, 24, sync) != 0) {
        fprintf(stderr, "%s: cannot start session\n", name);
        return 0;
    }
    if (!expect(ALT_ENTER) || !expect("state: ready")) {
        return 0;
    }
    if (sync != NULL && sync[0] == '1' && !expect(SYNC_END)) { /* end of the first frame */
        return 0;
    }
    KT_CHECK(termios_is_raw());
    return 1;
}

/* ---- scenarios ---- */

static void scenario_kill_signal(int sig, const char *name)
{
    fprintf(stderr, "[kill %s]\n", name);
    if (!first_frame(name, NULL)) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    send_keys("h"); /* hide the cursor: the restore must show it again */
    KT_CHECK(expect("cursor hidden"));
    KT_CHECK(kill(S.pid, sig) == 0);
    KT_CHECK(expect(ALT_LEAVE));
    KT_CHECK(wait_exit());
    KT_CHECK(WIFSIGNALED(S.status) && WTERMSIG(S.status) == sig);
    KT_CHECK(termios_restored());
    KT_CHECK(last_cursor_is_show());
    finish_session();
}

static void scenario_crash_key(const char *key, const char *name, int allow_abrt)
{
    fprintf(stderr, "[crash %s]\n", name);
    if (!first_frame(name, NULL)) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    send_keys("h");
    KT_CHECK(expect("cursor hidden"));
    send_keys(key);
    KT_CHECK(expect(ALT_LEAVE));
    KT_CHECK(wait_exit());
    KT_CHECK(WIFSIGNALED(S.status));
    if (WIFSIGNALED(S.status)) {
        int sig = WTERMSIG(S.status);
        /* under UBSan a NULL write is reported and aborts instead of faulting */
        KT_CHECK(sig == SIGSEGV || sig == SIGBUS || (allow_abrt && sig == SIGABRT));
    }
    KT_CHECK(termios_restored());
    KT_CHECK(last_cursor_is_show());
    finish_session();
}

static void scenario_abort(void)
{
    fprintf(stderr, "[crash abort()]\n");
    if (!first_frame("abort", NULL)) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    send_keys("A");
    KT_CHECK(expect(ALT_LEAVE));
    KT_CHECK(wait_exit());
    KT_CHECK(WIFSIGNALED(S.status) && WTERMSIG(S.status) == SIGABRT);
    KT_CHECK(termios_restored());
    KT_CHECK(last_cursor_is_show());
    finish_session();
}

/* What cannot be restored, stated as a test so the documentation stays true. */
static void scenario_unrestorable(const char *name, int use_sigkill)
{
    fprintf(stderr, "[cannot restore: %s]\n", name);
    if (!first_frame(name, NULL)) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    if (use_sigkill) {
        KT_CHECK(kill(S.pid, SIGKILL) == 0);
    } else {
        send_keys("E"); /* _exit(0) */
    }
    KT_CHECK(wait_exit());
    if (use_sigkill) {
        KT_CHECK(WIFSIGNALED(S.status) && WTERMSIG(S.status) == SIGKILL);
    } else {
        KT_CHECK(WIFEXITED(S.status) && WEXITSTATUS(S.status) == 0);
    }
    KT_CHECK(termios_is_raw());                 /* the terminal was left in raw mode ... */
    KT_CHECK(!termios_restored());
    KT_CHECK(!output_has_after(ALT_LEAVE, S.mark)); /* ... and on the alternate screen */
    finish_session();
}

/* SIGTERM, then SIGHUP, while the pty is full: the first restore is blocked in write(). */
static void scenario_second_signal_during_restore(void)
{
    const char *name = "SIGTERM then SIGHUP during a blocked restore";
    size_t from;
    fprintf(stderr, "[%s]\n", name);
    if (!first_frame(name, "1")) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    from = S.len;
    send_keys("F");       /* 1 MiB frame; nobody reads the pty, so the helper blocks in write() */
    sleep_ms(400);
    KT_CHECK(kill(S.pid, SIGTERM) == 0);
    sleep_ms(300);        /* its handler is now blocked writing the restore string */
    KT_CHECK(kill(S.pid, SIGHUP) == 0);
    sleep_ms(300);
    KT_CHECK(wait_exit()); /* now drain the pty: the restore can finish */
    KT_CHECK(WIFSIGNALED(S.status) && WTERMSIG(S.status) == SIGTERM); /* the first signal won */
    KT_CHECK(termios_restored());
    KT_CHECK(output_has_after(ALT_LEAVE, from));
    KT_CHECK(output_has_after(SYNC_END, from));
    KT_CHECK(last_cursor_is_show());
    finish_session();
}

/* exit() while the tty is non-blocking with a full output queue (EAGAIN in the restore). */
static void scenario_restore_on_full_nonblocking_tty(int with_signal)
{
    const char *name = with_signal ? "exit() on a full tty, SIGTERM meanwhile"
                                   : "exit() on a full non-blocking tty";
    size_t from;
    fprintf(stderr, "[%s]\n", name);
    if (!first_frame(name, NULL)) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    from = S.len;
    send_keys("Nx");      /* wedge the output queue (non-blocking), then exit(0) */
    sleep_ms(400);        /* the atexit restore is now retrying its EAGAIN write */
    if (with_signal) {
        KT_CHECK(kill(S.pid, SIGTERM) == 0);
        sleep_ms(200);
    }
    KT_CHECK(wait_exit()); /* drains the pty */
    if (with_signal) {
        /* the signal waited for the restore, then killed the process as usual */
        KT_CHECK(WIFSIGNALED(S.status) && WTERMSIG(S.status) == SIGTERM);
    } else {
        KT_CHECK(WIFEXITED(S.status) && WEXITSTATUS(S.status) == 0);
    }
    KT_CHECK(termios_restored());
    KT_CHECK(output_has_after(ALT_LEAVE, from));
    KT_CHECK(last_cursor_is_show());
    finish_session();
}

static long read_rss_kb(pid_t pid)
{
    char path[64];
    char line[256];
    long kb = -1;
    FILE *f;
    snprintf(path, sizeof path, "/proc/%ld/status", (long)pid);
    f = fopen(path, "r");
    if (f == NULL) {
        return -1;
    }
    while (fgets(line, sizeof line, f) != NULL) {
        if (strncmp(line, "VmRSS:", 6) == 0) {
            kb = strtol(line + 6, NULL, 10);
            break;
        }
    }
    fclose(f);
    return kb;
}

static void scenario_hostile_flood(void)
{
    enum { ROUNDS = 400 };
    const char *name = "hostile input flood";
    /* one round: overlong CSI (0 events), truncated UTF-8 + 'a' (2), 1000 ESC + 'z' (1000),
     * a 4000-byte paste (4000) */
    static unsigned char round_buf[203 + 3 + 1001 + 4000];
    size_t off = 0, r;
    unsigned char *flood;
    char want[64];
    unsigned long expected = (unsigned long)ROUNDS * 5002ul;
    long rss_before, rss_after;
    char *end;
    size_t pos;

    fprintf(stderr, "[%s]\n", name);
    round_buf[off++] = 0x1B;
    round_buf[off++] = '[';
    memset(round_buf + off, '9', 200);
    off += 200;
    round_buf[off++] = '~';
    round_buf[off++] = 0xE2;
    round_buf[off++] = 0x82;
    round_buf[off++] = 'a';
    memset(round_buf + off, 0x1B, 1000);
    off += 1000;
    round_buf[off++] = 'z';
    memset(round_buf + off, 'p', 4000);
    off += 4000;
    KT_CHECK_EQ(off, sizeof round_buf);

    if (!first_frame(name, NULL)) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    send_keys("#"); /* counting mode: events are counted, not drawn */
    sleep_ms(100);
    flood = (unsigned char *)malloc(sizeof round_buf * ROUNDS);
    for (r = 0; r < ROUNDS; r++) {
        memcpy(flood + r * sizeof round_buf, round_buf, sizeof round_buf);
    }
    /* warm-up: first use of the code paths (and of a sanitizer runtime) is not growth */
    KT_CHECK(send_big(flood, sizeof round_buf * 20));
    send_keys("k");
    sleep_ms(300);
    rss_before = read_rss_kb(S.pid);
    expected += 20ul * 5002ul + 1ul; /* the warm-up rounds and the 'k' are counted too */
    KT_CHECK(send_big(flood, sizeof round_buf * ROUNDS));
    free(flood);
    send_keys("?");
    KT_CHECK(expect("state: count: "));
    pos = S.mark;
    {
        unsigned long got = strtoul((const char *)S.buf + pos, &end, 10);
        snprintf(want, sizeof want, "%lu", expected);
        /* A pause longer than the 25 ms escape timeout in the middle of a sequence (a slow CI
         * host) can only turn an overlong CSI's tail into plain characters, never lose events. */
        KT_CHECK(got >= expected);
        KT_CHECK(got <= expected + expected / 50);
        if (got != expected) {
            fprintf(stderr, "  note: count %lu, expected %s (timing slack)\n", got, want);
        }
    }
    rss_after = read_rss_kb(S.pid);
    fprintf(stderr, "  rss before=%ld kB after=%ld kB\n", rss_before, rss_after);
    KT_CHECK(rss_before > 0 && rss_after > 0);
    KT_CHECK(rss_after - rss_before <= 1024); /* flat: 2 million events, no growth */

    /* still responsive */
    send_keys("k");
    KT_CHECK(expect("state: key 'k'"));
    send_keys("q");
    KT_CHECK(expect(ALT_LEAVE));
    KT_CHECK(wait_exit());
    KT_CHECK(WIFEXITED(S.status) && WEXITSTATUS(S.status) == 0);
    KT_CHECK(termios_restored());
    finish_session();
}

static void scenario_random_garbage(void)
{
    const size_t len = (size_t)2 << 20;
    unsigned char *junk = (unsigned char *)malloc(len);
    uint32_t x = 2463534242u;
    size_t i;
    const char *name = "random garbage";

    fprintf(stderr, "[%s]\n", name);
    for (i = 0; i < len; i++) {
        unsigned char b;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        b = (unsigned char)(x >> 8);
        if ((x & 0x30000u) == 0) {
            b = 0x1B; /* escapes are common */
        }
        if (b == '?') {
            b = '>'; /* '?' ends counting mode: keep it out of the junk */
        }
        junk[i] = b;
    }
    if (!first_frame(name, NULL)) {
        KT_CHECK(0);
        finish_session();
        free(junk);
        return;
    }
    send_keys("#");
    sleep_ms(100);
    KT_CHECK(send_big(junk, len));
    free(junk);
    send_keys("\x1b"); /* leave nothing half-parsed ... */
    sleep_ms(100);     /* ... the lone ESC resolves on its timeout */
    send_keys("?");
    KT_CHECK(expect("state: count: "));
    send_keys("k");
    KT_CHECK(expect("state: key 'k'"));
    send_keys("q");
    KT_CHECK(expect(ALT_LEAVE));
    KT_CHECK(wait_exit());
    KT_CHECK(WIFEXITED(S.status) && WEXITSTATUS(S.status) == 0);
    KT_CHECK(termios_restored());
    finish_session();
}

static void set_size(int cols, int rows)
{
    struct winsize ws;
    memset(&ws, 0, sizeof ws);
    ws.ws_col = (unsigned short)cols;
    ws.ws_row = (unsigned short)rows;
    KT_CHECK(ioctl(S.master, TIOCSWINSZ, &ws) == 0); /* the kernel raises SIGWINCH */
}

static void scenario_resize_edges(void)
{
    const char *name = "resize edge cases";
    int i;
    fprintf(stderr, "[%s]\n", name);
    if (start(100, 30, NULL) != 0 || !expect(ALT_ENTER) || !expect("size: 100x30")) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    set_size(0, 0); /* a tty that reports 0x0: Kuchi falls back to 80x24 */
    KT_CHECK(expect("size: 80x24"));
    set_size(1, 1);
    KT_CHECK(expect("size: 1x1"));
    set_size(65535, 65535);
    KT_CHECK(expect("size: 65535x65535"));
    for (i = 0; i < 200; i++) { /* a burst: only the last size has to win */
        set_size(20 + i, 10 + (i % 50));
    }
    set_size(120, 40);
    KT_CHECK(expect("size: 120x40"));
    send_keys("k");
    KT_CHECK(expect("state: key 'k'")); /* still alive and reading keys after the burst */
    send_keys("q");
    KT_CHECK(expect(ALT_LEAVE));
    KT_CHECK(wait_exit());
    KT_CHECK(WIFEXITED(S.status) && WEXITSTATUS(S.status) == 0);
    KT_CHECK(termios_restored());
    finish_session();
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: %s <helper_open>\n", argv[0]);
        return 2;
    }
    g_helper = argv[1];

    scenario_kill_signal(SIGINT, "SIGINT");
    scenario_kill_signal(SIGQUIT, "SIGQUIT");
    scenario_kill_signal(SIGTERM, "SIGTERM");
    scenario_kill_signal(SIGHUP, "SIGHUP");
    scenario_kill_signal(SIGABRT, "SIGABRT");
    scenario_kill_signal(SIGBUS, "SIGBUS");
    scenario_kill_signal(SIGFPE, "SIGFPE");
    scenario_kill_signal(SIGILL, "SIGILL");
    scenario_kill_signal(SIGSEGV, "SIGSEGV");
    scenario_abort();
    scenario_crash_key("U", "write to a PROT_NONE page", 1);
    scenario_crash_key("O", "stack overflow", 1);
    scenario_unrestorable("SIGKILL", 1);
    scenario_unrestorable("_exit(0)", 0);
    scenario_second_signal_during_restore();
    scenario_restore_on_full_nonblocking_tty(0);
    scenario_restore_on_full_nonblocking_tty(1);
    scenario_hostile_flood();
    scenario_random_garbage();
    scenario_resize_edges();
    return kt_finish("test_pty_kill");
}

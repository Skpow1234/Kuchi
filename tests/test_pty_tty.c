/*
 * Integration test (label: integration, Linux) for kuchi_open_ex(): runs tests/helper_open
 * and examples/confirm inside a pseudo-terminal that is the child's CONTROLLING terminal
 * while the child's stdin is /dev/null (or a pipe) and its stdout is a FILE.
 *
 * Checks, per the 0.2.0 contract:
 *  1. KUCHI_OPEN_CONTROLLING_TTY draws on the pty, reads keys from the pty, handles resize,
 *     and leaves the redirected stdout/stdin untouched.
 *  2. The old kuchi_open() still fails with KUCHI_ERR_NOT_TTY in the same setup.
 *  3. Without a controlling terminal: KUCHI_ERR_NO_TTY, nothing drawn, no terminal mode
 *     changed, and no silent fallback to a tty that happens to be on fds 0/1.
 *  4. The terminal is restored on q, exit() without close (atexit), SIGTERM, SIGHUP, SIGSEGV.
 *  5. KUCHI_OPEN_FDS on a caller-owned fd (not closed by Kuchi; resize found by polling
 *     even without a controlling terminal).
 *  6. examples/confirm end to end: `x=$(confirm "...")`-style use, `cmd | confirm`.
 *
 * Deterministic by construction: every step waits for specific output (with a generous
 * timeout) before sending the next input; nothing depends on sleeping.
 *
 * usage: test_pty_tty <helper_open> <confirm>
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
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define EXPECT_TIMEOUT_MS 8000
#define ALT_ENTER "\x1b[?1049h"
#define ALT_LEAVE "\x1b[?1049l"
#define SENTINEL  "SENTINEL\n"
#define EXTRA_FD  200 /* where KUCHI_OPEN_FDS scenarios put the caller-owned terminal fd */

enum { IN_NULL, IN_SLAVE, IN_PIPE };

typedef struct {
    const char *prog;
    const char *arg1, *arg2, *arg3;
    int         ctty;       /* 1: the pty becomes the controlling terminal */
    int         in_kind;    /* IN_NULL / IN_SLAVE / IN_PIPE (pre-filled with "payload\n") */
    int         out_slave;  /* 1: stdout is the pty slave, 0: a file holding SENTINEL */
    int         extra_fd;   /* >0: also dup the slave to this fd number */
} Spawn;

typedef struct {
    int            master;
    int            slave;   /* kept open by the parent: stable termios view, no EIO */
    pid_t          pid;
    unsigned char  buf[1 << 18];
    size_t         len;
    size_t         mark;    /* expectations match after this offset, in order */
    struct termios orig;
    int            reaped;
    int            status;
    int            inpipe[2];
    char           outpath[64];
    char           errpath[64];
} Session;

static Session S;
static const char *g_helper;
static const char *g_confirm;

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

/* Create a temp file in /tmp and return its path in `path`; -1 on failure. */
static int make_tmp(char *path, size_t cap, const char *tag)
{
    int fd;
    snprintf(path, cap, "/tmp/kuchi-%s-XXXXXX", tag);
    fd = mkstemp(path);
    return fd;
}

static int start(const Spawn *sp)
{
    struct winsize ws;
    int outfd, errfd;

    memset(&S, 0, sizeof S);
    S.inpipe[0] = S.inpipe[1] = -1;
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
    outfd = make_tmp(S.outpath, sizeof S.outpath, "out");
    errfd = make_tmp(S.errpath, sizeof S.errpath, "err");
    if (outfd < 0 || errfd < 0) {
        perror("mkstemp");
        return -1;
    }
    if (write(outfd, SENTINEL, strlen(SENTINEL)) != (ssize_t)strlen(SENTINEL)) {
        perror("write sentinel");
        return -1;
    }
    close(outfd);
    outfd = open(S.outpath, O_WRONLY | O_APPEND); /* like `tool >> file`: shared offset-safe */
    if (outfd < 0) {
        perror("open out");
        return -1;
    }
    if (sp->in_kind == IN_PIPE) {
        if (pipe(S.inpipe) != 0 || write(S.inpipe[1], "payload\n", 8) != 8) {
            perror("pipe");
            return -1;
        }
    }

    S.pid = fork();
    if (S.pid < 0) {
        perror("fork");
        return -1;
    }
    if (S.pid == 0) {
        struct rlimit nocore = {0, 0};
        sigset_t none;
        int devnull = open("/dev/null", O_RDONLY);
        close(S.master);
        setsid(); /* new session: no controlling terminal until TIOCSCTTY */
        if (sp->ctty && ioctl(S.slave, TIOCSCTTY, 0) != 0) {
            _exit(125);
        }
        if (sp->extra_fd > 0) {
            dup2(S.slave, sp->extra_fd);
        }
        /* Order matters: dup2 onto 0/1/2 may overwrite the numbers held above. */
        {
            int in_src = sp->in_kind == IN_SLAVE ? S.slave
                         : sp->in_kind == IN_PIPE ? S.inpipe[0] : devnull;
            int out_src = sp->out_slave ? S.slave : outfd;
            int in_dup = dup(in_src), out_dup = dup(out_src), err_dup = dup(errfd);
            dup2(in_dup, 0);
            dup2(out_dup, 1);
            dup2(err_dup, 2);
            close(in_dup);
            close(out_dup);
            close(err_dup);
        }
        {
            int fd;
            for (fd = 3; fd < 256; fd++) { /* drop every inherited fd except the extra one */
                if (fd != sp->extra_fd) {
                    close(fd);
                }
            }
        }
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        setrlimit(RLIMIT_CORE, &nocore);
        setenv("TERM", "xterm-256color", 1);
        setenv("COLORTERM", "truecolor", 1);
        unsetenv("NO_COLOR");
        execl(sp->prog, sp->prog, sp->arg1, sp->arg2, sp->arg3, (char *)NULL);
        _exit(127);
    }
    close(outfd);
    close(errfd);
    if (S.inpipe[0] >= 0) {
        /* keep the read end: lets the test prove the child did not consume stdin */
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

static int output_contains(const char *needle)
{
    size_t pos;
    return find_from(needle, 0, &pos);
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
    if (S.inpipe[0] >= 0) {
        close(S.inpipe[0]);
    }
    if (S.inpipe[1] >= 0) {
        close(S.inpipe[1]);
    }
    unlink(S.outpath);
    unlink(S.errpath);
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

/* Whole content of a file into buf (NUL-terminated); returns the length. */
static size_t slurp(const char *path, char *buf, size_t cap)
{
    size_t len = 0;
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        buf[0] = '\0';
        return 0;
    }
    for (;;) {
        ssize_t n = read(fd, buf + len, cap - 1 - len);
        if (n <= 0) {
            break;
        }
        len += (size_t)n;
    }
    buf[len] = '\0';
    close(fd);
    return len;
}

static int stdout_untouched(void)
{
    char b[256];
    size_t n = slurp(S.outpath, b, sizeof b);
    return n == strlen(SENTINEL) && strcmp(b, SENTINEL) == 0;
}

static int stderr_contains(const char *needle)
{
    char b[1024];
    slurp(S.errpath, b, sizeof b);
    return strstr(b, needle) != NULL;
}

static int exited_with(int code)
{
    return WIFEXITED(S.status) && WEXITSTATUS(S.status) == code;
}

/* Spawn helper_open in the standard "ctty, stdin=/dev/null, stdout=file" shape and wait for
 * its first frame. */
static int start_ctty_helper(const char *name)
{
    Spawn sp;
    memset(&sp, 0, sizeof sp);
    sp.prog = g_helper;
    sp.arg1 = "ctty";
    sp.ctty = 1;
    sp.in_kind = IN_NULL;
    if (start(&sp) != 0) {
        fprintf(stderr, "%s: cannot start session\n", name);
        return 0;
    }
    return expect(ALT_ENTER) && expect("size: 80x24") && expect("color: 3");
}

/* ---- 1. draw / read / resize on the controlling terminal, stdout is a file ---- */

static void scenario_ctty_keys_resize(void)
{
    struct winsize ws;
    fprintf(stderr, "[ctty: keys + resize, stdout=file, stdin=/dev/null]\n");
    if (!start_ctty_helper("ctty")) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    KT_CHECK(expect("ttyfds: 1 cloexec: 1")); /* a private, close-on-exec tty fd above stderr */
    KT_CHECK(termios_is_raw());
    send_keys("a");
    KT_CHECK(expect("state: key 'a'"));
    send_keys("\x1b[C"); /* an arrow key: another event type, still read from the pty */
    KT_CHECK(expect("state: other"));

    memset(&ws, 0, sizeof ws);
    ws.ws_col = 100;
    ws.ws_row = 30;
    KT_CHECK(ioctl(S.master, TIOCSWINSZ, &ws) == 0); /* SIGWINCH to the foreground group */
    KT_CHECK(expect("state: resize"));
    KT_CHECK(expect("size: 100x30")); /* size queried from the tty fd, not from stdout */

    send_keys("q");
    KT_CHECK(expect(ALT_LEAVE));
    KT_CHECK(wait_exit());
    KT_CHECK(exited_with(0));
    KT_CHECK(termios_restored());
    KT_CHECK(stdout_untouched());                 /* no byte written to the redirected stdout */
    KT_CHECK(stderr_contains("closed ttyfds=0")); /* kuchi_close() released its fd */
    finish_session();
}

/* ---- 2. the old entry point is unchanged ---- */

static void scenario_old_open_still_not_tty(void)
{
    Spawn sp;
    fprintf(stderr, "[old kuchi_open: NOT_TTY with a pty as ctty but stdio redirected]\n");
    memset(&sp, 0, sizeof sp);
    sp.prog = g_helper;
    sp.arg1 = "old";
    sp.ctty = 1;
    sp.in_kind = IN_NULL;
    if (start(&sp) != 0) {
        KT_CHECK(0);
        return;
    }
    KT_CHECK(wait_exit());
    KT_CHECK(exited_with(1));
    KT_CHECK(stderr_contains("rc=-2"));
    KT_CHECK(S.len == 0); /* nothing drawn */
    KT_CHECK(termios_restored());
    KT_CHECK(stdout_untouched());
    finish_session();
}

/* ---- 3. no controlling terminal ---- */

static void scenario_no_ctty(const char *name, int in_kind, int out_slave)
{
    Spawn sp;
    fprintf(stderr, "[no controlling terminal: %s]\n", name);
    memset(&sp, 0, sizeof sp);
    sp.prog = g_helper;
    sp.arg1 = "ctty";
    sp.ctty = 0; /* setsid() only */
    sp.in_kind = in_kind;
    sp.out_slave = out_slave;
    if (start(&sp) != 0) {
        KT_CHECK(0);
        return;
    }
    KT_CHECK(wait_exit());
    KT_CHECK(exited_with(1));
    KT_CHECK(stderr_contains("rc=-7"));                      /* KUCHI_ERR_NO_TTY */
    KT_CHECK(stderr_contains("no controlling terminal"));
    KT_CHECK(S.len == 0);                                    /* nothing drawn anywhere */
    KT_CHECK(termios_restored());                            /* terminal mode untouched */
    if (!out_slave) {
        KT_CHECK(stdout_untouched());
    }
    finish_session();
}

/* ---- 4. restore on exit paths ---- */

static void scenario_atexit(void)
{
    fprintf(stderr, "[ctty: exit() without kuchi_close -> atexit restore]\n");
    if (!start_ctty_helper("atexit")) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    KT_CHECK(termios_is_raw());
    send_keys("x");
    KT_CHECK(expect(ALT_LEAVE));
    KT_CHECK(wait_exit());
    KT_CHECK(exited_with(0));
    KT_CHECK(termios_restored());
    KT_CHECK(stdout_untouched());
    finish_session();
}

static void scenario_signal(const char *name, int sig)
{
    fprintf(stderr, "[ctty: %s]\n", name);
    if (!start_ctty_helper(name)) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    KT_CHECK(termios_is_raw());
    KT_CHECK(kill(S.pid, sig) == 0);
    KT_CHECK(expect(ALT_LEAVE)); /* restore ran inside the signal handler, on the tty fd */
    KT_CHECK(wait_exit());
    KT_CHECK(WIFSIGNALED(S.status) && WTERMSIG(S.status) == sig);
    KT_CHECK(termios_restored());
    KT_CHECK(stdout_untouched());
    finish_session();
}

/* ---- 5. caller-given fds ---- */

static void scenario_fds_extra(void)
{
    Spawn sp;
    struct winsize ws;
    char arg[16];
    fprintf(stderr, "[fds: caller-owned fd %d, no controlling terminal]\n", EXTRA_FD);
    memset(&sp, 0, sizeof sp);
    snprintf(arg, sizeof arg, "%d", EXTRA_FD);
    sp.prog = g_helper;
    sp.arg1 = "fds";
    sp.arg2 = arg;
    sp.arg3 = arg;
    sp.ctty = 0; /* not the controlling terminal: SIGWINCH never reaches us */
    sp.in_kind = IN_NULL;
    sp.extra_fd = EXTRA_FD;
    if (start(&sp) != 0) {
        KT_CHECK(0);
        return;
    }
    if (!expect(ALT_ENTER) || !expect("size: 80x24") || !expect("ttyfds: 1 cloexec: 0")) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    KT_CHECK(termios_is_raw());
    send_keys("k");
    KT_CHECK(expect("state: key 'k'"));
    memset(&ws, 0, sizeof ws);
    ws.ws_col = 90;
    ws.ws_row = 20;
    KT_CHECK(ioctl(S.master, TIOCSWINSZ, &ws) == 0);
    KT_CHECK(expect("size: 90x20")); /* found by polling the size, not by a signal */
    send_keys("q");
    KT_CHECK(expect(ALT_LEAVE));
    KT_CHECK(wait_exit());
    KT_CHECK(exited_with(0));
    KT_CHECK(termios_restored());
    KT_CHECK(stdout_untouched());
    KT_CHECK(stderr_contains("closed ttyfds=1")); /* Kuchi did not close the caller's fd */
    finish_session();
}

static void scenario_fds_stdio_pipe(void)
{
    Spawn sp;
    fprintf(stderr, "[fds: stdout is a file -> NOT_TTY]\n");
    memset(&sp, 0, sizeof sp);
    sp.prog = g_helper;
    sp.arg1 = "fds";
    sp.arg2 = "0";
    sp.arg3 = "1";
    sp.ctty = 1;
    sp.in_kind = IN_NULL;
    if (start(&sp) != 0) {
        KT_CHECK(0);
        return;
    }
    KT_CHECK(wait_exit());
    KT_CHECK(exited_with(1));
    KT_CHECK(stderr_contains("rc=-2"));
    KT_CHECK(S.len == 0);
    KT_CHECK(termios_restored());
    finish_session();
}

/* ---- 6. examples/confirm end to end ---- */

static int start_confirm(const char *prompt, int in_kind, int ctty)
{
    Spawn sp;
    memset(&sp, 0, sizeof sp);
    sp.prog = g_confirm;
    sp.arg1 = prompt;
    sp.ctty = ctty;
    sp.in_kind = in_kind;
    return start(&sp) == 0;
}

static void scenario_confirm(const char *name, const char *keys, int code, const char *stdout_text)
{
    char b[256];
    size_t n;
    fprintf(stderr, "[confirm: %s]\n", name);
    if (!start_confirm("Sure?", IN_NULL, 1) || !expect(ALT_ENTER) || !expect("Sure?") ||
        !expect("[ Yes ]")) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    KT_CHECK(termios_is_raw());
    send_keys(keys);
    KT_CHECK(expect(ALT_LEAVE));
    KT_CHECK(wait_exit());
    KT_CHECK(exited_with(code));
    KT_CHECK(termios_restored());
    n = slurp(S.outpath, b, sizeof b);
    KT_CHECK(n == strlen(SENTINEL) + strlen(stdout_text)); /* sentinel + exactly the answer */
    KT_CHECK(strncmp(b, SENTINEL, strlen(SENTINEL)) == 0);
    KT_CHECK(n >= strlen(SENTINEL) && strcmp(b + strlen(SENTINEL), stdout_text) == 0);
    finish_session();
}

static void scenario_confirm_piped_stdin(void)
{
    char b[64];
    ssize_t n;
    fprintf(stderr, "[confirm: `echo payload | confirm > file` leaves the piped stdin alone]\n");
    if (!start_confirm("Proceed?", IN_PIPE, 1) || !expect(ALT_ENTER) || !expect("Proceed?")) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    send_keys("y");
    KT_CHECK(expect(ALT_LEAVE));
    KT_CHECK(wait_exit());
    KT_CHECK(exited_with(0));
    n = read(S.inpipe[0], b, sizeof b - 1); /* the child's read end shares this pipe */
    KT_CHECK(n == 8 && memcmp(b, "payload\n", 8) == 0);
    finish_session();
}

static void scenario_confirm_sanitizes_prompt(void)
{
    fprintf(stderr, "[confirm: control bytes in the prompt are neutralised]\n");
    if (!start_confirm("A\x1b[31mB", IN_NULL, 1) || !expect(ALT_ENTER) || !expect("A?[31mB")) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    KT_CHECK(!output_contains("A\x1b[31mB"));
    send_keys("n");
    KT_CHECK(expect(ALT_LEAVE));
    KT_CHECK(wait_exit());
    KT_CHECK(exited_with(1));
    finish_session();
}

static void scenario_confirm_no_ctty(void)
{
    fprintf(stderr, "[confirm: no controlling terminal -> exit 2, nothing drawn]\n");
    if (!start_confirm("Sure?", IN_NULL, 0)) {
        KT_CHECK(0);
        return;
    }
    KT_CHECK(wait_exit());
    KT_CHECK(exited_with(2));
    KT_CHECK(stderr_contains("no controlling terminal"));
    KT_CHECK(S.len == 0);
    KT_CHECK(stdout_untouched());
    finish_session();
}

static void scenario_confirm_stdio_flag(void)
{
    Spawn sp;
    fprintf(stderr, "[confirm --stdio: v0.1.0 behaviour, redirected stdout is refused]\n");
    memset(&sp, 0, sizeof sp);
    sp.prog = g_confirm;
    sp.arg1 = "--stdio";
    sp.arg2 = "Sure?";
    sp.ctty = 1;
    sp.in_kind = IN_NULL;
    if (start(&sp) != 0) {
        KT_CHECK(0);
        return;
    }
    KT_CHECK(wait_exit());
    KT_CHECK(exited_with(2));
    KT_CHECK(stderr_contains("not an interactive terminal"));
    KT_CHECK(S.len == 0);
    KT_CHECK(stdout_untouched());
    finish_session();
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: %s <helper_open> <confirm>\n", argv[0]);
        return 2;
    }
    g_helper = argv[1];
    g_confirm = argv[2];

    scenario_ctty_keys_resize();
    scenario_old_open_still_not_tty();
    scenario_no_ctty("stdin=/dev/null, stdout=file", IN_NULL, 0);
    scenario_no_ctty("stdin/stdout are a pty slave but it is not controlling (no fallback)",
                     IN_SLAVE, 1);
    scenario_atexit();
    scenario_signal("SIGTERM", SIGTERM);
    scenario_signal("SIGHUP", SIGHUP);
    scenario_signal("SIGSEGV", SIGSEGV);
    scenario_fds_extra();
    scenario_fds_stdio_pipe();
    scenario_confirm("y answers yes", "y", 0, "yes\n");
    scenario_confirm("n answers no", "n", 1, "no\n");
    scenario_confirm("Enter takes the default (yes)", "\r", 0, "yes\n");
    scenario_confirm("Right + Enter selects no", "\x1b[C\r", 1, "no\n");
    scenario_confirm("lone Esc cancels", "\x1b", 130, "");
    scenario_confirm("Ctrl+C cancels (it is a key, not a signal)", "\x03", 130, "");
    scenario_confirm_piped_stdin();
    scenario_confirm_sanitizes_prompt();
    scenario_confirm_no_ctty();
    scenario_confirm_stdio_flag();
    return kt_finish("test_pty_tty");
}

/*
 * Integration test (label: integration, Linux): runs examples/hello_alt_screen inside a
 * pseudo-terminal, sends keys and a resize, and checks what the demo wrote and that the
 * terminal mode is restored on every exit path (q, Esc, Ctrl+C, SIGTERM, SIGHUP, SIGSEGV).
 *
 * Deterministic by construction: every step waits for specific output (with a generous
 * timeout) before sending the next input; nothing depends on sleeping.
 *
 * usage: test_pty <path-to-hello_alt_screen>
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
#define ALT_ENTER "\x1b[?1049h"
#define ALT_LEAVE "\x1b[?1049l"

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
} Session;

static Session S;
static const char *g_demo;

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

static int start(int cols, int rows)
{
    struct winsize ws;
    memset(&S, 0, sizeof S);
    memset(&ws, 0, sizeof ws);
    ws.ws_col = (unsigned short)cols;
    ws.ws_row = (unsigned short)rows;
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
        setenv("TERM", "xterm-256color", 1);
        setenv("COLORTERM", "truecolor", 1);
        unsetenv("NO_COLOR");
        execl(g_demo, g_demo, (char *)NULL);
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

static int termios_is_raw(void)
{
    struct termios now;
    if (tcgetattr(S.slave, &now) != 0) {
        return 0;
    }
    return (now.c_lflag & (ICANON | ECHO | ISIG)) == 0 && (now.c_iflag & ICRNL) == 0;
}

/* Common start: spawn, wait for alt screen + first frame, check raw mode. */
static int start_and_wait_first_frame(const char *name)
{
    if (start(80, 24) != 0) {
        fprintf(stderr, "%s: cannot start session\n", name);
        return 0;
    }
    if (!expect(ALT_ENTER) || !expect("size: 80x24") || !expect("pos=0,0")) {
        return 0;
    }
    KT_CHECK(termios_is_raw());
    return 1;
}

static void check_clean_exit(const char *name, int expect_status0)
{
    fprintf(stderr, "[%s] checking exit\n", name);
    KT_CHECK(wait_exit());
    if (expect_status0) {
        KT_CHECK(WIFEXITED(S.status) && WEXITSTATUS(S.status) == 0);
    }
    KT_CHECK(termios_restored());
}

static void scenario_keys_and_resize(void)
{
    struct winsize ws;
    const char *name = "keys+resize";
    fprintf(stderr, "[%s]\n", name);
    if (!start_and_wait_first_frame(name)) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    send_keys("\x1b[C");                       /* Right */
    KT_CHECK(expect("pos=1,0"));
    send_keys("\x1b[B");                       /* Down */
    KT_CHECK(expect("pos=1,1"));
    send_keys("\x1b[D");                       /* Left */
    KT_CHECK(expect("pos=0,1"));
    send_keys("\r");                           /* Enter */
    KT_CHECK(expect("last: Enter"));
    send_keys("x");
    KT_CHECK(expect("last: char 'x'"));

    memset(&ws, 0, sizeof ws);
    ws.ws_col = 100;
    ws.ws_row = 30;
    KT_CHECK(ioctl(S.master, TIOCSWINSZ, &ws) == 0); /* kernel raises SIGWINCH */
    KT_CHECK(expect("size: 100x30"));
    KT_CHECK(expect("last: resize 100x30"));

    send_keys("q");
    KT_CHECK(expect(ALT_LEAVE));
    KT_CHECK(expect("hello_alt_screen: done ("));  /* printed on the main screen, after leaving */
    check_clean_exit(name, 1);
    finish_session();
}

static void scenario_quit_key(const char *name, const char *keys)
{
    fprintf(stderr, "[%s]\n", name);
    if (!start_and_wait_first_frame(name)) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    send_keys(keys);
    KT_CHECK(expect(ALT_LEAVE));
    KT_CHECK(expect("hello_alt_screen: done ("));
    check_clean_exit(name, 1);
    finish_session();
}

static void scenario_signal(const char *name, int sig)
{
    fprintf(stderr, "[%s]\n", name);
    if (!start_and_wait_first_frame(name)) {
        KT_CHECK(0);
        finish_session();
        return;
    }
    KT_CHECK(kill(S.pid, sig) == 0);
    KT_CHECK(expect(ALT_LEAVE));              /* restore ran inside the signal handler */
    KT_CHECK(wait_exit());
    KT_CHECK(WIFSIGNALED(S.status) && WTERMSIG(S.status) == sig); /* ...and the signal still killed it */
    KT_CHECK(termios_restored());
    finish_session();
}

static void scenario_not_a_tty(void)
{
    int fds[2];
    pid_t pid;
    char out[512];
    size_t len = 0;
    int status = 0;

    fprintf(stderr, "[not-a-tty]\n");
    if (pipe(fds) != 0) {
        KT_CHECK(0);
        return;
    }
    pid = fork();
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDONLY);
        dup2(devnull, 0);
        dup2(fds[1], 1);
        dup2(fds[1], 2);
        close(fds[0]);
        close(fds[1]);
        execl(g_demo, g_demo, (char *)NULL);
        _exit(127);
    }
    close(fds[1]);
    for (;;) {
        ssize_t n = read(fds[0], out + len, sizeof out - 1 - len);
        if (n <= 0) {
            break;
        }
        len += (size_t)n;
    }
    out[len] = '\0';
    close(fds[0]);
    waitpid(pid, &status, 0);
    KT_CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 1);
    KT_CHECK(strstr(out, "not an interactive terminal") != NULL);
    KT_CHECK(strstr(out, "\x1b[") == NULL); /* wrote no escape sequences to a non-tty */
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: %s <hello_alt_screen>\n", argv[0]);
        return 2;
    }
    g_demo = argv[1];

    scenario_keys_and_resize();
    scenario_quit_key("quit: q", "q");
    scenario_quit_key("quit: lone Esc (timeout path)", "\x1b");
    scenario_quit_key("quit: Ctrl+C as a key", "\x03");
    scenario_signal("SIGTERM", SIGTERM);
    scenario_signal("SIGHUP", SIGHUP);
    scenario_signal("SIGSEGV", SIGSEGV);
    scenario_not_a_tty();
    return kt_finish("test_pty");
}

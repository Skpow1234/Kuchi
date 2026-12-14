/*
 * POSIX tty backend: termios raw input, VT output, SIGWINCH via self-pipe,
 * async-signal-safe restore on fatal signals.
 *
 * Mode change: input is made raw (no echo, no line editing, no ISIG - Ctrl+C
 * and Ctrl+Z arrive as keys; no IXON). Output flags are left alone, so "\n" in
 * a frame still returns to column 0 (OPOST/ONLCR), matching the Windows backend.
 *
 * Which terminal: by default fds 0 (input) and 1 (output); with
 * KUCHI_OPEN_CONTROLLING_TTY a private fd for /dev/tty (O_RDWR | O_NOCTTY | O_CLOEXEC,
 * moved above fd 2) used for both; with KUCHI_OPEN_FDS the caller's fds. Every use below
 * (termios, size, reads, writes, restore) goes through g_in_fd / g_out_fd, never through
 * the literal 0 / 1.
 */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L

#include "kuchi_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#ifndef O_CLOEXEC
#error "Kuchi needs POSIX.1-2008 O_CLOEXEC"
#endif

#define TTY_DEFAULT_PATH "/dev/tty"
#define SIZE_POLL_MS     50 /* KUCHI_OPEN_FDS: the tty may not be ours, so SIGWINCH may not come */

/* Restore writes that hit EAGAIN (the application left the tty O_NONBLOCK and its output
 * queue is full) wait up to RESTORE_WAIT_MS per try, RESTORE_TRIES tries without progress
 * (about 2 s), then give up: a wedged terminal must not hang process exit forever. */
#define RESTORE_WAIT_MS  100
#define RESTORE_TRIES    20

/* Stack for the fatal-signal handlers when the opening thread has none (a stack overflow
 * raises SIGSEGV and the handler could not run on the exhausted stack). 64 KiB: the handler
 * needs a few hundred bytes. */
#define ALTSTACK_SIZE    65536

/* Signals after which we restore the terminal and then die with the default action. */
static const int k_fatal_sigs[] = {
    SIGINT, SIGTERM, SIGHUP, SIGQUIT,
    SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL
};
#define NFATAL ((int)(sizeof k_fatal_sigs / sizeof k_fatal_sigs[0]))

/* Signals that other processes send us (as opposed to faults of our own code). They are
 * blocked while a restore runs, so a second one cannot interrupt a restore that is in
 * progress and kill the process half-way (see restore_blocked() and fatal_handler()). */
static const int k_async_sigs[] = { SIGINT, SIGTERM, SIGHUP, SIGQUIT };
#define NASYNC ((int)(sizeof k_async_sigs / sizeof k_async_sigs[0]))

static KuchiTerm *volatile g_term = NULL;
static volatile int g_in_fd = -1;                /* read by the signal handler */
static volatile int g_out_fd = -1;
static int g_owns_fd = 0;                        /* g_in_fd == g_out_fd was opened by us */
static int g_poll_size = 0;                      /* re-query the size periodically */
static const char *g_tty_path = TTY_DEFAULT_PATH;
static struct termios g_saved;
static volatile sig_atomic_t g_mode_changed = 0; /* raw mode applied, restore pending */
static volatile int g_wake_w = -1;               /* SIGWINCH self-pipe, write end */
static int g_wake_r = -1;
static struct sigaction g_old_winch;
static struct sigaction g_old_fatal[NFATAL];
static unsigned char g_fatal_installed[NFATAL];
static int g_winch_installed = 0;
static unsigned char g_altstack[ALTSTACK_SIZE];
static int g_altstack_installed = 0;             /* g_altstack is this thread's signal stack */

/* ---- restore (async-signal-safe: write, poll, tcsetattr only) ---- */

static void write_best_effort(const char *s, size_t len)
{
    int stalls = 0;
    while (len > 0) {
        ssize_t n = write(g_out_fd, s, len);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if ((errno == EAGAIN || errno == EWOULDBLOCK) && stalls < RESTORE_TRIES) {
                struct pollfd p;
                p.fd = g_out_fd;
                p.events = POLLOUT;
                p.revents = 0;
                (void)poll(&p, 1, RESTORE_WAIT_MS);
                stalls++;
                continue;
            }
            return;
        }
        stalls = 0;
        s += n;
        len -= (size_t)n;
    }
}

static void restore_now(void)
{
    KuchiTerm *t;
    char seq[KUCHI_RESTORE_MAX];
    size_t n;

    if (!g_mode_changed) {
        return;
    }
    g_mode_changed = 0;
    t = g_term;
    /* One buffer, one write: [sync end] + (alt screen restore | reset). A frame in flight never
     * leaves the terminal inside a synchronized-update block. */
    n = kuchi_restore_sequence(t, seq, sizeof seq);
    write_best_effort(seq, n);
    if (t != NULL) {
        t->in_sync = 0;
        t->alt_active = 0;
    }
    (void)tcsetattr(g_in_fd, TCSAFLUSH, &g_saved);
}

/* restore_now() with the externally sent fatal signals blocked: a SIGTERM that arrives while
 * close / atexit is restoring stays pending until the restore is complete (its handler then
 * finds nothing left to do and just re-raises). Without this the handler would see the
 * restore "already started" and kill the process before the terminal modes were reset. */
static void restore_blocked(void)
{
    sigset_t block, old;
    int i;

    sigemptyset(&block);
    for (i = 0; i < NASYNC; i++) {
        sigaddset(&block, k_async_sigs[i]);
    }
    (void)sigprocmask(SIG_BLOCK, &block, &old);
    restore_now();
    (void)sigprocmask(SIG_SETMASK, &old, NULL);
}

static void fatal_handler(int sig)
{
    /* Installed with SA_RESETHAND | SA_NODEFER: the disposition is already default. */
    restore_now();
    raise(sig);
}

static void winch_handler(int sig)
{
    int saved_errno = errno;
    int fd = g_wake_w;
    (void)sig;
    if (fd >= 0) {
        char c = 'w';
        ssize_t r = write(fd, &c, 1); /* pipe is non-blocking; a full pipe is fine */
        (void)r;
    }
    errno = saved_errno;
}

void kuchi_plat_restore(KuchiTerm *t)
{
    (void)t;
    restore_blocked();
}

/* ---- open / close ---- */

static int set_nonblock_cloexec(int fd)
{
    int fl = fcntl(fd, F_GETFL);
    int fdfl = fcntl(fd, F_GETFD);
    if (fl < 0 || fdfl < 0) {
        return -1;
    }
    if (fcntl(fd, F_SETFL, fl | O_NONBLOCK) < 0 || fcntl(fd, F_SETFD, fdfl | FD_CLOEXEC) < 0) {
        return -1;
    }
    return 0;
}

static void uninstall_handlers(void)
{
    int i;
    for (i = 0; i < NFATAL; i++) {
        if (g_fatal_installed[i]) {
            (void)sigaction(k_fatal_sigs[i], &g_old_fatal[i], NULL);
            g_fatal_installed[i] = 0;
        }
    }
    if (g_winch_installed) {
        (void)sigaction(SIGWINCH, &g_old_winch, NULL);
        g_winch_installed = 0;
    }
    if (g_altstack_installed) {
        stack_t cur;
        /* Only take down the stack if it is still ours (the application may have replaced it). */
        if (sigaltstack(NULL, &cur) == 0 && cur.ss_sp == (void *)g_altstack) {
            stack_t off;
            memset(&off, 0, sizeof off);
            off.ss_flags = SS_DISABLE;
            (void)sigaltstack(&off, NULL);
        }
        g_altstack_installed = 0;
    }
    g_wake_w = -1;
    if (g_wake_r >= 0) {
        close(g_wake_r);
        g_wake_r = -1;
    }
}

int kuchi_plat_query_size(int *cols, int *rows)
{
    struct winsize ws;
    if (ioctl(g_out_fd, TIOCGWINSZ, &ws) != 0) {
        return -1;
    }
    *cols = ws.ws_col > 0 ? ws.ws_col : 80;
    *rows = ws.ws_row > 0 ? ws.ws_row : 24;
    return 0;
}

int kuchi_plat_vt_active(void)
{
    return 1; /* a tty is a VT-style terminal by definition here; TERM refines the color level */
}

void kuchi_plat_set_tty_path(const char *path)
{
    g_tty_path = path != NULL ? path : TTY_DEFAULT_PATH;
}

static void release_fds(void)
{
    if (g_owns_fd && g_out_fd >= 0) {
        (void)close(g_out_fd);
    }
    g_owns_fd = 0;
    g_in_fd = -1;
    g_out_fd = -1;
    g_poll_size = 0;
}

/* Open the controlling terminal. Returns an fd >= 3 (so a later dup2 onto 0/1/2 by the
 * application cannot clobber it) or a negative KuchiError. */
static int open_controlling_tty(void)
{
    int fd = open(g_tty_path, O_RDWR | O_NOCTTY | O_CLOEXEC);
    int hi;

    if (fd < 0) {
        /* ENXIO (no controlling terminal), ENOENT, EACCES, ...: no usable terminal. */
        return (errno == EMFILE || errno == ENFILE) ? KUCHI_ERR_IO : KUCHI_ERR_NO_TTY;
    }
    if (!isatty(fd)) {
        close(fd);
        return KUCHI_ERR_NO_TTY;
    }
    hi = fcntl(fd, F_DUPFD_CLOEXEC, 3);
    close(fd);
    return hi >= 0 ? hi : KUCHI_ERR_IO;
}

int kuchi_plat_open(KuchiTerm *t, const KuchiOpenOptions *opts)
{
    struct termios raw;
    struct sigaction sa;
    int pipefd[2];
    int i;

    if (opts->flags & KUCHI_OPEN_CONTROLLING_TTY) {
        int fd = open_controlling_tty();
        if (fd < 0) {
            return fd; /* nothing opened, nothing written, no mode touched */
        }
        g_in_fd = fd;
        g_out_fd = fd;
        g_owns_fd = 1;
    } else if (opts->flags & KUCHI_OPEN_FDS) {
        if (!isatty(opts->in_fd) || !isatty(opts->out_fd)) {
            return KUCHI_ERR_NOT_TTY;
        }
        g_in_fd = opts->in_fd;
        g_out_fd = opts->out_fd;
        g_poll_size = 1;
    } else {
        if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
            return KUCHI_ERR_NOT_TTY;
        }
        g_in_fd = STDIN_FILENO;
        g_out_fd = STDOUT_FILENO;
    }

    if (tcgetattr(g_in_fd, &g_saved) != 0) {
        release_fds();
        return KUCHI_ERR_IO;
    }
    if (kuchi_plat_query_size(&t->cols, &t->rows) != 0) {
        t->cols = 80;
        t->rows = 24;
    }
    if (pipe(pipefd) != 0) {
        release_fds();
        return KUCHI_ERR_IO;
    }
    if (set_nonblock_cloexec(pipefd[0]) != 0 || set_nonblock_cloexec(pipefd[1]) != 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        release_fds();
        return KUCHI_ERR_IO;
    }
    g_wake_r = pipefd[0];
    g_wake_w = pipefd[1];
    g_term = t;

    memset(&sa, 0, sizeof sa);
    sigemptyset(&sa.sa_mask);
    sa.sa_handler = winch_handler;
    if (sigaction(SIGWINCH, &sa, &g_old_winch) == 0) {
        g_winch_installed = 1;
    }
    /* A signal stack for this thread if it has none, so a stack overflow (SIGSEGV) can still be
     * handled. An application-provided stack (or the sanitizer's) is left alone and used. */
    {
        stack_t cur;
        if (sigaltstack(NULL, &cur) == 0 && (cur.ss_flags & SS_DISABLE) != 0) {
            stack_t ours;
            memset(&ours, 0, sizeof ours);
            ours.ss_sp = g_altstack;
            ours.ss_size = sizeof g_altstack;
            if (sigaltstack(&ours, NULL) == 0) {
                g_altstack_installed = 1;
            }
        }
    }
    /* Do not steal signals the application handles or ignores itself. */
    for (i = 0; i < NFATAL; i++) {
        struct sigaction cur;
        int j;
        if (sigaction(k_fatal_sigs[i], NULL, &cur) != 0 || cur.sa_handler != SIG_DFL ||
            (cur.sa_flags & SA_SIGINFO) != 0) {
            continue;
        }
        memset(&sa, 0, sizeof sa);
        sigemptyset(&sa.sa_mask);
        /* While the handler restores, the other externally sent fatal signals wait: otherwise
         * a second signal would interrupt the restore, find it "already started" and kill the
         * process with the terminal still raw. (The handler's own signal stays unblocked:
         * SA_NODEFER, so its raise() below terminates the process at once.) */
        for (j = 0; j < NASYNC; j++) {
            if (k_async_sigs[j] != k_fatal_sigs[i]) {
                sigaddset(&sa.sa_mask, k_async_sigs[j]);
            }
        }
        sa.sa_handler = fatal_handler;
        sa.sa_flags = SA_RESETHAND | SA_NODEFER | SA_ONSTACK;
        if (sigaction(k_fatal_sigs[i], &sa, &g_old_fatal[i]) == 0) {
            g_fatal_installed[i] = 1;
        }
    }

    raw = g_saved;
    raw.c_iflag &= ~(tcflag_t)(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
    raw.c_lflag &= ~(tcflag_t)(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    raw.c_cflag &= ~(tcflag_t)(CSIZE | PARENB);
    raw.c_cflag |= CS8;
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;

    g_mode_changed = 1; /* from here on, handlers restore g_saved */
    if (tcsetattr(g_in_fd, TCSAFLUSH, &raw) != 0) {
        g_mode_changed = 0;
        uninstall_handlers();
        g_term = NULL;
        release_fds();
        return KUCHI_ERR_IO;
    }
    return KUCHI_OK;
}

void kuchi_plat_close(KuchiTerm *t)
{
    kuchi_plat_restore(t);
    uninstall_handlers();
    g_term = NULL;
    t->alt_active = 0;
    t->in_sync = 0;
    release_fds(); /* closes the fd only if Kuchi opened it (controlling-tty mode) */
}
/* ---- I/O ---- */

int64_t kuchi_plat_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int kuchi_plat_write(const char *buf, size_t len)
{
    while (len > 0) {
        ssize_t n = write(g_out_fd, buf, len);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                struct pollfd p;
                p.fd = g_out_fd;
                p.events = POLLOUT;
                p.revents = 0;
                (void)poll(&p, 1, -1);
                continue;
            }
            return KUCHI_ERR_IO;
        }
        buf += n;
        len -= (size_t)n;
    }
    return KUCHI_OK;
}

int kuchi_plat_read(KuchiTerm *t, unsigned char *buf, size_t cap, int timeout_ms)
{
    const int64_t start = kuchi_plat_now_ms();

    for (;;) {
        struct pollfd fds[2];
        int wait = timeout_ms;
        int sliced = 0;
        int r;

        if (timeout_ms > 0) {
            int64_t left = timeout_ms - (kuchi_plat_now_ms() - start);
            wait = left > 0 ? (int)left : 0;
        }
        if (g_poll_size && (wait < 0 || wait > SIZE_POLL_MS)) {
            wait = SIZE_POLL_MS; /* caller-given fds: do not rely on SIGWINCH alone */
            sliced = 1;
        }
        fds[0].fd = g_in_fd;
        fds[0].events = POLLIN;
        fds[0].revents = 0;
        fds[1].fd = g_wake_r;
        fds[1].events = POLLIN;
        fds[1].revents = 0;

        r = poll(fds, 2, wait);
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (fds[1].revents & POLLIN) {
            char drain[16];
            while (read(g_wake_r, drain, sizeof drain) > 0) {
            }
            t->resize_pending = 1;
        }
        if (fds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            ssize_t n = read(g_in_fd, buf, cap);
            if (n > 0) {
                return (int)n;
            }
            if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
                /* With VMIN=0 a read of 0 after POLLIN means EOF / hangup. */
                if (!t->resize_pending) {
                    return -1;
                }
            }
        }
        if (g_poll_size) {
            int cols, rows;
            if (kuchi_plat_query_size(&cols, &rows) == 0 && (cols != t->cols || rows != t->rows)) {
                t->resize_pending = 1;
            }
        }
        if (t->resize_pending) {
            return 0;
        }
        if (r == 0 && timeout_ms >= 0 && !sliced) {
            return 0;
        }
        if (timeout_ms >= 0 && kuchi_plat_now_ms() - start >= timeout_ms) {
            return 0;
        }
    }
}

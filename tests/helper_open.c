/*
 * Test helper for tests/test_pty_tty.c (not a unit test, not installed).
 *
 * usage: helper_open old               kuchi_open()                        (v0.1.0 behaviour)
 *        helper_open ctty              kuchi_open_ex(KUCHI_OPEN_CONTROLLING_TTY)
 *        helper_open fds <in> <out>    kuchi_open_ex(KUCHI_OPEN_FDS, in, out)
 *
 * It never writes to stdout. On success it draws a small status frame on the terminal it
 * opened and then reacts to keys:
 *   q  leave the alt screen, kuchi_close(), exit 0
 *   x  exit(0) WITHOUT closing (the atexit restore path)
 *   s  pretend a synchronized-update frame is in flight, then raise(SIGTERM)
 *   S  same, then exit(0) without kuchi_close()
 *   h  hide the text cursor (0.3.0), then keep running: the restore paths must show it again
 *   0.4.0 (kill / crash restore checklist and hostile-input scenarios, POSIX only):
 *   A  abort()                      U  write through a NULL pointer (SIGSEGV)
 *   O  endless recursion (stack overflow: the handler needs the alternate signal stack)
 *   E  _exit(0): no atexit hook, no restore (documents that this path cannot be restored)
 *   F  present() a 1 MiB frame (blocks in write() while nobody reads the pty)
 *   N  set the tty O_NONBLOCK and fill its output queue until write() says EAGAIN (needs fd 1
 *      to be the pty: mode "old"); a later restore write then meets a full, non-blocking tty
 *   #  counting mode on: events are counted, nothing is drawn;  ?  draws "count: <n>" and
 *      leaves counting mode (used to push megabytes of hostile input through a real pty)
 *   anything else: redraws "state: key '<c>'"; a resize redraws "state: resize"
 * On failure it prints "open failed rc=<code>: <message>" to stderr and exits 1.
 */
#ifndef _WIN32
#define _DEFAULT_SOURCE /* MAP_ANONYMOUS for the 'U' key */
#define _POSIX_C_SOURCE 200809L
#endif

#include "kuchi_internal.h" /* test only: KuchiTerm fields (in_sync) for the 's' / 'S' keys */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

#ifndef _WIN32
/* Endless recursion with a real frame per call (not optimizable into a loop). */
static volatile int g_stop_recursing = 0; /* never set: only keeps the compiler from proving it */

static int blow_stack(int depth)
{
    volatile char pad[2048];
    if (g_stop_recursing) {
        return depth;
    }
    pad[0] = (char)depth;
    pad[sizeof pad - 1] = (char)(depth >> 8);
    return blow_stack(depth + 1) + pad[0] + pad[sizeof pad - 1];
}

/* Fill the tty's output queue without ever blocking: O_NONBLOCK, write until EAGAIN. */
static void wedge_output(void)
{
    char junk[1024];
    int fl = fcntl(STDOUT_FILENO, F_GETFL);

    memset(junk, ' ', sizeof junk);
    if (fl < 0 || fcntl(STDOUT_FILENO, F_SETFL, fl | O_NONBLOCK) < 0) {
        return;
    }
    for (;;) {
        ssize_t n = write(STDOUT_FILENO, junk, sizeof junk);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            break; /* EAGAIN: the queue is full */
        }
    }
}
#endif

/* Count terminal descriptors above stderr (Kuchi's private /dev/tty fd) and how many of
 * them are close-on-exec. */
static void count_tty_fds(int *total, int *cloexec)
{
    *total = 0;
    *cloexec = 0;
#ifndef _WIN32
    {
        int fd;
        for (fd = 3; fd < 256; fd++) {
            if (isatty(fd)) {
                int fl = fcntl(fd, F_GETFD);
                (*total)++;
                if (fl >= 0 && (fl & FD_CLOEXEC)) {
                    (*cloexec)++;
                }
            }
        }
    }
#endif
}

static void draw(KuchiTerm *t, const char *state)
{
    char buf[512];
    int cols, rows, tty, cx, n;
    KuchiCaps caps = {KUCHI_COLOR_NONE, 0};

    kuchi_size(t, &cols, &rows);
    count_tty_fds(&tty, &cx);
    (void)kuchi_caps(t, &caps);
    n = snprintf(buf, sizeof buf,
                 "state: %s\x1b[K\r\nsize: %dx%d\x1b[K\r\ncolor: %d sync: %d\x1b[K\r\n"
                 "ttyfds: %d cloexec: %d\x1b[K\x1b[J",
                 state, cols, rows, (int)caps.color, caps.sync_update, tty, cx);
    if (n > 0 && (size_t)n < sizeof buf) {
        (void)kuchi_present(t, buf, (size_t)n);
    }
}

int main(int argc, char **argv)
{
    KuchiTerm *t = NULL;
    KuchiOpenOptions o;
    KuchiEvent ev;
    int rc;
    int counting = 0;
    unsigned long counted = 0;

    if (argc < 2) {
        fprintf(stderr, "usage: helper_open old|ctty|fds <in> <out>\n");
        return 2;
    }
    memset(&o, 0, sizeof o);
    if (strcmp(argv[1], "old") == 0) {
        rc = kuchi_open(&t);
    } else if (strcmp(argv[1], "ctty") == 0) {
        o.flags = KUCHI_OPEN_CONTROLLING_TTY;
        rc = kuchi_open_ex(&t, &o);
    } else if (strcmp(argv[1], "fds") == 0 && argc == 4) {
        o.flags = KUCHI_OPEN_FDS;
        o.in_fd = atoi(argv[2]);
        o.out_fd = atoi(argv[3]);
        rc = kuchi_open_ex(&t, &o);
    } else {
        fprintf(stderr, "usage: helper_open old|ctty|fds <in> <out>\n");
        return 2;
    }
    if (rc != KUCHI_OK) {
        fprintf(stderr, "open failed rc=%d: %s\n", rc, kuchi_strerror(rc));
        return 1;
    }

    kuchi_enter_alt(t);
    draw(t, "ready");
    for (;;) {
        char state[48];
        rc = kuchi_poll(t, &ev, -1);
        if (rc < 0) {
            break;
        }
        if (rc == 0) {
            continue;
        }
        if (counting && !(ev.type == KUCHI_EVENT_KEY && ev.key == KUCHI_KEY_CHAR &&
                          ev.mods == 0 && ev.codepoint == '?')) {
            counted++;
            continue;
        }
        if (ev.type == KUCHI_EVENT_RESIZE) {
            draw(t, "resize");
            continue;
        }
        if (ev.type == KUCHI_EVENT_KEY && ev.key == KUCHI_KEY_CHAR && ev.mods == 0) {
            if (ev.codepoint == 'q') {
                break;
            }
#ifndef _WIN32
            if (ev.codepoint == 'A') {
                abort();
            }
            if (ev.codepoint == 'U') {
                /* A real memory fault: write to a PROT_NONE page. (A NULL store would be
                 * intercepted by UBSan, which then _exit()s without any restore.) */
                volatile char *nowhere = (volatile char *)mmap(NULL, 4096, PROT_NONE,
                                                               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
                if (nowhere != (volatile char *)MAP_FAILED) {
                    *nowhere = 1;
                }
            }
            if (ev.codepoint == 'O') {
                exit(blow_stack(0));
            }
            if (ev.codepoint == 'E') {
                _exit(0);
            }
            if (ev.codepoint == 'N') {
                wedge_output();
                continue;
            }
#endif
            if (ev.codepoint == 'F') {
                const size_t big = (size_t)1 << 20;
                char *frame = (char *)malloc(big);
                if (frame != NULL) {
                    memset(frame, 'f', big);
                    (void)kuchi_present(t, frame, big);
                    free(frame);
                }
                continue;
            }
            if (ev.codepoint == '#') {
                counting = 1;
                counted = 0;
                continue;
            }
            if (ev.codepoint == '?') {
                char msg[48];
                snprintf(msg, sizeof msg, "count: %lu", counted);
                counting = 0;
                draw(t, msg);
                continue;
            }
            if (ev.codepoint == 'x') {
                exit(0); /* no kuchi_close(): the atexit hook must restore the terminal */
            }
#ifndef _WIN32
            if (ev.codepoint == 's' || ev.codepoint == 'S') {
                /* Simulate "a synchronized-update frame is in flight": the restore path must
                 * write CSI ?2026 l. 's' dies by SIGTERM, 'S' by exit() (atexit hook). */
                t->in_sync = 1;
                if (ev.codepoint == 's') {
                    raise(SIGTERM);
                }
                exit(0);
            }
#endif
            if (ev.codepoint == 'h') {
                (void)kuchi_cursor_show(t, 0); /* hidden: every exit path must show it again */
                draw(t, "cursor hidden");
                continue;
            }
            snprintf(state, sizeof state, "key '%c'", (int)(ev.codepoint & 0x7F));
        } else {
            snprintf(state, sizeof state, "other");
        }
        draw(t, state);
    }
    kuchi_leave_alt(t);
    kuchi_close(t);
    {
        int tty, cx;
        count_tty_fds(&tty, &cx);
        fprintf(stderr, "closed ttyfds=%d\n", tty); /* 0: kuchi_close() released its fd */
    }
    return rc < 0 ? 1 : 0;
}

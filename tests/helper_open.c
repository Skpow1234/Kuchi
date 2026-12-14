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
 *   anything else: redraws "state: key '<c>'"; a resize redraws "state: resize"
 * On failure it prints "open failed rc=<code>: <message>" to stderr and exits 1.
 */
#include "kuchi_internal.h" /* test only: KuchiTerm fields (in_sync) for the 's' / 'S' keys */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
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
        if (ev.type == KUCHI_EVENT_RESIZE) {
            draw(t, "resize");
            continue;
        }
        if (ev.type == KUCHI_EVENT_KEY && ev.key == KUCHI_KEY_CHAR && ev.mods == 0) {
            if (ev.codepoint == 'q') {
                break;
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

/*
 * confirm - the Kuchi 0.2.0 demo: a yes/no prompt that works when stdin/stdout are not
 * terminals, because it talks to the controlling terminal (kuchi_open_ex with
 * KUCHI_OPEN_CONTROLLING_TTY) and keeps stdout for its result.
 *
 *   answer=$(confirm "Delete everything?")      # the prompt is drawn on the terminal
 *   echo data | confirm "Proceed?" > result.txt # stdin and stdout may be redirected
 *
 * Keys: y / n answer, Left / Right / Tab move the selection, Enter takes it,
 *       Esc / q / Ctrl+C cancel.
 * stdout: "yes" or "no" plus a newline (nothing on cancel). Nothing else is ever written
 *         to stdout; messages go to stderr.
 * Exit status: 0 yes, 1 no, 130 cancelled, 2 no usable terminal / other error.
 *
 * `confirm --stdio ...` uses plain kuchi_open() instead (stdin and stdout must then be the
 * terminal), to show the v0.1.0 behaviour.
 */
#include <kuchi/kuchi.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EXIT_YES    0
#define EXIT_NO     1
#define EXIT_CANCEL 130
#define EXIT_ERROR  2

/* Copy the prompt, replacing control bytes: a prompt may come from untrusted text and
 * kuchi_present() writes frames verbatim (see docs/security.md). */
static void sanitize(char *dst, size_t cap, const char *src)
{
    size_t i = 0;
    for (; src[i] != '\0' && i + 1 < cap; i++) {
        unsigned char c = (unsigned char)src[i];
        dst[i] = (c < 0x20 || c == 0x7F) ? '?' : (char)c;
    }
    dst[i] = '\0';
}

static void draw(KuchiTerm *t, const char *prompt, int yes_selected)
{
    char frame[1024];
    char text[512];
    int cols, rows, n;

    kuchi_size(t, &cols, &rows);
    sanitize(text, sizeof text, prompt);
    if (cols > 6 && (size_t)(cols - 4) < strlen(text)) {
        text[cols - 4] = '\0'; /* clip to the width */
    }
    n = snprintf(frame, sizeof frame,
                 "\x1b[K\r\n  %s\x1b[K\r\n\x1b[K\r\n  %s[ Yes ]\x1b[0m  %s[ No ]\x1b[0m\x1b[K\r\n"
                 "\x1b[K\r\n  y / n, arrows + Enter, Esc cancels\x1b[K\x1b[J",
                 text, yes_selected ? "\x1b[7m" : "", yes_selected ? "" : "\x1b[7m");
    if (n > 0 && (size_t)n < sizeof frame) {
        (void)kuchi_present(t, frame, (size_t)n);
    }
}

int main(int argc, char **argv)
{
    KuchiTerm *t = NULL;
    KuchiOpenOptions o;
    KuchiEvent ev;
    const char *prompt = "Are you sure?";
    int use_stdio = 0;
    int yes_selected = 1;
    int result = EXIT_CANCEL;
    int rc;

    if (argc > 1 && strcmp(argv[1], "--stdio") == 0) {
        use_stdio = 1;
        argc--;
        argv++;
    }
    if (argc > 1) {
        prompt = argv[1];
    }

    memset(&o, 0, sizeof o);
    o.flags = KUCHI_OPEN_CONTROLLING_TTY;
    rc = use_stdio ? kuchi_open(&t) : kuchi_open_ex(&t, &o);
    if (rc != KUCHI_OK) {
        fprintf(stderr, "confirm: cannot open the terminal: %s\n", kuchi_strerror(rc));
        return EXIT_ERROR;
    }

    kuchi_enter_alt(t);
    draw(t, prompt, yes_selected);
    for (;;) {
        rc = kuchi_poll(t, &ev, -1);
        if (rc < 0) {
            result = EXIT_ERROR;
            break;
        }
        if (rc == 0) {
            continue;
        }
        if (ev.type == KUCHI_EVENT_KEY) {
            const int plain = ev.key == KUCHI_KEY_CHAR && ev.mods == 0;
            const int ctrl_c = ev.key == KUCHI_KEY_CHAR && (ev.mods & KUCHI_MOD_CTRL) &&
                               ev.codepoint == 'c';
            if (ev.key == KUCHI_KEY_ESC || ctrl_c || (plain && ev.codepoint == 'q')) {
                result = EXIT_CANCEL;
                break;
            }
            if (plain && (ev.codepoint == 'y' || ev.codepoint == 'Y')) {
                result = EXIT_YES;
                break;
            }
            if (plain && (ev.codepoint == 'n' || ev.codepoint == 'N')) {
                result = EXIT_NO;
                break;
            }
            if (ev.key == KUCHI_KEY_ENTER) {
                result = yes_selected ? EXIT_YES : EXIT_NO;
                break;
            }
            if (ev.key == KUCHI_KEY_LEFT) {
                yes_selected = 1;
            } else if (ev.key == KUCHI_KEY_RIGHT) {
                yes_selected = 0;
            } else if (ev.key == KUCHI_KEY_TAB) {
                yes_selected = !yes_selected;
            }
        }
        draw(t, prompt, yes_selected);
    }
    kuchi_leave_alt(t);
    kuchi_close(t); /* terminal restored before the result is printed */

    if (result == EXIT_YES) {
        fputs("yes\n", stdout);
    } else if (result == EXIT_NO) {
        fputs("no\n", stdout);
    }
    if (fflush(stdout) != 0 && (result == EXIT_YES || result == EXIT_NO)) {
        return EXIT_ERROR;
    }
    return result;
}

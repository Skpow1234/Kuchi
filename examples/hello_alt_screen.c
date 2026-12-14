/*
 * hello_alt_screen - the Kuchi M0 demo.
 *
 * Enters the alternate screen, draws a frame (an ANSI string built here and handed
 * to kuchi_present in one call) and redraws on every key or resize.
 *   arrows move the marker, Enter cycles its colour,
 *   q / Esc / Ctrl+C quit (the terminal is restored either way).
 *
 * 0.3.0: the frame reports the detected color level ("color: ...") and whether
 * kuchi_present wraps frames in a synchronized update ("sync: on|off"; see
 * docs/support-matrix.md; force with KUCHI_SYNC=0/1, KUCHI_COLOR=none|16|256|truecolor).
 * The text cursor is hidden while the demo runs and always restored.
 */
#include <kuchi/kuchi.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* UTF-8 box drawing, spelled as bytes so the source stays ASCII. */
#define BOX_H  "\xe2\x94\x80"
#define BOX_V  "\xe2\x94\x82"
#define BOX_TL "\xe2\x94\x8c"
#define BOX_TR "\xe2\x94\x90"
#define BOX_BL "\xe2\x94\x94"
#define BOX_BR "\xe2\x94\x98"

typedef struct {
    char  *p;
    size_t len, cap;
    int    failed;
} Buf;

static void buf_add(Buf *b, const char *s, size_t n)
{
    if (b->failed) {
        return;
    }
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 1024;
        char *np;
        while (cap < b->len + n + 1) {
            cap *= 2;
        }
        np = (char *)realloc(b->p, cap);
        if (np == NULL) {
            b->failed = 1;
            return;
        }
        b->p = np;
        b->cap = cap;
    }
    memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = '\0';
}

static void buf_str(Buf *b, const char *s)
{
    buf_add(b, s, strlen(s));
}

static void buf_repeat(Buf *b, const char *s, int count)
{
    int i;
    for (i = 0; i < count; i++) {
        buf_str(b, s);
    }
}

/* One text line, clipped to the terminal width, cleared to end of line. */
static void put_text(Buf *b, int cols, const char *text, int last)
{
    char tmp[256];
    snprintf(tmp, sizeof tmp, "%.*s", cols < 255 ? cols : 255, text);
    buf_str(b, tmp);
    buf_str(b, "\x1b[K");
    if (!last) {
        buf_str(b, "\r\n"); /* never after the last row: that would scroll */
    }
}

static const char *color_name(KuchiColorLevel lvl)
{
    switch (lvl) {
    case KUCHI_COLOR_16:  return "16";
    case KUCHI_COLOR_256: return "256";
    case KUCHI_COLOR_TRUE: return "truecolor";
    default:              return "none";
    }
}

static void marker_sgr(char *out, size_t n, KuchiColorLevel lvl, int idx)
{
    static const int rgb[4][3] = {{255, 95, 95}, {95, 215, 95}, {95, 175, 255}, {255, 215, 95}};
    static const int c256[4] = {203, 77, 75, 221};
    idx &= 3;
    switch (lvl) {
    case KUCHI_COLOR_TRUE:
        snprintf(out, n, "\x1b[1;38;2;%d;%d;%dm", rgb[idx][0], rgb[idx][1], rgb[idx][2]);
        break;
    case KUCHI_COLOR_256:
        snprintf(out, n, "\x1b[1;38;5;%dm", c256[idx]);
        break;
    case KUCHI_COLOR_16:
        snprintf(out, n, "\x1b[1;%dm", 31 + idx);
        break;
    default:
        snprintf(out, n, "\x1b[1;7m"); /* no colour: bold + reverse */
        break;
    }
}

static void describe(char *out, size_t n, const KuchiEvent *ev)
{
    static const char *const names[] = {
        "None", "Char", "Enter", "Tab", "Backspace", "Esc", "Up", "Down", "Left", "Right",
        "Home", "End", "PageUp", "PageDown", "Insert", "Delete"
    };
    if (ev->type == KUCHI_EVENT_RESIZE) {
        snprintf(out, n, "resize %dx%d", ev->cols, ev->rows);
    } else if (ev->type != KUCHI_EVENT_KEY) {
        snprintf(out, n, "-");
    } else if (ev->key == KUCHI_KEY_CHAR && (ev->mods & KUCHI_MOD_CTRL)) {
        snprintf(out, n, "Ctrl+%c", (int)ev->codepoint);
    } else if (ev->key == KUCHI_KEY_CHAR && ev->codepoint < 0x7F) {
        snprintf(out, n, "char '%c'", (int)ev->codepoint);
    } else if (ev->key == KUCHI_KEY_CHAR) {
        snprintf(out, n, "char U+%04X", (unsigned)ev->codepoint);
    } else if (ev->key >= KUCHI_KEY_F1) {
        snprintf(out, n, "F%d", (int)(ev->key - KUCHI_KEY_F1) + 1);
    } else {
        snprintf(out, n, "%s", names[ev->key]);
    }
}

static void draw(KuchiTerm *t, const char *last, int mx, int my, int color_idx)
{
    Buf b = {NULL, 0, 0, 0};
    char line[256];
    char sgr[48];
    int cols, rows, y, iw, ih;
    KuchiColorLevel lvl = kuchi_color_level(t);

    kuchi_size(t, &cols, &rows);
    if (cols < 30 || rows < 10) {
        snprintf(line, sizeof line, "terminal too small (%dx%d); need 30x10", cols, rows);
        put_text(&b, cols, line, 1);
        buf_str(&b, "\x1b[J");
        if (!b.failed) {
            kuchi_present(t, b.p, b.len);
        }
        free(b.p);
        return;
    }
    iw = cols - 2;
    ih = rows - 8;
    if (mx >= iw) mx = iw - 1;
    if (my >= ih) my = ih - 1;

    snprintf(line, sizeof line, "\x1b[7m Kuchi %d.%d.%d - hello_alt_screen ",
             KUCHI_VERSION_MAJOR, KUCHI_VERSION_MINOR, KUCHI_VERSION_PATCH);
    buf_str(&b, line);
    buf_str(&b, "\x1b[0m\x1b[K\r\n\x1b[K\r\n");
    {
        KuchiCaps caps = {KUCHI_COLOR_NONE, 0};
        (void)kuchi_caps(t, &caps);
        snprintf(line, sizeof line, "size: %dx%d   color: %s   sync: %s", cols, rows,
                 color_name(lvl), caps.sync_update ? "on" : "off");
    }
    put_text(&b, cols, line, 0);
    snprintf(line, sizeof line, "last: %s", last);
    put_text(&b, cols, line, 0);
    snprintf(line, sizeof line, "pos=%d,%d", mx, my);
    put_text(&b, cols, line, 0);
    put_text(&b, cols, "arrows move, Enter changes color, q / Esc / Ctrl+C quit", 0);

    buf_str(&b, BOX_TL);
    buf_repeat(&b, BOX_H, iw);
    buf_str(&b, BOX_TR "\x1b[K\r\n");
    marker_sgr(sgr, sizeof sgr, lvl, color_idx);
    for (y = 0; y < ih; y++) {
        buf_str(&b, BOX_V);
        if (y == my) {
            buf_repeat(&b, " ", mx);
            buf_str(&b, sgr);
            buf_str(&b, "@\x1b[0m");
            buf_repeat(&b, " ", iw - mx - 1);
        } else {
            buf_repeat(&b, " ", iw);
        }
        buf_str(&b, BOX_V "\x1b[K\r\n");
    }
    buf_str(&b, BOX_BL);
    buf_repeat(&b, BOX_H, iw);
    buf_str(&b, BOX_BR "\x1b[J"); /* last row: no newline (it would scroll); clear the rest */

    if (!b.failed) {
        kuchi_present(t, b.p, b.len); /* one call, one write */
    }
    free(b.p);
}

int main(void)
{
    KuchiTerm *t = NULL;
    KuchiEvent ev;
    char last[64] = "-";
    int mx = 0, my = 0, color_idx = 0, keys = 0, rc;

    rc = kuchi_open(&t);
    if (rc != KUCHI_OK) {
        fprintf(stderr, "hello_alt_screen: cannot open terminal: %s\n", kuchi_strerror(rc));
        return 1;
    }
    kuchi_enter_alt(t);
    kuchi_cursor_show(t, 0); /* the marker is the cursor; kuchi_close() always shows it again */
    draw(t, last, mx, my, color_idx);

    for (;;) {
        int cols, rows;
        rc = kuchi_poll(t, &ev, -1);
        if (rc < 0) {
            break;
        }
        if (rc == 0) {
            continue;
        }
        describe(last, sizeof last, &ev);
        if (ev.type == KUCHI_EVENT_KEY) {
            keys++;
            if (ev.key == KUCHI_KEY_ESC ||
                (ev.key == KUCHI_KEY_CHAR && ev.mods == 0 && ev.codepoint == 'q') ||
                (ev.key == KUCHI_KEY_CHAR && (ev.mods & KUCHI_MOD_CTRL) && ev.codepoint == 'c')) {
                break;
            }
            kuchi_size(t, &cols, &rows);
            if (ev.key == KUCHI_KEY_LEFT && mx > 0) mx--;
            if (ev.key == KUCHI_KEY_RIGHT && mx < cols - 3) mx++;
            if (ev.key == KUCHI_KEY_UP && my > 0) my--;
            if (ev.key == KUCHI_KEY_DOWN && my < rows - 9) my++;
            if (ev.key == KUCHI_KEY_ENTER) color_idx++;
        }
        draw(t, last, mx, my, color_idx);
    }

    kuchi_cursor_show(t, 1);
    kuchi_leave_alt(t);
    kuchi_close(t);
    printf("hello_alt_screen: done (%d keys)\n", keys);
    return rc < 0 ? 1 : 0;
}

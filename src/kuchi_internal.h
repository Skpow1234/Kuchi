/* Internal: shared state and the platform backend interface. Not installed. */
#ifndef KUCHI_INTERNAL_H
#define KUCHI_INTERNAL_H

#include "kuchi/kuchi.h"
#include "kuchi_input.h"

#include <signal.h>

#define KUCHI_IN_BUF_SIZE     256
#define KUCHI_ESC_TIMEOUT_MS  25

/* Terminal control strings (plain VT, identical on every backend). */
#define KUCHI_SEQ_ALT_ENTER   "\x1b[?1049h\x1b[2J\x1b[H"
#define KUCHI_SEQ_ALT_LEAVE   "\x1b[?1049l"
#define KUCHI_SEQ_HOME        "\x1b[H"
/* Written on restore: reset SGR, show cursor (a frame may have hidden it). */
#define KUCHI_SEQ_RESET       "\x1b[0m\x1b[?25h"

struct KuchiTerm {
    int                  cols, rows;
    KuchiColorLevel      color;
    volatile sig_atomic_t alt_active;   /* read by async restore paths */
    int                  resize_pending;
    int64_t              last_byte_ms;  /* when the last input byte arrived */

    KuchiInputParser     parser;
    unsigned char        in[KUCHI_IN_BUF_SIZE];
    size_t               in_head, in_len;
    KuchiEvent           queued;        /* second event produced by one byte */
    int                  has_queued;

    char                *out;           /* present() scratch buffer */
    size_t               out_cap;
};

/* ---- capability inference (kuchi_caps.c) ---- */

/* Pure: any argument may be NULL. */
KuchiColorLevel kuchi_caps_infer_color(const char *no_color, const char *term,
                                       const char *colorterm, const char *wt_session,
                                       int is_windows);
/* Reads the environment and calls kuchi_caps_infer_color(). */
KuchiColorLevel kuchi_caps_detect_color(void);

/* ---- platform backend (kuchi_posix_tty.c / kuchi_win_vt.c) ----
 * Only one terminal is open at a time; backends keep their state in statics so
 * that signal / console-control handlers can restore it. */

/* Pick the terminal per opts (already validated by the core; flags 0 = stdin/stdout),
 * verify it is a tty, save modes, enter raw/VT mode, install restore hooks, set
 * t->cols/rows. On failure nothing is left changed or open. */
int     kuchi_plat_open(KuchiTerm *t, const KuchiOpenOptions *opts);
/* Idempotent and best-effort async-safe: restore modes (and leave the alt screen if
 * t->alt_active). Does not free anything. */
void    kuchi_plat_restore(KuchiTerm *t);
/* kuchi_plat_restore() plus release of hooks/handles. */
void    kuchi_plat_close(KuchiTerm *t);
int     kuchi_plat_write(const char *buf, size_t len);
/* Wait up to timeout_ms (<0 = forever) for bytes. Returns >0 bytes read into buf,
 * 0 on timeout (or when t->resize_pending was set), <0 on error / input closed. */
int     kuchi_plat_read(KuchiTerm *t, unsigned char *buf, size_t cap, int timeout_ms);
int     kuchi_plat_query_size(int *cols, int *rows); /* 0 on success */
int64_t kuchi_plat_now_ms(void);                     /* monotonic */

#ifndef _WIN32
/* Test seam (POSIX only, not public): path opened for KUCHI_OPEN_CONTROLLING_TTY instead
 * of "/dev/tty"; NULL restores the default. Lets unit tests exercise the open/failure
 * paths deterministically without depending on the test runner's terminal. */
void    kuchi_plat_set_tty_path(const char *path);
#endif

#endif /* KUCHI_INTERNAL_H */

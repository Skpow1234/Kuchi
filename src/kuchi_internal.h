/* Internal: shared state and the platform backend interface. Not installed. */
#ifndef KUCHI_INTERNAL_H
#define KUCHI_INTERNAL_H

#include "kuchi/kuchi.h"
#include "kuchi_input.h"

#include <signal.h>

#define KUCHI_IN_BUF_SIZE     256  /* bytes read from the terminal per read; never grows */
#define KUCHI_ESC_TIMEOUT_MS  25

/* Terminal control strings (plain VT, identical on every backend). */
#define KUCHI_SEQ_ALT_ENTER   "\x1b[?1049h\x1b[2J\x1b[H"
#define KUCHI_SEQ_ALT_LEAVE   "\x1b[?1049l"
#define KUCHI_SEQ_HOME        "\x1b[H"
/* Written on restore: reset SGR, show cursor (a frame may have hidden it). */
#define KUCHI_SEQ_RESET       "\x1b[0m\x1b[?25h"
#define KUCHI_SEQ_CURSOR_SHOW "\x1b[?25h"
#define KUCHI_SEQ_CURSOR_HIDE "\x1b[?25l"
/* Synchronized update (CSI ?2026): begin / end of one atomic frame. */
#define KUCHI_SEQ_SYNC_BEGIN  "\x1b[?2026h"
#define KUCHI_SEQ_SYNC_END    "\x1b[?2026l"
/* Restore when the alt screen is active: the cursor is made visible again AFTER leaving it,
 * so it does not matter whether a terminal ties DECTCEM to the screen. */
#define KUCHI_SEQ_RESTORE_ALT KUCHI_SEQ_RESET KUCHI_SEQ_ALT_LEAVE KUCHI_SEQ_CURSOR_SHOW
/* Longest restore string kuchi_restore_sequence() can produce: sync end + the alt-screen
 * restore (the longer of the two alternatives). Sized for a stack buffer in a signal handler. */
#define KUCHI_RESTORE_MAX     (sizeof(KUCHI_SEQ_SYNC_END) - 1 + sizeof(KUCHI_SEQ_RESTORE_ALT) - 1)

/* Compile-time check usable in every C standard / compiler Kuchi supports (no _Static_assert). */
#define KUCHI_STATIC_ASSERT(name, cond) typedef char kuchi_static_assert_##name[(cond) ? 1 : -1]

struct KuchiTerm {
    int                  cols, rows;
    KuchiCaps            caps;          /* color level + sync support, set at open */
    volatile sig_atomic_t alt_active;   /* read by async restore paths */
    volatile sig_atomic_t in_sync;      /* a sync block may be open: restore must close it */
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

/* The environment as seen by the inference: every field may be NULL (= unset). Tests fill it
 * with fixture values; kuchi_caps_env_read() fills it from the real environment (or from the
 * hook installed with kuchi_caps_set_getenv()). The pointers are borrowed. */
typedef struct KuchiEnv {
    const char *no_color;        /* NO_COLOR */
    const char *term;            /* TERM */
    const char *colorterm;       /* COLORTERM */
    const char *term_program;    /* TERM_PROGRAM */
    const char *wt_session;      /* WT_SESSION (Windows Terminal) */
    const char *kitty_window_id; /* KITTY_WINDOW_ID */
    const char *tmux;            /* TMUX */
    const char *sty;             /* STY (GNU screen) */
    const char *kuchi_color;     /* KUCHI_COLOR override */
    const char *kuchi_sync;      /* KUCHI_SYNC override */
    int         is_windows;      /* the Windows backend is in use */
    int         win_vt;          /* Windows: VT output processing is enabled on the console */
} KuchiEnv;

/* Why kuchi_caps_infer_sync() decided what it decided (for tests and docs). */
typedef enum {
    KUCHI_SYNC_UNKNOWN = 0,   /* off: terminal not recognised (safe default) */
    KUCHI_SYNC_DENIED,        /* off: deny-list (dumb, linux, multiplexer, Apple Terminal) */
    KUCHI_SYNC_ALLOWED,       /* on: allow-list */
    KUCHI_SYNC_FORCED_ON,     /* on: KUCHI_SYNC=1 */
    KUCHI_SYNC_FORCED_OFF     /* off: KUCHI_SYNC=0 */
} KuchiSyncWhy;

/* Pure functions of a KuchiEnv. */
KuchiColorLevel kuchi_caps_infer_color_env(const KuchiEnv *e);
int             kuchi_caps_infer_sync(const KuchiEnv *e, KuchiSyncWhy *why); /* why may be NULL */
void            kuchi_caps_infer(const KuchiEnv *e, KuchiCaps *out);

/* Reads the environment (through the getenv hook) into *e. win_vt: Windows VT-mode result
 * (kuchi_plat_vt_active()); pass 1 on POSIX. */
void kuchi_caps_env_read(KuchiEnv *e, int win_vt);

/* Test seam (not public): replace getenv() for kuchi_caps_env_read(); NULL restores it. */
typedef const char *(*KuchiGetenvFn)(const char *name);
void kuchi_caps_set_getenv(KuchiGetenvFn fn);

/* M0 compatibility wrappers (kept; tests use the first one). Pure: any argument may be NULL. */
KuchiColorLevel kuchi_caps_infer_color(const char *no_color, const char *term,
                                       const char *colorterm, const char *wt_session,
                                       int is_windows);
/* Reads the environment and infers the color level (VT assumed on). */
KuchiColorLevel kuchi_caps_detect_color(void);

/* ---- output seam (kuchi_core.c) ----
 * Every byte the core writes to the terminal goes through kuchi_core_write(), which calls
 * kuchi_plat_write() unless a hook is installed. Unit tests install a capturing hook and
 * drive kuchi_present() / kuchi_cursor_show() / kuchi_enter_alt() on a KuchiTerm that was
 * never opened (e.g. a calloc'd one), with no terminal. Not public API. */
typedef int (*KuchiWriteHook)(const char *buf, size_t len);
void kuchi_core_set_write_hook(KuchiWriteHook hook); /* NULL restores the platform write */
int  kuchi_core_write(const char *buf, size_t len);

/* ---- input / clock / size seam (kuchi_core.c; 0.4.0) ----
 * kuchi_poll() reads bytes, the clock and the terminal size only through kuchi_core_read(),
 * kuchi_core_now_ms() and kuchi_core_query_size(). They call the platform backend unless a
 * hook is installed, so unit tests can drive kuchi_poll() on a KuchiTerm that was never
 * opened with scripted byte chunks, a fake clock and fake sizes. A NULL member of the hook
 * table means "use the platform function". Not public API. */
typedef struct KuchiIoHooks {
    int     (*read)(KuchiTerm *t, unsigned char *buf, size_t cap, int timeout_ms); /* as kuchi_plat_read */
    int64_t (*now_ms)(void);
    int     (*query_size)(int *cols, int *rows);                                   /* 0 on success */
} KuchiIoHooks;
void    kuchi_core_set_io_hooks(const KuchiIoHooks *hooks); /* NULL restores all platform calls */
int     kuchi_core_read(KuchiTerm *t, unsigned char *buf, size_t cap, int timeout_ms);
int64_t kuchi_core_now_ms(void);
int     kuchi_core_query_size(int *cols, int *rows);

/* ---- restore string (kuchi_core.c; 0.4.0) ----
 * The exact bytes every restore path (close, atexit, fatal signal, console-control handler)
 * writes, in ONE buffer so a signal cannot cut it in the middle:
 *   [ESC[?2026l if t->in_sync] then (t->alt_active ? KUCHI_SEQ_RESTORE_ALT : KUCHI_SEQ_RESET).
 * t == NULL gives KUCHI_SEQ_RESET (the minimum that is always safe). Returns the length, or 0
 * when buf is NULL or cap is smaller than the string. Does not modify *t and is
 * async-signal-safe (reads two flags, copies bytes, no libc calls). */
size_t kuchi_restore_sequence(const KuchiTerm *t, char *buf, size_t cap);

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
/* Nonzero when the opened terminal interprets VT sequences (POSIX: always; Windows: the
 * console has ENABLE_VIRTUAL_TERMINAL_PROCESSING on, which kuchi_plat_open() requires). */
int     kuchi_plat_vt_active(void);
int64_t kuchi_plat_now_ms(void);                     /* monotonic */

#ifndef _WIN32
/* Test seam (POSIX only, not public): path opened for KUCHI_OPEN_CONTROLLING_TTY instead
 * of "/dev/tty"; NULL restores the default. Lets unit tests exercise the open/failure
 * paths deterministically without depending on the test runner's terminal. */
void    kuchi_plat_set_tty_path(const char *path);
#endif

#endif /* KUCHI_INTERNAL_H */

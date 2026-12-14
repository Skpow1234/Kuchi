/*
 * Kuchi - terminal I/O layer (C17, no dependencies).
 *
 * The only public header. API status: experimental (see docs/contract.md).
 *
 * v0.1.0 presents an ANSI string buffer: kuchi_present() writes a UTF-8 byte
 * string containing ANSI/VT sequences to the terminal verbatim (preceded by
 * cursor-home). There is no cell grid, no diffing and no parsing of the string.
 *
 * Threading: a KuchiTerm is used from one thread at a time. Only one KuchiTerm
 * may be open per process at once.
 *
 * v0.2.0 adds kuchi_open_ex(): open the controlling terminal (or caller-given fds)
 * instead of stdin/stdout, so Kuchi works when those are pipes or files.
 */
#ifndef KUCHI_KUCHI_H
#define KUCHI_KUCHI_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Keep in sync with project(Kuchi VERSION ...) in CMakeLists.txt (checked at configure time). */
#define KUCHI_VERSION_MAJOR 0
#define KUCHI_VERSION_MINOR 2
#define KUCHI_VERSION_PATCH 0

/* Result codes: 0 on success, negative on failure. Names are provisional (experimental).
 * Existing values never change; new codes are only appended. */
typedef enum {
    KUCHI_OK              =  0,
    KUCHI_ERR_ARG         = -1, /* bad argument */
    KUCHI_ERR_NOT_TTY     = -2, /* the stdin/stdout (or caller-given) fds are not terminals */
    KUCHI_ERR_NOMEM       = -3,
    KUCHI_ERR_IO          = -4, /* read/write/ioctl failure, or input closed */
    KUCHI_ERR_UNSUPPORTED = -5, /* terminal cannot do VT processing */
    KUCHI_ERR_STATE       = -6, /* another terminal is already open */
    KUCHI_ERR_NO_TTY      = -7  /* (0.2.0) KUCHI_OPEN_CONTROLLING_TTY: no controlling terminal
                                   (/dev/tty, CONIN$/CONOUT$) could be opened or it is not a tty */
} KuchiError;

typedef enum {
    KUCHI_COLOR_NONE = 0,
    KUCHI_COLOR_16,
    KUCHI_COLOR_256,
    KUCHI_COLOR_TRUE
} KuchiColorLevel;

typedef enum {
    KUCHI_EVENT_NONE = 0,
    KUCHI_EVENT_KEY,
    KUCHI_EVENT_RESIZE
} KuchiEventType;

typedef enum {
    KUCHI_KEY_NONE = 0,
    KUCHI_KEY_CHAR,      /* printable character or ctrl+letter; see KuchiEvent.codepoint */
    KUCHI_KEY_ENTER,
    KUCHI_KEY_TAB,
    KUCHI_KEY_BACKSPACE,
    KUCHI_KEY_ESC,
    KUCHI_KEY_UP,
    KUCHI_KEY_DOWN,
    KUCHI_KEY_LEFT,
    KUCHI_KEY_RIGHT,
    KUCHI_KEY_HOME,
    KUCHI_KEY_END,
    KUCHI_KEY_PAGE_UP,
    KUCHI_KEY_PAGE_DOWN,
    KUCHI_KEY_INSERT,
    KUCHI_KEY_DELETE,
    KUCHI_KEY_F1, KUCHI_KEY_F2, KUCHI_KEY_F3, KUCHI_KEY_F4,
    KUCHI_KEY_F5, KUCHI_KEY_F6, KUCHI_KEY_F7, KUCHI_KEY_F8,
    KUCHI_KEY_F9, KUCHI_KEY_F10, KUCHI_KEY_F11, KUCHI_KEY_F12
} KuchiKey;

/* Modifier bits for KuchiEvent.mods. */
#define KUCHI_MOD_SHIFT 1u
#define KUCHI_MOD_ALT   2u
#define KUCHI_MOD_CTRL  4u

/*
 * Event shape is provisional. Callers own their KuchiEvent.
 *   KEY:    key, mods; for KUCHI_KEY_CHAR also codepoint (Unicode scalar value).
 *           Ctrl+C arrives as KUCHI_KEY_CHAR, codepoint 'c', mods KUCHI_MOD_CTRL.
 *           Malformed UTF-8 input yields U+FFFD.
 *   RESIZE: cols, rows (new size).
 */
typedef struct KuchiEvent KuchiEvent;
struct KuchiEvent {
    KuchiEventType type;
    KuchiKey       key;
    uint32_t       codepoint;
    unsigned       mods;
    int            cols;
    int            rows;
};

typedef struct KuchiTerm KuchiTerm;

/*
 * Open the terminal on stdin/stdout: raw input, VT output. Fails with
 * KUCHI_ERR_NOT_TTY if either is not an interactive terminal (see kuchi_open_ex()
 * below for the controlling-terminal alternative). The previous
 * terminal modes are restored by kuchi_close(), at exit (atexit), and on a
 * best-effort basis on fatal signals / console control events.
 */
int  kuchi_open(KuchiTerm **out);

/*
 * (0.2.0) kuchi_open() with options; use it when stdin/stdout may not be terminals
 * (`x=$(tool)`, `cmd | tool`, `tool > file`). opts == NULL, or opts->flags == 0, behaves
 * exactly like kuchi_open(). Flags (mutually exclusive; unknown bits are KUCHI_ERR_ARG):
 *
 *   KUCHI_OPEN_CONTROLLING_TTY
 *       Open the process's controlling terminal (/dev/tty on POSIX; CONIN$ and CONOUT$ on
 *       Windows) and use it for BOTH input and output. The state of fds 0, 1 and 2 is
 *       ignored and they are never read, written or modified: stdout stays free for the
 *       tool's real output. Kuchi owns the opened descriptor/handles and closes them in
 *       kuchi_close(). Fails with KUCHI_ERR_NO_TTY if there is no controlling terminal
 *       or it cannot be opened; nothing is written and no terminal mode is changed.
 *
 *   KUCHI_OPEN_FDS
 *       Use opts->in_fd for input and opts->out_fd for output (they may be equal). Both
 *       must be open terminals, else KUCHI_ERR_NOT_TTY (negative fd: KUCHI_ERR_ARG).
 *       The caller keeps ownership: Kuchi never closes them, and they must stay open
 *       until kuchi_close(). On Windows the ints are CRT file descriptors, converted
 *       with _get_osfhandle().
 *
 * Everything else (one terminal per process, restore guarantees, KUCHI_ERR_UNSUPPORTED,
 * KUCHI_ERR_STATE, ...) is as for kuchi_open(). Zero-initialise the struct
 * (KuchiOpenOptions o = {0};) so fields added later default to 0.
 */
#define KUCHI_OPEN_CONTROLLING_TTY 1u
#define KUCHI_OPEN_FDS             2u

typedef struct KuchiOpenOptions KuchiOpenOptions;
struct KuchiOpenOptions {
    unsigned flags;   /* KUCHI_OPEN_* bits */
    int      in_fd;   /* used only with KUCHI_OPEN_FDS */
    int      out_fd;  /* used only with KUCHI_OPEN_FDS */
};

int  kuchi_open_ex(KuchiTerm **out, const KuchiOpenOptions *opts);

/* Restores terminal state (leaving the alt screen if active) and frees t. NULL is ignored. */
void kuchi_close(KuchiTerm *t);

/* Both are idempotent: entering twice or leaving when not entered is a no-op. */
int  kuchi_enter_alt(KuchiTerm *t);
int  kuchi_leave_alt(KuchiTerm *t);

KuchiColorLevel kuchi_color_level(const KuchiTerm *t);
void kuchi_size(const KuchiTerm *t, int *cols, int *rows);

/*
 * Wait up to timeout_ms (negative = forever, 0 = do not block) for one event.
 * Returns 1 and fills *ev, 0 on timeout, or a negative KuchiError.
 */
int  kuchi_poll(KuchiTerm *t, KuchiEvent *ev, int timeout_ms);

/*
 * Write `frame` (len bytes, UTF-8 containing ANSI/VT sequences) verbatim to the
 * terminal, preceded by cursor-home, as a single write. The string is neither
 * parsed nor validated nor diffed. Kuchi does not retain the pointer.
 */
int  kuchi_present(KuchiTerm *t, const char *frame, size_t len);

/* Static description of a KuchiError value. */
const char *kuchi_strerror(int code);

#ifdef __cplusplus
}
#endif

#endif /* KUCHI_KUCHI_H */

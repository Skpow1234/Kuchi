/* Platform-independent core: lifecycle, alt screen, poll loop, present. */
#include "kuchi_internal.h"

#include <stdlib.h>
#include <string.h>

/* The single open terminal; used only by the atexit hook. */
static KuchiTerm *g_active = NULL;
static int g_atexit_registered = 0;
static KuchiWriteHook g_write_hook = NULL; /* unit-test seam, see kuchi_internal.h */

void kuchi_core_set_write_hook(KuchiWriteHook hook)
{
    g_write_hook = hook;
}

int kuchi_core_write(const char *buf, size_t len)
{
    return g_write_hook != NULL ? g_write_hook(buf, len) : kuchi_plat_write(buf, len);
}

/* ---- input / clock / size seam (unit-test hooks, see kuchi_internal.h) ---- */

static KuchiIoHooks g_io_hooks; /* all members NULL = platform */

void kuchi_core_set_io_hooks(const KuchiIoHooks *hooks)
{
    memset(&g_io_hooks, 0, sizeof g_io_hooks);
    if (hooks != NULL) {
        g_io_hooks = *hooks;
    }
}

int kuchi_core_read(KuchiTerm *t, unsigned char *buf, size_t cap, int timeout_ms)
{
    return g_io_hooks.read != NULL ? g_io_hooks.read(t, buf, cap, timeout_ms)
                                   : kuchi_plat_read(t, buf, cap, timeout_ms);
}

int64_t kuchi_core_now_ms(void)
{
    return g_io_hooks.now_ms != NULL ? g_io_hooks.now_ms() : kuchi_plat_now_ms();
}

int kuchi_core_query_size(int *cols, int *rows)
{
    return g_io_hooks.query_size != NULL ? g_io_hooks.query_size(cols, rows)
                                         : kuchi_plat_query_size(cols, rows);
}

/* ---- limits that must hold (checked at compile time) ---- */

/* One poll() read must fit the parser's worst case, and the parser state must stay small. */
KUCHI_STATIC_ASSERT(in_buf_not_tiny, KUCHI_IN_BUF_SIZE >= 32);
KUCHI_STATIC_ASSERT(in_buf_is_bounded, KUCHI_IN_BUF_SIZE <= 4096);
KUCHI_STATIC_ASSERT(seq_cap_is_bounded, KUCHI_INPUT_MAX_SEQ >= 8 && KUCHI_INPUT_MAX_SEQ <= 256);
KUCHI_STATIC_ASSERT(one_byte_two_events, KUCHI_INPUT_MAX_EVENTS == 2);

/* ---- restore string ---- */

size_t kuchi_restore_sequence(const KuchiTerm *t, char *buf, size_t cap)
{
    static const char sync_end[] = KUCHI_SEQ_SYNC_END;
    static const char with_alt[] = KUCHI_SEQ_RESTORE_ALT;
    static const char plain[] = KUCHI_SEQ_RESET;
    const int sync = t != NULL && t->in_sync != 0;
    const char *body = (t != NULL && t->alt_active != 0) ? with_alt : plain;
    const size_t body_len = (t != NULL && t->alt_active != 0) ? sizeof with_alt - 1 : sizeof plain - 1;
    const size_t need = (sync ? sizeof sync_end - 1 : 0) + body_len;
    size_t off = 0;
    size_t i;

    if (buf == NULL || cap < need) {
        return 0;
    }
    if (sync) {
        for (i = 0; i < sizeof sync_end - 1; i++) {
            buf[off++] = sync_end[i];
        }
    }
    for (i = 0; i < body_len; i++) {
        buf[off++] = body[i];
    }
    return off;
}

static void kuchi_atexit_restore(void)
{
    if (g_active != NULL) {
        kuchi_plat_restore(g_active);
    }
}

const char *kuchi_strerror(int code)
{
    switch (code) {
    case KUCHI_OK:              return "ok";
    case KUCHI_ERR_ARG:         return "invalid argument";
    case KUCHI_ERR_NOT_TTY:     return "stdin/stdout is not an interactive terminal";
    case KUCHI_ERR_NOMEM:       return "out of memory";
    case KUCHI_ERR_IO:          return "terminal I/O error";
    case KUCHI_ERR_UNSUPPORTED: return "terminal does not support VT processing";
    case KUCHI_ERR_STATE:       return "a terminal is already open";
    case KUCHI_ERR_NO_TTY:      return "no controlling terminal available";
    default:                    return "unknown error";
    }
}

static int open_with(KuchiTerm **out, const KuchiOpenOptions *opts)
{
    KuchiTerm *t;
    int rc;

    if (out == NULL) {
        return KUCHI_ERR_ARG;
    }
    *out = NULL;
    if (opts->flags & ~(KUCHI_OPEN_CONTROLLING_TTY | KUCHI_OPEN_FDS)) {
        return KUCHI_ERR_ARG; /* unknown flag bits */
    }
    if ((opts->flags & KUCHI_OPEN_CONTROLLING_TTY) && (opts->flags & KUCHI_OPEN_FDS)) {
        return KUCHI_ERR_ARG; /* mutually exclusive */
    }
    if ((opts->flags & KUCHI_OPEN_FDS) && (opts->in_fd < 0 || opts->out_fd < 0)) {
        return KUCHI_ERR_ARG;
    }
    if (g_active != NULL) {
        return KUCHI_ERR_STATE;
    }
    if (!g_atexit_registered) {
        if (atexit(kuchi_atexit_restore) != 0) {
            return KUCHI_ERR_NOMEM; /* restore is a guarantee: refuse to open without the hook */
        }
        g_atexit_registered = 1;
    }
    t = (KuchiTerm *)calloc(1, sizeof *t);
    if (t == NULL) {
        return KUCHI_ERR_NOMEM;
    }
    kuchi_input_init(&t->parser);

    rc = kuchi_plat_open(t, opts);
    if (rc != KUCHI_OK) {
        free(t);
        return rc;
    }
    {
        /* Only for a terminal that was verified and put into VT mode (never before). */
        KuchiEnv env;
        kuchi_caps_env_read(&env, kuchi_plat_vt_active());
        kuchi_caps_infer(&env, &t->caps);
    }
    t->last_byte_ms = kuchi_plat_now_ms();
    g_active = t;
    *out = t;
    return KUCHI_OK;
}

int kuchi_open(KuchiTerm **out)
{
    static const KuchiOpenOptions defaults = {0u, 0, 0};
    return open_with(out, &defaults);
}

int kuchi_open_ex(KuchiTerm **out, const KuchiOpenOptions *opts)
{
    static const KuchiOpenOptions defaults = {0u, 0, 0};
    return open_with(out, opts != NULL ? opts : &defaults);
}

void kuchi_close(KuchiTerm *t)
{
    if (t == NULL) {
        return;
    }
    kuchi_plat_close(t);
    if (g_active == t) {
        g_active = NULL;
    }
    free(t->out);
    free(t);
}

int kuchi_enter_alt(KuchiTerm *t)
{
    int rc;
    if (t == NULL) {
        return KUCHI_ERR_ARG;
    }
    if (t->alt_active) {
        return KUCHI_OK;
    }
    t->alt_active = 1; /* set first: a signal mid-write must still leave the alt screen */
    rc = kuchi_core_write(KUCHI_SEQ_ALT_ENTER, sizeof(KUCHI_SEQ_ALT_ENTER) - 1);
    if (rc != KUCHI_OK) {
        t->alt_active = 0;
    }
    return rc;
}

int kuchi_leave_alt(KuchiTerm *t)
{
    int rc;
    if (t == NULL) {
        return KUCHI_ERR_ARG;
    }
    if (!t->alt_active) {
        return KUCHI_OK;
    }
    rc = kuchi_core_write(KUCHI_SEQ_ALT_LEAVE, sizeof(KUCHI_SEQ_ALT_LEAVE) - 1);
    t->alt_active = 0;
    return rc;
}

KuchiColorLevel kuchi_color_level(const KuchiTerm *t)
{
    return t != NULL ? t->caps.color : KUCHI_COLOR_NONE;
}

int kuchi_caps(const KuchiTerm *t, KuchiCaps *out)
{
    if (t == NULL || out == NULL) {
        return KUCHI_ERR_ARG;
    }
    *out = t->caps;
    return KUCHI_OK;
}

int kuchi_cursor_show(KuchiTerm *t, int visible)
{
    if (t == NULL) {
        return KUCHI_ERR_ARG;
    }
    if (visible) {
        return kuchi_core_write(KUCHI_SEQ_CURSOR_SHOW, sizeof(KUCHI_SEQ_CURSOR_SHOW) - 1);
    }
    return kuchi_core_write(KUCHI_SEQ_CURSOR_HIDE, sizeof(KUCHI_SEQ_CURSOR_HIDE) - 1);
}

void kuchi_size(const KuchiTerm *t, int *cols, int *rows)
{
    if (cols != NULL) {
        *cols = t != NULL ? t->cols : 0;
    }
    if (rows != NULL) {
        *rows = t != NULL ? t->rows : 0;
    }
}

int kuchi_present(KuchiTerm *t, const char *frame, size_t len)
{
    const size_t home = sizeof(KUCHI_SEQ_HOME) - 1;
    const size_t sbeg = sizeof(KUCHI_SEQ_SYNC_BEGIN) - 1;
    const size_t send = sizeof(KUCHI_SEQ_SYNC_END) - 1;
    const int sync = t != NULL && t->caps.sync_update != 0;
    size_t need, off;
    int rc;

    if (t == NULL || (frame == NULL && len != 0)) {
        return KUCHI_ERR_ARG;
    }
    if (len > ((size_t)-1) / 2 - home - sbeg - send) {
        return KUCHI_ERR_ARG;
    }
    need = (sync ? sbeg : 0) + home + len + (sync ? send : 0);
    if (need > t->out_cap) {
        size_t cap = t->out_cap != 0 ? t->out_cap : 4096;
        char *p;
        while (cap < need) {
            cap *= 2;
        }
        p = (char *)realloc(t->out, cap);
        if (p == NULL) {
            return KUCHI_ERR_NOMEM;
        }
        t->out = p;
        t->out_cap = cap;
    }
    off = 0;
    if (sync) {
        memcpy(t->out, KUCHI_SEQ_SYNC_BEGIN, sbeg);
        off = sbeg;
    }
    memcpy(t->out + off, KUCHI_SEQ_HOME, home);
    off += home;
    if (len != 0) {
        memcpy(t->out + off, frame, len);
        off += len;
    }
    if (sync) {
        memcpy(t->out + off, KUCHI_SEQ_SYNC_END, send);
        t->in_sync = 1; /* set before the write: a signal mid-write must close the block */
    }
    rc = kuchi_core_write(t->out, need); /* one write: [sync begin] cursor-home frame [sync end] */
    if (sync && rc == KUCHI_OK) {
        t->in_sync = 0; /* on a failed write it stays set, so restore ends the block */
    }
    return rc;
}

/* Re-query the size after a resize notification; true if it really changed. */
static int apply_resize(KuchiTerm *t, KuchiEvent *ev)
{
    int cols, rows;
    if (kuchi_core_query_size(&cols, &rows) != 0 || cols < 1 || rows < 1 ||
        (cols == t->cols && rows == t->rows)) {
        return 0; /* query failed, nonsensical size, or no change: no event, old size kept */
    }
    t->cols = cols;
    t->rows = rows;
    memset(ev, 0, sizeof *ev);
    ev->type = KUCHI_EVENT_RESIZE;
    ev->cols = cols;
    ev->rows = rows;
    return 1;
}

int kuchi_poll(KuchiTerm *t, KuchiEvent *ev, int timeout_ms)
{
    const int64_t start = kuchi_core_now_ms();
    int first = 1;

    if (t == NULL || ev == NULL) {
        return KUCHI_ERR_ARG;
    }
    for (;;) {
        int64_t now;
        int64_t remaining = -1; /* -1: unbounded */
        int wait;
        int n;

        if (t->has_queued) {
            *ev = t->queued;
            t->has_queued = 0;
            return 1;
        }
        if (t->resize_pending) {
            t->resize_pending = 0;
            if (apply_resize(t, ev)) {
                return 1;
            }
        }
        while (t->in_head < t->in_len) {
            KuchiEvent evs[KUCHI_INPUT_MAX_EVENTS];
            int count = kuchi_input_feed(&t->parser, t->in[t->in_head++], evs);
            if (count > 0) {
                *ev = evs[0];
                if (count > 1) {
                    t->queued = evs[1];
                    t->has_queued = 1;
                }
                return 1;
            }
        }

        now = kuchi_core_now_ms();
        if (timeout_ms >= 0) {
            remaining = timeout_ms - (now - start);
            if (remaining < 0) {
                remaining = 0;
            }
        }
        wait = (int)remaining;

        if (kuchi_input_pending(&t->parser)) {
            /* A lone ESC (or other partial sequence) resolves after a short silence. */
            int64_t left = KUCHI_ESC_TIMEOUT_MS - (now - t->last_byte_ms);
            if (left <= 0) {
                if (kuchi_input_flush(&t->parser, ev) > 0) {
                    return 1;
                }
                continue;
            }
            if (wait < 0 || wait > left) {
                wait = (int)left;
            }
        }
        if (!first && timeout_ms >= 0 && remaining == 0) {
            return 0;
        }
        first = 0;

        n = kuchi_core_read(t, t->in, sizeof t->in, wait);
        if (n < 0 || (size_t)n > sizeof t->in) {
            return KUCHI_ERR_IO; /* error / input closed, or a backend broke its cap contract */
        }
        if (n > 0) {
            t->in_head = 0;
            t->in_len = (size_t)n;
            t->last_byte_ms = kuchi_core_now_ms();
        }
    }
}

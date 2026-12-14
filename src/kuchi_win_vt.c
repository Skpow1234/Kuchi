/*
 * Windows VT console backend (Windows 10 1809+ / Windows Terminal / conhost with VT).
 *
 * Output: ENABLE_VIRTUAL_TERMINAL_PROCESSING + SetConsoleOutputCP(CP_UTF8), frames
 *         are written as UTF-8 bytes with WriteFile (no UTF-16 conversion).
 * Input:  ENABLE_VIRTUAL_TERMINAL_INPUT; key records are read with ReadConsoleInputW,
 *         the UTF-16 characters are converted to UTF-8 bytes and handed to the shared
 *         parser, so arrows/F-keys arrive as VT sequences exactly as on Unix.
 * Resize: the window size is re-read after every wake-up and at least every 50 ms
 *         (WINDOW_BUFFER_SIZE_EVENT wakes the wait earlier but is not relied upon).
 * Restore: console modes and the output code page are saved at open and restored by
 *         kuchi_close(), the atexit hook, a console control handler (Ctrl+Break, window
 *         close, logoff, shutdown) and an unhandled-exception filter.
 *
 * Which console: by default the process standard handles (GetStdHandle); with
 * KUCHI_OPEN_CONTROLLING_TTY the console itself, opened with CreateFileW("CONIN$") and
 * CreateFileW("CONOUT$") (read+write, shared), whatever stdin/stdout are redirected to;
 * with KUCHI_OPEN_FDS the handles behind the caller's CRT fds (_get_osfhandle). Handles
 * opened here are closed by kuchi_close(); caller-given and standard handles never are.
 *
 * NOTE: written from the documented Win32 console API; compile-checked with
 * mingw-w64 only, never run on Windows by the author of this file.
 */
#include "kuchi_internal.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <io.h>

#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif
#ifndef ENABLE_VIRTUAL_TERMINAL_INPUT
#define ENABLE_VIRTUAL_TERMINAL_INPUT 0x0200
#endif

#define RESIZE_POLL_MS 50

static HANDLE g_in = NULL;
static HANDLE g_out = NULL;
static DWORD g_saved_in = 0;
static DWORD g_saved_out = 0;
static UINT g_saved_cp = 0;
static volatile LONG g_mode_changed = 0;
static KuchiTerm *volatile g_term = NULL;
static LPTOP_LEVEL_EXCEPTION_FILTER g_prev_filter = NULL;
static int g_hooks_installed = 0;
static WCHAR g_high_surrogate = 0;
static int g_owns_handles = 0; /* g_in / g_out were opened by us (CONIN$ / CONOUT$) */

/* ---- restore ---- */

static void write_best_effort(const char *s, DWORD len)
{
    DWORD written = 0;
    (void)WriteFile(g_out, s, len, &written, NULL);
}

static void restore_now(void)
{
    KuchiTerm *t;
    if (InterlockedExchange(&g_mode_changed, 0) == 0) {
        return;
    }
    t = g_term;
    if (t != NULL && t->in_sync) {
        /* A frame was in flight: never leave the terminal inside a synchronized-update block. */
        write_best_effort(KUCHI_SEQ_SYNC_END, (DWORD)(sizeof(KUCHI_SEQ_SYNC_END) - 1));
        t->in_sync = 0;
    }
    if (t != NULL && t->alt_active) {
        write_best_effort(KUCHI_SEQ_RESTORE_ALT, (DWORD)(sizeof(KUCHI_SEQ_RESTORE_ALT) - 1));
        t->alt_active = 0;
    } else {
        write_best_effort(KUCHI_SEQ_RESET, (DWORD)(sizeof(KUCHI_SEQ_RESET) - 1));
    }
    (void)FlushConsoleInputBuffer(g_in);
    (void)SetConsoleMode(g_in, g_saved_in);
    (void)SetConsoleMode(g_out, g_saved_out);
    (void)SetConsoleOutputCP(g_saved_cp);
}

static BOOL WINAPI ctrl_handler(DWORD type)
{
    (void)type;
    restore_now();
    return FALSE; /* let the next handler (default: terminate) run */
}

static LONG WINAPI exception_filter(EXCEPTION_POINTERS *info)
{
    restore_now();
    if (g_prev_filter != NULL) {
        return g_prev_filter(info);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void kuchi_plat_restore(KuchiTerm *t)
{
    (void)t;
    restore_now();
}

/* ---- open / close ---- */

int kuchi_plat_query_size(int *cols, int *rows)
{
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (!GetConsoleScreenBufferInfo(g_out, &info)) {
        return -1;
    }
    *cols = info.srWindow.Right - info.srWindow.Left + 1;
    *rows = info.srWindow.Bottom - info.srWindow.Top + 1;
    if (*cols < 1 || *rows < 1) {
        return -1;
    }
    return 0;
}

int kuchi_plat_vt_active(void)
{
    DWORD mode = 0;
    if (g_out == NULL || g_out == INVALID_HANDLE_VALUE || !GetConsoleMode(g_out, &mode)) {
        return 0;
    }
    return (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
}

static void release_handles(void)
{
    if (g_owns_handles) {
        if (g_in != NULL && g_in != INVALID_HANDLE_VALUE) {
            (void)CloseHandle(g_in);
        }
        if (g_out != NULL && g_out != INVALID_HANDLE_VALUE) {
            (void)CloseHandle(g_out);
        }
    }
    g_owns_handles = 0;
    g_in = NULL;
    g_out = NULL;
}

static HANDLE open_console_device(const wchar_t *name)
{
    return CreateFileW(name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL, OPEN_EXISTING, 0, NULL);
}

/* Fills g_in / g_out per opts and checks both are consoles. */
static int pick_handles(const KuchiOpenOptions *opts)
{
    if (opts->flags & KUCHI_OPEN_CONTROLLING_TTY) {
        g_in = open_console_device(L"CONIN$");
        g_out = open_console_device(L"CONOUT$");
        g_owns_handles = 1;
        if (g_in == INVALID_HANDLE_VALUE || g_out == INVALID_HANDLE_VALUE ||
            !GetConsoleMode(g_in, &g_saved_in) || !GetConsoleMode(g_out, &g_saved_out)) {
            release_handles();
            return KUCHI_ERR_NO_TTY; /* no console attached, or not a console */
        }
        return KUCHI_OK;
    }
    if (opts->flags & KUCHI_OPEN_FDS) {
        g_in = (HANDLE)_get_osfhandle(opts->in_fd);
        g_out = (HANDLE)_get_osfhandle(opts->out_fd);
    } else {
        g_in = GetStdHandle(STD_INPUT_HANDLE);
        g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    }
    if (g_in == NULL || g_in == INVALID_HANDLE_VALUE ||
        g_out == NULL || g_out == INVALID_HANDLE_VALUE ||
        !GetConsoleMode(g_in, &g_saved_in) || !GetConsoleMode(g_out, &g_saved_out)) {
        release_handles(); /* not owned: just forgets them */
        return KUCHI_ERR_NOT_TTY; /* redirected, or no console */
    }
    return KUCHI_OK;
}

int kuchi_plat_open(KuchiTerm *t, const KuchiOpenOptions *opts)
{
    DWORD out_mode, in_mode;
    int rc = pick_handles(opts);

    if (rc != KUCHI_OK) {
        return rc;
    }
    g_saved_cp = GetConsoleOutputCP();
    if (kuchi_plat_query_size(&t->cols, &t->rows) != 0) {
        t->cols = 80;
        t->rows = 24;
    }

    g_term = t;
    g_high_surrogate = 0;
    (void)SetConsoleCtrlHandler(ctrl_handler, TRUE);
    g_prev_filter = SetUnhandledExceptionFilter(exception_filter);
    g_hooks_installed = 1;

    InterlockedExchange(&g_mode_changed, 1); /* from here on, restore_now() undoes everything */

    out_mode = g_saved_out | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING;
    if (!SetConsoleMode(g_out, out_mode)) {
        kuchi_plat_close(t);
        return KUCHI_ERR_UNSUPPORTED; /* legacy console without VT support */
    }
    in_mode = g_saved_in;
    in_mode &= ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT |
                        ENABLE_MOUSE_INPUT | ENABLE_QUICK_EDIT_MODE);
    in_mode |= ENABLE_VIRTUAL_TERMINAL_INPUT | ENABLE_WINDOW_INPUT | ENABLE_EXTENDED_FLAGS;
    if (!SetConsoleMode(g_in, in_mode)) {
        kuchi_plat_close(t);
        return KUCHI_ERR_UNSUPPORTED;
    }
    if (!SetConsoleOutputCP(CP_UTF8)) {
        kuchi_plat_close(t);
        return KUCHI_ERR_UNSUPPORTED;
    }
    return KUCHI_OK;
}

void kuchi_plat_close(KuchiTerm *t)
{
    kuchi_plat_restore(t);
    if (g_hooks_installed) {
        (void)SetConsoleCtrlHandler(ctrl_handler, FALSE);
        (void)SetUnhandledExceptionFilter(g_prev_filter);
        g_prev_filter = NULL;
        g_hooks_installed = 0;
    }
    g_term = NULL;
    t->alt_active = 0;
    t->in_sync = 0;
    release_handles(); /* closes CONIN$ / CONOUT$ only if Kuchi opened them */
}
/* ---- I/O ---- */

int64_t kuchi_plat_now_ms(void)
{
    LARGE_INTEGER freq, now;
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0 || !QueryPerformanceCounter(&now)) {
        return (int64_t)GetTickCount64();
    }
    return (int64_t)(now.QuadPart / freq.QuadPart) * 1000 +
           (int64_t)((now.QuadPart % freq.QuadPart) * 1000 / freq.QuadPart);
}

int kuchi_plat_write(const char *buf, size_t len)
{
    while (len > 0) {
        DWORD chunk = len > 0x40000000u ? 0x40000000u : (DWORD)len;
        DWORD written = 0;
        if (!WriteFile(g_out, buf, chunk, &written, NULL) || written == 0) {
            return KUCHI_ERR_IO;
        }
        buf += written;
        len -= written;
    }
    return KUCHI_OK;
}

/* Append the UTF-8 form of one UTF-16 unit (surrogate pairs are joined; a lone
 * surrogate is dropped). Writes at most 4 bytes. */
static size_t utf16_to_utf8(WCHAR ch, unsigned char *o)
{
    unsigned long cp;

    if (ch >= 0xD800 && ch <= 0xDBFF) {
        g_high_surrogate = ch;
        return 0;
    }
    if (ch >= 0xDC00 && ch <= 0xDFFF) {
        if (g_high_surrogate == 0) {
            return 0;
        }
        cp = 0x10000ul + (((unsigned long)g_high_surrogate - 0xD800ul) << 10) +
             ((unsigned long)ch - 0xDC00ul);
        g_high_surrogate = 0;
    } else {
        g_high_surrogate = 0;
        cp = ch;
    }
    if (cp < 0x80) {
        o[0] = (unsigned char)cp;
        return 1;
    }
    if (cp < 0x800) {
        o[0] = (unsigned char)(0xC0 | (cp >> 6));
        o[1] = (unsigned char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        o[0] = (unsigned char)(0xE0 | (cp >> 12));
        o[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        o[2] = (unsigned char)(0x80 | (cp & 0x3F));
        return 3;
    }
    o[0] = (unsigned char)(0xF0 | (cp >> 18));
    o[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
    o[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
    o[3] = (unsigned char)(0x80 | (cp & 0x3F));
    return 4;
}

int kuchi_plat_read(KuchiTerm *t, unsigned char *buf, size_t cap, int timeout_ms)
{
    const int64_t start = kuchi_plat_now_ms();
    size_t n = 0;

    for (;;) {
        DWORD avail = 0;
        int cols, rows;
        int64_t elapsed;
        DWORD slice;

        if (!GetNumberOfConsoleInputEvents(g_in, &avail)) {
            return -1;
        }
        /* up to 8 repeats * 4 bytes = 32 bytes per record */
        while (avail > 0 && n + 32 <= cap) {
            INPUT_RECORD rec;
            DWORD got = 0;
            WORD repeat, i;
            WCHAR ch;

            if (!ReadConsoleInputW(g_in, &rec, 1, &got)) {
                return -1;
            }
            if (got == 0) {
                break;
            }
            avail--;
            if (rec.EventType != KEY_EVENT || !rec.Event.KeyEvent.bKeyDown) {
                continue; /* window-size, focus, menu, mouse and key-up records */
            }
            ch = rec.Event.KeyEvent.uChar.UnicodeChar;
            if (ch == 0) {
                continue;
            }
            repeat = rec.Event.KeyEvent.wRepeatCount;
            if (repeat < 1) {
                repeat = 1;
            }
            if (repeat > 8) {
                repeat = 8;
            }
            for (i = 0; i < repeat; i++) {
                n += utf16_to_utf8(ch, buf + n);
            }
        }

        if (kuchi_plat_query_size(&cols, &rows) == 0 && (cols != t->cols || rows != t->rows)) {
            t->resize_pending = 1;
        }
        if (n > 0) {
            return (int)n;
        }
        if (t->resize_pending) {
            return 0;
        }
        elapsed = kuchi_plat_now_ms() - start;
        if (timeout_ms >= 0 && elapsed >= timeout_ms) {
            return 0;
        }
        slice = RESIZE_POLL_MS;
        if (timeout_ms >= 0 && (int64_t)slice > timeout_ms - elapsed) {
            slice = (DWORD)(timeout_ms - elapsed);
        }
        if (WaitForSingleObject(g_in, slice) == WAIT_FAILED) {
            return -1;
        }
    }
}

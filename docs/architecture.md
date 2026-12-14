# Kuchi - Architecture

## Suggested layout

```text
kuchi/
  include/kuchi/kuchi.h
  src/
    kuchi_core.c
    kuchi_win_vt.c
    kuchi_posix_tty.c
    kuchi_input.c         (+ kuchi_input.h: OS-independent byte -> event state machine)
    kuchi_caps.c
    kuchi_internal.h      (private: shared state and the backend interface)
  tests/                  (unit: parser byte fixtures, open options, capability inference, present framing; integration: pty demos; no fakes - no upstream)
  examples/hello_alt_screen.c
  examples/confirm.c     (0.2.0: yes/no prompt that works under $(...), pipes, redirects)
  docs/                  (incl. support-matrix.md, 0.3.0)
  .github/workflows/ci.yml
  CMakeLists.txt
  CHANGELOG.md
  Containerfile
  .gitignore
  README.md
```

No `cmake/Dependencies.cmake` and no `tests/fakes/`: Kuchi has no upstream
(see [relations.md](relations.md#requires)).

---

## API sketch (C-shaped)

```c
typedef enum {
    KUCHI_COLOR_NONE = 0,
    KUCHI_COLOR_16,
    KUCHI_COLOR_256,
    KUCHI_COLOR_TRUE
} KuchiColorLevel;

typedef struct KuchiCaps KuchiCaps;   /* 0.3.0: { KuchiColorLevel color; int sync_update; } */

typedef struct KuchiEvent KuchiEvent; /* 0.1.0: key + resize; mouse and tick are not in 0.1.0 */

typedef struct KuchiTerm KuchiTerm;

int  kuchi_open(KuchiTerm **out);                              /* stdin/stdout */
int  kuchi_open_ex(KuchiTerm **out, const KuchiOpenOptions *opts); /* 0.2.0: controlling tty / fds */
void kuchi_close(KuchiTerm *t);          /* restore always */

int  kuchi_enter_alt(KuchiTerm *t);
int  kuchi_leave_alt(KuchiTerm *t);

KuchiColorLevel kuchi_color_level(const KuchiTerm *t);
int  kuchi_caps(const KuchiTerm *t, KuchiCaps *out);   /* 0.3.0: color + sync_update */
int  kuchi_cursor_show(KuchiTerm *t, int visible);     /* 0.3.0 */
void kuchi_size(const KuchiTerm *t, int *cols, int *rows);

int  kuchi_poll(KuchiTerm *t, KuchiEvent *ev, int timeout_ms);  /* 1 event, 0 timeout, <0 error */
int  kuchi_present(KuchiTerm *t, const char *frame, size_t len); /* UTF-8 ANSI string, verbatim */

const char *kuchi_strerror(int code);    /* added in 0.1.0; see contract.md */
```

Public header stays small. No widget types. No style types.

### Cell grid vs ANSI string (decision)

Decided for **v0.1.0**: Kuchi presents an **ANSI string buffer**, not a cell grid.
`kuchi_present` takes a UTF-8 byte string that already contains ANSI/VT sequences and
writes it verbatim to the terminal, preceded by cursor-home, as a single write. Kuchi does
not parse, validate, diff or clip the string, and has no damage regions. Since 0.3.0 (M1), if
synchronized update is supported the same single write is wrapped in `CSI ?2026 h` / `l`.

Why: Irodori (a sibling library, independent of Kuchi) produces styled strings, so the
string buffer is the natural hand-off, and it avoids a second cell/style model inside
Kuchi. Cost: no partial redraw; callers redraw whole frames (the demo ends every line with
`ESC[K` and the frame with `ESC[J` instead of clearing the screen). A cell grid with
damage regions stays possible later behind a different `kuchi_*` entry point; the present
API is `experimental` ([contract.md](contract.md#api-stability)).

Caller responsibilities: a frame must not emit a newline after the last row (that scrolls
the alternate screen), and untrusted text placed in a frame can inject escape sequences
(see [security.md](security.md)).

---

## Best approaches

1. **Restore is sacred** — `atexit` / explicit `kuchi_close`; document SEH/signal limits.
2. **VT-first** — same sequence dialect on Windows and Unix; fork only at syscall edges.
3. **Untrusted input** — cap buffers; reject overlong / nested ESC storms.
4. **Capability honesty** — wrong truecolor guess muddies upper-layer styling (Chakai/the app maps Kuchi's level to Irodori's own enum); detect and expose.
5. **No policy above I/O** — Kuchi does not know “list selection” or “form field.”
6. **Test the parser** — golden byte streams → `KuchiEvent`; fuzz later.
7. **TTY or refuse** — interactive APIs should fail clearly when there is no terminal: `kuchi_open`
   refuses when stdin/stdout are not terminals; `kuchi_open_ex` can open the controlling
   terminal instead and refuses with `KUCHI_ERR_NO_TTY` when there is none.

---

## Tradeoffs

| Topic | Tradeoff |
|-------|----------|
| Own VT vs external substrate | Full control vs a battle-tested cell layer; wrapping an external substrate is OK if the API stays `kuchi_*` (M3) |
| Full redraw vs damage | Simple vs fast; damage needs cell grid |
| Legacy conhost | Extra branches; skip until Windows Terminal path is solid |
| Unicode input | UTF-8 on Unix vs UTF-16 on Windows — normalize to UTF-8 events early |

---

## M0 implementation notes (v0.1.0)

How the layout above is realised, and choices the earlier docs left open.

**Structure.** `kuchi_core.c` owns the lifecycle, the poll loop and `kuchi_present`. A
backend (`kuchi_posix_tty.c` or `kuchi_win_vt.c`, selected by CMake) implements the small
interface in `kuchi_internal.h` (`kuchi_plat_open/restore/close/write/read/query_size/now_ms`).
`kuchi_input.c` is a pure byte-in / event-out state machine with no OS calls; it is what the
unit tests (and the later fuzz harness) drive. `kuchi_caps.c` holds the pure color-level
inference function plus a thin environment reader.

**One terminal at a time.** Backends keep their saved modes in file statics so that signal
and console-control handlers can restore them; `kuchi_open` therefore fails with
`KUCHI_ERR_STATE` while another `KuchiTerm` is open.

**Restore paths.** `kuchi_close`, an `atexit` hook, and best-effort fatal-exit hooks:
- POSIX: handlers for SIGINT, SIGTERM, SIGHUP, SIGQUIT and the crash signals (SIGSEGV,
  SIGABRT, SIGBUS, SIGFPE, SIGILL) that restore using only `write` and `tcsetattr`
  (async-signal-safe), reset the handler and re-raise, so the exit status is unchanged.
  A signal that already has a non-default handler (the application's, a sanitizer's) is
  left alone, and no alternate signal stack is used, so a stack-overflow SIGSEGV is not
  covered. SIGKILL cannot be handled; SIGWINCH is handled via a self-pipe.
- Windows: a console control handler (Ctrl+Break, window close, logoff, shutdown) and an
  unhandled-exception filter (chained to the previous one) restore the console modes and
  the output code page.
- Restore writes `ESC[?2026l` first if a synchronized-update frame was in flight (0.3.0), then
  `ESC[0m ESC[?25h` (reset SGR, show cursor) plus `ESC[?1049l ESC[?25h` if the alt
  screen is active, then restores the saved termios / console modes and discards
  pending input.

**Alt screen** is idempotent rather than counted: entering twice or leaving when not active
is a no-op, and `kuchi_close` leaves it if still active. Entering also clears the screen.

**Input.** Raw mode with `ISIG` off: Ctrl+C / Ctrl+Z arrive as `KUCHI_KEY_CHAR` with
`KUCHI_MOD_CTRL`, not as signals (the application decides). Output flags are untouched, so
`\n` in a frame returns to column 0 on both backends. A lone ESC is told apart from an
escape sequence by a 25 ms silence; up to `KUCHI_INPUT_MAX_SEQ` (32) CSI bytes are kept,
longer sequences are skipped to their final byte, unknown sequences are dropped, and
malformed UTF-8 yields U+FFFD. Mouse and bracketed paste are not parsed in 0.1.0.

**Windows backend** (written from the documented console API; compiled with mingw-w64 only,
never run on Windows when this was written).
- Output: `ENABLE_VIRTUAL_TERMINAL_PROCESSING` and `SetConsoleOutputCP(CP_UTF8)`; frames are
  written as UTF-8 bytes with `WriteFile` (no `WriteConsoleW` conversion). The previous code
  page is restored on exit. A console that cannot enable VT processing yields
  `KUCHI_ERR_UNSUPPORTED` (no legacy conhost path).
- Input: `ENABLE_VIRTUAL_TERMINAL_INPUT` with `ReadConsoleInputW`; UTF-16 key characters are
  converted to UTF-8 bytes and fed to the same parser as on Unix (lone surrogates are
  dropped).
- Resize: the window size is re-read after every wake-up and at least every 50 ms;
  `WINDOW_BUFFER_SIZE_EVENT` merely wakes the wait earlier.

**Color level (M0, basic; superseded by the M1 rules below).** `NO_COLOR` (non-empty) wins; then `COLORTERM` containing
`truecolor`/`24bit`, `WT_SESSION` (Windows Terminal) and `TERM` (`*256color`, `*-direct`,
`dumb`, otherwise 16); a Windows console without `TERM` is reported as 256. The full
capability matrix is M1.

---

## M1 implementation notes (v0.3.0)

**Capability inference is a pure function of an environment snapshot.** `kuchi_caps.c` defines
an internal `KuchiEnv` (the variables Kuchi reads, plus `is_windows` and `win_vt`) and
`kuchi_caps_infer_color_env` / `kuchi_caps_infer_sync` / `kuchi_caps_infer`, all free of I/O.
`kuchi_caps_env_read` fills the snapshot through a replaceable getenv (`kuchi_caps_set_getenv`),
so unit tests inject fixture environments and nothing depends on the machine running them. The
old pure function `kuchi_caps_infer_color(no_color, term, colorterm, wt_session, is_windows)`
stays as a wrapper. The rules are written down in three places that must agree: the header
comment, [contract.md](contract.md#decisions-for-v030) and [support-matrix.md](support-matrix.md).

**When it runs.** `kuchi_open*` calls `kuchi_plat_open` first (which verifies the terminal and
enables VT mode, so a failed open still has no effect), then `kuchi_plat_vt_active()` (POSIX: 1;
Windows: `ENABLE_VIRTUAL_TERMINAL_PROCESSING` is on) and the inference; the result is stored in
`KuchiTerm::caps`. Capabilities are therefore only computed for a verified terminal. No
terminal query is sent (see the contract for why).

**Write seam.** The core writes through `kuchi_core_write()`, which is `kuchi_plat_write()`
unless a test installed a hook (`kuchi_core_set_write_hook`). Unit tests drive `kuchi_present`,
`kuchi_cursor_show` and `kuchi_enter_alt` on a calloc'd `KuchiTerm` and compare the captured
bytes: no tty, no fake backend. The restore paths in the backends are not behind the seam (they
are signal-handler code that must use the raw descriptor) and are covered by the pty tests.

**Present framing.** `kuchi_present` builds `[ESC[?2026h] ESC[H frame [ESC[?2026l]` in its
scratch buffer and writes it in one call, so begin, frame and end cannot be split by Kuchi. The
in-flight flag `KuchiTerm::in_sync` is set before the write and cleared after a successful one;
both backends' restore function writes `ESC[?2026l` when it is set, *before* the reset and the
alt screen leave, so the terminal is never left frozen inside a block.

**Cursor.** `kuchi_cursor_show` writes `ESC[?25h` / `ESC[?25l` each time. There is no cursor
state in the core: the restore paths always write `ESC[?25h`, so there is nothing to track. When
the alt screen is active the restore string is `ESC[0m ESC[?25h ESC[?1049l ESC[?25h` (shown
again after the leave, in case a terminal ties the mode to the screen).

**Why environment only, and why an allow-list.** Replies to terminal queries are asynchronous
and can be lost, and a reply handler can swallow user keystrokes. The environment is
deterministic and testable; its weakness (it can lie, e.g. through ssh or tmux) is handled
conservatively: multiplexers are denied for sync and ignored for identity hints, and anything
unknown gets no sync. Details and evidence levels: [support-matrix.md](support-matrix.md).

---

## Terminal selection (v0.2.0)

`kuchi_open_ex` decides *which terminal* Kuchi talks to; everything after that is unchanged.

```text
kuchi_open(out)                         -> options {flags 0}
kuchi_open_ex(out, opts)  flags 0       -> stdin (input) + stdout (output)      NOT_TTY if either is no tty
                          CONTROLLING   -> one private fd/handle for both       NO_TTY if none
                          FDS           -> caller's in_fd / out_fd              NOT_TTY if either is no tty
```

**Backend interface.** `kuchi_plat_open(t, opts)` receives the validated options. The POSIX
backend keeps `g_in_fd` / `g_out_fd` instead of the literal `STDIN_FILENO` / `STDOUT_FILENO`
and every use (termios, `TIOCGWINSZ`, reads, writes, signal-time restore) goes through them.
Both are the same fd in controlling-terminal mode. The Windows backend does the same with
`g_in` / `g_out` handles (`GetStdHandle`, `CONIN$` / `CONOUT$`, or `_get_osfhandle`).

**Controlling terminal on POSIX.** `open("/dev/tty", O_RDWR | O_NOCTTY | O_CLOEXEC)`;
the fd is verified with `isatty`, then duplicated above fd 2 with `F_DUPFD_CLOEXEC` so that
the application cannot lose it by `dup2`-ing onto 0/1/2. `O_NOCTTY` means Kuchi can never
make a terminal the controlling terminal of a process that had none. `kuchi_close` closes
the fd after restoring; the exit and signal paths restore on it without closing.

**Resize.** `SIGWINCH` still feeds the self-pipe; the size is re-read with `TIOCGWINSZ` on the
tty fd (so output redirection no longer matters). For `KUCHI_OPEN_FDS` the poll loop also
re-reads the size every 50 ms, because a terminal that is not the controlling terminal sends
this process no `SIGWINCH`.

**Failure is side-effect free.** The terminal is chosen and verified before the saved modes,
the wake pipe, the signal handlers or the `KuchiTerm` are touched, so a `NO_TTY` / `NOT_TTY`
open leaves nothing to undo.

**Test seam.** `kuchi_plat_set_tty_path()` (internal header, POSIX) replaces `/dev/tty` so unit tests can drive the
open and error paths without a terminal; it is not part of the public API.

**Why not `isatty(1)`-based fallback?** Falling back silently from "stdout is not a tty" to
the controlling terminal inside `kuchi_open` would change v0.1.0 behavior (and surprise callers that
rely on the refusal), so the choice is explicit and opt-in.

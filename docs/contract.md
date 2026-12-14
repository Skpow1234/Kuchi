# Kuchi - Contract

What Kuchi offers to anyone who consumes it by tag. Derived from the "Suggested
layout" and "API sketch" in [architecture.md](architecture.md); the few additions made
for v0.1.0, v0.2.0 and v0.3.0 are listed under [Decisions for v0.1.0](#decisions-for-v010),
[Decisions for v0.2.0](#decisions-for-v020) and [Decisions for v0.3.0](#decisions-for-v030).

## Public headers

| Header | Purpose | Stability |
|--------|---------|-----------|
| `kuchi/kuchi.h` (`include/kuchi/kuchi.h`) | The only public header: open/close, alt screen, capabilities, events, present. Also carries the version macros. | experimental |

Everything under `src/` (`kuchi_core.c`, `kuchi_win_vt.c`, `kuchi_posix_tty.c`,
`kuchi_input.c`, `kuchi_caps.c`) is internal. Consumers include only `kuchi.h` and
never Win32 or POSIX tty headers on Kuchi's behalf.

---

## Versioning

- **Tag scheme** (Foundation repos use `v0.N.0` per milestone; Kuchi's own numbering is
  shifted by one after `v0.1.0`): M0 → `v0.1.0`, **controlling-terminal release → `v0.2.0`
  (between M0 and M1, not a milestone)**, M1 → `v0.3.0`, M2 → `v0.4.0`, M3 → `v0.5.0`. See
  [milestones.md](milestones.md). `v0.2.0` was cut for `kuchi_open_ex` and the rest of M1
  followed as `v0.3.0` (owner decision; see
  [milestones.md](milestones.md#how-v020-maps-to-the-milestones) and Open items, item 7).
  Consumers that depend on Kuchi's hardening (M2) need `v0.4.0` or newer, not `v0.3.0`.
- **0.x policy:** all releases before `v1.0.0` are 0.x; a minor bump MAY break the API.
- **v1.0.0** = the success metrics in [milestones.md](milestones.md) are met and this
  contract is declared stable.
- **Version macros** (in `kuchi/kuchi.h`): `KUCHI_VERSION_MAJOR`,
  `KUCHI_VERSION_MINOR`, `KUCHI_VERSION_PATCH`.
- **Exported CMake targets:** `Kuchi::kuchi`; the plain target `kuchi` is also created.
- **Pinning rule:** consumers pin an **exact tag** (their `KUCHI_TAG` variable in
  `cmake/Dependencies.cmake`). Until the first Kuchi tag exists the default pin is
  `main` (temporary; switch to the tag as soon as it exists).
- **Upgrade flow:** tag Kuchi first, then bump the consumer's `KUCHI_TAG` and run its
  integration tests. Kuchi itself has no upstream to bump.

---

## API stability

Everything is `experimental` until v1.0.0. The lifecycle and restore guarantee is
obviously core and is expected to settle first, but it is still `experimental` until then.

| API group | Status | Notes |
|-----------|--------|-------|
| Lifecycle: `kuchi_open`, `kuchi_close`, `KuchiTerm` | experimental (core) | `kuchi_close` always restores console/tty state. `kuchi_open` is unchanged since 0.1.0. |
| Open options (0.2.0): `kuchi_open_ex`, `KuchiOpenOptions`, `KUCHI_OPEN_CONTROLLING_TTY`, `KUCHI_OPEN_FDS`, `KUCHI_ERR_NO_TTY` | experimental | Additive: use the controlling terminal (or caller-given fds) when stdin/stdout are not terminals. See [Decisions for v0.2.0](#decisions-for-v020). |
| Alt screen: `kuchi_enter_alt`, `kuchi_leave_alt` | experimental (core) | Nest-safe restore (idempotent: see Decisions). |
| Capabilities: `KuchiColorLevel`, `kuchi_color_level`, `kuchi_size` | experimental | Upper layers read capability flags; they never open consoles. Since 0.3.0 the color level follows the documented inference rules (see [Decisions for v0.3.0](#decisions-for-v030)); the enum and signatures are unchanged. |
| Capabilities (0.3.0): `KuchiCaps`, `kuchi_caps` | experimental | Additive: color level plus `sync_update`, inferred at open time from the environment of the opened terminal. The struct may gain fields in a 0.x minor. |
| Cursor (0.3.0): `kuchi_cursor_show` | experimental | Additive: show/hide the text cursor; always shown again on every restore path. |
| Events: `KuchiEvent`, `kuchi_poll` | experimental | 0.1.0 shape is key + resize; the shape is not final (mouse etc.); see Open items. |
| Present: `kuchi_present` | experimental | **Accepted for 0.1.0** as an ANSI string buffer: `kuchi_present(t, const char *frame, size_t len)` writes the UTF-8 string verbatim after cursor-home. Since 0.3.0 the single write is wrapped in `CSI ?2026 h` / `l` when `kuchi_caps().sync_update` is set; otherwise the bytes are those of 0.2.0. Still experimental. |
| Errors: `KuchiError`, `kuchi_strerror` | experimental | Added in 0.1.0; names are provisional. |
| Cursor move / shape | experimental (not implemented) | In scope ([overview.md](overview.md)) but not in the sketch; frames can still contain the raw sequences (cursor show/hide is covered above). Names TBD. |
| Backends (`kuchi_win_vt`, `kuchi_posix_tty`), parser, caps detection internals | internal | Not part of the contract. |

---

## Conventions

- **Prefix:** functions `kuchi_`, types `Kuchi...`, macros and enumerators `KUCHI_`.
- **Ownership / lifetime:** `kuchi_open` creates a `KuchiTerm` through an out-parameter;
  the caller releases it with `kuchi_close`, which also restores the console/tty.
  Callers own their `KuchiEvent` and frame buffers; Kuchi does not retain pointers
  passed to it beyond the call.
- **Error handling:** functions returning `int` report success (`KUCHI_OK`, 0) or a
  negative `KuchiError`; interactive APIs fail clearly when there is no usable terminal:
  `KUCHI_ERR_NOT_TTY` when stdin/stdout (or the fds given with `KUCHI_OPEN_FDS`) are not
  terminals, `KUCHI_ERR_NO_TTY` (0.2.0) when `KUCHI_OPEN_CONTROLLING_TTY` finds no controlling
  terminal. Existing code values never change; new codes are only appended. The exact code values are provisional (see Open items).
  `kuchi_poll` returns 1 (event), 0 (timeout) or a negative error.
- **Thread safety:** a `KuchiTerm` is intended for use from one thread at a time;
  Kuchi promises no internal locking. `kuchi_open`, `kuchi_open_ex` and `kuchi_close` also
  touch process-global state (the one-terminal rule, signal dispositions). See
  [Threads, signals and fork](#threads-signals-and-fork).
- **No hidden global state / console I/O:** Kuchi is the only layer that touches the
  console/tty, and only through a `KuchiTerm` the caller opened. It does not print or
  log on its own, never shells out, and the documented restore hooks (`atexit`,
  signal/SEH best effort) are the only process-level behavior.
- **Static library only:** source compatibility between tags is the goal (within the
  0.x policy); there is **no ABI promise**.

---

## Compatibility

| Kuchi version | Requires |
|---------------|----------|
| `v0.1.0` (M0) | none (see [relations.md](relations.md#requires)) |
| `v0.2.0` (controlling terminal; see [milestones.md](milestones.md#how-v020-maps-to-the-milestones)) | none. **Source-compatible with `v0.1.0`**: `kuchi_open` keeps its signature and behavior; everything new is additive (one function, one struct, two flag macros, one appended error code `-7`), so code written against 0.1.0 recompiles unchanged. |
| `v0.3.0` (M1: caps + present; see [support-matrix.md](support-matrix.md)) | none. **Source-compatible with `v0.2.0` and `v0.1.0`**: `kuchi_open` / `kuchi_open_ex` are unchanged; everything new is additive (one struct and function `kuchi_caps`, one function `kuchi_cursor_show`). Behavior differences to be aware of: `kuchi_present` adds the sync markers on terminals that are on the allow-list or with `KUCHI_SYNC=1` (a consumer that compares frame bytes sees them), and the color level inference changed in corner cases (`TERM=dumb` now beats `COLORTERM`; tmux/screen ignore the outer terminal's identity variables; more `TERM` / `TERM_PROGRAM` names give truecolor). |

Kuchi has no upstream, so there is no compatibility matrix to maintain. Released
versions and their breaking changes are listed in [CHANGELOG.md](../CHANGELOG.md). A consumer
that must work under `$(...)`, pipes or redirected output needs `v0.2.0` or newer; one that
wants the capability query, cursor show/hide or synchronized update needs `v0.3.0` or newer; one
that needs the M2 hardening needs `v0.4.0` or newer (not yet released).

---

## Threads, signals and fork

Statements for 0.2.0 (they hold for `kuchi_open` too); POSIX details, Windows analogues in
parentheses.

- **Threads.** One `KuchiTerm`, used by one thread at a time. `kuchi_open*` / `kuchi_close`
  modify process-global state and must not run concurrently with each other or with another
  thread's use of the terminal. No internal locking.
- **Signal safety of the public API.** None of the `kuchi_*` functions is async-signal-safe;
  do not call them from a signal handler. Kuchi's own handlers (fatal signals, `SIGWINCH`)
  use only `write`, `tcsetattr`, `raise` and `sigaction`-installed state (Windows: a console
  control handler and an unhandled-exception filter using `WriteFile` / `SetConsoleMode`).
  They write the restore sequence to, and reset the modes of, **the descriptor Kuchi
  actually opened** (the `/dev/tty` fd, or the fds passed with `KUCHI_OPEN_FDS`), never to
  fds 1/0 by assumption. Handlers already installed by the application are left alone, as in 0.1.0.
- **Resize.** `SIGWINCH` is delivered by the kernel to the terminal's foreground process
  group, and Kuchi re-reads the size with `TIOCGWINSZ` on its own tty fd (Windows: the
  console screen buffer of `CONOUT$`). With `KUCHI_OPEN_FDS` on a terminal that is not the
  process's controlling terminal no `SIGWINCH` arrives, so Kuchi also re-checks the size
  at least every 50 ms while waiting in `kuchi_poll`.
- **fork / exec.** The `/dev/tty` fd is close-on-exec, so spawned programs do not inherit
  it. A child that forks without exec shares the terminal and the restore hooks; only one
  process should call `kuchi_close`.
- **Job control.** Kuchi does not check that the process is in the terminal's foreground
  process group. A background job that opens `/dev/tty` and changes its modes receives
  `SIGTTOU` / `SIGTTIN` and stops, exactly as for any program doing so (see Open items).

---

## Decisions for v0.1.0

Made while implementing M0; all of them stay `experimental` and may change in a 0.x minor.

- **Present = ANSI string.** `int kuchi_present(KuchiTerm *t, const char *frame, size_t len)`;
  `frame` is UTF-8 containing ANSI/VT sequences and is written verbatim, preceded by
  cursor-home (`ESC[H`), in one write. No parsing, diffing, clipping or clearing by Kuchi.
  This deviates from the sketch's `const void *frame` (type was TBD). Kuchi does not
  retain `frame`. See [architecture.md](architecture.md#cell-grid-vs-ansi-string-decision).
- **Additions beyond the sketch:** `KuchiError` / `kuchi_strerror`, the key/modifier enums
  and the public `struct KuchiEvent` fields (`type`, `key`, `codepoint`, `mods`, `cols`,
  `rows`), and `KUCHI_MOD_*` bits.
- **One open terminal per process.** A second `kuchi_open` fails with `KUCHI_ERR_STATE`
  (restore hooks need process-global state).
- **Alt screen is idempotent, not counted:** enter/leave twice is a no-op, `kuchi_close`
  leaves it if active. Entering clears the screen.
- **Ctrl+C is a key**, not a signal: raw mode disables ISIG / `ENABLE_PROCESSED_INPUT`, and
  the key is reported as `KUCHI_KEY_CHAR`, codepoint `'c'`, `KUCHI_MOD_CTRL`.
- **Windows text path:** UTF-8 output via `SetConsoleOutputCP(CP_UTF8)` + `WriteFile`; input
  via `ReadConsoleInputW` converted to UTF-8; consoles without VT processing fail with
  `KUCHI_ERR_UNSUPPORTED`. Never run on Windows yet: see
  [development.md](development.md#cross-compile-check-of-the-windows-backend).
- **Restore hooks** do not override signal handlers the application already installed;
  see [architecture.md](architecture.md#m0-implementation-notes-v010).

---

## Decisions for v0.2.0

Made while adding the controlling-terminal path; all stay `experimental`.

```c
#define KUCHI_OPEN_CONTROLLING_TTY 1u
#define KUCHI_OPEN_FDS             2u
struct KuchiOpenOptions { unsigned flags; int in_fd; int out_fd; };
int kuchi_open_ex(KuchiTerm **out, const KuchiOpenOptions *opts);
/* KUCHI_ERR_NO_TTY = -7 (appended; -1..-6 unchanged) */
```

- **Additive.** `kuchi_open(out)` keeps its signature and behavior (stdin = input, stdout =
  output, `KUCHI_ERR_NOT_TTY` unless both are terminals). `kuchi_open_ex(out, NULL)` and
  `flags == 0` are exactly `kuchi_open`. `in_fd` / `out_fd` are ignored without
  `KUCHI_OPEN_FDS`. Zero-initialise the struct so fields added later default to 0.
- **`KUCHI_OPEN_CONTROLLING_TTY`.** Opens the controlling terminal and uses that one handle
  for input **and** output; fds 0, 1 and 2 are never read, written, tested or modified,
  whatever they point to (so `x=$(tool)`, `cmd | tool` and `tool > file` keep a clean
  stdout/stdin; Kuchi does not use stderr either).
  - POSIX: `open("/dev/tty", O_RDWR | O_NOCTTY | O_CLOEXEC)`, then `isatty()`, then moved
    with `fcntl(F_DUPFD_CLOEXEC, 3)` to an fd above stderr so a later `dup2` onto 0/1/2 by the
    application cannot clobber it. Raw mode, size, reads, writes and every restore path use that fd.
  - Windows: `CreateFileW(L"CONIN$")` and `CreateFileW(L"CONOUT$")` (read+write, shared),
    then the same VT-mode handling as `kuchi_open`.
  - **Ownership:** Kuchi owns what it opened; `kuchi_close` restores the terminal and then
    closes it. The `atexit` / signal / console-control restore paths do not close it (the
    process is ending) but write to and reset exactly that terminal.
- **Errors (exact).**
  - `KUCHI_ERR_NO_TTY`: the controlling terminal cannot be opened (no controlling terminal
    after `setsid`, daemon, `ENXIO`; `ENOENT`; permission denied; Windows: no console) or
    the opened device is not a terminal. Any other open failure is mapped the same way
    except `EMFILE` / `ENFILE`, which are `KUCHI_ERR_IO`.
  - `KUCHI_ERR_NOT_TTY` keeps its meaning for the stdio and `KUCHI_OPEN_FDS` paths; it is
    never returned for `KUCHI_OPEN_CONTROLLING_TTY`, and `NO_TTY` is never returned
    otherwise. A caller can fall back: try `kuchi_open`, on `NOT_TTY` try `CONTROLLING_TTY`,
    or go straight to the latter.
  - `KUCHI_ERR_ARG`: `out == NULL`, unknown flag bits, both flags together, or a negative fd
    with `KUCHI_OPEN_FDS`. `KUCHI_ERR_STATE` / `NOMEM` / `IO` / `UNSUPPORTED` as before.
  - **A failed open has no effect:** `*out == NULL`, nothing written to any terminal, no
    terminal mode changed, no descriptor left open, no handler installed, and the
    process is not left "open" (a retry gets the same error, not `KUCHI_ERR_STATE`).
- **`KUCHI_OPEN_FDS`.** Input from `in_fd`, output to `out_fd`; both must be terminals else
  `KUCHI_ERR_NOT_TTY` (including descriptors that are not open). Kuchi never closes them;
  they must stay open until `kuchi_close`. The restore hooks use them directly. On Windows
  they are CRT fds converted with `_get_osfhandle`. This is the "explicit fds" variant from
  the 0.2.0 plan; it costs ~15 lines because the backend now goes through two descriptors
  instead of hard-coded 0/1.
- **Capability detection.** *(Superseded by the 0.3.0 rules: see [Decisions for v0.3.0](#decisions-for-v030); the principle below still holds.)* Color level still comes from `NO_COLOR`, `COLORTERM`,
  `WT_SESSION` and `TERM` (the environment describes the user's terminal, which is the
  controlling terminal), never from whether stdout is a terminal. Whether the terminal exists
  is decided by the `isatty` / `GetConsoleMode` check on the descriptor that is
  actually used, and a failed check fails the open, so a color level is only ever
  reported for a verified terminal.
- **Windows runtime is unverified.** The `CONIN$` / `CONOUT$` and `_get_osfhandle` code is
  compile-checked with mingw-w64 only and has never run on Windows.
- **Not changed:** one terminal per process, events (key + resize), `kuchi_present`
  semantics, alt screen, restore guarantee, `kuchi_strerror` texts of existing codes.

---

## Decisions for v0.3.0

Made while implementing M1 (caps + present); all stay `experimental`. Everything is additive:
`kuchi_open`, `kuchi_open_ex`, their flags and every existing signature are unchanged.

```c
typedef struct KuchiCaps KuchiCaps;
struct KuchiCaps { KuchiColorLevel color; int sync_update; };
int kuchi_caps(const KuchiTerm *t, KuchiCaps *out);       /* KUCHI_ERR_ARG on NULL */
int kuchi_cursor_show(KuchiTerm *t, int visible);         /* visible != 0: ESC[?25h, 0: ESC[?25l */
```

- **One capability query.** `kuchi_caps()` returns the whole struct; `kuchi_color_level()` stays
  and returns the same `color`. Capabilities are inferred **once, at open time, after** the
  terminal was verified and put into VT mode, so they are only ever reported for the terminal
  that was actually opened (the 0.2.0 rule is kept: never from whether stdout is a tty).
- **No terminal queries, no terminfo.** The inference is a pure function of environment
  variables (and, on Windows, whether VT output processing is on): nothing is sent to the
  terminal and nothing is waited for. Rationale: a reply (DA1, `DECRQM`, XTGETTCAP) can arrive
  late, interleave with user input, or never come; Kuchi must not add a blocking or racy step to
  `kuchi_open`. The cost is that capabilities are only as good as the environment.
- **Color level rules** (priority order; the authoritative table with rationale is in
  [support-matrix.md](support-matrix.md), the
  code in `src/kuchi_caps.c`, the summary in the header):
  1. `KUCHI_COLOR` (`none`/`0`/`off`, `16`, `256`, `truecolor`/`24bit`, case-insensitive) is an
     explicit override and beats everything, including `NO_COLOR` (it is the more specific, user
     chosen setting); unrecognised values are ignored;
  2. `NO_COLOR` non-empty means none; 3. Windows without VT output processing means none;
  4. `TERM=dumb` means none, **even when `COLORTERM` says otherwise** (a change from 0.2.0);
  5. `COLORTERM` containing `truecolor`/`24bit` means truecolor;
  6. outside tmux/screen: `WT_SESSION`, or `TERM_PROGRAM` = `iTerm.app`, `WezTerm`, `ghostty`,
     `vscode` mean truecolor; `Apple_Terminal` means at least 256;
  7. `TERM`: `*-direct`, `*truecolor`, `xterm-kitty`, `xterm-ghostty`, `wezterm`, `alacritty`,
     `foot`, `foot-extra` mean truecolor; `*256color` means 256; unset means 256 on Windows and
     none elsewhere; anything else means 16.
  Inside tmux/screen (`TMUX` / `STY` set, or `TERM` starting with `screen` / `tmux`) the
  outer-terminal identity variables of rule 6 (and `KITTY_WINDOW_ID`) are ignored.
- **Cursor.** `kuchi_cursor_show(t, visible)` writes `ESC[?25h` / `ESC[?25l` on every call
  (no remembered state, so a terminal that was changed by a frame stays correct). The cursor is
  **visible after open**: the earlier docs never said it should be hidden while the application
  runs, and hiding it is a policy choice that belongs to the application (the demo hides it).
  **It is always made visible again**: `kuchi_close()`, the `atexit` hook, the fatal-signal
  handlers (POSIX) and the console-control handler / exception filter (Windows) all write
  `ESC[?25h`, whether or not it was hidden, and when the alt screen is active it is written
  again after `ESC[?1049l`. Cursor move/shape are **not** part of 0.3.0.
- **Synchronized update.** When `KuchiCaps.sync_update` is nonzero, `kuchi_present` writes one
  buffer `ESC[?2026h ESC[H <frame> ESC[?2026l`. Decision logic, no queries:
  `KUCHI_SYNC=1` forces on and `KUCHI_SYNC=0` forces off (only exactly these two values count);
  otherwise a **deny-list** (`TERM=dumb`, `TERM` starting with `linux`, inside tmux/screen,
  `TERM_PROGRAM=Apple_Terminal`) turns it off; otherwise an **allow-list** of terminals reported
  to support it (Windows Terminal via `WT_SESSION`; kitty; WezTerm; iTerm2; Alacritty; foot;
  Ghostty; contour) turns it on; **everything else is off** (safe default: an unknown terminal
  gets exactly the 0.2.0 bytes). There is no open flag; the environment variable is the opt
  in/out in 0.3.0 (see Open items). The list is documented per terminal, with the evidence
  level, in [support-matrix.md](support-matrix.md).
- **Never left inside a sync block.** Begin, home, frame and end are one `write`; the in-flight
  state is recorded before the write (`KuchiTerm::in_sync`, `volatile sig_atomic_t`) and
  cleared after a successful one (it stays set after a failed write). `kuchi_close()`, the
  `atexit` hook and the signal / console-control paths write `ESC[?2026l` **first** when it is
  set, before the reset and the alt-screen leave. Limit: Kuchi can only end a block it started;
  a caller whose own frame text contains `ESC[?2026h` is responsible for it (see
  [security.md](security.md)).
- **Unchanged:** the open functions and flags, error codes and `kuchi_strerror` texts, events,
  alt screen semantics, one terminal per process, the bytes `kuchi_present` writes on
  terminals without sync, and the restore guarantee (the alt-screen restore string only gained
  a trailing `ESC[?25h`).
- **Windows.** Both backends implement the same restore sequences (sync end, cursor show) and
  the Windows backend reports whether VT output processing is enabled (`kuchi_plat_vt_active`,
  an internal function) for the color rules. Compile-checked with mingw-w64 only; never run
  on Windows.
- **Internal seams (not public API):** `kuchi_caps_set_getenv()` (replace `getenv` for the
  inference), `kuchi_core_set_write_hook()` (capture every byte the core writes, so unit tests
  can drive `kuchi_present` / `kuchi_cursor_show` on a terminal that was never opened).

---

## Open items

Contract-level questions that are **not decided** (resolved ones stay listed, marked
**Resolved**). They are flagged here, not resolved unless stated.

1. **Driving Kuchi from PTY/stream file descriptors (Enpei).** Enpei needs a way to
   drive Kuchi from PTY or stream file descriptors (the earlier docs say "feed PTY
   bytes into Kuchi-shaped events, or a Kuchi remote backend"). An extension point
   such as an fd/stream backend is **not yet decided**. Recommended: decide before
   Enpei M1. Enpei's minimum Kuchi version for it is **TBD**.
   *Update (0.2.0):* the POSIX backend now runs entirely on two descriptors
   (`g_in_fd` / `g_out_fd`) and `KUCHI_OPEN_FDS` accepts them from the caller, so 0.2.0 is
   a **partial stepping stone**: the plumbing is fd-based and the options struct can grow.
   It is **not** the Enpei backend, because every fd is still required to be a terminal on
   which Kuchi sets termios modes, sends `TIOCGWINSZ` and installs process-wide restore hooks.
   Enpei would additionally need a "stream" mode (non-tty or pty-master fds, size supplied by
   the caller, no mode changes, no process-global hooks, possibly several instances), which
   conflicts with the one-terminal-per-process rule. Not done in 0.2.0.
2. **Cell grid vs ANSI string buffer.** **Resolved for v0.1.0 (decided by the project
   owner, 2026-12-12): ANSI string buffer.** `kuchi_present` takes a UTF-8 string with
   ANSI/VT sequences and writes it verbatim (see Decisions above); there are no damage
   regions. The present API is accepted for 0.1.0 but remains `experimental`; a cell grid
   could be added later behind a different entry point.
3. **`KuchiEvent` shape.** 0.1.0 ships key and resize events (fields listed under
   Decisions). Mouse, bracketed paste and "tick" events are not fixed and not implemented.
4. **Cursor API.** *Partly resolved in 0.3.0:* show/hide is `kuchi_cursor_show(t, visible)`
   (see [Decisions for v0.3.0](#decisions-for-v030)). Cursor **move** and **shape** are still
   absent; names and signatures are not fixed. Whether the cursor should be hidden by default
   while the application is active is not decided (0.3.0: visible by default, always restored).
5. **Error code values** for `int`-returning functions. 0.1.0 has provisional symbolic
   names (`KUCHI_ERR_*`, negative); the numeric values and names are not frozen.
6. **External substrate (M3).** Whether one is evaluated behind `kuchi_*`, and if so
   whether it becomes an optional target, is undecided; nothing is fetched today.
7. **M1 remainder vs the v0.2.0 tag.** **Resolved (decided by the project owner, 2026-12-14):**
   `v0.2.0` stays "the controlling-terminal release (between M0 and M1)" and the four M1
   deliverables ship as `v0.3.0`; Kuchi's own tags are M1 = `v0.3.0`, M2 = `v0.4.0`,
   M3 = `v0.5.0` (see [milestones.md](milestones.md#how-v020-maps-to-the-milestones) and
   [Versioning](#versioning)). Repos that wrote "Kuchi M2 = v0.3.0" must update their pins.
8. **Background jobs (`SIGTTOU` / `SIGTTIN`).** A tool started in the background that opens
   `/dev/tty` stops when it changes modes. Whether `kuchi_open_ex` should check
   `tcgetpgrp()` and fail instead (new error code) is **not decided**; 0.2.0 leaves the OS behavior.
9. **Windows runtime of the controlling-terminal path** is unverified (compile-check only);
   it needs a run on Windows Terminal and conhost with redirected stdin/stdout.
10. **Synchronized-update list maintenance.** The allow-list is "reported", not verified against
    vendor documentation or real terminals, and versions differ (support-matrix.md). Whether to
    keep an in-code list at all, add a programmatic opt in/out (an open flag or setter; 0.3.0
    only has `KUCHI_SYNC=0/1`), or probe with `DECRQM ?2026` where the terminal answers is **not
    decided**. A wrong entry costs at worst a non-atomic frame on a terminal that ignores the
    sequence (reported behavior of unknown private modes; unverified here).
11. **Capability struct growth.** `KuchiCaps` has two fields; more (cursor shape, bracketed
    paste, mouse, Unicode width policy) are plausible. There is no ABI promise, so fields may
    be added in a 0.x minor; whether it should carry a size/version field is undecided.
12. **Real-terminal and Windows verification of M1** (Windows Terminal, conhost, xterm,
    kitty, ...): nothing was run on a real emulator and the Windows backend never ran. The
    support matrix lists each claim as reported/unknown until someone does.
13. **Color inference corner cases** that need a decision with evidence: conhost reported as
    256 (conservative, though newer consoles do 24-bit); `TERM_PROGRAM=vscode` as truecolor;
    mintty / Cygwin / MSYS ptys on Windows; `COLORTERM` values other than `truecolor`/`24bit`.
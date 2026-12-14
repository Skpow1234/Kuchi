# Changelog

All notable changes to Kuchi are documented here, in the style of
[Keep a Changelog](https://keepachangelog.com/). Versions follow
[docs/contract.md](docs/contract.md#versioning).

## [Unreleased]

## [0.4.0] - 2026-12-14

Milestone M2 (hardening). **No public symbol was added, removed or changed** except the version
macros (`KUCHI_VERSION_MINOR` 4): source-compatible with 0.3.0. Pre-1.0: **0.x may break**, and
this release changes process-level behavior listed under Changed. Two of the four M2
deliverables are complete; the crash/kill checklist and "CI green" are **not** (see
"Not verified").

### Added
- Parser hardening tests and an input-parser fuzz harness (no new dependency):
  `tests/test_input_limits.c`, `tests/test_poll.c`, `tests/test_restore.c`,
  `tests/fuzz_input.c` (standalone: `fuzz_input [bytes [seed]]`, also a `unit` test).
- Integration test `tests/test_pty_kill.c` (Linux pty): hostile input through a real pty with a
  flat memory check, nine fatal signals, abort / bad write / stack overflow, an exit with a full
  non-blocking tty, `SIGKILL` / `_exit()` documented as unrestorable, and resize edge cases.
  `helper_open` gained keys `A U O E F N # ?`.
- Internal test seams (not public API): `kuchi_core_set_io_hooks()`,
  `kuchi_restore_sequence()`, `kuchi_input_state_valid()`.
- Tests: ctest 8 -> 13 (`unit` 5 -> 9, `integration` 3 -> 4); unit test cases 74 -> 138
  (16 + 25 + 15 + 8 new); checks in the new programs: 3236 (`test_input_limits`), 1,050,927
  (`test_poll`), 231 (`test_restore`), 12 + about 43 M fuzzed bytes (`fuzz_input`), 364
  (`test_pty_kill`).
- CI (`.github/workflows/ci.yml`): Linux Release build with `-Werror` and a longer fuzz run, a
  Linux ASan + UBSan job, and a Windows (MSVC) Release run of the unit tests in addition to
  Debug. **Not yet run on GitHub.**
- Docs: kill/crash restore checklist, fuzzing and hardening-tests sections in
  `docs/development.md`; Decisions for v0.4.0 and open items 14 to 21 in `docs/contract.md`;
  hardening section in `docs/security.md`; milestone, roadmap, support-matrix and README updates.

### Changed
- **Input limits are explicit and tested:** `kuchi_poll` reads at most `KUCHI_IN_BUF_SIZE` (256)
  bytes per call; a backend read that reports more now returns `KUCHI_ERR_IO` (shipped backends
  cannot do this). A CSI parameter run over `KUCHI_INPUT_MAX_SEQ` (32) bytes is skipped, as in
  0.3.0, with every end condition now pinned by tests. The `kuchi_input_*` functions accept NULL
  arguments.
- **Resize:** a failed size query, or a reported size with 0 columns or 0 rows, is ignored and
  no resize event is produced (before: a 0-sized event could reach the caller).
- **Restore is a single `write`** of a string built by one shared function on POSIX and
  Windows (same bytes as 0.3.0).
- **POSIX, signals (behavior change):** the restore in `kuchi_close` and at `atexit` blocks
  `SIGINT` / `SIGTERM` / `SIGHUP` / `SIGQUIT` until it is done; the fatal handlers run with those
  signals blocked and with `SA_ONSTACK`; if the opening thread has no alternate signal stack
  Kuchi installs a 64 KiB static one (removed on close when still its own).
- **POSIX, full output queue (behavior change):** the restore waits (up to about 2 s without
  progress) when a non-blocking tty returns `EAGAIN` instead of dropping the restore.

### Fixed
- A second fatal signal during a restore killed the process with the terminal still raw.
- A restore written to a non-blocking tty with a full output queue was lost.
- A signal during the `atexit` restore could kill the process before termios was reset.
- A stack-overflow `SIGSEGV` could not run the handler (no stack), leaving the terminal raw.
  (All four were found by `test_pty_kill`; it fails on the 0.3.0 POSIX backend.)

### Not verified
- The kill/crash restore checklist was **not run by hand on any real terminal emulator**, and
  nothing hardened ran on Windows (compile-checked with mingw-w64 only). M2 items "Crash/kill
  restore checklist" and "CI on Windows + Linux" stay unchecked in `docs/milestones.md`.
- The new unit tests were built with gcc 15 (Debug and Release with `-Werror`, ASan + UBSan) and
  cross-compiled with mingw-w64, **not with MSVC**. macOS was not added.
- The fuzz harness is deterministic and not coverage-guided; no findings in 415 M + 160 M
  bytes (Release) and in the default run under ASan + UBSan is not proof of absence.
- `SIGKILL`, `_exit()` and power loss still leave the terminal raw; open items in the
  contract (OSC/DCS/APC strings, `TCSAFLUSH` drain, job-control stops) are not addressed.

## [0.3.0] - 2026-12-14

Source-compatible with 0.2.0 and 0.1.0: `kuchi_open` and `kuchi_open_ex` are unchanged and
everything new is additive. This release completes milestone M1 (caps + present) for the POSIX
backend; `v0.2.0` stays "the controlling-terminal release (between M0 and M1)" and Kuchi's own
milestone tags are renumbered: M1 = v0.3.0, M2 = v0.4.0, M3 = v0.5.0 (owner decision; resolves
contract Open item 7).

### Added
- `KuchiCaps` / `int kuchi_caps(const KuchiTerm *t, KuchiCaps *out)`: color level and
  `sync_update`, inferred once at open time from the environment of the terminal that was
  actually opened (no terminal queries, no terminfo).
- Color level inference rules (`kuchi_color_level` follows them): `KUCHI_COLOR` override,
  `NO_COLOR`, Windows VT-mode result, `TERM=dumb`, `COLORTERM`, `WT_SESSION` and `TERM_PROGRAM`
  (outside tmux/screen), `TERM` names (`xterm-kitty`, `alacritty`, `foot`, `*-direct`, ...).
- `int kuchi_cursor_show(KuchiTerm *t, int visible)`: `ESC[?25h` / `ESC[?25l`. The cursor is
  visible after open and is made visible again on every exit path (`kuchi_close`, `atexit`,
  fatal signals, Windows console-control handler and exception filter).
- Synchronized update: `kuchi_present` writes `ESC[?2026h ESC[H <frame> ESC[?2026l` as one buffer
  when `KuchiCaps.sync_update` is set. Decided without queries: `KUCHI_SYNC=1/0` override,
  deny-list (`dumb`, `linux`, tmux/screen, Apple Terminal), allow-list (Windows Terminal, kitty,
  WezTerm, iTerm2, Alacritty, foot, Ghostty, contour), unknown terminals get none. A frame in
  flight when the process dies is closed (`ESC[?2026l`) by the restore paths before the alt
  screen is left.
- `docs/support-matrix.md`: support matrix (Windows Terminal, conhost, xterm-compatible, kitty,
  WezTerm, iTerm2, Alacritty, foot, Ghostty, Apple Terminal, VS Code, tmux/screen, Linux console)
  and the inference rules, each claim marked "tested here (pty only)", "reported" or "unknown".
- `examples/hello_alt_screen` reports `color: <level>   sync: on|off`, hides the cursor while
  running, and gets synchronized update through `kuchi_present` where supported.
- Tests (unit test cases 40 -> 74, ctest tests 6 -> 8): `test_caps` extended (14 new cases,
  157 checks: color environment matrix, sync allow/deny/override, getenv hook), new
  `test_present` (20 cases, 100 checks: cursor sequences, present framing with and without
  sync, `in_sync` lifecycle, invalid arguments, `kuchi_caps`), new integration test
  `test_pty_caps` (26 pty scenarios, 184 checks: demo color level per environment, sync markers present/absent and
  balanced in the byte stream, a block in flight closed on SIGTERM / `exit()`, cursor visible
  again after normal exit, `exit()` without close, SIGTERM, SIGHUP, SIGSEGV). `helper_open`
  gained keys `h` (hide cursor), `s` / `S` (simulate a frame in flight, then SIGTERM / exit).
- docs: contract (new API, Decisions for v0.3.0, tag scheme, compatibility, open items),
  milestones (M1 ticked with a verified note; renumbered tags), architecture, development,
  security, README.

### Changed
- Milestone tags renumbered in Kuchi's own docs: M1 = v0.3.0, M2 = v0.4.0, M3 = v0.5.0; v0.2.0
  is recorded as the controlling-tty release between M0 and M1.
- Color inference corner cases (see contract, "Decisions for v0.3.0"): `TERM=dumb` now wins over
  `COLORTERM`; inside tmux/screen the outer terminal's `WT_SESSION` / `TERM_PROGRAM` are ignored;
  `TERM_PROGRAM` (iTerm.app, WezTerm, ghostty, vscode, Apple_Terminal) and more `TERM` names
  are recognised. `kuchi_color_level` is now computed after the terminal was verified and put
  into VT mode instead of before it.
- The restore string used while the alt screen is active ends with `ESC[?25h` as well (cursor
  shown after leaving the alt screen).
- Version bumped to 0.3.0 (`project(VERSION)` and `KUCHI_VERSION_MINOR`).

### Not verified
- The Windows backend changes (`kuchi_plat_vt_active`, sync end on restore) are compile-checked
  with mingw-w64 only; nothing ran on Windows.
- No real terminal emulator was used: the pty tests check the bytes Kuchi writes, not how any
  terminal reacts. The allow-list of terminals that support synchronized update is "reported"
  (author's knowledge, not re-checked against vendor documentation); see docs/support-matrix.md.
- "Draw a static frame without obvious tear" (M0) is still not judged visually.
## [0.2.0] - 2026-12-14

Source-compatible with 0.1.0: `kuchi_open` is unchanged. This release ships the
controlling-terminal feature only; it does **not** complete milestone M1 (see
docs/milestones.md).

### Added
- `kuchi_open_ex(KuchiTerm **out, const KuchiOpenOptions *opts)` and `struct KuchiOpenOptions`
  (`flags`, `in_fd`, `out_fd`): open a terminal other than stdin/stdout.
  - `KUCHI_OPEN_CONTROLLING_TTY`: open `/dev/tty` (POSIX; read+write, `O_NOCTTY`, close-on-exec,
    moved above fd 2) or `CONIN$` / `CONOUT$` (Windows) and use it for both input and output;
    fds 0/1/2 are never touched, so Kuchi works under `x=$(tool)`, `cmd | tool` and
    `tool > file`.
  - `KUCHI_OPEN_FDS`: use caller-owned terminal fds (`in_fd`, `out_fd`); never closed by Kuchi.
- `KUCHI_ERR_NO_TTY` (-7): no controlling terminal could be opened. Existing codes keep their
  values; `KUCHI_ERR_NOT_TTY` is unchanged for `kuchi_open` and `KUCHI_OPEN_FDS`.
- `examples/confirm`: a yes/no prompt that draws on the controlling terminal and prints
  `yes` / `no` on stdout (works in `$(...)`).
- Tests: `test_open` (18 unit tests: option validation, error mapping, no-leak on failure, fds
  path) and `test_pty_tty` (integration: controlling terminal with stdout redirected to a
  file and stdin from /dev/null or a pipe, old `kuchi_open` still `NOT_TTY`, no controlling
  terminal, restore on `q` / `exit()` / SIGTERM / SIGHUP / SIGSEGV, resize, `KUCHI_OPEN_FDS`,
  `confirm` end to end) with the `helper_open` test program.
- docs: contract (new API, thread/signal/fork statements, compatibility, Enpei stepping-stone
  note), architecture (terminal selection), security (`/dev/tty`), milestones (how 0.2.0 maps
  to M1), development, README.

### Changed
- The backends no longer hard-code fds 0 and 1 / the standard handles: terminal modes, size,
  reads, writes and the signal / `atexit` / console-control restore all use the terminal that
  was actually opened. Behavior of `kuchi_open` is identical.
- Version bumped to 0.2.0 (`project(VERSION)` and `KUCHI_VERSION_MINOR`).

### Not verified
- The Windows implementation of `CONIN$` / `CONOUT$` and `KUCHI_OPEN_FDS` is compile-checked
  with mingw-w64 only; it has never run on Windows, and no real terminal emulator was used
  (the Linux tests use a pty created by the test).
## [0.1.0] - 2026-12-12

### Added
- Initial documentation baseline.
- M0 implementation: `kuchi_open` / `kuchi_close` with guaranteed mode
  restore (`atexit` plus best-effort signal / console-control hooks), alt screen, key and resize
  events through an OS-independent input parser, `kuchi_size`, basic `kuchi_color_level`,
  `kuchi_present`, POSIX tty backend, Windows VT console backend (compile-checked only),
  `examples/hello_alt_screen`, CMake build, unit and pty integration tests, CI workflow, and
  mingw-w64 in the Containerfile for a Windows cross-compile check.

### Changed
- `kuchi_present` presents an **ANSI string buffer**, not a cell grid: it takes a UTF-8 string
  with ANSI/VT sequences and writes it verbatim after cursor-home, no diffing or parsing
  (decided 2026-12-12; resolves the cell-grid-vs-string open item for 0.1.0, API still
  `experimental`). See docs/contract.md and docs/architecture.md.

# Changelog

All notable changes to Kuchi are documented here, in the style of
[Keep a Changelog](https://keepachangelog.com/). Versions follow
[docs/contract.md](docs/contract.md#versioning).

## [Unreleased]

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

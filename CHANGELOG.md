# Changelog

All notable changes to Kuchi are documented here, in the style of
[Keep a Changelog](https://keepachangelog.com/). Versions follow
[docs/contract.md](docs/contract.md#versioning).

## [Unreleased]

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

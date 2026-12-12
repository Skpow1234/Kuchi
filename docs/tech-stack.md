# Kuchi - Tech stack

## Tech stack

| Choice | Recommendation |
|--------|----------------|
| Language | **C17** |
| Compilers | MSVC (Windows primary), clang/gcc (Unix CI) |
| Build | CMake target `kuchi` (static lib) |
| Containers | Podman (Linux gcc image via `Containerfile`); see [development.md](development.md) |
| Test | CTest; parser unit tests; optional PTY integration |
| Lint | `/W4` / clang-tidy |
| Deps | **None** for MVP (VT-only). Optional later: termbox2 under the hood |

### Platform backends

| Platform | Approach |
|----------|----------|
| **Windows** | `ENABLE_VIRTUAL_TERMINAL_PROCESSING` / ConPTY where available; explicit legacy fallbacks; UTF-16 API boundary carefulness |
| **Unix** | POSIX tty + VT sequences; terminfo **optional**, not day one |
| Abstraction | One `kuchi_*` API; `#ifdef` backends |

### Cell grid vs ANSI string

| Approach | Pros | Cons |
|----------|------|------|
| **Cell grid** (termbox-like) | Diffing, damage regions, clearer cursor model | More code up front |
| **ANSI string buffer** | Faster to prototype | Harder partial redraw |

**Best approach:** pick **one** in Phase 0 and stick to it for v1. Prefer cell
grid if WinTune-class dashboards need damage regions soon; else string buffer
is fine to start.

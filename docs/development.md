# Kuchi - Local development

How to build, test and run Kuchi locally. The commands use the
`CMakeLists.txt` at the repo root (layout: [architecture.md](architecture.md)). Useful options:
`-DKUCHI_WARNINGS_AS_ERRORS=ON` (default OFF), `-DKUCHI_BUILD_TESTS` / `-DKUCHI_BUILD_EXAMPLES`
(default ON only when Kuchi is the top-level project).

## Quick start (this repo only)

Clone only this repo; nothing else is needed.

```powershell
git clone https://github.com/Skpow1234/Kuchi.git
cd Kuchi
```

Native Windows, gcc (MinGW-w64):

```powershell
cmake -S . -B build-win -G "MinGW Makefiles"
cmake --build build-win
ctest --test-dir build-win -L unit --output-on-failure
```

Native Windows, MSVC (from "Developer PowerShell for VS"; MSVC is the primary Windows compiler):

```powershell
cmake -S . -B build-msvc
cmake --build build-msvc --config Debug
ctest --test-dir build-msvc -C Debug -L unit --output-on-failure
```

Podman (Linux, gcc):

```powershell
podman build -t kuchi-dev -f Containerfile .
podman run --rm -it -v "$((Get-Location).Path):/work/Kuchi" -w /work/Kuchi kuchi-dev bash

# inside the container
cmake -S . -B build-linux -G Ninja
cmake --build build-linux
ctest --test-dir build-linux -L unit --output-on-failure
```

Use a separate build folder per environment (`build-win`, `build-msvc`,
`build-linux`) so CMake caches do not clash.

## Dependencies

See [relations.md#requires](relations.md#requires). Kuchi requires **none**: it uses
only the CRT, the Win32 console and the POSIX tty. **Nothing is fetched**, so there is
no `cmake/Dependencies.cmake`, no `<DEP>_TAG` variable and no `FETCHCONTENT_*` override
to set for building Kuchi. There are no optional dependency targets either.

For reference, the convention used by repos that do have upstreams is a
`cmake/Dependencies.cmake` with one `<DEP>_TAG` cache variable per dep (default
`main` until the dep's first tag exists, then a `vX.Y.Z` tag) and optional deps behind
`<NAME>_WITH_<DEP>` options (default OFF). Kuchi has neither. If an external terminal
substrate is ever evaluated (M3, see [milestones.md](milestones.md)), it would have to follow that
optional-target rule and stay OFF by default; the core never requires it.

## Working on several repos at once

Kuchi has no upstream, so there is nothing to override when building Kuchi.

Informational (for people working on a repo that uses Kuchi): the consumer overrides
its fetched Kuchi with a local checkout using CMake's built-in flag, for example
`-DFETCHCONTENT_SOURCE_DIR_KUCHI=../Kuchi` natively or
`-DFETCHCONTENT_SOURCE_DIR_KUCHI=/work/Kuchi` inside Podman with `-v <Foundation>:/work`.
Add `-DFETCHCONTENT_FULLY_DISCONNECTED=ON` to stay offline. Personal overrides belong
in `CMakeUserPresets.json`, which is gitignored.

Release flow from Kuchi's side: tag Kuchi (`v0.1.0` for M0, `v0.2.0` for the controlling-tty
release, `v0.3.0` for M1, `v0.4.0` for M2, `v0.5.0` for M3), then consumers bump their own
`KUCHI_TAG` and run their integration tests.

The `Foundation/` folder is only a local convenience; nothing in this repo requires it.

## Standalone mode

Everything works from a single clone: configure, build, `ctest -L unit`, and the demos.
There is no upstream, so **there are no fakes** (no `tests/fakes/` directory).

| CTest label | What it contains | Needs a tty? |
|-------------|------------------|--------------|
| `unit` | Parser / escape-sequence tests driven by **byte fixtures**: golden byte streams to `KuchiEvent` (arrows, enter, esc, resize sequences), input buffer caps, overlong ESC and paste-storm rejection, capability inference (color level, synchronized-update allow/deny/override) from fixture environments (`test_caps`; the environment is injected, nothing is read from the machine), and the byte framing of `kuchi_present` / `kuchi_cursor_show` with and without sync on a terminal that was never opened, through the internal write hook (`test_present`). Fast, deterministic. | No |
| `integration` | Real-tty demos: `examples/hello_alt_screen` on **Windows Terminal** and on one Unix tty (the M0 exit criterion); alt screen restore, cursor, synchronized update, resize, kill/crash restore checklist (M2). Implemented so far: `test_pty` (Linux), which runs the demo inside a pseudo-terminal it creates itself (so it needs no tty of its own), sends keys and a resize, and checks alt screen enter/leave, the frame text, and termios restore after q / Esc / Ctrl+C / SIGTERM / SIGHUP / SIGSEGV. Since 0.2.0 also `test_pty_tty` (Linux): runs `tests/helper_open` and `examples/confirm` in a pty that is their **controlling** terminal while their stdin is `/dev/null` or a pipe and their stdout is a file, and checks `kuchi_open_ex` (draws and reads on the pty, stdout untouched, old `kuchi_open` still `NOT_TTY`, no controlling terminal gives `NO_TTY` with nothing drawn, restore on q / `exit()` / SIGTERM / SIGHUP / SIGSEGV, resize, `KUCHI_OPEN_FDS`, `confirm` end to end). Since 0.3.0 also `test_pty_caps` (Linux; see [below](#capabilities-cursor-and-synchronized-update-030)): color level reported by the demo per environment, synchronized-update markers in the byte stream, cursor restored visible on every exit path. Windows has no automated tty test. | Yes (pty tests: no, they make their own) |

Since 0.4.0 (M2) the `unit` label also has `test_input_limits` (parser caps, overlong ESC, truncation
at every byte boundary), `test_poll` (`kuchi_poll` through the read / clock / size hooks),
`test_restore` (the restore string of every exit path) and `fuzz_input` (the fuzz harness, fixed
seed); the `integration` label gained `test_pty_kill`. See [Hardening tests (0.4.0)](#hardening-tests-040).
The fuzz harness reuses the same byte-in / event-out entry point as the other parser tests.

What cannot run in a container:

- The **Windows VT backend** (and Windows Terminal / conhost behavior): build and run natively on Windows. The container can only *compile-check* it with mingw-w64 (see [Cross-compile check](#cross-compile-check-of-the-windows-backend)).
- Any real-tty demo without `podman run -it`: a plain container has no tty, so run demos with `-it`.
- The container exercises the **POSIX tty** backend only.

What Kuchi offers downstream (informational, not a promise): a source-level contract in
[contract.md](contract.md). No headless test harness is planned in the docs.

## Podman

The image (`Containerfile`) is gcc 15 (official `gcc` image) with cmake, ninja, gdb and mingw-w64.
**The container builds and runs the POSIX tty backend only**; the Windows VT backend must
be built and run natively on Windows (the container can only cross-compile it, see below).
Run demos with `-it` so the container has a real tty.

```powershell
# one-time: build the image
podman build -t kuchi-dev -f Containerfile .

# start a shell in the container (this repo mounted)
podman run --rm -it -v "$((Get-Location).Path):/work/Kuchi" -w /work/Kuchi kuchi-dev bash

# inside the container
cmake -S . -B build-linux -G Ninja
cmake --build build-linux
ctest --test-dir build-linux -L unit --output-on-failure
```

No override flags are needed because Kuchi has no dependencies. If you want sibling repos
visible for work on another project, mount the parent folder instead
(`-v "$((Resolve-Path ..).Path):/work"`), but Kuchi does not need it.

If the mount is empty, run `podman machine start` first and make sure the repo
is under a folder shared with the Podman machine (`C:\Users\...` by default).

## Hardening tests (0.4.0)

M2 adds four unit-tier programs and one pty program. All unit-tier sources are plain C17 with no
OS headers (they are built by the Windows CI job too); only `test_pty_kill` is POSIX.

| Program | Label | What it pins down |
|---------|-------|-------------------|
| `test_input_limits` | unit | The CSI parameter cap (`KUCHI_INPUT_MAX_SEQ`, 32 bytes) at every length from 0 to cap + 40, every class of parameter / intermediate byte, what ends a discarded sequence (a new ESC, a control byte, a high byte, the escape timeout), ESC storms and megabyte floods, parameter clamping (more than 4 parameters is dropped), 18 key sequences truncated at **every** byte boundary (never reported as the complete key, resolved by the timeout, parser clean afterwards), NULL arguments, the state-validity checker |
| `test_poll` | unit | `kuchi_poll()` on a `KuchiTerm` that was never opened, through `kuchi_core_set_io_hooks()` (scripted read chunks, a fake clock, fake sizes): chunking does not change events, the 256-byte read cap (a backend that over-delivers is `KUCHI_ERR_IO`), overlong CSI split across reads, 1 MiB paste storm with no allocation, at most one read per `poll(0)` under a flood, the deadline under a flood, the ESC timeout, resize edge cases (same size, failing query, 0 / negative sizes ignored, 1x1 and 65535x65535 reported, resize storms), NULL arguments, `INT_MAX` timeout |
| `test_restore` | unit | `kuchi_restore_sequence()`: the exact bytes for the four states (alt screen on/off, sync block in flight or not), buffer too small / exact / NULL, no state modified, the flags as the core drives them (alt flag set before the write, a failed present keeps the sync debt), `kuchi_close(NULL)` and closing a never-opened terminal |
| `fuzz_input` | unit | The fuzz harness, see below |
| `test_pty_kill` | integration (Linux) | The automated half of the [kill/crash checklist](#crashkill-restore-checklist-m2), hostile input through a real pty (2.2 MB: overlong CSI, 1000-ESC storms, truncated UTF-8, pastes; exact event count; resident memory flat; still responsive; clean exit), 2 MiB of random bytes, and resize edge cases (0x0, 1x1, 65535x65535, a burst of 200) |

The unit tier needs no terminal. Its seams are internal and not public API: the write hook
(0.3.0) and, new in 0.4.0, `kuchi_core_set_io_hooks()` (read / clock / size) in
`src/kuchi_internal.h`. `tests/helper_open.c` grew keys for `test_pty_kill`: `A` (abort), `U`
(write to a `PROT_NONE` page), `O` (stack overflow), `E` (`_exit(0)`), `F` (1 MiB frame, blocks
while nobody reads the pty), `N` (make the tty non-blocking and fill its output queue), `#` / `?`
(count events instead of drawing them).

### Fuzzing the input parser

`tests/fuzz_input.c` needs no fuzzing engine and no dependency: a deterministic xorshift
generator drives the byte-in / event-out parser that `kuchi_poll` uses.

```sh
build-linux/tests/fuzz_input                 # budget 8 000 000, seed 1 (what ctest runs; about 1 s)
build-linux/tests/fuzz_input 300000000 7     # a long run: [bytes [seed]]
```

Cases: every one- and two-byte input, every string of up to 4 bytes over a 35-byte alphabet of
the bytes that matter (and 5 over 20), long random streams, mutated valid sequences (bit flips,
drops, duplicates, truncations), a timeout after almost any byte, the flush contract, three
hostile shapes in rotation (unterminated CSI, ESC storm, stray UTF-8 bytes), a UTF-8 round trip
of every scalar value (surrogates and overlong forms must become U+FFFD), and determinism (same
seed, same event digest). **Every** byte is checked: at most 2 events, each event well formed,
`kuchi_input_state_valid()`, flush leaves nothing pending, and after any input plus a timeout a
plain `x` is exactly one plain `x`. A finding prints the case, the seed and the last bytes fed in
hex. The `bytes` argument is the budget of the random-stream cases; the exhaustive and
mutation cases add to it (the default run feeds about 43 million bytes in total and prints
the exact numbers). Turn those bytes into a fixture in `test_input_limits.c` and fix the parser. Exit code 0
means no findings. It is not coverage-guided (no libFuzzer / AFL++): that would add a tool
dependency, and it was not available here.

### Crash/kill restore checklist (M2)

What must be true after the process ends, whichever way. "Automated" is `test_pty_kill` (or the
older pty tests) on the POSIX backend in a pty; "by hand" is the Verify line of M2 and has **not
been run** on any real terminal emulator or on Windows.

To run it by hand: start `build/hello_alt_screen` in a terminal, end it as the row says (from a
second terminal with `kill -<SIG> <pid>`, or by closing the window), and check that the shell
prompt is usable: typed characters echo, Enter and the arrow keys work as before, the cursor is
visible, and the main-screen contents from before the run are back.

| End of the process | Expected | Automated (pty, Linux) | By hand |
|--------------------|----------|------------------------|---------|
| `q`, Esc, Ctrl+C (a key in raw mode), `kuchi_close()` | everything restored | `test_pty`, `test_pty_tty`, `test_pty_kill` | not run |
| `exit()` without `kuchi_close()` | restored by the `atexit` hook | `test_pty_tty`, `test_pty_caps` | not run |
| `SIGTERM`, `SIGHUP` (closing the window sends `SIGHUP`), `SIGINT`, `SIGQUIT` sent from outside | restored, then the process dies of that signal | `test_pty`, `test_pty_kill` | not run |
| `SIGABRT` / `abort()`, `SIGSEGV`, `SIGBUS`, `SIGFPE`, `SIGILL`; a write to an unmapped page; a **stack overflow** | restored, then it dies of the signal (the handler runs on an alternate stack when the thread has none) | `test_pty_kill` | not run |
| A second fatal signal while the first one's restore is still writing | the restore finishes, the first signal wins | `test_pty_kill` | not run |
| `exit()` while the tty is non-blocking and its output queue is full, with and without a `SIGTERM` meanwhile | the restore waits (up to about 2 s) for room instead of giving up, then restores | `test_pty_kill` | not run |
| `SIGKILL`, `_exit()`, power loss | **cannot be restored** (no code runs). Asserted: the tty stays raw and on the alternate screen. Typical manual recovery is the `reset` command; not verified here | `test_pty_kill` asserts the unrestored state | not run |
| `SIGSTOP` / `SIGTSTP` | Kuchi has no handler: the process stops with the terminal still raw until it continues (Ctrl+Z itself is a key in raw mode). Not tested | no | not run |
| Windows: console-control event (Ctrl+Break, window close, logoff), unhandled exception, normal exit | restore through the console-control handler / exception filter / `atexit` | **no** (never run on Windows) | not run |

Known limits, not fixed: restore writes the sequence and calls `tcsetattr(TCSAFLUSH)`, which
waits for the output queue to drain, so a terminal that has stopped reading can still delay the
exit (the write itself gives up after about 2 s; the drain does not); a signal that arrives
**before** Kuchi's handlers are installed or after `kuchi_close()` is not Kuchi's business;
only the thread that opened the terminal gets the alternate signal stack.

## Capabilities, cursor and synchronized update (0.3.0)

Three layers, as for the controlling-terminal path:

- `test_caps` and `test_present` (`unit`, no terminal): the environment matrix for color level
  and sync (`KuchiEnv` fixtures, plus the `kuchi_caps_set_getenv()` hook), the exact bytes of
  `kuchi_present` (with / without sync, empty, large, binary frames, one write per frame),
  `kuchi_cursor_show`, the `in_sync` flag lifecycle and argument validation. They capture what
  the core writes with `kuchi_core_set_write_hook()` on a calloc'd `KuchiTerm`.
- `test_pty_caps` (`integration`, Linux): runs `examples/hello_alt_screen` and `tests/helper_open`
  in a pty with a **cleared environment** plus exactly the variables of each scenario (only
  `ASAN_OPTIONS` / `UBSAN_OPTIONS` / `LSAN_OPTIONS` are kept, so the sanitizer note below still
  applies), and checks the demo's `color:` / `sync:` line, the sync markers in the byte stream
  (present / absent, balanced, never nested, a block in flight closed on SIGTERM and `exit()`), and
  that the last cursor sequence is "show" after `q`, `exit()` without `kuchi_close`, SIGTERM,
  SIGHUP and SIGSEGV.
- By hand, from a real terminal, to see what the inference says there (nothing here has been run
  on a real emulator):

```sh
build-linux/hello_alt_screen                       # frame shows "color: ...   sync: on|off"
KUCHI_SYNC=1 build-linux/hello_alt_screen          # force synchronized update on
KUCHI_COLOR=16 build-linux/hello_alt_screen        # force the 16-color path
```

User-facing switches: `KUCHI_COLOR=none|16|256|truecolor`, `KUCHI_SYNC=0|1`, `NO_COLOR`.

## Controlling-terminal path (0.2.0)

`kuchi_open_ex(..., KUCHI_OPEN_CONTROLLING_TTY)` is exercised in three layers:

- `test_open` (`unit`): option validation, error mapping, no leaked fd after a failed open. It
  needs no terminal: the POSIX open path is pointed at fixture paths through the internal
  `kuchi_plat_set_tty_path()` seam, and the fds path is fed pipes, `/dev/null` and closed fds.
  It also passes (skipping the stdin/stdout checks) when you run it by hand on a real terminal.
- `test_pty_tty` (`integration`, Linux): a real success path, see the table above.
- By hand, from a real terminal (`podman run -it ...`), after building:

```sh
answer=$(build-linux/confirm "Delete everything?")   # prompt drawn on the terminal
echo "exit=$? answer=$answer"                        # exit=0 answer=yes   (n: 1/no, Esc: 130/empty)
echo data | build-linux/confirm "Proceed?" > /tmp/result.txt; cat /tmp/result.txt
build-linux/confirm --stdio "x" > /tmp/r.txt         # v0.1.0 behavior: refused, stdout is not a tty
```

Run the pty tests repeatedly when touching timing-sensitive code (they must be deterministic):

```bash
for i in $(seq 1 20); do ctest --test-dir build-linux -L integration || break; done
```

Sanitizers: configure with
`-DCMAKE_C_FLAGS="-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer"`
and run the integration tests with
`ASAN_OPTIONS=handle_segv=0:handle_sigbus=0:handle_abort=0:handle_sigfpe=0:handle_sigill=0`:
Kuchi (by design) does not take over a fatal signal that already has a handler, and AddressSanitizer
installs its own, so without that setting the SIGSEGV restore scenarios of the pty tests fail
under ASan (also for 0.1.0's `test_pty`). `test_pty_caps` clears the child's environment but keeps
the sanitizer variables, so the same setting works for it.

Not covered: the Windows `CONIN$` / `CONOUT$` and `KUCHI_OPEN_FDS` code has been compiled with
mingw-w64 only (next section) and never run; no real terminal emulator was used for any test.

## Cross-compile check of the Windows backend

The image also has `mingw-w64`, so `src/kuchi_win_vt.c`, the library, the demo and the unit
tests can be **compiled** (not run) for Windows from the Linux container. This only proves
the code compiles warning-free with `-Wall -Wextra -Wpedantic -Werror`; it says nothing about
runtime behavior on Windows.

```bash
# inside the container (or: podman run --rm -v ... kuchi-dev bash -c "<these commands>")
cmake -S . -B build-mingw -G Ninja \
  -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc \
  -DKUCHI_WARNINGS_AS_ERRORS=ON
cmake --build build-mingw
# produces build-mingw/libkuchi.a, hello_alt_screen.exe, confirm.exe and tests/*.exe (the pty tests are Linux-only and not built); do not run them here
```

## Native Windows (gcc / MSVC)

Install a gcc toolchain (WinLibs build of MinGW-w64):

- Download: <https://winlibs.com/> (pick a UCRT, POSIX threads build)
- Or with winget: `winget install BrechtSanders.WinLibs.POSIX.UCRT`
- Alternative: MSYS2, <https://www.msys2.org/>

Open a new terminal so `gcc` is on `PATH`, then:

```powershell
gcc --version
cmake -S . -B build-win -G "MinGW Makefiles"
cmake --build build-win
ctest --test-dir build-win -L unit --output-on-failure
```

MSVC is the primary Windows compiler (see [tech-stack.md](tech-stack.md)); gcc/MinGW-w64 is an
additional supported option. For MSVC use the "Developer PowerShell for VS" and
`cmake -S . -B build-msvc`, then `cmake --build build-msvc --config Debug`.

Run `ctest -L integration` from a real terminal (Windows Terminal) for the tty demos.

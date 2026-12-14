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
`<NAME>_WITH_<DEP>` options (default OFF). Kuchi has neither. If a termbox2 substrate is
ever evaluated (M3, see [milestones.md](milestones.md)), it would have to follow that
optional-target rule and stay OFF by default; the core never requires it.

## Working on several repos at once

Kuchi has no upstream, so there is nothing to override when building Kuchi.

Informational (for people working on a repo that uses Kuchi): the consumer overrides
its fetched Kuchi with a local checkout using CMake's built-in flag, for example
`-DFETCHCONTENT_SOURCE_DIR_KUCHI=../Kuchi` natively or
`-DFETCHCONTENT_SOURCE_DIR_KUCHI=/work/Kuchi` inside Podman with `-v <Foundation>:/work`.
Add `-DFETCHCONTENT_FULLY_DISCONNECTED=ON` to stay offline. Personal overrides belong
in `CMakeUserPresets.json`, which is gitignored.

Release flow from Kuchi's side: tag Kuchi (`v0.1.0` for M0, and so on), then consumers bump
their own `KUCHI_TAG` and run their integration tests.

The `Foundation/` folder is only a local convenience; nothing in this repo requires it.

## Standalone mode

Everything works from a single clone: configure, build, `ctest -L unit`, and the demos.
There is no upstream, so **there are no fakes** (no `tests/fakes/` directory).

| CTest label | What it contains | Needs a tty? |
|-------------|------------------|--------------|
| `unit` | Parser / escape-sequence tests driven by **byte fixtures**: golden byte streams to `KuchiEvent` (arrows, enter, esc, resize sequences), input buffer caps, overlong ESC and paste-storm rejection, capability (color level) inference from fixture values. Fast, deterministic. | No |
| `integration` | Real-tty demos: `examples/hello_alt_screen` on **Windows Terminal** and on one Unix tty (the M0 exit criterion); alt screen restore, cursor, synchronized update, resize, kill/crash restore checklist (M2). Implemented so far: `test_pty` (Linux), which runs the demo inside a pseudo-terminal it creates itself (so it needs no tty of its own), sends keys and a resize, and checks alt screen enter/leave, the frame text, and termios restore after q / Esc / Ctrl+C / SIGTERM / SIGHUP / SIGSEGV. Windows has no automated tty test. | Yes (pty test: no, it makes its own) |

The M2 parser fuzz harness reuses the same byte-in / event-out entry point as the unit tests.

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
# produces build-mingw/libkuchi.a, hello_alt_screen.exe and tests/*.exe; do not run them here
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

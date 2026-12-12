# Kuchi - Local development

How to build, test and run Kuchi locally. The commands assume the project
has a `CMakeLists.txt` (see [architecture.md](architecture.md) for the planned layout).

## Dependencies on sibling projects

Kuchi needs: **none**.

All projects live side by side in `Foundation/` and are separate repos. Sibling
projects are expected at `../<Name>` relative to this repo. Kuchi must also
build and test on its own without any sibling project wherever the line above says "none" or "optional".

Kuchi has two backends. The container builds and runs the **POSIX tty** backend only; the **Windows VT** backend must be built natively on Windows. Run demos with `-it` so the container has a real tty.

## Option A - Podman (Linux, gcc)

Run from the root of this repo in PowerShell. The parent folder is mounted so
sibling projects are visible at `/work/<Name>`.

```powershell
# one-time: build the image
podman build -t kuchi-dev -f Containerfile .

# start a shell in the container (repo + siblings mounted)
podman run --rm -it -v "$((Resolve-Path ..).Path):/work" -w /work/Kuchi kuchi-dev bash

# inside the container
cmake -S . -B build-linux -G Ninja
cmake --build build-linux
ctest --test-dir build-linux --output-on-failure
```

Use a separate build folder per environment (`build-linux` here, `build-win`
natively) so CMake caches do not clash.

If the mount is empty, run `podman machine start` first and make sure the repo
is under a folder shared with the Podman machine (`C:\Users\...` by default).

## Option B - Native Windows with gcc (MinGW-w64)

Install a gcc toolchain (WinLibs build of MinGW-w64):

- Download: <https://winlibs.com/> (pick a UCRT, POSIX threads build)
- Or with winget: `winget install BrechtSanders.WinLibs.POSIX.UCRT`
- Alternative: MSYS2, <https://www.msys2.org/>

Open a new terminal so `gcc` is on `PATH`, then:

```powershell
gcc --version
cmake -S . -B build-win -G "MinGW Makefiles"
cmake --build build-win
ctest --test-dir build-win --output-on-failure
```

MSVC is also supported (see [tech-stack.md](tech-stack.md)); use the
"Developer PowerShell for VS" and `cmake -S . -B build-msvc`.

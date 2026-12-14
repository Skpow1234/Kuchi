# Kuchi

**口** — *mouth / opening*  
Terminal I/O layer for the Chakai Stack. C17 static library.

**Requires:** nothing (CRT, Win32 console and POSIX tty only). See [docs/relations.md](docs/relations.md#requires).

## Use it when stdin/stdout are not terminals (0.2.0)

`kuchi_open` needs stdin and stdout to be terminals. To work under `x=$(tool)`, `cmd | tool` or
`tool > file`, open the controlling terminal instead; stdout stays yours for the result:

```c
KuchiOpenOptions o = {0};
o.flags = KUCHI_OPEN_CONTROLLING_TTY;      /* /dev/tty, or CONIN$/CONOUT$ on Windows */
KuchiTerm *t;
int rc = kuchi_open_ex(&t, &o);            /* KUCHI_ERR_NO_TTY when there is no terminal */
```

```sh
answer=$(build/confirm "Delete everything?")   # prompt on the terminal, "yes"/"no" captured
```

Details: [docs/contract.md](docs/contract.md#decisions-for-v020). The Windows path has only been
compile-checked (never run on Windows).

## Capabilities, cursor and synchronized update (0.3.0)

```c
KuchiCaps caps;
kuchi_caps(t, &caps);              /* caps.color: none/16/256/truecolor; caps.sync_update: 0/1 */
kuchi_cursor_show(t, 0);           /* hide the text cursor; always shown again on close/exit/signal */
kuchi_present(t, frame, len);      /* wrapped in CSI ?2026 h/l only where sync is known to work */
```

Both answers are inferred once, from the environment, for the terminal that was actually opened
(no terminal queries). Overrides: `KUCHI_COLOR=none|16|256|truecolor`, `KUCHI_SYNC=0|1`,
`NO_COLOR`. Unknown terminals get no synchronized update. What is known about which terminal
does what, and how much of it is only "reported" rather than tested:
[docs/support-matrix.md](docs/support-matrix.md). As before, the Windows backend is only
compile-checked and no real terminal emulator was used for any test.

## Hardening: hostile input and abnormal exit (0.4.0)

No new API. Input is bounded (one read of at most 256 bytes per `kuchi_poll`, CSI parameter runs
capped at 32 bytes and skipped when longer, no allocation, a truncated sequence is never
reported as a key), and the terminal restore survives a second signal, a full non-blocking tty
and a stack overflow on POSIX. `SIGKILL`, `_exit()` and power loss still cannot be restored.
Evidence: unit tests, an engine-free parser fuzz harness (`build/tests/fuzz_input [bytes [seed]]`)
and pty tests in a Linux container; the kill/crash checklist has **not** been run by hand on a
real terminal, and 0.4.0 CI has not run yet. See
[docs/development.md](docs/development.md#hardening-tests-040),
[docs/security.md](docs/security.md) and [docs/contract.md](docs/contract.md#decisions-for-v040).

## Documentation

All project documentation lives in [`docs/`](docs/).

| Doc | What it covers |
|-----|----------------|
| [docs/overview.md](docs/overview.md) | What the project is, in/out of scope, summary |
| [docs/architecture.md](docs/architecture.md) | Suggested layout, API sketch, best approaches, tradeoffs |
| [docs/relations.md](docs/relations.md) | Requires table, place in the stack and relation to other packages |
| [docs/contract.md](docs/contract.md) | Public headers, versioning, API stability |
| [docs/tech-stack.md](docs/tech-stack.md) | Language (C17), build, platform and library choices |
| [docs/milestones.md](docs/milestones.md) | Milestones M0-M3 (tags v0.1.0, v0.3.0, v0.4.0, v0.5.0; v0.2.0 is the controlling-tty release) and success metrics |
| [docs/roadmap.md](docs/roadmap.md) | Backlog of features beyond M3 (not a commitment): mouse, paste, focus, keyboard protocols, queries, headless test terminal, ... |
| [docs/support-matrix.md](docs/support-matrix.md) | Terminal support matrix and the capability inference rules (M1), with evidence levels (inference rules from M1; verified facts only) |
| [docs/security.md](docs/security.md) | Security considerations and threat notes |
| [docs/development.md](docs/development.md) | Build, test and run locally (Podman and native gcc/MSVC), standalone mode |

## Root files

- `CHANGELOG.md` - release notes (versions follow [docs/contract.md](docs/contract.md#versioning))
- `Containerfile` - Linux gcc image for the POSIX tty backend, plus mingw-w64 to compile-check the Windows backend (Podman or Docker)
- `CONTRIBUTING.md` - rules: compile and test before pushing; at least 5 unit tests per feature (read it before contributing)

## How to reference these docs

- **Inside this repo:** use relative links, e.g. `[architecture](docs/architecture.md)` from the root, or `[relations](relations.md)` between docs.
- **To a section:** append the heading anchor, e.g. `docs/milestones.md#milestones`.
- **From another project:** use plain text `Kuchi/docs/<doc>.md` or the GitHub URL `https://github.com/Skpow1234/Kuchi/blob/main/docs/<doc>.md`. Repos are independent; the sibling-folder layout (`Foundation/`) is only a local convenience.
- **In chat or commits:** use the short form `Kuchi/docs/<doc>.md` (for example `Kuchi/docs/tech-stack.md`).

## Tech stack at a glance

C17. See [docs/tech-stack.md](docs/tech-stack.md) for details.

Build and run: [docs/development.md](docs/development.md) (Podman `Containerfile` included).

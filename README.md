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

## Documentation
All project documentation lives in [`docs/`](docs/).

| Doc | What it covers |
|-----|----------------|
| [docs/overview.md](docs/overview.md) | What the project is, in/out of scope, summary |
| [docs/architecture.md](docs/architecture.md) | Suggested layout, API sketch, best approaches, tradeoffs |
| [docs/relations.md](docs/relations.md) | Requires table, place in the stack and relation to other packages |
| [docs/contract.md](docs/contract.md) | Public headers, versioning, API stability |
| [docs/tech-stack.md](docs/tech-stack.md) | Language (C17), build, platform and library choices |
| [docs/milestones.md](docs/milestones.md) | Milestones M0-M3 and success metrics |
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

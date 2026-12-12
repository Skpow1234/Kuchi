# Kuchi - Contract

What Kuchi offers to anyone who consumes it by tag. Derived from the "Suggested
layout" and "API sketch" in [architecture.md](architecture.md); the few additions made
for v0.1.0 are listed under [Decisions for v0.1.0](#decisions-for-v010).

## Public headers

| Header | Purpose | Stability |
|--------|---------|-----------|
| `kuchi/kuchi.h` (`include/kuchi/kuchi.h`) | The only public header: open/close, alt screen, capabilities, events, present. Also carries the version macros. | experimental |

Everything under `src/` (`kuchi_core.c`, `kuchi_win_vt.c`, `kuchi_posix_tty.c`,
`kuchi_input.c`, `kuchi_caps.c`) is internal. Consumers include only `kuchi.h` and
never Win32 or POSIX tty headers on Kuchi's behalf.

---

## Versioning

- **Tag scheme** (same in every Foundation repo): M0 → `v0.1.0`, M1 → `v0.2.0`,
  M2 → `v0.3.0`, M3 → `v0.4.0`. See [milestones.md](milestones.md).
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
| Lifecycle: `kuchi_open`, `kuchi_close`, `KuchiTerm` | experimental (core) | `kuchi_close` always restores console/tty state. |
| Alt screen: `kuchi_enter_alt`, `kuchi_leave_alt` | experimental (core) | Nest-safe restore (idempotent: see Decisions). |
| Capabilities: `KuchiColorLevel`, `kuchi_color_level`, `kuchi_size` | experimental | Upper layers read capability flags; they never open consoles. |
| Events: `KuchiEvent`, `kuchi_poll` | experimental | 0.1.0 shape is key + resize; the shape is not final (mouse etc.); see Open items. |
| Present: `kuchi_present` | experimental | **Accepted for 0.1.0** as an ANSI string buffer: `kuchi_present(t, const char *frame, size_t len)` writes the UTF-8 string verbatim after cursor-home. Still experimental. |
| Errors: `KuchiError`, `kuchi_strerror` | experimental | Added in 0.1.0; names are provisional. |
| Cursor show/hide/move | experimental | In scope ([overview.md](overview.md)) but not in the current sketch; names TBD. |
| Backends (`kuchi_win_vt`, `kuchi_posix_tty`), parser, caps detection internals | internal | Not part of the contract. |

---

## Conventions

- **Prefix:** functions `kuchi_`, types `Kuchi...`, macros and enumerators `KUCHI_`.
- **Ownership / lifetime:** `kuchi_open` creates a `KuchiTerm` through an out-parameter;
  the caller releases it with `kuchi_close`, which also restores the console/tty.
  Callers own their `KuchiEvent` and frame buffers; Kuchi does not retain pointers
  passed to it beyond the call.
- **Error handling:** functions returning `int` report success (`KUCHI_OK`, 0) or a
  negative `KuchiError`; interactive APIs fail clearly (`KUCHI_ERR_NOT_TTY`) when
  stdin/stdout is not a tty. The exact code values are provisional (see Open items).
  `kuchi_poll` returns 1 (event), 0 (timeout) or a negative error.
- **Thread safety:** a `KuchiTerm` is intended for use from one thread at a time;
  Kuchi promises no internal locking.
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
| current (pre-release, planned `v0.1.0` for M0) | none (see [relations.md](relations.md#requires)) |

Kuchi has no upstream, so there is no compatibility matrix to maintain. Released
versions and their breaking changes are listed in [CHANGELOG.md](../CHANGELOG.md).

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

## Open items

Contract-level questions that are **not decided** (resolved ones stay listed, marked
**Resolved**). They are flagged here, not resolved unless stated.

1. **Driving Kuchi from PTY/stream file descriptors (Enpei).** Enpei needs a way to
   drive Kuchi from PTY or stream file descriptors (the earlier docs say "feed PTY
   bytes into Kuchi-shaped events, or a Kuchi remote backend"). An extension point
   such as an fd/stream backend is **not yet decided**. Recommended: decide before
   Enpei M1. Enpei's minimum Kuchi version for it is **TBD**.
2. **Cell grid vs ANSI string buffer.** **Resolved for v0.1.0 (decided by the project
   owner, 2026-12-12): ANSI string buffer.** `kuchi_present` takes a UTF-8 string with
   ANSI/VT sequences and writes it verbatim (see Decisions above); there are no damage
   regions. The present API is accepted for 0.1.0 but remains `experimental`; a cell grid
   could be added later behind a different entry point.
3. **`KuchiEvent` shape.** 0.1.0 ships key and resize events (fields listed under
   Decisions). Mouse, bracketed paste and "tick" events are not fixed and not implemented.
4. **Cursor API.** Show/hide/move are in scope but absent from the sketch and from 0.1.0
   (M1); names and signatures are not fixed.
5. **Error code values** for `int`-returning functions. 0.1.0 has provisional symbolic
   names (`KUCHI_ERR_*`, negative); the numeric values and names are not frozen.
6. **termbox2 substrate (M3).** Whether it is evaluated behind `kuchi_*`, and if so
   whether it becomes an optional target, is undecided; nothing is fetched today.

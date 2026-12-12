# Kuchi - Contract

What Kuchi offers to anyone who consumes it by tag. Derived from the "Suggested
layout" and "API sketch" in [architecture.md](architecture.md); nothing here adds
new APIs.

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
| Alt screen: `kuchi_enter_alt`, `kuchi_leave_alt` | experimental (core) | Nest-safe restore. |
| Capabilities: `KuchiColorLevel`, `kuchi_color_level`, `kuchi_size` | experimental | Upper layers read capability flags; they never open consoles. |
| Events: `KuchiEvent`, `kuchi_poll` | experimental | Event shape (key, resize, mouse?) is not final; see Open items. |
| Present: `kuchi_present` | experimental | Frame/buffer type is TBD in the sketch; see Open items. |
| Cursor show/hide/move | experimental | In scope ([overview.md](overview.md)) but not in the current sketch; names TBD. |
| Backends (`kuchi_win_vt`, `kuchi_posix_tty`), parser, caps detection internals | internal | Not part of the contract. |

---

## Conventions

- **Prefix:** functions `kuchi_`, types `Kuchi...`, macros and enumerators `KUCHI_`.
- **Ownership / lifetime:** `kuchi_open` creates a `KuchiTerm` through an out-parameter;
  the caller releases it with `kuchi_close`, which also restores the console/tty.
  Callers own their `KuchiEvent` and frame buffers; Kuchi does not retain pointers
  passed to it beyond the call (planned; frame type TBD).
- **Error handling:** functions returning `int` report success/failure; interactive
  APIs fail clearly when stdout is not a tty. Exact error code values are not fixed yet.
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

## Open items

Contract-level questions that are **not decided**. They are flagged here, not resolved.

1. **Driving Kuchi from PTY/stream file descriptors (Enpei).** Enpei needs a way to
   drive Kuchi from PTY or stream file descriptors (the earlier docs say "feed PTY
   bytes into Kuchi-shaped events, or a Kuchi remote backend"). An extension point
   such as an fd/stream backend is **not yet decided**. Recommended: decide before
   Enpei M1. Enpei's minimum Kuchi version for it is **TBD**.
2. **Cell grid vs ANSI string buffer.** [tech-stack.md](tech-stack.md) says to pick one
   in Phase 0. It is undecided and it changes the present API: the type behind
   `kuchi_present` (currently `const void *frame`, "buffer type TBD") and whether
   damage regions exist depend on it.
3. **`KuchiEvent` shape.** The sketch only says "key, resize, mouse?, tick external";
   mouse support and the exact fields are not fixed.
4. **Cursor API.** Show/hide/move are in scope but absent from the sketch; names and
   signatures are not fixed.
5. **Error code values** for `int`-returning functions.
6. **termbox2 substrate (M3).** Whether it is evaluated behind `kuchi_*`, and if so
   whether it becomes an optional target, is undecided; nothing is fetched today.

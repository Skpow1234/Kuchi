# Kuchi

**口** — *mouth / opening*  
Terminal I/O layer for the Chakai Stack. C17 static library.

**Kuchi** owns the conversation with the tty: the low-level terminal layer (raw input,
events, capabilities, frame output). Nothing above it should call `printf`, Win32 console
APIs, or raw POSIX tty ioctls.

---

## What we are building

A thin, restore-safe **terminal backend** that:

1. Enters / leaves the alternate screen
2. Enables raw (or near-raw) input
3. Reports keys, resize, and optional mouse as structured events
4. Detects color capability (mono / 16 / 256 / truecolor)
5. Controls cursor visibility and position
6. Presents a frame with minimal tear (synchronized update when available)
7. **Always** restores console/tty state on exit, interrupt, and best-effort crash paths

Kuchi is the **foundation** and a **leaf**: it requires no other package
(see [relations.md](relations.md#requires)). It is independent and consumable by
tag (see [contract.md](contract.md#versioning)). Irodori is independent of Kuchi
(it styles strings and defines its own color enum); Chakai, Kogatana and Enpei use
Kuchi directly (informational, not a promise).

### In scope (MVP → v1)

| Area | Details |
|------|---------|
| Alt screen | Enter / leave; nest-safe restore |
| Input | Arrows, enter, esc, printable; basic CSI parse |
| Resize | Width/height events |
| Cursor | Show/hide; move |
| Color caps | Query / infer; expose enum to upper layers |
| Present | Write a buffer (cell grid **or** ANSI string — pick one early) |
| Platforms | Windows ConPTY/VT (primary) + Unix VT tty |
| Safety | Input size caps; overlong ESC rejection; mode restore |

### Out of scope (early)

- Sixel / kitty / iTerm image protocols
- Full terminfo database as a hard dependency
- Perfect mouse on every terminal
- “Works on every industrial dumb terminal”
- Knowing about widgets, styles, or app models
- Shelling out or spawning PTYs (that is **Enpei**’s world)

---

## Summary

| Question | Answer |
|----------|--------|
| What is Kuchi? | The **only** layer that talks to the console/tty |
| MVP? | Alt screen, keys, resize, present, restore, color caps |
| Hardest parts? | Windows/Unix input, teardown, UTF-8, tear |
| Dep stance? | VT-only; an external substrate would only ever be an optional target under the `kuchi_*` API (M3) |

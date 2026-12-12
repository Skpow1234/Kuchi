# Kuchi - Milestones

## Milestones

| Milestone | Release tag | Requires (upstream) |
|-----------|-------------|---------------------|
| M0 — Proof | v0.1.0 | none |
| M1 — Caps + present | v0.2.0 | none |
| M2 — Hardening | v0.3.0 | none |
| M3 — Optional substrate | v0.4.0 | none |

Dependencies are stated authoritatively in [relations.md](relations.md#requires). All 0.x
releases may break the API in a minor bump (see [contract.md](contract.md#versioning)).

### M0 — Proof (release: v0.1.0)

**Goal:** a restore-safe open / alt screen / input / frame / resize demo on two platforms.

**Deliverables:**
- [x] Open / close with mode restore
- [x] Alt screen on/off
- [x] Read arrows, enter, esc
- [ ] Draw a static frame without obvious tear
- [x] Resize event

**Status (v0.1.0 candidate):** the checked items are verified on the **POSIX tty backend** only
(`ctest -L unit` plus the `integration` pty test in a Linux container, including restore after
`q`/Esc/Ctrl+C/SIGTERM/SIGHUP/SIGSEGV). The **Windows VT backend** is written and compile-checked
with mingw-w64 but has **never been run**, and no real terminal emulator was used. The frame is
a single write, but "without obvious tear" has not been judged visually, so that item stays
open. M0 is not done until the Exit and Verify lines below hold on Windows Terminal.

**Exit:** ~200-line demo stable on **Windows Terminal** + one Unix terminal.

**Verify:** `ctest -L unit` passes (parser byte fixtures); `examples/hello_alt_screen` runs on Windows Terminal and on one Unix tty (`podman run -it` is enough for the Unix side) and the shell is usable after exit.

**Requires:** none.

### M1 — Caps + present (release: v0.2.0)

**Goal:** expose terminal capabilities and present frames cleanly.

**Deliverables:**
- [ ] Color level detection
- [ ] Cursor show/hide
- [ ] Synchronized update when supported (`CSI ?2026` or equivalent path)
- [ ] Document support matrix (WT, conhost, xterm-compatible)

**Verify:** `ctest -L unit` passes including capability-inference tests; the demo reports the detected color level and uses synchronized update where supported; the support matrix document exists.

**Requires:** none.

### M2 — Hardening (release: v0.3.0)

**Goal:** make input handling and teardown robust against hostile input and abnormal exit.

**Deliverables:**
- [ ] Input buffer caps + overlong ESC tests
- [ ] Fuzz input parser
- [ ] Crash/kill restore checklist
- [ ] CI on Windows + Linux (+ macOS if you care)

**Verify:** `ctest -L unit` includes the overlong ESC and cap tests; the fuzz harness runs without findings; the kill/crash restore checklist passes by hand; CI is green on Windows and Linux.

**Requires:** none.

### M3 — Optional substrate (release: v0.4.0)

**Goal:** decide, with evidence, whether a termbox2 substrate is warranted behind `kuchi_*`.

**Deliverables:**
- [ ] Evaluate termbox2 behind `kuchi_*` **only if** cell/event pain dominates
- [ ] Still no notcurses unless multimedia is a real requirement

**Verify:** a written evaluation outcome exists; if a substrate is adopted it is an optional target (OFF by default) and `ctest -L unit` still passes with it OFF.

**Requires:** none.

---

## Suggested start

Guidance, not a requirement: Kuchi has no upstream, so M0 can start at any time. Begin
with the open / alt screen / restore path and the parser fixtures before the Windows-specific
input details.

---

## Success metrics

1. Kill mid-frame leaves the shell usable in normal cases (best effort).
2. Same example builds and runs on Windows VT + one Unix tty.
3. Upper layers never include Win32/POSIX tty headers — only `kuchi.h`.
4. Parser tests catch paste-storm / overlong sequence cases.
5. Memory flat on a long poll loop (no event queue leak).

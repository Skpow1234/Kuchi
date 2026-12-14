# Kuchi - Milestones

## Milestones

| Milestone | Release tag | Requires (upstream) |
|-----------|-------------|---------------------|
| M0 — Proof | v0.1.0 | none |
| *(not a milestone)* the controlling-tty release, between M0 and M1 | v0.2.0 | none |
| M1 — Caps + present | v0.3.0 | none |
| M2 — Hardening | v0.4.0 | none |
| M3 — Optional substrate | v0.5.0 | none |

`v0.2.0` is **not** a milestone: it is the controlling-terminal release (`kuchi_open_ex`) that
shipped between M0 and M1; see [How v0.2.0 maps to the milestones](#how-v020-maps-to-the-milestones).
The remaining tags were renumbered by the project owner when M1 moved to `v0.3.0`.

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

### M1 — Caps + present (release: v0.3.0)

**Goal:** expose terminal capabilities and present frames cleanly.

**Deliverables:**
- [x] Color level detection
- [x] Cursor show/hide
- [x] Synchronized update when supported (`CSI ?2026` or equivalent path)
- [x] Document support matrix (WT, conhost, xterm-compatible)

**Verify:** `ctest -L unit` passes including capability-inference tests; the demo reports the detected color level and uses synchronized update where supported; the support matrix document exists.

**Requires:** none.

**Status (v0.3.0):** the four items are ticked because each has its tests (more than five unit
tests per feature, plus pty integration tests) and they pass, and the Verify line holds **on the
POSIX tty backend inside a Linux container**: `ctest -L unit` passes (capability inference
tables, byte framing of `kuchi_present` with and without sync, cursor sequences, invalid
arguments) and `examples/hello_alt_screen` reports `color: <level>` and `sync: on|off` for
controlled `TERM` / `COLORTERM` / `NO_COLOR` / `KUCHI_*` environments inside a pty, with the sync
markers present or absent in the byte stream and the cursor visible again after a normal exit,
`exit()` without `kuchi_close`, SIGTERM, SIGHUP and SIGSEGV. **Not verified:** the Windows
backend runtime (compile-checked with mingw-w64 only, as in 0.1.0 and 0.2.0), and **any real
terminal emulator** (no Windows Terminal, conhost, xterm, kitty, ... was used). The "demo ... on
Windows Terminal" part of M0's Exit criterion therefore still stands open, and the support
matrix states per cell what is "reported" rather than tested
([support-matrix.md](support-matrix.md)). Items still open from M0: "Draw a static frame
without obvious tear" (nobody has looked at a real terminal; synchronized update is the
mechanism that is meant to help there, but its effect is unobserved).

#### How v0.2.0 maps to the milestones

The tag `v0.2.0` is **not** a milestone release. It shipped one additive feature that was not
an M1 deliverable, motivated by a consumer need (a tool must run under `x=$(tool)`,
`cmd | tool` and `tool > file`):

- `kuchi_open_ex` with `KUCHI_OPEN_CONTROLLING_TTY` (`/dev/tty`; `CONIN$` / `CONOUT$`) and
  `KUCHI_OPEN_FDS`, the new error code `KUCHI_ERR_NO_TTY`, the `confirm` example, and the
  tests for them (details: [contract.md](contract.md#decisions-for-v020)). Plus the trivially
  related version bump and docs.

The earlier tag table mapped `v0.2.0` to M1 although none of the four M1 deliverables had
shipped. **Decision (project owner): the rest of M1 ships as `v0.3.0`**,
so Kuchi's own tags were renumbered: M1 = `v0.3.0`, M2 (Hardening) = `v0.4.0`, M3 (Optional
substrate) = `v0.5.0`, and `v0.2.0` is recorded as "the controlling-tty release (between M0 and
M1)". This resolves [contract.md](contract.md#open-items) item 7. The `v0.2.0` tag itself is
unchanged; only what it means in the milestone table changed. Other Foundation repos that
assumed "Kuchi M2 = v0.3.0 / M3 = v0.4.0" need updating on their side (they are not edited
from this repo).
### M2 — Hardening (release: v0.4.0)

**Goal:** make input handling and teardown robust against hostile input and abnormal exit.

**Deliverables:**
- [x] Input buffer caps + overlong ESC tests
- [x] Fuzz input parser
- [ ] Crash/kill restore checklist
- [ ] CI on Windows + Linux (+ macOS if you care)

**Verify:** `ctest -L unit` includes the overlong ESC and cap tests; the fuzz harness runs without findings; the kill/crash restore checklist passes by hand; CI is green on Windows and Linux.

**Requires:** none.

**Status (v0.4.0):** two items are ticked, two are not, and the reasons are specific.

- **Input buffer caps + overlong ESC tests: done.** `test_input_limits` (16 cases: the CSI cap at
  every length, every parameter-byte class, ESC storms, megabyte floods, truncation of 18 key
  sequences at every byte boundary, NULL arguments), `test_poll` (25 cases: `kuchi_poll` driven
  through the new internal read / clock / size hooks: the 256-byte read cap, overlong sequences
  split across reads, paste storm, per-call bounds, ESC timeout, resize edge cases) and the pty
  scenarios in `test_pty_kill` (2.2 MB of hostile input, 2.1 million events, flat memory) pass in the Linux container,
  also under ASan + UBSan. Two limits are enforced by tests and compile-time asserts: reads of at
  most `KUCHI_IN_BUF_SIZE` (256) bytes, and a CSI parameter run of at most `KUCHI_INPUT_MAX_SEQ`
  (32) bytes.
- **Fuzz input parser: done, with a home-grown harness.** `tests/fuzz_input.c` (no engine, no
  dependency; deterministic generator with a seed; every byte checked against invariants; also in
  `ctest -L unit` with a fixed seed) found nothing in the container: 415 M and 160 M bytes
  (seeds 7 and 2026) in a Release build, and the default run under ASan + UBSan. It was checked
  against four deliberate parser mutations in a scratch copy (cap off by one, Alt flag never
  cleared, surrogates accepted, overlong UTF-8 accepted: the harness reports a finding for each). Not done: a coverage-guided engine
  (libFuzzer / AFL++), which would be a new tool dependency and was not available here.
- **Crash/kill restore checklist: NOT ticked.** The checklist is written
  ([development.md](development.md#crashkill-restore-checklist-m2)) and its automated half
  passes on the POSIX backend in a pty (`test_pty_kill`: nine signals, three crash kinds,
  `SIGKILL` / `_exit` documented as unrestorable, two restore races that were real bugs and are
  fixed). The Verify line says "passes **by hand**": nobody ran it on a real terminal emulator,
  and nothing ran on Windows. It stays open until someone does.
- **CI on Windows + Linux: NOT ticked.** `.github/workflows/ci.yml` already ran Linux (gcc) and
  Windows (MSVC) green for v0.1.0 .. v0.3.0 (runs #1 to #7 on `main`, checked through the public
  GitHub API on 2026-12-14); this change adds a Release + fuzz job, an ASan + UBSan job and a
  Windows Release unit run. None of that has run on GitHub yet, and the new test sources have
  not been compiled with MSVC (only with gcc 15 and mingw-w64). macOS was not added (nobody has
  run Kuchi there; see [roadmap.md](roadmap.md)).

### M3 — Optional substrate (release: v0.5.0)

**Goal:** decide, with evidence, whether an external terminal substrate is warranted behind `kuchi_*`.

**Deliverables:**
- [ ] Evaluate an external substrate behind `kuchi_*` **only if** cell/event pain dominates
- [ ] No heavyweight multimedia/graphics stack unless it is a real requirement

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

Features beyond M3: see [roadmap.md](roadmap.md).

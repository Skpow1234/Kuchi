# Kuchi - Roadmap

A **backlog** of features planned *beyond* the current milestones M0..M3
([milestones.md](milestones.md)). It is **not a commitment and not a release plan**: nothing
below has a date, an owner or a tag. An item becomes real only when it is scheduled into a
milestone; at that point it moves to [milestones.md](milestones.md) with a tag and deliverables,
and the existing M0..M3 tags are never renumbered by this file.

**Tags.** Foundation repos use `v0.N.0` per milestone, and Kuchi's own numbering is described
in [contract.md](contract.md#versioning) (M0 = `v0.1.0`, controlling-tty release = `v0.2.0`,
M1 = `v0.3.0`, M2 = `v0.4.0`, M3 = `v0.5.0`). Whatever is scheduled next would follow `v0.5.0`;
until `v1.0.0` any minor bump may break the API. Almost every item is additive (new function,
new event type, new `KuchiCaps` field), so a consumer pins the **first tag that contains it**.

**Columns.**

| Column | Meaning |
|--------|---------|
| Needs | Upstream repo + minimum tag, or `none`. Kuchi is a leaf with no upstream ([relations.md](relations.md#requires)), so this is always `none` for dependencies; the column also lists platform needs and other Kuchi items that must come first |
| Priority | P1 high, P2 medium, P3 low |
| Status | **Planned** = wanted, shape roughly understood; **Idea** = worth recording, shape or need not settled |

Items marked *(found in review)* were not in the initial seed list; they were added after
reading the docs and code as things a mature terminal I/O layer eventually needs.

**Ground rules that apply to every item** (from [contract.md](contract.md) and
[security.md](security.md)):

- Restore is sacred: every mode an item turns on must be turned off on **every** restore path
  (`kuchi_close`, `atexit`, fatal signals, Windows console-control handler and exception
  filter) using only async-signal-safe writes; see *Restore registry* below.
- Opt-in by default for anything that changes what the terminal sends or does outside Kuchi's
  control (mouse, paste, focus, keyboard protocols, clipboard, title).
- Unavailable means **graceful no-op**: the call succeeds or reports "not supported" through
  `KuchiCaps`; it never fails `kuchi_open`.
- Terminal replies are untrusted input: bounded, time-limited, never mixed into user key events.
- No other Foundation package is a dependency, now or later.

---

## Already shipped (for orientation, not backlog)

| Capability | Since |
|------------|-------|
| Raw input, alt screen, restore on every exit path, key + resize events | v0.1.0 |
| Arrows, Home/End, PageUp/PageDown, Insert/Delete, F1..F12, `CSI 1;m` modifier decoding, SS3 | v0.1.0 |
| Controlling-terminal open and caller-given fds (`kuchi_open_ex`) | v0.2.0 |
| Color level inference, `KuchiCaps`, cursor show/hide, synchronized update (`CSI ?2026`) | v0.3.0 |
| Bounded input (read, sequence and parameter caps; overlong ESC tests), the first parser fuzz harness, race-free restore on POSIX (blocked signals, `EAGAIN` wait, alternate stack), pty kill/crash tests, ASan + UBSan CI job (written, not yet run on GitHub) | v0.4.0 |

Still **open in the milestones** and therefore not in this file: the kill/crash restore
checklist run by hand on a real terminal, and a green CI run for the 0.4.0 workflow (the rest of M2
is done; see [milestones.md](milestones.md#m2--hardening-release-v040)), the optional
substrate evaluation (M3), and the first run on Windows and on a real terminal emulator (M0 Exit).
Several items below are blocked in practice by that last point.

---

## Input

| Feature | What it is / why | Needs | Priority | Status |
|---------|------------------|-------|----------|--------|
| **Mouse input (SGR 1006)** | New `KUCHI_EVENT_MOUSE`: press, release, drag, wheel (up/down/left/right) and motion, with Shift/Alt/Ctrl modifiers and 1-based cell coordinates. Opt-in tracking levels: buttons (1000), drag (1002), any-motion (1003), always with 1006 encoding (no 223-column limit). Parsed by the existing byte state machine, so it is fuzzable. Disabled on every restore path. Where unavailable (no VT mouse, Linux console, `TERM=dumb`) enabling is a no-op reported through caps. Today these sequences are skipped as unknown CSI | none; new event type (see Open questions on event shape) | P1 | Planned |
| **Bracketed paste events (2004)** | Enable `CSI ?2004 h`; pasted text arrives as paste events instead of a storm of key events, so applications cannot mistake a paste for typing (and cannot be tricked into executing it). Needs a size cap and a documented overflow rule (truncate and flag, or chunk). Closes the "paste-storm" metric in [milestones.md](milestones.md#success-metrics) | none; builds on the M2 input caps | P1 | Planned |
| **Focus-in / focus-out reporting (1004)** | `KUCHI_EVENT_FOCUS` with a gained/lost flag, so an application can pause redraws, dim, or refresh on return. Opt-in; no-op where unsupported | none | P2 | Planned |
| **Fuller key decoding** | Complete the table: modifier combinations on every key (Ctrl/Alt/Shift+arrows, Home/End, PageUp/Down, Insert/Delete), F13..F24, keypad keys in application mode, Shift+Tab (backtab), Alt+char versus ESC prefix edge cases, Ctrl+symbol disambiguation, and the `CSI u` forms. Pure parser work with byte fixtures in `tests/test_input.c`. Extends `KuchiKey`/`KUCHI_MOD_*` (more modifier bits: Super, Hyper, Meta, Caps/Num lock) | none | P1 | Planned |
| **Kitty keyboard protocol / modifyOtherKeys (opt-in)** | Progressive enhancement flags (`CSI > flags u`, query `CSI ? u`) or xterm `modifyOtherKeys` level 2, so Ctrl+I versus Tab, Ctrl+M versus Enter, Esc versus Alt+key become unambiguous, and optionally key **release** and **repeat** events. Off by default; pushed on enable and popped on restore (a stuck keyboard mode is a restore failure). Detection via the probing item below, never by guessing | probing framework (below) for safe detection | P2 | Planned |
| **Key release / repeat events** *(found in review)* | Event field for press / repeat / release, only meaningful with the kitty protocol or native Windows key records; plain VT input reports press only | kitty keyboard item; Windows native input item | P3 | Idea |
| **Configurable ESC timeout** *(found in review)* | The lone-ESC decision is a fixed 25 ms silence. Slow links (SSH, serial) need longer, local use wants shorter; expose as an option with a safe default. Must not weaken the overlong-ESC caps | none | P3 | Idea |
| **Opaque / unknown sequence event** *(found in review)* | Optional event carrying the raw bytes of a skipped CSI/SS3/OSC sequence (bounded), for debugging and for hosts that handle their own extensions. Default stays "drop unknown" | none | P3 | Idea |
| **Resize coalescing and size source options** *(found in review)* | Collapse bursts of resize into one event; optional in-band resize notifications (mode 2048) where available, which also report pixel size and work through hosts that deliver no `SIGWINCH` | none; ties to the pixel-size item | P3 | Idea |
| **Tick / timer events** *(found in review)* | Mentioned as undecided in [contract.md](contract.md#open-items) item 3. A timer is easy for callers via `kuchi_poll` timeouts; a built-in tick only pays off together with event injection (below) | event injection item | P3 | Idea |
| **Legacy mouse encodings** *(found in review)* | X10 / normal / urxvt (1015) fallbacks for terminals without 1006. Only if a real terminal in the support matrix needs it | mouse item | P3 | Idea |
| **Alternate scroll mode (1007)** *(found in review)* | Wheel becomes Up/Down keys in the alternate screen when mouse tracking is off; a cheap way to get scrolling without full mouse handling | none | P3 | Idea |

---

## Output and terminal control

| Feature | What it is / why | Needs | Priority | Status |
|---------|------------------|-------|----------|--------|
| **Cursor position and shape** | Move (`kuchi_cursor_move`), shape and blink (DECSCUSR: block, underline, bar), save/restore. Shape is always reset to the terminal default (`CSI 0 SP q`) on every restore path, like visibility is today. Resolves the open part of [contract.md](contract.md#open-items) item 4 (names and the "hidden by default?" question) | none | P1 | Planned |
| **Suspend / resume (SIGTSTP / SIGCONT)** | Today Ctrl+Z is a key (ISIG off), so applications cannot suspend politely. Provide `kuchi_suspend()`: restore the terminal fully, stop the process (`SIGTSTP`), and on `SIGCONT` re-enter raw mode, alt screen and every enabled mode, then emit a resize event because the size may have changed. Also handles an externally delivered `SIGTSTP`/`SIGCONT`. POSIX only; Windows has no equivalent (documented no-op) | none | P1 | Planned |
| **Temporary release for a child process** *(found in review)* | `kuchi_release()` / `kuchi_reclaim()`: give the terminal back (cooked mode, alt screen left) so the application can run an editor or a shell, then take it again with all modes restored. Same machinery as suspend. Spawning stays the caller's job (see [overview.md](overview.md)) | suspend/resume item | P2 | Planned |
| **Inline (non-alternate-screen) mode** | Render in a region at the cursor without clearing the user's scrollback: relative cursor movement, region height that can grow, leave the cursor below the region on exit, no `?1049`. Needed for prompts, progress UIs and tools that should leave their output in the scrollback. Resize and reflow behavior must be specified | cursor item; present rules for relative frames | P2 | Planned |
| **Set window title** | OSC 0/2 with a Kuchi-side sanitizer (strip control bytes, cap length), plus title stack push/pop (`CSI 22;0 t` / `CSI 23;0 t`) so the previous title can be restored on exit | none | P2 | Planned |
| **Clipboard write (OSC 52), opt-in** | `kuchi_clipboard_write(t, data, len)`: Kuchi base64-encodes and sends `OSC 52`. **Security:** off by default, explicit opt-in per open (a capability flag, not an environment guess), size-capped, write-only (no clipboard *read*), data never logged, and the caller is told it is best-effort because many terminals ignore or ask the user. Multiplexers need passthrough (see tmux item). See the security note below | none; tmux/screen passthrough item for multiplexers | P2 | Planned |
| **Clipboard read (OSC 52 query)** *(found in review)* | Reading the clipboard lets any program that can write to the terminal exfiltrate it. Recorded so the answer is explicit: not planned unless a concrete need appears and an opt-in with user confirmation can be designed | none | P3 | Idea |
| **Hyperlinks (OSC 8) capability and helpers** | Frames already pass through verbatim, so links work where the terminal supports them. What is missing: a capability flag, helpers that build `OSC 8` open/close pairs with URI validation (scheme allow-list, control bytes and length rejected), and a rule that a frame must not leave a link open at the end | none | P2 | Planned |
| **Grapheme-cluster width mode (2027) and Unicode width detection** | Detect whether the terminal segments by grapheme cluster (`DECRQM ?2027`), enable it when available, and expose the resulting width policy in caps so upper layers measure text the way the terminal draws it (emoji ZWJ sequences, combining marks, variation selectors, East Asian ambiguous width). Detection can also use a cursor-position round trip on a probe string | probing framework | P2 | Planned |
| **Pixel size and cell size** | Terminal size in pixels and cell size in pixels (`TIOCGWINSZ` pixel fields, `CSI 14 t` / `CSI 16 t` / `CSI 18 t`, Windows console font query), for image placement and aspect-correct layout. Report 0 / unknown where the terminal does not answer | probing framework for the query forms | P3 | Planned |
| **Restore registry** *(found in review)* | One central table of "mode on / mode off" strings that the restore paths walk, generated at enable time so the signal handler only does `write` of a precomputed buffer. Every item above (mouse, paste, focus, keyboard protocol, cursor shape, title stack) plugs into it, plus a pty test that asserts the exact off sequence for each mode after normal exit, `exit()`, SIGTERM, SIGHUP and SIGSEGV | none | P1 | Planned |
| **Control-byte sanitizer helper** *(found in review)* | [security.md](security.md) tells callers to strip control bytes before putting untrusted text in a frame; every consumer reimplements it. Provide `kuchi_sanitize()` (replace C0/C1/ESC, keep UTF-8, optional "keep SGR" mode) | none | P2 | Idea |
| **Output backpressure and partial-write audit** *(found in review)* | Verify and document behavior on a slow or paused terminal: `EINTR` / `EAGAIN` / partial `write`, very large frames, output flow control (Ctrl+S/Ctrl+Q is off in raw mode), and a poll loop that does not starve input while a frame is pending | none | P2 | Idea |
| **Optional cell-grid present** *(found in review)* | [contract.md](contract.md#open-items) item 2 left a cell grid "possible later behind a different entry point": a diffing present that emits minimal updates. Only if full-frame redraw proves too expensive; overlaps the M3 evaluation | M3 outcome | P3 | Idea |

---

## Queries and capability probing

Today Kuchi sends **no** terminal query ([contract.md](contract.md#decisions-for-v030)); the
environment decides. The items here add an **opt-in, bounded** probing path for cases where the
environment lies or says nothing (ssh, multiplexers, unknown terminals).

| Feature | What it is / why | Needs | Priority | Status |
|---------|------------------|-------|----------|--------|
| **Capability probing (DECRQM / DA1 / XTVERSION)** | One round trip with a hard timeout (default tens of ms, caller-set): send the queries followed by DA1 as a sentinel, parse replies until the sentinel arrives or the timeout expires, and fill `KuchiCaps` fields (synchronized update `?2026`, grapheme mode `?2027`, bracketed paste `?2004`, focus `?1004`, kitty keyboard, DA1 attributes). Runs only when the caller asks (an open flag or `kuchi_probe()`), and **never** on a non-terminal. Replies are consumed by a dedicated parser so they cannot appear as key events, and typed-ahead keys during the window are kept and delivered afterwards. Can replace the in-code allow-list for sync ([contract.md](contract.md#open-items) item 10) | reply parser (below); none upstream | P1 | Planned |
| **Terminal reply parser** *(found in review)* | Byte state machine for CSI / OSC / DCS / APC **replies**, separate from the key parser, bounded and fuzzable. A prerequisite of probing, color queries, cursor-position reports and pixel-size queries | none | P1 | Planned |
| **Background / foreground color query and light/dark detection** | `OSC 10` / `OSC 11` query with a timeout; compute luminance and expose `dark` / `light` / `unknown`. Safe fallback when there is no answer: unknown (never guess from `TERM`), optionally honoring the `COLORFGBG` convention as a hint. Query results are never echoed into frames | reply parser; tmux passthrough for multiplexers | P2 | Planned |
| **Capability struct growth policy** *(found in review)* | `KuchiCaps` will gain many fields (mouse, paste, focus, width mode, hyperlinks, clipboard, keyboard protocol, probed versus inferred). Decide a size/version field or a flags word per [contract.md](contract.md#open-items) item 11, and mark each field as `inferred` / `probed` / `unknown` | none | P1 | Planned |
| **Image protocol capability detection (Sixel / kitty graphics)** | Detection only: Sixel from the DA1 attribute list, kitty graphics from a graphics query reply. Exposes flags so upper layers can choose; Kuchi still does not encode or draw images ([overview.md](overview.md) keeps image protocols out of scope) | probing framework | P3 | Idea |
| **Palette and truecolor verification** *(found in review)* | Confirm 24-bit support by an SGR round trip (`DECRQSS`) and optionally read palette entries (`OSC 4`), to correct a wrong environment-based color level (see support-matrix corner cases) | probing framework | P3 | Idea |
| **Terminfo-less capability query (XTGETTCAP)** *(found in review)* | Ask the terminal for named capabilities instead of reading terminfo, consistent with "no terminfo as a hard dependency" | probing framework | P3 | Idea |

---

## Concurrency and hosts

| Feature | What it is / why | Needs | Priority | Status |
|---------|------------------|-------|----------|--------|
| **Thread-safe wake-up and event injection** | `kuchi_wake(t)` and `kuchi_post(t, event)` callable from **any** thread, so a worker can interrupt `kuchi_poll` (async results, timers, shutdown). POSIX: write to the existing self-pipe; Windows: `SetEvent`. This is a deliberate, narrowly specified exception to "one thread at a time" in [contract.md](contract.md#conventions): everything else stays single-threaded, no internal locking beyond the queue. Needs a bounded queue and a `KUCHI_EVENT_USER` type | none | P1 | Planned |
| **Stream / fd backend for non-tty hosts** | Resolves [contract.md](contract.md#open-items) item 1: a mode where input comes from, and output goes to, fds or callbacks that are **not terminals** (pty masters, sockets, SSH channels). No termios or console mode changes, size supplied by the caller (and updated by it), no process-global signal hooks, and **several instances per process** (lifting the one-terminal rule for this mode only). Needed by the SSH host Enpei; Enpei's minimum Kuchi tag is TBD | none upstream; the consumer (Enpei) needs the first tag that contains it | P1 | Planned |
| **Public byte-to-event parser** *(found in review)* | Expose the OS-independent state machine (`kuchi_input.c`) as a supported API: feed bytes, receive events. A host that terminates a remote session decodes the client's keystrokes with exactly the same rules as a local terminal. The mirror image, a write sink callback, belongs to the stream backend | stream backend (shares the design) | P1 | Planned |
| **Caller-supplied size and resize** *(found in review)* | `kuchi_set_size()` for stream hosts (SSH window-change, pty resize forwarded by a host); produces the normal resize event | stream backend | P1 | Planned |
| **Password / no-echo input helper** | `kuchi_read_secret()`: read a line without echo on the controlling terminal (works without the alt screen and under `$(...)`), optional mask character, bounded length, backspace and Ctrl+U handling, buffer wiped on every path (`explicit_bzero` / `SecureZeroMemory`), Ctrl+C cancels. Today only the documented note exists ([security.md](security.md)); a shared helper avoids each tool rolling its own | none | P2 | Planned |
| **Background-job check** *(found in review)* | [contract.md](contract.md#open-items) item 8: `tcgetpgrp()` check in `kuchi_open_ex`, failing with a new appended error code instead of stopping on `SIGTTOU` / `SIGTTIN`. Optional policy flag | none | P3 | Idea |

---

## Windows, macOS and multiplexers

| Feature | What it is / why | Needs | Priority | Status |
|---------|------------------|-------|----------|--------|
| **Windows native console input events** | Alternative to `ENABLE_VIRTUAL_TERMINAL_INPUT`: read `KEY_EVENT_RECORD` (virtual-key, scan code, control-key state, key up/down), `MOUSE_EVENT_RECORD` and focus records directly, mapped to the same `KuchiEvent`. Gives exact modifiers and key release without protocol upgrades; keeps the VT path as default | a first successful run on Windows (M0 Exit); mouse / focus / key-release items for the event shapes | P2 | Planned |
| **ConPTY notes and legacy-console decision** | Document, then test: how input, resize and synchronized update behave through ConPTY and under hosts other than Windows Terminal, what `ENABLE_VIRTUAL_TERMINAL_INPUT` changes, code-page and UTF-16 pitfalls, and whether classic conhost without VT stays `KUCHI_ERR_UNSUPPORTED` ([architecture.md](architecture.md#tradeoffs) "Legacy conhost") | Windows runs; documentation first | P2 | Planned |
| **tmux / screen passthrough rules** | A documented, tested wrapper for sequences a multiplexer swallows or filters (OSC 52, OSC 8, graphics queries, title): `DCS tmux ; <doubled-ESC payload> ST` for tmux and chunked `DCS` for screen, the required multiplexer settings, and detection of "inside a multiplexer" (already inferred for color and sync). Opt-in per feature; documentation first, helper second | none | P2 | Planned |
| **macOS and BSD tty quirks** *(found in review)* | `poll` on terminal devices behaves differently on macOS (use `select` or kqueue), `TIOCGWINSZ` and `SIGWINCH` details, termios flag differences. Gated on a CI runner and real runs; M2 only says "macOS if you care" | CI on macOS | P2 | Idea |
| **Remote and nested terminals** *(found in review)* | Behavior and doc for ssh, mosh, serial and nested ptys: the environment is least reliable there, so what is inferred versus probed, and which features degrade. Feeds [support-matrix.md](support-matrix.md) | probing framework | P3 | Idea |

---

## Testing and tooling

| Feature | What it is / why | Needs | Priority | Status |
|---------|------------------|-------|----------|--------|
| **Headless fake terminal / byte-stream recorder** | A test-only target (optional, OFF by default, not part of `Kuchi::kuchi`): an in-memory `KuchiTerm` fed with scripted input bytes or events and capturing every output byte, with record and replay of sessions as golden files. Lets downstream packages test their UI without a pty, and lets Kuchi's own pty tests shrink. Builds on the internal write hook and the stream backend | stream backend for the full form; the recorder alone needs none | P1 | Planned |
| **Minimal virtual screen model** *(found in review)* | On top of the recorder: interpret enough VT output (cursor moves, SGR, erase, alt screen) to assert "row 3 contains X" instead of comparing raw bytes. Deliberately small; not a terminal emulator | headless recorder | P3 | Idea |
| **Parser fuzzing: extended corpora** | The first fuzz harness is M2. Extend it to every parser added here (mouse, paste, focus, kitty keyboard, replies), with structured generators and a seed corpus from the byte fixtures, run in CI on a time budget | M2 fuzz harness (done in v0.4.0: `tests/fuzz_input.c`, engine-free, deterministic) | P1 | Planned |
| **Input-latency and memory soak** | Measure key-to-event latency, paste-storm throughput and resident memory over a long `kuchi_poll` loop (success metric 5 in [milestones.md](milestones.md#success-metrics)), in a pty, with thresholds that fail CI on regressions. Includes event-queue growth once injection exists | pty test harness; event injection for the queue part | P2 | Planned |
| **Sanitizer builds in CI** *(found in review)* | ASan + UBSan (and TSan once wake-up exists) jobs for `ctest -L unit` and the pty tests | M2 CI | P2 | Partly done: ASan + UBSan jobs for `ctest` (unit and pty tests) are in `ci.yml` since v0.4.0 but have not run on GitHub; the TSan part is open |
| **Real-terminal verification kit** *(found in review)* | A manual script that exercises each feature and prints a result row to paste into [support-matrix.md](support-matrix.md), so "reported" claims can be promoted to "tested" with evidence per terminal and version | none | P2 | Planned |
| **Key inspector example** *(found in review)* | `examples/keys`: prints each decoded event and the raw bytes behind it; the quickest way to debug a terminal's key encoding or a new parser rule | none | P3 | Idea |
| **Trace hook** *(found in review)* | Optional callback that receives raw input and output bytes for debugging. Kuchi never logs on its own ([contract.md](contract.md#conventions)), so this is caller-installed and off by default | none | P3 | Idea |

---

## Security notes for the risky items

- **Clipboard (OSC 52).** Write only, opt-in, capped, never from an environment variable. The
  payload is application data, so treat it as sensitive: it can reach the terminal's scrollback
  logs and, through a multiplexer or remote session, other machines.
- **Replies and queries.** A hostile program on the same terminal can answer a query. Replies
  are bounded, parsed by a separate state machine, matched to an outstanding query, and dropped
  otherwise. Timeouts must be finite so a silent terminal cannot hang `kuchi_open`.
- **Title and hyperlinks.** Both carry text into terminal chrome. Strip control bytes, cap
  length, validate URI schemes.
- **Paste.** A paste event is data, never commands; the size cap protects memory.
- **Keyboard protocols.** A stuck enhancement mode makes the shell unusable after exit; the
  restore registry must pop it on every path.

---

## Open questions

1. **Event shape.** One `struct KuchiEvent` with fields for every type (as today), or a tagged
   union with a reserved-size header? Affects mouse, paste payloads, focus, user events and the
   unknown-sequence event, and is the same question as [contract.md](contract.md#open-items) item 3.
2. **Paste delivery.** One event with a bounded buffer plus a truncation flag, or
   start / chunk / end events? Who owns the bytes and for how long?
3. **Opt-in surface.** Per-feature calls (`kuchi_mouse_enable`), an options word at open,
   or both? Open flags are cheap to add; `KuchiOpenOptions` is already zero-initialised for this.
4. **Probing at open versus on demand.** A blocking probe inside `kuchi_open` conflicts with
   "no blocking or racy step" ([contract.md](contract.md#decisions-for-v030)); on demand is
   safer but pushes the decision to every caller. Is an asynchronous probe handled by `kuchi_poll`
   worth the complexity?
5. **Width tables.** Does Kuchi own Unicode width data, only report the terminal's mode, or
   leave measuring to upper layers? Owning tables adds code and Unicode version drift to a leaf.
6. **Multiple instances.** Stream mode needs several `KuchiTerm` per process while terminal
   mode keeps the one-terminal rule. Is one rule per backend kind acceptable, and how do the
   restore hooks stay correct when both kinds coexist?
7. **Windows coverage.** Which items are Windows-native (console records), which rely on VT input,
   and which are documented no-ops (suspend)? Can any of it be decided before a real Windows run?
8. **Sequencing.** After M3, which of mouse, paste, wake-up and the stream backend first? Wake-up
   and the stream backend unblock other packages; mouse and paste unblock interactive UIs. This
   is the owner's call and is deliberately left open.
9. **Test target packaging.** Is the fake terminal a separate CMake target in this repo, or a
   separate package? Whichever it is, it must stay free of dependencies on other packages.
10. **Probe results and the allow-list.** Once DECRQM works, does the in-code allow-list for
    synchronized update stay as a fallback, or go away to avoid two sources of truth?

Features beyond M3 live here; the committed plan is [milestones.md](milestones.md).

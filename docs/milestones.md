# Kuchi - Milestones

## Milestones

### M0 — Proof
- [ ] Open / close with mode restore
- [ ] Alt screen on/off
- [ ] Read arrows, enter, esc
- [ ] Draw a static frame without obvious tear
- [ ] Resize event

**Exit:** ~200-line demo stable on **Windows Terminal** + one Unix terminal.

### M1 — Caps + present
- [ ] Color level detection
- [ ] Cursor show/hide
- [ ] Synchronized update when supported (`CSI ?2026` or equivalent path)
- [ ] Document support matrix (WT, conhost, xterm-compatible)

### M2 — Hardening
- [ ] Input buffer caps + overlong ESC tests
- [ ] Fuzz input parser
- [ ] Crash/kill restore checklist
- [ ] CI on Windows + Linux (+ macOS if you care)

### M3 — Optional substrate
- [ ] Evaluate termbox2 behind `kuchi_*` **only if** cell/event pain dominates
- [ ] Still no notcurses unless multimedia is a real requirement

---

## Success metrics

1. Kill mid-frame leaves the shell usable in normal cases (best effort).
2. Same example builds and runs on Windows VT + one Unix tty.
3. Upper layers never include Win32/POSIX tty headers — only `kuchi.h`.
4. Parser tests catch paste-storm / overlong sequence cases.
5. Memory flat on a long poll loop (no event queue leak).

# Kuchi - Support matrix

Which terminals Kuchi (v0.4.0, milestone M2; the inference rules are unchanged since v0.3.0) expects to support, what it infers about them,
and **how much of that is actually known**. Read the evidence levels first; they matter more
than the table.

## Read this first: what was and was not tested

**No real terminal emulator was used to produce this document, and nothing here was run on
Windows.** The only tests are Linux unit tests and pty tests (a pseudo-terminal the test
itself creates, see [development.md](development.md)). A pty test checks the **bytes Kuchi
writes** for a given environment; it cannot tell how Windows Terminal, kitty, xterm or any other
program reacts to them.

Every cell below carries one of three evidence levels:

| Level | Meaning |
|-------|---------|
| **tested here (pty only)** | A unit and/or pty test in this repo pins what Kuchi infers or writes for that environment. Says nothing about the real terminal. |
| **reported** | "Documented by the terminal vendor / widely reported". Taken from the author's general knowledge of vendor documentation and community reports. **This change was written without web access, so none of these claims was re-checked against a vendor page.** Treat them as hypotheses to confirm, especially version numbers. |
| **unknown** | No claim is made. Kuchi falls back to its safe default. |

"Safe default" means: color falls back to what `TERM` says (never higher), and **synchronized
update is off** for any terminal that is not on the allow-list below.

## Matrix

"Kuchi infers" is the result for the environment variables that terminal normally exports
(always **tested here (pty only)** for the inference itself). "Terminal behavior" is what the
terminal really does.

| Terminal | Kuchi infers (color / sync) | Terminal behavior: truecolor | Terminal behavior: sync update (`CSI ?2026`) | Cursor show/hide (`CSI ?25`) |
|----------|-----------------------------|------------------------------|-----------------------------------------------|------------------------------|
| **Windows Terminal** (`WT_SESSION` set) | truecolor / **on** | reported | reported for recent versions (which one: unknown to this author); older versions are reported to ignore an unknown private mode | reported (standard VT) |
| **conhost** (classic Windows console host, VT output enabled by Kuchi; no `TERM`, no `WT_SESSION`) | 256 / off | reported (24-bit color in the Windows 10 console; Kuchi reports 256 on purpose, conservatively) | unknown (Kuchi sends none) | reported (standard VT) |
| **xterm and xterm-compatibles** (`TERM=xterm`, `xterm-256color`; xterm, rxvt-unicode, GNOME Terminal / VTE, Konsole, ...) | 16 or 256 from `TERM`, truecolor only with `COLORTERM=truecolor`/`24bit` / off | reported to vary by program and version; use `COLORTERM` | unknown for these programs; Kuchi sends none unless `KUCHI_SYNC=1` | reported (xterm originated the sequence) |
| **kitty** (`TERM=xterm-kitty`, `KITTY_WINDOW_ID`) | truecolor / **on** | reported | reported | reported |
| **WezTerm** (`TERM_PROGRAM=WezTerm`) | truecolor / **on** | reported | reported | reported |
| **iTerm2** (`TERM_PROGRAM=iTerm.app`) | truecolor / **on** | reported | reported for recent versions | reported |
| **Alacritty** (`TERM=alacritty`) | truecolor / **on** | reported | reported for recent versions | reported |
| **foot** (`TERM=foot`, `foot-extra`) | truecolor / **on** | reported | reported | reported |
| **Ghostty** (`TERM_PROGRAM=ghostty`, `TERM=xterm-ghostty`) | truecolor / **on** | reported | reported | reported |
| **contour** (`TERM=contour`, `TERM_PROGRAM=contour`) | (from `TERM` / `COLORTERM`) / **on** | unknown | reported (the terminal behind the sequence's published description) | reported |
| **Apple Terminal** (`TERM_PROGRAM=Apple_Terminal`) | at least 256 / **off (deny-list)** | reported not to support truecolor | reported not to support it | reported |
| **VS Code integrated terminal** (`TERM_PROGRAM=vscode`) | truecolor / off | reported | unknown | reported |
| **tmux / GNU screen** (`TMUX`, `STY`, `TERM=screen*`/`tmux*`) | from `TERM` + `COLORTERM` only (outer-terminal hints ignored) / **off (deny-list)** | depends on the multiplexer's configuration | depends on version and configuration; unknown here | reported |
| **Linux console** (`TERM=linux`) | 16 / **off (deny-list)** | reported not to support it | reported not to support it | reported |
| **dumb** (`TERM=dumb`, e.g. an editor shell buffer) | none / **off (deny-list)** | n/a | n/a | n/a |
| **Anything else** | from `TERM` (default 16) / off | unknown | unknown | unknown |

Cursor show/hide is standard DEC private mode 25 and every VT-style terminal listed is expected
to honor it. Kuchi also writes `ESC[?25h` on every restore path, so a terminal that ignores
hiding is not harmed.

## The inference rules (source of truth: `src/kuchi_caps.c`)

The decision is a pure function of environment variables, made once when the terminal is
opened, **only for the terminal that was actually opened** (a verified tty; never for a
redirected stdout). No terminal query (DA1, `DECRQM`, XTGETTCAP, OSC) is ever sent, because a
reply can arrive late, interleave with user input, or never arrive; no terminfo is read.

Variables read: `KUCHI_COLOR`, `KUCHI_SYNC`, `NO_COLOR`, `COLORTERM`, `TERM`, `TERM_PROGRAM`,
`WT_SESSION`, `KITTY_WINDOW_ID`, `TMUX`, `STY`. Plus, on Windows, whether the console really has
`ENABLE_VIRTUAL_TERMINAL_PROCESSING` on. None of their values is ever written to the terminal.

### Color level (`kuchi_color_level`, `kuchi_caps().color`)

First rule that applies wins:

| # | Condition | Result |
|---|-----------|--------|
| 1 | `KUCHI_COLOR` is `none`/`0`/`off`, `16`, `256`, `truecolor`/`24bit` (case-insensitive) | that level (any other value is ignored) |
| 2 | `NO_COLOR` is set and non-empty | none |
| 3 | Windows and VT output processing is not enabled | none |
| 4 | `TERM=dumb` | none |
| 5 | `COLORTERM` contains `truecolor` or `24bit` | truecolor |
| 6 | **not** inside tmux/screen, and `WT_SESSION` is set, or `TERM_PROGRAM` is `iTerm.app`, `WezTerm`, `ghostty` or `vscode` | truecolor |
| 7 | `TERM`: ends in `-direct`, contains `truecolor`, or is `xterm-kitty`, `xterm-ghostty`, `wezterm`, `alacritty`, `foot`, `foot-extra` | truecolor |
| 8 | `TERM` contains `256color` | 256 |
| 9 | `TERM` unset or empty | Windows: 256; elsewhere: none |
| 10 | any other `TERM` | 16 |

After rule 10, `TERM_PROGRAM=Apple_Terminal` (outside tmux/screen) raises the result to at
least 256.

"Inside tmux/screen" means `TMUX` or `STY` is set, or `TERM` starts with `screen` or `tmux`. In
that case `WT_SESSION`, `TERM_PROGRAM` and `KITTY_WINDOW_ID` are ignored: the multiplexer sits
between Kuchi and the real terminal, and these variables are inherited from the outer terminal
and describe a different device.

### Synchronized update (`kuchi_caps().sync_update`)

First rule that applies wins:

| # | Condition | Result |
|---|-----------|--------|
| 1 | `KUCHI_SYNC=1` | **on**, whatever the terminal |
| 2 | `KUCHI_SYNC=0` | **off** |
| 3 | deny-list: `TERM=dumb`, `TERM` starts with `linux`, inside tmux/screen (see above), `TERM_PROGRAM=Apple_Terminal` | off |
| 4 | allow-list: `WT_SESSION` set; `KITTY_WINDOW_ID` set; `TERM` is `xterm-kitty`, `xterm-ghostty`, `alacritty`, `foot`, `foot-extra`, `wezterm` or `contour`; `TERM_PROGRAM` is `WezTerm`, `iTerm.app`, `ghostty` or `contour` | **on** |
| 5 | anything else | off (safe default: unknown terminals get no sync) |

Only exactly `0` and `1` are recognised in `KUCHI_SYNC`; any other value (including empty) is
ignored. When on, `kuchi_present` writes one buffer
`ESC[?2026h ESC[H <frame> ESC[?2026l`; when off, the bytes are exactly those of 0.2.0.

The allow-list is a list of terminals **reported** to implement the sequence; it was not
checked against vendor documentation in this change (see above), and versions differ: a
terminal listed here that predates its own support is expected to ignore the unknown private
mode, which costs nothing, but that expectation is also only "reported". If a terminal on the
list is found not to support it, remove it from the list in `src/kuchi_caps.c` and from this
table; users can always override with `KUCHI_SYNC=0`.

## What is tested here (pty only)

All in `tests/test_caps.c` (environment matrix, no tty), `tests/test_present.c` (byte framing,
no tty) and `tests/test_pty_caps.c` (a pty with a cleared environment per scenario):

- color level reported by the demo for xterm-256color, xterm-256color+COLORTERM, xterm, dumb,
  NO_COLOR, kitty, `KUCHI_COLOR`, `WT_SESSION`, and an empty environment;
- sync markers present in the byte stream for kitty, `KUCHI_SYNC=1` and `WT_SESSION`, absent for
  xterm-256color, `KUCHI_SYNC=0`, kitty inside tmux and screen with an inherited `WT_SESSION`;
  blocks balanced and never nested; a block in flight when the process dies (SIGTERM,
  `exit()`) is closed before leaving the alt screen;
- the cursor is visible after open, hidden on request, and the last cursor sequence in the
  stream is "show" after a normal exit, `exit()` without `kuchi_close`, SIGTERM, SIGHUP and
  SIGSEGV;
- (v0.4.0, `tests/test_pty_kill.c`, no emulator involved) after hostile input through a pty,
  after nine fatal signals, abort / SIGSEGV from a bad write / stack overflow, and an exit with a full
  non-blocking output queue, the pty's termios equals what it was before open, and the last bytes
  written leave the alt screen and show the cursor. After SIGKILL and _exit() they do not, by
  design. This pins what Kuchi writes and sets, not what any emulator then does with it.

## What is NOT tested

- **Any real terminal emulator** (Windows Terminal, conhost, xterm, kitty, WezTerm, iTerm2,
  Alacritty, foot, Ghostty, tmux, ...). Whether a given terminal really renders a synchronized
  frame without tearing, or ignores the markers cleanly, is unverified.
- **The Windows backend at runtime.** `src/kuchi_win_vt.c` was only compile-checked with
  mingw-w64. Whether `WT_SESSION` is visible to the process, whether the VT-mode check returns
  what is expected, and whether `CSI ?2026` / `?25` behave on Windows is unverified.
- **That the restore looks right in any emulator** (main-screen contents back, no leftover mode,\n  usable prompt). That is the by-hand column of the [kill/crash checklist](development.md#crashkill-restore-checklist-m2);\n  nobody has run it.\n- Version boundaries of every "reported" claim.
- Terminals reached through SSH, serial lines, Cygwin/MSYS ptys, ConPTY hosts other than
  Windows Terminal, and terminals that fake another one's `TERM`.

## Adding or changing a terminal

1. Change the allow/deny lists or color rules in `src/kuchi_caps.c`.
2. Add a row to the environment tables in `tests/test_caps.c` (unit tests are the contract).
3. Update this document **with the evidence level of the new claim and, for "reported", where it
   was reported**. Do not promote a claim to "tested" unless a test really drives that terminal.

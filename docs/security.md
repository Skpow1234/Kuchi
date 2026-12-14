# Kuchi - Security notes

## Security notes

- Treat all input as hostile.
- Cap sizes; no unbounded realloc on CSI gather.
- Do not execute shell from Kuchi.
- Restoring `ENABLE_VIRTUAL_TERMINAL_PROCESSING` / termios is part of the contract.
- `kuchi_present` writes the caller's string verbatim and does not sanitize it: untrusted text (file names, remote output) placed in a frame can inject escape sequences, so callers must strip or escape control bytes first.

## Capabilities, cursor and synchronized update (0.3.0)

- **No user-controlled string reaches these sequences.** Every escape sequence added in 0.3.0
  (`ESC[?25h`, `ESC[?25l`, `ESC[?2026h`, `ESC[?2026l`) is a compile-time constant, and the
  only inputs of the capability inference are environment variables that are **compared**, never
  copied into output: `KUCHI_COLOR`, `KUCHI_SYNC`, `NO_COLOR`, `COLORTERM`, `TERM`,
  `TERM_PROGRAM`, `WT_SESSION`, `KITTY_WINDOW_ID`, `TMUX`, `STY`. No terminal query is sent, so
  there is no reply to parse and no way for a hostile terminal or program to answer into Kuchi's
  input stream through this feature. The demo prints only fixed words (`none`, `16`, `256`,
  `truecolor`, `on`, `off`) for the result.
- **The environment is trusted only for presentation.** A wrong or hostile `TERM` / `KUCHI_SYNC`
  can at worst make the output uglier (unneeded markers, fewer colors); it cannot change what the
  application is allowed to do. `KUCHI_SYNC=1` on a terminal that does not understand
  `CSI ?2026` sends it a private-mode sequence terminals are reported to ignore (unverified here).
- **A sync block must not outlive the process.** Kuchi writes begin, frame and end as one buffer
  and ends a block that was in flight when it restores (close, `atexit`, signals), so a crash
  does not leave the terminal frozen. Kuchi can only end a block it started: `kuchi_present`
  still writes the caller's frame **verbatim**, so untrusted text containing `ESC[?2026h`
  (or `ESC[?25l`, which hides the cursor; Kuchi does restore that one) is an injection like any
  other and must be stripped by the caller. The terminal-side safety nets (timeouts on
  synchronized updates) are the terminal's business and were not tested.
- **The cursor is always restored visible** on every exit path (see the contract), so a program
  that hid it and died does not leave a user with an invisible cursor in the shell. `SIGKILL`
  and power loss cannot be handled, as before.

## Opening the controlling terminal (0.2.0)

- **Fixed target.** `KUCHI_OPEN_CONTROLLING_TTY` opens the constant path `/dev/tty` (Windows: `CONIN$`
  and `CONOUT$`). The kernel resolves `/dev/tty` per process to *that process's own*
  controlling terminal, so Kuchi cannot be pointed at another user's or another session's tty
  through this path, and the path is never taken from the environment, arguments or the
  options struct. (The unit-test seam that overrides it is an internal function, not public API.)
- **Permissions.** Opening `/dev/tty` needs read/write permission on the underlying device. After
  `su`, `sudo`, `setuid` or a changed uid that permission can be missing; the open then fails
  and is reported as `KUCHI_ERR_NO_TTY`, never retried with other credentials. Kuchi does not
  `chmod`, `ioctl(TIOCSTI)` or otherwise inject input.
- **`O_NOCTTY`.** The open never makes a terminal the controlling terminal of a process that
  has none (a daemon stays without one and gets `NO_TTY`).
- **No secret echo, and no secret on stdout.** Raw mode turns the tty's `ECHO` off while Kuchi
  is open, and the controlling-terminal path reads keys from the terminal itself, so typed
  characters appear neither on stdout/stderr nor in a redirected file or `$(...)` result;
  Kuchi never writes input back and never logs. What an application draws, including anything
  it echoes itself (e.g. password dots versus the characters), is the application's
  responsibility, as is not storing secrets in the result it prints to stdout.
- **Other readers of the terminal.** Any process with access to the same terminal (another
  process in the session, a user with write access to the tty device, the terminal emulator)
  can still read or inject keys and see output; Kuchi cannot prevent that.
- **Descriptor hygiene.** The `/dev/tty` fd is close-on-exec, so programs the application
  spawns do not inherit it, and it sits above fd 2 so redirections of 0/1/2 cannot replace it.
  With `KUCHI_OPEN_FDS` the caller owns the fds; Kuchi never closes them but changes the
  modes of whatever terminal they refer to, so pass only terminals you intend Kuchi to take over.
- **Prompt text is untrusted.** `examples/confirm` replaces control bytes in its prompt
  before drawing, because `kuchi_present` writes frames verbatim; library users must do
  the same (see above).
- **Job control.** Kuchi does not verify that the process is in the terminal's foreground
  process group; a background job touching `/dev/tty` is stopped by the OS (`SIGTTOU` /
  `SIGTTIN`) rather than reading keys behind the foreground program's back.

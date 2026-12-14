# Kuchi - Security notes

## Security notes

- Treat all input as hostile.
- Cap sizes; no unbounded realloc on CSI gather.
- Do not execute shell from Kuchi.
- Restoring `ENABLE_VIRTUAL_TERMINAL_PROCESSING` / termios is part of the contract.
- `kuchi_present` writes the caller's string verbatim and does not sanitize it: untrusted text (file names, remote output) placed in a frame can inject escape sequences, so callers must strip or escape control bytes first.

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

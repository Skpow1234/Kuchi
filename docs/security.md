# Kuchi - Security notes

## Security notes

- Treat all input as hostile.
- Cap sizes; no unbounded realloc on CSI gather.
- Do not execute shell from Kuchi.
- Restoring `ENABLE_VIRTUAL_TERMINAL_PROCESSING` / termios is part of the contract.
- `kuchi_present` writes the caller's string verbatim and does not sanitize it: untrusted text (file names, remote output) placed in a frame can inject escape sequences, so callers must strip or escape control bytes first.

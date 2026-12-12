# Kuchi - Security notes

## Security notes

- Treat all input as hostile.
- Cap sizes; no unbounded realloc on CSI gather.
- Do not execute shell from Kuchi.
- Restoring `ENABLE_VIRTUAL_TERMINAL_PROCESSING` / termios is part of the contract.

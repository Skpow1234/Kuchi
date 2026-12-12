# Kuchi - Relations

## Place in the stack

```text
Toi / Ishidatami / Todomari / Ryouiki / Kogatana / Enpei
                    │
                 Chakai
                    │
                 Irodori
                    │
                 Kuchi   ← you are here
                    │
         Windows VT / Unix tty
```

| May depend on | Must not depend on |
|---------------|--------------------|
| CRT, Win32 console, POSIX tty | Chakai, Irodori, Ishidatami, Toi, … |

Upper layers may read Kuchi **capability flags**; they must not open consoles.

---

## Relation to other packages

| Package | Relationship |
|---------|----------------|
| **Irodori** | Consumes color level; never opens the tty |
| **Chakai** | Polls Kuchi events; calls `kuchi_present` |
| **Enpei** | Feeds PTY bytes into Kuchi-shaped events (or a Kuchi “remote” backend) |
| **Kogatana** | One-shot open → prompt → restore via Kuchi |

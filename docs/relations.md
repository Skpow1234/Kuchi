# Kuchi - Relations

## Requires

| Dependency | Kind | Min version | Linked in | Used for |
|------------|------|-------------|-----------|----------|
| none | - | - | - | Kuchi uses only the CRT, the Win32 console API and the POSIX tty API. Nothing is fetched and there are no fakes. |

Kuchi is a **leaf**: it has no upstream package. This table is the authoritative
statement of dependencies; other docs point here.

---

## Layering rules

| May depend on | Must not depend on |
|---------------|--------------------|
| CRT, Win32 console, POSIX tty (system APIs only) | Any other Foundation package (Chakai, Irodori, Ishidatami, Toi, Enpei, Kogatana, Todomari, Ryouiki), now or later |

- Kuchi never includes a header from another package and never fetches one.
- Kuchi is the **only** layer that talks to the console/tty. Upper layers read
  Kuchi **capability flags** (for example `kuchi_color_level`); they must not
  open consoles.
- Kuchi and Irodori are independent of each other: neither depends on the other.

---

## Place in the stack

```text
 Direct users of Kuchi (informational, not a promise)

     Chakai          Kogatana          Enpei
        │                │                │
        └────────────────┼────────────────┘
                         │  (each uses Kuchi directly)
                         ▼
                      Kuchi   ← you are here (leaf, Requires: none)
                         │
              Windows VT / Unix tty


 Irodori: independent of Kuchi (no edge in either direction).
          Chakai / the app maps Kuchi's color level to Irodori's own enum.
```

Upstream of Kuchi: nothing but the operating system. Everything above it in the
diagram is a consumer and is shown for orientation only.

---

## Relation to other packages

Informational, not a promise: Kuchi does not know about any consumer.

| Package | Relationship |
|---------|----------------|
| **Irodori** | Independent. Irodori does not depend on Kuchi and defines its own `irodori_color_level` enum; Chakai (or the app) maps Kuchi's color capability level (`KuchiColorLevel`) to Irodori's enum. Irodori never opens the tty. |
| **Chakai** | Uses Kuchi directly: polls Kuchi events and calls `kuchi_present`. |
| **Enpei** | Uses Kuchi directly. Needs to drive Kuchi from PTY bytes (feed PTY bytes into Kuchi-shaped events, or a Kuchi "remote" backend); the extension point is **not decided** - see Open items in [contract.md](contract.md#open-items). |
| **Kogatana** | Uses Kuchi directly: one-shot open → prompt → restore. |

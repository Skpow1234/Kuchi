# Kuchi - Architecture

## Suggested layout

```text
kuchi/
  include/kuchi/kuchi.h
  src/
    kuchi_core.c
    kuchi_win_vt.c
    kuchi_posix_tty.c
    kuchi_input.c
    kuchi_caps.c
  tests/                  (unit: parser byte fixtures; integration: tty demos; no fakes - no upstream)
  examples/hello_alt_screen.c
  docs/
  CMakeLists.txt
  CHANGELOG.md
  Containerfile
  .gitignore
  README.md
```

No `cmake/Dependencies.cmake` and no `tests/fakes/`: Kuchi has no upstream
(see [relations.md](relations.md#requires)).

---

## API sketch (C-shaped)

```c
typedef enum {
    KUCHI_COLOR_NONE = 0,
    KUCHI_COLOR_16,
    KUCHI_COLOR_256,
    KUCHI_COLOR_TRUE
} KuchiColorLevel;

typedef struct KuchiEvent KuchiEvent; /* key, resize, mouse?, tick external */

typedef struct KuchiTerm KuchiTerm;

int  kuchi_open(KuchiTerm **out);
void kuchi_close(KuchiTerm *t);          /* restore always */

int  kuchi_enter_alt(KuchiTerm *t);
int  kuchi_leave_alt(KuchiTerm *t);

KuchiColorLevel kuchi_color_level(const KuchiTerm *t);
void kuchi_size(const KuchiTerm *t, int *cols, int *rows);

int  kuchi_poll(KuchiTerm *t, KuchiEvent *ev, int timeout_ms);
int  kuchi_present(KuchiTerm *t, /* buffer type TBD */ const void *frame);
```

Public header stays small. No widget types. No style types.

---

## Best approaches

1. **Restore is sacred** — `atexit` / explicit `kuchi_close`; document SEH/signal limits.
2. **VT-first** — same sequence dialect on Windows and Unix; fork only at syscall edges.
3. **Untrusted input** — cap buffers; reject overlong / nested ESC storms.
4. **Capability honesty** — wrong truecolor guess muddies upper-layer styling (Chakai/the app maps Kuchi's level to Irodori's own enum); detect and expose.
5. **No policy above I/O** — Kuchi does not know “list selection” or “form field.”
6. **Test the parser** — golden byte streams → `KuchiEvent`; fuzz later.
7. **TTY or refuse** — interactive APIs should fail clearly when stdout is not a tty.

---

## Tradeoffs

| Topic | Tradeoff |
|-------|----------|
| Own VT vs termbox2 | Full control vs battle-tested cells; wrapping termbox2 is OK if API stays `kuchi_*` |
| Full redraw vs damage | Simple vs fast; damage needs cell grid |
| Legacy conhost | Extra branches; skip until Windows Terminal path is solid |
| Unicode input | UTF-8 on Unix vs UTF-16 on Windows — normalize to UTF-8 events early |

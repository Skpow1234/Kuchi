/*
 * Input parser: bytes -> KuchiEvent. Pure state machine, independent of the OS.
 *
 * Hostile-input rules: memory is fixed (KUCHI_INPUT_MAX_SEQ), over-long CSI
 * sequences are skipped up to their final byte, unknown sequences are dropped,
 * and a stream of ESC bytes cannot grow any state (each ESC after the first
 * simply yields an Esc key event).
 */
#include "kuchi_input.h"

#include <string.h>

enum {
    ST_GROUND = 0,
    ST_ESC,
    ST_CSI,
    ST_CSI_DISCARD, /* over-long CSI: skip until the final byte */
    ST_SS3,
    ST_UTF8
};

#define REPLACEMENT_CHAR 0xFFFDu

void kuchi_input_init(KuchiInputParser *p)
{
    if (p == NULL) {
        return;
    }
    memset(p, 0, sizeof *p);
    p->state = ST_GROUND;
}

int kuchi_input_pending(const KuchiInputParser *p)
{
    return p != NULL && p->state != ST_GROUND;
}

int kuchi_input_state_valid(const KuchiInputParser *p)
{
    unsigned i;

    if (p == NULL || p->state > ST_UTF8 || p->alt > 1u || p->seq_len > KUCHI_INPUT_MAX_SEQ ||
        p->utf8_left > 3u) {
        return 0;
    }
    for (i = 0; i < p->seq_len; i++) { /* only parameter / intermediate bytes are ever stored */
        if (p->seq[i] < 0x20u || p->seq[i] > 0x3Fu) {
            return 0;
        }
    }
    return 1;
}

static void set_key(KuchiInputParser *p, KuchiEvent *e, KuchiKey key, uint32_t cp, unsigned mods)
{
    memset(e, 0, sizeof *e);
    e->type = KUCHI_EVENT_KEY;
    e->key = key;
    e->codepoint = cp;
    e->mods = mods | (p->alt ? KUCHI_MOD_ALT : 0u);
    p->alt = 0;
}

static int emit_char(KuchiInputParser *p, KuchiEvent *out, uint32_t cp, unsigned mods)
{
    set_key(p, out, KUCHI_KEY_CHAR, cp, mods);
    return 1;
}

static int ground(KuchiInputParser *p, unsigned char b, KuchiEvent *out)
{
    if (b == 0x1B) {
        p->state = ST_ESC;
        return 0;
    }
    if (b == 0x0D || b == 0x0A) {
        set_key(p, out, KUCHI_KEY_ENTER, 0, 0);
        return 1;
    }
    if (b == 0x09) {
        set_key(p, out, KUCHI_KEY_TAB, 0, 0);
        return 1;
    }
    if (b == 0x7F || b == 0x08) {
        set_key(p, out, KUCHI_KEY_BACKSPACE, 0, 0);
        return 1;
    }
    if (b == 0x00) {
        return emit_char(p, out, ' ', KUCHI_MOD_CTRL);
    }
    if (b <= 0x1A) {
        return emit_char(p, out, (uint32_t)('a' + (b - 1)), KUCHI_MOD_CTRL);
    }
    if (b <= 0x1F) { /* 0x1C..0x1F -> ctrl+\ ] ^ _ */
        return emit_char(p, out, (uint32_t)(b + 0x40), KUCHI_MOD_CTRL);
    }
    if (b <= 0x7E) {
        return emit_char(p, out, b, 0);
    }
    if (b >= 0xC2 && b <= 0xDF) {
        p->state = ST_UTF8; p->utf8_left = 1; p->cp = b & 0x1Fu; p->utf8_min = 0x80u;
        return 0;
    }
    if (b >= 0xE0 && b <= 0xEF) {
        p->state = ST_UTF8; p->utf8_left = 2; p->cp = b & 0x0Fu; p->utf8_min = 0x800u;
        return 0;
    }
    if (b >= 0xF0 && b <= 0xF4) {
        p->state = ST_UTF8; p->utf8_left = 3; p->cp = b & 0x07u; p->utf8_min = 0x10000u;
        return 0;
    }
    /* lone continuation byte, C0/C1, F5..FF */
    return emit_char(p, out, REPLACEMENT_CHAR, 0);
}

static KuchiKey final_to_key(unsigned char f)
{
    switch (f) {
    case 'A': return KUCHI_KEY_UP;
    case 'B': return KUCHI_KEY_DOWN;
    case 'C': return KUCHI_KEY_RIGHT;
    case 'D': return KUCHI_KEY_LEFT;
    case 'H': return KUCHI_KEY_HOME;
    case 'F': return KUCHI_KEY_END;
    case 'P': return KUCHI_KEY_F1;
    case 'Q': return KUCHI_KEY_F2;
    case 'R': return KUCHI_KEY_F3;
    case 'S': return KUCHI_KEY_F4;
    default:  return KUCHI_KEY_NONE;
    }
}

static KuchiKey tilde_to_key(unsigned n)
{
    switch (n) {
    case 1:  return KUCHI_KEY_HOME;
    case 2:  return KUCHI_KEY_INSERT;
    case 3:  return KUCHI_KEY_DELETE;
    case 4:  return KUCHI_KEY_END;
    case 5:  return KUCHI_KEY_PAGE_UP;
    case 6:  return KUCHI_KEY_PAGE_DOWN;
    case 7:  return KUCHI_KEY_HOME;
    case 8:  return KUCHI_KEY_END;
    case 11: return KUCHI_KEY_F1;
    case 12: return KUCHI_KEY_F2;
    case 13: return KUCHI_KEY_F3;
    case 14: return KUCHI_KEY_F4;
    case 15: return KUCHI_KEY_F5;
    case 17: return KUCHI_KEY_F6;
    case 18: return KUCHI_KEY_F7;
    case 19: return KUCHI_KEY_F8;
    case 20: return KUCHI_KEY_F9;
    case 21: return KUCHI_KEY_F10;
    case 23: return KUCHI_KEY_F11;
    case 24: return KUCHI_KEY_F12;
    default: return KUCHI_KEY_NONE;
    }
}

/* Dispatch a complete CSI sequence (parameters in p->seq, final byte given). */
static int csi_dispatch(KuchiInputParser *p, unsigned char final, KuchiEvent *out)
{
    unsigned params[4] = {0, 0, 0, 0};
    unsigned idx = 0;
    unsigned i;
    unsigned mods = 0;
    KuchiKey key;

    for (i = 0; i < p->seq_len; i++) {
        unsigned char c = p->seq[i];
        if (c >= '0' && c <= '9') {
            unsigned v = params[idx] * 10u + (unsigned)(c - '0');
            params[idx] = v > 65535u ? 65535u : v;
        } else if (c == ';') {
            if (++idx >= 4) {
                return 0;
            }
        } else {
            return 0; /* private marker, sub-parameter or intermediate: unsupported */
        }
    }
    if (params[1] >= 2) {
        mods = (params[1] - 1u) & 7u; /* xterm: 1 shift, 2 alt, 4 ctrl (== KUCHI_MOD_*) */
    }

    if (final == '~') {
        key = tilde_to_key(params[0]);
    } else if (final == 'Z') {
        key = KUCHI_KEY_TAB;
        mods |= KUCHI_MOD_SHIFT;
    } else {
        key = final_to_key(final);
    }
    if (key == KUCHI_KEY_NONE) {
        return 0;
    }
    set_key(p, out, key, 0, mods);
    return 1;
}

static int feed_byte(KuchiInputParser *p, unsigned char b, KuchiEvent *out)
{
    int n;

    switch (p->state) {
    case ST_GROUND:
        return ground(p, b, out);

    case ST_ESC:
        if (b == '[') {
            p->state = ST_CSI;
            p->seq_len = 0;
            return 0;
        }
        if (b == 'O') {
            p->state = ST_SS3;
            return 0;
        }
        if (b == 0x1B) { /* ESC ESC: the first one was a plain Esc key */
            set_key(p, out, KUCHI_KEY_ESC, 0, 0);
            return 1;
        }
        p->state = ST_GROUND;
        p->alt = 1;
        return ground(p, b, out);

    case ST_CSI:
    case ST_CSI_DISCARD:
        if (b == 0x1B) { /* abort the sequence, start a new one */
            p->state = ST_ESC;
            return 0;
        }
        if (b >= 0x40 && b <= 0x7E) {
            int discard = (p->state == ST_CSI_DISCARD);
            p->state = ST_GROUND;
            return discard ? 0 : csi_dispatch(p, b, out);
        }
        if (b >= 0x20 && b <= 0x3F) {
            if (p->state == ST_CSI && p->seq_len < KUCHI_INPUT_MAX_SEQ) {
                p->seq[p->seq_len++] = b;
            } else {
                p->state = ST_CSI_DISCARD;
            }
            return 0;
        }
        /* control or high byte inside CSI: abandon the sequence, treat byte normally */
        p->state = ST_GROUND;
        return ground(p, b, out);

    case ST_SS3:
        if (b == 0x1B) {
            p->state = ST_ESC;
            return 0;
        }
        p->state = ST_GROUND;
        {
            KuchiKey key = final_to_key(b);
            if (key == KUCHI_KEY_NONE) {
                return 0;
            }
            set_key(p, out, key, 0, 0);
            return 1;
        }

    case ST_UTF8:
        if ((b & 0xC0u) == 0x80u) {
            p->cp = (p->cp << 6) | (b & 0x3Fu);
            if (--p->utf8_left == 0) {
                uint32_t cp = p->cp;
                p->state = ST_GROUND;
                if (cp < p->utf8_min || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
                    cp = REPLACEMENT_CHAR;
                }
                return emit_char(p, out, cp, 0);
            }
            return 0;
        }
        /* truncated sequence: report it, then handle this byte afresh */
        p->state = ST_GROUND;
        n = emit_char(p, out, REPLACEMENT_CHAR, 0);
        return n + ground(p, b, out + n);

    default:
        p->state = ST_GROUND;
        return 0;
    }
}

int kuchi_input_feed(KuchiInputParser *p, unsigned char b, KuchiEvent out[KUCHI_INPUT_MAX_EVENTS])
{
    KuchiEvent scratch[KUCHI_INPUT_MAX_EVENTS];

    if (p == NULL) {
        return 0;
    }
    if (out == NULL) { /* the state machine still advances; its events are dropped */
        (void)feed_byte(p, b, scratch);
        return 0;
    }
    return feed_byte(p, b, out);
}

static int flush_state(KuchiInputParser *p, KuchiEvent *out)
{
    int state = p->state;
    unsigned seq_len = p->seq_len;

    p->state = ST_GROUND;
    p->seq_len = 0;

    switch (state) {
    case ST_ESC:
        set_key(p, out, KUCHI_KEY_ESC, 0, 0);
        return 1;
    case ST_CSI:
        if (seq_len == 0) { /* ESC [ and nothing else: Alt+[ */
            p->alt = 1;
            return emit_char(p, out, '[', 0);
        }
        return 0;
    case ST_SS3:
        p->alt = 1;
        return emit_char(p, out, 'O', 0);
    case ST_UTF8:
        return emit_char(p, out, REPLACEMENT_CHAR, 0);
    default:
        return 0;
    }
}

int kuchi_input_flush(KuchiInputParser *p, KuchiEvent *out)
{
    KuchiEvent scratch;

    if (p == NULL) {
        return 0;
    }
    if (out == NULL) { /* the pending sequence is still resolved; its event is dropped */
        (void)flush_state(p, &scratch);
        return 0;
    }
    return flush_state(p, out);
}

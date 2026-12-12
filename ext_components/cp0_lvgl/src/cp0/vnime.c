/* vnime - tiny Vietnamese input engine (Telex + VNI). See vnime.h.
 *
 * The word being typed is kept as letters (base a-z + shape mark + case) plus
 * one tone for the whole word. After every key the word is rendered again and
 * diffed against what is on screen, so the tone can move when letters are
 * added ("hoaf" -> "hòa", then "n" -> "hoàn") and backspace stays correct.
 * Tone placement follows the old style: hòa, khỏe, thủy.
 */
#include <string.h>
#include "vnime.h"

enum { M_NONE, M_CIRC, M_BREVE, M_HORN, M_DSTROKE };

/* a ă â e ê i o ô ơ u ư y  x  none sắc huyền hỏi ngã nặng */
static const uint16_t vtab[12][6] = {
    {0x61, 0xE1, 0xE0, 0x1EA3, 0xE3, 0x1EA1},       {0x103, 0x1EAF, 0x1EB1, 0x1EB3, 0x1EB5, 0x1EB7},
    {0xE2, 0x1EA5, 0x1EA7, 0x1EA9, 0x1EAB, 0x1EAD}, {0x65, 0xE9, 0xE8, 0x1EBB, 0x1EBD, 0x1EB9},
    {0xEA, 0x1EBF, 0x1EC1, 0x1EC3, 0x1EC5, 0x1EC7}, {0x69, 0xED, 0xEC, 0x1EC9, 0x129, 0x1ECB},
    {0x6F, 0xF3, 0xF2, 0x1ECF, 0xF5, 0x1ECD},       {0xF4, 0x1ED1, 0x1ED3, 0x1ED5, 0x1ED7, 0x1ED9},
    {0x1A1, 0x1EDB, 0x1EDD, 0x1EDF, 0x1EE1, 0x1EE3}, {0x75, 0xFA, 0xF9, 0x1EE7, 0x169, 0x1EE5},
    {0x1B0, 0x1EE9, 0x1EEB, 0x1EED, 0x1EEF, 0x1EF1}, {0x79, 0xFD, 0x1EF3, 0x1EF7, 0x1EF9, 0x1EF5},
};

static int isv(char b) { return b && strchr("aeiouy", b); }

static int vidx(char b, int mod)
{
    switch (b) {
    case 'a': return mod == M_BREVE ? 1 : mod == M_CIRC ? 2 : 0;
    case 'e': return mod == M_CIRC ? 4 : 3;
    case 'i': return 5;
    case 'o': return mod == M_CIRC ? 7 : mod == M_HORN ? 8 : 6;
    case 'u': return mod == M_HORN ? 10 : 9;
    default:  return 11;
    }
}

static uint32_t upper(uint32_t c)
{
    if (c < 0x80) return c >= 'a' && c <= 'z' ? c - 32 : c;
    if (c <= 0xFE) return c - 32;
    return c - 1;   /* ă ĩ ũ ơ ư đ and U+1EA0..1EF9: upper case is the code point below */
}

static int in(const char *s, const char *const *set)
{
    for (; *set; set++) if (!strcmp(s, *set)) return 1;
    return 0;
}

/* Splits the word into initial consonant, vowel cluster [vs, ve) and final
 * consonant. Returns 0 when it cannot be a Vietnamese syllable. */
static int parse(const struct vnime *v, int *vs, int *ve)
{
    static const char *const ini[] = { "", "b", "c", "ch", "d", "D", "g", "gh", "h", "k", "kh", "l", "m", "n",
        "ng", "ngh", "nh", "p", "ph", "q", "r", "s", "t", "th", "tr", "v", "x", NULL };
    static const char *const fin[] = { "", "c", "ch", "m", "n", "ng", "nh", "p", "t", NULL };
    char s[8];
    int n = v->n, i = 0, k = 0;
    while (i < n && !isv(v->l[i].b)) {
        if (k > 2) return 0;
        s[k++] = v->l[i].mod == M_DSTROKE ? 'D' : v->l[i].b;
        i++;
    }
    s[k] = 0;
    if (!in(s, ini)) return 0;
    /* "qu" and "gi" before another vowel: the u / i belongs to the initial */
    if (i + 1 < n && isv(v->l[i + 1].b) &&
        ((!strcmp(s, "q") && v->l[i].b == 'u') || (!strcmp(s, "g") && v->l[i].b == 'i'))) i++;
    else if (!strcmp(s, "q") && i < n && v->l[i].b != 'u') return 0;
    *vs = i;
    while (i < n && isv(v->l[i].b)) i++;
    *ve = i;
    if (*ve - *vs > 3) return 0;
    for (k = 0; i < n; i++) {
        if (isv(v->l[i].b) || k > 1) return 0;
        s[k++] = v->l[i].b;
    }
    s[k] = 0;
    return in(s, fin);
}

static int tone_pos(const struct vnime *v)
{
    int vs, ve, i;
    if (!v->tone) return -1;
    if (!parse(v, &vs, &ve) || vs == ve) {      /* not a syllable any more: first vowel run */
        for (vs = 0; vs < v->n && !isv(v->l[vs].b); vs++) {}
        for (ve = vs; ve < v->n && isv(v->l[ve].b); ve++) {}
        if (vs == ve) return -1;
    }
    for (i = ve - 1; i >= vs; i--)
        if (v->l[i].mod) return i;              /* ê ơ ư ...; ươ takes it on ơ */
    if (ve - vs == 1) return vs;
    if (ve - vs == 2) return ve < v->n ? vs + 1 : vs;
    return vs + 1;
}

static int render(const struct vnime *v, uint32_t *o)
{
    int tp = tone_pos(v);
    for (int i = 0; i < v->n; i++) {
        char b = v->l[i].b;
        uint32_t c = isv(b) ? vtab[vidx(b, v->l[i].mod)][i == tp ? v->tone : 0]
                   : v->l[i].mod == M_DSTROKE ? 0x111 : (uint32_t)(unsigned char)b;
        o[i] = v->l[i].up ? upper(c) : c;
    }
    return v->n;
}

static void append(struct vnime *v, char b, int mod, int up)
{
    if (v->n >= VN_MAX) return;
    v->l[v->n].b = b; v->l[v->n].mod = mod; v->l[v->n].up = up; v->l[v->n].syn = 0;
    v->n++;
}

/* pressing the same modifier twice: drop the mark and type the key itself */
static int undo(struct vnime *v, char key, int up)
{
    append(v, key, 0, up);
    v->raw = 1;
    return 1;
}

static int set_tone(struct vnime *v, int t, char key, int up)
{
    int vs, ve;
    if (!parse(v, &vs, &ve) || vs == ve) return 0;
    if (!t) {
        if (!v->tone) return 0;
        v->tone = 0;
        return 1;
    }
    if (v->tone == t) { v->tone = 0; return undo(v, key, up); }
    v->tone = t;
    return 1;
}

/* â ê ô; which = 0 for any of a e o (VNI 6) */
static int circ(struct vnime *v, char which, char key, int up)
{
    int vs, ve;
    if (!parse(v, &vs, &ve)) return 0;
    for (int i = ve - 1; i >= vs; i--) {
        char b = v->l[i].b;
        if (which ? b != which : !strchr("aeo", b)) continue;
        if (v->l[i].mod == M_CIRC) { v->l[i].mod = 0; return undo(v, key, up); }
        v->l[i].mod = M_CIRC;
        return 1;
    }
    return 0;
}

/* kind 'w': Telex w (ă ơ ư, ươ, lone w = ư); 7: VNI horn; 8: VNI breve */
static int hook(struct vnime *v, int kind, char key, int up)
{
    int vs, ve;
    if (!parse(v, &vs, &ve)) return 0;
    if (kind != 8)
        for (int i = vs; i + 1 < ve; i++)
            if (v->l[i].b == 'u' && v->l[i + 1].b == 'o') {
                if (v->l[i].mod == M_HORN && v->l[i + 1].mod == M_HORN) {
                    v->l[i].mod = v->l[i + 1].mod = 0;
                    return undo(v, key, up);
                }
                v->l[i].mod = v->l[i + 1].mod = M_HORN;
                return 1;
            }
    for (int i = ve - 1; i >= vs; i--) {
        char b = v->l[i].b;
        int want = b == 'a' ? (kind == 7 ? 0 : M_BREVE) : (b == 'o' || b == 'u') ? (kind == 8 ? 0 : M_HORN) : 0;
        if (!want) continue;
        if (v->l[i].mod == want) {
            if (v->l[i].syn) {      /* "ww": the ư came from a w, so it becomes that w */
                up = v->l[i].up;
                memmove(&v->l[i], &v->l[i + 1], (v->n - i - 1) * sizeof v->l[0]);
                v->n--;
            } else v->l[i].mod = 0;
            return undo(v, key, up);
        }
        v->l[i].mod = want;
        return 1;
    }
    if (kind == 'w' && vs == ve && v->n < VN_MAX) { append(v, 'u', M_HORN, up); v->l[v->n - 1].syn = 1; return 1; }
    return 0;
}

static int dstroke(struct vnime *v, char key, int up)
{
    int vs, ve;
    if (!v->n || v->l[0].b != 'd') return 0;
    if (v->l[0].mod == M_DSTROKE) { v->l[0].mod = 0; return undo(v, key, up); }
    v->l[0].mod = M_DSTROKE;
    if (parse(v, &vs, &ve)) return 1;
    v->l[0].mod = 0;
    return 0;
}

static int telex(struct vnime *v, char c, int up)
{
    const char *t = strchr("sfrxj", c);
    if (t) return set_tone(v, (int)(t - "sfrxj") + 1, c, up);
    switch (c) {
    case 'z': return set_tone(v, 0, c, up);
    case 'a': case 'e': case 'o': return circ(v, c, c, up);
    case 'w': return hook(v, 'w', c, up);
    case 'd': return dstroke(v, c, up);
    }
    return 0;
}

static int vni(struct vnime *v, int d)
{
    char key = '0' + d;
    if (v->raw || !v->n) return 0;
    switch (d) {
    case 6: return circ(v, 0, key, 0);
    case 7: case 8: return hook(v, d, key, 0);
    case 9: return dstroke(v, key, 0);
    default: return set_tone(v, d, key, 0);    /* 1 sắc 2 huyền 3 hỏi 4 ngã 5 nặng, 0 none */
    }
}

static int utf8(uint32_t c, char *o)
{
    if (c < 0x80) { o[0] = c; return 1; }
    if (c < 0x800) { o[0] = 0xC0 | c >> 6; o[1] = 0x80 | (c & 0x3F); return 2; }
    o[0] = 0xE0 | c >> 12; o[1] = 0x80 | (c >> 6 & 0x3F); o[2] = 0x80 | (c & 0x3F);
    return 3;
}

/* A word that stopped being Vietnamese ("work" -> ửok) goes back to the keys
 * as typed, and stays raw until the word ends. */
static void restore(struct vnime *v, uint32_t ch)
{
    int vs, ve, marked = v->tone;
    if (v->nkeys < 0) return;
    if (v->nkeys < VN_MAX) v->keys[v->nkeys++] = (char)ch;
    else { v->nkeys = -1; return; }
    if (v->raw) return;
    for (int i = 0; i < v->n; i++) marked |= v->l[i].mod;
    if (!marked || parse(v, &vs, &ve)) return;
    v->n = v->tone = 0;
    for (int i = 0; i < v->nkeys; i++) {
        char k = v->keys[i];
        int up = k >= 'A' && k <= 'Z';
        append(v, up ? k + 32 : k, 0, up);
    }
    v->raw = 1;
}

void vn_reset(struct vnime *v)
{
    v->n = v->tone = v->raw = v->nshown = v->nkeys = 0;
}

void vn_init(struct vnime *v, int method)
{
    memset(v, 0, sizeof *v);
    v->method = method;
}

int vn_key(struct vnime *v, uint32_t ch, int *bs, char *out, int cap)
{
    int on = v->nshown, extra = 0;
    if (ch == 127 || ch == 8) {
        if (!v->n) return 0;
        v->n--;
        on--;           /* the app erases that character itself */
        extra = 1;
        int vs, ve, hasv = 0;
        for (int i = 0; i < v->n; i++) hasv |= isv(v->l[i].b);
        if (!hasv) v->tone = 0;
        if (!v->n || (parse(v, &vs, &ve) && !v->tone)) v->raw = 0;
        v->nkeys = 0;                   /* keys no longer match the word: rebuild from letters */
        for (int i = 0; i < v->n; i++) v->keys[v->nkeys++] = v->l[i].up ? v->l[i].b - 32 : v->l[i].b;
        if (hasv && (v->tone || v->raw)) v->nkeys = -1;
    } else if (v->method == VN_VNI && ch >= '0' && ch <= '9') {
        if (!vni(v, ch - '0')) { vn_reset(v); return 0; }
        restore(v, ch);
    } else {
        int up = ch >= 'A' && ch <= 'Z';
        char c = up ? ch + 32 : (char)ch;
        if (ch > 'z' || c < 'a' || c > 'z' || v->n >= VN_MAX) { vn_reset(v); return 0; }
        if (v->raw || v->method != VN_TELEX || !telex(v, c, up)) append(v, c, 0, up);
        restore(v, ch);
    }
    uint32_t now[VN_MAX];
    int nn = render(v, now), p = 0, len = 0;
    while (p < on && p < nn && v->shown[p] == now[p]) p++;
    *bs = extra + on - p;
    for (int i = p; i < nn && len + 4 < cap; i++) len += utf8(now[i], out + len);
    out[len] = 0;
    memcpy(v->shown, now, sizeof now);
    v->nshown = nn;
    return 1;
}

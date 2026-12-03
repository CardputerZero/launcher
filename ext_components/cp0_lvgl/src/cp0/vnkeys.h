/* vnkeys - how vnimed hands text to applications through key events.
 *
 * Key codes have no "ồ", so a character is sent as VNK_MARK followed by two
 * digit keys (base 32, high digit first): one input frame of six key events.
 * The digits number U+0000..U+01FF and U+1E00..U+1EFF (Latin letters with
 * Vietnamese marks), 768 characters in all. Plain ASCII letters still arrive
 * as ordinary keys. The input method state is announced with VNK_OFF /
 * VNK_TELEX / VNK_VNI presses and kept in VNK_STATE_FILE ("off", "telex",
 * "vni").
 *
 * The codes are unassigned in linux/input-event-codes.h and lie where libinput
 * still reports them as keyboard keys (KEY_ALS_TOGGLE..BTN_TRIGGER_HAPPY).
 * Few events per character matter: an evdev client buffer holds 64 events.
 */
#ifndef VNKEYS_H
#define VNKEYS_H

#define VNK_MARK  0x233
#define VNK_OFF   0x234
#define VNK_TELEX 0x235
#define VNK_VNI   0x236
#define VNK_STATE_FILE "/run/vnimed.state"
#define VNK_DEV_NAME "vnimed"   /* substring of the virtual keyboard's name */

static const unsigned short vnk_digits[32] = {
    0x237, 0x238, 0x239, 0x23a, 0x23b, 0x23c, 0x23d, 0x23e, 0x23f,
    0x254, 0x255, 0x256, 0x257, 0x258, 0x259, 0x25a, 0x25b, 0x25c, 0x25d, 0x25e, 0x25f,
    0x28a, 0x28b, 0x28c, 0x28d, 0x28e, 0x28f,
    0x2ae, 0x2af, 0x2b6, 0x2b7, 0x2be,
};

static inline int vnk_digit(unsigned code)
{
    for (int i = 0; i < 32; i++) if (vnk_digits[i] == code) return i;
    return -1;
}
static inline int vnk_code(unsigned code)
{
    return (code >= VNK_MARK && code <= VNK_VNI) || vnk_digit(code) >= 0;
}
/* character <-> number sent; -1 when the character cannot be sent */
static inline int vnk_index(unsigned cp)
{
    if (cp < 0x200) return (int)cp;
    if (cp >= 0x1E00 && cp < 0x1F00) return (int)(cp - 0x1E00 + 0x200);
    return -1;
}
static inline unsigned vnk_char(unsigned idx) { return idx < 0x200 ? idx : idx - 0x200 + 0x1E00; }

/* Decoder for applications: feed every key press code; returns
 * 0 nothing yet, 1 a character in *cp, 2 a state change in *cp (VNK_OFF..VNK_VNI). */
struct vnk_dec { int n; unsigned v; };
static inline int vnk_feed(struct vnk_dec *d, unsigned code, unsigned *cp)
{
    int v = vnk_digit(code);
    if (code == VNK_MARK) { d->n = 1; d->v = 0; return 0; }
    if (v >= 0) {
        if (!d->n) return 0;
        d->v = d->v << 5 | (unsigned)v;
        if (++d->n < 3) return 0;
        d->n = 0;
        *cp = vnk_char(d->v);
        return 1;
    }
    if (code >= VNK_OFF && code <= VNK_VNI) { d->n = 0; *cp = code; return 2; }
    return 0;
}

#endif

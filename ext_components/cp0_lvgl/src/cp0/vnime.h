/* vnime - tiny Vietnamese input engine (Telex + VNI), no dependencies.
 *
 * Feed it every key the user types. For letters (and VNI digits) it returns
 * an edit: erase `bs` characters before the cursor, then insert `out` (UTF-8).
 * Any other key ends the word: call vn_reset() and send the key as usual.
 *
 *     struct vnime v; vn_init(&v, VN_TELEX);
 *     int bs; char out[64];
 *     if (vn_key(&v, ch, &bs, out, sizeof out)) { erase bs chars; type out; }
 *     else { vn_reset(&v); type ch normally; }
 *
 * Backspace (127 or 8) is handled too while a word is being composed: the
 * returned bs already includes the character the user wanted to delete.
 */
#ifndef VNIME_H
#define VNIME_H
#include <stdint.h>

enum { VN_TELEX = 1, VN_VNI = 2 };
#define VN_MAX 16

struct vnime {
    int method;
    int n, tone, raw;           /* tone 0..5: none sắc huyền hỏi ngã nặng */
    struct { char b; uint8_t mod, up, syn; } l[VN_MAX];   /* mod: 0, 1 ^, 2 breve, 3 horn, 4 đ; syn: ư made from a lone w */
    uint32_t shown[VN_MAX];     /* what is on screen for the current word */
    int nshown;
    char keys[VN_MAX]; int nkeys;   /* keys typed for this word, to restore non-Vietnamese words */
};

void vn_init(struct vnime *v, int method);
void vn_reset(struct vnime *v);
/* 1: apply the edit (bs, out); 0: not handled, word was reset, send ch as is */
int vn_key(struct vnime *v, uint32_t ch, int *bs, char *out, int cap);

#endif

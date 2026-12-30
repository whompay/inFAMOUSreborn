/* Included by main_native.cpp only, before main_scene.h. Walks along linked lists wait for the memory at every step: where the next one lies is only known once this one is here.
 * So the order of the last walk is remembered, and what came next then is asked for ahead of time. These are hints and nothing else: every walk still follows the real list, and an old
 * or wrong hint only costs a fetch (2026-12-29, second pass over the handwritten functions). */
PORT_LOCAL_NS {
inline void tr_pre(uint32_t a) { TR_PRE(a); }
/* the parts of a body (+80 first, +94 next; the ball +80 and the link lie in one line): a row for each body with more than two */
enum { TR_ROWS = 128, TR_LEN = 320, TR_FAR = 8 };
alignas(64) uint32_t s_trail[TR_ROWS][TR_LEN], s_bodies[4096], s_things[2048];
struct Trail {
    const uint32_t key; uint32_t i = 0; uint32_t* t = nullptr;
    explicit Trail(uint32_t body) : key(body) {}
    inline void at(uint32_t p)
    {
        const uint32_t k = i++; if (k < 2 || k >= TR_LEN - TR_FAR) return;
        if (!t) { t = s_trail[key * 0x9E3779B1u >> 25]; for (uint32_t j = 3; j < 2 + TR_FAR; j++) tr_pre(t[j] + 0x80); }
        tr_pre(t[k + TR_FAR] + 0x80); if (t[k] != p) t[k] = p;
    }
};
/* the bodies of a world (+0 box, +80 first part, +88 next) */
struct Bodies { uint32_t i = 0; inline void at(uint32_t b) { const uint32_t k = i++; if (k >= 4096 - 6) return; const uint32_t h = s_bodies[k + 6]; tr_pre(h); tr_pre(h + 0x80); if (s_bodies[k] != b) s_bodies[k] = b; } };
/* where the group of a view's list with these four words was the last time */
struct GroupHint { uint32_t h, e, g, pad; }; alignas(64) GroupHint s_groups[1024];
inline GroupHint& tr_group(uint32_t P, uint32_t h) { GroupHint& H = s_groups[(h ^ P) * 0x9E3779B1u >> 22]; if (H.h == h) { tr_pre(H.e); tr_pre(H.g + 0x10); tr_pre(H.g + 0x50); } return H; }
}

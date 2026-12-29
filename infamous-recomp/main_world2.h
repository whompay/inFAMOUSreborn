/* Included by main_native.cpp only, after main_world.h: the second half of the world update by hand: contacts of moving bodies (002B4088 and below) and the loop over the running effects (0021D4B0 and below). */
void func_002AF470(ppu_context*); void func_002ADFE8(ppu_context*); void func_002AF2F8_nat(ppu_context*); void func_002B2A38(ppu_context*); void func_002B25D0(ppu_context*); void func_003855F8(ppu_context*); void func_002ABC30(ppu_context*); void func_0035A788(ppu_context*);
void func_004A7BA0(ppu_context*); void func_002037E8(ppu_context*); void func_002B3418(ppu_context*); void func_002B3DB8(ppu_context*); void func_002B4088(ppu_context*); void func_0021C9F0(ppu_context*); void func_0018A148(ppu_context*); void func_0021D4B0(ppu_context*);
void func_0049ACD8(ppu_context*); void func_004833D0(ppu_context*); void func_003576C8(ppu_context*); void func_004ACCB8(ppu_context*); void func_00219908(ppu_context*); void func_0021AFC8(ppu_context*); void func_00189A08(ppu_context*);
void w_touch(ppu_context* c);   /* 002B3418, new or old, as the switch says */
PORT_LOCAL_NS {
/* ---- the lists of running things: {data, count}; a thing knows its place in the list (+8); empty places are closed up while walking (00189A08) ---- */
struct WWalk { uint32_t rd, wr, list; };
inline uint32_t w_next(ppu_context* c, WWalk& k)
{
    for (; (int32_t)rd32(k.list + 4) > (int32_t)k.rd; k.rd++) {
        const uint32_t d = rd32(k.list), e = rd32(d + k.rd * 4); if (!e) continue;
        if (k.rd != k.wr) { wk_w32(e + 8, k.wr); wk_w32(d + k.wr * 4, e); }
        k.rd++; k.wr++; return e;
    }
    c->gpr[3] = k.list; c->gpr[4] = (uint64_t)(int64_t)(int32_t)k.wr; func_0049ACD8(c); drain(c); return 0;
}
/* 00189A08 itself: {next to read, next to write, list} at r3; the things after this one are on their way into the cache by the time they are asked for */
static void n_189A08(ppu_context* c)
{
    const uint32_t it = (uint32_t)c->gpr[3]; WWalk k = { rd32(it), rd32(it + 4), rd32(it + 8) }; const uint32_t was = k.rd, e = w_next(c, k); if (k.rd != was) vm_write32(it, k.rd); if (e) vm_write32(it + 4, k.wr); c->gpr[3] = e; if (!e) return;
    const uint32_t d = rd32(k.list); if ((int32_t)rd32(k.list + 4) > (int32_t)k.rd + 1) { const uint32_t a = rd32(d + k.rd * 4 + 4), b = rd32(d + k.rd * 4); if (a) w_pre(a - 0x14); if (b) { w_pre(b + 0x2C); w_pre(b + 0x6C); w_pre(b + 0xA0); } }
}

/* ---- an effect o: +14 what it is (+110 how far it is seen, +12C, +13A), +100 its place in the list of silent ones, +150 where, +170 its parts, +178 what it hangs on, +1A4 state, +1AC.. switches, +1B0 something alive ---- */
inline V w_where(ppu_context* c, uint32_t b, uint32_t o)   /* 0021D210 */
{
    const V at = ldg(o + 0x150); if (rd8(o + 0x1AC)) return at;
    V m[4]; const uint32_t h = rd32(o + 0x178); uint32_t from;
    if (!h) { if (!rd8(o + 0x1AE)) return at; from = o + 0xB0; }
    else { const int32_t t = (int32_t)k_type(c, h); if (t > 3 && t <= 0x68) from = rd32(h + 0xF8) + (rd32(o + 0x17C) + 1) * 64; else { from = b + 0xA0; c->gpr[3] = from; c->gpr[4] = h; func_003576C8(c); drain(c); } }
    for (uint32_t i = 0; i < 4; i++) m[i] = ldg(from + 16 * i);
    return jpoint(m, at);
}
inline bool w_too_far(ppu_context* c, uint32_t b, uint32_t o, V eye)   /* 0021D3F8 */
{
    const uint32_t p = rd32(o + 0x14); if (rd32(p + 0x12C) != 1) return false;
    const float d = jlen2(_mm_sub_ps(w_where(c, b, o), eye)), r = rdf(p + 0x114); return d >= r * r + 0.0f;
}
inline void w_parts(ppu_context* c, uint32_t o, uint32_t slot) { for (uint32_t e = rd32(o + 0x170); e; e = rd32(e + 0x68)) c_vcall(c, e, slot); }
inline void w_still(ppu_context* c, uint32_t o) { if (rd8(o + 0x1B0)) w_parts(c, o, 0x30); }   /* 00219610 */
inline void w_run(ppu_context* c, uint32_t b, uint32_t o, uint32_t R)   /* 0021B068: one step of every part of an effect; b +70 is free */
{
    const uint32_t st = rd32(o + 0x1A4), L = o + 0x170, head = rd32(R - 0x8000), node = b + 0x74; uint32_t how = !st ? 3 : st != 2 ? 1 : 0; if (rd8(o + 0x1AC) && !rd8(o + 0x1AD)) how &= ~1u;
    vm_write32(node, L); vm_write32(node + 4, rd32(head)); wk_w32(head, node); uint32_t alive = 0, any = 0;   /* who takes a part away corrects the walks that are under way */
    for (;;) {
        const uint32_t e = rd32(rd32(node)); vm_write32(node, e + 0x68); if (!e) break;
        w_pre(rd32(e + 0x68)); c->gpr[4] = how; c->gpr[5] = b + 0x70; c->gpr[6] = b + 0x71; c_vcall(c, e, 0x14); const uint32_t live = rd8(b + 0x70); if (!any) any = live ? 1 : rd8(b + 0x71); if (!alive) alive = live;
    }
    if (rd32(head) == node) wk_w32(head, rd32(node + 4)); else { c->gpr[3] = node; func_004ACCB8(c); drain(c); }
    const uint32_t now = rd32(o + 0x1A4); wk_w8(o + 0x1B0, alive); if (now == 1) wk_w32(o + 0x1A4, 2);
    if (!any) { c->gpr[3] = o; func_00219908(c); drain(c); }
    if (!rd32(L)) { c->gpr[3] = o; func_0021AFC8(c); drain(c); }
}
static void n_21D4B0(ppu_context* c)
{
    const uint32_t o = (uint32_t)c->gpr[3], R = rd32((uint32_t)c->gpr[2] - 0x7C90), A = o + 0x30; JFrame f(c, 0x100), g(c, 0xE0); const uint32_t b = g.b; func_0021C9F0(c); drain(c);
    const float dt = rdf(rd32(R - 0x7FA8) + 8); WWalk k = { 0, 0, A + 0x24 };
    if (!(dt > rdf(R - 0x7FC8))) { for (uint32_t i = 0; i < 3; i++) { k = { 0, 0, A + 0x24 + i * 0x10 }; while (const uint32_t e = w_next(c, k)) w_still(c, e - 0x110); } return; }
    const uint32_t W = rd32(R - 0x7FE0) + 0x10000, cam = rd32(W - 0x4844); const V eye = cam ? ldg(cam + 0xA0) : _mm_setzero_ps(); c->gpr[3] = A; stvr(c, 2, eye); func_0018A148(c); drain(c);
    const auto ahead = [&](const WWalk& w) {   /* the next two: this one takes about as long as their way from memory */
        const uint32_t n = rd32(w.list + 4), d = rd32(w.list); if ((int32_t)n <= (int32_t)w.rd) return;
        const uint32_t e = rd32(d + w.rd * 4), q = (int32_t)n > (int32_t)w.rd + 1 ? rd32(d + w.rd * 4 + 4) : 0; if (e) { w_pre(e + 0x40); w_pre(rd32(e - 0x110 + 0x170)); w_pre(rd32(e - 0x110 + 0x170) + 0x40); } if (q) { w_pre(q - 0x110); w_pre(q - 0x10); w_pre(q + 0x60); w_pre(q + 0x9C); } };
    const auto quiet = [&](uint32_t q) {   /* q goes onto the list of silent ones */
        const uint32_t T = rd32(R - 0x7F1C), n = rd32(T - 0x4824); wk_w32(q + 4, n); c->gpr[3] = rd32(R - 0x7F20); c->gpr[4] = (uint64_t)(int64_t)(int32_t)(n + 1); func_004833D0(c); drain(c);
        const uint32_t m = rd32(T - 0x4824), d = rd32(T - 0x4828); wk_w32(T - 0x4824, m + 1); wk_w32(d + m * 4, q); };
    const auto loud = [&](uint32_t q) { const uint32_t i = rd32(q + 4), d = rd32(W - 0x4828); wk_w32(q + 4, 0xFFFFFFFFu); wk_w32(d + i * 4, 0); };
    while (const uint32_t e = w_next(c, k)) { ahead(k); const uint32_t q = e - 0x10; if ((int32_t)rd32(q + 4) < 0) quiet(q); w_run(c, b, e - 0x110, R); }   /* the original also measures how far away it is, for nothing */
    k = { 0, 0, A + 0x34 };
    while (const uint32_t e = w_next(c, k)) {
        ahead(k); const uint32_t s = e - 0x110, q = e - 0x10; if ((int32_t)rd32(q + 4) >= 0) loud(q);
        if (rd8(rd32(s + 0x14) + 0x13A)) { w_parts(c, s, 0x2C); wk_w8(s + 0x1B0, 0); }
        if (rd8(s + 0x1B0)) { w_still(c, s); continue; }
        const uint32_t i = rd32(e + 8), d = rd32(A + 0x34); wk_w32(e + 8, 0xFFFFFFFFu); wk_w32(d + i * 4, 0);   /* 00189900 */
    }
    k = { 0, 0, A + 0x44 };
    while (const uint32_t e = w_next(c, k)) {
        ahead(k); const uint32_t s = e - 0x110, q = e - 0x10; const bool away = w_too_far(c, b, s, eye), on = (int32_t)rd32(q + 4) >= 0;
        if (away) { if (on) loud(q); w_still(c, s); } else { if (!on) quiet(q); w_run(c, b, s, R); }
    }
}

/* ---- 002B3418: does a moving ball C {.., +2C, +30, +70 / +B0 middle now / before} touch one part? Its corners first, then its middle's way. Nearly always neither: only a touch goes to the original ---- */
static void n_2B3418(ppu_context* c)
{
    const uint32_t C = (uint32_t)c->gpr[3], part = (uint32_t)c->gpr[9];
    if (!(rd32(rd32(part + 0xA0) + 0x64) & 0x3F0000u)) {
        V p = ldg(C + 0xB0); const V q = ldg(C + 0x70);
        if (rd32(part + 0xA4) != rd32(part + 0xA8)) {   /* the part moves as well */
            alignas(16) const ppu_context was = *c; { JFrame f(c, 0x100); w_vec(f.b + 0x90, p); c->gpr[3] = part; c->gpr[4] = f.b + 0x90; func_002037E8(c); drain(c); p = ldg(f.b + 0x90); } *c = was;
        }
        float t[2]; if (!w_ball(w_seg(p, q), ldg(part + 0x80), t)) return;
    }
    func_002B3418(c); drain(c);
}
static void n_2B3DB8(ppu_context* c)
{
    const uint32_t me = (uint32_t)c->gpr[3], block = (uint32_t)c->gpr[4], list = (uint32_t)c->gpr[5], C = me + 0x950; if (!rd32(C)) return;
    const uint32_t mine = rd32(me + 0x14C), R = rd32((uint32_t)c->gpr[2] - 0x7BC4), m = pfilt(1, mine, rd32(block + 0xB8), rd32(block + 0xBC)); if (!m) return;
    uint32_t may = 0xFFFFFFFFu;   /* 002ADDE8 */
    if (!((int32_t)rd32(rd32(R - 0x7F70) + 4) < (int32_t)rd32(C + 0x28))) {
        const int32_t n = (int32_t)rd32(C + 4);
        if (n >= 0 && n <= 1) may = 0xFFFFFFFEu;
        else if (n == 2) { const uint32_t a = rd32(block + 0xA8); if ((int32_t)rd32(a + 0xA8) <= 0 && k_type(c, a) != 0x11) may = 0xFFFFFFFEu; }
    }
    if (!(m & may)) return;
    JFrame f(c, 0x200); const uint32_t st = f.b + 0x70, at = f.b + 0x80; vm_write32(st, list); vm_write32(st + 4, 0); vm_write32(st + 8, 0); vm_write32(st + 12, 0);
    c->gpr[3] = C; c->gpr[4] = me; c->gpr[5] = at; func_002B25D0(c); drain(c); const V k = _mm_blend_ps(_mm_setzero_ps(), _mm_set1_ps(rdf(rd32(R - 0x7E60))), 8);
    c->gpr[3] = f.b + 0x140; c->gpr[7] = at; stvr(c, 2, k); func_003855F8(c); drain(c); const V ball = ldg(f.b + 0x140);
    for (uint32_t p = rd32(block + 0x80); p; p = rd32(p + 0x94)) {
        w_pre(rd32(p + 0x94) + 0x80); const uint32_t fl = pfilt(1, mine, rd32(rd32(p + 0xA0) + 0x60), rd32(rd32(p + 0x9C) + 0x2C)) & may; if (!fl) continue;
        const uint32_t H = fl & 1 ? list : st + 4, first = rd32(list); vm_write32(st + 8, fl); vm_write32(st + 12, rd32(H));   /* 0035A298 */
        c->gpr[3] = C; c->gpr[4] = me; c->gpr[5] = at; c->gpr[9] = p; c->gpr[10] = H; stvr(c, 2, ball); w_touch(c);
        if (rd32(list) == first) { const V b = ldg(p + 0x80); const float r = w_lane(ball, 3) + w_lane(b, 3); if (r * r + 0.0f > jlen2(_mm_sub_ps(ball, b))) { c->gpr[3] = C; c->gpr[4] = me; c->gpr[5] = at; c->gpr[6] = p; c->gpr[7] = H; func_002ABC30(c); drain(c); } }
        if (rd32(st + 8) & 6 && rd32(st + 12) != rd32(H)) { c->gpr[3] = st; c->gpr[4] = H; c->gpr[5] = rd32(C); c->gpr[6] = p; func_0035A788(c); drain(c); }
    }
    if (rd32(st + 4)) { c->gpr[3] = st + 4; func_004A7BA0(c); drain(c); }
}
static void n_2B4088(ppu_context* c)   /* one pair of a moving body and something near it */
{
    const uint32_t me = (uint32_t)c->gpr[3], flag = (uint32_t)c->gpr[4], block = (uint32_t)c->gpr[5], list = (uint32_t)c->gpr[6], a = rd32(block + 0xA8), R = rd32((uint32_t)c->gpr[2] - 0x7BC4); JFrame f(c, 0xB0); const int32_t t = (int32_t)k_type(c, a);
    if (t == 0x13) { c->gpr[1] = f.sp; c->gpr[3] = me; c->gpr[4] = block; func_002AF470(c); drain(c); return; }
    if (!flag) return;
    const int32_t n = (int32_t)rd32(a + 0x150); const uint32_t first = rd32(list); c->gpr[3] = me; c->gpr[4] = block; c->gpr[5] = list;
    if (t > 6 && t <= 0xC) { func_002ADFE8(c); drain(c); } else if (n <= 4) { func_002AF2F8_nat(c); drain(c); }
    c->gpr[3] = me; c->gpr[4] = block; c->gpr[5] = list; n_2B3DB8(c);
    for (uint32_t p = rd32(list); p != first; p = rd32(p + 0xDC)) {
        const uint32_t other = rd32(p + (rd32(p + 0xC) == me ? 0x50 : 0) + 0xC); if ((int32_t)rd32(other + 0x150) > 5) continue;
        c->gpr[1] = f.sp; c->gpr[3] = me + 0x950; c->fpr[1] = rdf(R - 0x7F24); func_002B2A38(c); drain(c); return;
    }
}
}

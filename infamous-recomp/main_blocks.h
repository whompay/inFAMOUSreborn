/* More city blocks in full detail. BLOCK_SLOTS=<8..16>, default 8 = as the game has it (menu: Detailed City Blocks, works at once).
 * BLOCK_ROOM=<8..16>, default 16: how many there is memory for, 8 = nothing of all this, the game's own code.
 *
 * The city is made of 111 blocks. The game keeps the 8 nearest in full detail (about 180 m around Cole) and shows a flat stand-in for the
 * others. The 8 is a question of memory only: a table (group 4, "detail block") gives 8 compartments of 6.85 MB in main memory and 8 of
 * 7.34 MB in video memory, and the block manager has 8 slots to match. Nothing of the game's own memory is touched for more:
 *  - the extra compartments lie in areas nobody else uses: BL_MAIN and BL_VID, a part of the region the
 *    port keeps for thread stacks (256 MB, 1.4 used); as an offset from the start of video memory it stays below the 512 MB the game's code
 *    can express. A block never gets anything but a compartment of its own, so the extra ones cannot take room from the first eight;
 *    What lies in a pack and is drawn needs an RSX offset below 256 MB (the loader, 000A1D28 and others: a page above 0xFF = "not known", the shape is
 *    drawn from nowhere). The game's own area for packs {00925810, 00925814} takes the first 133 MB, our commands (main_cmds.h) 226 to 246; ours goes
 *    right behind the first one, 93 MB are free there. 00361FB0 must know the area too;
 *  - the slots are ordinary records, only more of them;
 *  - 0012FD88, the update of every frame, had three lists on its stack with room for eight; written by hand with room for BL_MAX.
 * If one of the areas cannot be had, everything stays at 8.
 *
 * The number in use can go down and up while the game runs (blocks_set, up to what there is room for): slots beyond it are emptied.
 *
 * Manager G = 0x8E4B60: +10 empty everything, +1C pause, +20 no search for the nearest, +24 level, +28 missions, +38 slots, +50 names always
 * wanted, +D0 name -> block, +100 blocks (0x40 each, +1C a second block that belongs to it).
 * Slot: +18 state (0 empty, 1 loading, 2 in the world, 3 leaving, 4 loaded, not in the world yet), +1C name (-1 none). Compartment: +0 next, +4 before,
 * +8 kind, +C fixed, +10 size, +14 address; per kind two lists {first, last} at loader + 10 + 18 * kind: +0 in use, +10 free. */
extern "C" { int ps3_gcm_map_own(uint32_t ea, uint32_t io, uint32_t size); void spu_vm_pages_committed(uint32_t addr, uint64_t size); int ps3_stacks_end_at(uint32_t ea); int blocks_set(int n); extern volatile int g_block_n; volatile int g_block_n = 8; int g_block_force; /* offline test */ }
void func_0012D118(ppu_context*); void func_0012D758(ppu_context*); void func_0012FB50(ppu_context*); void func_0012F7C0(ppu_context*); void func_0012F1F8(ppu_context*); void func_0012C3D0(ppu_context*); void func_002BFC00(ppu_context*);
void func_0012A9C8(ppu_context*); void func_0012EB80(ppu_context*); void func_0012C970(ppu_context*); void func_0012C528(ppu_context*); void func_0012A2C8(ppu_context*); void func_0012C460(ppu_context*); void func_0012D5C8(ppu_context*);
void func_00472AA0(ppu_context*); void func_0012A0E0(ppu_context*); void func_003624D0(ppu_context*); void func_0009F910(ppu_context*); void func_0012FD88(ppu_context*); void func_0012BD58(ppu_context*); void func_000A0350(ppu_context*);
PORT_LOCAL_NS {
constexpr int BL_GAME = 8, BL_MAX = 16;
constexpr uint32_t BL_MAIN = 0x70000000u, BL_VID = 0xD6000000u, BL_VID_END = 0xDE000000u;
int s_bl_room = BL_GAME;    /* how many there is memory for */
uint32_t s_bl_main = 0, s_bl_vid = 0;   /* sizes of our areas, 0 = not in use */
inline void block_vec(ppu_context* c, const __m128i& v) { memcpy(&c->vr[2], &v, 16); }
inline uint32_t gcall(ppu_context* c, void (*f)(ppu_context*), uint32_t lr, uint64_t a3, uint64_t a4 = 0, uint64_t a5 = 0) { c->gpr[3] = a3; c->gpr[4] = a4; c->gpr[5] = a5; pcall(c, f, lr); return (uint32_t)c->gpr[3]; }

int blocks_env(const char* k, int d) { const char* e = getenv(k); const int n = e && *e ? atoi(e) : d; return n < BL_GAME ? BL_GAME : n > BL_MAX ? BL_MAX : n; }
}
/* 000A0350: makes the compartments. Loader r3 */
void func_000A0350_nat(ppu_context* ctx)
{
    const uint32_t L = (uint32_t)ctx->gpr[3]; func_000A0350(ctx); drain(ctx);
    const int n = blocks_env("BLOCK_ROOM", BL_MAX); const char* e = getenv("BLOCK_OWN"); const bool all = e && *e == '1';   /* BLOCK_OWN=1 (test): the first eight in our areas as well */
    s_bl_room = BL_GAME; g_block_n = BL_GAME; if (n == BL_GAME && !all) return;
    const uint32_t T = rd32(rd32(PGM(0x78BFC0) - 0x7ED4) - 0x8000) + 4 * 0x34 + 0xC; uint32_t size[2], kind[2];
    for (int i = 0; i < 2; i++) { size[i] = rd32(T + 0x14 * i + 8); kind[i] = rd32(T + 0x14 * i + 0xC); if (rd32(T + 0x14 * i) != BL_GAME || kind[i] > 21 || kind[i] == 11 || !size[i] || size[i] > 0x800000) { fprintf(stderr, "[BLOCKS] not the table I know, %d blocks in detail\n", BL_GAME); return; } }
    const int m = kind[0] > 10 ? 0 : 1, extra = n - BL_GAME, own = all ? n : extra;   /* m: which of the two is main memory */
    const uint32_t bm = (size[m] * own + 0xFFFFFu) & ~0xFFFFFu, bv = size[!m] * own;
    const uint32_t R = rd32(rd32(PGM(0x78BFC0) - 0x7AB8) - 0x7FE4), lo = rd32(R), hi = rd32(R + 4), io = hi - lo;   /* 00925810 */
    if (kind[!m] > 10 || BL_VID + bv > BL_VID_END || lo < 0x40000000u || hi <= lo || (io & 0xFFFFFu) || io + bm > 0x10000000u || !ps3_stacks_end_at(BL_VID) || !ps3_gcm_map_own(BL_MAIN, io, bm)) { fprintf(stderr, "[BLOCKS] no room for %d more, %d blocks in detail\n", extra, BL_GAME); return; }
    s_bl_main = bm; s_bl_vid = bv; spu_vm_pages_committed(BL_MAIN, bm); spu_vm_pages_committed(BL_VID, bv);
    for (int i = 0; i < 2; i++) {
        uint32_t at = i == m ? BL_MAIN : BL_VID; const uint32_t F = L + 0x10 + 0x18 * kind[i] + 0x10;
        if (all) for (uint32_t c = rd32(F); c; c = rd32(c)) { vm_write32(c + 0x14, at); at += size[i]; }
        for (int k = 0; k < extra; k++, at += size[i]) {
            const uint32_t c = gcall(ctx, func_003624D0, PGM(0x000A0224), 0x1C);
            ctx->gpr[6] = at; ctx->gpr[5] = size[i]; ctx->gpr[4] = kind[i]; ctx->gpr[3] = c; pcall(ctx, func_0009F910, PGM(0x000A0244)); vm_base[c + 0xC] = 1;
            const uint32_t last = rd32(F + 4); vm_write32(c + 4, last); vm_write32(c, 0); vm_write32(last ? last : F, c); vm_write32(F + 4, c);   /* behind the others */
        }
    }
    s_bl_room = n; blocks_set(blocks_env("BLOCK_SLOTS", BL_GAME));
    fprintf(stderr, "[BLOCKS] room for %d blocks in detail (the game: %d): %u MB at 0x%X (offset 0x%X) and %u MB of video memory at 0x%X of our own%s\n", n, BL_GAME, bm >> 20, BL_MAIN, io, bv >> 20, BL_VID, all ? ", all of them there" : "");
}
/* 00361FD8 (delete) leaves alone what lies in the game's own area for loaded packs {00925810, 00925814}: those objects go with their pack. The same for our area */
void func_00456428(ppu_context*);
void func_00361FB0_run(ppu_context* ctx) { const uint32_t p = (uint32_t)ctx->gpr[3]; if (p - BL_MAIN < s_bl_main || p - BL_VID < s_bl_vid) return; func_00456428(ctx); }
/* 0012BD58: makes the slots */
void func_0012BD58_nat(ppu_context* ctx)
{
    const uint32_t G = (uint32_t)ctx->gpr[3], S = G + 0x38;
    if (s_bl_room > BL_GAME && !rd32(S)) { const uint32_t p = gcall(ctx, func_003624D0, PGM(0x0012BE10), 4 * s_bl_room); vm_write32(S, p); vm_write32(S + 0xC, s_bl_room); }
    ctx->gpr[3] = G; func_0012BD58(ctx); drain(ctx);
    while ((int)rd32(S + 4) < s_bl_room && rd32(S + 0xC) >= (uint32_t)s_bl_room) {
        const uint32_t s = gcall(ctx, func_003624D0, PGM(0x0012BDA8), 0x40); gcall(ctx, func_0012A0E0, PGM(0x0012BDB8), s);
        const uint32_t k = rd32(S + 4); vm_write32(S + 4, k + 1); vm_write32(rd32(S) + 4 * k, s);
    }
}
/* 0012FD88: every frame: which blocks are wanted, fetch what is missing (nearest first), let the farthest go for it */
void func_0012FD88_nat(ppu_context* ctx)
{
    const uint32_t G = (uint32_t)ctx->gpr[3], S = G + 0x38;
    if ((int)rd32(S + 4) <= BL_GAME && !g_block_force) { func_0012FD88(ctx); return; }   /* the game's own */
    const uint64_t sp = ctx->gpr[1], lr0 = ctx->lr; const uint32_t F = (uint32_t)sp - 0x400, OUT = F + 0x100, NEAR = F + 0x180, W = F + 0x200, E = F + 0x320, TMP = F + 0x74, env = rd32(PGM(0x78BFC0) - 0x7DE0);
    vm_write64(F, sp); ctx->gpr[1] = F; const int max_w = (E - W) / 4;
    int nw = 0; auto have = [&](uint32_t v) { for (int i = 0; i < nw; i++) if (rd32(W + 4 * i) == v) return true; return false; };
    auto want = [&](uint32_t v) { if (nw < max_w && !have(v)) vm_write32(W + 4 * nw++, v); };
    auto keep = [&](uint32_t name) { return (gcall(ctx, func_0012A9C8, PGM(0x0012FF84), G, name) & 0xFF) != 0; };
    auto slot = [&](int i) { return rd32(rd32(S) + 4 * i); };
    do {
        gcall(ctx, func_0012D118, PGM(0x0012FDF4), G);
        if (vm_base[G + 0x10]) { gcall(ctx, func_0012D758, PGM(0x0012FE08), G); break; }
        gcall(ctx, func_0012FB50, PGM(0x0012FE68), G); gcall(ctx, func_0012F7C0, PGM(0x0012FE70), G);
        if (!rd32(G + 0x24)) break;
        gcall(ctx, func_0012F1F8, PGM(0x0012FE88), G); gcall(ctx, func_0012C3D0, PGM(0x0012FF0C), G);
        gcall(ctx, func_002BFC00, PGM(0x0012FF14), rd32(env - 0x7F90)); __m128i pos; memcpy(&pos, &ctx->vr[2], 16);   /* where Cole is */
        const uint32_t mission = rd32(G + 0x2C) ? rd32(rd32(G + 0x28)) : 0; const int ns = (int)rd32(S + 4);
        for (int i = 0; i < ns; i++) { const uint32_t s = slot(i); if (rd32(s + 0x18) == 2 && keep(rd32(s + 0x1C))) gcall(ctx, func_0012EB80, PGM(0x0012FFA0), G, s, 1); }
        if (rd32(G + 0x1C)) break;
        const int lim = g_block_n < BL_GAME || (g_lab_sw & 512) ? BL_GAME : g_block_n > ns ? ns : g_block_n;

        for (int i = 0, n = (int)rd32(G + 0x54); i < n && nw < max_w; i++) vm_write32(W + 4 * nw++, rd32(rd32(G + 0x50) + 4 * i));
        for (int i = 0; i < ns; i++) { const uint32_t s = slot(i); if (rd32(s + 0x18) - 1u <= 1u) want(rd32(s + 0x1C)); }
        if (mission && !rd32(mission + 0x34)) for (int i = 0, n = (int8_t)vm_base[mission + 0x40]; i < n; i++) want(rd32(mission + 0x44 + 4 * i));
        if (!rd32(G + 0x20)) {
            block_vec(ctx, pos); ctx->gpr[3] = G; ctx->gpr[7] = lim; ctx->gpr[8] = NEAR; pcall(ctx, func_0012C970, PGM(0x001304E0));
            for (int i = 0, n = (int)ctx->gpr[3]; i < n; i++) want(rd32(NEAR + 4 * i));
        }
        for (int i = nw - 1; i >= 0; i--) {   /* blocks that belong to another one */
            vm_write32(TMP, rd32(W + 4 * i)); const uint32_t p = gcall(ctx, func_00472AA0, PGM(0x0013017C), G + 0xD0, TMP), k = p ? rd32(p) : ~0u;
            if (k < rd32(G + 0x104)) { const uint32_t v = rd32(rd32(G + 0x100) + 0x40 * k + 0x1C); if (v != ~0u) want(v); }
        }
        const int n = nw < lim ? nw : lim;
        auto sort = [&](uint32_t from, int cnt, uint32_t to, int keepn, uint32_t lr) { block_vec(ctx, pos); ctx->gpr[3] = G; ctx->gpr[7] = cnt; ctx->gpr[8] = from; ctx->gpr[9] = keepn; ctx->gpr[10] = to; pcall(ctx, func_0012C528, lr); };
        sort(W, nw, OUT, n, PGM(0x00130214));
        int ne = 0; for (int i = 0; i < ns; i++) { const uint32_t v = rd32(slot(i) + 0x1C); if (v != ~0u) vm_write32(E + 4 * ne++, v); }
        sort(E, ne, E, ne, PGM(0x00130290));

        if (lim < ns) for (int i = ne - 1; i >= 0; i--) {   /* fewer blocks were asked for than there are slots */
            const uint32_t v = rd32(E + 4 * i); bool in = false; for (int k = 0; k < n; k++) in |= rd32(OUT + 4 * k) == v; if (in) continue;
            const uint32_t s = gcall(ctx, func_0012A2C8, PGM(0x00130468), G, v); if (s) gcall(ctx, func_0012D5C8, PGM(0x00130478), G, s);
        }
        if (g_block_force == 2) { fprintf(stderr, "[BF] new: wanted %d, sorted", nw); for (int i = 0; i < n; i++) fprintf(stderr, " %X", rd32(OUT + 4 * i)); fprintf(stderr, " | near"); for (int i = 0; i < 8; i++) fprintf(stderr, " %X", rd32(NEAR + 4 * i)); fprintf(stderr, " | in slots %d:", ne); for (int i = 0; i < ne; i++) fprintf(stderr, " %X", rd32(E + 4 * i)); fprintf(stderr, "\n"); }
        for (int k = 0, left = ns; k < n; k++) {
            const uint32_t v = rd32(OUT + 4 * k), s = gcall(ctx, func_0012A2C8, PGM(0x001302D8), G, v);
            if (s) { if (rd32(s + 0x18) == 4 && !keep(v)) gcall(ctx, func_0012EB80, PGM(0x0013031C), G, s, 0); continue; }
            if (ne > --left) {   /* no slot left for it: the farthest one goes first, and this block has to wait until it is gone */
                const uint32_t far_s = gcall(ctx, func_0012A2C8, PGM(0x00130468), G, rd32(E + 4 * left));
                if (!(gcall(ctx, func_0012D5C8, PGM(0x00130478), G, far_s) & 0xFF)) break;
            }
            uint32_t e = 0; for (int i = 0; i < ns && !e; i++) if (rd32(slot(i) + 0x1C) == ~0u) e = slot(i);
            if (!e) break;
            vm_write32(TMP, v); const uint32_t p = gcall(ctx, func_00472AA0, PGM(0x00130400), G + 0xD0, TMP);
            block_vec(ctx, pos); gcall(ctx, func_0012C460, PGM(0x00130428), G, e, p ? (uint64_t)rd32(p) : ~0ull);
            const bool b = keep(v); gcall(ctx, func_0012EB80, PGM(0x00130444), G, e, b);
        }
    } while (0);
    ctx->gpr[1] = sp; ctx->lr = lr0;
}
/* how many blocks from now on: what there is room for at most. For the settings menu and tests */
extern "C" int blocks_set(int n) { n = n < BL_GAME ? BL_GAME : n > s_bl_room ? s_bl_room : n; g_block_n = n; return n; }
extern "C" int blocks_room(void) { return s_bl_room; }

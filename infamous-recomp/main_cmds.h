/* More room for a frame's drawing commands. CMDBUF_MB=<MB per frame>, default 10, 0 = the game's own room.
 *
 * The game has two command buffers of 5 MB, one per frame in flight (2.4 MB while a film waits to start: func_00116570). Main thread and
 * SPU jobs take pieces from the same place, the "next free" counter. When it passes the end, 00298288 gives out the last piece over and
 * over, and at the end of the frame 001167C4 finds the counter past the end, throws the frame away and sends an empty one. Nothing new is
 * shown until the view is lighter. At the PS3's detail distance this does not happen; LOD_CLASS_SCALE=3 gets there in a few places.
 * (Found by Drakfix in the Restrike fork; this is our own version of the cure.)
 *
 * Here the first piece of a frame moves the counter and its end into a larger area of ours, and the game's buffer keeps one JUMP to it:
 * the frame is still called at the game's address. Everybody reads counter and end from memory, so nobody else has to know.
 * Display object D: +64, +68 the two buffers, +70 the counter, +74 address -> RSX offset, +854 the command context
 * { +0 begin, +4 end, +8 current, +C callback, +10 -> counter, +14 end of the room, +18 bytes given out }.
 *
 * Tests: CMDBUF_GAME_KB=<KB> shortens the game's own room, CMDBUF_AB_MS=<ms> takes turns between the game's room and ours. */
extern "C" { int ps3_gcm_map_own(uint32_t ea, uint32_t io, uint32_t size); void ppu_register_function(uint64_t addr, void (*fn)(ppu_context*)); }
PORT_LOCAL_NS {
/* above everything sys_memory.c gives out and rsx_gfxset.h's pool, below the HLE heap. The place in the graphics range follows from the address
 * (one distance for everything the game calls), so this gap is all there is: 2 x 10 MB, or 2 x 15 with the lower start */
uint32_t CB_AREA = 0x4E800000u; constexpr uint32_t CB_AREA_END = 0x50000000u;
struct CmdRoom {
    int mb = 10, ab_ms = 0; uint32_t game_kb = 0;
    int state = 0;                                    /* 1 = our area is ready, -1 = not possible */
    int last = -1, arm = 0;                           /* buffer and room of the frame before */
    uint32_t base = 0, peak = 0;
    struct { unsigned frames, lost; uint32_t peak; double ms; unsigned timed; } n[2] = {};   /* 0 = the game's room, 1 = ours */
    long long said = 0, us = 0;
} s_cb;
int cb_env(const char* k, int d) { const char* e = getenv(k); return e && *e ? atoi(e) : d; }
void cb_open(uint32_t D)
{
    const uint32_t size = (uint32_t)s_cb.mb << 20, io = CB_AREA + rd32(D + 0x74);
    s_cb.state = -1;
    if (CB_AREA + 2 * size <= CB_AREA_END && !(io & 0xFFFFF) && io < 0x10000000u && io + 2 * size <= 0x10000000u && ps3_gcm_map_own(CB_AREA, io, 2 * size)) s_cb.state = 1;
    fprintf(stderr, s_cb.state > 0 ? "[CMDBUF] room for drawing commands: 2 x %d MB at 0x%X, offset 0x%X (the game's own: 2 x 5 MB)\n" : "[CMDBUF] 2 x %d MB at 0x%X, offset 0x%X not possible, the game's own room stays\n", s_cb.mb, CB_AREA, io);
}
void cb_frame(uint32_t c, uint32_t D)
{
    const uint32_t start = rd32(D + 0x70); const int k = start == rd32(D + 0x64) ? 0 : start == rd32(D + 0x68) ? 1 : -1;
    if (k < 0) return;
    /* the same buffer twice in a row: the frame before was thrown away */
    if (s_cb.last == k) { const unsigned l = ++s_cb.n[s_cb.arm].lost; if (l <= 10 || l % 500 == 0) fprintf(stderr, "[CMDBUF] frame thrown away: %s room was full (%u so far), %u KB wanted\n", s_cb.arm ? "our" : "the game's", l, s_cb.peak >> 10); }
    s_cb.last = k; s_cb.n[s_cb.arm].frames++; if (s_cb.peak > s_cb.n[s_cb.arm].peak) s_cb.n[s_cb.arm].peak = s_cb.peak;
    const long long us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(), now = us / 1000;
    static int before = -1;   /* frame time: only frames whose neighbour before had the same room */
    if (before == s_cb.arm && us - s_cb.us < 50000) { s_cb.n[s_cb.arm].ms += (us - s_cb.us) * 1e-3; s_cb.n[s_cb.arm].timed++; }
    before = s_cb.arm; s_cb.us = us;
    if (now - s_cb.said > 30000) { if (s_cb.said) for (int a = 0; a < 2; a++) if (s_cb.n[a].frames) fprintf(stderr, "[CMDBUF] %s room: %u frames, %u thrown away, most used %u KB, %.3f ms a frame\n", a ? "our" : "the game's", s_cb.n[a].frames, s_cb.n[a].lost, s_cb.n[a].peak >> 10, s_cb.n[a].timed ? s_cb.n[a].ms / s_cb.n[a].timed : 0.0); s_cb.said = now; }
    if (s_cb.game_kb && rd32(c + 0x14) - start > s_cb.game_kb << 10) vm_write32(c + 0x14, start + (s_cb.game_kb << 10));
    if (s_cb.mb && !s_cb.state) cb_open(D);
    s_cb.arm = s_cb.state > 0 && !(s_cb.ab_ms > 0 && (now / s_cb.ab_ms & 1)); s_cb.base = start; s_cb.peak = 0;
    if (!s_cb.arm) return;
    const uint32_t size = (uint32_t)s_cb.mb << 20, own = CB_AREA + (uint32_t)k * size;
    vm_write32(start, 0x20000000u | (own + rd32(D + 0x74)));   /* JUMP */
    vm_write32(c + 0x14, own + size); vm_write32(D + 0x70, own); s_cb.base = own;
}
/* 00298288, the context's callback: "this piece is full, give me the next" */
void cb_piece(ppu_context* ctx)
{
    const uint32_t c = (uint32_t)ctx->gpr[3], D = c - 0x854; const bool disp = rd32(c + 0x10) == D + 0x70;
    if (disp && !rd32(c)) cb_frame(c, D);
    func_00298288(ctx);
    if (disp) { const uint32_t used = rd32(D + 0x70) - s_cb.base; if (used > s_cb.peak && used < 0x2000000u) s_cb.peak = used; }
}
}
extern "C" void cmd_room_init(void)
{
    s_cb.mb = cb_env("CMDBUF_MB", cb_env("BLOCK_ROOM", 16) > 8 ? 15 : 10); s_cb.mb = s_cb.mb <= 0 ? 0 : s_cb.mb < 5 ? 5 : s_cb.mb > 15 ? 15 : s_cb.mb;   /* more blocks (main_blocks.h) = more to draw */
    if (s_cb.mb > 10) CB_AREA = 0x4E200000u;
    s_cb.game_kb = (uint32_t)cb_env("CMDBUF_GAME_KB", 0); s_cb.ab_ms = cb_env("CMDBUF_AB_MS", 0);
    ppu_register_function(PGM(0x298288), cb_piece);
}

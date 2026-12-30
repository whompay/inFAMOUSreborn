/* Included by main_native.cpp only: the big map moves at the same speed at every frame rate.
 *
 * The map's script keeps a speed "per frame" (4 % of the visible width, 3 % when zoomed in). It lets that speed grow and fade with the
 * real frame time, but then adds it to the map's position once per frame: right at the game's 30 fps, twice as fast at 60, four times
 * at 120. Both places (stick, and the map gliding to a place by itself) get the speed from this function and use the result
 * as it is, so the frame time belongs in here: speed of a 30 fps frame * (frame time * 30). The zoom goes by the frame time already.
 * No other script uses the function. MAP_SPEED=0 = as before. Hook: tools/call_hooks.py. */
void func_00391688_game(ppu_context*);
void func_00391688(ppu_context* ctx)   /* r4: +0 answer, +10 speed now, +20 speed wanted, +30 frame time, +40 limits */
{
    static const bool on = [] { const char* e = getenv("MAP_SPEED"); return !e || *e != '0'; }(); static float last = 1.f;
    const uint32_t a = (uint32_t)ctx->gpr[4]; float k = rdf(a + 0x30) * 30.f;
    if (!on || !(k > 0.f)) { func_00391688_game(ctx); return; }
    if (k > 2.f) k = 2.f;   /* a hitch: no jump */
    for (uint32_t i = 0; i < 16; i += 4) wf(a + 0x10 + i, rdf(a + 0x10 + i) / last);
    func_00391688_game(ctx); drain(ctx);
    for (uint32_t i = 0; i < 16; i += 4) wf(a + i, rdf(a + i) * k);
    last = k;
}

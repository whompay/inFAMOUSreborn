/* main_fade.h -- slow volume fades at high frame rates. Part of main_native.cpp.
 * Once a frame the game works out a sound's new volume and hands it to the sound's "set volume" method (r3 = the sound, f1 = volume,
 * three classes, reached through the class table only). The method does nothing when the volume is less than 0.001 away from the one of
 * the frame before (+94), and the caller stores the new one in +94 either way. The crater music fades in at 0.1 a second: from about
 * 100 frames a second on every step is too small, only slow frames get through, and the music stays silent or far too quiet.
 * Here the method sees an old volume that is far away whenever the volume changed at all, so every step arrives, as at 30 fps.
 * SOUND_FADE_FIX=0 = as before. */
extern "C" void ppu_register_function(uint64_t addr, void (*fn)(ppu_context*));
static void sound_vol(ppu_context* ctx, void (*fn)(ppu_context*))
{
    const uint32_t old_at = (uint32_t)ctx->gpr[3] + 0x94, old = rd32(old_at); const float now = (float)ctx->fpr[1]; float was; memcpy(&was, &old, 4);
    const float d = now - was;
    if (!(d != 0.0f && d > -0.002f && d < 0.002f)) { fn(ctx); return; }   /* no change, or a step the game sends anyway */
    wf(old_at, now + 1.0f); fn(ctx); drain(ctx); vm_write32(old_at, old);
}
static void sound_vol_a(ppu_context* ctx) { sound_vol(ctx, func_002887E0); }
static void sound_vol_b(ppu_context* ctx) { sound_vol(ctx, func_002896C0); }
static void sound_vol_c(ppu_context* ctx) { sound_vol(ctx, func_00289FB8); }
extern "C" void sound_fade_init(void)
{
    const char* e = getenv("SOUND_FADE_FIX"); if (e && *e == '0') return;
    ppu_register_function(PGM(0x2887E0), sound_vol_a); ppu_register_function(PGM(0x2896C0), sound_vol_b); ppu_register_function(PGM(0x289FB8), sound_vol_c);
}

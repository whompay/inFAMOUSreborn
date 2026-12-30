/* Which controller is in the player's hands, for the button icons (rsx_padicons.h). Included by cellPad.c (Windows, XInput).
 *
 * PlayStation, Switch and other pads come through SDL, which knows their type (pad_sdl3.c). Xbox pads come through XInput, which only
 * says "a pad": its extended query (xinput1_4.dll, entry 108, also used by SDL) gives the product number.
 *   Xbox 360: 045E:028E wired, 0291 / 0719 / 02A1 wireless receiver. Steam Input and DS4Windows show up as a wired 360 pad as well.
 *   Xbox Series: 045E:0B12 USB, 0B13 Bluetooth. Over USB, Windows may report every Xbox One / Series pad as 02FF: then the list
 *   of connected USB devices says whether it is a Series one.
 *   everything else (Xbox One, Elite, other makers): Xbox One.
 * DS4Windows and similar: the PlayStation pad is there twice, as itself and as a 360 pad. If both press the same buttons for a while,
 * the 360 one is only its mirror and the icons are those of the real pad. */
volatile int g_input_pad_kind = 0;   /* PAD_KIND_*, 0 = no controller seen yet */
static int s_xi_kind[4], s_xi_same[4], s_xi_act[4];

static int pad_kind_ids(unsigned vid, unsigned pid, int usb_series)
{
    if (vid == 0x045Eu) {
        if (pid == 0x028Eu || pid == 0x028Fu || pid == 0x0291u || pid == 0x0719u || pid == 0x02A0u || pid == 0x02A1u || pid == 0x02A9u) return PAD_KIND_X360;
        if (pid == 0x0B12u || pid == 0x0B13u) return PAD_KIND_XSER;
        if (pid == 0x02FFu && usb_series) return PAD_KIND_XSER;
    }
    return PAD_KIND_XONE;
}
static int pad_usb_has(const char* id)   /* a device like "VID_045E&PID_0B12" is connected */
{
    typedef DWORD (WINAPI *SizeFn)(ULONG*, const char*, ULONG); typedef DWORD (WINAPI *ListFn)(const char*, char*, ULONG, ULONG);
    HMODULE m = LoadLibraryExA("cfgmgr32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32); if (!m) return 0;
    SizeFn sz = (SizeFn)(void*)GetProcAddress(m, "CM_Get_Device_ID_List_SizeA"); ListFn ls = (ListFn)(void*)GetProcAddress(m, "CM_Get_Device_ID_ListA");
    ULONG n = 0; int hit = 0; const ULONG fl = 0x101u;   /* by enumerator, present only */
    if (sz && ls && sz(&n, "USB", fl) == 0 && n > 1 && n < (1u << 20)) {
        char* b = (char*)calloc(1, n + 2u);
        if (b && ls("USB", b, n, fl) == 0) for (const char* p = b; *p && !hit; p += strlen(p) + 1) hit = strstr(p, id) != NULL;
        free(b);
    }
    FreeLibrary(m); return hit;
}
static const char* pad_kind_name(int k)
{
    static const char* const n[] = { "unknown", "DualShock 3", "DualShock 4", "DualSense", "Xbox 360", "Xbox One", "Xbox Series", "Switch Pro" };
    return k >= 0 && k < 8 ? n[k] : n[0];
}
/* a pad has just appeared in this XInput slot */
static void pad_xi_new(int i)
{
    typedef struct { XINPUT_CAPABILITIES c; WORD vid, pid, ver, a; DWORD b; } CapsEx; typedef DWORD (WINAPI *CapsFn)(DWORD, DWORD, DWORD, CapsEx*);
    static CapsFn fn = NULL; static int looked = 0;
    if (!looked) { looked = 1; HMODULE m = GetModuleHandleA("xinput1_4.dll"); if (!m) m = LoadLibraryExA("xinput1_4.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32); if (m) fn = (CapsFn)(void*)GetProcAddress(m, (LPCSTR)108); }
    CapsEx c; memset(&c, 0, sizeof c); unsigned vid = 0, pid = 0;
    if (fn && fn(1, (DWORD)i, 0, &c) == ERROR_SUCCESS) { vid = c.vid; pid = c.pid; if (!pid && (c.c.Flags & 2u)) { vid = 0x045Eu; pid = 0x02A1u; } }   /* 2 = wireless: the 360 receiver gives no number */
    s_xi_kind[i] = pad_kind_ids(vid, pid, vid == 0x045Eu && pid == 0x02FFu && pad_usb_has("VID_045E&PID_0B12")); s_xi_same[i] = 0;
    static int n = 0; if (n < 20) { n++; printf("[cellPad] XInput pad %d: %04X:%04X -> %s icons\n", i, vid, pid, pad_kind_name(s_xi_kind[i])); fflush(stdout); }
}
static void pad_kind_set(int k)
{
    if (k <= 0 || k == g_input_pad_kind) return;
    g_input_pad_kind = k; static int n = 0; if (n < 40) { n++; printf("[cellPad] controller in use: %s\n", pad_kind_name(k)); fflush(stdout); }
}
/* once per poll. x: button masks of the XInput pads (con = connected, act = used now); s: the same for the SDL pads */
static void pad_kind_poll(const int* xcon, const int* xact, const u16* xb, const int* skind, const int* sact, const u16* sb, int ns)
{
    static int xwas[4]; int kind = 0, any = 0;
    for (int i = 0; i < 4; i++) {
        if (xcon[i] && !xwas[i]) pad_xi_new(i);
        xwas[i] = xcon[i]; if (!xcon[i]) continue;
        int k = s_xi_kind[i];
        if (k == PAD_KIND_X360) for (int j = 0; j < ns; j++) {
            if (xb[i] && xb[i] == sb[j] && s_xi_same[i] < 1000) s_xi_same[i]++;
            else if (xb[i] && sb[j] == 0 && s_xi_same[i] > 0 && s_xi_same[i] < 20) s_xi_same[i]--;
            if (s_xi_same[i] >= 20) { k = skind[j]; break; } }   /* ~0.1 s of the same buttons */
        if (ns == 0) s_xi_same[i] = 0;
        if (!any) any = k; if (xact[i] && !kind) kind = k;
    }
    for (int j = 0; j < ns; j++) { if (!any) any = skind[j]; if (sact[j]) kind = skind[j]; }   /* both at once: the pad that knows its name */
    if (kind) pad_kind_set(kind); else if (!g_input_pad_kind && any) pad_kind_set(any);
}

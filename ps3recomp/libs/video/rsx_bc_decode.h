/* One BC1/BC2/BC3 (DXT1/3/5) block -> 16 RGBA8 texels, row by row. Used for the textures D3D12 cannot create
 * block-compressed because their size is not a multiple of 4 (inFamous: 1x1 "solid colour" textures). */
#ifndef RSX_BC_DECODE_H
#define RSX_BC_DECODE_H
#include <stdint.h>
static void rsx_bc_block(const uint8_t* p, int bc /* 1, 2, 3 */, uint8_t out[16][4])
{
    const uint8_t* c = p + (bc == 1 ? 0 : 8);
    const uint32_t c0 = c[0] | (uint32_t)c[1] << 8, c1 = c[2] | (uint32_t)c[3] << 8;
    uint32_t ix = c[4] | (uint32_t)c[5] << 8 | (uint32_t)c[6] << 16 | (uint32_t)c[7] << 24;
    uint32_t k[4][4];
    for (int i = 0; i < 2; i++) {
        const uint32_t v = i ? c1 : c0, r = v >> 11, g = (v >> 5) & 63u, b = v & 31u;
        k[i][0] = r << 3 | r >> 2; k[i][1] = g << 2 | g >> 4; k[i][2] = b << 3 | b >> 2; k[i][3] = 255u;
    }
    const int four = bc != 1 || c0 > c1;             /* BC1 with c0 <= c1: 3 colours + transparent black */
    for (int j = 0; j < 3; j++) {
        k[2][j] = four ? (2u * k[0][j] + k[1][j] + 1u) / 3u : (k[0][j] + k[1][j] + 1u) / 2u;
        k[3][j] = four ? (k[0][j] + 2u * k[1][j] + 1u) / 3u : 0u;
    }
    k[2][3] = 255u; k[3][3] = four ? 255u : 0u;
    for (int i = 0; i < 16; i++, ix >>= 2) for (int j = 0; j < 4; j++) out[i][j] = (uint8_t)k[ix & 3u][j];
    if (bc == 2) for (int i = 0; i < 16; i++) out[i][3] = (uint8_t)(((p[i >> 1] >> ((i & 1) * 4)) & 15u) * 17u);
    if (bc == 3) {
        uint32_t a[8]; a[0] = p[0]; a[1] = p[1];
        if (a[0] > a[1]) for (uint32_t i = 1; i < 7; i++) a[i + 1] = ((7u - i) * a[0] + i * a[1] + 3u) / 7u;
        else { for (uint32_t i = 1; i < 5; i++) a[i + 1] = ((5u - i) * a[0] + i * a[1] + 2u) / 5u; a[6] = 0; a[7] = 255u; }
        uint64_t b = 0; for (int i = 0; i < 6; i++) b |= (uint64_t)p[2 + i] << (8 * i);
        for (int i = 0; i < 16; i++, b >>= 3) out[i][3] = (uint8_t)a[b & 7u];
    }
}
#endif

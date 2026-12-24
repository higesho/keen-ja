/* ------------------------------------------------ DOSBox の中身（番地は型で探す。tools/mksig.py → sigs.h）
 * kn_jp.c から #include する */
#include "sigs.h"
static uint32_t g_addr[NID];
#define A_CB_HANDLERS (g_addr[S_CB_HANDLERS])
#define A_CB_ILLEGAL (g_addr[S_CB_ILLEGAL])
#define A_REGS (g_addr[S_REGS])
#define A_SEGPHYS (g_addr[S_SEGPHYS])
#define A_TLB_READ (g_addr[S_TLB])
#define A_TLB_WRITE (g_addr[S_TLB] + 0x400000u)
#define A_TLB_RH (g_addr[S_TLB] + 0x800000u)
#define A_TLB_WH (g_addr[S_TLB] + 0xc00000u)
#define A_GSTART (g_addr[S_GFX_START])
#define A_GEND (g_addr[S_GFX_END])
#define A_CLRCACHE (g_addr[S_CLRCACHE])          /* render.scale.clearCache */
#define A_SIZE (A_CLRCACHE - 0x10u)              /* render.scale.size */
#define A_INMODE (A_CLRCACHE - 0x0cu)            /* render.scale.inMode（0 = 8 ビット） */
#define A_OUTMODE (A_CLRCACHE - 0x08u)           /* render.scale.outMode（3 = 32 ビット） */
#define A_OP (A_CLRCACHE - 0x04u)                /* render.scale.op */
#define A_CACHEPITCH (A_CLRCACHE + 0x20u)        /* render.scale.cachePitch */
#define A_SRCCACHE (g_addr[S_SRCCACHE])          /* scalerSourceCache */
#define A_ASPECT (g_addr[S_ASPECT])                /* Scaler_Aspect（拡大前の行ごとの出力の行数。0 = 見つからない） */
#define A_LUT (g_addr[S_LUT])                    /* render.pal.lut.b32 */

static int sig_match(const uint8_t *p, const dbx_sig *s)
{
    int k;
    for (k = 0; k < s->len; k++) if (s->pat[k] >= 0 && p[k] != (uint8_t)s->pat[k]) return 0;
    return 1;
}
/* 実行できる節を探して、各番地を決める。同じ番地に式が何通りかあるときは、当たった値がすべて同じなら良い */
static int find_dosbox(void)
{
    uint8_t *base = (uint8_t*)GetModuleHandleA(NULL);
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    IMAGE_SECTION_HEADER *sh = IMAGE_FIRST_SECTION(nh);
    int i, j, hits[NID] = {0};
    for (i = 0; i < nh->FileHeader.NumberOfSections; i++, sh++) {
        uint8_t *p = base + sh->VirtualAddress;
        uint32_t len = sh->Misc.VirtualSize, k;
        if (!(sh->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        for (k = 0; k + 64 <= len; k++)
            for (j = 0; j < NSIG; j++) {
                const dbx_sig *s = &SIGS[j];
                uint32_t v;
                if (s->pat[0] >= 0 && p[k] != (uint8_t)s->pat[0]) continue;
                if (!sig_match(p + k, s)) continue;
                v = s->kind == 0 ? (uint32_t)(uintptr_t)(p + k) : *(const uint32_t*)(p + k + s->at);
                if (hits[s->id] && g_addr[s->id] == v) continue;
                hits[s->id]++;
                g_addr[s->id] = v;
            }
    }
    for (j = 0; j < NID; j++) {
        dbg("sig %d = %08x (%d)\n", j, g_addr[j], hits[j]);
        if (j == S_ASPECT && hits[j] != 1) { g_addr[j] = 0; continue; }
        if (hits[j] != 1) return 0;
    }
    return 1;
}
/* 0.71 の表は 読み, 書き, 処理（読み書き共用）, 物理ページ。0.74 からは 読み, 書き, 読みの処理, 書きの処理 */
static uint32_t wh_off(void)
{
    static uint32_t off;
    if (!off) {
        uint32_t v = ((uint32_t*)A_TLB_WH)[0xa0];
        off = v > 0x10000u ? 0xc00000u : 0x800000u;     /* 物理ページの番号なら 0.71 */
    }
    return off;
}

typedef uint32_t (__cdecl *ph_rb)(void *self, uint32_t a);
typedef void (__cdecl *ph_wb)(void *self, uint32_t a, uint32_t v);
static __inline uint8_t rb(uint32_t a)
{
    uint8_t *p = ((uint8_t**)A_TLB_READ)[a >> 12];
    void *h;
    if (p) return p[a];
    h = ((void**)A_TLB_RH)[a >> 12];
    return (uint8_t)((ph_rb)((*(void***)h)[2]))(h, a);
}
static __inline void wb(uint32_t a, uint8_t v)
{
    uint8_t *p = ((uint8_t**)A_TLB_WRITE)[a >> 12];
    void *h;
    if (p) { p[a] = v; return; }
    h = ((void**)(g_addr[S_TLB] + wh_off()))[a >> 12];
    ((ph_wb)((*(void***)h)[5]))(h, a, v);
}
static __inline uint16_t rw(uint32_t a) { return (uint16_t)(rb(a) | (rb(a + 1) << 8)); }
static __inline void ww(uint32_t a, uint16_t v) { wb(a, (uint8_t)v); wb(a + 1, (uint8_t)(v >> 8)); }
#define REG32(i) (((uint32_t*)A_REGS)[i])
#define R_AX ((uint16_t)REG32(0))
#define R_CX ((uint16_t)REG32(1))
#define R_DX ((uint16_t)REG32(2))
#define R_BX ((uint16_t)REG32(3))
#define R_SP ((uint16_t)REG32(4))
#define R_BP ((uint16_t)REG32(5))
#define R_SI ((uint16_t)REG32(6))
#define R_DI ((uint16_t)REG32(7))
#define R_IP ((uint16_t)REG32(8))
#define SET16(i, v) (*(uint16_t*)&REG32(i) = (uint16_t)(v))
#define PHYS_ES (((uint32_t*)A_SEGPHYS)[0])
#define PHYS_CS (((uint32_t*)A_SEGPHYS)[1])
#define PHYS_SS (((uint32_t*)A_SEGPHYS)[2])
#define PHYS_DS (((uint32_t*)A_SEGPHYS)[3])
/* ゲームに代わってポートに書く */
typedef void (__cdecl *iow_t)(uint32_t port, uint32_t val, uint32_t len);
static void outb(uint32_t port, uint32_t v) { ((iow_t*)g_addr[S_IOW])[port](port, v, 1); }
static void push16(uint16_t v) { SET16(4, R_SP - 2); ww(PHYS_SS + R_SP, v); }
static uint16_t pop16(void) { uint16_t v = rw(PHYS_SS + R_SP); SET16(4, R_SP + 2); return v; }

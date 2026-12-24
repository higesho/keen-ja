/* ------------------------------------------------------------ 高解像度の表示（kn_jp.c から #include する）
 * ゲームの画面（320x200）には 8x8 の日本語の字がそのまま描かれている。1 コマごと（GFX_EndUpdate の直前）に、
 * 拡大前の画面（scalerSourceCache）から同じ形の字を探し、2 倍に拡大した画面の上に 16x16 の字で描き直す。
 *  - 字の点は 7x7 に収まっているので、同じ色の点の並び 7x7（49 ビット）を鍵にして表を引く
 *  - 位置を覚えないので、画面が動いても、裏の画面から写されても働く。絵の中に描いた字も同じ
 *  - 点の少ない字（「。」「ー」など）は紛れやすいので、同じ行のすぐ隣に別の字が見えているときだけ採る */
#define SW 320
#define SH 200
typedef uint32_t (__cdecl *gstart_t)(uint8_t **, uint32_t *);
typedef void (__cdecl *gend_t)(const uint16_t *);
static gstart_t real_gstart;
static gend_t real_gend;
static uint8_t *g_fbuf;
static uint32_t g_fpitch;
static uint8_t g_F[SH + 8][SW + 8];
static int g_oy[SH + 1];
static const uint32_t *g_lut;

#define KH 16384
#define KMASK 0xFEFEFEFEFEFEFE00ull
static uint64_t g_kkey[KH];
static uint16_t g_kval[KH];
static uint8_t g_bloom[8192];
#define KHASH(k) ((uint32_t)(((k) * 0x9E3779B97F4A7C15ull) >> 48))
static uint64_t glyph_key(const glyph_t *g)
{
    uint64_t k = 0;
    int r;
    for (r = 0; r < 8; r++) k = (k << 8) | g->m[r];
    return k & KMASK;
}
static void glyph_register(int gi)
{
    glyph_t *g = &g_gl[gi];
    uint64_t k;
    uint32_t h, i;
    if (g->reg) return;
    g->reg = 1;
    if (g->dots < 2) return;                 /* 空白や点 1 つの字は元のまま */
    k = glyph_key(g);
    h = KHASH(k);
    for (i = h % KH; g_kval[i]; i = (i + 1) % KH) if (g_kkey[i] == k) return;
    g_kval[i] = (uint16_t)(gi + 1); g_kkey[i] = k;      /* 引く側と順が前後しても困らないように値は最後でもよい（同じスレッド） */
    g_bloom[h >> 3] |= (uint8_t)(1 << (h & 7));
}
typedef struct { int16_t x, y; uint16_t g; uint8_t col, on; int pri; } vis_t;
#define MAXVIS 6000
static vis_t g_vis[MAXVIS];
static int g_nvis, g_non;                    /* 候補の数, 採った数 */
static uint8_t g_claim[SH + 8][SW + 8];      /* 採った字の枠 */
static int16_t g_vat[SH + 8][SW + 8];        /* 位置 → 候補の番号 + 1 */
static DWORD g_drawtick;                     /* 最後に日本語を描いた時刻 */
#define STRONG 9
static int claim(vis_t *v)
{
    int r;
    for (r = 0; r < 7; r++) if (g_claim[v->y + r][v->x] || g_claim[v->y + r][v->x + 6] || g_claim[v->y + r][v->x + 3]) return 0;
    for (r = 0; r < 7; r++) memset(&g_claim[v->y + r][v->x], 1, 7);
    v->on = 1; g_non++;
    return 1;
}
static int cmp_vis(const void *a, const void *b) { return ((const vis_t*)b)->pri - ((const vis_t*)a)->pri; }
/* 同じ行に 8 点おきで続いている候補の数。「1000」の真ん中の「00」のように、半端な位置でも字に見えるものを後回しにする */
static int run_of(const vis_t *v)
{
    int n = 1, d, x;
    for (d = -8; d <= 8; d += 16)
        for (x = v->x + d; x >= 0 && x < SW; x += d) { int j = g_vat[v->y][x]; if (!j || g_vis[j - 1].col != v->col) break; n++; }
    return n;
}
static int friend_of(const vis_t *v)
{
    int k;
    for (k = 1; k <= 3; k++) {
        int x0 = v->x - 8 * k, x1 = v->x + 8 * k;
        if (x0 >= 0 && g_vat[v->y][x0] && g_vis[g_vat[v->y][x0] - 1].on && g_vis[g_vat[v->y][x0] - 1].col == v->col) return 1;
        if (x1 < SW && g_vat[v->y][x1] && g_vis[g_vat[v->y][x1] - 1].on && g_vis[g_vat[v->y][x1] - 1].col == v->col) return 1;
    }
    return 0;
}
static void scan_frame(void)
{
    static uint64_t cv[SW + 8];
    int c, x, y, i, k, used[256] = {0};
    g_nvis = g_non = 0;
    for (y = 0; y < SH; y++) for (x = 0; x < SW; x++) used[g_F[y][x]] = 1;
    for (c = 0; c < 256; c++) {
        if (!used[c]) continue;
        memset(cv, 0, sizeof cv);
        for (y = -7; y < SH - 6; y++) {      /* (x, y) から下 8 行分の点を cv に持つ */
            const uint8_t *f = g_F[y + 7];
            uint64_t m = 0, any = 0;
            for (x = 0; x < SW; x++) { cv[x] = (cv[x] << 8) | (uint64_t)(f[x] == c && y + 7 < SH); any |= cv[x]; }
            if (y < 0 || !any) continue;
            for (x = 0; x < 7; x++) m = ((m << 1) & KMASK) | cv[x] << 1;
            for (x = 0; x <= SW - 7; x++) {
                uint64_t q = m & KMASK;
                if (q) {
                    uint32_t h = KHASH(q);
                    if (g_bloom[h >> 3] & (1 << (h & 7)))
                        for (i = (int)(h % KH); g_kval[i]; i = (i + 1) % KH)
                            if (g_kkey[i] == q) {
                                if (g_nvis < MAXVIS) { vis_t *v = &g_vis[g_nvis++]; v->x = (int16_t)x; v->y = (int16_t)y; v->g = (uint16_t)(g_kval[i] - 1); v->col = (uint8_t)c; v->on = 0; }
                                break;
                            }
                }
                m = ((m << 1) & KMASK) | ((cv[x + 7] << 1) & 0x0202020202020202ull);
            }
        }
    }
    if (!g_nvis) return;
    memset(g_vat, 0, sizeof g_vat);
    for (i = 0; i < g_nvis; i++) g_vat[g_vis[i].y][g_vis[i].x] = (int16_t)(i + 1);
    for (i = 0; i < g_nvis; i++) g_vis[i].pri = (g_gl[g_vis[i].g].dots >= STRONG ? 10000 : 0) + run_of(&g_vis[i]) * 100 + g_gl[g_vis[i].g].dots;
    qsort(g_vis, g_nvis, sizeof g_vis[0], cmp_vis);
    memset(g_claim, 0, sizeof g_claim);
    memset(g_vat, 0, sizeof g_vat);
    for (i = 0; i < g_nvis; i++) g_vat[g_vis[i].y][g_vis[i].x] = (int16_t)(i + 1);
    for (i = 0; i < g_nvis && g_gl[g_vis[i].g].dots >= STRONG; i++) claim(&g_vis[i]);
    for (k = 0; k < 4; k++) {
        int hit = 0, j;
        for (j = i; j < g_nvis; j++) if (!g_vis[j].on && friend_of(&g_vis[j])) hit += claim(&g_vis[j]);
        if (!hit) break;
    }
}
static int luma(uint32_t c) { return (int)(((c >> 16) & 255) * 30 + ((c >> 8) & 255) * 59 + (c & 255) * 11) / 100; }
static void draw_vis(uint32_t *o, uint32_t p4)
{
    int i, r, k, d, Y;
    for (i = 0; i < g_nvis; i++) {
        const vis_t *v = &g_vis[i];
        const glyph_t *g = &g_gl[v->g];
        uint32_t fg;
        int bold;
        if (!v->on) continue;
        fg = g_lut[g_F[v->y][v->x]];
        for (r = 0; r < 7; r++) {            /* 低解像の点を、同じ行の近い地の色で消す */
            const uint8_t *f = g_F[v->y + r];
            for (k = 0; k < 7; k++) {
                int x = v->x + k, bg = -1;
                if (!(g->m[r] & (0x80 >> k))) continue;
                fg = g_lut[f[x]];
                for (d = 1; d <= 7 && bg < 0; d++) {
                    if (x - d >= 0 && f[x - d] != v->col) bg = f[x - d];
                    else if (x + d < SW && f[x + d] != v->col) bg = f[x + d];
                }
                if (bg < 0) continue;
                for (Y = g_oy[v->y + r]; Y < g_oy[v->y + r + 1]; Y++) o[Y * p4 + x * 2] = o[Y * p4 + x * 2 + 1] = g_lut[bg];
            }
        }
        {                                    /* 地と明るさの近い字は細いと読みにくいので太らせる */
            int bgx = v->x + 7 < SW ? v->x + 7 : v->x, a = luma(fg), b;
            for (r = 0; r < 7 && g_F[v->y + r][bgx] == v->col; r++) ;
            b = luma(g_lut[g_F[v->y + r][bgx]]);
            bold = abs(a - b) < 60;
        }
        for (r = 0; r < 8 && v->y + r < SH; r++) {
            int n = g_oy[v->y + r + 1] - g_oy[v->y + r];
            for (k = 0; k < n; k++) {
                uint16_t h = g->hi[r * 2 + (k ? 1 : 0)];
                uint32_t *q;
                if (bold) h |= (uint16_t)(h >> 1);
                q = o + (g_oy[v->y + r] + k) * p4 + v->x * 2;
                for (d = 0; d < 16 && v->x * 2 + d < SW * 2; d++) if (h & (0x8000 >> d)) q[d] = fg;
            }
        }
    }
}
#define U32AT(a) (*(const uint32_t*)(uintptr_t)(a))
static uint32_t __cdecl my_gstart(uint8_t **pix, uint32_t *pitch)
{
    uint32_t r = real_gstart(pix, pitch);
    if (r & 0xff) { g_fbuf = *pix; g_fpitch = *pitch; } else g_fbuf = NULL;
    return r;
}
/* 出力の行の割り当て。全部の行を描き直したコマで、描き直せる形なら 1 */
static int out_rows(const uint16_t *changed, int h, int S, int *oy)
{
    const uint8_t *asp = (const uint8_t*)(uintptr_t)A_ASPECT;
    int y;
    if (!changed || !g_fbuf || (g_fpitch & 3) || changed[0] != 0) return 0;
    oy[0] = 0;
    if (changed[1] == h * S) { for (y = 0; y < h; y++) oy[y + 1] = oy[y] + S; return 1; }
    if (!asp) return 0;
    if (asp[0] == 0) asp++;
    for (y = 0; y < h; y++) {
        if (asp[y] < S || asp[y] > S + 2) return 0;
        oy[y + 1] = oy[y] + asp[y];
    }
    return changed[1] == oy[h];
}
static int text_frame(const uint16_t *changed);      /* textscr.inc: テキスト画面 */
#ifdef KN_TEST
static int g_nohi;
static void test_frame(const uint16_t *changed, int ok);
#endif
static void __cdecl my_gend(const uint16_t *changed)
{
    static int had, seen;
    int g320, ok = 0, want = 0;
    g_lut = (const uint32_t*)(uintptr_t)A_LUT;
    g320 = U32AT(A_INMODE) == 0 && U32AT(A_OUTMODE) == 3 && U32AT(A_CACHEPITCH) == SW && U32AT(A_SIZE) == 2;
#ifdef KN_TEST
    if (g_nohi) g320 = 0;
#endif
    if (g320 && g_enabled) {
        const uint8_t *s = (const uint8_t*)(uintptr_t)A_SRCCACHE;
        static int idle;
        int y, diff = 0;
        for (y = 0; y < SH; y++) if (memcmp(g_F[y], s + y * SW, SW)) { memcpy(g_F[y], s + y * SW, SW); diff = 1; }
        /* 日本語が出ていない間（面の途中など）は、たまにしか調べない */
        if (diff && (had || GetTickCount() - g_drawtick < 1500 || ++idle >= 12)) { scan_frame(); idle = 0; }
        else if (diff) g_nvis = g_non = 0;
        want = g_non > 0;
        if (want && out_rows(changed, SH, 2, g_oy)) { draw_vis((uint32_t*)g_fbuf, g_fpitch / 4); ok = 1; }
    } else if (g_enabled) { want = text_frame(changed); ok = want; }
#ifdef KN_TEST
    test_frame(changed, ok);
#endif
    g_fbuf = NULL;
    /* 字があるコマ（と、その次）は、次も全部の行を描き直させる */
    if (want || had) *(volatile uint8_t*)(uintptr_t)A_CLRCACHE = 1;
    had = want;
    (void)seen;
    real_gend(changed);
}
/* DOSBox の中の GFX_StartUpdate / GFX_EndUpdate を呼ぶところ（call rel32）を、ここの関数へ向け直す */
static int redirect_calls(uint32_t target, const void *fn)
{
    uint8_t *base = (uint8_t*)GetModuleHandleA(NULL);
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    IMAGE_SECTION_HEADER *sh = IMAGE_FIRST_SECTION(nh);
    int i, n = 0;
    for (i = 0; i < nh->FileHeader.NumberOfSections; i++, sh++) {
        uint8_t *p = base + sh->VirtualAddress;
        uint32_t len = sh->Misc.VirtualSize, k;
        if (!(sh->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        for (k = 0; k + 5 <= len; k++) {
            uint32_t at;
            if (p[k] != 0xe8) continue;
            at = (uint32_t)(uintptr_t)(p + k);
            if (at + 5 + (uint32_t)*(int32_t*)(p + k + 1) == target) {
                DWORD old;
                VirtualProtect(p + k + 1, 4, PAGE_EXECUTE_READWRITE, &old);
                *(int32_t*)(p + k + 1) = (int32_t)((uint32_t)(uintptr_t)fn - (at + 5));
                VirtualProtect(p + k + 1, 4, old, &old);
                n++;
                k += 4;
            }
        }
    }
    return n;
}
static void hires_init(void)
{
    int a, b;
    real_gstart = (gstart_t)(uintptr_t)A_GSTART;
    real_gend = (gend_t)(uintptr_t)A_GEND;
    a = redirect_calls(A_GSTART, (const void*)my_gstart);
    b = redirect_calls(A_GEND, (const void*)my_gend);
    dbg("hires: %d start / %d end calls redirected\n", a, b);
    g_hires = a > 0 && b > 0;
}

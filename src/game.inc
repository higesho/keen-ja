/* ------------------------------------------------------------ ゲームの中への差し込み（kn_jp.c から #include する）
 * LZEXE をほどいた写しの中で、文字を描く関数を式で探し、入口を DOSBox のコールバック（FE 38 nn 00）に替える */
#include "gsigs.h"
enum { H_PRINT, H_PRINT2, H_SLOW, H_TABLE, H_VIEW, H_MEASURE, H_LOOP, H_SWSIZE, H_SWCOPY };
typedef struct {
    int kind;
    uint8_t org[12];                /* 元の命令 */
    int ret;                        /* 入口から関数の終わり（ret / retf）まで */
    uint16_t v[8];                  /* 命令から読んだ番地など */
} hook_t;
#define MAXHOOK 12
static hook_t g_hk[MAXHOOK];
static int g_nhk;
static int g_cb_base = -1;

static int near_pat(const uint8_t *b, int from, int to, const short *pat, int len)
{
    int k, j;
    for (k = from; k + len <= to; k++) {
        for (j = 0; j < len; j++) if (pat[j] >= 0 && b[k + j] != (uint8_t)pat[j]) break;
        if (j == len) return k;
    }
    return -1;
}
static int find_one(const uint8_t *b, int n, const short *pat, int len)
{
    int a = near_pat(b, 0, n, pat, len);
    if (a < 0 || near_pat(b, a + 1, n, pat, len) >= 0) return -1;
    return a;
}
#define PAT(...) static const short __VA_ARGS__
#define NP(p) p, (int)(sizeof p / 2)

/* 関数の頭の命令（コールバックで上書きした分）を代わりに行い、続きから動かす */
static void prolog(const hook_t *h)
{
    const uint8_t *p = h->org;
    int k = 0;
    while (k < 4) {
        if (p[k] == 0x55) { push16(R_BP); k++; }
        else if (p[k] == 0x8b && p[k + 1] == 0xec) { SET16(5, R_SP); k += 2; }
        else if (p[k] == 0x4c) { SET16(4, R_SP - 1); k++; }
        else if (p[k] == 0x56) { push16(R_SI); k++; }
        else if (p[k] == 0x57) { push16(R_DI); k++; }
        else if (p[k] == 0x83 && p[k + 1] == 0xec) { SET16(4, R_SP - p[k + 2]); k += 3; }
        else break;                 /* 差し込むときに確かめてあるので起きない */
    }
    SET16(8, R_IP - 4 + k);
}
static int prolog_ok(const uint8_t *p)
{
    int k = 0;
    while (k < 4) {
        if (p[k] == 0x55 || p[k] == 0x4c || p[k] == 0x56 || p[k] == 0x57) k++;
        else if (p[k] == 0x8b && p[k + 1] == 0xec) k += 2;
        else if (p[k] == 0x83 && p[k + 1] == 0xec) k += 3;
        else return 0;
    }
    return 1;
}
static void do_ret(const hook_t *h) { SET16(8, R_IP - 4 + h->ret); }
static uint16_t arg(int off) { return rw(PHYS_SS + (uint16_t)(R_SP + off)); }
static void read_str(uint32_t a, char *o, int cap)
{
    int i;
    for (i = 0; i < cap - 1; i++) if (!(o[i] = (char)rb(a + i))) return;
    o[i] = 0;
}

#ifdef KN_TEST
/* 描いた文字列を drawn.txt に（同じ文字列は 1 回） */
static uint32_t g_dr_seen[16384];
static void drawn_log(const char *s, const char *o, int hit)
{
    uint32_t h = hash_s(s) | 1, k;
    char p[MAX_PATH];
    FILE *f;
    for (k = h % 16384; g_dr_seen[k]; k = (k + 1) % 16384) if (g_dr_seen[k] == h) return;
    g_dr_seen[k] = h;
    wsprintfA(p, "%s\\drawn.txt", g_dir);
    if ((f = fopen(p, "ab")) == NULL) return;
    fprintf(f, "%c\t", hit ? '+' : '-');
    for (; *s; s++) { if (*s == '\n') fputs("\\n", f); else if ((uint8_t)*s < 0x20) fprintf(f, "\\x%02x", (uint8_t)*s); else fputc(*s, f); }
    fputs("\t", f);
    if (hit) for (; *o; o++) { if (*o == '\n') fputs("\\n", f); else fputc(*o, f); }
    fputs("\n", f);
    fclose(f);
}
#else
#define drawn_log(s, o, h) ((void)0)
#endif

/* ------------------------------------------------------------ キーン 1〜3: 8x8 の桁に描く */
static hook_t *g_pr;                 /* print の情報: v[0] = 行, v[1] = 左端, v[2] = 桁, v[3] = 描く先の段, v[4] = 行の表, v[5] = 字形の段, v[6] = 1 行のバイト数 */
static uint8_t g_fcol[2][2];         /* 字形の色 [普通 / 別の色][字, 地] */
static int g_fcol_ok;
static void gfx(uint8_t i, uint8_t v) { outb(0x3ce, i); outb(0x3cf, v); }
/* ゲームの字形（VRAM にある）から、字と地の色を読む。「H」の左上の点が字、右下が地 */
static void font_colours(void)
{
    uint32_t f = (uint32_t)rw(PHYS_DS + g_pr->v[5]) * 16;
    int a, pl, r, k;
    if (g_fcol_ok) return;
    gfx(5, 0);
    for (a = 0; a < 2; a++) {
        uint8_t px[8][8];
        int cnt[16] = {0}, b1 = 0, b2 = -1;
        memset(px, 0, sizeof px);
        for (pl = 0; pl < 4; pl++) {
            gfx(4, (uint8_t)pl);
            for (r = 0; r < 8; r++) { uint8_t v = rb(f + (uint32_t)('H' + a * 0x80) * 8 + r); for (k = 0; k < 8; k++) if (v & (0x80 >> k)) px[r][k] |= (uint8_t)(1 << pl); }
        }
        for (r = 0; r < 8; r++) for (k = 0; k < 8; k++) cnt[px[r][k]]++;
        for (k = 1; k < 16; k++) if (cnt[k] > cnt[b1]) b1 = k;
        for (k = 0; k < 16; k++) if (k != b1 && cnt[k] && (b2 < 0 || cnt[k] > cnt[b2])) b2 = k;
        if (b2 < 0) { b1 = 15; b2 = a ? 4 : 0; } else {
            /* 太い字では字の点の方が多いことがある: 空白の字形の色を地とする */
            int sp = 0;
            for (pl = 0; pl < 4; pl++) { gfx(4, (uint8_t)pl); if (rb(f + (uint32_t)(0x20 + a * 0x80) * 8 + 3) & 0x10) sp |= 1 << pl; }
            if (sp == b2) { b2 = b1; b1 = sp; }
        }
        g_fcol[a][0] = (uint8_t)b2; g_fcol[a][1] = (uint8_t)b1;
        dbg("font colour %d: %d on %d\n", a, b2, b1);
    }
    gfx(4, 0);
    g_fcol_ok = 1;
}
static void put_cell(int x, int y, int c, int alt)
{
    uint32_t ds = PHYS_DS, dst;
    int r, st = g_pr->v[6];
    dst = (uint32_t)rw(ds + g_pr->v[3]) * 16;
    x = (uint16_t)(x + rw(ds + (uint16_t)(g_pr->v[4] + y * 16)));
    if (c <= -0x100) {              /* ゲームの字形 */
        uint32_t f = (uint32_t)rw(ds + g_pr->v[5]) * 16 + (uint32_t)(-0x100 - c) * 8;
        gfx(5, 1);
        for (r = 0; r < 8; r++) { rb(f + r); wb(dst + (uint16_t)(x + r * st), 0); }
        return;
    }
    gfx(5, 2);
    for (r = 0; r < 8; r++) {
        uint32_t a = dst + (uint16_t)(x + r * st);
        uint8_t m = c >= 0 ? g_gl[c].m[r] : 0;
        gfx(8, 0xff);
        wb(a, g_fcol[alt][1]);
        if (m) { rb(a); gfx(8, m); wb(a, g_fcol[alt][0]); }
    }
    gfx(8, 0xff);
    gfx(5, 1);
    if (c >= 0) glyph_register(c);
    g_drawtick = GetTickCount();
}
static void put_cells(const int *c, int n, int alt)
{
    uint32_t ds = PHYS_DS;
    int i, sx = (int16_t)rw(ds + g_pr->v[2]), sy = (int16_t)rw(ds + g_pr->v[0]);
    font_colours();
    gfx(1, 0); gfx(3, 0);
    for (i = 0; i < n; i++) {
        if (c[i] == -1) { sy++; sx = (int16_t)rw(ds + g_pr->v[1]); }
        else if (c[i] == -2) sx = (int16_t)rw(ds + g_pr->v[1]);
        else put_cell(sx++, sy, c[i], alt);
    }
    ww(ds + g_pr->v[2], (uint16_t)sx);
    ww(ds + g_pr->v[0], (uint16_t)sy);
}
static int g_slow[256], g_nslow, g_islow, g_lslow;     /* 1 字ずつ出す文の訳 */
static uint16_t g_spslow;
static void h_slow(hook_t *h)
{
    char en[256], ja[512];
    uint8_t fl;
    read_str(PHYS_DS + arg(2), en, sizeof en);
    g_nslow = 0;
    if (tr_text(en, ja, sizeof ja, &fl)) { g_nslow = to_cells(ja, g_slow, 256); g_islow = 0; g_lslow = (int)strlen(en); g_spslow = R_SP; }
    drawn_log(en, ja, g_nslow);
    prolog(h);
}
static void h_print(hook_t *h, int alt)
{
    char en[512], ja[1024];
    int c[600], n, hit;
    uint8_t fl;
    read_str(PHYS_DS + arg(2), en, sizeof en);
    if (!alt && g_nslow && en[0] && !en[1] && R_SP < g_spslow && g_spslow - R_SP < 40) {
        int k = g_islow++;
        if (g_islow >= g_lslow) { if (k < g_nslow) put_cells(g_slow + k, g_nslow - k, 0); g_nslow = 0; }
        else if (k < g_nslow - (g_slow[g_nslow - 1] == -1)) put_cells(g_slow + k, 1, 0);
        else if (k < g_nslow) g_slow[k + 1 < 256 ? k + 1 : 255] = g_slow[k], g_nslow = k + 2 <= 256 ? k + 2 : 256;   /* 最後の改行は最後の字まで待つ */
        do_ret(h);
        return;
    }
    hit = tr_text(en, ja, sizeof ja, &fl);
    if (strlen(en) > 1) drawn_log(en, ja, hit);
    if (!hit && !has_jp(en)) { prolog(h); return; }
    n = to_cells(ja, c, 600);
    if (fl & 1) {
        int le = (int)strlen(en), lj = n, sx = (int16_t)rw(PHYS_DS + g_pr->v[2]);
        while (le && (uint8_t)en[le - 1] < 0x20) le--;
        while (lj && c[lj - 1] < 0 && c[lj - 1] > -0x100) lj--;
        ww(PHYS_DS + g_pr->v[2], (uint16_t)(sx + (le - lj) / 2));
    }
    put_cells(c, n, alt);
    do_ret(h);
}
/* 読み物: 行の表を作る関数と、表の行を描く関数を丸ごと受け持つ。表には {行の番号, 1} を入れる */
static const char *g_doc;
static const char *doc_line(const char *p, int k) { while (k-- > 0 && p) { p = strchr(p, '\n'); if (p) p++; } return p; }
static void h_table(hook_t *h)
{
    uint32_t a = (uint32_t)arg(4) * 16 + arg(2), tab = PHYS_DS + arg(6), i, hs = 2166136261u, k;
    int max = arg(10), n = 0;
    const uint8_t *p = g_dsec;
    for (i = 0; i < 0xfff0; i++) {
        uint8_t c = rb(a + i);
        if (c == 0x1a || !c) break;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) hs = (hs ^ c) * 16777619u;
    }
    g_doc = NULL;
    if (p) for (k = *(const uint32_t*)p, p += 4; k; k--) {
        uint32_t len = *(const uint32_t*)(p + 5);
        if (p[0] == g_ep && *(const uint32_t*)(p + 1) == hs) { g_doc = (const char*)p + 9; break; }
        p += 9 + len;
    }
    dbg("doc ep %d hash %08x len %u %s max %d\n", g_ep, hs, i, g_doc ? "hit" : "miss", max);
    if (!g_doc) { prolog(h); return; }
    {
        const char *q;
        for (q = g_doc; *q; q++) if (*q == '\n') n++;
        n++;
    }
    if (n > max - 1) n = max - 1;
    for (i = 0; (int)i < n; i++) { ww(tab + i * 4, (uint16_t)i); ww(tab + i * 4 + 2, 1); }
    ww(tab + n * 4, 0xffff); ww(tab + n * 4 + 2, 0xffff);
    SET16(0, n);
    do_ret(h);
}
static void h_view(hook_t *h)
{
    int x = (int16_t)arg(2), y = (int16_t)arg(4), cnt = arg(12), i, k, fin = 0;
    uint32_t tab = PHYS_DS + arg(10);
    if (!g_doc) { prolog(h); return; }
    font_colours();
    gfx(1, 0); gfx(3, 0);
    for (i = 0; i < cnt; i++, y++) {
        uint16_t ln = fin ? 0xffff : rw(tab + i * 4);
        const char *p;
        char s[256];
        int c[64], n, alt = 0;
        if (ln == 0xffff) fin = 1;               /* 終わりの後は、前の行が残らないように空の行を描く */
        p = fin ? NULL : doc_line(g_doc, ln);
        for (k = 0; p && p[k] && p[k] != '\n' && k < 255; k++) s[k] = p[k];
        s[p ? k : 0] = 0;
        if (s[0] == '~') alt = 1;
        n = to_cells(s + alt, c, 64);
        for (k = 0; x + k <= 0x2a; k++) put_cell(x + k, y, k < n ? c[k] : -3, alt);
    }
    ww(PHYS_DS + g_pr->v[2], (uint16_t)x);
    ww(PHYS_DS + g_pr->v[0], (uint16_t)y);
    do_ret(h);
}

/* ------------------------------------------------------------ キーン 4・5: 幅の違う字 */
static int prop_width(const char *s, uint32_t font)      /* 日本語の文の幅（ドット） */
{
    int c[300], n = to_cells(s, c, 300), i, w = 0;
    for (i = 0; i < n; i++) w += c[i] <= -0x100 ? rb(font + 0x202 + (-0x100 - c[i])) : c[i] >= 0 ? 8 : 0;
    return w;
}
/* 幅を測る関数: (字列 far, 幅 near, 高さ near, 字形の段) */
static void h_measure(hook_t *h)
{
    char en[512], ja[1024];
    uint8_t fl;
    uint32_t font = (uint32_t)arg(12) * 16;
    int hit;
    read_str((uint32_t)arg(6) * 16 + arg(4), en, sizeof en);
    hit = tr_text(en, ja, sizeof ja, &fl);
    if (!hit && !has_jp(en)) { prolog(h); return; }
    ww(PHYS_DS + arg(8), (uint16_t)prop_width(ja, font));
    ww(PHYS_DS + arg(10), rw(font));
    do_ret(h);
}
/* 1 字ずつ 1 ビットの作業域に描く繰り返し: 文字列をまとめて描き、繰り返しの後へ進む
 * v[0] = 文字列の番地, v[1] = 字形の番号, v[2] = 字形の段の表, v[3] = 作業域, v[4] = バイト位置, v[5] = ビット位置, v[6] = 1 行のバイト数 */
static void h_loop(hook_t *h)
{
    static uint8_t bm[32][160];
    char en[512], ja[1024];
    uint32_t ds = PHYS_DS, font = (uint32_t)rw(ds + (uint16_t)(rw(ds + h->v[1]) * 2 + h->v[2])) * 16;
    int hit, r, k, px, x0, height = rw(font), st = h->v[6], b0 = rw(ds + h->v[4]), end, jp;
    uint8_t fl;
    read_str((uint32_t)rw(ds + h->v[0] + 2) * 16 + rw(ds + h->v[0]), en, sizeof en);
    hit = tr_text(en, ja, sizeof ja, &fl);
    jp = hit || has_jp(en);
    if (strlen(en) > 1) drawn_log(en, ja, jp);
    if (height > 32) height = 32;
    memset(bm, 0, sizeof bm);
    x0 = px = rw(ds + h->v[5]) & 7;
#define DOT(x, y) (bm[y][(x) >> 3] |= (uint8_t)(0x80 >> ((x) & 7)))
    if (jp) {
        int c[300], n = to_cells(ja, c, 300), i, top = height >= 16 ? (height - 8) / 2 : height > 8 ? 1 : 0;
        for (i = 0; i < n && px < 390; i++) {
            if (c[i] >= 0) {
                for (r = 0; r < 8 && top + r < height; r++) for (k = 0; k < 8; k++) if (g_gl[c[i]].m[r] & (0x80 >> k)) DOT(px + k, top + r);
                px += 8;
                glyph_register(c[i]);
            } else if (c[i] <= -0x100) goto game_ch;
            continue;
        game_ch: {
                int ch = -0x100 - c[i], w = rb(font + 0x202 + ch), loc = rw(font + 2 + 2 * ch), nb = (w + 7) >> 3;
                for (r = 0; r < height; r++) for (k = 0; k < w; k++) if (rb(font + loc + r * nb + (k >> 3)) & (0x80 >> (k & 7))) DOT(px + k, r);
                px += w;
            }
        }
        g_drawtick = GetTickCount();
    } else {
        const uint8_t *p;
        for (p = (const uint8_t*)en; *p && px < 390; p++) {
            int ch = *p, w = rb(font + 0x202 + ch), loc = rw(font + 2 + 2 * ch), nb = (w + 7) >> 3;
            for (r = 0; r < height; r++) for (k = 0; k < w; k++) if (rb(font + loc + r * nb + (k >> 3)) & (0x80 >> (k & 7))) DOT(px + k, r);
            px += w;
        }
    }
    end = (px + 7) >> 3;
    if (b0 + end > st) end = st - b0;
    for (r = 0; r < height; r++)
        for (k = 0; k < end; k++) {
            uint32_t a = ds + (uint16_t)(h->v[3] + r * st + b0 + k);
            wb(a, (uint8_t)((k == 0 && x0 ? rb(a) : 0) | bm[r][k]));
        }
    ww(ds + h->v[4], (uint16_t)(b0 + (px >> 3)));
    ww(ds + h->v[5], (uint16_t)(px & 7));
    SET16(8, R_IP - 4 + h->ret);
#undef DOT
}

/* キーン 4・5 の、奥へ流れていく冒頭文。ゲームは英文を 336 ドット幅の 1 ビットの画に組んでから流す
 * v[0] = 画の大きさ, v[1] = 行数, v[2] = 画の段 */
static const uint8_t *sw_find(void)
{
    const uint8_t *p = g_ssec;
    uint32_t k;
    if (p) for (k = *(const uint32_t*)p, p += 4; k; k--) { if (p[0] == g_ep) return p + 1; p += 3 + *(const uint16_t*)(p + 1) * 42u; }
    return NULL;
}
static void h_swsize(hook_t *h)     /* push [大きさ] の代わり: 訳の画の大きさにしてから積む */
{
    const uint8_t *p = sw_find();
    uint32_t ds = PHYS_DS;
    if (p) { uint16_t r = *(const uint16_t*)p; ww(ds + h->v[0], (uint16_t)(r * 42)); ww(ds + h->v[1], r); }
    push16(rw(ds + h->v[0]));
}
static void h_swcopy(hook_t *h)     /* mov [大きさ], 0 の代わり: 写し終わった画を訳の画で上書きする */
{
    const uint8_t *p = sw_find();
    uint32_t a = (uint32_t)rw(PHYS_DS + h->v[2]) * 16, i, n;
    if (p) for (n = *(const uint16_t*)p * 42u, i = 0; i < n; i++) wb(a + i, p[2 + i]);
    ww(PHYS_DS + h->v[0], 0);
    SET16(8, R_IP - 4 + 6);
}

static uint32_t __cdecl cb_all(void)
{
    int k = rb(PHYS_CS + (uint16_t)(R_IP - 2)) - g_cb_base;
    hook_t *h;
    if (k < 0 || k >= g_nhk) return 0;
    h = &g_hk[k];
    switch (h->kind) {
    case H_PRINT: h_print(h, 0); break;
    case H_PRINT2: h_print(h, 1); break;
    case H_SLOW: h_slow(h); break;
    case H_TABLE: h_table(h); break;
    case H_VIEW: h_view(h); break;
    case H_MEASURE: h_measure(h); break;
    case H_LOOP: h_loop(h); break;
    case H_SWSIZE: h_swsize(h); break;
    case H_SWCOPY: h_swcopy(h); break;
    }
    return 0;
}
static int pick_callbacks(void)
{
    uint32_t *tab = (uint32_t*)A_CB_HANDLERS;
    int b, i;
    if (g_cb_base >= 0) return 1;
    for (b = 0x60; b + MAXHOOK <= 0x100; b++) {
        for (i = 0; i < MAXHOOK; i++) if (tab[b + i] != A_CB_ILLEGAL) break;
        if (i == MAXHOOK) break;
    }
    if (b + MAXHOOK > 0x100) { dbg("no free callback slots\n"); return 0; }
    g_cb_base = b;
    return 1;
}
static void install_callbacks(void)
{
    int i;
    for (i = 0; i < MAXHOOK; i++) ((uint32_t*)A_CB_HANDLERS)[g_cb_base + i] = (uint32_t)(uintptr_t)cb_all;
}
/* b[at] に差し込む。near = 1 なら ret、0 なら retf まで */
static hook_t *add_hook(uint8_t *b, int n, int at, int kind, int nearret)
{
    hook_t *h;
    int k;
    if (at < 0 || g_nhk >= MAXHOOK) { dbg("hook %d not found\n", kind); return NULL; }
    if (kind < H_LOOP && !prolog_ok(b + at)) { dbg("hook %d: bad prologue\n", kind); return NULL; }
    h = &g_hk[g_nhk];
    memset(h, 0, sizeof *h);
    h->kind = kind;
    memcpy(h->org, b + at, 12);
    for (k = at; k < at + 0x300 && k + 1 < n; k++) if (b[k] == 0x5d && b[k + 1] == (nearret ? 0xc3 : 0xcb)) { h->ret = k + 1 - at; break; }
    b[at] = 0xfe; b[at + 1] = 0x38; b[at + 2] = (uint8_t)(g_cb_base + g_nhk); b[at + 3] = 0;
    g_nhk++;
    dbg("hook %d at %05x ret +%x\n", kind, at, h->ret);
    return h;
}
#define V16(k) (*(const uint16_t*)(b + (k)))
static int patch_code(uint8_t *b, int n)
{
    PAT(P_SLOW1[]) = {0x8b,0xde,0x8a,0x01,0x88,0x46,0xfe,0x8d,0x46,0xfe,0x50,0xe8};
    PAT(P_SLOW2[]) = {0x8b,0x5e,0x04,0x8a,0x00,0x88,0x46,0xfe,0x8d,0x46,0xfe,0x50,0xe8};
    PAT(P_WORD[]) = {0x26,0x80,0x3f,0x20,0x7f,0xd4};                       /* ヘルプの組版: 語の続き */
    PAT(P_CTRL[]) = {0x80,0x7e,-1,0x20,0x7f,0x06,0x0e,0xe8};               /* 制御文字か語か */
    PAT(P_SW[]) = {0x01,0x06,-1,-1,0xc7,0x06,-1,-1,0,0,0xc4,0x5e,0xfc,0x26,0x80,0x3f,0,0x75,0xa2,0x33,0xc0,0x50,0xff,0x36,-1,-1,0xb8,-1,-1,0x50,0x9a,-1,-1,-1,-1,0x83,0xc4,0x06,
        0xfa,0xba,0xce,0x03,0xb8,0x04,0x01,0xef,0xfb,0xff,0x36,-1,-1,0x33,0xc0,0x50,0xff,0x36,-1,-1,0x50,0xff,0x36,-1,-1,0x9a,-1,-1,-1,-1,0x83,0xc4,0x0a,0xc7,0x06,-1,-1,0,0};
    static const char *const part[5] = {"Keen part 1", "Keen part 2", "Keen part 3", "GRAPH.CK4", "GRAPH.CK5"};
    int a, i, k;
    hook_t *h;
    g_nhk = 0; g_pr = NULL; g_fcol_ok = 0; g_ep = 0;
    for (i = 0; i < 5 && !g_ep; i++) { int l = (int)strlen(part[i]); for (k = 0; k + l < n; k++) if (b[k] == (uint8_t)part[i][0] && !memcmp(b + k, part[i], l)) { g_ep = i + 1; break; } }
    if (!g_ep || !pick_callbacks()) return 0;
    dbg("episode %d\n", g_ep);
    if (g_ep <= 3) {
        int pr = find_one(b, n, NP(G_PRINT)), p2 = find_one(b, n, NP(G_PRINT2)), dc = find_one(b, n, NP(G_DRAWCH));
        int tb = find_one(b, n, NP(G_TABLE)), vw = find_one(b, n, NP(G_VIEW));
        uint16_t v[7];
        if (pr < 0 || dc < 0) return 0;
        v[0] = V16(pr + 0x0f); v[1] = V16(pr + 0x12); v[2] = V16(pr + 0x15);
        v[3] = V16(dc + 7); v[4] = V16(dc + 0x13); v[5] = V16(dc + 0x2c); v[6] = (uint16_t)(b[dc + 0x33] + 1);
        dbg("print vars %04x %04x %04x %04x %04x %04x %04x\n", v[0], v[1], v[2], v[3], v[4], v[5], v[6]);
        h = add_hook(b, n, pr, H_PRINT, 1);
        if (!h) return 0;
        memcpy(h->v, v, sizeof v);
        g_pr = h;
        if (p2 >= 0) add_hook(b, n, p2, H_PRINT2, 1);
        for (i = 0; i < 2; i++) {
            const short *p = i ? P_SLOW2 : P_SLOW1;
            int l = i ? 13 : 12;
            for (a = 0; (a = near_pat(b, a, n, p, l)) >= 0; a++)
                if ((uint16_t)(a + l + 2 + V16(a + l)) == (uint16_t)pr)
                    for (k = a; k > a - 0x20; k--) if (b[k] == 0x55 && b[k + 1] == 0x8b && b[k + 2] == 0xec) { add_hook(b, n, k, H_SLOW, 1); break; }
        }
        if (tb >= 0 && vw >= 0) { add_hook(b, n, tb, H_TABLE, 1); add_hook(b, n, vw, H_VIEW, 1); }
    } else {
        int ms = find_one(b, n, NP(G_MEASURE)), sf = find_one(b, n, NP(G_SHIFT)), lp = find_one(b, n, NP(G_DRAWLOOP));
        if (ms < 0 || sf < 0 || lp < 0) return 0;
        h = add_hook(b, n, lp, H_LOOP, 0);
        h->v[0] = V16(lp + 6); h->v[1] = V16(sf + 2); h->v[2] = V16(sf + 8); h->v[3] = V16(sf + 0x24);
        h->v[4] = V16(sf + 0x28); h->v[5] = V16(sf + 0x1b); h->v[6] = V16(sf + 0x55);
        h->ret = 26;
        dbg("loop vars %04x %04x %04x %04x %04x %04x %04x\n", h->v[0], h->v[1], h->v[2], h->v[3], h->v[4], h->v[5], h->v[6]);
        add_hook(b, n, ms, H_MEASURE, 0);
        a = find_one(b, n, NP(P_WORD)); k = find_one(b, n, NP(P_CTRL));
        i = find_one(b, n, NP(P_SW));
        dbg("intro %05x\n", i);
        if (i >= 0 && g_nhk + 2 <= MAXHOOK) {
            uint16_t v[3];
            int at = i + (int)(sizeof P_SW / 2) - 6;
            v[0] = V16(i + 24); v[1] = V16(i + 2); v[2] = V16(i + 27);
            if (V16(at + 2) == v[0]) { h = add_hook(b, n, i + 22, H_SWSIZE, 0); memcpy(h->v, v, sizeof v); h = add_hook(b, n, at, H_SWCOPY, 0); memcpy(h->v, v, sizeof v); }
        }
        dbg("layout %05x %05x\n", a, k);
        if (a >= 0 && k >= 0) { b[a + 4] = 0x77; b[k + 4] = 0x77; }        /* 符号つきの比較を符号なしに */
    }
    install_callbacks();
    return 1;
}

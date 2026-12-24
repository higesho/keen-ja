/* ------------------------------------------------------- パッチデータと訳の表（kn_jp.c から #include する）
 * 'KNJ1', u32 節の数, 節 {u8 種類, u32 長さ, 中身}
 *  'G' 字形: u32 件数, {u16 符号, u8 低解像[8], u16 高解像[16]}
 *  'H' 半角 95 字: {u8 低解像 4x8 [8]（上位 4 ビット）, u8 高解像 8x16 [16]}
 *  'S' 奥へ流れる冒頭文の画: u32 件数, {u8 作品, u16 行数, 42 バイト x 行数}
 *  'P' 絵の中で使う字: u32 件数, {u8 種類 0 = 符号 / 1 = 半角 2 字, u8, u8}
 *  'T' 訳: u32 件数, {u8 旗, u8 作品の印, u32 FNV-1a, u32 CRC（旗 4 なら代わりに書式 NUL）, 訳 NUL}
 *      旗 1 = 真ん中寄せ（英文の長さを基準に）, 4 = 書式（%s %d を含む）
 *  'D' 読み物: u32 件数, {u8 作品, u32 英字だけの FNV-1a, u32 長さ, 本文 NUL}（行は \n 区切り、行頭の ~ = 見出しの色）
 *  'V' 書庫の塊: u32 件数, {u8 作品, u8 種類 0 = 差分 / 1 = 置き換え, u16 番号, u32 元の CRC, u32 元の長さ, u32 長さ, 中身}
 *  'F' ファイル: u32 件数, {u32 元の CRC, u32 元の長さ, u32 ほどいた長さ, u32 長さ, 差分}
 *  'X' テキスト画面: u32 件数, {u8 旗（1 = 真ん中寄せ）, u8 作品の印, 英 NUL, 訳 NUL}
 * 訳の中の制御: \x02 nn = ゲームの字形 nn */
#define IS_LEAD(c) ((c) >= 0xb0 && (c) <= 0xfe)
#define IS_TRAIL(c) ((c) >= 0x80 && (c) <= 0xaf)
typedef struct { uint8_t m[8]; uint16_t hi[16]; uint8_t dots, reg; } glyph_t;
#define MAXGL 8192
static glyph_t g_gl[MAXGL];
static int g_ngl, g_ngl0;                    /* 全部の数, 日本語の数（後ろは半角 2 字の組） */
static uint16_t g_code2g[65536];             /* 符号 → 番号 + 1 */
static uint16_t g_pair[95 * 95];             /* 半角 2 字 → 番号 + 1 */
static const uint8_t *g_half, *g_dsec, *g_vsec, *g_fsec, *g_xsec, *g_ssec;
static int g_ep;                             /* 今の作品（1-5） */
static void glyph_register(int g);           /* scan.inc */

static int popc8(uint8_t v) { int n = 0; while (v) { n += v & 1; v >>= 1; } return n; }
static int pair_glyph(int a, int b)
{
    int k, i;
    glyph_t *g;
    if (a < 0x20 || a > 0x7e) a = '?';
    if (b < 0x20 || b > 0x7e) b = '?';
    k = (a - 0x20) * 95 + (b - 0x20);
    if (g_pair[k]) return g_pair[k] - 1;
    if (g_ngl >= MAXGL || !g_half) return 0;
    g = &g_gl[g_ngl];
    memset(g, 0, sizeof *g);
    for (i = 0; i < 8; i++) { g->m[i] = (uint8_t)(g_half[(a - 0x20) * 24 + i] | (g_half[(b - 0x20) * 24 + i] >> 4)); g->dots = (uint8_t)(g->dots + popc8(g->m[i])); }
    for (i = 0; i < 16; i++) g->hi[i] = (uint16_t)((g_half[(a - 0x20) * 24 + 8 + i] << 8) | g_half[(b - 0x20) * 24 + 8 + i]);
    g_pair[k] = (uint16_t)(++g_ngl);
    return g_ngl - 1;
}
static int code_glyph(uint8_t a, uint8_t b) { int g = g_code2g[(a << 8) | b]; return g ? g - 1 : 0; }   /* 無い字は表の先頭（□） */

/* 1 枠（8x8）ずつに分ける: v >= 0 = 字形の番号, -1 = 改行, -2 = 行頭へ, -0x100 - nn = ゲームの字形 nn */
static int to_cells(const char *s, int *c, int max)
{
    const uint8_t *p = (const uint8_t*)s;
    int n = 0;
    while (*p && n < max) {
        if (IS_LEAD(*p) && IS_TRAIL(p[1])) { c[n++] = code_glyph(p[0], p[1]); p += 2; }
        else if (*p == 2 && p[1]) { c[n++] = -0x100 - p[1]; p += 2; }
        else if (*p == '\n') { c[n++] = -1; p++; }
        else if (*p == '\r') { c[n++] = -2; p++; }
        else if (*p < 0x20 || *p > 0x7f) p++;        /* 0x7f = 語を切らない半角の空白（英字だけの語を日本語の字形で描く印にもなる） */
        else if (p[1] >= 0x20 && p[1] <= 0x7f) { c[n++] = pair_glyph(p[0] == 0x7f ? 0x20 : p[0], p[1] == 0x7f ? 0x20 : p[1]); p += 2; }
        else { c[n++] = pair_glyph(p[0] == 0x7f ? 0x20 : p[0], ' '); p++; }
    }
    return n;
}
static int has_jp(const char *s) { for (; *s; s++) if (*s == 0x7f || (IS_LEAD((uint8_t)*s) && IS_TRAIL((uint8_t)s[1]))) return 1; return 0; }

typedef struct { const char *en, *ja; uint32_t h1, h2; uint8_t fl, ep; } tr_t2;
static tr_t2 *g_tr2;
static uint32_t *g_trh, g_ntr2, g_trmask;
static uint32_t hash_s(const char *s) { uint32_t h = 2166136261u; while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return h; }
static void load_tr(const uint8_t *d)
{
    uint32_t n = *(const uint32_t*)d, i, k;
    const char *p = (const char*)d + 4;
    g_tr2 = (tr_t2*)calloc(n + 1, sizeof(tr_t2));
    for (g_trmask = 1023; g_trmask < n * 3; g_trmask = g_trmask * 2 + 1) ;
    g_trh = (uint32_t*)calloc(g_trmask + 1, 4);
    for (i = 0; i < n; i++) {
        tr_t2 *t = &g_tr2[i];
        t->fl = (uint8_t)*p++; t->ep = (uint8_t)*p++;
        if (t->fl & 4) { t->en = p; p += strlen(p) + 1; }
        else { t->h1 = *(const uint32_t*)p; t->h2 = *(const uint32_t*)(p + 4); p += 8; }
        t->ja = p; p += strlen(p) + 1;
        if (t->fl & 4) continue;
        for (k = t->h1 & g_trmask; g_trh[k]; k = (k + 1) & g_trmask) ;
        g_trh[k] = i + 1;
    }
    g_ntr2 = n;
}
typedef struct { const char *p; int n; } arg_t;
static int fmt_match(const char *f, const char *s, arg_t *arg, int na)
{
    for (;;) {
        if (*f == '%' && (f[1] == 's' || f[1] == 'd')) {
            int n, r;
            if (na >= 8) return -1;
            if (f[1] == 's') {
                for (n = 0; ; n++) {
                    arg[na].p = s; arg[na].n = n;
                    r = fmt_match(f + 2, s + n, arg, na + 1);
                    if (r >= 0) return r;
                    if (!s[n]) return -1;
                }
            }
            for (n = 0; s[n] >= '0' && s[n] <= '9'; n++) ;
            if (!n) return -1;
            arg[na].p = s; arg[na].n = n; na++; s += n; f += 2;
            continue;
        }
        if (*f != *s) return -1;
        if (!*f) return na;
        f++; s++;
    }
}
static int tr_find(const char *s, uint8_t want, char *o, int cap, uint8_t *fl)
{
    uint32_t h1 = hash_s(s), h2 = crc32((const uint8_t*)s, (uint32_t)strlen(s)), k;
    for (k = h1 & g_trmask; g_trh[k]; k = (k + 1) & g_trmask) {
        const tr_t2 *t = &g_tr2[g_trh[k] - 1];
        if (t->h1 == h1 && t->h2 == h2 && (t->ep & (1 << g_ep)) && (t->fl & 8) == want) { lstrcpynA(o, t->ja, cap); *fl = t->fl; return 1; }
    }
    return 0;
}
/* s の訳を o に入れる。訳があれば 1。同じ英文でも前の行によって訳が変わるものは、旗 8 で「前の行 \\x01 行」を鍵にする */
static int tr_text(const char *s, char *o, int cap, uint8_t *fl)
{
    static char prev[512], cur[512];
    char two[1030];
    uint32_t k;
    uint8_t em = (uint8_t)(1 << g_ep);
    *fl = 0;
    if (g_ntr2) {
        if (strcmp(s, cur)) { lstrcpynA(prev, cur, sizeof prev); lstrcpynA(cur, s, sizeof cur); }
        wsprintfA(two, "%s\x01", prev);
        lstrcatA(two, cur);
        if (tr_find(two, 8, o, cap, fl) || tr_find(s, 0, o, cap, fl)) return 1;
        for (k = 0; k < g_ntr2; k++) {
            const tr_t2 *t = &g_tr2[k];
            arg_t a[8];
            int na, n = 0;
            const char *j;
            if (!(t->fl & 4) || !(t->ep & em)) continue;
            na = fmt_match(t->en, s, a, 0);
            if (na < 0) continue;
            for (j = t->ja; *j && n < cap - 1; ) {
                if (*j == '%' && j[1] >= '1' && j[1] <= '8') {
                    int q = j[1] - '1', i;
                    if (q < na) for (i = 0; i < a[q].n && n < cap - 1; i++) o[n++] = a[q].p[i];
                    j += 2;
                } else o[n++] = *j++;
            }
            o[n] = 0;
            *fl = t->fl;
            return 1;
        }
    }
    lstrcpynA(o, s, cap);
    return 0;
}

static const uint8_t *g_blob;
static uint32_t g_blob_len;
static int load_blob(HMODULE self)
{
    HRSRC r = FindResourceA(self, MAKEINTRESOURCEA(IDR_PATCH), (LPCSTR)RT_RCDATA);
    const uint8_t *p, *psec = NULL;
    uint32_t ns, i, k;
    int j;
    if (!r) return 0;
    g_blob = (const uint8_t*)LockResource(LoadResource(self, r));
    g_blob_len = SizeofResource(self, r);
    if (!g_blob || g_blob_len < 8 || memcmp(g_blob, "KNJ1", 4)) return 0;
    ns = *(const uint32_t*)(g_blob + 4);
    p = g_blob + 8;
    for (i = 0; i < ns; i++) {
        uint8_t t = p[0];
        uint32_t len = *(const uint32_t*)(p + 1);
        const uint8_t *d = p + 5;
        if (t == 'G') {
            uint32_t n = *(const uint32_t*)d;
            const uint8_t *q = d + 4;
            for (k = 0; k < n && k < MAXGL; k++, q += 42) {
                memcpy(g_gl[k].m, q + 2, 8);
                memcpy(g_gl[k].hi, q + 10, 32);
                for (j = 0; j < 8; j++) g_gl[k].dots = (uint8_t)(g_gl[k].dots + popc8(g_gl[k].m[j]));
                g_code2g[(q[0] << 8) | q[1]] = (uint16_t)(k + 1);
            }
            g_ngl = g_ngl0 = (int)k;
        } else if (t == 'H') g_half = d;
        else if (t == 'P') psec = d;
        else if (t == 'T') load_tr(d);
        else if (t == 'D') g_dsec = d;
        else if (t == 'V') g_vsec = d;
        else if (t == 'F') g_fsec = d;
        else if (t == 'X') g_xsec = d;
        else if (t == 'S') g_ssec = d;
        p = d + len;
    }
    if (psec) for (k = 0; k < *(const uint32_t*)psec; k++) {
        const uint8_t *q = psec + 4 + k * 3;
        glyph_register(q[0] ? pair_glyph(q[1], q[2]) : code_glyph(q[1], q[2]));
    }
    return g_ngl > 0;
}

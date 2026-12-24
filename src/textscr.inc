/* ------------------------------------------------------- テキスト画面（80x25、kn_jp.c から #include する）
 * キーン 4・5 の起動画面など。画面のメモリ（B800）から英文を探し、描き終わった画面の上に 16x16 の字で描き直す。
 * 地と字の色は、その場所の点の色から採る（見えない色のときは何もしない） */
#define TW 640
#define TH 400
static int text_draw(uint32_t *o, uint32_t p4, const int *oy, int col, int row, int n, const char *ja, int centre)
{
    int c[80], k = to_cells(ja, c, 80), i, r, d, x0, w, y = row * 16;
    uint32_t bg, fg = 0;
    if (centre) { x0 = col + n / 2 - k; w = k * 2; if (w < n) w = n; else col = x0; } else { x0 = col; w = k * 2 > n ? k * 2 : n; }
    if (x0 < 0 || col < 0 || col + w > 80) return 0;
    bg = o[oy[y] * p4 + col * 8];
    for (r = 0, d = 0; r < 16 && !d; r++)
        for (i = 0; i < n * 8 && !d; i++) { uint32_t v = o[oy[y + r] * p4 + col * 8 + (centre && k * 2 > n ? (k * 2 - n) * 4 : 0) + i]; if (v != bg) { fg = v; d = 1; } }
    if (!d) return 0;
    for (r = 0; r < 16; r++) {
        int Y;
        for (Y = oy[y + r]; Y < oy[y + r + 1]; Y++) {
            uint32_t *q = o + Y * p4;
            for (i = 0; i < w * 8; i++) q[col * 8 + i] = bg;
            for (i = 0; i < k; i++) if (c[i] >= 0) for (d = 0; d < 16; d++) if (g_gl[c[i]].hi[r] & (0x8000 >> d)) q[x0 * 8 + i * 16 + d] = fg;
        }
    }
    return 1;
}
static int text_frame(const uint16_t *changed)
{
    static int oy[TH + 1];
    char s[25][81];
    const uint8_t *p = g_xsec;
    uint32_t k;
    int r, c, hit = 0, want = 0;
    if (!p || g_ep < 4 || U32AT(A_OUTMODE) != 3 || U32AT(A_CACHEPITCH) != TW || (rb(0x449) & 0x7f) != 3) return 0;
    for (r = 0; r < 25; r++) {
        for (c = 0; c < 80; c++) { s[r][c] = (char)rb(0xb8000 + (uint32_t)(r * 80 + c) * 2); if (!s[r][c]) s[r][c] = ' '; }
        s[r][80] = 0;
    }
    for (k = *(const uint32_t*)p, p += 4; k; k--) {
        int fl = p[0], ep = p[1], n;
        const char *en = (const char*)p + 2, *ja = en + strlen(en) + 1;
        p = (const uint8_t*)ja + strlen(ja) + 1;
        if (!(ep & (1 << g_ep))) continue;
        n = (int)strlen(en);
        for (r = 0; r < 25; r++) {
            const char *q = strstr(s[r], en);
            if (!q) continue;
            if (!want) { want = 1; if (!out_rows(changed, TH, 1, oy)) return 1; }
            hit |= text_draw((uint32_t*)g_fbuf, g_fpitch / 4, oy, (int)(q - s[r]), r, n, ja, fl & 1);
        }
    }
    (void)hit;
    return want;
}

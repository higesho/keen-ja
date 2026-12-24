/* ------------------------------------------------------------ 圧縮をほどいた写しを作る（kn_jp.c から #include する） */
/* LZEXE 0.91 をほどいて、ふつうの EXE にする */
static uint8_t *unlz(const uint8_t *b, uint32_t n, uint32_t *outn)
{
    const uint16_t *h = (const uint16_t*)b;
    uint32_t info, p, cap = 0x90000, on = 0, r, nrel = 0, hp, tot, k;
    uint16_t bits, seg = 0, off = 0;
    int cnt = 16, ok = 0, mn;
    uint8_t *o, *e;
    const uint16_t *I;
    uint16_t (*rel)[2];
    if (n < 0x40 || h[0] != 0x5a4d || memcmp(b + 0x1c, "LZ91", 4)) return NULL;
    info = (uint32_t)(h[4] + h[11]) * 16;
    if (info + 0x160 > n) return NULL;
    I = (const uint16_t*)(b + info);
    if ((uint32_t)I[4] * 16 > info) return NULL;
    p = info - (uint32_t)I[4] * 16;
    o = (uint8_t*)malloc(cap + 0x200);
    rel = (uint16_t(*)[2])malloc(4 * 20000);
    bits = *(const uint16_t*)(b + p); p += 2;
#define BIT(v) do { v = bits & 1; if (--cnt == 0) { bits = *(const uint16_t*)(b + p); p += 2; cnt = 16; } else bits >>= 1; } while (0)
    while (p + 4 < n && on < cap) {
        int v, w, len;
        int32_t d;
        BIT(v);
        if (v) { o[on++] = b[p++]; continue; }
        BIT(v);
        if (!v) {
            BIT(v); BIT(w);
            len = v * 2 + w + 2;
            d = (int32_t)(b[p++] | 0xff00) - 0x10000;
        } else {
            int t = b[p + 1];
            d = (int32_t)(b[p] | ((t & ~7) << 5) | 0xe000) - 0x10000; p += 2;
            len = (t & 7) + 2;
            if (len == 2) {
                len = b[p++];
                if (!len) { ok = 1; break; }
                if (len == 1) continue;
                len++;
            }
        }
        if ((int32_t)on + d < 0) break;
        while (len-- && on < cap) { o[on] = o[(int32_t)on + d]; on++; }
    }
#undef BIT
    r = info + 0x158;
    while (ok) {
        uint32_t s;
        if (r + 3 > n || nrel >= 20000) { ok = 0; break; }
        s = b[r++];
        if (!s) {
            s = *(const uint16_t*)(b + r); r += 2;
            if (!s) { seg = (uint16_t)(seg + 0x0fff); continue; }
            if (s == 1) break;
        }
        s += off;
        seg = (uint16_t)(seg + (s >> 4));
        off = (uint16_t)(s & 15);
        rel[nrel][0] = off; rel[nrel][1] = seg; nrel++;
    }
    if (!ok) { free(o); free(rel); return NULL; }
    hp = ((0x1c + 4 * nrel + 15) / 16 + 31) / 32 * 32;
    tot = hp * 16 + on;
    mn = (int)h[5] - I[5] - (I[6] + 15) / 16 - 9;
    if (mn < 0 || !h[6]) mn = 0;
    e = (uint8_t*)calloc(1, tot + 16);
    {
        uint16_t hd[14] = {0x5a4d, (uint16_t)(tot % 512), (uint16_t)((tot + 511) / 512), (uint16_t)nrel, (uint16_t)hp, (uint16_t)mn, 0xffff, I[3], I[2], 0, I[0], I[1], 0x1c, 0};
        memcpy(e, hd, 28);
    }
    for (k = 0; k < nrel; k++) memcpy(e + 0x1c + 4 * k, rel[k], 4);
    memcpy(e + hp * 16, o, on);
    free(o); free(rel);
    *outn = tot;
    return e;
}

/* 差分（{u16 飛ばす数, u16 続く数, その数だけの XOR}…）を当てる */
static void apply_xor(uint8_t *d, uint32_t n, const uint8_t *x, uint32_t xn)
{
    uint32_t at = 0, i = 0, k;
    while (i + 4 <= xn) {
        uint32_t s = *(const uint16_t*)(x + i), c = *(const uint16_t*)(x + i + 2);
        i += 4; at += s;
        for (k = 0; k < c && at < n && i < xn; k++) d[at++] ^= x[i++];
    }
}

/* キーン 1 の EGALATCH の圧縮（{u32 長さ, u16 最大ビット数} の後に、上の位からの 9〜12 ビットの LZW） */
static uint8_t *unlzw(const uint8_t *s, uint32_t n, uint32_t want)
{
    static uint16_t pre[4097], len[4097];
    static uint8_t ch[4097];
    uint32_t acc = 0, i = 6, on = 0, nx = 258, mb = s[4], w = 9, first = 1;
    int nb = 0;
    uint16_t pc = 0;
    uint8_t *o;
    if (n < 8 || *(const uint32_t*)s != want || mb < 9 || mb > 12) return NULL;
    o = (uint8_t*)malloc(want + 4100);
    for (;;) {
        uint32_t c, k, l;
        while (nb < (int)w) { acc = (acc << 8) | (i < n ? s[i] : 0); i++; nb += 8; if (i > n + 4) goto bad; }
        c = (acc >> (nb - w)) & ((1u << w) - 1); nb -= (int)w;
        if (c == 257 || on >= want) break;
        if (c == 256 || c > nx) goto bad;
        l = c < 256 ? 1 : c == nx ? (pc < 256 ? 1u : len[pc]) + 1 : len[c];
        for (k = c == nx ? pc : c, on += l, l = on - (c == nx); ; k = pre[k]) { if (k < 256) { o[--l] = (uint8_t)k; break; } o[--l] = ch[k]; }
        if (c == nx) o[on - 1] = o[l];
        if (!first) {
            if (nx < (1u << mb)) { pre[nx] = pc; ch[nx] = o[l]; len[nx] = (uint16_t)((pc < 256 ? 1 : len[pc]) + 1); nx++; }
            if (nx == (1u << w) - 1 && w < mb) w++;
        }
        first = 0; pc = (uint16_t)c;
    }
    if (on == want) return o;
bad:
    free(o);
    return NULL;
}
static uint32_t lzw(const uint8_t *s, uint32_t n, uint32_t mb, uint8_t *o)
{
    uint16_t *tab = (uint16_t*)calloc(4096 * 256, 2);          /* (符号, 次の字) → 新しい符号 */
    uint32_t i, on = 6, dn = 258, en = 258, w = 9, cur, acc = 0, cnt = 0;
    int nb = 0;
    *(uint32_t*)o = n; o[4] = (uint8_t)mb; o[5] = 0;
#define PUTC(c) do { acc = (acc << w) | (c); nb += (int)w; while (nb >= 8) { o[on++] = (uint8_t)(acc >> (nb - 8)); nb -= 8; } \
        if (cnt++) { if (dn < (1u << mb)) dn++; if (dn == (1u << w) - 1 && w < mb) w++; } } while (0)
    for (cur = s[0], i = 1; i < n; i++) {
        uint16_t t = tab[cur * 256 + s[i]];
        if (t) { cur = t; continue; }
        PUTC(cur);
        if (en < (1u << mb)) tab[cur * 256 + s[i]] = (uint16_t)en++;
        cur = s[i];
    }
    PUTC(cur); PUTC(257u);
    if (nb) o[on++] = (uint8_t)(acc << (8 - nb));
#undef PUTC
    free(tab);
    return on;
}

/* ------------------------------------------------------------ キーン 4・5 の絵の書庫（EGAGRAPH）
 * 位置の表（3 バイトの昇順）とハフマンの符号表は EXE の中にある。訳した塊を入れ替えて書庫を作り直し、表も書き換える */
static uint32_t g24(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16); }
static int unhuff(const uint8_t *tree, const uint8_t *s, uint32_t sn, uint8_t *o, uint32_t on)
{
    uint32_t i, k = 0;
    int node = 254, bt;
    if (!on) return 1;
    for (i = 0; i < sn; i++)
        for (bt = 0; bt < 8; bt++) {
            int v = *(const uint16_t*)(tree + node * 4 + ((s[i] >> bt) & 1) * 2);
            if (v < 256) { o[k++] = (uint8_t)v; node = 254; if (k == on) return 1; }
            else { node = v - 256; if (node > 254) return 0; }
        }
    return 0;
}
static uint32_t g_hufc[256];
static uint8_t g_hufl[256];
static void huff_walk(const uint8_t *tree, int node, uint32_t code, int len)
{
    int i;
    for (i = 0; i < 2; i++) {
        int v = *(const uint16_t*)(tree + node * 4 + i * 2);
        uint32_t c = code | ((uint32_t)i << len);
        if (len > 30) return;
        if (v < 256) { g_hufc[v] = c; g_hufl[v] = (uint8_t)(len + 1); } else if (v - 256 <= 254) huff_walk(tree, v - 256, c, len + 1);
    }
}
static uint32_t huff(const uint8_t *s, uint32_t n, uint8_t *o)
{
    uint64_t acc = 0;
    uint32_t i, k = 0;
    int nb = 0;
    for (i = 0; i < n; i++) {
        acc |= (uint64_t)g_hufc[s[i]] << nb; nb += g_hufl[s[i]];
        while (nb >= 8) { o[k++] = (uint8_t)acc; acc >>= 8; nb -= 8; }
    }
    if (nb) o[k++] = (uint8_t)acc;
    return k;
}
static int is_tree(const uint8_t *p)
{
    static uint8_t seen[510];
    int i;
    memset(seen, 0, sizeof seen);
    for (i = 0; i < 510; i++) { int v = *(const uint16_t*)(p + i * 2); if (v >= 510 || seen[v]) return 0; seen[v] = 1; }
    return 1;
}
static uint8_t *make_graph(uint8_t *exe, uint32_t en, const uint8_t *d, uint32_t n, uint32_t *outn)
{
    uint32_t e, head = 0, cnt = 0, k, i, op = 0, nrep = 0;
    const uint8_t *tree = NULL, *v;
    uint8_t *o, *tmp;
    if (!g_vsec) return NULL;
    for (e = 3; e + 3 < en; e++) {
        uint32_t last = n, c = 0;
        if (g24(exe + e) != n) continue;
        for (k = e; k >= 3; ) {
            uint32_t t = g24(exe + k - 3);
            if (t != 0xffffff && t > last) break;
            if (t != 0xffffff) last = t;
            k -= 3; c++;
            if (!t) break;
        }
        if (!last && c > cnt) { cnt = c; head = k; }
    }
    if (cnt < 100) { dbg("graph: header not found\n"); return NULL; }
    tmp = (uint8_t*)malloc(0x20000);
    o = (uint8_t*)malloc(n * 2 + 0x40000);
    /* 訳す塊の 1 つを展開して CRC の合う符号表を採る */
#define HEAD(i) g24(exe + head + 3 * (i))
    for (v = g_vsec + 4, i = 0; i < *(const uint32_t*)g_vsec && !tree; i++) {
        uint32_t ch = *(const uint16_t*)(v + 2), crc = *(const uint32_t*)(v + 4), len = *(const uint32_t*)(v + 8);
        if (v[0] == g_ep && ch < cnt && HEAD(ch) != 0xffffff && len < 0x20000) {
            for (e = 0; e + 1020 < en; e++)
                if (exe[e + 1] < 2 && exe[e + 3] < 2 && exe[e + 5] < 2 && is_tree(exe + e) &&
                    unhuff(exe + e, d + HEAD(ch) + 4, n - HEAD(ch) - 4, tmp, len) && crc32(tmp, len) == crc) { tree = exe + e; break; }
            if (!tree) break;
        }
        v += 16 + *(const uint32_t*)(v + 12);
    }
    if (!tree) { dbg("graph: tree not found\n"); free(tmp); free(o); return NULL; }
    huff_walk(tree, 254, 0, 0);
    for (i = 0; i < cnt; i++) {
        uint32_t a = HEAD(i), b, q, len = 0;
        const uint8_t *rep = NULL;
        if (a == 0xffffff) continue;
        for (k = i + 1; k < cnt && HEAD(k) == 0xffffff; k++) ;
        b = k < cnt ? HEAD(k) : n;
        for (v = g_vsec + 4, q = 0; q < *(const uint32_t*)g_vsec; q++) {
            if (v[0] == g_ep && *(const uint16_t*)(v + 2) == i) { rep = v; break; }
            v += 16 + *(const uint32_t*)(v + 12);
        }
        exe[head + 3 * i] = (uint8_t)op; exe[head + 3 * i + 1] = (uint8_t)(op >> 8); exe[head + 3 * i + 2] = (uint8_t)(op >> 16);
        if (rep) {
            uint32_t ol = *(const uint32_t*)(rep + 8), xl = *(const uint32_t*)(rep + 12);
            if (rep[1] == 2) {               /* 小タイル: 長さの前書きがない */
                if (unhuff(tree, d + a, b - a, tmp, ol) && crc32(tmp, ol) == *(const uint32_t*)(rep + 4)) { apply_xor(tmp, ol, rep + 16, xl); len = ol; }
                else dbg("graph: tile %u differs\n", i);
            } else if (b - a > 4 && *(const uint32_t*)(d + a) == ol && unhuff(tree, d + a + 4, b - a - 4, tmp, ol) && crc32(tmp, ol) == *(const uint32_t*)(rep + 4)) {
                if (rep[1] == 0) { apply_xor(tmp, ol, rep + 16, xl); len = ol; } else { memcpy(tmp, rep + 16, xl); len = xl; }
            } else dbg("graph: chunk %u differs\n", i);
        }
        if (len) { if (rep[1] != 2) { *(uint32_t*)(o + op) = len; op += 4; } op += huff(tmp, len, o + op); nrep++; }
        else { memcpy(o + op, d + a, b - a); op += b - a; }
    }
    exe[head + 3 * cnt] = (uint8_t)op; exe[head + 3 * cnt + 1] = (uint8_t)(op >> 8); exe[head + 3 * cnt + 2] = (uint8_t)(op >> 16);
#undef HEAD
    free(tmp);
    dbg("graph: %u chunks, %u replaced, %u -> %u bytes\n", cnt, nrep, n, op);
    *outn = op;
    return o;
}

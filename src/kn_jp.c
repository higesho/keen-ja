/*
 * コマンダー・キーン 1〜5 日本語化パッチ（実行時部分）
 * DOSBox に winmm.dll の代理として読み込まれる。ゲームのファイルは書き換えない。
 * DOSBox の中の番地も、ゲームの差し込み先も、バイト列の型で探す（版が違っても動くように）。
 *
 *  - KEENn.EXE: 圧縮（LZEXE）をほどき、文字を描く関数の入口を DOSBox のコールバック（FE 38 nn 00）に替えた写しを渡す
 *  - 文字を描く関数は、渡された英文を訳の表で引いて日本語（2 バイトの符号、8x8 の字）を描く。
 *    ゲームの側の文字列は変えないので、比較やセーブデータに影響しない
 *  - キーン 4・5 の読み物と、文字の入った絵は、書庫（EGAGRAPH）の写しに入れて渡す
 *  - 画面に出ている 8x8 の日本語の字を 1 コマごとに探し、2 倍に拡大した画面に 16x16 の字で描き直す（scan.inc）
 * 写しは %LOCALAPPDATA%\CommanderKeen_JP に作る。
 */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <stdarg.h>
#undef small
#include "resource.h"

void proxy_init(void);
#ifdef KN_TEST
void testio_init(void);
#endif

static char g_dir[MAX_PATH];
#ifndef KN_TEST
#define dbg(...) ((void)0)
#else
static FILE *g_log;
static int g_logon;
static void dbg(const char *fmt, ...)
{
    va_list ap;
    if (!g_logon) return;
    if (!g_log) {
        char p[MAX_PATH];
        wsprintfA(p, "%s\\log.txt", g_dir);
        g_log = fopen(p, "a");
        if (!g_log) return;
    }
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fflush(g_log);
}
#endif

#include "dbx.inc"

static int g_enabled, g_hires;
static CRITICAL_SECTION g_cs;
static uint32_t crc32(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xffffffffu, k;
    while (n--) { c ^= *p++; for (k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1))); }
    return ~c;
}

#include "text.inc"
#include "scan.inc"
#include "textscr.inc"
#include "util.inc"
#include "pack.inc"
#include "game.inc"

/* ------------------------------------------------------------ 写し */
static char g_graph[MAX_PATH];           /* 作り直した EGAGRAPH */
/* 中身が同じ写しがもうあれば書かない */
static int put_copy(const char *path, const uint8_t *b, uint32_t n)
{
    uint32_t on;
    uint8_t *o = read_all(path, &on);
    int same = o && on == n && !memcmp(o, b, n);
    free(o);
    return same || write_all(path, b, n);
}
static const char *patched_exe(const char *path, char *buf)
{
    uint32_t n, m, gn, on;
    uint8_t *b = read_all(path, &n), *e, *g, *o;
    char gp[MAX_PATH];
    if (!b) return NULL;
    e = unlz(b, n, &m);
    if (!e && n > 0x20 && b[0] == 'M' && b[1] == 'Z') { e = b; b = NULL; m = n; }
    free(b);
    if (!e) return NULL;
    if (!patch_code(e, (int)m)) { free(e); return NULL; }
    g_graph[0] = 0;
    if (g_ep >= 4) {
        lstrcpynA(gp, path, MAX_PATH - 16);
        wsprintfA(gp + (base_name(gp) - gp), "EGAGRAPH.CK%d", g_ep);
        g = read_all(gp, &gn);
        if (g) {
            uint8_t *e2 = (uint8_t*)malloc(m);
            memcpy(e2, e, m);
            o = make_graph(e2, m, g, gn, &on);
            if (o) {
                wsprintfA(g_graph, "%s\\EGAGRAPH.CK%d", g_dir, g_ep);
                if (put_copy(g_graph, o, on)) memcpy(e, e2, m); else g_graph[0] = 0;
                free(o);
            }
            free(e2); free(g);
        }
    }
    wsprintfA(buf, "%s\\KEEN%d.EXE", g_dir, g_ep);
    if (!put_copy(buf, e, m)) { free(e); return NULL; }
    free(e);
    return buf;
}
/* 'F' 節: 文字の入った絵のファイル（キーン 1〜3）の差分 */
static const char *patched_file(const char *path, char *buf)
{
    const uint8_t *p = g_fsec;
    uint32_t n, k, crc;
    uint8_t *b;
    if (!p || !(b = read_all(path, &n))) return NULL;
    crc = crc32(b, n);
    for (k = *(const uint32_t*)p, p += 4; k; k--) {
        const uint32_t *h = (const uint32_t*)p;
        if (h[0] == crc && h[1] == n) {
            if (h[2] != n) {                 /* 圧縮されている: ほどいて直して、また圧縮する */
                uint8_t *q = unlzw(b, n, h[2]), *z, *t;
                uint32_t zn;
                if (!q) { dbg("latch: cannot unpack\n"); break; }
                apply_xor(q, h[2], p + 16, h[3]);
                z = (uint8_t*)malloc(h[2] * 2 + 64);
                zn = lzw(q, h[2], b[4], z);
                t = unlzw(z, zn, h[2]);
                k = t && !memcmp(t, q, h[2]);
                dbg("latch: %u -> %u bytes %s\n", n, zn, k ? "ok" : "BAD");
                free(t); free(q); free(b);
                b = z; n = zn;
                if (!k) break;
            } else apply_xor(b, n, p + 16, h[3]);
            wsprintfA(buf, "%s\\%s", g_dir, base_name(path));
            k = put_copy(buf, b, n);
            free(b);
            return k ? buf : NULL;
        }
        p += 16 + h[3];
    }
    free(b);
    return NULL;
}
static FILE *__cdecl hook_fopen(const char *name, const char *mode)
{
    char buf[MAX_PATH];
    const char *pp = NULL, *bn;
    FILE *f;
    int ln = name ? lstrlenA(name) : 0;
    if (g_hires && ln > 5 && !_stricmp(name + ln - 5, ".conf") && mode && mode[0] == 'r' && !strchr(mode, '+')) {
        pp = conf_path(name, buf);
        if (pp && (f = real_fopen(pp, mode)) != NULL) return f;
        return real_fopen(name, mode);
    }
    if (!g_enabled || ln < 5 || !mode || mode[0] != 'r') return real_fopen(name, mode);
    bn = base_name(name);
    EnterCriticalSection(&g_cs);
    if (!_strnicmp(bn, "KEEN", 4) && !_stricmp(name + ln - 4, ".EXE")) pp = patched_exe(name, buf);
    else if (!_strnicmp(bn, "EGAGRAPH.CK", 11)) { if (g_graph[0]) pp = g_graph; }
    else if (!_strnicmp(bn, "EGALATCH.CK", 11) || !_strnicmp(bn, "EGASPRIT.CK", 11)) pp = patched_file(name, buf);
    LeaveCriticalSection(&g_cs);
    if (pp && (f = real_fopen(pp, "rb")) != NULL) { dbg("redirect %s (%s)\n", name, mode); return f; }
    return real_fopen(name, mode);
}

#ifdef KN_TEST
#include "testdbg.inc"
void kn_testmem(int op, uint32_t a, uint32_t v)
{
    if (op == 22) {                     /* いまの CPU の位置とスタックを記録 */
        int i;
        dbg("cpu cs %05x ip %04x ss %05x sp %04x bp %04x ds %05x es %05x ax %04x bx %04x cx %04x dx %04x si %04x di %04x\n", PHYS_CS, R_IP, PHYS_SS, R_SP, R_BP, PHYS_DS, PHYS_ES, R_AX, R_BX, R_CX, R_DX, R_SI, R_DI);
        for (i = 0; i < 40; i++) dbg("%04x ", rw(PHYS_SS + ((R_SP + i * 2) & 0xffff)));
        dbg("\n code ");
        for (i = -16; i < 24; i++) dbg("%02x ", rb(PHYS_CS + ((R_IP + i) & 0xffff)));
        dbg("\n");
        return;
    }
    if (op == 21) { if (a < 0x9ffff) ww(a, (uint16_t)v); return; }
    {
        char p[MAX_PATH];
        uint8_t *m = (uint8_t*)malloc(0xa0000);
        uint32_t i;
        for (i = 0; i < 0xa0000; i++) m[i] = rb(i);
        wsprintfA(p, "%s\\mem.bin", g_dir);
        write_all(p, m, 0xa0000);
        free(m);
    }
}
#include "testframe.inc"
#endif

static void init(HMODULE self)
{
    char la[MAX_PATH];
#ifdef KN_TEST
    char v[8];
#endif
    HMODULE crt;
    InitializeCriticalSection(&g_cs);
    if (!GetEnvironmentVariableA("LOCALAPPDATA", la, MAX_PATH)) return;
    wsprintfA(g_dir, "%s\\CommanderKeen_JP", la);
#ifdef KN_TEST
    g_logon = GetEnvironmentVariableA("KN_LOG", v, sizeof v) > 0;
    g_nohi = GetEnvironmentVariableA("KN_NOHI", v, sizeof v) > 0;
    if (GetEnvironmentVariableA("KN_DIR", la, MAX_PATH)) lstrcpyA(g_dir, la);
#endif
    CreateDirectoryA(g_dir, NULL);
    if (!find_dosbox()) { dbg("unknown DOSBox build\n"); return; }
    crt = GetModuleHandleA("msvcrt.dll");
    if (!crt) return;
    real_fopen = (fopen_t)GetProcAddress(crt, "fopen");
    if (!real_fopen) return;
#ifdef KN_TEST
    testdbg_init();
#endif
    if (!load_blob(self)) { dbg("no patch data\n"); return; }
    if (!hook_iat()) { dbg("fopen import not found\n"); return; }
#ifdef KN_TEST
    if (GetEnvironmentVariableA("KN_NOJP", v, sizeof v) > 0) return;
#endif
    g_enabled = 1;
    hires_init();
    dbg("Commander Keen JP active, %d glyphs, %u strings\n", g_ngl, g_ntr2);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r)
{
    (void)r;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        proxy_init();
        init(h);
#ifdef KN_TEST
        testio_init();
#endif
    }
    return TRUE;
}

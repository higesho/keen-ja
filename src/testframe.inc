static void test_frame(const uint16_t *changed, int ok)
{
    static int nf;
    char rq[MAX_PATH], ob[MAX_PATH];
    FILE *f;
    if ((nf++ % 700) == 0) dbg("frame %d: ok %d changed %d,%d pitch %u size %u op %u in %u out %u cpitch %u asp %u vis %d/%d\n", nf, ok,
        changed ? changed[0] : -1, changed ? changed[1] : -1, g_fpitch, U32AT(A_SIZE), U32AT(A_OP), U32AT(A_INMODE), U32AT(A_OUTMODE), U32AT(A_CACHEPITCH), A_ASPECT ? *(const uint8_t*)(uintptr_t)A_ASPECT : 0, g_nvis, g_non);
    if (nf % 10) return;
    wsprintfA(rq, "%s\\src.req", g_dir);      /* 拡大前の画面（色番号 320x200）と色表 */
    if (GetFileAttributesA(rq) != INVALID_FILE_ATTRIBUTES) {
        int i;
        wsprintfA(ob, "%s\\src.bin", g_dir);
        if ((f = fopen(ob, "wb")) != NULL) { fwrite((const void*)(uintptr_t)A_SRCCACHE, 1, SW * SH, f); fwrite(g_lut, 4, 256, f); fclose(f); }
        for (i = 0; i < g_nvis; i++) dbg("vis %d,%d g %d col %d dots %d on %d\n", g_vis[i].x, g_vis[i].y, g_vis[i].g, g_vis[i].col, g_gl[g_vis[i].g].dots, g_vis[i].on);
        DeleteFileA(rq);
    }
}

/* ------------------------------------------------------------ 写しを作る */
typedef FILE *(__cdecl *fopen_t)(const char *, const char *);
static fopen_t real_fopen;
static uint8_t *read_all(const char *path, uint32_t *len)
{
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    DWORD n, got;
    uint8_t *b;
    if (h == INVALID_HANDLE_VALUE) return NULL;
    n = GetFileSize(h, NULL);
    b = (uint8_t*)malloc(n ? n : 1);
    if (!ReadFile(h, b, n, &got, NULL) || got != n) { CloseHandle(h); free(b); return NULL; }
    CloseHandle(h);
    *len = n;
    return b;
}
static int write_all(const char *path, const uint8_t *b, uint32_t n)
{
    char tmp[MAX_PATH];
    HANDLE h;
    DWORD w;
    wsprintfA(tmp, "%s.tmp", path);
    h = CreateFileA(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    if (!WriteFile(h, b, n, &w, NULL) || w != n) { CloseHandle(h); return 0; }
    CloseHandle(h);
    DeleteFileA(path);
    return MoveFileA(tmp, path);
}
static const char *base_name(const char *p)
{
    const char *b = p, *q;
    for (q = p; *q; q++) if (*q == '\\' || *q == '/' || *q == ':') b = q + 1;
    return b;
}
/* ------------------------------------------------------------ DOSBox の設定ファイル
 * 日本語の字は拡大後の画面に描くので、拡大なし（scaler=none）だけ normal2x にした写しを渡す。元のファイルはそのまま */
static void lower_word(const char *s, char *d, int n)
{
    int i = 0;
    while (*s == ' ' || *s == '\t') s++;
    while (*s && *s != ' ' && *s != '\t' && *s != '\r' && *s != '\n' && *s != '#' && i < n - 1) d[i++] = (char)tolower((unsigned char)*s++);
    d[i] = 0;
}
static const char *conf_path(const char *orig, char *buf)
{
    uint32_t n, i, on = 0;
    uint8_t *b = read_all(orig, &n);
    char *o, sect[32] = "", key[32], val[32];
    int changed = 0;
    if (!b) return NULL;
    o = (char*)malloc(n * 2 + 256);
    for (i = 0; i < n;) {
        uint32_t e = i, k;
        const char *line = (const char*)b + i, *eq;
        char tmp[512];
        while (e < n && b[e] != '\n') e++;
        k = e - i < sizeof tmp - 1 ? e - i : sizeof tmp - 1;
        memcpy(tmp, line, k); tmp[k] = 0;
        lower_word(tmp, key, sizeof key);
        if (key[0] == '[') { char *q = strchr(key, ']'); if (q) *q = 0; lstrcpynA(sect, key + 1, sizeof sect); }
        eq = strchr(tmp, '=');
        if (e < n) e++;
        if (eq && key[0] != '#' && key[0] != '[') {
            char *q = strchr(key, '=');
            if (q) *q = 0;
            lower_word(eq + 1, val, sizeof val);
            if (!strcmp(sect, "render") && !strcmp(key, "scaler") && !strcmp(val, "none")) {
                on += (uint32_t)wsprintfA(o + on, "scaler=normal2x\r\n");
                changed = 1; i = e;
                continue;
            }
        }
        memcpy(o + on, line, e - i);
        on += e - i;
        i = e;
    }
    free(b);
    if (!changed) { free(o); return NULL; }
    wsprintfA(buf, "%s\\conf_%08X.conf", g_dir, crc32((const uint8_t*)orig, lstrlenA(orig)));
    if (!write_all(buf, (const uint8_t*)o, on)) { free(o); return NULL; }
    free(o);
    return buf;
}

static FILE *__cdecl hook_fopen(const char *name, const char *mode);
static int hook_iat(void)
{
    uint8_t *base = (uint8_t*)GetModuleHandleA(NULL);
    IMAGE_DOS_HEADER *dh = (IMAGE_DOS_HEADER*)base;
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS*)(base + dh->e_lfanew);
    IMAGE_DATA_DIRECTORY *dd = &nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    IMAGE_IMPORT_DESCRIPTOR *id = (IMAGE_IMPORT_DESCRIPTOR*)(base + dd->VirtualAddress);
    int done = 0;
    for (; id->Name; id++) {
        const char *dll = (const char*)(base + id->Name);
        IMAGE_THUNK_DATA *ot, *ft;
        if (_stricmp(dll, "msvcrt.dll")) continue;
        ot = (IMAGE_THUNK_DATA*)(base + (id->OriginalFirstThunk ? id->OriginalFirstThunk : id->FirstThunk));
        ft = (IMAGE_THUNK_DATA*)(base + id->FirstThunk);
        for (; ot->u1.AddressOfData; ot++, ft++) {
            IMAGE_IMPORT_BY_NAME *ibn;
            DWORD old;
            if (ot->u1.Ordinal & IMAGE_ORDINAL_FLAG) continue;
            ibn = (IMAGE_IMPORT_BY_NAME*)(base + ot->u1.AddressOfData);
            if (strcmp((const char*)ibn->Name, "fopen")) continue;
            VirtualProtect(&ft->u1.Function, 4, PAGE_READWRITE, &old);
            ft->u1.Function = (DWORD)(uintptr_t)hook_fopen;
            VirtualProtect(&ft->u1.Function, 4, old, &old);
            done = 1;
        }
    }
    return done;
}

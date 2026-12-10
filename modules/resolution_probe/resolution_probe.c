/*
 * resolution_probe.c - DIAGNOSTIC probe for the per-project resolution
 * label feature (research: docs/research/per-scan-resolution.md).
 *
 * Development tool: not embedded into the manager, not released. It
 * answers four live questions about EXStar Hub 2.1.0-14
 * (ScanPage_E7.dll, sha256 35f98240...67e5f) before the final label
 * module is written:
 *
 *   1. Is the data() candidate (pattern D) the project-tree model?
 *      Role 0x103 values should then be the project names.
 *   2. What does ProjectInfoUiManagerE7::handleProjectAdded carry?
 *      Expected: uuid + QMap<enum ProjectInfo,QVariant> where enum
 *      value 5 = PointDistance (the vendor field table lists Uuid,
 *      Name, Visible, Selected, Create, PointDistance, ... in order).
 *   3. What does ProjectInfoUiE7::handleNodeAdded pass to the tree
 *      layer (uuid + nodeType + QMap<QString,QVariant>)? If that map
 *      already carries the point distance, the final module needs no
 *      side table.
 *   4. Does the tree model hide a PointDistance-like role in the node
 *      attribute map? (role scan 0x00..0x130 through the original
 *      data(); floor-lookup semantics mean a value shows at the role
 *      of the nearest stored key <= r).
 *
 * Anchors: unique byte patterns re-derived from the shipped binary,
 * each verified file-wide unique; no RVAs are hardcoded. Hooks go
 * through host->hook (MinHook). Every foreign read is SEH-guarded.
 * The probe never writes to target structures and never touches disk.
 * Disable by removing the DLL or setting modules.ini enabled = 0.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "exstar_sdk.h"

#define MOD_ID  "resolution_probe"
#define MOD_VER "0.1"

/* ------------------------------------------------------------------ */
/* Anchor patterns (see header notes; each unique file-wide on the    */
/* 2.1.0-14 ScanPage_E7.dll)                                          */
/* ------------------------------------------------------------------ */

/* ProjectInfoUiE7::handleNodeAdded(QUuid const&, QVariant const&,
 * QMap<QString,QVariant> const&) - prologue with frame size 0x190. */
static const unsigned char PAT_NODE_ADDED[] = {
    0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55,
    0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0xAC, 0x24,
    0x70, 0xFF, 0xFF, 0xFF, 0x48, 0x81, 0xEC, 0x90,
    0x01, 0x00, 0x00, 0x48, 0xC7, 0x45, 0xC8, 0xFE,
    0xFF, 0xFF, 0xFF, 0x48, 0x89, 0x9C, 0x24, 0xE8,
    0x01, 0x00, 0x00
};

/* ProjectInfoUiManagerE7::handleProjectAdded(QUuid const&,
 * QMap<enum ProjectInfo,QVariant> const&) - prologue, frame 0x198. */
static const unsigned char PAT_PROJ_ADDED[] = {
    0x4C, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x54,
    0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55,
    0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41,
    0x56, 0x41, 0x57, 0x48, 0x8D, 0xAC, 0x24, 0x68,
    0xFF, 0xFF, 0xFF, 0x48, 0x81, 0xEC, 0x98, 0x01,
    0x00, 0x00, 0x48, 0xC7, 0x45, 0x08, 0xFE, 0xFF,
    0xFF, 0xFF, 0x48, 0x8B, 0xFA, 0x48, 0x8B, 0xD9
};

/* ProjectInfoUiManagerE7::setCurPointDistance(double) - the manager
 * keeps the current project uuid at self+0xd8. */
static const unsigned char PAT_SET_CUR_PD[] = {
    0x48, 0x8B, 0xC4, 0x55, 0x56, 0x57, 0x48, 0x81,
    0xEC, 0x80, 0x00, 0x00, 0x00, 0x48, 0xC7, 0x40,
    0x98, 0xFE, 0xFF, 0xFF
};

/* Project-tree model data() candidate: returns QVariant via sret and
 * reads a per-node QMap<int,QVariant> role attribute tree (roles
 * 0x101..0x107 per the vendor roleNames). */
static const unsigned char PAT_DATA[] = {
    0x40, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x48, 0xC7,
    0x44, 0x24, 0x20, 0xFE, 0xFF, 0xFF, 0xFF, 0x48,
    0x89, 0x5C, 0x24, 0x50, 0x48, 0x89, 0x6C, 0x24,
    0x58, 0x48, 0x89, 0x74, 0x24, 0x60, 0x41, 0x8B,
    0xD9, 0x49, 0x8B, 0xF0
};

/* ------------------------------------------------------------------ */
/* State                                                               */
/* ------------------------------------------------------------------ */

static const ExHost *g_host;
static volatile LONG g_on = 1;
static LONG g_report_ms = 5000;
static LONG g_data_log_max = 400;

static volatile LONG g_data_calls;
static volatile LONG g_data_logged;
static volatile LONG g_proj_added;
static volatile LONG g_node_added;
static volatile LONG g_set_cur_pd;

static int g_hook_node_added, g_hook_proj_added;
static int g_hook_set_cur_pd, g_hook_data;

/* Qt5Core helpers (mangled exports; same set marker_probe uses) ----- */
typedef int                 (*f_variant_type)(const void *);
typedef const void         *(*f_variant_data)(const void *);
typedef int                 (*f_variant_toInt)(const void *, unsigned char *);
typedef void                (*f_variant_toString)(const void *, void *);
typedef int                 (*f_str_size)(const void *);
typedef const unsigned short *(*f_str_utf16)(const void *);

static f_variant_type     p_userType;
static f_variant_data     p_constData;
static f_variant_toInt    p_toInt;
static f_variant_toString p_toString;
static f_str_size         p_strSize;
static f_str_utf16        p_strUtf16;
static const void        *g_map_null;     /* &QMapDataBase::shared_null */

/* trampolines */
static void  (*tramp_node_added)(void *, void *, void *, void *);
static void  (*tramp_proj_added)(void *, void *, void *);
static void  (*tramp_set_cur_pd)(void *, double);
static void *(*tramp_data)(void *, void *, void *, int);

/* ------------------------------------------------------------------ */
/* Safe primitives                                                     */
/* ------------------------------------------------------------------ */

static int safe_read(void *dst, const void *src, SIZE_T size)
{
    __try {
        memcpy(dst, src, size);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

/* QUuid (16 raw bytes) -> canonical GUID string, data1..3 LE. */
static void fmt_uuid(const unsigned char *u, char *out)
{
    if (!u) {
        out[0] = '\0';
        return;
    }
    snprintf(out, 40,
             "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-"
             "%02X%02X%02X%02X%02X%02X",
             u[3], u[2], u[1], u[0], u[5], u[4], u[7], u[6],
             u[8], u[9], u[10], u[11], u[12], u[13], u[14], u[15]);
}

/* UTF-16 -> UTF-8 (BMP + surrogate pairs); SEH-guarded reads. */
static int u16_to_u8(const unsigned short *s, int n, char *out, int cap)
{
    int o = 0, i = 0;
    __try {
        while (i < n && o < cap - 4) {
            unsigned int cp = s[i++];
            if (cp >= 0xD800 && cp < 0xDC00 &&
                i < n && s[i] >= 0xDC00 && s[i] < 0xE000)
                cp = 0x10000u + ((cp - 0xD800) << 10) + (s[i++] - 0xDC00);
            if (cp < 0x80) {
                out[o++] = (char)cp;
            } else if (cp < 0x800) {
                out[o++] = (char)(0xC0 | (cp >> 6));
                out[o++] = (char)(0x80 | (cp & 0x3F));
            } else if (cp < 0x10000) {
                out[o++] = (char)(0xE0 | (cp >> 12));
                out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                out[o++] = (char)(0x80 | (cp & 0x3F));
            } else {
                out[o++] = (char)(0xF0 | (cp >> 18));
                out[o++] = (char)(0x80 | ((cp >> 12) & 0x3F));
                out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                out[o++] = (char)(0x80 | (cp & 0x3F));
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        /* keep what was converted */
    }
    out[o] = '\0';
    return o;
}

/* ------------------------------------------------------------------ */
/* QVariant / QMap access (layout verified live by marker_probe on     */
/* Qt 5.15: node parent@0 tagged, left@8, right@16, key@24,           */
/* value@32 = { union@0, int type@+8, bool@+12 } )                    */
/* ------------------------------------------------------------------ */

#define D_SENTINEL 8
#define D_ROOT     0x10
#define N_LEFT     8
#define N_RIGHT    16
#define N_KEY      24
#define N_VAL      32

static int variant_type(const void *v)
{
    int t = -1;
    if (!v)
        return -1;
    __try {
        t = p_userType(v);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
    return t;
}

/* QString text of a QVariant (via exported toString); -1 on failure. */
static int variant_string(const void *qv, char *out, int cap)
{
    char sret[16];
    const unsigned short *u;
    int n;
    if (!p_toString || !p_strSize || !p_strUtf16 || !qv || cap <= 0)
        return -1;
    memset(sret, 0, sizeof sret);
    __try {
        p_toString(qv, sret);
        n = p_strSize(sret);
        if (n <= 0) {
            out[0] = '\0';
            return 0;
        }
        if (n > cap - 1)
            n = cap - 1;
        u = (const unsigned short *)p_strUtf16(sret);
        if (!u)
            return -1;
        return u16_to_u8(u, n, out, cap);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

/* One-line description of a QVariant value. */
static void variant_text(const void *qv, char *out, int cap)
{
    int t;
    if (!qv) {
        snprintf(out, (size_t)cap, "<null>");
        return;
    }
    t = variant_type(qv);
    switch (t) {
    case 0:
        snprintf(out, (size_t)cap, "<invalid>");
        break;
    case 1: {
        unsigned char b = 0;
        safe_read(&b, qv, 1);
        snprintf(out, (size_t)cap, "bool=%d", (int)b);
        break;
    }
    case 2: {
        int v = 0;
        safe_read(&v, qv, 4);
        snprintf(out, (size_t)cap, "int=%d", v);
        break;
    }
    case 6: {
        double v = 0.0;
        safe_read(&v, qv, 8);
        snprintf(out, (size_t)cap, "dbl=%g", v);
        break;
    }
    case 10: {
        char s[160];
        if (variant_string(qv, s, (int)sizeof s) >= 0)
            snprintf(out, (size_t)cap, "str=\"%s\"", s);
        else
            snprintf(out, (size_t)cap, "str<?>");
        break;
    }
    case 8:
        snprintf(out, (size_t)cap, "<QVariantMap>");
        break;
    default: {
        unsigned long long raw = 0;
        safe_read(&raw, qv, 8);
        snprintf(out, (size_t)cap, "t=%d raw=%llx", t, raw);
        break;
    }
    }
}

typedef struct {
    char  *buf;
    size_t cap;
    size_t len;
    int    count;
    int    max;
    int    strKeys;       /* 1 = QMap<QString,..>, 0 = QMap<int,..> */
} DumpCtx;

static void dump_append(DumpCtx *c, const char *text)
{
    size_t n = strlen(text);
    if (c->len + n + 1 >= c->cap)
        return;
    memcpy(c->buf + c->len, text, n + 1);
    c->len += n;
}

/* QString key of an int/QString-keyed map node; -1 on failure. */
static int map_key_str(const void *node, char *out, int cap)
{
    const void *key = (const char *)node + N_KEY;
    const unsigned short *u;
    int n;
    __try {
        n = p_strSize(key);
        if (n <= 0 || n > 200)
            return -1;
        if (n > cap - 1)
            n = cap - 1;
        u = (const unsigned short *)p_strUtf16(key);
        if (!u)
            return -1;
        u16_to_u8(u, n, out, cap);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

static void dump_node(const void *node, DumpCtx *c)
{
    char line[320];
    const char *v = (const char *)node + N_VAL;
    int t;

    if (c->count >= c->max)
        return;
    if (c->strKeys) {
        char key[208];
        if (map_key_str(node, key, (int)sizeof key) < 0) {
            snprintf(line, sizeof line, "[badkey] ");
            dump_append(c, line);
            return;
        }
        t = variant_type(v);
        if (t == 10) {
            char s[96];
            if (variant_string(v, s, (int)sizeof s) >= 0)
                snprintf(line, sizeof line, "\"%s\"=\"%s\"; ", key, s);
            else
                snprintf(line, sizeof line, "\"%s\"=<str?>; ", key);
        } else {
            char vt[96];
            variant_text(v, vt, (int)sizeof vt);
            snprintf(line, sizeof line, "\"%s\"=%s; ", key, vt);
        }
    } else {
        int k = 0;
        if (!safe_read(&k, (const char *)node + N_KEY, 4)) {
            snprintf(line, sizeof line, "[badkey] ");
            dump_append(c, line);
            return;
        }
        {
            char vt[96];
            variant_text(v, vt, (int)sizeof vt);
            snprintf(line, sizeof line, "k=%d %s; ", k, vt);
        }
    }
    dump_append(c, line);
    c->count++;
}

static void dump_walk(const void *node, const void *header, int depth,
                      DumpCtx *c)
{
    const void *l = NULL, *r = NULL;

    if (!node || node == header || depth > 48 || !c->buf)
        return;
    __try {
        l = *(const void *volatile *)((const char *)node + N_LEFT);
        r = *(const void *volatile *)((const char *)node + N_RIGHT);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    dump_walk(l, header, depth + 1, c);
    dump_node(node, c);
    dump_walk(r, header, depth + 1, c);
}

/* mapObj = pointer to a QMap object (first qword = data header). */
static void dump_map(const void *mapObj, DumpCtx *c, int strKeys)
{
    const void *d = NULL, *root;
    char tmp[64];

    (void)strKeys;   /* the walk reads the flag from the ctx instead */
    if (!mapObj || !safe_read(&d, mapObj, 8) || !d || d == g_map_null) {
        snprintf(tmp, sizeof tmp, "<empty map> ");
        dump_append(c, tmp);
        return;
    }
    __try {
        root = *(const void *volatile *)((const char *)d + D_ROOT);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        snprintf(tmp, sizeof tmp, "<bad root> ");
        dump_append(c, tmp);
        return;
    }
    root = (const void *)((uintptr_t)root & ~(uintptr_t)3);
    if (!root) {
        snprintf(tmp, sizeof tmp, "<no entries> ");
        dump_append(c, tmp);
        return;
    }
    dump_walk(root, (const char *)d + D_SENTINEL, 0, c);
    if (c->count == 0)
        dump_append(c, "<no entries> ");
}

/* ------------------------------------------------------------------ */
/* Detours                                                             */
/* ------------------------------------------------------------------ */

/* Role scan through the original data(): floor-lookup semantics, so a
 * stored key shows at its own role and missing roles report the value
 * of the nearest key below. */
static void role_scan(void *self, void *index)
{
    static char buf[3072];
    int len = 0, r;

    memset(buf, 0, sizeof buf);
    for (r = 0; r <= 0x130; r++) {
        char sret[16];
        int t;
        char vt[96];
        char part[160];
        memset(sret, 0, sizeof sret);
        __try {
            if (!tramp_data)
                break;
            tramp_data(self, sret, index, r);
            t = *(const int volatile *)((const char *)sret + 8);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            break;
        }
        if (t == 0 || t == -1)
            continue;
        variant_text(sret, vt, (int)sizeof vt);
        snprintf(part, sizeof part, "0x%x:%s ", r, vt);
        if (len + (int)strlen(part) >= (int)sizeof buf - 1)
            break;
        memcpy(buf + len, part, strlen(part) + 1);
        len += (int)strlen(part);
    }
    g_host->log("resprobe: rscan %s", buf);
}

static void index_dump(void *self, void *index)
{
    uintptr_t q[4] = { 0, 0, 0, 0 };
    uintptr_t root = 0;
    if (!safe_read(q, index, sizeof q) ||
        !safe_read(&root, (const char *)self + 0x20, 8)) {
        g_host->log("resprobe: index dump unreadable (self=%p index=%p)",
                    self, index);
        return;
    }
    g_host->log("resprobe: index self=%p idx=[%p %p %p %p] root+0x20=%p",
                self, (void *)q[0], (void *)q[1], (void *)q[2],
                (void *)q[3], (void *)root);
}

static void *hook_data(void *self, void *sret, void *index, int role)
{
    void *r;
    LONG logged;

    if (tramp_data)
        r = tramp_data(self, sret, index, role);
    else
        r = sret;
    if (!g_on)
        return r;
    InterlockedIncrement(&g_data_calls);
    __try {
        logged = InterlockedIncrement(&g_data_logged);
        if (logged <= g_data_log_max) {
            char vt[192];
            variant_text(sret, vt, (int)sizeof vt);
            g_host->log("resprobe: data#%ld self=%p role=0x%x(%d) %s",
                        (long)logged, self, (unsigned)role, role, vt);
            if (role == 0x103) {
                static LONG name_calls;
                LONG nc = InterlockedIncrement(&name_calls);
                if (nc == 1)
                    index_dump(self, index);
                if (nc <= 2)
                    role_scan(self, index);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        /* logging must never break the model */
    }
    return r;
}

static void hook_node_added(void *self, void *uuid, void *typeVar,
                            void *map)
{
    char ub[40], tv[128], buf[4096];
    LONG n;

    n = InterlockedIncrement(&g_node_added);
    ub[0] = tv[0] = '\0';
    buf[0] = '\0';
    __try {
        if (uuid)
            fmt_uuid((const unsigned char *)uuid, ub);
        variant_text(typeVar, tv, (int)sizeof tv);
        {
            DumpCtx c;
            memset(&c, 0, sizeof c);
            c.buf = buf;
            c.cap = sizeof buf;
            c.max = 48;
            c.strKeys = 1;
            dump_map(map, &c, 1);
        }
        g_host->log("resprobe: nodeAdded#%ld uuid=%s type=%s %s",
                    (long)n, ub, tv, buf);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_host->log("resprobe: nodeAdded#%ld <fault while dumping>",
                    (long)n);
    }
    if (tramp_node_added)
        tramp_node_added(self, uuid, typeVar, map);
}

static void hook_proj_added(void *self, void *uuid, void *map)
{
    char ub[40], buf[4096];
    LONG n;

    n = InterlockedIncrement(&g_proj_added);
    ub[0] = '\0';
    buf[0] = '\0';
    __try {
        if (uuid)
            fmt_uuid((const unsigned char *)uuid, ub);
        {
            DumpCtx c;
            memset(&c, 0, sizeof c);
            c.buf = buf;
            c.cap = sizeof buf;
            c.max = 48;
            c.strKeys = 0;
            dump_map(map, &c, 0);
        }
        g_host->log("resprobe: projAdded#%ld uuid=%s %s", (long)n, ub, buf);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_host->log("resprobe: projAdded#%ld <fault while dumping>",
                    (long)n);
    }
    if (tramp_proj_added)
        tramp_proj_added(self, uuid, map);
}

static void hook_set_cur_pd(void *self, double value)
{
    unsigned char u[16];
    char ub[40];
    LONG n;

    n = InterlockedIncrement(&g_set_cur_pd);
    ub[0] = '\0';
    __try {
        if (safe_read(u, (const char *)self + 0xd8, 16))
            fmt_uuid(u, ub);
        else
            snprintf(ub, sizeof ub, "<uuid@+0xd8 unreadable>");
        g_host->log("resprobe: setCurPD#%ld value=%g curUuid=%s self=%p",
                    (long)n, value, ub, self);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_host->log("resprobe: setCurPD#%ld <fault>", (long)n);
    }
    if (tramp_set_cur_pd)
        tramp_set_cur_pd(self, value);
}

/* ------------------------------------------------------------------ */
/* Pattern scan + installer                                            */
/* ------------------------------------------------------------------ */

/* Find pat in the executable sections of mod; exactly one hit or NULL. */
static void *scan_pattern(HMODULE mod, const unsigned char *pat,
                          size_t plen)
{
    unsigned char *base = (unsigned char *)mod;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)mod;
    IMAGE_NT_HEADERS *nt;
    IMAGE_SECTION_HEADER *sec;
    void *found = NULL;
    int hits = 0, i, nsec;

    if (!mod || dos->e_magic != IMAGE_DOS_SIGNATURE)
        return NULL;
    nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->FileHeader.NumberOfSections > 96)
        return NULL;
    sec = IMAGE_FIRST_SECTION(nt);
    nsec = nt->FileHeader.NumberOfSections;
    for (i = 0; i < nsec; i++) {
        unsigned char *p, *e;
        if (!(sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE))
            continue;
        p = base + sec[i].VirtualAddress;
        e = p + sec[i].Misc.VirtualSize;
        if (e < p + plen)
            continue;
        for (; p + plen <= e; p++) {
            if (memcmp(p, pat, plen) == 0) {
                hits++;
                if (hits == 1)
                    found = (void *)p;
                else if (hits > 8)
                    return NULL;
            }
        }
    }
    if (hits != 1) {
        g_host->log("resprobe: pattern hits=%d (need 1), target skipped",
                    hits);
        return NULL;
    }
    return found;
}

static int resolve_qt(void)
{
    HMODULE qt = GetModuleHandleW(L"Qt5Core.dll");
    FARPROC fp;

    if (!qt)
        return 0;
    p_userType  = (f_variant_type)(void *)
        GetProcAddress(qt, "?userType@QVariant@@QEBAHXZ");
    p_constData = (f_variant_data)(void *)
        GetProcAddress(qt, "?constData@QVariant@@QEBAPEBXXZ");
    p_toInt     = (f_variant_toInt)(void *)
        GetProcAddress(qt, "?toInt@QVariant@@QEBAHPEA_N@Z");
    p_toString  = (f_variant_toString)(void *)
        GetProcAddress(qt, "?toString@QVariant@@QEBA?AVQString@@XZ");
    p_strSize   = (f_str_size)(void *)
        GetProcAddress(qt, "?size@QString@@QEBAHXZ");
    p_strUtf16  = (f_str_utf16)(void *)
        GetProcAddress(qt, "?utf16@QString@@QEBAPEBGXZ");
    fp = GetProcAddress(qt, "?shared_null@QMapDataBase@@2U1@B");
    g_map_null = (const void *)fp;
    if (!p_userType || !p_strSize || !p_strUtf16) {
        g_host->log("resprobe: Qt5Core helpers missing (core set incomplete)");
        return 0;
    }
    g_host->log("resprobe: Qt5Core helpers resolved (toString=%s "
                "shared_null=%s)",
                p_toString ? "yes" : "no", g_map_null ? "yes" : "no");
    return 1;
}

static DWORD WINAPI installer(LPVOID unused)
{
    HMODULE sp = NULL;
    void *tNode = NULL, *tProj = NULL, *tCur = NULL, *tData = NULL;
    int qt_ok = 0, done = 0, i;

    (void)unused;
    for (i = 0; i < 2400 && !done; i++) {
        if (!sp)
            sp = GetModuleHandleW(L"ScanPage_E7.dll");
        if (sp && !qt_ok)
            qt_ok = resolve_qt();
        if (sp && qt_ok) {
            tNode = scan_pattern(sp, PAT_NODE_ADDED, sizeof PAT_NODE_ADDED);
            tProj = scan_pattern(sp, PAT_PROJ_ADDED, sizeof PAT_PROJ_ADDED);
            tCur  = scan_pattern(sp, PAT_SET_CUR_PD, sizeof PAT_SET_CUR_PD);
            tData = scan_pattern(sp, PAT_DATA, sizeof PAT_DATA);
            if (tNode)
                g_host->log("resprobe: nodeAdded at ScanPage_E7+0x%llX",
                            (unsigned long long)((uintptr_t)tNode -
                                                 (uintptr_t)sp));
            if (tProj)
                g_host->log("resprobe: projAdded at ScanPage_E7+0x%llX",
                            (unsigned long long)((uintptr_t)tProj -
                                                 (uintptr_t)sp));
            if (tCur)
                g_host->log("resprobe: setCurPD at ScanPage_E7+0x%llX",
                            (unsigned long long)((uintptr_t)tCur -
                                                 (uintptr_t)sp));
            if (tData)
                g_host->log("resprobe: dataCand at ScanPage_E7+0x%llX",
                            (unsigned long long)((uintptr_t)tData -
                                                 (uintptr_t)sp));
            if (tNode)
                g_hook_node_added = g_host->hook(
                    tNode, (void *)hook_node_added,
                    (void **)&tramp_node_added);
            if (tProj)
                g_hook_proj_added = g_host->hook(
                    tProj, (void *)hook_proj_added,
                    (void **)&tramp_proj_added);
            if (tCur)
                g_hook_set_cur_pd = g_host->hook(
                    tCur, (void *)hook_set_cur_pd,
                    (void **)&tramp_set_cur_pd);
            if (tData)
                g_hook_data = g_host->hook(
                    tData, (void *)hook_data, (void **)&tramp_data);
            g_host->log("resprobe: hooks installed node=%d proj=%d cur=%d "
                        "data=%d",
                        g_hook_node_added, g_hook_proj_added,
                        g_hook_set_cur_pd, g_hook_data);
            done = 1;
        }
        if (!done)
            Sleep(250);
    }
    if (!done)
        g_host->log("resprobe: installer timed out (ScanPage_E7=%p qt=%d)",
                    (void *)sp, qt_ok);
    return 0;
}

static DWORD WINAPI heartbeat(LPVOID unused)
{
    (void)unused;
    for (;;) {
        Sleep((DWORD)(g_report_ms < 2000 ? 2000 : g_report_ms));
        if (!g_on)
            break;
        g_host->log("resprobe: hb data=%ld/%ld projAdded=%ld nodeAdded=%ld "
                    "setCurPD=%ld hooks=%d%d%d%d ScanPage_E7=%p Qt5Core=%p",
                    (long)g_data_calls, (long)g_data_logged,
                    (long)g_proj_added, (long)g_node_added,
                    (long)g_set_cur_pd,
                    g_hook_node_added, g_hook_proj_added,
                    g_hook_set_cur_pd, g_hook_data,
                    (void *)GetModuleHandleW(L"ScanPage_E7.dll"),
                    (void *)GetModuleHandleW(L"Qt5Core.dll"));
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Module ABI                                                          */
/* ------------------------------------------------------------------ */

static const ExModuleInfo g_info = {
    EX_ABI_VERSION, MOD_ID, "Resolution Probe", MOD_VER,
    "diagnostic: per-project resolution data paths (dev only)"
};

EX_EXPORT const ExModuleInfo *ex_get_info(void)
{
    return &g_info;
}

EX_EXPORT int ex_init(const ExHost *host)
{
    g_host = host;
    g_report_ms    = host->cfg_int(host, "report_ms", 5000);
    g_data_log_max = host->cfg_int(host, "data_log", 400);
    g_host->log("resprobe: module start pid=%lu report_ms=%ld data_log=%ld",
                (unsigned long)GetCurrentProcessId(),
                (long)g_report_ms, (long)g_data_log_max);
    if (!CreateThread(NULL, 0, installer, NULL, 0, NULL))
        return 1;
    if (!CreateThread(NULL, 0, heartbeat, NULL, 0, NULL))
        g_host->log("resprobe: heartbeat thread not started");
    return 0;
}

EX_EXPORT void ex_shutdown(void)
{
    g_on = 0;
}
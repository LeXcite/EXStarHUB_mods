/*
 * resolution_label.c - show each project's resolution next to its
 * name in the project list ("Project_1  (1.5 mm)").
 *
 * Version 0.2.0
 *
 * Background (research: docs/research/per-scan-resolution.md). The
 * product keeps one resolution per solution in the vendor's data
 * model; the multi_resolution module lets a single solution carry
 * per-project resolutions. This module makes each project's own
 * resolution visible in the hub's project list.
 *
 * ------------------------------------------------------------------
 * How it works
 * ------------------------------------------------------------------
 * The project list is a QAbstractItemModel whose data() serves the
 * tree (verified live 2026-12-09/10: role 0x103 the node name,
 * 0x102 the node type with 0 = Project, 0x101 the node uuid as a
 * QUuid-typed QVariant whose 16 bytes live at union-pointer +0x10 -
 * the normalized value matches the node-bus uuid). The delegate
 * binds its label to nodeName, so the label text comes straight
 * from data(). The per-project resolution travels on the node-add
 * bus: ProjectInfoUiE7::handleNodeAdded receives the project uuid
 * plus a QMap<QString,QVariant> that carries "PointDistance" (a
 * double) and "Name".
 *
 * The module therefore:
 *   1. hooks handleNodeAdded and remembers, per project, the uuid,
 *      the name and the point distance in a small side table;
 *   2. hooks the manager's setCurPointDistance so a resolution
 *      change made while the hub runs refreshes the table;
 *   3. hooks the tree model's data(): for role 0x103 on a project
 *      row it resolves the row's own uuid (role 0x101 -> union
 *      pointer + 0x10, meta type 30), looks the point distance up
 *      in the side table and swaps a fresh QVariant holding
 *      "name  (X.X mm)" into the return slot. The vendor's QVariant
 *      is released first, then a new one (owning its own QString) is
 *      constructed in place - the vendor's memory is never written
 *      to, so the model's stored name stays clean. The key is the
 *      node's own uuid, so a vendor rename cannot desynchronize the
 *      table;
 *   4. rewrites the project-list QML record in memory (the shared
 *      exstar_qrc.h write path) so the rename field's prefill
 *      strips the suffix: the prefill reads the displayed (suffixed)
 *      text, so without this a rename would copy the suffix into
 *      the field and, on save, into scan.proj.
 *
 * The label is a pure display artifact: it is recomputed on every
 * data() call from the side table, and it is only enabled once the
 * rename-strip rewrite is verified in place - if the QML record
 * cannot be patched safely the name stays stock and no suffix is
 * shown. Removing the module restores the stock list byte for
 * byte; vendor data is never mutated.
 *
 * ------------------------------------------------------------------
 * Safety
 * ------------------------------------------------------------------
 *   - anchors are unique byte patterns re-derived from the shipped
 *     2.1.0-14 ScanPage_E7.dll; no RVAs are hardcoded;
 *   - every foreign read is SEH-guarded; the data() detour leaves
 *     the vendor's value untouched on any fault;
 *   - the QML record rewrite re-deflates at level 9 and must fit
 *     the original compressed length; a byte-exact backup is
 *     restored on any mismatch (write path verified live on
 *     multi_resolution 0.3.0);
 *   - nothing is written to disk; vendor data (names, paths) is
 *     never mutated, so projects keep opening in stock EXStar Hub.
 *
 * Disable by removing the DLL or setting modules.ini enabled = 0.
 */

#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "exstar_sdk.h"
#include "exstar_qrc.h"

#define MOD_ID  "resolution_label"
#define MOD_VER "0.2.0"

/* ------------------------------------------------------------------ */
/* Anchor patterns (unique file-wide on the shipped 2.1.0-14          */
/* ScanPage_E7.dll; verified by the diagnostic probe of 2026-12-09)   */
/* ------------------------------------------------------------------ */

/* ProjectInfoUiE7::handleNodeAdded(QUuid const&, QVariant const&,
 * QMap<QString,QVariant> const&) - prologue, frame 0x190. */
static const unsigned char PAT_NODE_ADDED[] = {
    0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55,
    0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0xAC, 0x24,
    0x70, 0xFF, 0xFF, 0xFF, 0x48, 0x81, 0xEC, 0x90,
    0x01, 0x00, 0x00, 0x48, 0xC7, 0x45, 0xC8, 0xFE,
    0xFF, 0xFF, 0xFF, 0x48, 0x89, 0x9C, 0x24, 0xE8,
    0x01, 0x00, 0x00
};

/* ProjectInfoUiManagerE7::setCurPointDistance(double): the manager
 * keeps the current project uuid at self+0xd8. */
static const unsigned char PAT_SET_CUR_PD[] = {
    0x48, 0x8B, 0xC4, 0x55, 0x56, 0x57, 0x48, 0x81,
    0xEC, 0x80, 0x00, 0x00, 0x00, 0x48, 0xC7, 0x40,
    0x98, 0xFE, 0xFF, 0xFF
};

/* Project-tree model data()(QVariant sret, QModelIndex, int role). */
static const unsigned char PAT_DATA[] = {
    0x40, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x48, 0xC7,
    0x44, 0x24, 0x20, 0xFE, 0xFF, 0xFF, 0xFF, 0x48,
    0x89, 0x5C, 0x24, 0x50, 0x48, 0x89, 0x6C, 0x24,
    0x58, 0x48, 0x89, 0x74, 0x24, 0x60, 0x41, 0x8B,
    0xD9, 0x49, 0x8B, 0xF0
};

/* Tree model roles (vendor roleNames) and node types. */
#define ROLE_UUID   0x101
#define ROLE_TYPE   0x102
#define ROLE_NAME   0x103

#define NODE_PROJECT 0

/* QVariant meta type ids (Qt 5.15). */
#define VT_INT    2
#define VT_DOUBLE 6
#define VT_STRING 10
#define VT_QUUID  30

/* ------------------------------------------------------------------ */
/* State                                                               */
/* ------------------------------------------------------------------ */

static const ExHost *g_host;
static volatile LONG g_on = 1;
/* Set only once the QML rename-strip rewrite is verified in place;
 * the name suffix stays off until then, so a rename can never save
 * a suffixed name into the project data. */
static volatile LONG g_stripOk;

static int g_hook_node_added, g_hook_set_cur_pd, g_hook_data;

/* Qt5Core helpers (mangled exports; the same set marker_probe and
 * resolution_probe resolved live). */
typedef int          (*f_variant_type)(const void *);
typedef const void  *(*f_variant_data)(const void *);
typedef void         (*f_variant_dtor)(void *);
typedef void         (*f_qvariant_str)(void *, const void *);
typedef void         (*f_qstring_dtor)(void *);
typedef void         (*f_from_utf16)(void *, const unsigned short *, int);
typedef int          (*f_str_size)(const void *);
typedef const unsigned short *(*f_str_utf16)(const void *);

static f_variant_type   p_userType;
static f_variant_data   p_constData;
static f_variant_dtor   p_variant_dtor;
static f_qvariant_str   p_qvariant_str;
static f_qstring_dtor   p_qstring_dtor;
static f_from_utf16     p_fromUtf16;
static f_str_size       p_strSize;
static f_str_utf16      p_strUtf16;
static const void      *g_map_null;

/* trampolines */
static void (*tramp_node_added)(void *, void *, void *, void *);
static void (*tramp_set_cur_pd)(void *, double);
static void *(*tramp_data)(void *, void *, void *, int);

/* ------------------------------------------------------------------ */
/* Side table: uuid -> point distance                                  */
/* ------------------------------------------------------------------ */

#define TBL_MAX 256

typedef struct {
    char   uuid[34];    /* normalized hex (no braces, no dashes)  */
    char   name[128];   /* UTF-8 display name at insert time      */
    double pd;          /* point distance in mm                    */
    int    used;
} TblEntry;

static TblEntry  g_tbl[TBL_MAX];
static CRITICAL_SECTION g_tblCs;
static volatile LONG g_tblCsReady;

static void tbl_lock(void)   { if (g_tblCsReady) EnterCriticalSection(&g_tblCs); }
static void tbl_unlock(void) { if (g_tblCsReady) LeaveCriticalSection(&g_tblCs); }

static void tbl_upsert(const char *uuidN, const char *name, double pd)
{
    int i, slot = -1;

    if (!uuidN[0] && !name[0])
        return;
    tbl_lock();
    for (i = 0; i < TBL_MAX; i++) {
        TblEntry *e = &g_tbl[i];
        if (e->used && uuidN[0] && e->uuid[0] &&
            strcmp(e->uuid, uuidN) == 0) {
            e->pd = pd;
            if (name[0])
                snprintf(e->name, sizeof e->name, "%s", name);
            tbl_unlock();
            return;
        }
    }
    for (i = 0; i < TBL_MAX; i++) {
        TblEntry *e = &g_tbl[i];
        if (e->used && name[0] && e->name[0] && strcmp(e->name, name) == 0) {
            e->pd = pd;
            if (uuidN[0])
                snprintf(e->uuid, sizeof e->uuid, "%s", uuidN);
            tbl_unlock();
            return;
        }
    }
    for (i = 0; i < TBL_MAX; i++)
        if (!g_tbl[i].used) {
            slot = i;
            break;
        }
    if (slot < 0) {
        static volatile LONG fullLogged;
        tbl_unlock();
        if (!InterlockedCompareExchange(&fullLogged, 1, 0))
            g_host->log("resolution_label: side table full (%d), "
                        "further projects show no suffix until "
                        "restart", TBL_MAX);
        return;
    }
    snprintf(g_tbl[slot].uuid, sizeof g_tbl[slot].uuid, "%s", uuidN);
    snprintf(g_tbl[slot].name, sizeof g_tbl[slot].name, "%s", name);
    g_tbl[slot].pd = pd;
    g_tbl[slot].used = 1;
    tbl_unlock();
}

/* Find the point distance for a project uuid; -1 when unknown. */
static double tbl_find(const char *uuidN)
{
    double pd = -1.0;
    int i;

    if (!uuidN[0])
        return -1.0;
    tbl_lock();
    for (i = 0; i < TBL_MAX; i++) {
        TblEntry *e = &g_tbl[i];
        if (!e->used || e->pd <= 0.0 || !e->uuid[0])
            continue;
        if (strcmp(e->uuid, uuidN) == 0) {
            pd = e->pd;
            break;
        }
    }
    tbl_unlock();
    return pd;
}

/* ------------------------------------------------------------------ */
/* Safe primitives (SEH-guarded foreign reads)                         */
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

static int variant_type_id(const void *qv)
{
    int t = -1;
    if (!qv || !p_userType)
        return -1;
    __try {
        t = p_userType(qv);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
    return t;
}

/* UTF-16 -> UTF-8 (BMP + surrogate pairs), SEH-guarded. */
static int u16_to_u8(const unsigned short *s, int n, char *out, int cap)
{
    int o = 0, i = 0;
    __try {
        while (i < n && o < cap - 4) {
            unsigned int cp = s[i++];
            if (cp >= 0xD800 && cp < 0xDC00 &&
                i < n && s[i] >= 0xDC00 && s[i] < 0xE000)
                cp = 0x10000u + ((cp - 0xD800) << 10) + (s[i++] - 0xDC00);
            else if (cp >= 0xD800 && cp < 0xE000)
                cp = 0xFFFDu;    /* unpaired surrogate: replacement char */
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

/* QString object of a type-10 QVariant (NULL when unavailable). */
static const void *variant_qstr(const void *qv)
{
    if (!qv || !p_constData || variant_type_id(qv) != VT_STRING)
        return NULL;
    return p_constData(qv);
}

/* UTF-8 text of a type-10 QVariant; NULL when unavailable. */
static const char *variant_utf8(const void *qv, char *out, int cap)
{
    const void *qs = variant_qstr(qv);
    const unsigned short *u;
    int n;
    if (!qs || !p_strSize || !p_strUtf16 || cap <= 0)
        return NULL;
    __try {
        n = p_strSize(qs);
        if (n <= 0) {
            out[0] = '\0';
            return out;
        }
        if (n > cap - 1)
            n = cap - 1;
        u = (const unsigned short *)p_strUtf16(qs);
        if (!u)
            return NULL;
        u16_to_u8(u, n, out, cap);
        return out;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return NULL;
    }
}

/* Raw QUuid (16 bytes, little-endian data1..data3) -> the same
 * normalized 32-hex form the vendor's toString would produce.
 * The whole object goes through safe_read: a GUID straddling a page
 * boundary must not fault outside the caller's SEH. */
static void norm_uuid_raw(const unsigned char *u, char *out)
{
    unsigned char raw[16];
    unsigned v32, v16a, v16b;

    if (!safe_read(raw, u, sizeof raw)) {
        out[0] = '\0';
        return;
    }
    v32  = (unsigned)raw[0] | ((unsigned)raw[1] << 8) |
           ((unsigned)raw[2] << 16) | ((unsigned)raw[3] << 24);
    v16a = (unsigned)raw[4] | ((unsigned)raw[5] << 8);
    v16b = (unsigned)raw[6] | ((unsigned)raw[7] << 8);
    /* 32 hex chars: data1(8) + data2(4) + data3(4) + data4..8(16) */
    snprintf(out, 34,
             "%08x%04x%04x"
             "%02x%02x%02x%02x%02x%02x%02x%02x",
             v32, v16a, v16b, raw[8], raw[9], raw[10], raw[11],
             raw[12], raw[13], raw[14], raw[15]);
}

/* ------------------------------------------------------------------ */
/* QMap<QString,QVariant> targeted lookup (layout verified live:      */
/* d+0x08 sentinel, d+0x10 root, node left@+8 right@+16 key@+24       */
/* value@+32 = { union@0, int type@+8 })                               */
/* ------------------------------------------------------------------ */

#define D_SENTINEL 8
#define D_ROOT     0x10
#define N_LEFT     8
#define N_RIGHT    16
#define N_KEY      24
#define N_VAL      32

typedef struct {
    const char *want;
    int         wantLen;
    const void *node;
} FindCtx;

/* Compare a QString-keyed map node key against an ASCII literal. */
static int key_is(const void *node, const char *want)
{
    const void *key = (const char *)node + N_KEY;
    const unsigned short *u;
    int n, i;
    if (!p_strSize || !p_strUtf16)
        return 0;
    __try {
        n = p_strSize(key);
        if (n <= 0 || n != (int)strlen(want))
            return 0;
        u = (const unsigned short *)p_strUtf16(key);
        if (!u)
            return 0;
        for (i = 0; i < n; i++)
            if (u[i] != (unsigned char)want[i])
                return 0;
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static void find_walk(const void *node, const void *header, int depth,
                      FindCtx *c)
{
    const void *l = NULL, *r = NULL;

    if (!node || node == header || depth > 48 || c->node)
        return;
    __try {
        l = *(const void *volatile *)((const char *)node + N_LEFT);
        r = *(const void *volatile *)((const char *)node + N_RIGHT);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    find_walk(l, header, depth + 1, c);
    if (!c->node && key_is(node, c->want))
        c->node = node;
    find_walk(r, header, depth + 1, c);
}

/* mapObj = pointer to a QMap object; find the value node for key. */
static const void *map_find(const void *mapObj, const char *key)
{
    const void *d = NULL, *root;
    FindCtx c;

    if (!mapObj || !safe_read(&d, mapObj, 8) || !d || d == g_map_null)
        return NULL;
    __try {
        root = *(const void *volatile *)((const char *)d + D_ROOT);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return NULL;
    }
    root = (const void *)((uintptr_t)root & ~(uintptr_t)3);
    if (!root)
        return NULL;
    memset(&c, 0, sizeof c);
    c.want = key;
    find_walk(root, (const char *)d + D_SENTINEL, 0, &c);
    return c.node;
}

/* ------------------------------------------------------------------ */
/* Label formatting                                                    */
/* ------------------------------------------------------------------ */

/* "1.5" / "1.0" / "0.5" - locale-independent, at most 3 decimals,
 * trailing zeros are trimmed but at least one decimal digit always
 * remains (1.0 never degrades to "1." or "1"). */
static void fmt_pd(double v, char *out, size_t cap)
{
    char t[48];
    char *p;

    snprintf(t, sizeof t, "%.3f", v);
    p = strchr(t, '.');
    if (p) {
        char *e = p + strlen(p);
        while (e > p + 2 && e[-1] == '0')
            e--;
        *e = '\0';
    }
    snprintf(out, cap, "%s", t);
}

/* ------------------------------------------------------------------ */
/* Detours                                                             */
/* ------------------------------------------------------------------ */

static void hook_node_added(void *self, void *uuid, void *typeVar,
                            void *map)
{
    if (g_on) {
        __try {
            if (variant_type_id(typeVar) == VT_INT) {
                int t = -1;
                char uuidN[34], name[128];
                const void *pdNode, *nameNode;
                double pd = -1.0;

                safe_read(&t, typeVar, 4);
                if (t == NODE_PROJECT && uuid && map) {
                    norm_uuid_raw((const unsigned char *)uuid, uuidN);
                    {   /* one-shot: reference uuid from the node bus,
                         * for cross-checking against the role census */
                        static volatile LONG busLogged;
                        if (!InterlockedCompareExchange(&busLogged, 1, 0))
                            g_host->log("resolution_label: node bus "
                                        "uuid=%s",
                                        uuidN[0] ? uuidN : "<none>");
                    }
                    pdNode = map_find(map, "PointDistance");
                    if (pdNode) {
                        const void *v = (const char *)pdNode + N_VAL;
                        if (variant_type_id(v) == VT_DOUBLE)
                            safe_read(&pd, v, 8);
                    }
                    name[0] = '\0';
                    nameNode = map_find(map, "Name");
                    if (nameNode)
                        variant_utf8((const char *)nameNode + N_VAL,
                                     name, (int)sizeof name);
                    if (pd > 0.0) {
                        tbl_upsert(uuidN, name, pd);
                        g_host->log("resolution_label: %s pd=%g mm",
                                    name[0] ? name : "<unnamed>", pd);
                    }
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            /* table insert is best effort */
        }
    }
    if (tramp_node_added)
        tramp_node_added(self, uuid, typeVar, map);
}

static void hook_set_cur_pd(void *self, double value)
{
    unsigned char u[16];
    char uuidN[34];
    int i;

    /* value is vendor-supplied: reject NaN/inf/negative/huge so the
     * side table never stores something fmt_pd would render as
     * "nan mm" or truncate mid-digits. */
    if (!g_on || !(value > 0.0) || value >= 1e6) {
        if (tramp_set_cur_pd)
            tramp_set_cur_pd(self, value);
        return;
    }
    __try {
        if (safe_read(u, (const char *)self + 0xd8, 16)) {
            norm_uuid_raw(u, uuidN);
            if (uuidN[0]) {
                tbl_lock();
                for (i = 0; i < TBL_MAX; i++) {
                    if (g_tbl[i].used && g_tbl[i].uuid[0] &&
                        strcmp(g_tbl[i].uuid, uuidN) == 0) {
                        g_tbl[i].pd = value;
                        break;
                    }
                }
                tbl_unlock();
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        /* refresh is best effort */
    }
    if (tramp_set_cur_pd)
        tramp_set_cur_pd(self, value);
}

/* Build "name  (X.X mm)" and swap a fresh QVariant into the return
 * slot. The slot is only ever touched by vendor calls (dtor, ctor) -
 * never by a sized copy here, because sizeof(QVariant) is not known
 * to us and an oversized write would smash the caller's frame. If a
 * fault lands between the release and the construct, the handler
 * rebuilds a plain (unsuffixed) QVariant from the saved prefix so the
 * row degrades to the stock name instead of a destroyed value. The
 * new QVariant owns a QString of its own, so nothing shared with the
 * model is written. */
static void swap_suffixed(void *sret, double pd)
{
    char num[32];
    char ascii[96];
    char tmpStr[24];
    unsigned short full[520];
    const void *qs;
    const unsigned short *ou;
    int on = -1, sn, total;

    fmt_pd(pd, num, sizeof num);
    snprintf(ascii, sizeof ascii, "  (%s mm)", num);
    sn = (int)strlen(ascii);

    qs = variant_qstr(sret);
    if (!qs || !p_strSize || !p_strUtf16 || !p_fromUtf16)
        return;
    __try {
        on = p_strSize(qs);
        if (on <= 0 || on > 400)
            return;
        ou = (const unsigned short *)p_strUtf16(qs);
        if (!ou)
            return;
        if (on + sn >= (int)(sizeof full / sizeof full[0]))
            return;
        memcpy(full, ou, (size_t)on * 2);
        {
            int i;
            for (i = 0; i < sn; i++)
                full[on + i] = (unsigned short)(unsigned char)ascii[i];
        }
        total = on + sn;
        p_fromUtf16(tmpStr, full, total);          /* temp QString   */
        p_variant_dtor(sret);                      /* release vendor */
        p_qvariant_str(sret, tmpStr);              /* new QVariant   */
        p_qstring_dtor(tmpStr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        /* Recovery for the narrow window after the release: rebuild a
         * plain QVariant from the saved prefix. If the fault landed
         * before the release this overwrites a still-live value and
         * leaks its string once - harmless next to a destroyed slot. */
        __try {
            if (on > 0) {
                char plain[24];
                p_fromUtf16(plain, full, on);
                p_qvariant_str(sret, plain);
                p_qstring_dtor(plain);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            /* nothing more can be done safely */
        }
    }
}

static void *hook_data(void *self, void *sret, void *index, int role)
{
    void *r;

    if (tramp_data)
        r = tramp_data(self, sret, index, role);
    else
        r = sret;
    /* The suffix is only shown once the QML rename-strip rewrite is
     * verified: the rename prefill reads the displayed text, so a
     * suffix without the strip could be saved into scan.proj. */
    if (!g_on || role != ROLE_NAME || !tramp_data || !g_stripOk)
        return r;
    __try {
        char tsret[24];
        char uuidN[34];
        int ttype = -1;
        double pd;

        /* node type must be Project */
        memset(tsret, 0, sizeof tsret);
        tramp_data(self, tsret, index, ROLE_TYPE);
        if (variant_type_id(tsret) == VT_INT)
            safe_read(&ttype, tsret, 4);
        p_variant_dtor(tsret);
        if (ttype != NODE_PROJECT)
            return r;

        /* The row's own uuid: role 0x101 carries a QUuid-typed
         * QVariant (meta 30); the 16 uuid bytes live at
         * union-pointer + 0x10 (layout pinned by the live dump of
         * 2026-12-10; the normalized value matches the node bus).
         * The key is rename-proof by construction: it is the node's
         * own uuid, not its name. */
        uuidN[0] = '\0';
        {
            char rs[24];
            void *pv = NULL;

            memset(rs, 0, sizeof rs);
            tramp_data(self, rs, index, ROLE_UUID);
            if (variant_type_id(rs) == VT_QUUID &&
                safe_read(&pv, rs, 8) && pv)
                norm_uuid_raw((const unsigned char *)pv + 0x10,
                               uuidN);
            p_variant_dtor(rs);
        }
        pd = tbl_find(uuidN);
        if (pd > 0.0)
            swap_suffixed(sret, pd);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        /* the vendor's value stays as it was */
    }
    return r;
}

/* ------------------------------------------------------------------ */
/* Pattern scan + Qt resolution                                        */
/* ------------------------------------------------------------------ */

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
        g_host->log("resolution_label: pattern hits=%d (need 1), "
                    "target skipped", hits);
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
    p_userType = (f_variant_type)(void *)
        GetProcAddress(qt, "?userType@QVariant@@QEBAHXZ");
    p_constData = (f_variant_data)(void *)
        GetProcAddress(qt, "?constData@QVariant@@QEBAPEBXXZ");
    p_variant_dtor = (f_variant_dtor)(void *)
        GetProcAddress(qt, "??1QVariant@@QEAA@XZ");
    p_qvariant_str = (f_qvariant_str)(void *)
        GetProcAddress(qt, "??0QVariant@@QEAA@AEBVQString@@@Z");
    p_qstring_dtor = (f_qstring_dtor)(void *)
        GetProcAddress(qt, "??1QString@@QEAA@XZ");
    p_fromUtf16 = (f_from_utf16)(void *)
        GetProcAddress(qt, "?fromUtf16@QString@@SA?AV1@PEBGH@Z");
    p_strSize = (f_str_size)(void *)
        GetProcAddress(qt, "?size@QString@@QEBAHXZ");
    p_strUtf16 = (f_str_utf16)(void *)
        GetProcAddress(qt, "?utf16@QString@@QEBAPEBGXZ");
    fp = GetProcAddress(qt, "?shared_null@QMapDataBase@@2U1@B");
    g_map_null = (const void *)fp;
    if (!p_userType || !p_constData || !p_variant_dtor ||
        !p_qvariant_str || !p_qstring_dtor || !p_fromUtf16 ||
        !p_strSize || !p_strUtf16) {
        g_host->log("resolution_label: Qt5Core helper set incomplete, "
                    "labels disabled");
        return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* QML record rewrite: strip the suffix in the rename prefill          */
/* ------------------------------------------------------------------ */

/* The rename prefill reads the displayed (suffixed) project name, so
 * the suffix must be stripped before the user can rename - otherwise
 * a rename would copy it into the field and, on save, into scan.proj.
 * The project-list record is identified by its declared raw size plus
 * a content anchor (a content-only match previously hit a smaller
 * record that happens to carry the same rename flow). The suffix is
 * enabled only after this rewrite verifies in place (g_stripOk), so a
 * failed patch leaves the name stock and the label off. */
#define QML_028_RAW 50322u
static const char QML_ANCHOR[] =
    "projectNameTextField.text = projectNameText.text\r\n";
static const char QML_REPL[] =
    "projectNameTextField.text = projectNameText.text"
    ".replace(/\\s*\\([\\d.]+ mm\\)$/, \"\")\r\n";

typedef struct {
    volatile LONG  done;
    int            patched;
    int            verifyFail;
    unsigned long  need;
    unsigned long  allowed;
} LabelQmlStat;

static int labelRecordCb(unsigned char *rec, size_t avail,
                         unsigned long recOff, void *ctx)
{
    LabelQmlStat *st = (LabelQmlStat *)ctx;
    unsigned char *text;
    unsigned raw, rsz;
    size_t used;
    unsigned char *p;
    exq_result res;

    (void)recOff;
    rsz = ((unsigned)rec[0] << 24) | ((unsigned)rec[1] << 16)
        | ((unsigned)rec[2] << 8) | (unsigned)rec[3];
    if (rsz != QML_028_RAW)
        return 0;
    /* Content match FIRST, one-shot claim second: exq_scanImage hands
     * every plausible zlib start in the image to this callback (.text
     * first), so claiming on entry burns the single attempt on the
     * first code byte that merely looks like a record and the real
     * record is never examined. multi_resolution documents the same
     * ordering rule. */
    text = exq_inflateAt(rec, avail, &raw, &used);
    if (!text)
        return 0;
    if (raw != rsz || !exq_memmem(text, raw, "tryRenameProject", 16) ||
        !exq_memmem(text, raw, QML_ANCHOR, sizeof QML_ANCHOR - 1)) {
        free(text);
        return 0;
    }
    if (InterlockedCompareExchange(&st->done, 1, 0)) {
        free(text);
        return 0;
    }
    st->allowed = (unsigned long)used;
    /* The replacement grows the text by ~33 bytes while exq_inflateAt
     * only leaves 16 bytes of slack, so splice into a private buffer
     * with headroom (the shared header stays as the other modules
     * rely on it). */
    {
        unsigned char *big = (unsigned char *)malloc(raw + 256);
        if (!big) {
            free(text);
            return 0;
        }
        memcpy(big, text, raw);
        free(text);
        text = big;
    }
    p = (unsigned char *)exq_memmem(text, raw, QML_ANCHOR,
                                    sizeof QML_ANCHOR - 1);
    {
        size_t alen = sizeof QML_ANCHOR - 1;
        size_t rlen = sizeof QML_REPL - 1;
        memmove(p + rlen, p + alen, raw - alen - (size_t)(p - text));
        memcpy(p, QML_REPL, rlen);
        raw = (unsigned)(raw - alen + rlen);
    }
    memset(&res, 0, sizeof res);
    exq_writeRecord(rec, used, text, raw, &res);
    st->patched = res.ok;
    st->verifyFail = res.verifyFail;
    st->need = res.need;
    if (res.ok)
        InterlockedExchange(&g_stripOk, 1);
    free(text);
    return res.ok;
}

/* One-shot per process: the map notification and the installer's
 * safety-net call may both arrive; the second one is a no-op. */
static volatile LONG g_qmlOnce;

static void labelQmlOnce(HMODULE mod, const char *who)
{
    LabelQmlStat st;

    if (InterlockedCompareExchange(&g_qmlOnce, 1, 0))
        return;
    memset(&st, 0, sizeof st);
    if (!exq_zlibOk) {
        g_host->log("resolution_label: %s rename-strip skipped "
                    "(zlib unavailable), label disabled", who);
        return;
    }
    exq_scanImage(mod, 4096, labelRecordCb, &st);
    if (st.patched) {
        g_host->log("resolution_label: %s project-list QML relaxed - "
                    "rename prefill strips the resolution suffix", who);
    } else if (st.verifyFail) {
        g_host->log("resolution_label: %s project-list QML write did "
                    "not verify - original record restored, label "
                    "disabled (rename stays clean)", who);
    } else if (st.need) {
        g_host->log("resolution_label: %s project-list QML strip does "
                    "not fit (need %lu, slot %lu) - label disabled",
                    who, st.need, st.allowed);
    } else {
        g_host->log("resolution_label: %s project-list QML - record "
                    "not found (vendor QML changed?) - label disabled",
                    who);
    }
}

static void labelMapCb(HMODULE base, const char *baseName, void *ctx)
{
    (void)ctx;
    if (exq_ciContains(baseName, "ScanPage_E7"))
        labelQmlOnce(base, baseName);
}

/* ------------------------------------------------------------------ */
/* Installer                                                           */
/* ------------------------------------------------------------------ */

static DWORD WINAPI installer(LPVOID unused)
{
    HMODULE sp = NULL;
    int qt_ok = 0, done = 0, attempted = 0, i;

    (void)unused;
    exq_loadZlib();
    if (exq_onMapped(labelMapCb, NULL))
        g_host->log("resolution_label: QML record watcher registered");
    else
        g_host->log("resolution_label: QML record watcher unavailable");

    for (i = 0; i < 2400 && !done; i++) {
        if (!sp)
            sp = GetModuleHandleW(L"ScanPage_E7.dll");
        if (sp && !qt_ok)
            qt_ok = resolve_qt();
        /* One attempt only. Once the module is mapped and Qt is
         * resolved, pattern misses and hook failures are
         * deterministic; retrying would re-scan and re-log every
         * 250 ms for ten minutes (and re-invoke host->hook on
         * targets that may already carry a detour). */
        if (sp && qt_ok && !attempted) {
            void *tNode, *tCur, *tData;

            attempted = 1;
            tNode = scan_pattern(sp, PAT_NODE_ADDED,
                                 sizeof PAT_NODE_ADDED);
            tCur  = scan_pattern(sp, PAT_SET_CUR_PD,
                                 sizeof PAT_SET_CUR_PD);
            tData = scan_pattern(sp, PAT_DATA, sizeof PAT_DATA);
            if (tNode && !g_hook_node_added)
                g_hook_node_added = g_host->hook(
                    tNode, (void *)hook_node_added,
                    (void **)&tramp_node_added);
            if (tCur && !g_hook_set_cur_pd)
                g_hook_set_cur_pd = g_host->hook(
                    tCur, (void *)hook_set_cur_pd,
                    (void **)&tramp_set_cur_pd);
            if (tData && !g_hook_data)
                g_hook_data = g_host->hook(
                    tData, (void *)hook_data, (void **)&tramp_data);
            g_host->log("resolution_label: hooks installed node=%d "
                        "cur=%d data=%d",
                        g_hook_node_added, g_hook_set_cur_pd,
                        g_hook_data);
            done = (g_hook_node_added && g_hook_data) ? 1 : 0;
            if (!done)
                g_host->log("resolution_label: required hooks failed, "
                            "labels disabled");
            else
                /* Safety net: if ScanPage_E7.dll was already mapped
                 * when the module started, no load notification will
                 * ever fire for it (same fallback multi_resolution
                 * uses; exq_scanBusy keeps this clear of the loader
                 * callback, and g_qmlOnce makes the pair exclusive). */
                labelQmlOnce(sp, "ScanPage_E7.dll");
        }
        if (!done && !attempted)
            Sleep(250);
        else if (attempted && !done)
            break;    /* deterministic failure: stop polling */
    }
    if (!done)
        g_host->log("resolution_label: installer gave up "
                    "(ScanPage_E7=%p qt=%d)", (void *)sp, qt_ok);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Module ABI                                                          */
/* ------------------------------------------------------------------ */

static const ExModuleInfo g_info = {
    EX_ABI_VERSION, MOD_ID, "Resolution Label", MOD_VER,
    "show each project's resolution next to its name in the list"
};

EX_EXPORT const ExModuleInfo *ex_get_info(void)
{
    return &g_info;
}

EX_EXPORT int ex_init(const ExHost *host)
{
    HANDLE th;

    g_host = host;
    /* Module-level kill switch, read from modules\resolution_label.ini
     * (the host's own modules.ini flag is checked before we are even
     * loaded; this one lets the ini shipped with the module be
     * self-documenting). */
    if (!host->cfg_int(host, "enabled", 1))
        return 1;
    /* A stale QML disk cache would replay pre-patch bytecode and hide
     * the rename-strip edit; export the switch before any QML engine
     * thread can start (same guard multi_resolution uses). */
    SetEnvironmentVariableW(L"QML_DISABLE_DISK_CACHE", L"1");
    InitializeCriticalSection(&g_tblCs);
    g_tblCsReady = 1;
    g_host->log("resolution_label: module start pid=%lu",
                (unsigned long)GetCurrentProcessId());
    th = CreateThread(NULL, 0, installer, NULL, 0, NULL);
    if (!th) {
        g_host->log("resolution_label: CreateThread failed (err=%lu), "
                    "module disabled", GetLastError());
        g_tblCsReady = 0;
        DeleteCriticalSection(&g_tblCs);
        return 1;
    }
    CloseHandle(th);
    return 0;
}

EX_EXPORT void ex_shutdown(void)
{
    /* The CS is deliberately not deleted: a detour may still be
     * running on the UI thread at shutdown, and Enter/Leave on a
     * deleted section crashes. Marking it not-ready makes the next
     * tbl_lock/tbl_unlock pair skip it; the process is exiting. */
    g_on = 0;
    g_tblCsReady = 0;
}
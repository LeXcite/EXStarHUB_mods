/*
 * multi_resolution.c - per-scan resolution in one solution.
 *
 * Version 0.2.1
 *
 * The product enforces one resolution per solution in two places.
 * The import gate is a single policy branch, lifted with one byte.
 * The settings-page lock turns out to be two-layered: a C++ flag the
 * page binds to AND the QML bindings that read it, so lifting it
 * takes a byte plus an in-memory rewrite of the page's QML source
 * (Site 2b below). Everything is re-derived from the shipped
 * 2.1.0-14 binaries and confirmed against the owner's live sessions
 * of 2026-12-09.
 *
 * ------------------------------------------------------------------
 * Site 1 - the import gate (Sn3DMultiProjects.dll)
 * ------------------------------------------------------------------
 *   importing a scan into a project refuses with error code -3 when
 *   the scan's resolution differs from the project's. The check
 *   lives in Sn3DHandleProjects::tryLoadProject:
 *
 *      ... compute |diff| * 100000.0 and min(|a|,|b|) ...
 *      comiss  xmm0, xmm1        ; min vs |diff|*1e5
 *      jnc     pass              ; tolerance met (rel. tol 1e-5)
 *      mov     edx, 0fffffffdh   ; -3: "resolution is in a different
 *      call    report            ;  setting"
 *
 *   The tolerance is effectively "must be equal". Flip jnc -> jmp so
 *   the vendor's own pass path is always taken; the -3 report
 *   becomes unreachable fallthrough. Displacement and pass target
 *   are the vendor's own - nothing is redirected.
 *
 *   Anchor: 0F 2F C1 73 14 BA FD FF FF FF - unique file-wide on
 *   2.1.0-14 (sha256 020f1180...7144); the -3 literal alone is
 *   equally unique, so there is no second import gate.
 *
 * ------------------------------------------------------------------
 * Site 2 - the settings-page lock (ScanPage_E7.dll, hub UI process)
 * ------------------------------------------------------------------
 *   The "Adjust Resolution" section of the laser scan-settings page
 *   is bound to  $scanSettingModelLaser.resolution.visible  and
 *   disappears the moment a second scan is added to the solution.
 *   The writer is the projectCountChanged lambda of
 *   ScanSettingControllerLaser (found via its own log string
 *   "void __cdecl ScanSettingControllerLaser::setProjCount(int)"):
 *
 *      cmp     eax, 1                 ; 83 F8 01
 *      setz    cl                     ; 0F 94 C1   <- flip 94 -> 93
 *      mov     [rbx+61h], cl          ; 88 4B 61   (resolution.visible)
 *      mov     rcx, [rbx+40h]         ; 48 8B 4B 40 (notify callback)
 *      test    rcx, rcx               ; 48 85 ...  (14th byte anchors)
 *
 *   where rbx = model + 0x548, the ItemData of the resolution item.
 *   That sub-object is built by the ScanSettingModelLaser ctor with
 *   key "laserPointDistance", initial value 0.5 and both flag bytes
 *   (+0x60, +0x61) initialised to 1 (a 16-bit 0x0101 store); the
 *   value double lives at +0x68 and is what the slider's Apply
 *   (ScanSettingControllerLaser::setPointDistance) writes. The live
 *   sessions pin the semantics exactly: setProjCount(1) -> section
 *   present, setProjCount(2) -> section gone.
 *
 *   Flip setz -> setae (0F 94 C1 -> 0F 93 C1): the section stays
 *   visible for projCount >= 1 instead of only projCount == 1. With
 *   zero projects it hides, as before. Everything downstream is the
 *   vendor's own multi-project Apply flow (its warning dialog and
 *   current-project DIS rewrite - observed live on 2026-12-09 with
 *   two projects present), so no vendor code path is bypassed.
 *
 *   Anchor: 83 F8 01 0F 94 C1 88 4B 61 48 8B 4B 40 48 85 - unique
 *   file-wide on 2.1.0-14 (sha256 35f98240...67e5f). A sibling copy
 *   of the same lambda exists at RVA 0x18F2B0 for a different
 *   controller variant (its sub-object sits at owner+0x78 -> +0x538,
 *   a different model class); the anchor's trailing 48 85 byte
 *   (test rcx,rcx vs mov on that site) excludes it, and the module
 *   deliberately does not touch that variant. The anchor avoids all
 *   rel32/CALL bytes, so it survives a non-preferred image base even
 *   though this DLL ships without DYNAMIC_BASE.
 *
 * Safety (both sites):
 *   - only read-only image sections are scanned, every raw-memory
 *     access is SEH-guarded;
 *   - each write is one byte via VirtualProtect (copy-on-write
 *     private page), read back and verified; vendor files,
 *     signatures and Authenticode stay intact, a restart restores
 *     stock behaviour;
 *   - unique-or-idle: a pattern with no match, or more than one
 *     stock match (or any match alongside an already-relaxed form)
 *     refuses to patch, logs why, and leaves the app stock;
 *   - idempotent: an already-relaxed byte is detected and left
 *     alone;
 *   - no vendor data is renamed or repathed: a project or scan
 *     created with this module opens in stock EXStar Hub;
 *   - every failure path logs and leaves the application untouched.
 *
 * History:
 *   0.1.0  import gate; pattern + gate semantics static-verified
 *          on 2.1.0-14; live load confirmed 2026-12-09 (gate flip
 *          logged from scanservice.exe).
 *   0.2.0  settings-page lock: one more byte (setz -> setae) keeps
 *          the resolution slider available with several scans in
 *          one solution; static-verified on 2.1.0-14, live test
 *          pending.
 *   0.2.1  fix a claim race that made 0.2.0 a no-op: patchOnce ran
 *          the done-claim (InterlockedCompareExchange, side effect)
 *          before the dll-name match (strstr), and the load callback
 *          fires for every dll the process maps - so the first
 *          unrelated dll marked both targets done unpatched and the
 *          real targets were skipped forever (no log line, no flip).
 *          Name match now precedes the claim. Also fixed anyPending
 *          in 0.2.0 reading the done pointer instead of its value.
 *   0.3.0  the 0.2.x byte flip landed (log-confirmed) but the section
 *          stayed hidden: the settings page gates the whole block on
 *          QML bindings, not just the C++ flag. Added Site 2b - an
 *          in-memory rewrite of the laser and EA settings-page QML
 *          records (first user of exstar_qrc.h) forcing the panel,
 *          slider and Apply bindings to `true`. The byte flip is kept
 *          as a secondary lift for any C++ reader of the flag.
 */

#include <windows.h>
#include <string.h>
#include <ctype.h>

#include "exstar_sdk.h"
#include "exstar_qrc.h"

#define MOD_VERSION   "0.3.0"
#define MAX_TARGETS   8

static const ExHost *g_host;
static int   g_verbose = 1;

/* ------------------------------------------------------------------ */
/* patch sites                                                         */
/* ------------------------------------------------------------------ */

typedef struct {
    const unsigned char *pat;    /* anchor, as stored in the image    */
    size_t patLen;
    int    hit;                  /* index of the byte to flip         */
    unsigned char stockByte;     /* byte value in the stock image     */
    unsigned char relaxByte;     /* byte value after the flip         */
    const char *label;           /* log label                         */
} MrSite;

/* comiss xmm0,xmm1 / jnc +0x14 / mov edx,-3:
 *   0F 2F C1        comiss xmm0, xmm1
 *   73 14           jnc    pass            <- flip 73 -> EB
 *   BA FD FF FF FF  mov    edx, 0fffffffdh (-3)
 */
static const unsigned char kGatePat[] = {
    0x0F, 0x2F, 0xC1, 0x73, 0x14, 0xBA, 0xFD, 0xFF, 0xFF, 0xFF
};
static const MrSite kGateSite = {
    kGatePat, sizeof kGatePat, 3, 0x73, 0xEB,
    "Sn3DMultiProjects.dll gate"
};

/* ScanSettingControllerLaser projectCountChanged lambda (see header):
 *   83 F8 01        cmp    eax, 1
 *   0F 94 C1        setz   cl              <- flip 94 -> 93 (setae)
 *   88 4B 61        mov    [rbx+61h], cl
 *   48 8B 4B 40     mov    rcx, [rbx+40h]
 *   48 85           test   rcx, rcx        <- anchors vs the sibling
 */
static const unsigned char kUiPat[] = {
    0x83, 0xF8, 0x01, 0x0F, 0x94, 0xC1, 0x88, 0x4B, 0x61,
    0x48, 0x8B, 0x4B, 0x40, 0x48, 0x85
};
static const MrSite kUiSite = {
    kUiPat, sizeof kUiPat, 4, 0x94, 0x93,
    "ScanPage_E7.dll resolution visibility"
};

/* one configured DLL basename bound to the site it carries */
typedef struct {
    const MrSite      *site;
    volatile LONG     *done;
    char               name[64];   /* stored lowercase */
    int                active;
} MrTarget;

static MrTarget g_targets[MAX_TARGETS];
static int      g_nTargets;
static volatile LONG g_doneGate;
static volatile LONG g_doneUi;

static const ExModuleInfo g_info = {
    EX_ABI_VERSION, "multi_resolution", "Multi Resolution", MOD_VERSION,
    "per-scan resolution: import gate relaxed, resolution controls "
    "stay available with multiple scans (C++ flag + QML bindings)"
};

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */

/* find needle in [p, p+len); offset, -1 absent, -2 unreadable. SEH. */
static long findBytes(const unsigned char *p, size_t len,
                      const unsigned char *needle, size_t n)
{
    size_t i;

    if (len < n)
        return -1;
    __try {
        for (i = 0; i + n <= len; i++)
            if (p[i] == needle[0]
                && memcmp(p + i, needle, n) == 0)
                return (long)i;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -2;
    }
    return -1;
}

static void lowerCopy(const char *s, char *out, int cap)
{
    int i;
    for (i = 0; s[i] && i < cap - 1; i++)
        out[i] = (char)tolower((unsigned char)s[i]);
    out[i] = 0;
}

/* ------------------------------------------------------------------ */
/* the patch                                                           */
/* ------------------------------------------------------------------ */

/* count matches of one variant of a site pattern in [p, p+len),
 * stop after 2 (enough to decide); sets *first to the first offset
 * when found. variant 0 = stock, 1 = already relaxed. */
static int countIn(const unsigned char *p, size_t len, const MrSite *s,
                   int variant, size_t *first)
{
    unsigned char pat[sizeof kGatePat > sizeof kUiPat
                          ? sizeof kGatePat : sizeof kUiPat];
    size_t n = s->patLen;
    int count = 0;
    size_t off = 0;

    if (n > sizeof pat)
        return 0;
    memcpy(pat, s->pat, n);
    if (variant)
        pat[s->hit] = s->relaxByte;
    while (off < len) {
        long o = findBytes(p + off, len - off, pat, n);
        if (o < 0)
            break;                        /* o == -2: unreadable section */
        if (!count)
            *first = off + (size_t)o;
        count++;
        off += (size_t)o + n;             /* instructions never overlap  */
        if (count >= 2)
            break;
    }
    return count;
}

/* One module image: count both variants (stock and relaxed) of one
 * site across all read-only sections, then flip the stock byte only
 * when it is the single, unambiguous match in the whole image. */
static void relaxSite(HMODULE mod, const MrSite *s, const char *who)
{
    unsigned char *base = (unsigned char *)mod;
    PIMAGE_DOS_HEADER dos;
    PIMAGE_NT_HEADERS nt;
    PIMAGE_SECTION_HEADER sec;
    int i, nStock = 0, nRelaxed = 0;
    size_t hit = 0, secVa = 0;

    __try {
        dos = (PIMAGE_DOS_HEADER)base;
        if (dos->e_magic != IMAGE_DOS_SIGNATURE)
            return;
        nt = (PIMAGE_NT_HEADERS)(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE
            || nt->FileHeader.NumberOfSections > 96)
            return;
        for (i = 0, sec = IMAGE_FIRST_SECTION(nt);
             i < nt->FileHeader.NumberOfSections; i++, sec++) {
            unsigned char *p;
            size_t len, f = 0;
            int c;

            if (!(sec->Characteristics & IMAGE_SCN_MEM_READ)
                || (sec->Characteristics & IMAGE_SCN_MEM_WRITE))
                continue;                 /* scan read-only code/rodata  */
            p   = base + sec->VirtualAddress;
            len = sec->Misc.VirtualSize;
            if (len < s->patLen)
                continue;
            c = countIn(p, len, s, 0, &f);
            if (c) {
                nStock += c;
                hit = f; secVa = sec->VirtualAddress;
            }
            c = countIn(p, len, s, 1, &f);
            nRelaxed += c;
            if (nStock + nRelaxed > 4)
                break;                    /* something is very odd       */
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;                           /* image unreadable            */
    }

    if (!nStock) {
        if (nRelaxed && g_verbose)
            g_host->log("multi_resolution: %s already relaxed "
                        "(before us) - nothing to do", who);
        else if (g_verbose)
            g_host->log("multi_resolution: %s mapped, pattern "
                        "absent (vendor code changed?) - staying out "
                        "of it", who);
        return;
    }
    if (nStock > 1 || nRelaxed) {
        g_host->log("multi_resolution: %s has %d stock + %d relaxed "
                    "matches - refusing to guess, app stays stock",
                    who, nStock, nRelaxed);
        return;
    }

    /* exactly one stock hit: flip the single anchor byte */
    {
        DWORD oldp;
        unsigned char *q = base + secVa + hit + (size_t)s->hit;
        int verified = 0;

        __try {
            if (VirtualProtect(q, 1, PAGE_READWRITE, &oldp)) {
                *q = s->relaxByte;
                verified = (*q == s->relaxByte);
                VirtualProtect(q, 1, oldp, &oldp);
                if (verified) {
                    FlushInstructionCache(GetCurrentProcess(), q, 1);
                    g_host->log("multi_resolution: %s relaxed at "
                                "RVA 0x%X - see the module README for "
                                "what this lifts", who,
                                (unsigned)(secVa + hit));
                } else {
                    g_host->log("multi_resolution: %s write did not "
                                "stick - app stays stock", who);
                }
            } else if (g_verbose) {
                g_host->log("multi_resolution: %s found but the page "
                            "refused the write (err=%lu) - app stays "
                            "stock", who, (unsigned long)GetLastError());
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_host->log("multi_resolution: %s write faulted - app "
                        "stays stock", who);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Site 2b - the QML side of the settings-page lock                    */
/* ------------------------------------------------------------------ */
/* The byte flip above relaxes the C++ flag, but the settings page's
 * QML still gates the whole "Adjust Resolution" block on runtime
 * bindings a second scan fails, in TWO records (the laser and the
 * EA scan-settings pages):
 *
 *   panel   visible: $scanSettingModel{Laser,EA}.resolution.visible
 *   slider  enabled: $scanSettingModel{...}.resolution.enabled
 *                      && adjustPointDistanceLayout.sliderEnable
 *   Apply   enabled: $projectInfoUiManagerE7.curCanScan && btnEnabled
 *                      && ... && adjustPointDistanceLayout.sliderEnable
 *
 * Instead of chasing every flag in C++, the QML source is rewritten
 * in the mapped image before Qt parses it: each binding becomes the
 * literal `true`, so panel, slider and Apply stay available with any
 * number of scans. The rewrite rides the shared qrc machinery
 * (exstar_qrc.h): inflate the record, edit, re-deflate at level 9
 * into the ORIGINAL compressed length, verify by re-inflating from
 * the image, restore a byte-exact backup on any mismatch. Every edit
 * only shortens the text, so the fit is guaranteed and the next
 * record's boundary never moves. Files on disk are never touched.
 *
 * Idempotent: once a binding reads `true` the search needles no
 * longer match, so a second pass changes nothing. A record that does
 * not carry the layout id is left untouched.
 */

static volatile LONG g_doneQml;

/* splice repl into buf over [a,b); shifts the tail left. Every repl
 * is shorter than its span, so this never grows the buffer. */
static void qmlSplice(unsigned char *buf, size_t *len, const char *repl,
                      size_t a, size_t b)
{
    size_t rl = strlen(repl);

    memmove(buf + a + rl, buf + b, *len - b);
    memcpy(buf + a, repl, rl);
    *len = *len - (b - a) + rl;
}

/* replace every occurrence of needle with repl; returns the count.
 * The replacement never contains the needle, so this terminates. */
static int qmlReplaceAll(unsigned char *buf, size_t *len,
                         const char *needle, const char *repl)
{
    size_t nl = strlen(needle);
    int count = 0;
    long o;

    while ((o = findBytes(buf, *len, (const unsigned char *)needle, nl)) >= 0) {
        qmlSplice(buf, len, repl, (size_t)o, (size_t)o + nl);
        count++;
    }
    return count;
}

/* replace the Apply button's enabled expression: from the unique
 * `enabled: $projectInfoUiManagerE7.curCanScan &&` through the first
 * `adjustPointDistanceLayout.sliderEnable` that follows it. The end
 * marker must sit within 1 KiB, so a missing expression can never
 * splice a runaway span. Returns 1 when replaced. */
static int qmlReplaceApply(unsigned char *buf, size_t *len)
{
    static const char kStart[] =
        "enabled: $projectInfoUiManagerE7.curCanScan &&";
    static const char kEnd[] = "adjustPointDistanceLayout.sliderEnable";
    const size_t sl = sizeof kStart - 1, el = sizeof kEnd - 1;
    long s, e;

    s = findBytes(buf, *len, (const unsigned char *)kStart, sl);
    if (s < 0)
        return 0;
    e = findBytes(buf + s + sl, *len - (size_t)(s + sl),
                  (const unsigned char *)kEnd, el);
    if (e < 0 || e > 1024)
        return 0;
    qmlSplice(buf, len, "enabled: true",
              (size_t)s, (size_t)s + sl + (size_t)e + el);
    return 1;
}

typedef struct {
    int found;       /* resolution records located             */
    int rewritten;   /* records successfully rewritten         */
    int edits;       /* individual bindings relaxed            */
    int fitFail;     /* re-deflate did not fit the record      */
    int verifyFail;  /* in-place verify failed, backup restored */
} MrQmlStat;

/* qrc record callback: relax the resolution bindings of one record */
static int qmlRecordCb(unsigned char *rec, size_t avail,
                       unsigned long recOff, void *ctx)
{
    MrQmlStat *st = (MrQmlStat *)ctx;
    unsigned char *text;
    unsigned raw = 0;
    size_t used = 0, len;
    int edits = 0;

    (void)recOff;
    text = exq_inflateAt(rec, avail, &raw, &used);
    if (!text)
        return 0;
    /* only the laser / EA scan-settings pages carry this layout id */
    if (!exq_memmem(text, raw, "adjustPointDistanceLayout", 24)) {
        free(text);
        return 0;
    }
    st->found++;
    len = raw;
    edits += qmlReplaceAll(text, &len,
        "visible: $scanSettingModelLaser.resolution.visible",
        "visible: true");
    edits += qmlReplaceAll(text, &len,
        "visible: $scanSettingModelEA.resolution.visible",
        "visible: true");
    edits += qmlReplaceAll(text, &len,
        "enabled: $scanSettingModelLaser.resolution.enabled && "
        "adjustPointDistanceLayout.sliderEnable", "enabled: true");
    edits += qmlReplaceAll(text, &len,
        "enabled: $scanSettingModelEA.resolution.enabled && "
        "adjustPointDistanceLayout.sliderEnable", "enabled: true");
    edits += qmlReplaceApply(text, &len);

    if (edits > 0) {
        exq_result res;

        exq_writeRecord(rec, used, text, len, &res);
        if (res.ok) {
            st->rewritten++;
            st->edits += edits;
        } else if (!res.fits) {
            st->fitFail++;
        } else {
            st->verifyFail++;
        }
    }
    free(text);
    return edits > 0;
}

/* one attempt per process to relax the settings-page QML of the
 * mapped UI module. Runs from the load callback or the polling
 * worker; the claim makes the (costly) image scan happen once. */
static void qmlRelaxOnce(HMODULE mod, const char *who)
{
    MrQmlStat st;

    if (InterlockedCompareExchange(&g_doneQml, 1, 0))
        return;
    memset(&st, 0, sizeof st);
    if (!exq_zlibOk) {
        g_host->log("multi_resolution: zlib1.dll not available - the "
                    "settings-page QML relax is skipped (the byte flip "
                    "still applies)");
        return;
    }
    exq_scanImage(mod, 4096, qmlRecordCb, &st);
    if (st.rewritten) {
        g_host->log("multi_resolution: %s QML relaxed - %d settings "
                    "record(s), %d binding(s) forced available (panel + "
                    "slider + Apply)", who, st.rewritten, st.edits);
    } else if (st.fitFail || st.verifyFail) {
        g_host->log("multi_resolution: %s QML relax incomplete "
                    "(fitFail=%d verifyFail=%d) - the section may stay "
                    "locked", who, st.fitFail, st.verifyFail);
    } else if (st.found) {
        if (g_verbose)
            g_host->log("multi_resolution: %s QML already relaxed "
                        "(%d record(s), nothing to change)", who, st.found);
    } else if (g_verbose) {
        g_host->log("multi_resolution: %s QML - no resolution record "
                    "found (vendor QML changed?) - staying out of it",
                    who);
    }
}

/* The loader-lock callback and the polling worker race to claim a
 * target; only the winner ever reaches relaxSite, so each pattern is
 * examined and flipped exactly once per process.
 *
 * Order matters: the name match (strstr, no side effect) MUST be
 * tested before the claim (InterlockedCompareExchange, which sets
 * done=1). mr_notify fires for EVERY dll the process maps, so if the
 * claim ran first, the first unrelated dll would mark every target
 * done without patching it and the real target would then be skipped
 * forever. Matching first means a target is only ever claimed by the
 * dll it belongs to. */
static void patchOnce(HMODULE mod, const char *name)
{
    char low[260];
    int i;

    lowerCopy(name, low, sizeof low);
    for (i = 0; i < g_nTargets; i++) {
        MrTarget *t = &g_targets[i];
        if (t->active && strstr(low, t->name)
            && !InterlockedCompareExchange(t->done, 1, 0)) {
            /* the settings-page DLL also carries the QML bindings;
             * relax those (independent claim, runs once) before the
             * byte flip so both lifts land on the same map event */
            if (t->site == &kUiSite)
                qmlRelaxOnce(mod, name);
            relaxSite(mod, t->site, name);
            return;
        }
    }
}

/* ------------------------------------------------------------------ */
/* DLL load notification: patch the image the moment it maps, before   */
/* any import can run tryLoadProject or the settings page can build.   */
/* ------------------------------------------------------------------ */

#define LDR_DLL_LOADED  1   /* LDR_DLL_NOTIFICATION_REASON_LOADED        */

/* LDR_DLL_NOTIFICATION_DATA mirrored here: <windows.h> does not
 * expose it. Field sizes/order are ABI; do not touch. */
typedef struct _MR_USTR {
    unsigned short Length;            /* bytes, not characters           */
    unsigned short MaximumLength;
    wchar_t       *Buffer;
} MR_USTR;
typedef struct _MR_NOTIF {
    ULONG    Flags;
    MR_USTR *FullDllName;
    MR_USTR *BaseDllName;
    PVOID    DllBase;
    ULONG    SizeOfImage;
} MR_NOTIF;
typedef NTSTATUS (NTAPI *MR_REGNOTIF)(ULONG flags, PVOID fn, PVOID ctx,
                                      PVOID *cookie);

static void *g_notifCookie;             /* unregister is pointless: the  */
                                        /* callback dies with the process */

static void WINAPI mr_notify(unsigned reason, const MR_NOTIF *d, void *ctx)
{
    WCHAR *wn;
    char   name[260];
    int    j;

    (void)ctx;
    if (reason != LDR_DLL_LOADED || !d || !d->DllBase || !d->BaseDllName)
        return;
    /* narrow the wide basename; non-ASCII names cannot match an ASCII
     * target anyway, truncating them is harmless */
    wn = d->BaseDllName->Buffer;
    for (j = 0; wn && (j * 2) < (int)d->BaseDllName->Length && j < 259; j++)
        name[j] = (char)wn[j];
    name[j] = 0;
    patchOnce((HMODULE)d->DllBase, name);
}

static int armNotify(void)
{
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    MR_REGNOTIF reg;

    if (!ntdll)
        return 0;
    reg = (MR_REGNOTIF)(void *)
              GetProcAddress(ntdll, "LdrRegisterDllNotification");
    if (!reg)
        return 0;
    return reg(0, (void *)mr_notify, NULL, &g_notifCookie) == 0;
}

/* ------------------------------------------------------------------ */
/* worker: arm the load notification, and poll as a safety net for a   */
/* target that was somehow already mapped before ex_init() ran         */
/* ------------------------------------------------------------------ */

static int anyPending(void)
{
    int i;
    for (i = 0; i < g_nTargets; i++)
        if (g_targets[i].active && !*(g_targets[i].done))
            return 1;
    return 0;
}

static DWORD WINAPI worker(LPVOID arg)
{
    ULONGLONG t0 = GetTickCount64();
    int notif;

    (void)arg;
    /* resolve the application's zlib on this thread, before the load
     * notification is armed: the callback runs under the loader lock,
     * where LoadLibrary must never be called. exq_loadZlib prefers the
     * already-mapped zlib1.dll and only falls back to LoadLibraryA. */
    exq_loadZlib();
    notif = armNotify();
    if (g_verbose)
        g_host->log("multi_resolution: %s", notif
            ? "watch armed (dll load notification + polling fallback)"
            : "dll notification unavailable, polling fallback only");

    while (anyPending()) {
        int i;
        for (i = 0; i < g_nTargets; i++) {
            MrTarget *t = &g_targets[i];
            HMODULE h;
            if (!t->active || *t->done)
                continue;
            h = GetModuleHandleA(t->name);   /* case-insensitive */
            if (h)
                patchOnce(h, t->name);
        }
        if (!anyPending())
            break;
        if (GetTickCount64() - t0 > 300000) {
            /* the hub and scanservice map their targets within
             * seconds; any other process never will */
            if (g_verbose)
                g_host->log("multi_resolution: a target DLL never "
                            "mapped in this process - nothing to do "
                            "here");
            break;
        }
        Sleep(GetTickCount64() - t0 < 10000 ? 20 : 500);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* module entry points                                                 */
/* ------------------------------------------------------------------ */

EX_EXPORT const ExModuleInfo *ex_get_info(void)
{
    return &g_info;
}

/* parse one ini key into the target table, binding each name to
 * `site`. Returns the number of names added. */
static int addTargets(const ExHost *host, const char *key,
                      const MrSite *site, volatile LONG *done)
{
    char list[256];
    char *tok, *save = NULL;
    int added = 0;

    if (!host->cfg_string(host, key, list, sizeof list))
        return 0;
    for (tok = strtok_s(list, ",;", &save);
         tok && added < MAX_TARGETS - g_nTargets;
         tok = strtok_s(NULL, ",;", &save)) {
        MrTarget *t;
        while (*tok == ' ')
            tok++;
        if (!*tok)
            continue;
        t = &g_targets[g_nTargets];
        lowerCopy(tok, t->name, (int)sizeof t->name);
        if (!t->name[0])
            continue;
        t->site = site;
        t->done = done;
        t->active = 1;
        g_nTargets++;
        added++;
    }
    return added;
}

/* bind one shipped default when the matching ini key is absent */
static void addDefault(const char *name, const MrSite *site,
                       volatile LONG *done)
{
    MrTarget *t;

    if (g_nTargets >= MAX_TARGETS)
        return;
    t = &g_targets[g_nTargets];
    strcpy_s(t->name, sizeof t->name, name);
    t->site = site;
    t->done = done;
    t->active = 1;
    g_nTargets++;
}

EX_EXPORT int ex_init(const ExHost *host)
{
    DWORD tid;
    HANDLE th;
    int nGate, nUi;

    g_host = host;
    g_verbose = host->cfg_int(host, "verbose", 1);

    /* The QML disk cache replays pre-compiled bytecode and would hide
     * the Site 2b record rewrite, exactly as it would hide any byte
     * patch. Exporting QML_DISABLE_DISK_CACHE before the Qt QML engine
     * comes up forces the patched QRC source to be recompiled. Setting
     * it here (not relying on popup_dim doing it) keeps this module
     * self-contained; the call is idempotent. */
    SetEnvironmentVariableW(L"QML_DISABLE_DISK_CACHE", L"1");

    nGate = addTargets(host, "modules", &kGateSite, &g_doneGate);
    nUi   = addTargets(host, "ui_modules", &kUiSite, &g_doneUi);
    if (!nGate)
        addDefault("sn3dmultiprojects.dll", &kGateSite, &g_doneGate);
    if (!nUi)
        addDefault("scanpage_e7.dll", &kUiSite, &g_doneUi);

    th = CreateThread(NULL, 0, worker, NULL, 0, &tid);
    if (!th)
        return 2;
    CloseHandle(th);

    host->log("multi_resolution v%s armed in pid=%lu: %d target module(s)",
              MOD_VERSION, (unsigned long)GetCurrentProcessId(),
              g_nTargets);
    return 0;
}

EX_EXPORT void ex_shutdown(void)
{
    /* nothing to undo: the bytes live in this process's private image
     * pages and die with the process */
}

# Multi Resolution

| | |
|---|---|
| Version | 0.3.0 |
| Status | 🚧 import-gate flip live-confirmed; settings-page lock now lifted two ways (C++ flag byte + in-memory QML rewrite), offline-verified against the shipped records, live test pending |
| Mechanism | load-image notification + **one-byte** in-memory edits in the process-private copies of `Sn3DMultiProjects.dll` (import gate) and `ScanPage_E7.dll` (settings-page C++ flag), **plus an in-memory rewrite of the two `ScanPage_E7.dll` QML records** that gate the resolution controls (the first module to use `exstar_qrc.h`) |
| Requires | vendor project stack (hub UI and/or scanservice.exe for the gate; the hub UI for the slider) |

EXStar Hub enforces one resolution per solution. The import gate is a
single policy branch, one instruction from being lifted. The
settings-page lock turns out to be **two-layered**: a C++ visibility
flag *and* the QML bindings that read it, so lifting it takes a byte
plus a rewrite of the page's QML source. Everything is re-derived from
the shipped 2.1.0-14 binaries.

## The factory behavior

All evidence from the shipped 2.1.0-14 binaries
(`Sn3DMultiProjects.dll` sha256 `020f1180...7144`, `ScanPage_E7.dll`
sha256 `35f98240...67e5f`); full chain in
[docs/research/per-scan-resolution.md](../../docs/research/per-scan-resolution.md):

```
1. import a scan into a project
   -> Sn3DHandleProjects::tryLoadProject (Sn3DMultiProjects.dll)
        project resolution   = double [project+0x100]
        scan resolution      = double [firstFrame+0x10]
        fail when |diff| * 100000.0 > min(|proj|, |scan|)   (rel. tol 1e-5)
        -> report code -3 over the service bus ("tryLoadProjectReturn")
   UI shows the product's own message:
     "You can't import this project because the resolution is
      in a different setting."

2. add a second scan to the solution ("+")
   -> ScanSettingControllerLaser::setProjCount (ScanPage_E7.dll)
        resolution.visible = (projCount == 1)
   the "Adjust Resolution" section of the scan-settings page simply
   disappears; the slider and its Apply go with it.
```

The same import validates scan mode/type (-2), alignment (-2),
name/texture/device (-4/-5/-6). Only the resolution equality is
relaxed here; everything else stays in force.

## The fix

Site 1 is a single-byte flip; site 2 needs a byte *and* a QML rewrite
(see Site 2b), because the settings page gates the whole block on QML
bindings, not just the C++ flag:

```
site 1 (import gate, Sn3DMultiProjects.dll)
  comiss xmm0, xmm1     0F 2F C1        (unchanged)
  jnc    pass           73 14     ->    EB 14   (jmp; displacement is the vendor's)
  mov    edx, -3        BA FD FF FF FF  (now unreachable fallthrough)

site 2 (settings-page C++ flag, ScanPage_E7.dll)
  cmp    eax, 1         83 F8 01        (unchanged)
  setz   cl             0F 94 C1  ->    0F 93 C1  (setae: >= 1, was == 1)
  mov    [rbx+61h], cl  88 4B 61        (unchanged; resolution.visible)
```

The site 2 byte flip is kept as a secondary lift for any C++ reader of
the flag, but on its own it was **not enough** (log-confirmed in 0.2.x:
the flip landed, the section stayed hidden). The page's QML still binds
the whole "Adjust Resolution" block to runtime expressions a second
scan fails. That is what Site 2b removes.

Site 2 details, all re-derived from the binary and the live session
logs of 2026-12-09:

* `rbx` = model + 0x548 - the `ItemData` of the resolution item. The
  `ScanSettingModelLaser` ctor builds it with key `laserPointDistance`,
  initial value 0.5, and both flag bytes (+0x60, +0x61) set to 1 (one
  16-bit `0x0101` store); the value double lives at +0x68 and is what
  the slider's Apply (`setPointDistance`) writes.
* The lambda was located through its own log string
  `void __cdecl ScanSettingControllerLaser::setProjCount(int)`.
* Session logs pin the semantics: `setProjCount(1)` -> section
  present; `setProjCount(2)` (fired the moment "+" created the second
  scan) -> section gone.
* With the flip, the section stays visible for `projCount >= 1`; with
  zero projects it hides, as before. Applying with several scans then
  runs the vendor's own multi-project path - its warning dialog and
  current-project resolution rewrite - observed live on 2026-12-09
  with two projects present. No vendor code path is bypassed.
* A sibling copy of the same lambda exists at RVA 0x18F2B0 for a
  different controller variant (its sub-object sits at owner+0x78 ->
  +0x538, a different model class). The anchor's trailing `48 85`
  byte excludes it, and the module deliberately does not touch it.

### Site 2b - the QML side of the lock (the actual fix)

The settings page is two QML records inside `ScanPage_E7.dll`'s qrc
blob: the **laser** scan-settings page and the **EA** scan-settings
page. Each gates the whole "Adjust Resolution" block on bindings a
second scan fails:

```
panel   visible: $scanSettingModel{Laser,EA}.resolution.visible
slider  enabled: $scanSettingModel{...}.resolution.enabled
                   && adjustPointDistanceLayout.sliderEnable
Apply   enabled: $projectInfoUiManagerE7.curCanScan && btnEnabled
                   && ... && adjustPointDistanceLayout.sliderEnable
```

Rather than chase every flag in C++, the module rewrites the QML
**source** in the mapped image, before Qt parses it: each of those
bindings is replaced by the literal `true`, so panel, slider and Apply
stay available with any number of scans. This is the first module to
use the shared qrc machinery ([exstar_qrc.h](../../include/exstar_qrc.h)):

* the record is located by content (it carries the
  `adjustPointDistanceLayout` layout id), not by a hardcoded offset;
* inflate -> edit -> re-deflate at level 9 into the **original**
  compressed length, so the next record's boundary never moves;
* a byte-exact backup is taken first and the patched record is
  re-inflated from the image and byte-compared; any mismatch restores
  the backup verbatim;
* every edit only **shortens** the text, so the fit is guaranteed
  (offline-measured on 2.1.0-14: laser record 9777 -> 9507 bytes,
  EA record 8094 -> 7906, both fit with room to spare);
* the QML disk cache is disabled (`QML_DISABLE_DISK_CACHE=1`) so the
  patched source is recompiled instead of replayed from pre-compiled
  bytecode.

The rewrite is idempotent: once a binding reads `true` the search
needles no longer match, so a second pass changes nothing. Files on
disk are never touched; a restart restores stock behavior.

## How the bytes are found (no hardcoded offsets)

Site 1 anchor:

```
0F 2F C1 73 14 BA FD FF FF FF   ; comiss; jnc+0x14; mov edx,-3
```

unique across the whole 2.4 MB `Sn3DMultiProjects.dll` (verified over
every loaded segment); the `-3` literal (`BA FD FF FF FF`) is equally
unique - there is no second import gate in the DLL.

Site 2 anchor:

```
83 F8 01 0F 94 C1 88 4B 61 48 8B 4B 40 48 85
; cmp eax,1; setz cl; mov [rbx+61h],cl; mov rcx,[rbx+40h]; test rcx,rcx
```

unique across the whole `ScanPage_E7.dll` (verified over every loaded
segment; the sibling variant at 0x18F2B0 diverges at the last byte).
The anchor contains no rel32/CALL bytes, so it survives a non-preferred
image base even though the DLL ships without `DYNAMIC_BASE`.

At map time (a `LdrRegisterDllNotification` callback, i.e. before any
import can run or the settings page can build) the module counts both
the stock and the already-relaxed form of each pattern across
read-only image sections:

| finding | action |
|---|---|
| exactly one stock form | flip the anchor byte, read back, log the RVA |
| relaxed form present | already done (idempotent) |
| absent | vendor changed the code - stay out, app stays stock |
| ambiguous (>1 stock, or mixed) | refuse, log, app stays stock |

Each write is one byte via `VirtualProtect` (copy-on-write private
page): files on disk, signatures and vendor updates are untouched, a
restart restores stock behavior, and disabling the module + restart
reverts.

## Data compatibility

Nothing is renamed or repathed. The module gates one import-time
comparison and one UI visibility condition in memory; projects and
scans keep the vendor's on-disk layout, and any project or scan
created while the module is on opens in stock EXStar Hub with the
module removed. A mixed-resolution project is ordinary vendor data -
stock just refuses to *create* it, which is exactly what this module
unblocks. The multi-scan Apply rewrite of the current project's
resolution is the vendor's own behavior, unchanged.

## Which process has to run it

The two sites live in different processes: the import gate in
`Sn3DMultiProjects.dll` (scanservice.exe and/or the hub), the
settings-page lock in `ScanPage_E7.dll` (the hub UI). The module
ships **sibling-capable**: the Mod Manager keeps it in
`[host] sibling_modules`, and each flip lands in every process that
maps its target. The patches are safe wherever they land -
pattern-anchored, unique-or-idle, one byte, SEH-guarded.

## Tuning

```ini
modules    = sn3dmultiprojects.dll   ; DLL basenames carrying the import gate
ui_modules = scanpage_e7.dll         ; DLL basenames carrying the settings lock
verbose    = 1                       ; log the patched RVAs (needs [host] log = 1)
```

Expected log lines ( `%LOCALAPPDATA%\ExStarHubMods\mod.log` ) on a
working machine, per process that maps a target:

```
host: module 'multi_resolution' v0.3.0 (per-scan resolution: ...)
multi_resolution: v0.3.0 armed in pid=...: 2 target module(s)
multi_resolution: ScanPage_E7.dll relaxed at RVA 0x1AD49F - see the module README ...
multi_resolution: ScanPage_E7.dll QML relaxed - 1 settings record(s), 4 binding(s) forced available (panel + slider + Apply)
multi_resolution: Sn3DMultiProjects.dll relaxed at RVA 0xB9132 - see the module README ...
```

The hub maps `ScanPage_E7.dll` (both the byte flip and the QML rewrite
land there); scanservice maps `Sn3DMultiProjects.dll` (the import
gate). The QML line appears once per process that maps the UI DLL.

## Limitations / open items

* Anchored to these instruction forms; a vendor rebuild that changes
  either is detected (pattern absent or ambiguous) and leaves the app
  stock rather than guessing.
* The Site 2b QML rewrite is anchored to the binding **strings** above
  and to the `adjustPointDistanceLayout` layout id. A vendor rebuild
  that renames any of them is detected ("no resolution record found")
  and leaves the page stock rather than guessing.
* The sibling settings lambda at 0x18F2B0 (other controller variant)
  is intentionally untouched; if a non-laser device family ever needs
  the same relaxation, it gets its own anchor.
* Site 2b forces the panel, slider and Apply bindings to `true`
  unconditionally, which also lifts the vendor's "not while scanning /
  previewing" guard on those controls. The settings page is not
  reachable mid-scan in normal use, and Apply still runs the vendor's
  own multi-project flow, so this matches the observed behavior; if a
  live test shows a mid-scan state that must stay locked, the guard
  goes back in as a narrowed condition.
* Live verification pending: stock -3 repro, import success with the
  module on, neighbour gates (-2/-4/-5/-6) still firing, the section
  present **and usable** with two scans (the 0.3.0 QML rewrite), and
  downstream behavior of mixed-resolution projects (cloud generation,
  common mesh, export).
* Companion shipped: the `resolution_label` module (v0.2.0) shows each
  project's resolution next to its name in the project list - design
  and live verification recorded in the research doc §6 and the
  module's README.

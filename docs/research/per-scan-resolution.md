# Per-scan resolution in one project - gate analysis

Research record for the `multi_resolution` module. Every fact below was
re-derived from the vendor binaries installed with EXStar Hub 2.1.0-14
(file stamp 3.1.49) on the development machine; nothing is carried over
from any other source.

Target: `Sn3DMultiProjects.dll`, 2 412 688 bytes,
sha256 `020f118094315c7eb2cd330a4e6f269efe97e2f9d3b9504471fa3b37c1647144`,
version 1.475.0, image base `0x180000000`.

---

## 1. The problem

Importing a scan into a project whose resolution differs from the
scan's own resolution is refused by the vendor with error code -3. The
product's own QML names it (resource record `ProjectList_E7` inside
`ScanPage_E7.dll`, inflated from the vendor's compressed qrc):

> "You can't import this project because the resolution is
> in a different setting."

The same record maps the neighbouring import error codes, which
corroborates the code numbering: -1 current project, -2 scan mode/type,
-3 resolution, -4/-5 texture mismatch, -6 device.

## 2. Where the check lives

`Sn3DHandleProjects::tryLoadProject`, Ghidra function `FUN_1800b8ba0`
(`0x1800b8ba0`-`0x1800b9795`, ~3 KB, seven log calls tagged
`"Sn3DHandleProjects::tryLoadProject"`). The vendor's build path in the
log strings names the source file `sn3dhandleprojects.cpp`.

The resolution comparison sits at `0x1800b90ca`-`0x1800b914b`:

```
MOVSD  XMM2, [RSI+0x100]        ; project resolution (double)
CVTPD2PS XMM2, XMM2
MOVSD  XMM0, [RBP+0x10]         ; imported scan first-frame resolution (double)
CVTPD2PS XMM0, XMM0
MOVAPS XMM1, XMM0
SUBSS  XMM1, XMM2               ; diff = scanRes - projRes
... abs() of all three via sign-mask at 0x1801ae4c0 (0x80000000) ...
LEA    RAX, [RSP+0x38]          ; &|scanRes|
LEA    RCX, [RSP+0x3c]          ; &|projRes|
COMISS XMM2, XMM0               ; |projRes| vs |scanRes|
CMOVBE RAX, RCX                 ; RAX -> min(|projRes|, |scanRes|)
MULSS  XMM1, [0x1801ae478]      ; |diff| * 100000.0   (0x47C35000)
MOVSS  XMM0, [RAX]              ; XMM0 = min(|projRes|, |scanRes|)
COMISS XMM0, XMM1               ; min vs |diff|*1e5
JNC    0x1800b914b              ; tolerance met -> continue checks
MOV    EDX, 0xfffffffd          ; -3
MOV    RCX, RSI
CALL   FUN_1800a1a30            ; packs tryLoadProjectReturn into the IPC reply
XOR    BL, BL
```

Semantics: **fail when `|diff| * 100000.0 > min(|a|, |b|)`**, i.e. a
relative tolerance of 1e-5 - effectively "resolutions must be equal".

`FUN_1800a1a30` builds the response map under the key
`"tryLoadProjectReturn"` and ships it over the service interface.

## 3. The patch point

| fact | value |
|---|---|
| gate instruction | `0x1800b9135: 73 14` (JNC +0x14 -> pass path `0x1800b914b`) |
| flip | one byte, `73` -> `EB` (JMP), displacement untouched |
| anchor pattern | `0F 2F C1 73 14 BA FD FF FF FF` (10 bytes) |
| pattern uniqueness | **exactly 1 match** in the whole image (all loaded segments searched; hit at RVA `0xB9132`, file offset 754994) |
| `-3` literal `BA FD FF FF FF` | also **exactly 1 match** - there is no second resolution gate in the DLL |
| constants verified | `0x1801ae478` = 100000.0f (`00 50 C3 47`), `0x1801ae4c0` = sign mask (`00 00 00 80`) |

After the flip the failure branch (`MOV EDX,-3` + report call) becomes
unreachable fallthrough; the pass path is the vendor's own
"tolerance met" continuation, so everything after the resolution check
runs exactly as the vendor wrote it.

Neighbouring checks are NOT touched (by design):

| check | code | operand |
|---|---|---|
| scanMode / scanType / scanOption | -2 | `double [obj+0xF8]` family |
| alignType | -2 | `float [obj+0x118]` |
| name / texture type / device | -4 / -5 / -6 | `+0x10A` / `+0x110` family |

So a scan must still match the project in type and texture mode; only
the resolution equality is relaxed.

## 4. Data model notes

- Resolution is a **point distance** (double, millimetres), stored per
  project at `[projectObject+0x100]`.
- The imported scan's value comes from its first frame
  (`[rbp+0x10]` in the gate).
- Config-map key aliases queried in priority order by the vendor's
  settings reader (`FUN_18005e380`): `DIS`, `dis`, `ScanPointDistance`,
  `SCAN_RESOLUTION_VALUE`, `fusionDis`, `SOPHISTICATED_DIS`.
- Global config keys `resolutionRange` and `ScanResolutionGrade` are
  written by five static initialisers (one per provider class) - they
  are key plumbing, not gates.
- The UI layer (`ScanPage_E7.dll`) keeps the current scan's distance as
  `ProjectInfoUiManagerE7::curPointDistance` (QML-visible, NOTIFY
  `curPointDistanceChanged`), and the node-info field table carries a
  per-node `PointDistance` entry next to `Uuid`, `Name`, `AlignType`,
  `ScanConfig`, `FrameCount` - the per-node value exists in the UI
  layer too (basis for the label feature, see §6).

## 5. Process placement (open, phase 2)

`Sn3DMultiProjects.dll` is known to run inside `scanservice.exe`
(selective_mesh precedent). Which process executes `tryLoadProject`
during an import - the hub UI or scanservice - is not yet established;
the module therefore ships as a sibling-capable module so the flip is
present in every process that maps the DLL. The patch is safe
wherever it lands: pattern-anchored, unique-or-idle, one byte,
SEH-guarded.

## 6. Companion: resolution label in the project list (implemented)

Requirement: show each project's resolution next to its name in the
project list (the `ProjectList_E7` tree, inside `ScanPage_E7.dll`).
Shipped as the separate module `resolution_label` (v0.2.0); see its
[README](../../modules/resolution_label/README.md).

Facts established from our binaries and the live session:

- Tree model (`ProjectListModelE7`) role map recovered from
  `roleNames()` (`FUN_18011b010`, ScanPage_E7.dll): `0x101 nodeUuid`,
  `0x102 nodeType` (0 = Project), `0x103 nodeName`, `0x104 nodeVisible`,
  `0x105 nodeSelected`, `0x106 nodeEmpty`, `0x107 nodeExpand`.
  **No resolution role.**
- Role `0x101` carries the node uuid as a `QUuid`-typed `QVariant`
  (meta type 30); the 16 uuid bytes live at **union-pointer + 0x10**.
  Live-verified 2026-12-10: the normalized value read this way matches
  the node-bus uuid exactly, so it is a rename-proof key. (A sweep of
  the string roles `0x100..0x118` found no plain uuid string; the uuid
  is only reachable through the typed QVariant.)
- The node-info field table (`ProjectInfo.Uuid.Name.Visible.Selected.
  Create.PointDistance.AlignType.ScanConfig...`) proves the UI layer
  carries `PointDistance` per node; the node bus
  (`ProjectInfoUiE7::handleNodeAdded`) delivers it as a double under
  the key `"PointDistance"`.
- The project delegate's rename flow is live in this build:
  `enterEdit()` copies the displayed `nodeName` into the edit field and
  `tryRenameProject(uuid, fieldText)` writes it back - so any suffix
  appended to the shown name MUST be stripped before the rename field
  is filled, or it leaks into the on-disk project name (forbidden: the
  vendor's data layout stays the vendor's).
- The point-cloud and marker child rows carry hardcoded QML labels
  (`qsTr("Point Cloud")`, `qsTr("Marker")`), not `nodeName`, so only
  project rows are labelled.
- The project-list QML is resource record `028` of `ScanPage_E7.dll`
  (declared raw size 50322); its rename-prefill line is a unique
  anchor.

Design (implemented): a display-only suffix on the name served by the
`data()` detour, keyed by the node's own uuid (rename-proof), plus an
in-memory QML record rewrite that strips the suffix in `enterEdit()`.
Both mechanisms are precedented in this framework (detour + compressed
qrc rewrite via `include/exstar_qrc.h`). The suffix is gated on the
strip rewrite verifying in place, so a failed patch shows no suffix
rather than risk a leak.

Live-verified 2026-12-10 (deployed sha256
`C6AB66B50DEB18B6575ABB5C0F4C6A78EA816D4F9403AC698650CD13ECC6DB24`):
suffix shown next to each project name; rename prefill clean; suffix
survives a rename (uuid key); the saved `scan.proj` files carry clean
names and no `(X.X mm)` string.

## 7. Verification plan

1. Static (done): pattern uniqueness over all segments, `-3` literal
   uniqueness, constant values, pass/fail branch semantics.
2. Live (user's machine, phase 2):
   - stock repro: project at resolution A, scan at resolution B ->
     import refused with the -3 message;
   - with module on: same import succeeds;
   - neighbour gates still fire: wrong scan type / texture mode still
     refused with -2/-4/-5/-6;
   - downstream behaviour with mixed resolutions: cloud generation,
     common mesh, export - observe and record.
3. Compatibility: projects/scans created with the module on must open
   in stock EXStar Hub with the module removed (nothing on disk is
   written by the module; the check only gates an import that the user
   explicitly performs).

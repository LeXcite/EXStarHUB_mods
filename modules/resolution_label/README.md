# Resolution Label

| | |
|---|---|
| Version | 0.2.0 |
| Status | ✅ live-verified 2026-12-10 (suffix shown, rename prefill clean, suffix survives a rename, `scan.proj` clean) |
| Mechanism | three detours in the process-private copy of `ScanPage_E7.dll` (node-add bus, `setCurPointDistance`, tree-model `data()`) **plus an in-memory rewrite of the project-list QML record** that strips the suffix in the rename prefill (uses `exstar_qrc.h`) |
| Requires | the hub UI (`ScanPage_E7.dll`); pairs with `multi_resolution` to make a mixed-resolution solution readable |

EXStar Hub keeps one resolution per solution and shows no per-project
value in the project list. This module makes each project's own point
distance visible next to its name - `Renamed  (5.0 mm)` - without ever
writing a display artifact into vendor data. Everything is re-derived
from the shipped 2.1.0-14 binaries.

## The factory behavior

The project list is a `QAbstractItemModel` tree (`ProjectListModelE7`,
inside `ScanPage_E7.dll`). Its delegate binds the row label to the
`nodeName` role, and `data()` serves it straight from the model. The
model exposes these custom roles (recovered from `roleNames()` at
`FUN_18011b010`):

```
0x101 nodeUuid      0x102 nodeType (0 = Project)   0x103 nodeName
0x104 nodeVisible   0x105 nodeSelected             0x106 nodeEmpty
0x107 nodeExpand
```

There is **no resolution role**. The per-project point distance travels
on a separate bus: `ProjectInfoUiE7::handleNodeAdded(QUuid const&,
QVariant const& type, QMap<QString,QVariant>& map)` receives the node
uuid plus a map carrying `"PointDistance"` (a double) and `"Name"`. The
manager's `ProjectInfoUiManagerE7::setCurPointDistance(double)` keeps
the current project uuid at `self+0xd8`.

The rename flow is the trap: the project delegate's `enterEdit()`
copies the **displayed** `nodeName` into the edit field and
`tryRenameProject(uuid, fieldText)` writes it back. Any suffix appended
to the shown name would therefore be saved into `scan.proj` on a
rename - forbidden (the vendor's on-disk layout stays the vendor's).

## The fix

```
1. node-add bus  -> side table: uuid -> point distance
   handleNodeAdded (type == Project) stores { uuid, pd } keyed by the
   normalized node uuid; setCurPointDistance refreshes the current row.

2. data() detour -> display-only suffix
   for role 0x103 on a Project row: resolve the row's own uuid, look
   the distance up, and swap a FRESH QVariant holding "name  (X.X mm)"
   into the return slot. The vendor's QVariant is released first, then
   a new one (owning its own QString) is constructed in place; the
   model's stored name is never written to.

3. QML rewrite   -> keep the rename field clean
   the project-list record's rename prefill
       projectNameTextField.text = projectNameText.text
   is rewritten in memory to
       projectNameTextField.text = projectNameText.text
           .replace(/\s*\([\d.]+ mm\)$/, "")
   so the suffix is stripped before the user can rename. The suffix is
   only ever shown once this rewrite verifies in place (g_stripOk), so
   a failed patch leaves the name stock and shows no suffix at all.
```

### The rename-proof uuid key

The side table is keyed by the node's **own uuid**, not its name, so a
vendor rename cannot desynchronize it. The uuid is read from role
`0x101`, which carries a `QUuid`-typed `QVariant` (meta type 30); the
16 uuid bytes live at **union-pointer + 0x10** (layout pinned by a live
memory dump on 2026-12-10 - the normalized value matched the node-bus
uuid exactly). Reading it:

```
tramp_data(self, sret, index, 0x101)   -> QVariant (meta 30)
union pointer = *(void**)sret          -> heap block
uuid bytes    = block + 0x10, 16 bytes -> normalized 32-hex key
```

### Value formatting

`fmt_pd()` renders the distance locale-independently with at least one
decimal digit and trailing zeros trimmed: `5 -> "5.0"`, `1.6 -> "1.6"`,
`0.15 -> "0.15"`, `0.5 -> "0.5"`. NaN/inf/negative/huge values from the
bus are rejected before they reach the table.

## How the bytes are found (no hardcoded offsets)

Three unique anchor patterns are re-scanned from the shipped
2.1.0-14 `ScanPage_E7.dll` over every executable section at map time:

| pattern | target |
|---|---|
| `PAT_NODE_ADDED` | `handleNodeAdded` prologue (frame 0x190) |
| `PAT_SET_CUR_PD` | `setCurPointDistance` prologue |
| `PAT_DATA` | tree-model `data()` prologue |

Each must match **exactly once** (more than 8 hits, or zero, and the
module stays out and logs). The QML record is located by its declared
raw size (`50322`, the u32 big-endian before the zlib stream) **plus**
a content anchor (`tryRenameProject` + the prefill line) - a
content-only match previously hit a smaller record that carries the
same rename flow.

## Safety

- every foreign (vendor-heap) read is SEH-guarded; the `data()` detour
  leaves the vendor's value untouched on any fault;
- the `data()` return slot holds a `QVariant` (16 bytes on x64). It is
  only ever touched by vendor calls (destructor / constructor) - never
  by a sized copy from the module (an earlier revision crashed by
  smashing the slot with an oversized `memcpy`);
- the QML rewrite re-deflates at level 9 into the **original**
  compressed length, takes a byte-exact backup first, re-inflates the
  patched record from the image and byte-compares it; any mismatch
  restores the backup verbatim (the write path is the shared, already
  live-verified `exstar_qrc.h` machinery);
- the suffix is gated on the verified rewrite (`g_stripOk`): if the
  record cannot be patched safely, the name stays stock and no suffix
  is shown, so a rename can never persist one;
- `QML_DISABLE_DISK_CACHE=1` is exported before any QML thread starts,
  so the patched source is recompiled instead of replayed from stale
  bytecode;
- nothing is written to disk; vendor data (names, paths) is never
  mutated, so projects keep opening in stock EXStar Hub with the module
  removed.

## Data compatibility

The suffix is a pure display artifact, recomputed on every repaint from
an in-memory side table. The model's stored name is never touched, and
the rename prefill strips the suffix before it can be saved. Verified
live on 2026-12-10: after renaming a project with the module on, the
saved `scan.proj` carries the clean name and no `(X.X mm)` string
(`leak_hits = 0` across every project file). Removing the module
restores the stock list byte for byte.

## Tuning

```ini
enabled = 1    ; 0 disables the module (the host's modules.ini flag is
               ; checked before load; this one is the module's own)
```

Expected log lines ( `%LOCALAPPDATA%\ExStarHubMods\mod.log` ):

```
resolution_label: module start pid=...
resolution_label: QML record watcher registered
resolution_label: ScanPage_E7.dll project-list QML relaxed - rename prefill strips the resolution suffix
resolution_label: hooks installed node=1 cur=1 data=1
resolution_label: node bus uuid=...
resolution_label: Renamed pd=5 mm
```

## Limitations / open items

- Anchored to this vendor build's instruction prologues, QML strings
  and record size. A vendor rebuild that changes any of them is
  detected (pattern ambiguous/absent, record not found) and leaves the
  app stock rather than guessing.
- The uuid block offset (`+0x10`) is pinned to the 2.1.0-14 data
  layout; a vendor change to that structure would stop the key from
  matching (the row then shows no suffix, never a wrong one).
- A project only gets a suffix once the node-add bus has delivered its
  `PointDistance` (or `setCurPointDistance` has run for it); projects
  present before the module loads pick the value up on the next bus
  event or resolution change.
- The point-cloud / marker child rows carry a hardcoded QML label
  (`qsTr("Point Cloud")`), not `nodeName`, so they are deliberately
  left untouched; only project rows are labelled.
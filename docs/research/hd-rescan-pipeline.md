# HD rescan in EXStar Hub 2.1.0-14 - pipeline research

Research record, 2026-12-10. Question: how does the stock HD-rescan
capability work, what is its full pipeline, and why is it not exposed in
the program? Every fact below was re-derived from the vendor binaries
installed with EXStar Hub 2.1.0-14 on the development machine, the
vendor's own session logs on that machine, and the user's own scan
data. Nothing is carried over from any other source.

Target environment:

| item | value |
|---|---|
| product | EXStar Hub 2.1.0-14 (exe file stamp 3.1.49) |
| device | Einstar Rockit (TX2), serial R2EBBBE179L15B |
| firmware | 1.71 (decoded 2026-11, see scanner-data-surface doc) |
| device plugin | `syncservice\device\TX2Plugin.2.4.1.dll` |
| hub UI stack | `ScanPage_E7.dll` (10 859 656 B, sha256 `35f98240...67e5f`) |
| scan data sample | `D:\3D\3D Scanner\Group_1` (3 projects, created 2026-12-10) |

Binary evidence index (sha256 prefixes, full paths under
`C:\Program Files\Shining3d\EXStar Hub\`):

| file | sha256 (16) | size |
|---|---|---|
| `ScanPage_E7.dll` | `35F982407B2E1947` | 10 859 656 |
| `Sn3DAlgorithmWrapper.dll` | `A47BFC435651DF7B` | 3 338 376 |
| `SnAlgAppPlat.dll` | `59B4BE344F63892F` | 5 198 992 |
| `algorithmLzy.dll` | `8F46A03084BB1987` | 8 636 048 |
| `Sn3DDigitGlobal.dll` | `1982BE6C4EF0BF7D` | 39 568 |
| `ScanAlignFusionProcess.dll` | `15DA2C66C45B55A4` | 1 532 048 |
| `scandatamanager.dll` | `63281710E660E179` | 805 512 |
| `Sn3DMultiProjects.dll` | `020F118094315C7E` | 2 412 688 |
| `Sn3DFile.dll` | `1FB51B4C6ED7A5BF` | 2 435 720 |
| `librenderkit.extensions.digit.dll` | `2AB33FDC9EBFA1B7` | 4 034 184 |
| `TX2Plugin.2.4.1.dll` | `E970F6A5F31C4C85` | 1 193 968 |

Log evidence: `C:\Users\Public\Shining3d\EXStar Hub\log\`
(hub session `EXStar Hub_20261210_142306_215.log`, scanservice
`scanservice_20261210_143249_793.log`, both 2026-12-10).

---

## 0. Summary (TL;DR)

1. **There is no standalone HD-rescan session in 2.1.0-14.** The name
   family `localHd` / `hdStart` / `HdCapture` / `hdRescan` has **zero
   occurrences in every DLL of the installation** (full binary sweep)
   and zero occurrences in all 53 compressed QML records of
   `ScanPage_E7.dll` (full qrc scan). The `ScanState` machine has no
   rescan state. Whatever HD-rescan UI existed in older product lines
   is simply not present in this build - it was not hidden or gated;
   the entry point does not exist.

2. **What the program does instead is a three-part model:**
   - *Resolution is a fusion parameter, not a capture parameter.*
     Changing the point distance re-fuses the already-captured raw
     frames at a new voxel size (`[TXPointDisTrace][laserResetFusion]`
     flow: `voxelDis`, `useDoubleVoxel`, `resetRebuild`,
     `Sn3DLaserRebuildProcessController`) - no rescanning happens.
   - *More coverage/detail is a manual, guided operation.* The vendor
     ships a quality heatmap ("model quality spectrum": green =
     sufficient, yellow = needs more scanning), a hole-view mode, and
     an explicit prompt after a resolution change: "after adjusting the
     point distance it is recommended to perform supplementary scans
     following the model quality spectrum". The user rescans by hand,
     at the same resolution, guided by the overlay.
   - *Bigger objects are split into several scans/projects and merged
     afterwards* through common markers or features ("model align"
     step; `MergeStatus` persisted per scan by `scandatamanager.dll`).

3. **The capture density is fixed by the device.** The Rockit
   firmware 1.71 provides laser patterns `left25.bin` / `right25.bin`
   (25-line cross, one per camera) and `parallel7.bin` (7-line
   parallel); the hub sets the grade once per project
   (`LASER_GRADE=50` in the live logs) and the UI offers only Cross vs
   Parallel light-source modes, gated on point distance >= 0.05 mm.
   There is no denser capture mode reachable from the UI or the device
   plugin in this build.

4. **All the plumbing a region-rescan module would need is present but
   unwired for that purpose:** region clip manager (`ClipAlgManager`),
   tracking-result capture/restore (`ScanFlow::getTrackResult` /
   `restoreWithResultData`), scene selection masks
   (`Sn3DViewSelector::selectImageInfo`), clip sync in the fusion
   pipeline (`ScanFlow::clipSync`, `getPlaneAndClipCloud`), laser
   density setter (`set_match_plane_id` family in `algorithmLzy.dll`),
   and an already-lifted mixed-resolution import gate (our
   `multi_resolution` module). Section 6 maps each block.

5. **Why the developers did not enable it** (evidence-based, section
   5): the data model enforces one resolution per solution in three
   places; resolution changes are re-fusion, not re-capture; capture
   density is firmware-fixed; cross-scan alignment is only guaranteed
   through common markers; and the product UX is built around "show the
   user where to scan" (heatmap) rather than automating region
   rescans. The enum table still carries the hooks of a planned HD
   path (`ScanMode.HandheldHD_E7`, `ScanConfig.HighPrecision`) that
   this device family and build never wire up.

---

## 1. Method

- Full-binary ASCII string sweeps (per DLL) for the HD-rescan name
  family, clip/track/selector APIs, resolution keys.
- Full qrc record scan of `ScanPage_E7.dll` (53 records inflated,
  819 985 bytes of QML text) - confirms the QML dump used by earlier
  modules is complete and contains no HD panel.
- PE export-table enumeration (own parser) for `ClipAlgManager`,
  `ScanFlow`, selector APIs.
- Live vendor logs from 2026-12-10 sessions (hub + scanservice):
  project creation, scan state transitions, point-distance traces.
- User scan data: `scan.proj` XML, `frame0` layout, laser pattern and
  calibration files.
- Prior in-repo research: `per-scan-resolution.md` (import gate),
  `multi_resolution` README (settings-page lock),
  `scanpage-qml-resources.md` (qrc protocol).

---

## 2. The state machine and the enums (what the program knows)

The QML singleton `SnComDef_Scan` is registered by
`Sn3DDigitGlobal.dll` (39 568 B). Its full enum table (single
null-separated block at file offset ~0x3A00) defines the vocabulary of
the scan page:

| enum | values |
|---|---|
| `ScanMode` | Unknown, LASER_UE, IR_E10, Fix_E7, **HandheldHD_E7**, HandheldRapid_E7, IR_E3_H, WL_E3_H, IR_TX3, IR_TX4, Laser_TX4, IRSpeckle, WLSpeckle, Sequence, Fix |
| `AlignType` | None, Feature, Texture, Marker, GlobalMarker, EncodeMarker, Turntable |
| `ScanConfig` | Nonrigid, **HighPrecision**, SmallObject, Laser |
| `ScanState` | Initial, Preview, Scan, Pause, NormalScan, TurntableScan, TurntablePause, GlobalRegistertion, Stop, Edit, ClipPlane, Align |
| `ScanTargetData` | FrameMarker, PointCloud |
| `ScanPrompt` | OK, TrackLost, NoData, TooNear, TooFar, TooFast, TooFlat, NoMarker, NoMarkerAndFlat |
| `PointCloudState` | Origin, GeneratedCloud, OptimizedGenerateCloud, NeedRegenerateCloud, Meshed |
| `PointCloudStateV2` | Generate, Optimize, **ChangeDistance** |
| `LaserLightModel` | Cross, Parallel |
| `MaterialType` | MT_NORAML, MT_DARK, MT_REFLECT |

Observations:

- **No rescan state exists.** The machine runs
  Initial -> Preview -> Scan -> Pause -> Stop, then either back to
  Initial (new scan), to Edit, or to ClipPlane/Align. Live log
  2026-12-10 confirms the numbering:
  `setCurScanState(int) 0 1` (Initial->Preview), `1 2` (Preview->Scan),
  `2 3` (Scan->Pause), `3 8` (Pause->Stop), `8 0` (Stop->Initial),
  `8 9` (Stop->Edit).
- `ScanMode` is used as a **bitmask** in QML
  (`(SnComDef_Scan.ScanMode.Fix & curScanMode) == 0`), and the live
  session reports `setCurScanMode(int) 512` with
  `expectedMode= 256` for one feature gate - consistent with
  power-of-two values (hypothesis: 512 = IR_TX4, 256 = IR_TX3; the
  Rockit session runs the "TX4" code path - the new-project log line
  says "try to create project group with TX4").
- `HandheldHD_E7` and `HighPrecision` exist **only** in this enum
  table: no other DLL in the installation contains the strings, and no
  QML record references them. They are registered-but-unwired hooks -
  the shape of an HD path that this build never connects (section 5.6).
- Vendor leftover: several QML records bind
  `curScanConfig & SnComDef_Scan.ScanConfig.Texture`, but `Texture`
  is **not** a member of the `ScanConfig` enum in this build - those
  bindings evaluate falsy unconditionally. Dead code from an earlier
  enum shape; noted because it shows the QML and the enum table drifted
  apart in this build.

---

## 3. The pipeline that does exist

### 3.1 Capture (device side)

- Device patterns (user project `frame0\laser\`, 8 896 B each):
  `left25.bin`, `right25.bin` (25-line cross, one per stereo camera),
  `parallel7.bin` (7-line parallel). Calibration: `LeftCCF.txt` /
  `RightCCF.txt` (plain-text camera calibration), `*_bin.txt`,
  `BaseLine.txt` (stereo baseline), `board.txt` (calibration board id)
  and `LeftRoiCCF_bin.txt` - a **region-of-interest calibration blob
  that is encrypted** (base64-looking ciphertext, not readable).
- UI light-source modes (settings page QML record 022,
  `ScanSettingModelProviderLaser`): Cross ("%1 lines" with dynamic
  count, icon `line26.svg`) vs Parallel (7 lines, icon `line7.svg`),
  enabled only while `curPointDistance >= 0.05`, applied through
  `controller.setLaserType(totalNum)`.
- Laser grade: every project creation in the live log is followed by
  `LASER_GRADE = 50` pushed through `changeProjectInfo`
  (`ProjectInfoUiManagerE7::handleChangeProjectInfo`). 50 matches the
  stereo 25+2 line layout. The grade is set once per project at scan
  start; the UI never offers another value.
- The device plugin `TX2Plugin.2.4.1.dll` contains no HD /
  more-lines / high-precision strings at all (sweep). The firmware
  exposes no denser capture mode through the hub in this build.

### 3.2 Tracking and alignment

- Per-frame poses come from the tracker inside the ScanFlow pipeline
  (`SnAlgAppPlat.dll`, exports: `createPipeline` /
  `createPipeline2` / `createPipeline3` taking `IScanner`,
  `IBuilder`, `ITracker`/`ITrackAndFusion`/`IFusion`,
  `IPatchManager`, `IFrameDataArchiver`).
- Alignment types offered per project: Feature, Texture, Marker,
  GlobalMarker (settings page QML record 022; the user's projects run
  marker alignment: `BEnableMarkerAlign=true`, `BMarkerPro=true` in
  `scan.proj`).
- **Re-localization is a designed capability**: the TrackLost prompt
  reads "Tracking Lost... Move back to previously scanned area to
  continue..." (`ScanPrompt.TrackLost`, string block in
  `ScanPage_E7.dll`). The tracker can find its way back into an
  already-scanned area - this is the mechanism any rescan would ride
  on.
- Cross-scan alignment is only guaranteed through shared geometry:
  the "model align" guide (QML record 011) says a large object can be
  split into several scan projects and merged, "before use ensure
  there are common markers or features between the projects"; the
  low-marker warning offers manual align after the scan
  ("manual align is available after scanning").

### 3.3 Fusion and resolution (the core finding)

- Resolution is stored per project as a **point distance** (double,
  mm): `scan.proj` carries `scanResolutionValue`,
  `ScanPointDistance`, `ScanResolutionGrade` (-1 = unset in the user's
  projects) and an empty `ResolutionRatio` under `<Post>`.
- The internal trace family `[TXPointDisTrace]` (strings in
  `Sn3DFile.dll` x10, `ScanAlignFusionProcess.dll` x4,
  `Sn3DMultiProjects.dll` x3, `OpenOrCreateController.dll` x2) maps
  the whole flow:
  - `getProjInfo`: loads `DIS` / `fusionDis` / `ptDis` /
    `ScanPointDistance` / `scanResolutionValue` (live log 2026-12-10:
    `loadedConfig project Project_1 scanMode 4 alignType 4
    projectType 0 scanResolutionValue/DIS 0.5 ptDis/ScanPointDistance
    0.5`);
  - `createProject`: builds `finalFrameConfig` from `pointDis`,
    `fusionDis`, `scanResolutionValue`, `scanMode`, `PROJECT_TYPE`,
    `scanConfig`, `scanType`, `projectType`, `isObjectSmall`,
    `deviceSubType`;
  - config-key aliases queried in priority order: `DIS`, `dis`,
    `ScanPointDistance`, `SCAN_RESOLUTION_VALUE`, `fusionDis`,
    `SOPHISTICATED_DIS` (the last one appears in five DLLs -
    "sophisticated" distance is an internal alias, never surfaced);
  - `laserSetConfig` -> `laserResetFusion`: the resolution-change
    pipeline inside `ScanAlignFusionProcess.dll`
    (`Sn3DLaserTrackFusionProcessControllerPrivate`):
    `resetDataDetailFromGeneratedCloud`, `changeMaterialType`,
    `changeLaserGrade`, `changeUseTexture`, `changeEnablePseudoColor`,
    `SOPHISTICATED_DIS`, `isDeviceProject`, then
    `release.All` -> `curProjPointDis` -> `IncreaseMeshController` ->
    `cloudType` -> `voxelDis` -> `resetRebuild`
    (`Sn3DLaserRebuildProcessController`) -> `changingPointDis` ->
    `laserFusion` with parameters `useDoubleVoxel`,
    `deleteErrorPoints`, `extendRadius`, `earlyShow`,
    `multiLineZMin/multiLineZMax`, `parallelLineMin/parallelLineMax`,
    `useParallelParam`, `setLaserScanNearFar`, `isAutoExpSetting`.
- **Meaning: changing the point distance re-fuses the stored raw
  frames at a new voxel size. No new capture happens.** The raw frame
  data keeps everything the cameras saw (user test project: 1 686
  frames, `AllFrameVaildPointCount` = 25 373 734 raw points), and the
  cloud is rebuilt from it at the requested spacing
  (`PointCloudStateV2.ChangeDistance` is exactly this state).
- The UI side (record 022): the "Adjust point distance" slider
  (`ResolutionCompA`, min/max/marks plus high/mid/low values supplied
  by the C++ model, default 0.5) with an Apply button. Apply calls
  `setNewPointDistance({pdis, to: max, from: min})` and shows the
  vendor's own warning:
  "After adjusting the point distance it is recommended to perform
  supplementary scans following the model quality spectrum, to ensure
  the data is more complete and accurate."
- The slider section is hidden when the solution has more than one
  scan (`ScanSettingControllerLaser::setProjCount`,
  `resolution.visible = projCount == 1`) - our `multi_resolution`
  module lifts both this and the import gate (see
  `per-scan-resolution.md`).

### 3.4 scanservice architecture (where the work happens)

The scanservice log (2026-12-10) shows a plugin-box architecture:
`Sn3DBoxImpl` loads a `RebuildProcess` plugin exposing per-device
controllers and managers:

```
LaserRebuildProcessController      LaserRebuildAlgManager
IRSpeckleRebuildProcessController  IRSpeckleRebuildAlgManager
WLSpeckleRebuildProcessController  WLSpeckleRebuildAlgManager
SequenceRebuildController          SequenceRebuildAlgManager
Sn3DStripeRebuild                  (absent in this build -> load error)
LaserGeneratePointCloudProcess     DepthGeneratePointCloudProcess
```

The laser path (Rockit) is `LaserRebuildProcessController` (fusion /
rebuild) + `LaserGeneratePointCloudProcess` (cloud generation), both
living in `ScanAlignFusionProcess.dll` (1 532 048 B). Project state
persistence (`scan.proj` writer, `MergeStatus`, `XmlHelper`) lives in
`scandatamanager.dll`. The hub UI (`EXStar Hub.exe` + `ScanPage_E7.dll`
etc.) talks to these through the pub/sub dispatcher
(`PubSubProcesser::onDispatched`, commands like
`confirmLaserScanNewProject`, `changeProjectInfo`,
`scanModeChanged`).

### 3.5 Multi-scan and merge

- A solution can hold several scans ("+" flow); each scan is a
  `Scan_N`-style folder under the project group with its own `frame0`
  and `scan.proj`. `scan.proj` carries `<MergeStatus>` (value
  `unMerged` in the user's projects), written by
  `scandatamanager.dll` (`XmlHelper::mergeStatus2String`, enum
  `MergeStatus`) - merging is an explicit, tracked vendor operation.
- The post-scan guide (QML record 013) walks four steps in the Pause
  state: data edit -> generate point cloud -> model align -> generate
  mesh. "Model align" is the merge step for split scans (common
  markers/features); manual align exists for when markers are
  insufficient.
- Cloud generation settings observed live: `GENERATE_CLOUD` values 0 /
  3 / 7 during the session; `BOptimizedCloud=true`,
  `PCReprocessed=true` persisted per frame.

### 3.6 Editing: selectors and clip planes

- The edit toolbar (`EditToolBarControllerE7`) exposes a selector
  system: `selector_type`, `selector_mode`, `select_all`,
  `deselection`, `revertSelect`, `delSelection`,
  `deletePreviewButtonClicked`, `applyEditButtonClicked`, plus
  `saveSelectorState` / `restoreSelectorState` /
  `querySelectorType` / `switchSelectorTypeToNext` /
  `switchSelectorModeToNext`.
- Region/clipping mechanics live in `Sn3DAlgorithmWrapper.dll`
  (`ClipAlgManager`, exports): `getInstance`, ctor/dtor,
  `applyClip(QMap)`, `flushClipInfo(QMap)`, `clearClipInfo(QMap)`,
  `getClipPlaneInfo`, and the static pair
  `saveClipAreaSelectInfo(QByteArray mask, QSize, QMatrix4x4 x3,
  QMap)` / `clearClipAreaSelectInfo(int)` - a saved area selection is
  exactly a mask + viewport matrices + options.
- The fusion pipeline consumes clips:
  `ScanFlow::clipSync(EditTarget, Matrix, ClipTarget)`,
  `ScanFlow::editSync(EditTarget, EditMode, EditDataBase)`, and
  `Sn3DLaserTrackFusionProcessControllerPrivate::getPlaneAndClipCloud`
  (splits `deletedCloud` / `reservedCloud` by `deletedId`) and
  `getPlaneAndClipMarkers` (markers are clipped together with points,
  keeping alignment consistent).
- The QML `ClipPlane` component (record 013) is the cutting-plane
  editing mode (`ScanState.ClipPlane`), including "save the clip plane
  in the frame marker points file (the next time you import, the clip
  plane will be retained)" - clipping can persist into vendor data
  files by explicit user action.
- Scene selection masks are readable from the render kit
  (`librenderkit.extensions.digit.dll` exports):
  `Sn3DViewSelector::selectImageInfo(QByteArray&, QSize&,
  QMatrix4x4&, QMatrix4x4&, QMatrix4x4&, bool&)` and
  `Selector::updateStateFinished()` - the same API shape a region
  picker would use.

### 3.7 Quality guidance (the vendor's answer to "scan more here")

- "Model quality spectrum" (heatmap overlay): "shows through the
  spectrum whether the scan data is sufficient (green = sufficient),
  guiding the customer on whether certain areas need continued
  scanning"; a threshold control exists on the scan page
  ("quality spectrum threshold", record 013).
- Guide text (record 011): "when enabled it guides scanning better,
  blue = good data quality, yellow = still needs supplementary
  scanning".
- "Local view" mode: "recommended when point distance < 0.2 mm, so
  holes are directly visible during scanning, guiding the customer to
  perform fill-in scans of missing data so the generated cloud is not
  missing data".
- Live scan prompts: TooNear / TooFar / TooFast / TooFlat / NoMarker
  with distance-bar and image guidance (record 011).
- After a resolution change, the Apply dialog explicitly tells the
  user to do supplementary scans following the heatmap (section 3.3).

**The vendor's complete "improve detail" loop is: change fusion
spacing -> re-fuse -> look at the heatmap -> manually rescan the
yellow areas at the same resolution.** There is no automatic,
region-bound, higher-resolution capture step anywhere in this loop.

### 3.8 The closest native analogue: "Continue Scanning"

The main scan button (`TopTipTextProviderFixE7`, record 009) changes
with state: in `Initial` it reads "Start Scan"; in `Stop` it becomes
context-dependent - "Start Scan" (no data), "Continue
scanning/Global optimization", "Continue Scanning/Scan Point Clouds",
or "Continue Scanning/Mesh". Continuing a scan resumes the session in
the same project (the tracker re-localizes via the TrackLost
mechanism); it does **not** change resolution or restrict capture to a
region. This is the only native "scan again into existing data"
entry point in 2.1.0-14.

---

## 4. What is missing for a true HD rescan

| capability | status in 2.1.0-14 | evidence |
|---|---|---|
| rescan session / panel | absent | zero string hits for the whole name family across all DLLs; 53/53 QML records scanned |
| rescan state in the state machine | absent | `ScanState` enum has no such member (section 2) |
| region-bound capture | absent | selectors/clip exist for editing only, never gate capture |
| denser capture mode | absent | patterns fixed at 25-line cross / 7-line parallel; `LASER_GRADE=50` set once; no plugin strings |
| per-region calibration exposure | locked | `LeftRoiCCF_bin.txt` is encrypted in the user's own project |
| mixed-resolution project | forbidden by stock | import gate -3 + slider hidden for projCount>1 (our `multi_resolution` lifts both) |
| automatic alignment of new frames | partial | tracker re-localization exists (TrackLost prompt); `ScanFlow::getTrackResult` / `restoreWithResultData` exported; but no UI rides them for rescan |

So: the *verbs* (select a region, clip, re-localize, re-fuse, set
laser density) all exist as vendor machinery; the *noun* (a rescan
session that combines them) does not exist in this build.

---

## 5. Why the developers did not enable it

Facts first, then the interpretation they support.

### 5.1 The data model enforces one resolution per solution

Three independent stock mechanisms encode the same invariant:

1. the import gate rejects a scan whose resolution differs from the
   project's (relative tolerance 1e-5, error -3 - our
   `multi_resolution` research, `per-scan-resolution.md` §2);
2. the resolution slider disappears when the solution holds more than
   one scan (`setProjCount`);
3. the project file carries a single `ScanPointDistance` plus
   `ScanResolutionGrade` / `ResolutionRatio` placeholders, and the
   frame config is built once at `createProject` from
   `pointDis`/`fusionDis`/`scanConfig`/`isObjectSmall`/`deviceSubType`
   (`[TXPointDisTrace][createProject]`).

A region rescanned at a different density would violate all three.
Supporting mixed resolutions is not a UI toggle away; it changes the
project's identity model. (Our `multi_resolution` module is precisely
the relaxation of gates 1-2; gate 3 is data, and mixed-resolution
projects become ordinary vendor data once created.)

### 5.2 Resolution is designed as re-fusion, not re-capture

The `laserResetFusion` pipeline re-builds the cloud from stored raw
frames at a new `voxelDis` (with `useDoubleVoxel` as an internal
option). From the vendor's design view, "resolution" is a property of
the fusion step; the capture step has a fixed job (acquire dense raw
frames). Under that design, an "HD rescan" has no place: the raw data
is already there, and re-fusing finer is the supported way to get more
detail - limited by the raw capture density, which is why the vendor
pairs every resolution change with the heatmap + supplementary-scan
prompt.

### 5.3 Capture density is firmware- and family-fixed

The Rockit's patterns (25+25 cross / 7 parallel) and the single
`LASER_GRADE=50` per project leave no denser mode to select. The
`ScanMode` enum carries `HandheldHD_E7` and `ScanConfig` carries
`HighPrecision`, but nothing in this build references them - they look
like hooks for other device families or future firmware, not for the
TX2 in 2.1.0-14. The encrypted `RoiCCF` blob shows region-specific
calibration exists at the device level, but it is not exposed.

### 5.4 Alignment robustness is marker-bounded

Every merge/align path in the product insists on common markers or
features between scans (align guide text, low-marker warnings,
`BMarkerPro`). An automatic region rescan would have to re-localize
into an arbitrary sub-region and stay aligned without the user
placing markers in view - a promise the vendor's own UX (warnings,
manual-align fallbacks) shows they are not willing to make. The
TrackLost prompt ("move back to previously scanned area") is the
bounded version of this capability: same area, same session, user
drives.

### 5.5 The product philosophy is "guide the human"

The feature set invested around coverage is all guidance: quality
heatmap with threshold, hole view, distance bar, TooNear/TooFar/
TooFast prompts, post-resolution-change supplementary-scan advice,
four-step post-scan guide. The vendor's answer to "this area needs
more detail" is to show the user where and let them scan - not to
automate a region-bound capture session. An automated HD rescan would
also carry support risk (bad merges, user blame) that the manual flow
avoids.

### 5.6 Conclusion

The HD rescan was not "disabled" in 2.1.0-14 - it is not part of this
build's design space. The pieces that would be needed exist as
vendor machinery (section 6), the data model actively resists
mixed-resolution results (section 5.1), and the product chose a
guided-manual model instead (sections 5.2-5.5). Any rescan module we
build would be assembling vendor verbs into a noun the vendor chose
not to ship - which is exactly the kind of gap this framework exists
for, and exactly why the prerequisites we already shipped
(`multi_resolution` to relax the data model, `resolution_label` to
make resolutions visible) matter.

---

## 6. Building blocks available for a future rescan module

Everything below is stock 2.1.0-14 machinery, re-derived from this
installation; none of it requires new vendor code.

| block | where | role in a rescan module |
|---|---|---|
| region selection mask | `Sn3DViewSelector::selectImageInfo` (librenderkit.extensions.digit) + `Selector::updateStateFinished` | read the user's picked area as a mask + viewport matrices |
| area selection store | `ClipAlgManager::saveClipAreaSelectInfo` / `clearClipAreaSelectInfo` (Sn3DAlgorithmWrapper) | persist/restore the picked area (vendor's own format) |
| frame clipping | `ClipAlgManager::applyClip` / `flushClipInfo`; `ScanFlow::clipSync`; `getPlaneAndClipCloud/Markers` | restrict which points/markers survive in the region |
| alignment anchor | `ScanFlow::getTrackResult` / `restoreWithResultData` (SnAlgAppPlat) | carry the existing scan's tracking reference into a new capture session |
| re-localization | tracker TrackLost mechanism ("move back to previously scanned area") | get new frames into the right place without markers |
| density setter | `set_match_plane_id` family (algorithmLzy), `setLaserType` (cross/parallel), `LASER_GRADE` project key | choose capture density for the rescan pass |
| re-fusion | `Sn3DLaserRebuildProcessController` / `laserResetFusion` (voxelDis, useDoubleVoxel) | rebuild the cloud after new frames land |
| mixed-resolution import | our `multi_resolution` module (gate flip + slider unlock) | let a higher-resolution pass coexist with the base scan |
| resolution visibility | our `resolution_label` module | show what each scan's resolution is in the project list |
| in-memory QML/C++ patching | `include/exstar_qrc.h`, module framework | ship any UI additions without touching vendor files |

Open design questions for that module (deliberately unanswered here):
where the region picker lives (3D viewport vs project list), whether
the rescan runs as a continued session in the same scan or as a new
scan inside the same solution, and how the result is presented
(merged cloud vs separate scans) - the user's stated plan is to decide
after seeing the first working result.

---

## 7. Live verification plan (needs the scanner connected)

Static facts above are settled; these need a live session:

1. Reproduce a resolution change (slider Apply) and watch the
   `[TXPointDisTrace][laserResetFusion]` trace in the scanservice log:
   confirm `voxelDis` changes and the cloud regenerates from stored
   frames without new capture.
2. Exercise "Continue Scanning" from the Stop state: confirm the
   session resumes in the same project (tracker re-localization) and
   that new frames fuse into the same cloud at the same resolution.
3. Confirm the quality heatmap appears after a resolution change and
   marks uncovered areas (the vendor's own supplementary-scan loop).
4. With `multi_resolution` on: create a second scan at a different
   point distance in the same solution and record what cloud
   generation / model align do with mixed resolutions (downstream
   behavior is unverified - listed as an open item in the module
   README too).
5. Check whether `LASER_GRADE` accepts values other than 50 through
   any vendor path (e.g. a device-side setting) - expected: no.

---

## 8. Evidence index

- QML record scan: 53 records, 819 985 inflated bytes, `ScanPage_E7.dll`
  (own qrc scanner; record list matches the dump used by
  `resolution_label`, plus one duplicate XML record the earlier dump
  skipped).
- String sweeps: HD name family (7 patterns) across every `*.dll` in
  the installation tree - zero hits; `ClipAlgManager`, `ScanFlow`,
  `TrackRes`, selector APIs - present as listed; `LASER_GRADE` -
  `ScanPage_E7.dll` (1 hit, `NewProjectControllerE7::confirmLaserScanNewProjectTX`
  config block) and live logs (value 50).
- Export enumerations: `Sn3DAlgorithmWrapper.dll` (ClipAlgManager,
  11 exports), `SnAlgAppPlat.dll` (ScanFlow/ResultData family),
  `librenderkit.extensions.digit.dll` (selector APIs).
- Live logs 2026-12-10: project creation (`confirmLaserScanNewProject`,
  `setCurPrjScanConfig: 0.5`, `LASER_GRADE=50` x3), state transitions
  (0->1->2->3->8->0/9), `[TXPointDisTrace][getProjInfo]` traces,
  scanservice box loading (RebuildProcess controllers), `setCurScanMode
  512`.
- Scan data: `scan.proj` (Version 8.0.2, ProductType "Einstar Rockit",
  AppVersion 2.1.0-14, ScanMode "near", marker alignment on,
  ScanPointDistance 0.5, ScanResolutionGrade -1, MergeStatus
  unMerged, 1686 frames / 25 373 734 raw points); `frame0\laser\`
  pattern and calibration files (incl. encrypted `LeftRoiCCF_bin.txt`).
- Prior in-repo research: `per-scan-resolution.md`,
  `scanpage-qml-resources.md`, `modules/multi_resolution/README.md`,
  `modules/resolution_label/README.md`.
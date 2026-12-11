# Roadmap

Standing work-plan document. Lifecycle: feature card → status
`planned → implementing → tested → shipped`. A closed feature collapses into one
line under **Done**; the implementation itself lives in the module's README and
in the matching document of this folder. The dated working journals that led
here are not published: the offsets, measurements and verdicts they produced
were moved into the module documents, which are the ones a rebuild has to
satisfy.

Porting knowledge: a community patchset (not published, not included in git).

## Rules (reminder, always in force)

- Never push to GitHub without live verification and an explicit "put it in git".
- Injection only: winmm proxy → host → modules; vendor files on disk
  are never patched; rollback = delete the added files; DllMain always TRUE;
  SEH around foreign pointers; no hardcoded addresses/RVAs —
  patterns/names only; a module stays silent when an anchor fails, it does not crash.
- Changes to QML walkers — only through `tools\dim_dryrun.c` (offline
  run over the DLL before launching the application).
- Vendor-update deadline procedure: first offline anchor validation
  (`zrc_lab`/`dim_dryrun` over the update files), then install.
- Deploy into Program Files only via `Start-Process -Verb RunAs`.
- Versioning is `MAJOR.MINOR.PATCH` (same for the manager and every
  module): MAJOR is bumped only on the owner's explicit decision and is
  `0` until the first proven release; MINOR = a new feature/capability;
  PATCH = a fix. Full rule in README § Versioning.
- Release naming: every GitHub release is published under the product
  name plus the version - `EXStarHUB_mods vX.Y.Z` - never bare digits.
  The manager's update check reads that title (and a bare `vX.Y.Z`
  tag), so the name is part of the contract: a release published in
  any other form is invisible to the check.
- Provenance: reference repositories pointed at during a session stay
  read-only orientation - nothing from them and no mention of them ever
  enters the tree (AGENTS.md § Provenance).

The scanner-side rules follow the same logic and are stated with the device
code: [scanner-fan-control.md](scanner-fan-control.md) §10.

## Shipped

| Module | Version | What it does |
|---|---|---|
| popup_dim | 1.2.8 | gray veil → frosted glass, dims the veils |
| marker_quality | 1.1.8 | marker disc by observation quality (latch-green) + a blue **outline** while the marker is in the scanner's view, which replaces the vendor's red flash. The outline is an entry on the marker's own `StateSet`, armed with `OVERRIDE_VALUES` and removed again when the marker leaves; the cue says so in `mod.log` instead of painting silently |
| wallpaper | 1.0.0 | custom app background (in-memory image swap) |
| gpu_gate | 1.0.0 | integrated GPUs pass the startup GPU check (one memory byte), armed inside `scanservice.exe` where that check runs |
| selective_mesh | 1.9.0 | eye-icon driven common-mesh selection: a hidden scan row does not enter the merge. Session state is an ini keyed by the scan uuid and shared across processes; the eye is watched through a meta-object connection, and the hooks work on an allowlist. Command arguments are read as pure memory - no Qt call inside the hook - with the `QStringList` layout measured against the shipped Qt (`tools/qlist_lab.c`); the map walk of a watched scene command is hard-bounded, so a non-map argument cannot spin the hub; a merge this module would leave empty runs as if all eyes were open, reading the merge's own scan list out of the caller's registers (`merge_list.h`, proven by `tools/merge_list_lab.c`) and accepting that register block on its content rather than on an assumed register name. The eye is the only interface: no roster file, no migration, and exclusions are dropped when the hub starts, so a fresh session shows every scan, like the vendor itself. 1.9.0 fixed the alignment slide: a scan left out of the merge used to push every later scan's rot/tran pair off its mesh, so the common mesh landed them at their pre-alignment poses - the payload's own flag list now compacts rot/tran before the vendor pairs them, consumer-side, memory only, fails open |
| multi_resolution | 0.3.0 | per-scan resolution in one solution: the import tolerance gate (one instruction in `Sn3DMultiProjects.dll`) and the settings-page multi-scan lock (a C++ flag byte plus an in-memory QML record rewrite in `ScanPage_E7.dll`) are lifted in memory, in process-private copies only - files untouched, stock-open by construction. The import-gate flip is live-confirmed; the settings-page lock is offline-verified, live test pending (Open items). Companion `resolution_label` (0.2.0, deployed by copy, not embedded) shows each scan's real resolution on the project list |
| ExStarModManager | 0.10.0 | one self-contained executable - bootstrap, host and every module embedded as `RCDATA` - whose card is the whole switch: `writeSiblingKeys()` recomputes `[host] sibling_all`/`sibling_modules` from the toggles on every install and remove, so `modules.ini` holds no second, hidden switch. Owner-drawn dark UI (GDI+ shapes, ClearType text, custom scrollbar, no native chrome) on three pages, sized to the screen DPI and to `--zoom`. *Settings > Diagnostics* is one switch that writes `[host] log` plus every installed module's `verbose` (off by default), next to *Save report*. The *Scanner* page is a live dashboard fed by one read-only ssh round trip per poll - link and quality (USB NCM first, then the access point), SoC and vendor dev-stat temperatures, the SQ52205 battery, fan duty and rpm, AP channel with local-whitelist state, uptime and userdata, and a session journal - and no value is ever written back. The two controls on that page that write to the device are modules of their own, each running the documented CLI verb through a second copy of the same executable: the Network card (`--scanner-wifi restart|fix`) and **Silent Fan** (`--scanner-fan`), whose switch is the entire control surface - ON scales the vendor's own compiled control law down to a quiet idle duty and arms it in the running `app_tx2`, OFF is the stock machine, and a patched scanner re-arms itself at boot with no PC on the cable. The module changes one instruction word, a cave in the page's zero gap and three state bytes in `.bss`, so `pwm1` keeps exactly one writer running factory code; `patch` is the only step that touches flash and accepts nothing but the byte-exact factory build |

## Done

One line per closed batch. Everything a rebuild needs is in the linked document.

- **2026-11-14 · porting borrowed features** - `popup_dim`, `marker_quality`,
  `wallpaper` shipped and re-verified live across vendor updates.
  [marker-pipeline.md](research/marker-pipeline.md),
  [scanpage-qml-resources.md](research/scanpage-qml-resources.md).
- **2026-11-18 · GPU independence** - `gpu_gate`: the pattern anchor, the safety
  matrix and the AMD field case.
  [gpu-gate-amd-support.md](research/gpu-gate-amd-support.md).
- **2026-11-19 · scanner hub** - the device command surface, what each channel
  can and cannot answer, and the *Scanner* page it led to.
  [scanner-hub-module.md](research/scanner-hub-module.md).
- **2026-11-21 → 22 · manager UI** - the whole GUI rewritten owner-drawn in plain
  C/Win32 to an approved mockup, no framework dependency; the mockup is kept in
  the repo as the design authority (`scanner_ui_mockup.html`).
- **2026-11-23 · merge selection** - choosing which scans of a project enter the
  common mesh without deleting anything (`merge_select`, renamed
  `selective_mesh` later). [merge-common-mesh.md](research/merge-common-mesh.md).
- **2026-11-24 · eye-bound mesh selection** - the hub's own eye icons became the
  only interface for that choice.
  [modules/selective_mesh/ARCHITECTURE.md](../modules/selective_mesh/ARCHITECTURE.md).
- **2026-11-27 · the card is the whole switch** - the sibling
  whitelist is derived from the toggles instead of hand-maintained, so any module
  alone and any combination works and OFF means OFF; a module's proven capability
  is a separate field (`siblingCapable`) from what a card shows.
- **2026-11-28 · one switch for the logs** - *Settings >
  Diagnostics* and *Save report*: extended logging is a click, not an ini edit.
- **2026-11-28 · scanner live dashboard** - one read-only ssh
  line per poll behind every number on the *Scanner* page, with the provenance of
  each value written down.
  [scanner-data-surface-2026-11-28.md](research/scanner-data-surface-2026-11-28.md).
- **2026-11-29 → 2026-12-02 · scanner control cards** - the two
  write controls: the access-point verbs (`--scanner-wifi`) and **Silent Fan** as
  a control-law module, measured on the device across a reboot.
  [scanner-wifi-channel-fix.md](scanner-wifi-channel-fix.md),
  [scanner-fan-control.md](scanner-fan-control.md).
- **2026-12-07 · full-tree audit, pass one** - one complete
  pass over the tree for correctness and safety: 28 findings fixed (P0-P2),
  each with its own commit, the gate suite re-run after every one. The
  manager's ini paths, install/remove bookkeeping, wallpaper conversion,
  job/ssh/askpass failure paths, fan snapshot and blob encoder; the fan
  scripts' conf validation; the tooling's failure paths (a deployment log
  that said DONE after a failed copy, a wifi rollback that could truncate
  the very table it restores); the modules' worker halves (a probe loop
  that never slept, per-frame vendor calls without SEH, an eye table whose
  writer could tear an entry). No behaviour change on any path that was
  already correct. The deferred architectural and visual items are in Open
  items - passes two and three of the same effort.
- **2026-12-08 · architecture pass, first half: build flags and the close
  path** - the tree at zero warnings under an extended
  `/W4` gate: all twenty-two
  pre-existing module warnings fixed (thread routines carrying the API's own
  `DWORD WINAPI (LPVOID)` signature, explicit FARPROC/`void*` casts at the
  SDK's `hook()` boundary, a dead parameter, a `long` holding a pointer
  difference, a shadowed pattern name), and the gate itself extended to the
  host and every module. `/GS-` turned into `/GS` after finding no written
  reason for it and no code that conflicts with cookies; full build, all
  nine gates and the lab tools green with it. The close path got its exit
  barrier in the same pass: `WM_CLOSE` refuses while a job runs and
  `WM_DESTROY` waits on the job thread, so a closing window can no longer
  leave a half-written module behind.
- **2026-12-08 · architecture pass, second half: the UTF-8 path
  convention** - the manager's `char*` paths are UTF-8
  (`g_appDir` arrives from the wide edit box, the browse dialog and the
  CLI through `w2a`), but the file layer handed them to `*A` Win32 and
  CRT calls that read the path in the system ANSI code page: a Cyrillic
  user name in the profile or `LOCALAPPDATA` path opened, copied or
  deleted the wrong file, or nothing at all. The rule is now written at
  the converters: every file call on a manager-built path converts to
  wide (`a2w`) and calls the `*W` / `_w` form; a helper's `*A` suffix
  means "UTF-8 char path in" and the conversion happens inside
  (`pathExistsA`, `ensureDirA`, and the new `fileOpenA`, `fileDeleteA`,
  `fileCopyA`). Every site moved across - ini/state/resource writes, the
  system-to-real copy, the settings carry-over, legacy cleanup, the
  remove flow, the wallpaper reset, and the scanner's askpass file,
  factory backup, fan snapshots and `LOCALAPPDATA` reads. `*A` stays
  only where the bytes are deliberately ANSI or device-side: the shell
  lines (ASCII by validation), console device names, the system
  directory (ASCII by OS contract). Verified end to end on a Cyrillic
  app dir - install, remove and restore each place, delete and restore
  every file - and by the full build, all nine gates and zero warnings
  at `/W4`.
- **2026-12-08 · visual and device pass** - the audit's
  remaining notes.
  The thermal card's labels now follow the bars' pitch (they bunched at
  the top on the tall Silent Fan row while the bars spread down it, and
  the led-row check, keyed off the last label, could draw over the last
  bar); the fan chart's live dot is clamped to its plot (a reading
  outside the drawn 25..48 C window, or a duty past the node's 255, used
  to land the dot outside the box); the KPI paint pipeline was audited
  and is already throttled at every level - the animator retires itself
  when nothing moves, the ambient timer only drives the mockup's
  deliberate loops and costs nothing while the window is hidden, poll
  repaints happen on the telemetry tick with the poll thread asleep when
  the page is not visible - so no change there. The device's predictable
  `/tmp` names are written down as a considered acceptance with its
  revisit boundary ([scanner-fan-control.md](scanner-fan-control.md)
  §10). Two contract notes landed: `runSsh` returns -1 on timeout as its
  header says (the kill code made a timeout look like a real remote
  rc=1), and `merge_list.h` computes its count without signed overflow
  (the lab grew two refusal cases). What stays open is the device work
  no PC can do - the leave-view path and the two-owners boot, whose rows
  remain above - plus `HOST_VERSION` stamping, which waits for the next
  host change per its row. The two paint fixes are geometrically forced;
  the tall row and the chart edges were confirmed by eye on 2026-12-08.
- **2026-12-11 · multi-resolution and the merge alignment fix** -
  `multi_resolution` 0.3.0 (companion `resolution_label` 0.2.0, deployed
  by copy; `resolution_probe` stays a dev diagnostic) lifts the
  one-resolution-per-solution rule in memory - the import gate and the
  settings-page lock - files untouched; `selective_mesh` 1.9.0 fixed the
  alignment slide, where a scan left out of the merge pushed every later
  scan's rot/tran pair off its mesh. Live-verified on 2.1.0-10
  (`3 scan(s) in the merge, 1 left out`, alignment confirmed by eye,
  fresh-scan retest). Released as 0.10.0: all nine gates green, every
  source warning-free at `/W4`.
  [per-scan-resolution.md](research/per-scan-resolution.md),
  [merge-common-mesh.md](research/merge-common-mesh.md).
- **2026-12-11 · update notice** - the manager's only request to the
  internet: one releases-API GET per app start on a background thread,
  silent on any failure (offline, rate limit, malformed payload all
  resolve to *Up to date*, and a failed check is never logged). It
  reads the release name - the project's naming rule,
  `EXStarHUB_mods vX.Y.Z`, or a bare `vX.Y.Z` tag. The
  header status chip is permanent - *Checking ...*, then *Up to date -
  v…* or *Update available - v…* - and clicking it re-runs the check
  or, while a notice is up, opens the hard-coded releases page; a red
  cover in *Settings > About* and a red dot on the *Settings* nav row
  mark a notice the same way, the dot only marking where to look. A URL
  from the response is never opened, nothing is downloaded or
  installed. The app stamp chip left the header in the same pass
  (owner decision: gone entirely).
  Version moves to 0.11.0 (MINOR: a new user-facing capability). Design
  authority kept in the repo: `update_notice_mockup.html`.

## Release gates

Run all of these before a release; each one was written because the class of bug
it catches is invisible to the C compiler. Current state: build clean,
every shipped source (`src/manager.c`, `src/host.c`, all module and probe
sources) warning-free at `/W4`, every gate green.

| gate | command | catches |
|---|---|---|
| formats | `powershell -File tools/check_formats.ps1` | a printf-style call whose format does not match its arguments - a crash inside `USER32.dll` on the next click |
| EOL | `powershell -File tools/check_eol.ps1` | a CR where the scanner reads shell (`tools/fan/*` is LF by contract), mixed or doubled endings |
| /W4 | `powershell -File tools/check_w4.ps1` | dead code, unused parameters and locals, shadowing, unannotated varargs - the manager, the host and every module (the lab tools under `tools/` are evidence harnesses and keep their own compile lines) |
| fan bytes | `python tools/fan_patch_build.py` | derives every byte of the hook and the cave from the factory image by name and value and runs the ramp properties over all duties |
| fan embed | `python tools/fan_check_patch.py` | `fanpatch.sh` embedding something other than what the builder derives |
| fan law | `python tools/fan_curve_re.py --check` | the stock law and the rescaling the card draws drifting from the binary |
| fan promise | `powershell -File tools/fan_check_promise.ps1` | the four places that spell one boot promise (launcher marker, install path, helper name, staging name) disagreeing - silent at compile time and at boot |
| remote lines | `powershell -File tools/fan_check_commands.ps1 [-LocalOnly]` | a spliced remote one-liner that is over `SSH_CMD_CAP` or is not a valid shell line |
| blob | `cl /W4 /Fe:build\fanblob.exe tools\fan_blob_check.c && build\fanblob.exe` | the memhook blob's branches and slots |

Details, offsets and the measured numbers behind each:
[scanner-fan-control.md](scanner-fan-control.md) §7.

## Open items

| Item | Since | Status |
|---|---|---|
| the outline's "leave the view" path has never fired in a live run | marker_quality 1.1.8 | measured 2026-11-28: `restored=0` in every heartbeat of a real scan, because a marker under the scanner is replaced by a new node rather than re-drawn out of view, and the module only ever paints a marker that is in view. So `StateSet::removeUniform` (the hand-back that guarantees nothing stays lit) is a safety net whose trigger has not been observed. It cannot be forced from outside; it shows up the first time a marker is drawn out of view with the entry still on it |
| `mod.log` says "ExStarRec host 1.2.0" while the product version moves on | since the first public snapshot | `HOST_VERSION` in `src/host.c` is the host's own number and that file has not changed since this repository's first snapshot, so no number is wrong - but a user reading the log has nothing to tell that apart from a stale build. With the next host change: stamp it with the product version, or make the banner line say which manager installed it |
| two owners of one fan node have not been booted together | 2026-12-02 | the conflict rule in `S06exstar-fan` is proven in tmpfs cases and by reading the vendor's `rcS`, not by booting both payloads on flash. See [scanner-fan-control.md](scanner-fan-control.md) §12 for what else the device has not been put through |
| `multi_resolution` live test incomplete | multi_resolution 0.3.0 | the import-gate flip (-3) is live-confirmed on 2.1.0-14 (pattern unique, flip semantics proven). Pending: the settings-page lock (C++ flag byte + in-memory QML rewrite, offline-verified against the shipped records) on a live test, the neighbour gates (-2/-4/-5/-6) still firing with the module on, and mixed-resolution downstream behavior (cloud generation, common mesh, export) on the owner's test scans. Which process executes `tryLoadProject` is also unconfirmed - the module ships sibling-capable until that is observed. See [per-scan-resolution.md](research/per-scan-resolution.md) §7 |

## Rejected

- **English keyboard layout on the pre-start screen** (PrestartCheck.dll) -
  the user does not need it (decision 2026-11-14).
- Contour during supplemental scanning (the unstable `setFrameMatrix` chain, which
  the patchset author himself rolled back) - not taken without an explicit need.
- Forcing Mesh Editing's `isEnabled` (breaks the left panel), edition
  and terminology cosmetics. (The resolution check on import was on
  this list too; the owner reversed that decision on 2026-12-09 - it
  is now the `multi_resolution` module, memory-only, see
  [per-scan-resolution.md](research/per-scan-resolution.md).)
- Redirecting `/dev/hwmon` away from the vendor so one loop owns the fan node: it
  works, and it is fail-closed - the one failure that matters (loop and guard both
  gone) leaves the fan at its last number until a reboot. Racing the vendor is
  fail-open, and at a 23-25 ms tick the step never reaches the rotor. The module
  ended up better than both, because it makes the vendor write our number.
  [scanner-fan-control.md](scanner-fan-control.md) §6.1.
- The hardware part of the TX2 (Wi-Fi/IP/MAC/buttons/web portal) was out of the
  framework's scope; scope revised 2026-11-20/21: device tools now exist as
  manager CLI (`--scanner-wifi`, `--scanner-fan`), still memory-only with reboot
  rollback apart from the two documented, gated writes (`patch`, `install`), with
  no vendor-file patching beyond the byte-exact factory gate.

## External circumstances

- **How to inspect a vendor update before installing it** (the step that used to
  read "unpack the update", which no archiver can actually do):

      python tools\nsis_payload.py index  "EXStar Hub_v<new>.exe" new.json
      python tools\nsis_payload.py verify old.json "<app dir>"   # gate the reader
      python tools\nsis_payload.py extract new.json AppUi.dll    out\

  `verify` against the installed tree is what makes the rest trustworthy; then
  run `tools\dim_dryrun.exe`, `tools\zrc_lab.exe` and `tools\wp_dryrun.exe` over
  the extracted DLLs (each takes the DLL file plus, where needed, the shipped
  `zlib1.dll`) and fix anchors offline before anything is installed.
- All anchors are pattern/name-based; breakage on update is ruled out by the
  architecture, only a silent patch skip is possible. The one class of assumption
  a file cannot prove is an object layout in a recompiled vendor binary -
  currently the merge item of `Sn3DMultiProjects.dll` (`selective_mesh`), which
  fails open to stock behaviour.
- On the scanner side the opposite holds and is deliberate: the fan tools gate on
  one exact `app_tx2` sha-256 and refuse every other build, because there a wrong
  assumption is a stopped fan rather than an unmodified app.
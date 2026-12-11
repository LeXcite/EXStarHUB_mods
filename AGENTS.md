# EXStar Hub Mods - Project Rules

Standing rules for every agent and contributor working in this repository.
The development rules (safety design, release gates, versioning, deploy
procedure) live in `docs/ROADMAP.md` section "Rules" and stay in force.

## Version baseline

This tree is the **0.10.0** line. All work -
new modules, fixes, documentation - happens here. Checkouts of any other
version are not the working baseline and must not be treated as current.

## Provenance (strict)

1. **Never copy** code, byte patches, offsets, patterns, documentation
   text, or release notes from external patchsets or third-party
   repositories into this repository - in any file, comment, commit
   message, or document.
2. **Never mention, link, quote, or attribute** that external material -
   its names, authors, repositories, or "inspired by" notes - anywhere in
   this repository's files, including changelogs and acknowledgements.
   Reference material consulted during research stays out of the tree;
   only re-derived findings are recorded.
3. **Exception - real dependencies:** third-party components that this
   project actually bundles or builds against (for example MinHook,
   vendored under `third_party/minhook/`) are credited as usual, in the
   README, LICENSE, and docs, exactly as the current README does.
4. Every shipped artifact must be **independently derived** from the
   vendor binaries: anchors re-discovered from the binaries themselves,
   code written from scratch, measurements re-taken against this
   project's own targets. Research documents cite only the vendor
   binaries and this project's own evidence.
5. **Reference repositories named in a session.** Any external
   repository the owner points at during a conversation - as an example,
   an orientation, or a "just look here" reference, private or public -
   is read-only research material under rules 1-2: nothing from it enters
   any file of this tree, and it is never named, linked, quoted, or
   alluded to anywhere here, including in these rules (which stay
   deliberately nameless).

## Data compatibility (strict, never revisit)

1. **Never rename or repath vendor data**: no changes to scan or project
   folder names, file names, or naming literals inside vendor binaries.
   The on-disk data layout stays exactly the vendor's.
2. **Stock-open guarantee:** a project or scan created while a module of
   this framework was active must open in stock EXStar Hub with the mod
   removed. Any capability that would break this is out of scope by
   definition.
3. Recorded rationale (owner decision, do not re-litigate): renaming
   desynchronizes the vendor's calibration/frame layout and makes
   mod-created data unreadable for everyone without the mod - that is a
   broken product, not a feature.

## File language

Everything written to disk - source, comments, documentation, reports,
filenames - is English.

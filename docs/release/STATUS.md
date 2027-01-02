# 全平台发布

[CNB 下载](https://cnb.cool/OpenPAL4/OpenPAL4/-/releases/latest) · [GitHub 下载](https://github.com/betesla/OpenPAL4/releases/latest) · [发布流程](CNB_RELEASE.md)

R1 起，每期均提供七个系统的完整下载表。页面编号与 Core 和 Port 版本独立。发布包不包含原版游戏数据。

---

以下是首次源码预览时的审计记录，仅反映当时的状态。

# Source release preparation — 2026-11-03

Status: host source preview published at https://github.com/betesla/OpenPAL4
on 2026-11-03, branch main. Project license: GPL-3.0-or-later.
The full development tree/history and platform binaries are not published.
Public source commit: 494c81d; main-branch CI trigger fix: 2c887a8.
Public checkout: H:/PAL4/objs/OpenPAL4-public-20261103.
Current baseline: `2fd8683`. The Android/Switch branch was fast-forwarded into
master. Full game equivalence and complete portable chapter gameplay remain
unfinished.

## Scope and findings

The first public entry should be the portable C++20 host build described in
`BUILDING.md`. Windows proprietary SDK/DLL research builds are a separate
developer path. Users must supply original game resources themselves.

The local object audit inspected 19,038 objects (17,186 blobs, 1,696 trees,
156 commits), approximately 636 MB, for selected private-key/token patterns.
No matches were found. This is a bounded pattern check, not proof that all
secrets or copyrighted contents are absent. A path inventory of reachable
history found 19 tracked test EXEs, also present in the current tree. They
were archived with SHA-256 verification under the local audit output and
removed from tracking. Existing history still contains them.

Local evidence: `H:/PAL4/objs/open-source-audit-20261103/repository-audit.json`
and `retired-binaries/manifest.json`. Do not publish the local audit directory
as part of a source release.

Inspection of the actual CEGUI 0.4.1 source establishes **LGPL-2.1-or-later**
(`COPYING`, `CEGUISystem.cpp`), not MIT. License texts and their hashes are
preserved in [the CEGUI license directory](../licenses/external/cegui-0.4.1/); the entire upstream archive is
not yet verified. The existing Switch 0.2.20 runtime contains only bcdec,
librw and miniLZO license files, so its notice directory is incomplete for
the configured CEGUI/FreeType/SDL/mpv dependencies. Do not reuse it as a
cleared public binary package.

Android's current `release` variant is intentionally a local optimized test
variant: debug signing and `debuggable`/`jniDebuggable` are enabled in
`app/build.gradle`. It is not a production release. Platform application
publishing needs a distinct non-debug variant, user-managed signing, complete
license/source material and artifact verification; no signing key is generated
or included by this preparation.
The new `publicRelease` Gradle variant disables both debugging flags and has
no signing configuration; it is a separate unsigned candidate entry and has
not yet passed a full Android build/device verification in this preparation.

## Completed technical preparation

- Removed current-tree tracking of 19 test EXEs after SHA-256 verified backup;
  added ignore rules for build products, signing material and game binary data.
- Updated the root README and historical document entry notices; supplied
  `BUILDING.md`, third-party inventory and a portable Windows CI workflow.
- Created a history-free host source snapshot with per-file SHA-256 manifest.
  It excludes proprietary Windows renderer sources/SDKs, research archives,
  images and application packages; all candidate source still needs the
  authorship/license review described below.
- `host-source-v3` clean VS2022 x64 Debug configure/build succeeded;
  CTest passed **121/121**, no CTest-level skips (12.67 seconds). Two optional
  original-data subbranches in the combat translation/formula tests explicitly
  printed SKIP because no original game data/actor operands were supplied;
  their synthetic contracts passed. This is not original-resource validation.
  No game data,
  IDA, proprietary SDK or old build cache was supplied. The initial v2 build
  failed on MSVC C4244 in minimap byte clearing; typed zero fixed that warning
  without disabling warning checks. Its 26 unavailable tests were
  not accepted as passing. Final v3 is the verified build.
- Existing release artifact audit tests passed **6/6**. Groovy parsing of the
  Android Gradle file passed; actual AGP configuration remains blocked by the
  local Gradle loopback failure, as recorded in `ANDROID_PUBLIC_BUILD.md`.
- Reusable local tools: `tools/portable/audit_source_repository.py` scans
  Git paths/selected token patterns; `export_host_source.py` creates a new
  review directory and never overwrites an existing output or rewrites Git.
  The export records deliberate HEAD substitutions for unrelated local CRT
  diagnostic files rather than silently including them.

Local evidence: `H:/PAL4/objs/open-source-audit-20261103/host-source-v3/`,
`configure-v3.log`, `build-v3.log`, `ctest-v3.log` and
`repository-audit-after-cleanup.json`. Source and output manifests are local
audit evidence, not publication clearance.

## Remaining release decisions and checks

The user selected **GPL-3.0-or-later** on 2026-11-03, superseding the earlier
permissive-license preference. `LICENSE` contains GPL version 3; `LICENSING.md`
grants the later-version option for project-owned code and defines exclusions.
Platform CEGUI/mpv and all codec/library build configurations still require review.

- Preserve all third-party license/source obligations in GPL-3.0-or-later
  releases; see `THIRD_PARTY_NOTICES.md`.
- Review original-derived byte fixtures, IDA excerpts, archived third-party
  private rewrites and documentation images. Filename scanning cannot clear them.
- The host-only source export is built and tested. A full multi-platform source
  publication still requires reviewing the additional application/research
  files; do not describe the host snapshot as the full repository.
- Archive exact CEGUI/FreeType/FFmpeg/SDL/mpv/NDK/devkitPro notices and versions
  before distributing platform binaries. Existing old artifact scans do not
  clear new builds.
- Publish from a reviewed export/new public history, or explicitly clean
  historical objects before pushing existing history. No development branches
  were rewritten. The public preview uses an independent history and remote;
  the original development repository history was not pushed.

Private CRT/task-owner diagnostic edits predate release preparation and are
not part of the accepted gameplay frontier. Mainline numerical acceptance
remains M15/global130200; global130201 is unaccepted. Portable scene/component
tests do not establish a complete chapter or full battle integration.

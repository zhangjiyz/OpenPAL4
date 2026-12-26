# Third-party source and release inventory

Audit baseline: 2026-11-03; Wine adapter provenance added on 2026-11-13.
This inventory does not replace the upstream license
texts. Project-owned code uses GPL-3.0-or-later; see `LICENSING.md`. Third-party code
retains its existing copyright notices and license terms.

## Android Steam import

The Android Gradle build resolves these libraries at build time; see
[`app/build.gradle`](../game/ports/android/app/build.gradle) for pinned dependencies.
Keep upstream copyright and license notices with distributed binaries.

| Component | Upstream license |
| --- | --- |
| [JavaSteam](https://github.com/Longi94/JavaSteam) | MIT |
| Kotlin, kotlinx.coroutines, Ktor, OkHttp, Okio, ZXing Core | Apache-2.0 |
| Protocol Buffers Java | BSD-3-Clause |
| Bouncy Castle Java | [Bouncy Castle licence](https://www.bouncycastle.org/licence.html) |
| XZ for Java | 0BSD |
| zstd-jni / Zstandard | BSD-2-Clause / BSD-3-Clause |

## Vendored portable-runtime components

| Component | Evidence in tree | License / remaining check |
| --- | --- | --- |
| miniLZO 2.09 | `game/third_party/minilzo-2.09/PROVENANCE.md`, `COPYING` | GPL-2.0-or-later; linked into package reader. An MIT-only combined distribution is not established. |
| librw | `game/third_party/librw/LICENSE`, `UPSTREAM.json`, `PAL4_PATCHES.md` | MIT; upstream revision and local PAL4 UV animation changes are recorded. Preserve these records in source distributions. |
| RmlUi 6.3 | [Upstream provenance](../game/third_party/rmlui/PROVENANCE.md), [LICENSE.txt](../game/third_party/rmlui/LICENSE.txt) | MIT for the RmlUi library. Upstream samples and bundled components retain their own notices where applicable. |
| AngelScript 2.38.0 | `game/third_party/angelscript-2.38.0/PROVENANCE.md`, `LICENSE.html` | zlib-style terms; preserve license and modification notices. |
| TinyXML 2.5.3 | `game/third_party/tinyxml-2.5.3/PROVENANCE.md`, source headers, `readme.txt` | zlib-style terms. |
| LodePNG | `game/third_party/lodepng/PROVENANCE.md`, source headers | zlib-style terms; revision/hash recorded. |
| HandmadeMath 2.0.0 | `game/third_party/handmade-math/PROVENANCE.md`, header LICENSE section | public-domain dedication with fallback permission; retain actual terms. |
| bcdec | `game/third_party/bcdec/PROVENANCE.md`, `LICENSE` | project selects upstream MIT option. |
| Unicode CP936 table | `game/third_party/unicode-cp936/PROVENANCE.md`, `LICENSE.txt` | Unicode License V3. |
| Wine 10.0 camera arithmetic adapter | `game/third_party/wine-pc24/PROVENANCE.md`, `asin.h`, `COPYING.LIB` | LGPL-2.1-or-later; narrow portable adaptation of the public x87 asin operation order, used only at the camera orientation boundary. Numeric contracts and actual platform integration have separate acceptance evidence. Preserve upstream copyright, license, source provenance and applicable source/relink materials. |

## External platform inputs

These are not supplied by this repository's self-contained host build.
CEGUI license texts inspected locally are preserved in
[`licenses/external/cegui-0.4.1/`](licenses/external/cegui-0.4.1/) with hashes and evidence limits.

| Dependency | Use | Required release evidence |
| --- | --- | --- |
| SDL2 2.32.10 | Optional Windows modern gamepad backend | zlib license; text and exact DLL/archive hashes in [`licenses/external/sdl2-2.32.10/`](licenses/external/sdl2-2.32.10/); public controller API only, dynamically loaded, XInput fallback |
| CEGUI 0.4.1 | application GUI | inspected COPYING and CEGUISystem.cpp establish LGPL-2.1-or-later, not the MIT license of newer releases; archive exact source/hash and bundled PCRE/TinyXML notices |
| FreeType | font rendering | exact version, chosen FTL/GPL option and notice |
| FFmpeg | optional Android Bink decoding | exact revision, configuration, actual LGPL/GPL build status; static-link source/relink obligations |
| SDL2, SDL2_ttf, SDL2_mixer | Linux/Switch | versions, licenses and transitive codec/font dependencies |
| mpv | Linux/Switch video | actual version/build options; GPL/LGPL variant and linked dependencies |
| libnx/devkitPro portlibs | Switch | exact package versions, dependency licenses and build inputs |
| Android NDK libc++ | Android | NDK revision and runtime redistribution notices |

The user selected GPL-3.0-or-later for project-owned code on 2026-11-03.
miniLZO's GPL-2.0-or-later permits using GPL version 3 for a combined work;
its original notices and source obligations remain. A miniLZO replacement is
not required solely to avoid GPL licensing under the selected project license.
Actual external dependency configurations and provenance of project source
must be resolved first. Relicensing project-owned files does not relicense
third-party code or original-game material.

## Proprietary research inputs and game assets

RenderWare SDK archives, original D3DX inputs and original CEGUI/OIRAMLOOK,
Miles/Bink game DLLs are external inputs to the Windows research path.
They are not covered by any future project license and must not be included
without appropriate redistribution rights. The portable runtime uses separate
implementations; this does not automatically clear the entire research tree.

The project reconstructs behavior with IDA evidence. The historical README
word “clean” must not be read as a claim of independently verified clean-room
development. Original-derived source snippets, byte fixtures, screenshots and
archived private library reconstructions still need provenance review before
publishing the complete repository or its history.

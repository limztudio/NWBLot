# NWBLot Third-Party Package Policy

Rules for everything that lives under `3rd_parties/`. These are hard requirements: when a vendored package
violates them, fix the package (re-layout it, rewrite its `CMakeLists.txt`, add the missing metadata) rather
than working around it elsewhere.

## 1. Flatten everything — one package, one top-level directory

- Every third-party package is a single directory directly under `3rd_parties/` (e.g. `3rd_parties/zstd`,
  `3rd_parties/rdf`, `3rd_parties/rmv`). No package nests another package inside itself.
- If a package ships its own bundled dependency (a vendored sub-library, an `external/`, `imported/`,
  `third_party/`, `3rdparty/`, or `single_include/` copy), that dependency is **lifted out** and vendored as
  its own independent top-level package. The consuming package then depends on the shared top-level copy.
  - Example: `3rd_parties/rdf` depends on top-level `3rd_parties/zstd` instead of nesting `zstd` inside `rdf`.
- Do not keep two copies of the same dependency. When two packages each bundle the same library, vendor it
  once at top level and point both at it.
  - Example: `3rd_parties/nlohmann_json` is the shared JSON package. The mesh converter links its ADHD binding through `nwb_adhd_nlohmann_json`.
- When the duplicated copies are at **different versions, keep the latest one** as the single shared package
  and delete the older copies. If a consumer was written against an older copy and does not build against the
  newer one, fix that consumer (update its includes / adjust its code) to fit the retained latest version —
  do not re-introduce an older duplicate to avoid the work.
- Rationale: a flat layout makes the real dependency set visible, removes duplicate/divergent copies, and
  lets a single update of a shared library reach every consumer.

### 1.1 Build wiring for a flattened package
- `3rd_parties/CMakeLists.txt` includes `configuration/UnityBuild.cmake` (`CMAKE_UNITY_BUILD ON` globally). Vendored packages with colliding translation-unit symbols opt individual source files out via `nwb_skip_unity_build_sources(<files...>)` (for example `basis_universal`, `libclang`, `llvm`, `rmv`, and `zlib`).
- Register the package with `add_subdirectory(<name>)` in `3rd_parties/CMakeLists.txt`. Add a dependency
  before the packages that consume it (e.g. `zstd` before `rdf`).
- Editing or fully rewriting a vendored `CMakeLists.txt` is allowed and expected — drop upstream
  `FetchContent`/download steps (the build is offline/vendored), strip `-Werror`-style options that fight the
  engine toolchain, and fix include paths to the flattened layout.
- For header-only packages, register interface targets with `nwb_declare_vendor_headers(<target> <alias> <include_dir>)`.
- Suppress vendor warnings with `nwb_disable_vendor_warnings(<target>)`.
- C/C++ static libs linked into engine targets must match the engine's per-config CRT and
  `_ITERATOR_DEBUG_LEVEL`: apply `nwb_match_engine_runtime(<target>)` in `3rd_parties/CMakeLists.txt`
  (otherwise lld-link rejects the mix via `/failifmismatch`).
- Compiler/toolchain targets (`nwb_vendor_blake3`, `nwb_vendor_xxhash`, `nwb_vendor_llvm`,
  `nwb_vendor_libclang`, `nwb_vendor_spirv_tools`, `nwb_vendor_glslang`, `nwb_vendor_slang`,
  `nwb_vendor_slangc`) apply `nwb_optimize_vendor_toolchain(<target>)` so they build with `-O2`/`/O2` in
  `dbg`/`opt`/`fin` and `-O0`/`/Od` only in `tooldbg`; header/importer targets use
  `_NWB_CLANG_IMPORTER_SYSTEM_INCLUDES` propagation.
- Prefer building vendored libraries `STATIC` so nothing has to deploy a vendored `.dll` next to an executable
  (e.g. `amdrdf` uses `RDF_BUILD_STATIC=1`, and `slang` uses static `nwb::slang` + `nwb::slangc` under
  `3rd_parties/slang/` with flattened top-level `unordered_dense`, `miniz`, `lz4`, `cmark`, `spirv_headers`,
  `spirv_tools`, and `glslang`).

### 1.2 ADHD bridges

- Create `3rd_parties/<package>/adhd/` only when an ADHD source uses the package. A dependency used
  solely by native code or pulled in transitively does not need an ADHD bridge.
- Keep the typed `.adhd` declarations, any required native adapters and the binding’s `CMakeLists.txt`
  together in that folder. These are NWB-owned files. Keep application behavior in the consuming modules.
- Register each binding through `nwb_declare_adhd_binding`, link the vendored target there and enable
  the bridge only for configurations with consumers. The build discovers package `adhd/CMakeLists.txt`
  files automatically. Consumers import the package’s `.adhd` file and link its binding target.
- **When updating a package with an ADHD bridge, you must update the bridge in the same change.**
  Preserve `adhd/` when replacing upstream files.
  Compare the bridge against the new headers and update its declarations, constants, layouts, lifetime
  handling, native calls and build dependencies as needed. Update all callers in the same change.
- Rebuild the bridge and its consumers, then run the affected tests. Record the bridge changes and
  verification in `nwb_update.txt`, including when the existing bridge still matches the new version.
  Remove a bridge and its build rules when its last ADHD consumer goes away.

### Check the boundary

Start with the [vendor target list](../3rd_parties/CMakeLists.txt). For a library used from ADHD, follow the matching bridge target to a consumer. The [UFBX bridge](../3rd_parties/ufbx/adhd/CMakeLists.txt) exposes [typed declarations](../3rd_parties/ufbx/adhd/ufbx.adhd) for the [mesh importer](../utilities/nwb_mesh/source). The importer owns the conversion to NWB assets. Keep package-specific declarations with the bridge and conversion policy in the tool.

## 2. Watch the official upstream — never a nested snapshot

Flattening (section 1) does not change **who we watch**. After a nested copy is lifted to `3rd_parties/<name>/`,
that package tracks the library's own official repository, release archive, or SDK. It must not keep watching
the parent project's `third_party/`, `3rdparty/`, `external/`, or `imported/` snapshot.

- `source:` in `nwb_update.txt` records the official origin of **this** package, not an intermediate bundle.
  - Example: `tinyexr` tracks https://github.com/syoyo/tinyexr, not `BinomialLLC/basis_universal`.
  - Example: QOI tracks https://github.com/phoboslab/qoi. tinydds tracks https://github.com/DeanoC/tiny_dds.
    RapidJSON tracks https://github.com/Tencent/rapidjson. zstd tracks https://github.com/meta/zstd.
- If the official copy and a nested snapshot differ, take the official copy. Re-apply only NWB-local patches
  the engine still needs (toolchain, ARM64, documented correctness). Record those patches in `notes:`.
- If a nested file has no independent official repo — it is owned by the parent project — the parent project's
  official repo is the source. Example: `dev_driver` `rgdevents.h` is an RGD header, so GPUOpen-Tools/radeon_gpu_detective
  is official for that package.
- Binary SDKs (Nsight Aftermath, COMGR runtime archives) use the vendor's official SDK or release, not a copy
  bundled inside a different tool.

## 3. Every package carries an `nwb_update.txt`

- Each top-level package directory contains a file named `nwb_update.txt` recording when it was last updated
  and where it came from, so the next update is a mechanical re-fetch.
- Required fields (one `key: value` per line):
  - `package:` — the package name (matches the directory name).
  - `version:` — released version, git tag, or commit hash that was vendored.
  - `updated_utc:` — the vendoring date/time in UTC, ISO-8601 (`YYYY-MM-DDTHH:MM:SSZ`); a bare date
    (`YYYY-MM-DD`) is acceptable when only the day is known.
  - `source:` — the official upstream URL the package was fetched from (release archive, repo URL, SDK page).
    Do not point this at another project's nested copy.
- Use `notes:` for work a re-fetch must reproduce, such as pruning files, lifting dependencies, rewriting
  CMake, patching headers or deploying runtime libraries. For packages with an [ADHD bridge](#12-adhd-bridges),
  `notes:` must also record the bridge changes and test results. If the bindings already match the new headers,
  record that conclusion and the tests that confirmed it.
- Keep `nwb_update.txt` in plain ASCII. Update it whenever the package is re-vendored or modified.

### 3.1 Format example
```
package: zstd
version: 1.6.0
updated_utc: 2026-11-24T06:00:14Z
source: https://github.com/meta/zstd/releases/tag/v1.6.0
notes: Zstandard. Built STATIC from the upstream single-file amalgamation; see the package record for local changes.
```

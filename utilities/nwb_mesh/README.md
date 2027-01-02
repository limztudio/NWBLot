# nwb_mesh

`nwb_mesh` converts geometry to editable `.nwb` files. Convert raw geometry once,
then use the NWB file as a standalone asset or reference it from another
physics asset. Run the converter again when a source file or one of its
sidecars changes.

| Input | Default output | Other output choices |
| --- | --- | --- |
| FBX (binary or ASCII) | `bunch` | `collision_mesh`, `mesh`, `model`, `skeleton`, `skin`, `animation` |
| OBJ, glTF, GLB, STL, PLY | `collision_mesh` | `mesh`, `animation` (glTF/GLB) |
| TET, Medit (`.mesh`), TetGen (`.node` and `.ele`), Gmsh (`.msh`), VTK, VTU | `physics_soft_body` | |
| Heightmap image or raw sample grid | `heightfield` | |
| NWB render mesh | Refresh the mesh streams | |

The executable and CMake target are both `nwb_mesh`. The core mesh headers
belong to `nwb_core_mesh`. Configure with `NWB_BUILD_UTILITIES=OFF` to build
a pipeline that consumes previously converted assets without building the tool.

## Build and run

The directory launcher is discovered by the repository root, builds the target
as needed, and forwards arguments after `--`.

```sh
python -m launcher nwb-mesh --build-only --config dbg
python -m launcher nwb-mesh --working-directory . -- --help
python -m launcher nwb-mesh --working-directory . -- assets/models/crate.fbx
```

The build-only command prepares the utility without importing an asset. See
[the launcher guide](../../launcher/README.md) for configuration and build options.
The final command starts the interactive workflow. For CI and asset pipelines,
pass `--yes` to accept defaults for all unspecified options and disable prompts.

```sh
python -m launcher nwb-mesh --working-directory . -- \
    assets/models/crate.fbx \
    --output assets/models/crate.nwb \
    --asset-type bunch \
    --normal-mode imported \
    --yes
```

Without `--output`, the output path is the input path with its extension
replaced by `.nwb`. Existing primary output files are never replaced unless
`--force` is supplied or an interactive overwrite prompt is accepted.

## Cooking colliders

From the repository root, use `python -m launcher nwb-mesh --working-directory . --`
in place of the executable in any of these commands.

```sh
nwb_mesh raw/bridge.obj --mesh deck -o assets/deck.nwb --yes
nwb_mesh raw/vehicle.fbx --asset-type collision_mesh --mesh chassis -o assets/chassis.nwb --yes
nwb_mesh raw/body.node -o assets/body.nwb --yes
nwb_mesh raw/hills.r16 --cols 257 --rows 257 --height-max 80 --hole-mask raw/holes.png -o assets/hills.nwb --yes
```

The physics cooker reads inline NWB geometry and NWB references. It rejects
raw files in `source_mesh`, `source_tet_mesh` and `source_heightmap`. Relative
paths resolve from the referencing document's directory. The cooker also
accepts absolute paths. The cook cache tracks the
converted file. References must point directly to a file containing the
converted geometry. If a file only supplies geometry, keep it outside the scanned
asset roots and reference it by relative path to avoid packaging it twice.
The source files, including OBJ material libraries, glTF
buffers, TetGen pairs and masks, only need to be available during conversion.

### Surface geometry

`collision_mesh` stores vertices, triangle indices and any per-triangle
material slots. The converter supplies default physics materials for those
slots so the output can cook on its own. Each referencing collision mesh
uses its own `materials` list. When that list is present, the source slots
select its entries. An explicit `triangle_material_indices` list in the
referencing asset takes precedence.

Use `source_mesh` to reuse either a `collision_mesh` or a regular `mesh`.
The following hull can live next to the converted `deck.nwb`.

```text
convex_hull asset;
asset.source_mesh = "deck.nwb";
asset.source_scale = [1, 1, 1];
asset.source_offset = [0, 0.5, 0];
```

Use `--mesh` during conversion for source selection. OBJ groups and objects,
glTF nodes and meshes, STL solids and named PLY objects use their source
names. Use `source_submesh` in the physics asset to select a declaration in
an NWB document. For example, `source_submesh = "mesh"` selects the mesh in
an FBX import written as a bunch. With no selection the cooker reads the first
matching declaration. Scale, rotation and translation remain per-collider
settings. Mirrored transforms reverse winding.

For a geometry-only render mesh from OBJ, glTF, GLB, STL or PLY, use
`--asset-type mesh`. The converter generates face normals by default, or
shared-position normals with `--normal-mode smooth`. It supplies zero UVs,
the default vertex color and fallback tangents. These readers extract static
geometry. Use `collision_mesh` to retain physics material slots.

### Tetrahedra and heightfields

A `physics_soft_body` file contains `tet_vertices` and flat, zero-based
`tet_indices` in groups of four. The cooker omits faces shared by adjacent tetrahedra and
emits boundary triangles in cell order. The same file can provide the topology
for another soft body via `source_tet_mesh`. Supply either member of a TetGen
pair and keep both files in the same directory until conversion finishes.

A `heightfield` file contains `cols`, `rows`, row-major `heights` and
optional `cell_holes` pairs. A second heightfield can reference these
samples via `source_heightmap` and specify its own scale, origin and
materials. Inline `cell_holes` in the second asset replace the source mask.

Image inputs include PNG (including 16-bit PNG), JPEG, TGA, QOI, HDR and EXR.
For raw data specify `--cols` and `--rows`. Each dimension must be at least
two. Raw data defaults to little-endian. Floating-point NaNs are stored as
`"nan"` for missing heights.

| Extension | Sample format |
| --- | --- |
| `.r8` | Unsigned 8-bit |
| `.raw`, `.bin`, `.r16`, `.u16` | Unsigned 16-bit |
| `.i16`, `.i32` | Signed 16- or 32-bit |
| `.f16`, `.f32`, `.r32` | Half or single precision |

### Prepare collider sources

Select an FBX submesh with `--mesh`, use `--preserve-space` to keep its source
axes and units, and pass `--include-hidden` when hidden FBX nodes contribute
to a collider. Set heightmap channel, range, byte order, sample format and
hole-mask options during conversion. Reference the generated `.nwb` mesh
from the physics asset.

## Finding and selecting FBX meshes

List the visible mesh instances in a scene before exporting one.

```sh
python -m launcher nwb-mesh --working-directory . -- assets/characters/hero.fbx --list-meshes
```

`--mesh` (or `-m`) selects `all` instances by default. It also accepts `first`,
a zero-based instance index, a node name, or a mesh name. Name matching is
case-insensitive. An exact match wins. Otherwise, a partial match selects every
matching instance. Hidden mesh nodes are excluded unless `--include-hidden` is
present.

For example, this writes a single static mesh asset from the first instance.

```sh
python -m launcher nwb-mesh --working-directory . -- \
    assets/props/crate.fbx \
    --output assets/meshes/crate.nwb \
    --asset-type mesh \
    --mesh first \
    --yes
```

Selected instances are merged into one output. Render mesh conversion triangulates
polygon faces and discards degenerate triangles. Increase
`--triangle-area-length-squared-epsilon` above its `1e-20` default to discard
triangles with larger squared cross-product lengths.

### Check normals on a small input

The [wedge fixture](../../tests/integration/nwb_mesh/assets/wedge_hard_edge.fbx) has two faces meeting at a right angle. From the repository root, write both variants to fresh paths.

```sh
python3 -m launcher nwb-mesh --working-directory . -- tests/integration/nwb_mesh/assets/wedge_hard_edge.fbx --asset-type mesh --normal-mode regenerate --output wedge_flat.nwb --yes
python3 -m launcher nwb-mesh --working-directory . -- tests/integration/nwb_mesh/assets/wedge_hard_edge.fbx --asset-type mesh --normal-mode smooth --output wedge_smooth.nwb --yes
```

Compare `normals` and `vertex_refs`. The flat result uses the two face normals. The smooth result also contains a shared direction near `(0, 0.7071, 0.7071)`. A shared position can still have different texture coordinates or tangents.

## FBX coordinate, vertex, and tangent handling

By default, the importer converts the scene to NWB space with `+X` right,
`+Y` up and `+Z` forward. One unit equals one metre. `--preserve-space` retains the
source axes and units. Node transforms are baked into the output mesh by
default. Pass `--local` to keep the selected mesh in its local space. `--scale`
applies an additional positive uniform scale after import.

`--normal-mode` controls render mesh normal generation.

| Value | Result |
| --- | --- |
| `imported` (default) | Uses per-corner normals. The loader generates missing normals. |
| `smooth` | Rebuilds smooth normals shared by identical output positions. |
| `regenerate` | Rebuilds a face normal for every triangle. |

NWB mesh assets always contain a tangent stream. Source tangents are retained
when they are complete and `imported` normals are selected. Otherwise tangents
are regenerated from `uv0`. Missing or degenerate UVs use a safe fallback
tangent frame. The tool reports which tangent path it used.

`uv0` is imported when available and otherwise defaults to zero. Vertex colors
are imported by default. Use `--ignore-colors` to force the
`--default-color R,G,B,A` value (the default is `1,1,1,1`).
`--flip-winding` swaps the second and third vertex of every output triangle.

## FBX render asset layouts

| Type | Files written | Intended use |
| --- | --- | --- |
| `bunch` (default) | One `.nwb` file containing a mesh and model, plus skeleton and skin data when needed. | A self-contained asset-bunch import. |
| `mesh` | One mesh `.nwb` file. | A standalone mesh payload. Skin and skeleton data are not emitted. |
| `model` | One model `.nwb` file with references to package assets. | Use when the referenced mesh, skin, and skeleton assets already exist. |
| `skeleton` | One skeleton `.nwb` file. | A skinned source only. |
| `skin` | One skin `.nwb` file with mesh and skeleton references. | Requires a skinned source and existing referenced assets. |

Choose `bunch` on the command line to generate an `asset_bunch` declaration.

For model, skin, and separate-package output, generated asset paths
are derived from the output path. For example, an output of
`assets/characters/hero.nwb` uses `project/characters/hero` as the default
virtual base. Use `--virtual-root engine` to use `engine/...` instead. If the
output path is outside an `assets` directory, its stem is used beneath that
virtual root.

`--separate-assets` is valid only with `--asset-type bunch`. Instead of writing
one asset bunch, it writes the model to the requested output and its child
assets in a directory named after the output stem.

```text
assets/characters/hero.nwb
assets/characters/hero/mesh.nwb
assets/characters/hero/skeleton.nwb  # skinned sources only
assets/characters/hero/skin.nwb      # skinned sources only
```

For `bunch`, `model`, `skeleton`, and `skin` output, a source selection cannot
mix static and skinned meshes. `skeleton` and `skin` specifically require a
skinned selection.

### Check the model after export

For a static model, follow the `mesh` field to its geometry. For a skinned model, follow `skin` to the geometry and resolve the object's `skeleton` against the local skeleton names. See [model metadata](../../impl/assets_model/README.md#follow-a-reference) for a worked reference and [FBX conversion](https://github.com/limztudio/NWBLot/wiki/FBX-to-NWB-Conversion#link-the-exported-model) for the paths produced by each layout.

## Refreshing an NWB mesh asset

Passing a `.nwb` input automatically enters refresh mode. The `--refresh-nwb` flag can
also force it. Refresh reads every mesh declaration, validates its supported
mesh fields, canonicalizes and deduplicates supported vector streams, then
rewrites only changed lists while preserving the rest of the document. When the converter compares stream values,
signed zero and magnitudes smaller than `1e-8` share the emitted zero value.
Refresh remaps their vertex references together, so repeating the refresh keeps
the same canonical bytes. Skinned refresh preserves the original position and
skin influence pairing and leaves the influence list text unchanged.

Supply a second path to make a canonical copy.

```sh
python -m launcher nwb-mesh --working-directory . -- \
    assets/meshes/crate.nwb \
    --output assets/meshes/crate_canonical.nwb \
    --yes
```

Replacing the input in place requires explicit overwrite permission.

```sh
python -m launcher nwb-mesh --working-directory . -- \
    assets/meshes/crate.nwb \
    --yes --force
```

`--list-meshes` is only available for FBX input. Refresh rejects unsupported
mesh fields and leaves the original intact.

## Command-line reference

| Option | Description |
| --- | --- |
| `input` | Mesh, heightfield source or NWB render mesh to refresh. |
| `-o, --output PATH` | Primary output `.nwb` path. |
| `--asset-type TYPE` | `collision_mesh`, `physics_soft_body`, `heightfield`, `bunch`, `mesh`, `model`, `skeleton`, `skin` or `animation`. |
| `--list-animations` | Print importable FBX animation stacks or glTF/GLB animations and exit. |
| `--clip SELECTOR` | Animation clip selector (`all`, `first`, index or name). |
| `--include-animations` | Include animation clips when exporting an FBX `bunch`. |
| `--sample-rate HZ` | FBX animation bake sample rate (defaults to 30 Hz). |
| `--key-reduction-threshold VALUE` | FBX animation key reduction threshold (`< 0` disables). |
| `--loop`, `--no-loop` | Override looping flag on exported animation clips. |
| `--root-motion-joint NAME` | Joint name used for root motion extraction. |
| `--root-motion-mode MODE` | `none`, `xz_translation`, `xz_translation_yaw`, `full_translation` or `full_transform`. |
| `--additive` | Mark exported animation clips as additive. |
| `--virtual-root ROOT` | Virtual root for generated package references. Defaults to `project`. |
| `-m, --mesh SELECTOR` | `all` or a name. FBX also accepts `first` or an index. |
| `--normal-mode MODE` | `imported`, `smooth`, or `regenerate`. |
| `--scale VALUE` | Positive finite uniform scale, applied after import. |
| `--triangle-area-length-squared-epsilon VALUE` | Non-negative threshold for discarding degenerate triangles. |
| `--default-color R,G,B,A` | Fallback color, four finite values. |
| `--preserve-space` | Do not convert axes or source units to NWB space. |
| `--include-hidden` | Include hidden FBX mesh nodes. |
| `--local` | Do not bake node transforms into the output mesh. |
| `--ignore-colors` | Use the default color even if the source has vertex colors. |
| `--flip-winding` | Reverse every output triangle's winding. |
| `--separate-assets` | Write a bunch as a model plus child `.nwb` files. |
| `--refresh-nwb` | Treat the input as an NWB mesh asset to canonicalize. |
| `--list-meshes` | Print importable FBX mesh instances and exit. |
| `--cols N`, `--rows N` | Raw sample dimensions or expected image dimensions. |
| `--raw-format FORMAT` | Override the extension with `u8`, `i8`, `u16`, `i16`, `u32`, `i32`, `f16` or `f32`. |
| `--raw-big-endian` | Read multi-byte raw grid values in big-endian order. |
| `--heightmap-channel CHANNEL` | `r` (default), `g`, `b`, `a` or `luminance`. |
| `--height-min VALUE`, `--height-max VALUE` | Heights for samples zero and one, respectively. Defaults are 0 and 1. |
| `--hole-mask PATH` | Image at sample or cell dimensions, or a raw byte or packed bit per cell. |
| `--hole-mask-channel CHANNEL` | Any height channel or `min_luma_alpha` (default). |
| `--hole-mask-threshold VALUE` | Treat mask samples below this threshold as holes. Defaults to 0.5. |
| `--force` | Allow replacement of an existing primary output file. |
| `-y, --yes` | Use defaults for omitted import options and disable prompts. |
| `-h, --help` | Show the executable's generated help text. |

## Library result contracts

Scene, mesh, skin and canonical-stream producers return values through global `Expected<T, E>`. Checked enum parsers return the selected enum. Callers check success before moving candidates or writing assets. Instance append, stream/index remapping, SDK triangulation scratch and interactive session state retain actual in/out contracts. Diagnostics remain at the owning logger/CLI boundary, and invalid CLI explanations reach stderr in `fin`. See [produced values and expected failures](../../docs/expected_results.md).

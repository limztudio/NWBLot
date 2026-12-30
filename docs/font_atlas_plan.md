# Offline font assets and compact SDF atlases

The UI text service shapes with the original SFNT bytes and optionally paints from a matching signed-distance atlas. The offline builder prepares those two payloads before normal asset cooking. The [custom UI guide](custom_ui_plan.md) explains toolkit integration.

## Authoring contract

`utilities/font_builder` accepts a static `.ttf` or `.otf` face, or an existing prepared `.font`, and publishes exactly two same-stem files:

| File | Content |
| --- | --- |
| `<stem>.nwb` | Independent `font face;` and `font_atlas atlas;` declarations with readable bake settings, editable vertical layout metrics and every glyph mapping. `atlas.font = face;` selects the typed source, and `asset_bunch bunch = [face, atlas];` exports both assets. No authored schema-version or hash fields are required or accepted. |
| `<stem>.font` | Binary FON2 version 1 source containing the exact admitted SFNT and compact linear R8/RG8/RGB8/RGBA8 images. Internal lengths and SHA-256 values protect the source and pixels. The original TTF/OTF does not need to remain in the asset tree. |

The asset builder scans ordinary `.nwb` declarations. Independent font and atlas importers derive the same adjacent `.font` path from the original metadata basename, including when asset-bunch items have their own published identities. The bunch publishes `<metadata virtual path>/face` and `<metadata virtual path>/atlas`, and resolves the local `atlas.font = face` relation. For example, the Latin defaults publish `engine/ui/fonts/default/latin/face` and `engine/ui/fonts/default/latin/atlas`. The font importer reads SFNT bytes without allocating image payloads. The atlas importer admits readable mappings/settings, derives face facts from SFNT and image layouts from the FON2 directory, validates pixel integrity, and copies original positioning-table bytes from the source. It then binds the declared typed font identity and applies the shared atlas validator. Missing, mismatched or malformed pairs fail admission. Cook time reconstructs runtime assets without rerasterizing the face.

Standalone `font` and `font_atlas` declarations are also supported through the same importers, with an explicit typed font reference for the atlas and a same-stem FON2 source. Source and runtime readers accept only these formats and reject unsupported declarations or envelopes.

The `font face;` declaration has no authored fields. The atlas requires its typed `font` reference, `bake_ppem`, `spread_pixels`, `raster_mode`, editable `ascender_units`/`descender_units`/`line_gap_units`, and `glyphs`. Cooking derives face index, units per em, glyph count, and image dimensions/channels from the paired source; the guard is fixed at one texel. Metadata rejects those copied facts and a `groups` list.

Every source glyph has one record in source order. Empty glyphs contain exactly `{ "advance_units": number }`, with the advance required. Bitmap glyphs contain exactly `group`, `channel`, `x`, `y`, positive `width` and `height`, `plane_left`, `plane_top`, and `advance_units`. The cooker derives glyph ID from list ordinal, drawable state from the presence of `width`, and right/bottom from left/top plus width/height multiplied by `units_per_em / bake_ppem`. Empty geometry is zero internally. Metadata rejects authored `id`, `drawable`, `plane_right`, `plane_bottom`, and fixed-zero empty geometry. Nine significant digits and explicit floating-point syntax preserve the exact f32 metric bits through the readable document.

The current runtime codecs are FON1 version 1 for `Font` and FTA1 version 3 for `FontAtlas`. The FTA1 reader accepts only version 3. A prepared `.font` stores the same SFNT bytes used by FreeType and HarfBuzz, so later atlas regeneration and native-coverage fallback do not require the original external file. The original font notices live next to the defaults; see the [default-font README](../impl/assets/ui/fonts/default/README.md).

## Follow one glyph

| Step | Inspect |
| --- | --- |
| Select the source face | The [font asset](../impl/assets_font/README.md) supplies the SFNT used for shaping. |
| Find the glyph record | The glyph ID indexes the ordered [atlas metadata](../impl/assets_font_atlas/README.md). Even a space with no ink needs an advance. |
| Locate the pixels | For a drawable glyph, use its group, channel and rectangle. The channel holds one distance field. |
| Draw the glyph | The [text service](../impl/ecs_ui/toolkit/text/README.md) chooses an image for the requested physical size. [GPU sampling](../impl/ecs_ui/toolkit/gpu/glyph_sdf.adhd) reconstructs coverage. |

This separates a shaping problem, which can change advances or glyph IDs, from a sampling problem, which can leave placement intact but change the visible edge.

## Builder and publication

Build the utility with `python -m launcher build nwb_font_builder`, or build and run it with `python -m launcher font-builder`; see the [utility README](../utilities/font_builder/README.md) for executable examples. The utility admits a readable static SFNT face of at most 32 MiB, using face index zero, and retains every source glyph ID, including glyph zero and nondrawable whitespace. It refuses unsupported fonts, truncation, invalid bake options, and capacity exhaustion rather than silently dropping glyphs or changing settings.

The pinned FreeType SDF source version is recorded in `3rd_parties/freetype/nwb_update.txt`. `--renderer bitmap` is the default: it renders unhinted grayscale coverage and then a bitmap SDF. `--renderer outline` requests direct outline SDF and fails if the face cannot support that path. Utility defaults are 64 pixels per em, spread 8, a maximum square packing extent of 1024 pixels, and at most eight groups. `--extent` accepts non-power-of-two values from 32 through 2048. Shared bounds are 65,535 glyphs, at most 2048 pixels on each image axis, one through four stored channels per group, 128 MiB of image bytes and 32 MiB of positioning tables, ppem 16..256, and spread 2..32. Staging remains bounded by the maximum four-plane packing capacity.

Packing sorts glyphs by descending bitmap height, descending width, then ascending ID. It traverses guarded shelves in R/G/B/A page order, without glyph rotation. Each group is then cropped to the union of drawable glyph rectangles plus their exterior guards, and stores channels through its last occupied plane. Compaction preserves every retained SDF and guard value without resampling. The builder validates the complete candidate, stages and flushes both outputs, verifies their bytes, then publishes `.font` followed by `.nwb`. Replacement of an existing complete pair requires `--overwrite`; a partial pair or occupied work path fails. Rasterization, validation, or staging failure leaves the previous output in place. If replacement fails, the builder attempts to restore the backups; a failed rollback is reported and may leave backups for recovery. Repeating a bake from identical SFNT bytes and settings on one platform produces byte-identical output. Native Linux execution is needed to qualify cross-platform byte equality.

## Atlas format and rendering

Each logical scalar page initially maps to one packing channel: page `p` uses group `p / 4` and channel `p % 4`. Compaction retains that group/channel mapping and removes only unused trailing planes. Alpha, when stored, is a fourth distance plane. Width and height are independent, with no square or power-of-two requirement. Rows are top to bottom with tightly interleaved one-, two-, three- or four-channel bytes and no padding or mips. Every exterior guard contains zero. The UI uploader chooses linear `R8_UNORM`, `RG8_UNORM`, `RGB8_UNORM` or `RGBA8_UNORM` for bilinear clamp sampling. If RGB8 sampling is unsupported, it expands that group once to RGBA8 for upload while preserving all three distance planes. Source pixels receive no sRGB conversion, premultiplication, image mip generation or lossy compression.

FON2 version 1 stores a 56-byte little-endian header containing magic, version, face index, SFNT byte count, image group count, zero reserved flags and an internal SFNT SHA-256. Each 48-byte directory entry declares width, height, channel count, byte count and pixel SHA-256. The directory is followed by exact SFNT bytes, then each tightly interleaved image. Pixel length is exactly `width * height * channelCount`; the complete layout consumes the file. Glyph mappings, bake settings, and editable vertical layout metrics are authored in `.nwb`; face facts and image directory values stay in the prepared source.

After cooking, runtime FTA1 version 3 stores a fixed 164-byte little-endian header with the full font identity, 52-byte records for all glyph IDs, 48-byte group headers followed by exact pixels, and 40-byte positioning-table headers followed by exact table bytes. Group and table hashes are internal binary fields. The reader checks section counts against the remaining bytes before allocating record arrays, then checks each pixel and table chunk before allocating its data buffer. Reserved fields must be zero. The shared validator checks guarded same-channel rectangle overlap and geometry bounds. Invalid reads preserve previously loaded assets.

Drawable records hold group/channel, pixel rectangle, baseline-relative plane bounds in design units, and an inspection advance. Plane bounds include the SDF spread; the guard texel lies outside the sampled rectangle. Shape and placement come from HarfBuzz's selected face, glyph ID, cluster, advance, and offset. Atlas advances and positioning exports are never applied again after shaping.

The atlas carries the original `kern`, `GPOS`, and `GDEF` table bytes with hashes. That preserves OpenType `kern` pairs, class matrices, script/language/feature selection, lookup order, contextual structures, and device data without expanding all glyph pairs. The admission validator checks bounded roots and supported pair/class structures; other positioning families retain their original bytes after bounded root checks. It is not a general OpenType sanitizer.

In the fixed internal FreeType scalar SDF encoding, byte 128 represents zero distance and positive distance is inside the glyph. The shader chooses one channel and reconstructs `(sample * 255 - 128) * spread / 128`, using derivatives to adjust coverage. The supported SDF interval is **0.75..1.5 times the bake ppem** in physical pixels; outside it, the same selected face uses native grayscale coverage. The default 32-ppem Latin and Korean atlases therefore serve 24..48 physical pixels per em. Below that interval, native coverage preserves the antialiased bottom row of small descenders. For manual comparisons across the intended scale interval, compare representative glyphs to supersampled native outlines using an edge-displacement target of at most one pixel and mean coverage error no greater than 0.04.

Installed font versions copy SFNT bytes and immutable compact atlas image records. Existing layouts and paint snapshots retain their versions across asset release, font replacement, and display-scale changes. The GPU path uploads each group in its selected linear format, selects a single channel per glyph draw, imports readiness into the frame graph, and retains resources through the final compositor consumer. The independently prepared UI layer and premultiplied SDR/HDR composition retain their existing behavior.

The shipped faces bake at 32 ppem with spread 8. Latin stores 1024 × 1024 RGBA8 and 1024 × 1023 RG8 groups, totaling 6,289,408 image bytes (5.998046875 MiB). Korean stores two 2048 × 2048 RGBA8 groups, one 2048 × 2047 RGBA8 group and one 2048 × 1209 R8 group, totaling 52,799,488 bytes (50.353515625 MiB). Combined image data is 56.3515625 MiB. Actual GPU allocations can include alignment and tiling overhead; the defaults contain no three-channel group requiring the RGB8 upload expansion.

### Lossless distance representation

The prepared and cooked formats store the baked SDF samples byte for byte. The manual comparisons above evaluate outline fidelity.

## Verification

`nwb_font_builder_cli_integration` (`tests/integration/font_builder/font_builder_cli_tests.py`) exercises Latin and Korean generation from prepared `.font` sources, FON2 source decoding, bunch expansion and metadata importers, reconstructed runtime FTA1 version 3 decoding, all-glyph coverage and exact f32 metric bits, compact group bounds and guards, non-power-of-two capacity, exact source positioning bytes, deterministic repetition, overwrite refusal, failed-capacity preservation, partial-pair/work-path refusal, and corrupt binary/mapping rejection. Packing regressions (`nwb_font_builder_bake_tests`) cover all four channel counts and exact guarded bytes. The independent metadata importer suite (`nwb_assets_font_atlas_tests`, `nwb_assets_font_tests`) covers standalone and bunch publication, readable metadata mismatches, missing/mismatched pairs, and rejected unsupported formats. UI smoke (`nwb_ui_layer_*_smoke`) and Testbed exercise the cooked default pair through the normal asset pipeline.

Verification builds and runs via CTest (`nwb_font_builder_cli_integration`, `nwb_font_builder_bake_tests`, `nwb_assets_font_atlas_tests`, `nwb_ui_layer_*_smoke`) and `testbed` on each target platform.

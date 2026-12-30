# Font assets

`Font` owns the immutable SFNT bytes and face index used by HarfBuzz shaping and FreeType rasterization. Its asset type is `font`; runtime consumers link `nwb_assets_font`, and cook consumers link `nwb_assets_font_cook`.

## Two-file authoring

Offline preparation produces exactly two same-stem files. `name.nwb` contains readable Font and FontAtlas metadata, including every glyph mapping. `name.font` is a `FON2` source container holding the prepared SFNT and compact atlas image pixels. The original `.ttf` or `.otf` is an external preparation input and is not a checked-in runtime asset.

A complete face-only document needs one declaration.

```text
font asset;
```

For a face with an atlas, use the [font builder](../../utilities/font_builder/README.md) to generate the full pair. The [Latin metadata](../assets/ui/fonts/default/latin.nwb) shows how `font face;` and `font_atlas atlas;` share the same document. `atlas.font = face;` links the declarations. The builder includes the [required atlas fields](../assets_font_atlas/README.md#readable-metadata-contract) and glyph records before collecting both declarations in `asset_bunch bunch = [face, atlas];`.

The Font declaration has no authored fields. The cooker derives its face index and metrics from the paired prepared SFNT; copied face facts, source filenames, and version/revision fields are rejected. Bake settings, editable layout metrics, and glyph mappings belong to the separate FontAtlas declaration. Image dimensions and channel counts come from the prepared source directory.

For `latin.nwb`, the bunch publishes `<virtual directory>/latin/face` and `<virtual directory>/latin/atlas`. Its local `atlas.font = face` reference resolves to a typed `AssetRef<Font>` before either importer consumes it. Both assets derive `latin.font` from the original metadata path, so there are no authored source filenames or hash fields.

A standalone `font asset;` document also has no fields and finds its sibling `.font` by replacing the document extension. Its identity follows the metadata path. Font-only import validates the complete FON2 directory and file length, verifies the SFNT integrity hash, and reads only SFNT bytes; it does not allocate atlas image pixels. Cook metadata parsers (`ParseFontCookMetadataValue`, `ParseFontCookMetadata`, `ReadPreparedFontSource`) return `Expected<...>` by value on success or failure without mutating prior state.

## Prepared source and runtime payload

The FON2 authoring container retains exact shaping SFNT bytes and compact image groups with internal integrity hashes. It stores a 56-byte header, 48-byte image directory entries, the exact SFNT, then tightly interleaved compact image bytes. Readable atlas mappings stay in `.nwb`; source cooking reconstructs the independent runtime assets from the pair. The prepared source supports one static scalable SFNT face with Unicode character mapping: TrueType outlines or CFF outlines, with face index zero. Font collections, variable fonts (`fvar`/`CFF2`), compressed web fonts, bitmap-only faces, and non-Unicode faces are unsupported.

SFNT bytes must be nonempty and at most 32 MiB. Directories must have 1..256 distinct tables whose ranges stay inside the source buffer. Required outline and metrics tables are checked before FreeType opens the face. `FontSourceValidator::validate(const Span<u8> bytes, const u32 faceIndex)` (`runtime.adhd`) validates the face using a local `FreeTypeLibrary` whose internal `Core::Alloc::GlobalArena` handles FreeType temporary allocations ([FreeType adapter](../../3rd_parties/freetype/adhd/freetype.h)).

The cooked Font runtime payload is a packed 24-byte `FON1` header followed by exactly its declared SFNT bytes. Runtime loading (`Font::loadBinary`) accepts only the single payload version and checks reserved flags, face index, byte count, SFNT structure, and native face admission before replacing existing state. FON2 authoring files are consumed by the source cooker rather than the runtime asset loader. Glyph rasterization belongs to the UI text service.

### Trace a missing glyph

The [prepared source reader](prepared_source.adhd) opens the pair. The [font cooker](cook/font.adhd) prepares the face used for shaping, while the [atlas cooker](../assets_font_atlas/cook/font_atlas.adhd) validates glyph records against that face. If text has the right advances but missing pixels, check the atlas group, channel and rectangle before changing the font metrics.

## Dependencies

FreeType and HarfBuzz are pinned static packages exposed as `nwb::freetype` and `nwb::harfbuzz`. Their current versions are recorded in `3rd_parties/freetype/nwb_update.txt` and `3rd_parties/harfbuzz/nwb_update.txt`. FreeType builds the TrueType/CFF/SFNT drivers with `raster`, `smooth`, `autofit`, and `sdf` modules. Optional compression, image and shaping integrations are disabled. It shares HarfBuzz's script-list header through the header-only `nwb::harfbuzz_script_list` target.

The font runtime, cooker, font builder and UI text service share [FreeType’s ADHD binding](../../3rd_parties/freetype/adhd/freetype.adhd) through `nwb_adhd_freetype`. The caller keeps the source bytes and library alive until the face closes.

UI text uses the [HarfBuzz binding](../../3rd_parties/harfbuzz/adhd/harfbuzz.adhd). It selects bitmap strikes and prepares OpenType features in ADHD. HarfBuzz provides the Unicode implementation and OpenType shaping functions.

This software uses the FreeType library under its FreeType License. The upstream licence texts are preserved in `3rd_parties/freetype`.

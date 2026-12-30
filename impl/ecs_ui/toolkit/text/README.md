# CPU text foundation

`nwb_ui_text` owns font versions, shaping, multiline label layout, cluster hit testing,
and native grayscale or color glyph images plus optional baked SDF atlas images. Its public dependencies
include `nwb_ui`, `nwb_assets_font_atlas`, `nwb_adhd_freetype` and `nwb_adhd_harfbuzz`.
[`font.adhd`](font.adhd) opens the face, selects a strike and shapes each run using the
[FreeType](../../../../3rd_parties/freetype/adhd/freetype.adhd) and
[HarfBuzz](../../../../3rd_parties/harfbuzz/adhd/harfbuzz.adhd) package bindings.

Construct `TextService()` in `.adhd` using the UI owner's mother arena (`Core::Alloc::GlobalArena`,
passed as the hidden leading `::ArenaBase&` in generated C++). That arena must
outlive the service, every returned layout, every published glyph page, and submitted
paint snapshots. Call `setFonts()` on the owning UI thread with an ordered primary and
fallback list of matching loaded `Font` assets, typed `AssetRef<Font>` identities,
nonzero source generations, and optional borrowed `FontAtlas` references. The service
copies the immutable font bytes once for FreeType and HarfBuzz. Each shared font face
retains the pool that owns its storage and FreeType allocations. Layout glyphs retain
strong references to the exact CPU font versions needed for
later rasterization. An asset reference alone does not retain loaded font data.

`setFonts()` is failure atomic. A successful call advances `generation()` and starts a
new atlas identity. `identity()` remains unique to the service. Clients that cache
layouts compare both values so replacing fonts or moving a label between services
invalidates its layout. Replacing a source asset or font list cannot change an existing
layout's bytes, glyph IDs, metrics, or retained CPU versions.

`TextService` also supports incremental `registerFont(FontSource)` (without clearing existing atlas pages), `setDefaultFamily(Name)` / `defaultFamily()`, `fontCount()`, and `resolveFace(FontDescriptor)`. `layoutShared(ShapeRequest)` caches layouts up to 512 bytes across up to 1,024 entries; `measure(TextLayout, DisplayMetrics)` and `measureTracked(...)` compute coverage-aware visual bounds at the active display scale.

## Shaping and supported scope

`ShapeRequest` supplies UTF-8 text, logical font size, horizontal direction, an ISO 15924
script tag, an ASCII language tag, and a `FontDescriptor` (`family`, `weight`, `slant`). Defaults are 16 logical units, left-to-right,
`Latn`, and `en`. Korean runs should explicitly select `Hang` and `ko`. Requests describe
an explicit script policy, optional `letterSpacing`, `wordSpacing`, `lineHeightMultiplier`, `lineHeightOverride`, `maxWidth`, `wrapMode`, `alignment`, `preserveWrapSpaces`, `tabStopSpaces` (`1..32`, default `4`), and up to 8 explicit `OpenTypeFeature` overrides. `TextBidiMode` defaults to `None`; `Auto` and forced
base-direction modes resolve paragraph runs for layout via `bidi.adhd`. LF, CRLF, and HT (`\t`, expanded to tab stops measured from the primary font's space advance) are admitted; bare CR, other control characters, and Unicode line/paragraph separators return `UnsupportedControl`. Text must be valid scalar UTF-8 without embedded NUL.

The concrete `TextShaper` uses HarfBuzz OpenType font functions, default shaping features, and any caller-supplied `OpenTypeFeature` ranges. It preserves monotone source-byte clusters and chooses a covering fallback
face for each missing primary cluster. Adjacent clusters assigned to the same fallback
face are shaped together, preserving same-font ligatures and contextual shaping.
The cluster is indivisible during fallback; combining marks are not independently
assigned to another face. When no configured face covers a cluster, `TextShaper` falls back to the primary face's `.notdef` glyph (`glyphId == 0`) with `TextLayoutStatus::Success`; `TextLayoutStatus::MissingGlyph` remains an explicit status value validated through test fixtures.

Deterministic fixtures qualify the bundled Noto Latin and Korean faces, including
Latin kerning, ligatures, combining marks, precomposed Hangul, and decomposed Jamo.
Explicit right-to-left byte mapping is tested, but the bundled font set does not
establish complete Arabic, Indic, emoji, or arbitrary-script support. Loading another
font alone does not establish full Unicode bidirectional or line-breaking conformance,
arbitrary-script coverage, or native IME support.

## Diagnose a misplaced caret

A UTF-8 byte offset, an editable grapheme and a shaped glyph can each describe a different span. Start with the [edit model](../edit/README.md#check-a-selection-by-byte-offset), then compare the [shaped run](shaper.adhd) with the [layout clusters](layout_clusters.adhd). A ligature may draw several characters as one glyph. Use the line's hit-test result for pointer selection and validate the resulting boundary before updating the model.

If the caret is correct but the glyph image is missing, check [atlas coverage](../../../assets_font_atlas/README.md) and the selected font version. The [font and layout tests](../../../../tests/unit/ui/ui_text_font_and_layout_cases.adhd) separate these cases.

## Layout, measurement, and hit testing

`TextLayoutBuilder` consumes `ITextShaper` and publishes a move-only `TextLayout`.
`layout(request)` returns `Expected<TextLayout, TextLayoutStatus>` in `.adhd` (`Expected<TextLayout, TextLayoutStatus::Enum>` in generated C++). Check success
before consuming or moving the new layout; a failure carries its layout status and
does not modify an earlier caller-owned layout. The layout owns copied UTF-8 text, positioned glyphs, cluster records,
and line records in the builder's arena. Requests may select word or character
wrapping and leading, center, or trailing alignment. These layout options do not
provide an editing model, selection, or undo state.

All positions use logical units with a top-left origin. Glyph positions identify their
baseline origin plus shaping offsets. `measure()` reports maximum line advance and
total typographic height. It includes spaces and empty lines. `inkBounds()` reports the
union of actual shaped glyph bounds, including negative bearings and overhangs; it can
extend beyond advance measurement. A trailing newline creates an empty final line.
Empty text has one typographic line and no glyphs or ink.

Clusters map absolute UTF-8 `[byteBegin, byteEnd)` ranges to glyph spans and logical
leading/trailing caret edges. RTL cluster byte ends follow logical source order, even
though glyphs arrive in reversed visual order. `hitTest()` chooses the nearest edge
on the vertically selected line, includes space advances, and clamps outside the line.
Midpoint ties select a leading edge. `caretRect()` accepts available cluster or empty
line boundaries and returns a zero-width logical insertion rectangle; a painter or
OS adapter chooses the caret's visible/physical width. Offsets inside a ligature,
combining cluster, UTF-8 sequence, or CRLF separator are rejected.

These APIs expose shaped cluster edges. They do not implement UAX #29 grapheme-based
editing, intra-ligature caret positions, or complete visual selection/navigation.
`EditModel` supplies UAX #29 grapheme selections and navigation. Widget caret geometry adds interpolated stops within LTR ligatures and pointer/vertical navigation; paragraph layout support alone does not establish complete visual RTL editing. See [the edit contract](../edit/README.md) and [text-area geometry](../README.md#shared-multiline-edit-geometry).

## Glyph image selection and painting

Each installed `FontSource` may supply a matching `FontAtlas`. Installation verifies
the typed font identity, exact source SHA-256, face index, units per em, glyph count,
and complete original positioning-table bytes. It copies rendering records and compact SDF
images into a strong immutable `BakedFontAtlas` version. Missing or mismatched optional
atlases leave that same face available through native coverage.

At authoring time, `<stem>.nwb` and `<stem>.font` share one stem.
The readable metadata declares independent `font face` and `font_atlas atlas` assets
with bake settings, editable vertical layout metrics and all glyph mappings in source order;
`asset_bunch bunch = [face, atlas];` exports them
under `/face` and `/atlas`, and `atlas.font = face;` selects the typed source. The
`.font` contains original SFNT and compact images in a FON2 version 1 source envelope.
The readable document has no schema-version or hash fields. Each empty glyph records
only its required advance. Bitmap glyphs record group/channel, rectangle, left/top
plane origin and advance. The Font declaration has no fields. Cooking derives
face facts and image layouts from `.font`, glyph IDs from list order, drawable state
from bitmap presence, right/bottom plane bounds from bitmap size and bake scale,
and the fixed one-texel guard. It admits the mappings, validates source/image integrity, and copies
original positioning tables without rasterizing.
UI text receives the ordinary cooked Font/FON1 and FontAtlas/FTA1 assets.

The baker packs independent scalar SDF pages into one to four stored channels,
cropping each group to its guarded bounds without resampling. Each drawable shaped
glyph selects its actual face's group and channel; padded plane bounds combine with
HarfBuzz's baseline position and offsets. Neither atlas inspection advances nor
exported `kern`/GPOS/GDEF bytes are applied again after shaping.

SDF is selected when physical font size is within 0.75..1.5 times its bake ppem. The
shipped 32-ppem atlases therefore serve 24..48 physical pixels per em. Outside the
interval, native coverage uses the already selected shaping face. Zoom and DPI can
change the image source without changing logical layout. Below the interval, native
coverage also preserves the antialiased bottom row of small descenders.
Scalar SDF does not guarantee arbitrary magnification or recover details missing from its bake.
Use representative glyph captures across zoom and DPI when selecting another font's
bake settings or SDF scale interval.

Layouts retain their exact source font and baked image versions. Paint snapshots pin
immutable compact SDF pages after source asset release or font replacement. Warm SDF painting
and supported DPI changes reuse the same pages; native coverage maintains a separate
raster cache. Both image kinds are admitted atomically before quads are emitted.

## Visible glyph preparation

`TextLayout` keeps every source byte, line, cluster, position and caret edge, including
text outside the viewport. Layout and native glyph preparation run on the owning UI
thread. The layout also retains per-glyph shaping ink and separate copied
native coverage bounds when HarfBuzz extents may describe a different image. Ordinary
static TrueType outlines use conservative shaping bounds. Non-tricky CFF and fonts
with bitmap extent tables use transformed unscaled FreeType outline control
boxes when outline bounds are available, including native font/subfont matrices. Color
faces retain conservative candidates when reliable outline bounds are unavailable. These bounds do not replace shaping
ink, advance measurement or selection geometry. Tricky faces and unavailable bounds
remain conservative candidates when the glyph retains a valid native face. A glyph
with neither explicit coverage bounds nor a valid native face is invalid; painting
rejects it before raster preparation changes the coverage cache.

Painting reads `PaintBuilder::currentClip()` and validates candidates before atlas
preparation. Coverage bounds include scale rounding and the raster fringe; baked SDF
candidates use the complete padded plane rectangle. Only candidates prepare dynamic
atlas entries. The exact prepared bitmap rectangles then exclude hidden images before
one combined coverage/SDF page admission and ordered quad emission. Empty clips and
zero alpha prepare no glyphs or image bindings after normal parameter validation.

The text service clears and reuses owner-arena preparation buffers and reserves
prepared-glyph capacity for the layout glyph count before visibility filtering.

Hidden document glyphs consume atlas entries only when their conservative bounds intersect
the clip. A conservative candidate can still warm the coverage cache even when its final
bitmap is outside the clip. Cache limits apply cumulatively to glyphs encountered by
visible views; the cache does not evict entries within an atlas identity.

## Native coverage fallback

`TextService::paint()` reads the builder's saved display metrics. Without an active
transform, it rasterizes at `ceil(fontSize * max(pixelScaleX, pixelScaleY))`, with
hinting disabled. An active transform adjusts the raster scale within supported
pixel-size bounds and uses transformed bounds for visibility; a singular transform
emits no glyphs. Layout measurement stays in logical units. Raster bitmap bounds are converted back using
the actual raster scale, then their top-left edges are snapped to the physical pixel
grid before drawing. Shaping positions, caret geometry, and baked SDF quads remain
fractional. Shaped ink bounds and raster pixel bounds can differ by the bitmap's
integer fringe.

Glyph coverage is linear R8 with one mip and a transparent one-pixel packing border.
Color bitmaps use separate four-channel pages with the same border. FreeType's
premultiplied BGRA pixels are converted to straight RGBA before packing. For a
non-scalable color face, the rasterizer chooses an available bitmap strike and
adjusts glyph bounds for its scale. Color faces bypass baked SDF selection.
The cache key includes the exact CPU font version, glyph ID, and physical pixel size.
Each page belongs to one font revision and may contain several pixel sizes. Pixels and
coordinates are append-only within an atlas identity. A dirty page publishes a copied
immutable version after glyph preparation; warm paint calls reuse its exact version.
Old snapshots retain their earlier page bytes. Repacking or clearing uses a new atlas
identity. The GPU owner resolves/uploads exact page versions and retains them through
submission completion.

The service admits every glyph and page binding before emitting any label quads.
Capacity or raster failure leaves existing builder geometry and page bindings intact,
although successful cache preparation may remain available for a retry. Limits are
32 configured faces (`s_TextMaxFontSources`), 1 MiB per text request, 4096 cached glyph entries, and sixteen
512 x 512 atlas pages. Exceeding a limit returns failure. Input tint is linear straight
RGBA; the paint builder premultiplies vertices, and the glyph shader multiplies their
premultiplied color and alpha by sampled coverage.
Color glyphs use their sampled RGB and multiply their sampled alpha by the input
alpha before producing premultiplied output; input RGB does not tint them.

This example assumes the matching font/skin assets and typed identities are already
loaded:

```cpp
using namespace NWB;
using namespace NWB::Impl;

Core::Alloc::GlobalArena uiArena(Name("runtime/ui"));
Ui::TextService text(uiArena);
const Ui::FontSource fonts[]{
    { latinRef, latinFont, latinGeneration, latinAtlas },
    { koreanRef, koreanFont, koreanGeneration, koreanAtlas },
};
if(!text.setFonts(fonts))
    return false;

Ui::ShapeRequest request;
request.text = "Hello, custom UI";
auto label = text.layout(request);
if(!label)
    return false;

Ui::PaintBuilder paint(uiArena);
paint.begin({ 800.0f, 600.0f, 1.5f, 1.5f }, frameGeneration, skinGeneration, skinRef, skin);
paint.pushClip({ 20.0f, 20.0f, 300.0f, 100.0f });
if(!text.paint(paint, *label, { 24.0f, 24.0f }, { 1.0f, 1.0f, 1.0f, 1.0f }))
    return false;
if(!paint.popClip())
    return false;
Ui::DrawSnapshot snapshot = paint.freeze();
// The owner keeps uiArena alive until every submitted consumer of snapshot completes.
```

The [offline font-atlas contract](../../../../docs/font_atlas_plan.md) and
[font atlas asset guide](../../../assets_font_atlas/README.md) describe generation,
lossless payloads, positioning-table export, qualified scale, and GPU ownership.
`UiSubsystem` passes its configured `basicFonts` atlas stack to `UiLayerSystem::configureDefaults`.
`UiLayerSystem` loads each atlas and its paired `Font` from `FontAtlasPayload::font`.
The text service consumes already loaded CPU assets and owns no loader,
clipboard, or IME service.

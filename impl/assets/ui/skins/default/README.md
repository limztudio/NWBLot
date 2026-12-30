# Default UI skin

`atlas.nwb` is the `ui_skin` asset at `engine/ui/skins/default/atlas`. It names regions in one texture asset,
`engine/ui/skins/default/texture`, described by `texture.nwb` and its same-basename raw linear UASTC blocks in `texture.tex`.
Its typography role sets the default widget font size to 16 logical UI units; font glyph data stays in separate Font and FontAtlas assets.
The generator can recreate `source.png` artwork as straight-alpha sRGB color; that image is not checked in or required at runtime. The texture converter decodes source RGB to linear, generates the complete mip chain, writes its format/dimension/resolution/alpha descriptors to `.nwb`, and writes only UASTC blocks to `.tex`. Cooking validates those descriptors and packages the raw blocks.

Atlas rectangles use top-left pixel coordinates. The reference density is one artwork pixel per logical UI unit.
Panels and control backgrounds use six-pixel nine-slice borders, with separate content padding. Icons are sprites.
Each 24 x 24 region occupies a 32 x 32 tile with four transparent gutter pixels on every side. The UI paint shader samples the base mip via `sampleLevelUniform(..., 0.0f)`.

## Check the three files together

[`atlas.nwb`](atlas.nwb) sets `atlas_extent` to `[256, 256]` and selects the `widgets` contract. [`texture.nwb`](texture.nwb) describes a 2D LDR texture of the same dimensions with embedded alpha. The complete [mip chain](../../../../assets_texture/README.md#verify-the-raw-byte-count) occupies 87,408 bytes in `texture.tex`. The paint shader samples the base level, but the texture cooker validates the complete chain.

For a bad button edge, compare `button.normal` and `button.hover` in the atlas first. Then check the nine-slice borders and padding against [the widget's skin parts](../../../../ecs_ui/toolkit/widgets/README.md#skin-parts-and-separators).

## Regenerate the default skin

The utility owns `utilities/ui_skin/launch.py` and is discovered as `ui-skin` by the repository launcher.
Regenerate the artwork and atlas from the repository root:

```powershell
python -m launcher ui-skin
```

Regenerate the texture with the converter (which runs from `fin` in `dbg`/`opt`/`fin`, i.e. `__exec/<platform>/<arch>/<domain>/fin/tex_conv[.exe]`):

```powershell
python -m launcher tex-conv --build-only --arch arm64 --config dbg
python -m launcher ui-skin -- --tex-conv __exec/windows/arm64/full/fin/tex_conv.exe
```

See [the skin generator guide](../../../../../utilities/ui_skin/README.md) for generation and conversion options.

## Select a project skin

To make a replacement skin, author a texture with the existing `tex_conv` workflow and a `ui_skin` `.nwb` using
the same named regions. Set its typed texture reference, atlas extent, density, rectangles, draw modes, slice
insets, content padding, and minimum sizes. Skin metadata has no version or schema-revision field; use
`asset.toolkit_contract = "widgets";` to validate the required stock widget regions during cooking. Include both
texture and skin metadata in the cooked asset input roots.
Control behavior and font glyph atlases are independent of the skin artwork.

Keyed virtual lists use `list.background`, `list.row.normal`, `list.row.hover`, `list.row.selected`,
`list.row.disabled`, `scroll.track` and `scroll.thumb`. The background, normal/disabled rows and scroll parts
are semantic aliases of existing edit/button/panel tiles, so this adds no artwork or texture payload.
Hover and selected rows keep their authored list tiles; focus uses the independent `focus.overlay`.
The generator reproduces aliases from named source regions, including when the alternate skin remaps its UV tiles.

The single-line edit box uses the nine-slice `edit.normal`, `edit.focused` and `edit.disabled` regions, plus
the optional `focus.overlay`. A replacement skin can add `edit.hover`; an absent hover region falls back
to `edit.normal` for paint and padding, and to `editStyle.fallback` (`button.normal`, matching `edit.normal` metrics in the default skin) for minimum size. Padding and minimum size use the maximum across normal, hover, focused and disabled regions,
combined with `Builder::editStyle()` padding, so state changes do not move the text or alter layout. The default atlas supplies eight logical units of padding on
each edge; a 40-unit field fits the default 16-unit font, while content sizing includes the full line and padding.

Selection, caret and preedit underline are clipped geometry using edit-style colors rather than additional
font or skin atlas parts. The caret is one physical pixel wide after display scaling. Read-only fields retain
selection/copy behavior and use the ordinary/focused artwork; disabled fields use their separate region.
Application edit fields use this same skin with application-owned text models and borrowed OS services.

Font assets remain independent of the skin artwork. Each default font uses readable `.nwb` declarations
paired with a same-stem `.font` prepared source containing SFNT shaping data and compact lossless SDF images.
Cooking reconstructs separate Font and FontAtlas runtime assets. Replacing control artwork does not require
rebaking those font assets.

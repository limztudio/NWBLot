# CPU UI painting

`nwb_ui` provides `NWB::Impl::Ui::PaintBuilder` and `DrawSnapshot` through `paint.adhd` (generated C++ header `paint.adhd.h`).
In `.adhd` callers, mother-arena propagation supplies the owning arena automatically; C++ callers pass a `Core::Alloc::GlobalArena` (via the compiler-injected leading `::ArenaBase&`) that outlives the builder, every frozen snapshot,
and all consumers of those snapshots. Storage that crosses an asynchronous task boundary must have
an owning lifetime covering the complete task; use the UI owner's arena for that work.

Call `begin()` with display metrics, a frame generation, a skin generation, an already loaded and
validated `UiSkin`, and its matching typed `AssetRef<UiSkin>`. The builder caches copied region descriptors, refreshing them on first use or changes to the skin region version or count, and sets the atlas binding for the frame. `reserve()` accepts an expected quad count;
a complete nine-slice can emit nine quads.

Positions, dimensions, and clip rectangles use logical units with a top-left origin. The initial
clip is the logical display extent. `pushClip()` intersects its rectangle with the current clip;
every push must have a matching `popClip()` before `freeze()`. A pop at the initial clip returns
`false`. Ordinary axis-aligned quad emission trims geometry to the current clip and interpolates UVs to match.
Stroke geometry can extend beyond the clip; the GPU renderer applies each command's logical clip
as a scissor, using the display's pixel scales to convert positions and scissors to framebuffer pixels.

`PaintBuilder` also draws individual lines, line batches, and open or closed polylines. `PaintLineStyle` supplies thickness, cap and join styles, dash lengths and offset, and optional antialiasing. `pushTransform()`, `pushTranslate()`, `pushRotate()`, and `pushScale()` compose a 2D transform stack; balance each push with `popTransform()` before freezing. Transformed clip rectangles use their axis-aligned bounds. An overlay starts with its own transform scope, which must be balanced before `endOverlay()` restores the parent scope.

The builder also supports stroked rectangles; filled and stroked rounded rectangles, circles, and ellipses; arcs; filled convex polygons; quadratic and cubic Bézier curves; and four-corner rectangle gradients. These primitives use the current transform and rectangular clip. Arcs take start and sweep angles in radians.

This example belongs in the owning UI caller after loading `skin` and `skinRef`:

```cpp
#include <impl/ecs_ui/toolkit/paint.adhd.h>

using namespace NWB;
using namespace NWB::Impl;

Core::Alloc::GlobalArena uiArena(Name("runtime/ui"));
Ui::PaintBuilder paint(uiArena);
paint.begin({ 800.0f, 600.0f, 1.5f, 1.5f }, 1u, 1u, skinRef, skin);
paint.reserve(9u);
paint.pushClip({ 20.0f, 20.0f, 300.0f, 180.0f });
if(!paint.drawRegion(Name("panel.normal"), { 20.0f, 20.0f, 300.0f, 180.0f }))
    paint.fillRect({ 20.0f, 20.0f, 300.0f, 180.0f }, { 0.1f, 0.1f, 0.1f, 1.0f });
if(!paint.popClip())
    FOUNDATION_FATAL_ASSERT_MSG(false, FOUNDATION_TEXT("The panel clip must be present"));
Ui::DrawSnapshot snapshot = paint.freeze();
// Keep uiArena alive while snapshot or any submitted consumer remains alive.
```

`drawRegion()` resolves a semantic region name and its sprite/nine-slice mode. It returns `false`
when the region is missing so the caller can choose a fallback or report the missing skin part.
An existing region that is fully clipped produces no geometry and still returns `true`. Atlas UVs
use top-left pixel coordinates divided by the saved atlas extent.

Nine-slice corner sizes are the authored border pixels divided by `referenceDensity()`. Opposing
borders shrink in proportion when the destination is smaller than their combined logical size;
the center collapses on that axis. UV boundaries keep the authored source border coordinates.
The painter does not enforce the region's content padding or minimum size; layout owns those metrics.

Input `Color` values are linear RGB with finite straight alpha in `[0, 1]`. Emitted vertex RGB is
multiplied by alpha. Skin artwork is prepared offline as linear RGB and linear alpha coverage.
The typed texture asset supplies that prepared data; the skin shader combines texture coverage
and tint consistently with this premultiplied vertex contract.

`freeze()` moves the geometry, indices, ordered commands, display metrics, frame generation, and
skin binding into a move-only snapshot exposed through const views. Start a new frame with `begin()`
before painting again. Reusing the builder or changing the original skin cannot alter a frozen
snapshot. Only compatible adjacent draws merge. `freeze()` orders command ranges by layer and z-order and
preserves painter order for equal keys.

The saved `AssetRef<UiSkin>` and `AssetRef<Texture>` identify assets. They do not retain loaded asset
objects or resolved GPU resources. The explicit skin generation identifies the metadata revision;
the GPU layer retains the matching resolved texture revision, descriptors, and upload
storage until GPU completion.

The CPU toolkit also provides scoped stable IDs, retained declaration lifetimes (`state/`),
row/column/overlay/grid/absolute measure and arrange (`layout/`), committed-layout input routing, 2D directional focus, gamepad navigation, and cursor resolution (`input/`),
accessibility tree emission (`accessibility/`),
font shaping, wrapping, tab stops, and opt-in bidi (`text/`), owned Unicode edit state, styled preedit clauses, and commands (`edit/`), and the skinned controls declared by `Builder`, including windows, panels, popups/modal dialogs, scroll areas, collapsible headers, tab bars, splitters, labels, hyperlinks, rich text, separators, buttons, checkboxes, selectables, keyed lists, tree views, data tables, combos/searchable combos, edit boxes, numeric editors, spin boxes, text areas, menu bars, toolbars, status bars, context menus, tooltips, toast stacks, radio groups, sliders, progress bars, color pickers, drag sources/drop targets, plots, custom canvases, dock spaces, and images.
`nwb_ui_gpu` owns GPU uploads, resource retention,
and offscreen/multi-pass `RGBA16_FLOAT` effect rendering in `impl/ecs_ui/toolkit/gpu/`. `impl/ecs_ui/` connects the CPU UI to ECS and borrowed OS services,
`core/os/` owns windowing, clipboard/native selection, cursor, and accessibility services, `core/input/text/` owns text-input/IME services, `impl/assets_ui_skin/` owns skin validation/cooking,
and `impl/ecs_render/` owns final composition with the scene. The GPU module consumes frozen snapshots
without invoking callbacks or accessing live ECS data.

## Follow a control from declaration to pixels

| Stage | Owning code | What to inspect |
| --- | --- | --- |
| Declare the control | [Widgets](widgets/README.md) | Stable identity, application-owned state and the selected skin part |
| Measure and position | [Layout](layout/README.md) | Parent constraints, arranged box and inherited clip |
| Paint text or edit a value | [Text](text/README.md) and [editing](edit/README.md) | Glyph placements, byte offsets and the current selection |
| Freeze and draw | [Paint builder](paint.adhd) and [GPU layer](gpu/README.md) | Snapshot generation, draw order and retained texture resources |
| Deliver the next event | [Input router](input/README.md) and [ECS adapter](../README.md) | Committed hit targets, focus and capture ownership |

## Declarative controls

`Context` owns retained identity and input. `Builder` borrows that context, the paint builder,
text service and loaded skin; neither CPU type knows ECS, native windows or ImGui.
The CPU toolkit is split across `nwb_ui` (ID/state/layout/input/paint and shared text types, linking `nwb_ui_images`), `nwb_ui_widgets` (builder and control painting), `nwb_ui_edit`, and `nwb_ui_text` (while `nwb_ui_gpu` owns GPU uploads and offscreen rasterization).
The same UI arena outlives these objects, text/font pages and every frozen draw snapshot.

`Builder::setSkin()` applies the current skin's 17 linear RGBA palette roles and default logical font size. Authoring metadata has no version or revision field and requires complete palette and typography sections. The runtime codec accepts only internal binary payload version 3. Programmatic skins carry complete engine defaults from construction. The builder adopts a new skin default when its current font size is still the previous skin default, while an application-set `Builder::style().fontSize` value that differs from that default remains in effect. Spacing, region names, and other style metrics are unchanged. The ECS host binds its selected skin before calling the application each frame, so style overrides made inside that callback take precedence for its widget declarations.

`Builder::setTextShaping(scriptTag, language, direction)` selects an explicit ISO 15924 script, ASCII language, and `TextDirection` (`setTextDirection(...)` / `setTextBidiMode(...)` set direction and opt-in bidi independently) for stock widget text, including labels, edit boxes, text areas, list and combo rows, radio labels, window titles, tooltips, and text-area vertical navigation. It copies the language bytes, preserves the last valid policy across `reset()`, and defaults to `Latn/en`. Call it while the builder is balanced, before opening a panel, window, or popup; a policy change during a declaration scope is rejected so deferred text uses the same policy. `setTextShaping()` uses the supplied script and direction. In `TextBidiMode::Auto`, one base direction applies to the layout request. The first strong character outside a directional isolate selects it, with left-to-right as the default. Standalone `Label::setText(ShapeRequest)` retains its own explicit shaping policy. `Label::paint` takes a dedicated logical content rectangle: its top-left anchors the measured visual content, and glyph ink is intersected with that rectangle and the current parent clip. Resizing the region changes clipping without invalidating cached shaping. `Label::measure(text, display)` exposes the same visual extent used for placement. `TextLayout::measure()` retains logical advances and line metrics for carets; `TextService::measure(layout, display)` unions those metrics, shaped ink overhangs, and rendered coverage at the current display scale. Native coverage uses the rasterizer’s bitmap bearings and dimensions with the derived half-physical-pixel origin-snapping envelope; SDF coverage uses atlas samples, bilinear support, and the shader’s derivative threshold. It does not reserve the atlas’s transparent distance-field spread. Natural control sizes use the resulting width/height plus skin padding, and painting subtracts the measured minimum so negative bearings and combining marks remain inside that content rectangle. Stock controls likewise clip text to their padded content and icon reservations; backgrounds, focus decorations, and hit targets retain their full control bounds. Popup overlays establish their own clip before applying these local text regions.

`Builder::setSkin()` also requires a balanced builder. A change attempted inside a panel, window, popup, or deferred callback fails the frame before changing the selected skin or widget style; end-scope painting therefore uses the same atlas and style source as its declarations. Bind the same immutable skin version to `Builder::setSkin()` and `PaintBuilder::begin()` for the entire frame; replace it only at a frame boundary, not between panels in one paint snapshot. The ECS host coordinates both bindings.

A host begins a uniquely numbered frame and a generational `WidgetRoot`, then declares controls:

```cpp
if(ui.beginPanel("settings", { 18.0f, 18.0f, 320.0f, 220.0f })){
    if(!ui.label("caption", "Settings"))
        context.fail();
    if(ui.checkbox("enabled", "Enabled", enabled))
        SaveEnabledValue(enabled);
    Ui::WidgetOptions options;
    options.enabled = enabled;
    if(ui.button("apply", "Apply", options))
        ApplySettings();
    if(!ui.endPanel())
        context.fail();
}
```

Use keys representing model identity. Labels may change without changing keys. A root includes its
host lifetime generation; nested rows/columns add scopes. Duplicate keys in one scope or unbalanced
panels/scopes reject the build. Removed or hidden roots retire their retained identities/actions.
Recreating a widget with the same key gets a new declaration lifetime, so old input cannot activate it.
Checkbox values remain references to host model values; frozen paint contains their resulting appearance.

A context admits at most 4,096 widget declarations per frame. The state store reserves room for both
the prior frame and the candidate, so replacing IDs at capacity preserves surviving lifetimes and
keeps declaration pointers stable until frame retirement. Finishing a frame retires omitted declarations.
Abandoning an unfinished frame also retires declarations it did not reach, while preserving the lifetimes
it did touch and resetting input publication. This bounds retained state across repeated rejected builds.

Panel and control dimensions are logical units. Container dimensions use fixed, content or weighted
stretch policies; intrinsic dimensions come from measured visual text and skin metadata. Content sizing preserves the full measured text; a Fixed size intentionally overrides it and can clip, so text-sized rows and controls should use Content rather than a guessed pixel height. Button metrics take
maximum padding/minimum sizes across normal, hover, pressed and disabled regions to avoid state-dependent
layout movement. Checkbox metrics include the square and its label gap. State artwork falls back to the
normal region; the normal panel/button/checkbox parts are required. The stock widget skin contract requires the checkbox mark and focus overlay; custom low-level painters may choose their own region requirements.

A panel blocks pointer input through its empty area. The layout's ancestor clip intersects both painting
and hit testing. Enabled buttons and checkboxes participate in Tab/Shift+Tab navigation. The initial
Enter/Space press arms activation, and its matching release submits once; Escape cancels the arm before
release. Repeated key-downs do not submit. A disabled control cannot consume an
activation and leaves its panel as the pointer barrier. Captured primary input stays owned through release,
even when the target is removed; release outside the original visible target cancels activation.

`finishFrame()` prepares a hit-layout candidate but does not publish it. The host must freeze matching paint,
submit it, and call `commitFrame()` only for the exact generation consumed by final GPU output and accepted
by native presentation. Native presentation acceptance is a queueing boundary, not monitor scan-out proof.
Pending/rejected GPU work does not publish new hit geometry or rebuild model callbacks. Input is processed
against the last committed geometry, producing lifetime-stamped action values; actions are consumed once
when declaring the corresponding live/enabled control. These queues are bounded, as documented in `input/`.

Resize, scale changes and device invalidation reset input publication. The ECS adapter additionally validates
host-root lifetime before native input and frame builds. It connects edit-box declarations to borrowed OS
text-input and clipboard/selection services. Keyed lists and compound controls use these same accepted-layout and snapshot lifetimes.

## Windows and separators

`Builder::beginWindow(key, title, options, state)` (or `(key, title, state)`) opens one scoped window and returns whether its content is visible. Call `endWindow()` even when the window is collapsed; a failed begin marks the context failed. Do not nest windows/panels or retain a builder's open scope beyond the owning callback. `WindowState` is host-owned and must remain alive through that matching end. Frozen snapshots never reference it.

`WindowOptions` supplies the initial bounds, minimum size, optional first-use content sizing, layout direction, and independent movement/resize/collapse capabilities. Initialize only once, then keep the same model to preserve placement and collapse state across ordinary frames. Placement is constrained so the window's title stays reachable after viewport changes; cross-run persistence belongs to the application. Application windows are prepared and composed through the custom GPU layer.

The window domain separates initialization, constraint validation, move/resize deltas, and title-bar constraint helpers (`widgets/window_style.adhd`: `ResolveWindowTitleContentBounds`, while window style fields live on `WidgetStyle` in `widgets/style.adhd`) and geometry/measurement types (`widgets/window_geometry.adhd`: `WindowState`, `WindowOptions`, `WindowMetrics`, `WindowResizeEdge`, `MeasureWindow`, `ResolveVisibleWindowBounds`, `ResolveWindowContentBounds`, `ResolveWindowCollapseBounds`, `ResolveWindowCloseBounds`, `ResolveWindowResizeBounds`, `ResolveWindowResizeEdgeBounds`, `ResolveWindowResizeGripBars`) from builder declarations and paint/chrome targets (`widgets/builder_window_and_combo.adhd`, `widgets/control_visual_painter.adhd`, `widgets/hit_target_factory.adhd`). Title and resize gestures carry the exact committed reference geometry, so a pending candidate cannot shift the gesture's baseline. Coalesced updates retain a complete press/move/release sequence until the next declaration; each update is consumed once. Pointer loss cancels an active gesture, while an ordinary release keeps completed movement.

`separator(key, SeparatorOptions)` participates in layout and draws a named skin part. It supports horizontal/vertical directions, fixed/content/stretch length and skin-derived or explicit logical thickness. Required parts come from the selected atlas (`window.normal`, `window.title`, `window.collapse`, and separator names); missing required parts reject the candidate. An optional `window.resize` sprite can replace the default grip, which uses the selected atlas's white sprite. `windowMetrics()` is available only inside an open window for callers needing the actual chrome geometry.

Font shaping/rasterization belongs to the independently owned FreeType/HarfBuzz text service; clipboard, native selection and IME are borrowed OS services. The following sections describe compound controls and the shared input, model and geometry contracts they consume.

## Popups and modals

`Builder::beginPopup(key, PopupOptions, PopupState&)` declares a popup after other panel/window scopes have ended. It returns whether popup content is visible. Call `endPopup()` only when begin returns `true`; a closed popup opens no scope. Keep the application-owned `PopupState` alive through that matching end. The state is noncopyable/nonmovable and retains open state, prepared placement, an instance lifetime and an open generation. Call `open()` from a live trigger action and `close()` from a content action or application policy. A new opening has a new token, so pending actions from an earlier opening cannot choose content in the new one.

```cpp
// menuState.open() comes from the trigger inside an earlier, already ended panel.
Ui::PopupOptions options;
options.anchor = triggerRectangle;
options.size = { 220.0f, 160.0f };
if(ui.beginPopup("menu", options, menuState)){
    if(ui.button("first", "First choice")){
        selectedChoice = 1u;
        menuState.close();
    }
    if(!ui.endPopup())
        context.fail();
}
```

`PopupOptions` chooses Below/Above/Right/Left/Center placement in logical coordinates, a gap, desired size, modal mode, outside-click dismissal, Escape dismissal and autofocus. Anchored placement flips on its requested axis when the opposite side offers more room, clamps to the viewport, and shrinks dimensions that exceed the viewport. `placement()` exposes the newly prepared bounds, viewport and resolved side; input still uses the separately committed geometry. Oversized child content is clipped rather than automatically scrolled.

`popupStyle()` supplies the background, fallback, padding and linear backdrop color. The default background is `popup.normal`, with `panel.normal` as a fallback in the selected skin. Atlas padding and style padding combine by taking their maximum on each edge. A modal paints its viewport backdrop before its own background and children; the default is black with alpha 0.4. Label, button, checkbox, row/column and edit-box declarations reuse the existing domains inside a popup. Closing or reopening during the body fences later child actions and model loans, and suppresses the old opening's buffered Builder paint and targets. Direct low-level paint already emitted into the overlay is not rolled back. Popup scopes nest while preserving each parent layout and row/column container. Child layouts take no space from the parent, escape its clip, and restore its declaration and paint scopes at child end. Keep every child state, editor and source loan alive through the outermost popup end. Builder subtree painting waits until that outermost end; closing or reopening any ancestor suppresses the old subtree before deferred source callbacks.

The top blocking popup owns modal pointer input and traps Tab/Shift+Tab within eligible children. Nonblocking scopes permit routing to underlying controls. Automatic combo traversal can move focus out of the combo. Autofocus chooses its first eligible child only when the matching layout is accepted. Explicit close/dismissal restores saved focus at accepted publication only when the saved declaration remains eligible. Declaration/root retirement removes its ownership immediately and may restore an eligible lower target then. Outside/Escape policies control dismissal. Input held by the blocking popup stays consumed through release. A blocking popup consumes the outside press even when outside dismissal is disabled. Native focus loss closes popups and cancels restoration into an unfocused window. Context captures the router's focus-loss generation at frame preparation: delayed popup acceptance across a loss remains closed even if native focus has since returned. Focus gain alone does not restore a closing popup; a fresh opening may autofocus.

`PopupToken` combines widget identity, declaration lifetime, state instance and open generation. `Context` retains copied scopes and stamps popup targets/actions/capture with that token. Prepared scopes publish with the exact accepted paint/presentation generation, and a reopened/replaced state fences old scope actions. Popup state and child models are borrowed only during declaration; snapshots contain owned geometry and command layers.

`PaintBuilder::beginOverlay(layer)` and `endOverlay()` support up to 16 balanced nested low-level overlay scopes. Base commands use layer zero; a positive overlay layer uses the viewport clip and restores the exact prior clip and layer when ended. Freezing orders command ranges by layer and z-order, preserving painter order for equal keys and existing vertex/index/image ownership. Popup layers therefore render above later ordinary host roots. All layers rasterize into the same independent GPU UI texture; popup layering adds no per-popup GPU target or task.

Automatically sized virtualized rows, selectable rows, combo boxes, tooltips, context menus and nested popup layouts share these popup/input contracts. Native Windows captures and Linux target syntax checks have different qualification scope: syntax checks with Linux headers do not establish native Linux linking or compositor execution, and synthetic text events do not establish live IME behavior.

## Single-line edit boxes

`Builder::editBox(key, EditBoxOptions, EditModel&, EditBoxState&)` declares a selectable single-line editor. The application owns the persistent model and state in its UI arena. Keep both alive through the matching `endPanel()`, `endWindow()` or `endPopup()`. `EditBoxOptions` supplies fixed/content/stretch sizing, `enabled`, `readOnly`, `password`/`maskCodePoint`, `acceptTab`, and `placeholder`. `EditBoxResult` reports admission, committed-text or selection changes, submit/cancel intent, focus, blur/abandon, and native preedit caret visibility. Enter arms on press and reports submit intent on its matching release; Escape cancels a held submit. Escape cancels active preedit first while keeping the editor/popup open; a subsequent editor cancel asks the host to dismiss its accepted popup or releases ordinary editor focus. Restoring an application value after cancellation belongs to the application.

Construct the model and state once, then use them inside an existing panel/window callback:

```cpp
Ui::EditBoxOptions options;
options.height = { Ui::LayoutSizePolicy::Fixed, 40.0f };
const Ui::EditBoxResult result = ui.editBox("name", options, nameModel, nameState);
if(!result.valid)
    context.fail();
if(result.submitted)
    SaveName(nameModel.text());
```

`EditModel` stores UTF8 bytes and grapheme selections. Each instance has a stable lifetime generation; accepted external `setText()` calls also advance an external revision, even when the bytes are unchanged. This fences queued input after replacement or an explicit reset. `EditBoxState` stores scroll, blink state and the newly prepared placement. Its `placement` becomes available after the matching container end; the ECS adapter keeps a separate displayed copy and admits it for pointer/IME geometry only after the exact matching presentation is accepted.

The widget domain separates model/display snapshot preparation (`widgets/edit_box_snapshot_builder.adhd`), owned caret/line geometry (`widgets/edit_caret_geometry.adhd`, `widgets/edit_caret_stops.adhd`, `widgets/edit_caret_hit.adhd`, `widgets/edit_caret_layout.adhd`), styles, types, and `EditBoxState` (`widgets/edit_box_style.adhd`), arrangement and paint (`widgets/edit_box_viewport_placement.adhd` and `widgets/edit_box_visual_paint.adhd`), builder declarations (`widgets/builder_menus_and_edit_box.adhd`), the `IEditBoxHost` contract (`widgets/edit_box_state.adhd`), and `EditBoxView` (`widgets/edit_box.adhd`). `EditBoxView` owns copied display bytes, shaped text and retained font versions. It replaces the selected committed range with transient preedit for display, paints selection/caret/preedit underline, interpolates grapheme caret stops inside LTR ligatures, and scrolls horizontally to keep the caret visible. Ancestor, frame and content clips apply to paint and hit geometry. The default caret is one physical pixel wide; text, control dimensions and scroll remain logical units.

`Builder::editStyle()` supplies semantic edit background names, padding and text/selection/caret/preedit colors. Padding and minimum size take the maximum across normal, hover, focused and disabled regions and combine with style padding, keeping text and layout stable when state changes. The default skin provides `edit.normal`, `edit.focused`, `edit.disabled` and `focus.overlay`; absent hover artwork falls back to the normal region. A 40-logical-unit field accommodates the default 16-unit font and eight-unit top/bottom skin padding per edge (16 vertical units total). Fixed smaller fields deliberately clip their content.

`impl/ecs_ui/` installs `UiEditBoxHost` and borrows Frame-owned OS services. A toolkit-only caller may install its own `IEditBoxHost`; the CPU widget itself has no native API or ECS dependency. The adapter preserves native commit/key/selection event order, applies events only while the corresponding live model is lent, and retains copied events and snapshots rather than model pointers. Focus, declaration/model generations and external revisions fence late native/cut/paste mutation. Copy publication owns immutable selected bytes and may complete after later edits, focus transfer or widget removal. Frozen paint and GPU tasks own their data and never access edit models.

The editor supports click/drag selection, Shift extension, Tab/Shift+Tab focus, grapheme arrows and deletion, Home/End, Ctrl word navigation/deletion, Ctrl+A/C/X/V, Ctrl+Z/Y and Ctrl+Shift+Z. Read-only controls remain focusable/selectable and permit copy; disabled controls do not edit or take focus. Native preedit owns its editing keys and Enter until the IME completes or cancels it. Clipboard paste converts line breaks and tabs to spaces in single-line fields. Multiline fields keep tabs and normalize hard line breaks to LF. Paste validates the resulting byte limit before mutation, and cut deletes only after a successful OS write. Native primary-selection publication and middle-button paste use backend capabilities. Middle-button paste targets only the already focused control and replaces its current selection; it does not move focus or reposition the caret to the pointer.

Single-line caret geometry uses the configured left-to-right or right-to-left shaping direction. `Builder::textArea()` supplies the implemented multiline editor through the shared model, geometry and ordered navigation host (`TextAreaOptions` adds `wrapMode`, `tabStopSpaces`, `placeholder`, and `acceptTab`). `LabelOptions::wrapMode`, `RichTextOptions::wrap`, and opt-in `TextBidiMode` (`text/bidi.adhd`) support soft wrapping and bidirectional runs for display. Editable caret geometry uses one explicit shaping direction per line, with cursor movement in logical character order. Numeric controls, `integerSpinBox()`/`floatSpinBox()`, and multiline content/geometry are described below and in [the widgets guide](widgets/README.md); the complete [text-area contract](widgets/README.md#multiline-text-area) documents viewport and scrollbar behavior. Native preedit rendering and service borrowing are implemented; synthetic character/event tests do not establish live Korean IME or native Linux compositor qualification.

## Automatically sized virtualized lists

`Builder::virtualList(key, source, options, state)` (alongside the `(key, source, state)`, `IListRowHeightProvider`, and scoped `beginVirtualList()`/`beginVirtualListRow()` overloads) borrows an `IListDataSource` and persistent `ListState` through the matching scope end. The source provides stable keys, revisions, efficient index lookup and enabled-row search. `ListOptions` sets viewport sizing, `selectionMode` (`ListSelectionMode::{Single, Multiple, Extended}`), horizontal/vertical `ScrollbarPolicy`, `contentWidth`, wheel rows/columns, and navigation selection policy. When `IListRowHeightProvider` is omitted, the component owns uniform row sizing; `IListRowHeightProvider` supplies explicit per-row heights. The result separates selected-key changes from pointer/Enter/Space activation. Arrow/Page/Home/End navigation skips disabled rows and ensures the cursor is visible; wheel and scrollbar dragging preserve selection.

Uniform-height rows share a height derived from the active font, display-scale visual text bounds, resolved row padding and skin-state minima. Visible rows grow the cached maximum when taller content is encountered. The cache is scoped to the source generation/revision, font and shaping policy, row style/skin metrics, and DPI, so a changed sizing context remeasures instead of retaining an unrelated maximum. Bounded provisional visible intervals are shaped during preflight; a growing estimate can exclude initially measured rows from the final interval. Only final visible rows are painted and published as parts of one focusable host, and sizing does not scan the full dataset. Content-sized viewports preflight their natural provisional viewport before parent arrangement. Single-string list rows remain unwrapped unless composed inside `beginVirtualListRow()`: LF/CRLF line breaks affect height, while width clips text without invalidating the vertical metric cache. The state retains stable selected/cursor keys and double scroll offset; reorder/removal and source replacement reconcile those values without scanning the dataset. Source/state changes fence queued intentions, capture, focus and held navigation. Accepted targets carry copied tokens and press geometry, and frozen GPU work retains no source/model pointer. See [the widget contract](widgets/README.md#keyed-lists-and-scrolling) for source lifetime rules, bounds, skin roles and behavior details.

## Combo selection

`Builder::comboBox(key, source, options, state)` (or `(key, source, state)`) uses the same keyed source as `virtualList`. Keep source/state alive and unchanged through the enclosing panel/window end or outermost popup end. The component declares its field and internal popup/list identities, consumes input from the last accepted layout during declaration, and automatically paints the popup after arranging the containing scope. `ComboResult::committed` and `selectionChanged` are available immediately; the field text reflects that accepted selection in the same callback.

Arrow/Page/Home/End move the preview cursor among enabled rows. Wheel and thumb input scroll the list. Enter/Space or a row release commits; Escape/outside/native focus loss cancels. Selected keys remain stable through reorder, and openings ensure the committed row is visible without walking the full dataset. Omission/recreation, source replacement and explicit state changes retire previous input lifetimes. Skin appearance, exact loan/lifetime rules, popup Tab behavior and current composition limits are documented in [the combo contract](widgets/README.md#combo-boxes).

## Tooltips and context menus

Declare `tooltip(key, anchorKey, text, options, state)` (or `(key, anchorKey, text, state)`) or
`contextMenu(key, anchorKey, source, options, state)` (or `(key, anchorKey, source, state)`)
after its anchor control in the same panel/window/container. Stable keys identify the
attachment and anchor independently of their labels. Both attachments also work in plain and nested user popup scopes.

A tooltip measures owned text and starts a configurable delay when the accepted
anchor is hovered. Leaving, a held pointer button, capture, disabled state, native
focus loss, changed attachment/options or a higher popup resets that delay. Its
clamped/flipped overlay has no hit target or focus scope, so an editor can keep
receiving native text while help is visible. `TooltipStyle` resolves `tooltip.normal`
with an explicit `panel.normal` fallback in the selected skin.

A context menu opens on the matching release of an accepted secondary-button,
Menu or Shift+F10 press. The press copies anchor declaration, popup/control lifetimes
and client position; Escape cancels a held trigger. Secondary presses never activate
the primary control. Menu commands reuse stable-key
virtualized lists, enabled-row navigation, scrollbars and popup focus/dismissal.
`ContextMenuResult` reports opening/closing and the activated command key. Enter,
Space or a row click activates one enabled command on release and closes; Escape, outside
press and focus loss dismiss. Source revision changes retire old input and reset
preview/scroll; source replacement closes the menu. Disabled/hidden anchors cannot
open or retain it.

The application keeps list/combo/menu sources and their models alive and unchanged
through the enclosing `endPanel()`, `endWindow()` or `endPopup()`. Deferred painting
checks every source before final callback-free model epoch checks and releases all
loans together. A callback that changes another borrowed model rejects the candidate
and preserves the application change. Closing a plain popup suppresses its buffered
body and attached tooltip. Frozen GPU snapshots and accepted input targets retain
only owned geometry, text, resources, copied keys and lifetime tokens.

## Nested popup scope ownership

`BuilderScopeFrame` holds each independent layout, declaration list and borrowed control state. Ended child frames remain at stable arena-owned addresses through the outermost `endPopup()`. Builder checks every surviving family source before a final callback-free model and ancestor-lifetime pass, then releases all loans together. A source callback that changes an already painted parent, child or sibling rejects the candidate without rolling back the application change. Ancestor checks between callback boundaries stop later stale subtree work. Builder rejects reentrant declaration, scope reset, and configuration mutation from source/edit-host callbacks during control preparation or final emission. Rejection preserves borrowed storage until validation and loan release finish, and rejects the candidate frame.

`Context::registerPopupScope()` reserves a declaration-order layer, `activatePopupScope()` temporarily selects its exact registered parent chain, and `updatePopupScope()` finalizes arranged geometry without changing identity, parent or layer. Automatic combo/menu popups reserve during declaration and paint after their owner layout. The frame limit is eight registered popup scopes, including automatic children. `PopupScope::parent` copies the exact parent token; missing, later, malformed or changed parent lifetimes reject publication. Popup models close stale openings when a parent lifetime changes, while a deliberately fresh opening can bind to the new parent.

`Builder::input()` offers read-only accepted input observations. Router `popupCount()`, `topPopupToken()` and `popupScope(token)` expose accepted scopes (returning `Optional<const PopupScope>` and `Optional<const HitTarget>` from `findTarget(id)`); borrowed target/scope references must not be retained across publication, reset or declaration retirement. A blocking scope traps focus and input within its accepted popup chain. Child Escape/outside dismissal restores an eligible parent focus after accepted removal; ancestor retirement fences every descendant while retaining unrelated top-level chains and original held-release ownership.

## Numeric Builder editors

`Builder::integerEdit()` and `floatEdit()` borrow a typed numeric model and an `EditBoxState`, using `IntegerEditOptions`/`FloatEditOptions` for edit geometry, enabled/read-only policy and typed bounds. `NumericEditBoxResult` separates ordinary edit observations from committed/rejected/clamped/restored numeric outcomes. The component action sink runs before text snapshot preparation, so Submit, Blur, Cancel and Abandon apply in input order. A configured host must implement the required `editActions()` interface method and invoke the sink in input order. A Builder without an edit host can still prepare the current numeric state for painting.

The model and visual state remain lent through the enclosing panel/window or outermost popup end. Separate typed loan records validate both numeric epochs and draft text/selection/composition epochs around preparation, publication and the final callback-free family pass. Frozen paint and hit targets own their data. Application changes to a live loan reject that frame candidate while preserving the application change. Numeric controls use the existing skin's edit states and text/caret/selection colors.

Numeric and searchable-combo declaration loans also include the edit model's monotonic selection generation. A callback that changes and restores a caret, or accepts an identical selection, invalidates the earlier loan even when text and byte positions match again. The multiline content/command foundation uses the same model with canonical LF. Shared multiline geometry is described below; the Builder text-area control uses this model and geometry.

## Shared multiline edit geometry

`EditBoxView` snapshots either immutable edit mode. `EditCaretGeometry` owns the exact adopted layout/font versions, display grapheme boundaries, positioned committed/display stops and hard-line records. Layout adoption checks exact snapshot bytes, mode, contiguous hard-line and cluster coverage, UTF-8 boundaries, finite metrics and cluster order for the selected direction before replacing geometry. Failed adoption and queries preserve previously accepted data and caller outputs. The geometry exposes caret rectangles at native scalar offsets, line-aware committed pointer hits, preferred-column adjacent-line targets, and one selection/preedit range segment per hard line. Empty and trailing lines retain caret stops; selected LF bytes have a small trailing cap.

`EditBoxView::arrange()` takes a two-axis `Point` scroll, reveals the caret in both axes and top-aligns multiline content. The placement reports horizontal `scroll` and vertical `scrollY`; SingleLine content remains vertically centered. Painting clips per-line selection/preedit segments and text through the content clip. Callers derive range rectangles from `caretGeometry().rangeOnLine()` and the placement's `textOrigin`. The snapshot owns composition/display mapping and never retains its source model. Geometry retains no service or ECS pointer.

`Builder::editBox()` accepts only SingleLine models. The dedicated multiline Builder declaration uses the synchronously borrowed vertical-navigation host contract.

## Ordered vertical navigation host

`IEditBoxHost::editNavigated()` synchronously borrows a Multiline `EditModel`, caller-owned `EditNavigationState`, `IEditNavigationResolver` and ordered action sink. Every configured host must implement this required interface method explicitly. The resolver receives the current committed model at each vertical key's event position, a copied preferred-column snapshot and the content viewport height captured from accepted geometry. It returns a committed byte target and preferred X by value. Earlier copied commits have applied before resolution; later events remain queued. Active preedit owns these keys without calling the resolver. Read-only navigation remains available.

The ECS host checks model identity, text/external/selection/composition epochs and values, navigation identity/epoch/value, Context failure and host reentry before applying a returned grapheme target. Failed resolution rejects the candidate and preserves application mutations. Accepted vertical moves retain their preferred X across shorter lines. Accepted pointer, horizontal and text-edit intents reset it, including identical selection intents; Copy and unchanged Submit preserve it. Pending, failed and cancelled clipboard transfers preserve it until an accepted Cut/Paste completion. Blur, Cancel, Abandon and focus regain reset at their ordered event positions. Rebinding, policy changes, omission and native focus loss retire earlier input and reset state only when it is next lent.

Published geometry owns line records and caret stops, so native caret conversion and pointer selection use the accepted two-axis placement after the temporary View is gone. Candidate geometry cannot replace displayed hit geometry before frame acceptance. Entry and event storage retain copied identities and values, with no application model, navigation-state, resolver or sink pointer. The public Builder text-area declaration uses this host foundation.

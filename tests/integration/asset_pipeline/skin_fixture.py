from __future__ import annotations

import json
import pathlib
import shutil

from asset_pipeline.dependencies import LIT_ASSETS, LIT_IMPL, write_metadata
from asset_pipeline.skin_package_evidence import ATLAS_EXTENT

TEXTURE_IDENTITY = "engine/ui/texture"
LIT_ATLAS_NWB = "atlas.nwb"
LIT_UI = "ui"
LIT_TEXTURE_NWB = "texture.nwb"
LIT_TEXTURE_TEX = "texture.tex"


def write_skin(path: pathlib.Path, texture: str, extent: tuple[int, int] = ATLAS_EXTENT) -> None:
    roles = ("text.normal", "text.disabled", "text.tooltip", "edit.background", "edit.selection", "edit.inactive_selection", "edit.caret", "edit.preedit", "scrollbar.track", "scrollbar.thumb",
        "scrollbar.disabled", "popup.backdrop", "control.hover_tint", "control.pressed_tint", "control.disabled_tint", "progress.track_tint", "progress.fill_tint",)
    colors = [{"name": role, "rgba": [1.0, 1.0, 1.0, 1.0]} for role in roles]
    write_metadata(path, ("ui_skin asset;\n" f'asset.texture = "{texture}";\n' f"asset.atlas_extent = [{extent[0]}, {extent[1]}];\n" "asset.reference_density = 1.0;\n" 'asset.regions = [{"name": "panel.normal", "rect": [0, 0, 24, 24]}];\n'
        f"asset.colors = {json.dumps(colors)};\n" 'asset.typography = {"default_font_size": 16.0};\n'))


def copy_texture(repo: pathlib.Path, path: pathlib.Path) -> pathlib.Path:
    shipped = repo / LIT_IMPL / LIT_ASSETS / LIT_UI / "skins" / "default"
    path.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(shipped / LIT_TEXTURE_NWB, path)
    sidecar = path.parent / LIT_TEXTURE_TEX
    shutil.copyfile(shipped / LIT_TEXTURE_TEX, sidecar)
    return sidecar

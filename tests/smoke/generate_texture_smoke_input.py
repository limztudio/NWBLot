#!/usr/bin/env python3

import argparse
from pathlib import Path
import sys
from typing import Tuple


sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "common"))

from png_fixture import write_png_rows  # noqa: E402

LIT_MAIN = "__main__"

PROJECT_NWB = b"""project asset;

asset.start_scene = "project/scenes/main";
asset.window_title = "NWB Texture Smoke";
asset.window_size = [1280, 900];
asset.hdr10 = 0;
asset.swap_chain_readback = 1;
"""

SCENE_NWB = b"""scene asset;

texture_smoke texture_sub;
texture_sub.groundPlaneMesh = "project/meshes/shadow_plane";
texture_sub.texturedSphereMesh = "project/meshes/caustic_sphere";
texture_sub.whiteGroundMaterial = "project/smoke/texture/materials/white_ground";
texture_sub.patternMaterial = "project/smoke/texture/materials/pattern";

asset.subsystems = [
    "renderer",
    "mesh",
    "deferred",
    "bvh",
    "shadow",
    "gi",
    "reflection",
    "transparent",
    "refractive",
    texture_sub
];
"""


def texture_pixel(x: int, y: int) -> Tuple[int, int, int, int]:
    palette = ((244, 42, 42), (244, 42, 42), (244, 42, 42), (244, 42, 42), (240, 84, 42), (240, 84, 42), (52, 218, 104), (56, 112, 246),)
    tile_size = 8
    if x % tile_size == 0 or y % tile_size == 0:
        return (22, 24, 30, 255)

    color = palette[((x // tile_size) + 2 * (y // tile_size)) % len(palette)]
    highlight = 16 if ((x + y) & 4) else 0
    return tuple(min(channel + highlight, 255) for channel in color) + (255,)


def write_texture_png(path: Path) -> None:
    width = 64
    height = 64
    rows = bytearray()
    for y in range(height):
        rows.append(0)
        for x in range(width):
            rows.extend(texture_pixel(x, y))

    path.parent.mkdir(parents=True, exist_ok=True)
    write_png_rows(path, width, height, 6, rows, compression_level=9)
    asset_root = path.parent.parent
    (asset_root / "project.nwb").write_bytes(PROJECT_NWB)
    scene_path = asset_root / "scenes" / "main.nwb"
    scene_path.parent.mkdir(parents=True, exist_ok=True)
    scene_path.write_bytes(SCENE_NWB)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    write_texture_png(args.output)
    return 0


if __name__ == LIT_MAIN:
    raise SystemExit(main())

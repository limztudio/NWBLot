#!/usr/bin/env python3

import argparse
import json
import shutil
import struct
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
sys.path.insert(0, str(HERE.parents[1] / "common"))

from asset_pipeline.artifacts import read_artifacts
from asset_pipeline.commands import run_command
from png_fixture import write_png_rows

TRIANGLE = "0 0 0\n1 0 0\n0 1 0\n"
POINTS = TRIANGLE + "0 0 1\n"
NODES = "1 0 0 0\n2 1 0 0\n3 0 1 0\n4 0 0 1\n"
UTF8 = "utf-8"


def make_sources(raw: Path) -> None:
    raw.mkdir()
    shutil.copyfile(HERE / "assets/wedge_hard_edge.fbx", raw / "shape.fbx")
    (raw / "slots.mtl").write_text("newmtl wood\nnewmtl steel\n", encoding=UTF8)
    (raw / "shape.OBJ").write_text(
        "mtllib slots.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\n"
        "g selected\nusemtl steel\nf 1 2 3\ng other\nusemtl wood\nf 1 3 4\nf 1 4 2\nf 2 4 3\n", encoding=UTF8)
    (raw / "shape.ply").write_text(
        "ply\nformat ascii 1.0\nelement vertex 3\nproperty float x\nproperty float y\nproperty float z\n"
        "element face 1\nproperty list uchar int vertex_indices\nend_header\n" + TRIANGLE + "3 0 1 2\n", encoding=UTF8)
    (raw / "shape.stl").write_text(
        "solid base\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex 1 0 0\nvertex 0 1 0\nendloop\nendfacet\nendsolid base\n", encoding=UTF8)
    positions = struct.pack("<9f", 0, 0, 0, 1, 0, 0, 0, 1, 0)
    gltf = {
        "asset": {"version": "2.0"},
        "buffers": [{"byteLength": len(positions)}],
        "bufferViews": [{"buffer": 0, "byteLength": len(positions)}],
        "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}],
        "nodes": [{"mesh": 0}],
        "scenes": [{"nodes": [0]}],
        "scene": 0,
    }
    header = json.dumps(gltf).encode(UTF8)
    header += b" " * (-len(header) % 4)
    chunks = struct.pack("<I4s", len(header), b"JSON") + header + struct.pack("<I4s", len(positions), b"BIN\0") + positions
    (raw / "shape.glb").write_bytes(struct.pack("<4sII", b"glTF", 2, 12 + len(chunks)) + chunks)
    gltf["buffers"][0]["uri"] = "vertices.bin"
    (raw / "vertices.bin").write_bytes(positions)
    (raw / "shape.gltf").write_text(json.dumps(gltf), encoding=UTF8)

    (raw / "shape.tet").write_text("4\n1\n" + POINTS + "4 0 1 2 3\n", encoding=UTF8)
    (raw / "shape.node").write_text("4 3 0 0\n" + NODES, encoding=UTF8)
    (raw / "shape.ele").write_text("1 4 0\n1 1 2 3 4\n", encoding=UTF8)
    (raw / "shape.mesh").write_text(
        "MeshVersionFormatted 2\nDimension 3\nVertices\n4\n" + POINTS.replace("\n", " 0\n") + "Tetrahedra\n1\n1 2 3 4 0\nEnd\n", encoding=UTF8)
    (raw / "shape.msh").write_text(
        "$MeshFormat\n2.2 0 8\n$EndMeshFormat\n$Nodes\n4\n" + NODES + "$EndNodes\n$Elements\n1\n1 4 0 1 2 3 4\n$EndElements\n", encoding=UTF8)
    (raw / "shape.vtk").write_text(
        "# vtk DataFile Version 4.2\ntet\nASCII\nDATASET UNSTRUCTURED_GRID\nPOINTS 4 float\n" + POINTS + "CELLS 1 5\n4 0 1 2 3\nCELL_TYPES 1\n10\n", encoding=UTF8)
    (raw / "shape.vtu").write_text(
        '<VTKFile type="UnstructuredGrid" byte_order="LittleEndian"><UnstructuredGrid><Piece NumberOfPoints="4" NumberOfCells="1">'
        '<Points><DataArray type="Float32" NumberOfComponents="3" format="ascii">' + POINTS + '</DataArray></Points>'
        '<Cells><DataArray type="Int32" Name="connectivity" format="ascii">0 1 2 3</DataArray>'
        '<DataArray type="Int32" Name="offsets" format="ascii">4</DataArray>'
        '<DataArray type="UInt8" Name="types" format="ascii">10</DataArray></Cells></Piece></UnstructuredGrid></VTKFile>', encoding=UTF8)
    heights = bytes([0, 127, 255, 0, 0, 255])
    (raw / "shape.r8").write_bytes(heights)
    rows = bytearray()
    for index, height in enumerate(heights):
        if index % 3 == 0:
            rows.append(0)
        rows.extend((255, height, 0))
    write_png_rows(raw / "shape.png", 3, 2, 2, rows)
    (raw / "mask.r8").write_bytes(bytes([255, 0]))
    (raw / "shape.raw").write_bytes(struct.pack(">4f", 1, 2, float("nan"), 4))


def verify(mesh: Path, builder: Path, root: Path) -> None:
    raw = root / "raw inputs"
    assets = root / "project/assets"
    output = root / "cooked"
    make_sources(raw)

    def convert(extension: str, *options: str, name: str = "") -> Path:
        destination = assets / ((name or extension.lower()) + ".nwb")
        run_command([str(mesh), str(raw / ("shape." + extension)), "--yes", "-o", str(destination), *options], root)
        contents = destination.read_bytes()
        if b"\r\n" not in contents or b"\n" in contents.replace(b"\r\n", b""):
            raise AssertionError(f"expected CRLF output in {destination}")
        return destination

    def cook(*paths: Path, failure: bool = False) -> str:
        return run_command([str(builder), "--repo-root", str(root), "--asset-root", str(assets), "--configuration", "tests",
                            "--output", str(output), "--input", *map(str, paths)], root, failure=failure)

    surface = convert("OBJ", "--mesh", "selected", "--scale", "2", "--flip-winding")
    original = surface.read_bytes()
    conflict = run_command([str(mesh), str(raw / "shape.OBJ"), "--yes", "-o", str(surface)], root, failure=True)
    if "--force" not in conflict or surface.read_bytes() != original:
        raise AssertionError("an existing output must be preserved with clear overwrite guidance")
    convert("OBJ", "--flip-winding", name="closed")
    convert("fbx", "--asset-type", "collision_mesh", "--preserve-space")
    convert("fbx", "--asset-type", "mesh", name="render")
    run_command([str(mesh), str(raw / "shape.fbx"), "--yes", "-o", str(root / "bunch.nwb")], root)
    for extension in ("OBJ", "gltf", "glb", "stl", "ply"):
        mode = "smooth" if extension == "OBJ" else "regenerate"
        convert(extension, "--asset-type", "mesh", "--normal-mode", mode, name=extension.lower() + "_render")
    for extension in ("gltf", "glb", "stl", "ply", "tet", "node", "ele", "mesh", "msh", "vtk", "vtu"):
        convert(extension)
    mask = str(raw / "mask.r8")
    terrain = convert("r8", "--cols", "3", "--rows", "2", "--hole-mask", mask, name="terrain")
    image = convert("png", "--heightmap-channel", "g", "--hole-mask", mask)
    if image.read_bytes() != terrain.read_bytes():
        raise AssertionError("the Basis image reader must preserve the selected channel and cell mask")

    floating = convert("raw", "--raw-format", "f32", "--raw-big-endian", "--cols", "2", "--rows", "2", name="floating")
    if '"nan"' not in floating.read_text(encoding=UTF8):
        raise AssertionError("floating-point heightfields must preserve missing samples")

    check = assets / "check.nwb"
    for declaration, field, source in (
        ("collision_mesh", "source_mesh", "shape.OBJ"),
        ("physics_soft_body", "source_tet_mesh", "shape.node"),
        ("heightfield", "source_heightmap", "shape.r8"),
    ):
        check.write_text(f'{declaration} asset; asset.{field} = "../../raw inputs/{source}";', encoding=UTF8)
        diagnostic = cook(check, failure=True)
        if "nwb_mesh" not in diagnostic or field not in diagnostic:
            raise AssertionError(f"missing conversion guidance for {field}\n{diagnostic}")

    shutil.rmtree(raw)
    for name, declaration, fields in (
        ("hull", "convex_hull", ""),
        ("compound", "compound_hull", "asset.vhacd_voxel_resolution = 8; asset.vhacd_max_hulls = 4;"),
        ("field", "physics_sdf", "asset.dim_x = 8; asset.dim_y = 8; asset.dim_z = 8;"),
        ("cloth", "physics_soft_body", 'asset.mesh_mode = "cloth";'),
        ("cage", "physics_soft_body", 'asset.mesh_mode = "tet_cage"; asset.tet_cell_size = 0.2;'),
        ("fracture", "physics_fracture", ""),
    ):
        (assets / f"{name}.nwb").write_text(f'{declaration} asset; asset.source_mesh = "closed.nwb"; {fields}', encoding=UTF8)
    (assets / "bunch_shape.nwb").write_text('collision_mesh asset; asset.source_mesh = "../../bunch.nwb"; asset.source_submesh = "mesh";', encoding=UTF8)
    (assets / "render_shape.nwb").write_text('collision_mesh asset; asset.source_mesh = "render.nwb"; asset.source_submesh = "asset";', encoding=UTF8)
    (assets / "soft.nwb").write_text('physics_soft_body asset; asset.source_tet_mesh = "tet.nwb"; asset.source_scale = [-1,1,1];', encoding=UTF8)
    (assets / "hills.nwb").write_text('heightfield asset; asset.source_heightmap = "terrain.nwb"; asset.scale = [1,2,1];', encoding=UTF8)
    materials = 'asset.materials = [{"friction": 0.8}, {"friction": 0.2}];'
    check.write_text('collision_mesh asset; asset.source_mesh = "obj.nwb"; asset.source_scale = [-1,1,1]; ' + materials, encoding=UTF8)
    files = sorted(assets.glob("*.nwb"))
    cook(*files)
    if len(read_artifacts(output)) != len(files):
        raise AssertionError("each converted or referencing asset should yield one cooked payload")

    cook(check)
    referenced = read_artifacts(output)
    surface.write_text("collision_mesh asset; asset.vertices = [[0,0,0],[5,0,0],[0,1,0]]; asset.indices = [0,1,2];", encoding=UTF8)
    cook(check)
    if read_artifacts(output) == referenced:
        raise AssertionError("changing the converted .nwb must invalidate its collider's cache entry")

    check.write_text("collision_mesh asset; asset.vertices = [[0,0,0],[-2,0,0],[0,2,0]]; asset.indices = [0,1,2]; "
                     "asset.triangle_material_indices = [1]; " + materials, encoding=UTF8)
    cook(check)
    if read_artifacts(output) != referenced:
        raise AssertionError("converted geometry differs from inline vertices, mirrored winding or material slots")


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--nwb-mesh", required=True, type=Path)
    parser.add_argument("--asset-builder", required=True, type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="nwb_mesh_") as directory:
        verify(args.nwb_mesh.resolve(), args.asset_builder.resolve(), Path(directory).resolve())


if __name__ == "__main__":
    main()

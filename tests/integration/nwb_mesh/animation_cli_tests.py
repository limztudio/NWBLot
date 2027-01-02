#!/usr/bin/env python3

import argparse
import base64
import json
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from asset_pipeline.artifacts import read_artifacts
from asset_pipeline.commands import run_command

UTF8 = "utf-8"


def make_gltf_with_morph_and_anim(path: Path) -> None:
    chunks = bytearray()
    views = []
    accessors = []

    def add_buffer(data: bytes, component_type: int, acc_type: str, count: int) -> int:
        while len(chunks) % 4 != 0:
            chunks.append(0)
        offset = len(chunks)
        chunks.extend(data)
        view_idx = len(views)
        views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(data)})
        acc_idx = len(accessors)
        accessors.append({
            "bufferView": view_idx,
            "componentType": component_type,
            "count": count,
            "type": acc_type,
        })
        return acc_idx

    pos_acc = add_buffer(struct.pack("<9f", 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 0.0), 5126, "VEC3", 3)
    norm_acc = add_buffer(struct.pack("<9f", 0.0, 0.0, 1.0, 0.0, 0.0, 1.0, 0.0, 0.0, 1.0), 5126, "VEC3", 3)
    idx_acc = add_buffer(struct.pack("<3H", 0, 1, 2), 5123, "SCALAR", 3)
    joints_acc = add_buffer(struct.pack("<12B", 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0), 5121, "VEC4", 3)
    weights_acc = add_buffer(struct.pack("<12f", 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0), 5126, "VEC4", 3)
    morph_pos_acc = add_buffer(struct.pack("<9f", 0.0, 0.0, 0.0, 0.25, 0.0, 0.0, 0.0, 0.5, 0.0), 5126, "VEC3", 3)
    morph_norm_acc = add_buffer(struct.pack("<9f", 0.0, 0.0, 0.0, 0.1, 0.0, 0.0, 0.0, 0.0, 0.0), 5126, "VEC3", 3)
    ibm_acc = add_buffer(struct.pack("<32f",
        1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0,
        1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, -1.0, 0.0, 0.0, 1.0,
    ), 5126, "MAT4", 2)

    times_acc = add_buffer(struct.pack("<2f", 0.0, 1.0), 5126, "SCALAR", 2)
    trans_acc = add_buffer(struct.pack("<6f", 0.0, 0.0, 0.0, 0.0, 0.0, 2.0), 5126, "VEC3", 2)
    rot_acc = add_buffer(struct.pack("<8f", 0.0, 0.0, 0.0, 1.0, 0.0, 0.70710677, 0.0, 0.70710677), 5126, "VEC4", 2)
    scale_cubic_acc = add_buffer(struct.pack("<18f",
        0.0, 0.0, 0.0, 1.0, 1.0, 1.0, 0.0, 0.0, 0.0,
        0.0, 0.0, 0.0, 2.0, 2.0, 2.0, 0.0, 0.0, 0.0,
    ), 5126, "VEC3", 6)
    morph_w_acc = add_buffer(struct.pack("<2f", 0.0, 1.0), 5126, "SCALAR", 2)

    bin_bytes = bytes(chunks)
    doc = {
        "asset": {"version": "2.0"},
        "buffers": [{"byteLength": len(bin_bytes), "uri": "data:application/octet-stream;base64," + base64.b64encode(bin_bytes).decode("ascii")}],
        "bufferViews": views,
        "accessors": accessors,
        "meshes": [{
            "name": "MorphMesh",
            "extras": {"targetNames": ["smile"]},
            "primitives": [{
                "attributes": {
                    "POSITION": pos_acc,
                    "NORMAL": norm_acc,
                    "JOINTS_0": joints_acc,
                    "WEIGHTS_0": weights_acc,
                },
                "indices": idx_acc,
                "targets": [{"POSITION": morph_pos_acc, "NORMAL": morph_norm_acc}],
            }],
        }],
        "skins": [{"joints": [0, 1], "inverseBindMatrices": ibm_acc}],
        "nodes": [
            {"name": "Root", "children": [1]},
            {"name": "Tip", "translation": [1.0, 0.0, 0.0]},
            {"name": "Body", "mesh": 0, "skin": 0},
        ],
        "animations": [{
            "name": "Walk",
            "samplers": [
                {"input": times_acc, "output": trans_acc, "interpolation": "LINEAR"},
                {"input": times_acc, "output": rot_acc, "interpolation": "STEP"},
                {"input": times_acc, "output": scale_cubic_acc, "interpolation": "CUBICSPLINE"},
                {"input": times_acc, "output": morph_w_acc, "interpolation": "LINEAR"},
            ],
            "channels": [
                {"sampler": 0, "target": {"node": 0, "path": "translation"}},
                {"sampler": 1, "target": {"node": 1, "path": "rotation"}},
                {"sampler": 2, "target": {"node": 1, "path": "scale"}},
                {"sampler": 3, "target": {"node": 2, "path": "weights"}},
            ],
        }],
        "scenes": [{"nodes": [0, 2]}],
        "scene": 0,
    }
    path.write_text(json.dumps(doc), encoding=UTF8)


def make_ascii_fbx(path: Path) -> None:
    text = """FBXHeaderExtension:  {
    FBXHeaderVersion: 1003
    FBXVersion: 7400
}
GlobalSettings:  {
    Version: 1000
    Properties70:  {
        P: "UnitScaleFactor", "double", "Number", "",1
    }
}
Objects:  {
    NodeAttribute: 100, "NodeAttribute::Root", "LimbNode" {
        TypeFlags: "Skeleton"
    }
    Model: 200, "Model::Root", "LimbNode" {
        Version: 232
        Properties70:  {
            P: "Lcl Translation", "Lcl Translation", "", "A",0,0,0
        }
    }
    Geometry: 300, "Geometry::Face", "Mesh" {
        Vertices: *9 {
            a: 0,0,0,1,0,0,0,1,0
        }
        PolygonVertexIndex: *3 {
            a: 0,1,-3
        }
        LayerElementNormal: 0 {
            Version: 101
            MappingInformationType: "ByPolygonVertex"
            ReferenceInformationType: "Direct"
            Normals: *9 {
                a: 0,0,1,0,0,1,0,0,1
            }
        }
        Layer: 0 {
            Version: 100
            LayerElement:  {
                Type: "LayerElementNormal"
                TypedIndex: 0
            }
        }
    }
    Model: 400, "Model::Face", "Mesh" {
        Version: 232
    }
    Deformer: 500, "Deformer::FaceBlend", "BlendShape" {
        Version: 100
    }
    Deformer: 501, "SubDeformer::Smile", "BlendShapeChannel" {
        Version: 100
        DeformPercent: 0
        FullWeights: *1 {
            a: 100
        }
    }
    Geometry: 502, "Geometry::Smile", "Shape" {
        Version: 100
        Indexes: *1 {
            a: 1
        }
        Vertices: *3 {
            a: 0.5,0,0
        }
        Normals: *3 {
            a: 0,0,0
        }
    }
    AnimationStack: 600, "AnimStack::Idle", "" {
        Properties70:  {
            P: "LocalStart", "KTime", "Time", "",0
            P: "LocalStop", "KTime", "Time", "",46186158000
        }
    }
    AnimationLayer: 601, "AnimLayer::BaseLayer", "" {
    }
    AnimationCurveNode: 610, "AnimCurveNode::T", "" {
        Properties70:  {
            P: "d|X", "Number", "", "A",0
            P: "d|Y", "Number", "", "A",0
            P: "d|Z", "Number", "", "A",0
        }
    }
    AnimationCurve: 611, "AnimCurve::TX", "" {
        Default: 0
        KeyVer: 4008
        KeyTime: *2 {
            a: 0,46186158000
        }
        KeyValueFloat: *2 {
            a: 0,2
        }
        KeyAttrFlags: *1 {
            a: 24840
        }
        KeyAttrDataFloat: *4 {
            a: 0,0,0,0
        }
        KeyAttrRefCount: *1 {
            a: 2
        }
    }
    AnimationCurveNode: 620, "AnimCurveNode::DeformPercent", "" {
        Properties70:  {
            P: "DeformPercent", "Number", "", "A",0
        }
    }
    AnimationCurve: 621, "AnimCurve::W", "" {
        Default: 0
        KeyVer: 4008
        KeyTime: *2 {
            a: 0,46186158000
        }
        KeyValueFloat: *2 {
            a: 0,100
        }
        KeyAttrFlags: *1 {
            a: 24840
        }
        KeyAttrDataFloat: *4 {
            a: 0,0,0,0
        }
        KeyAttrRefCount: *1 {
            a: 2
        }
    }
}
Connections:  {
    C: "OO",100,200
    C: "OO",200,0
    C: "OO",300,400
    C: "OO",400,0
    C: "OO",500,300
    C: "OO",501,500
    C: "OO",502,501
    C: "OO",601,600
    C: "OO",610,601
    C: "OP",610,200,"Lcl Translation"
    C: "OP",611,610,"d|X"
    C: "OO",620,601
    C: "OP",620,501,"DeformPercent"
    C: "OP",621,620,"DeformPercent"
}
"""
    path.write_text(text, encoding=UTF8)


def assert_crlf(path: Path) -> None:
    data = path.read_bytes()
    if b"\r\n" not in data or b"\n" in data.replace(b"\r\n", b""):
        raise AssertionError(f"expected CRLF line endings in {path}")


def verify(mesh_exe: Path, builder_exe: Path, deps_exe: Path, repo_root: Path, root: Path) -> None:
    raw = root / "raw"
    assets = root / "project/assets"
    built = root / "built"
    raw.mkdir(parents=True)
    assets.mkdir(parents=True)

    gltf_path = raw / "character.gltf"
    fbx_path = raw / "face.fbx"
    make_gltf_with_morph_and_anim(gltf_path)
    make_ascii_fbx(fbx_path)

    listed_gltf = run_command([str(mesh_exe), str(gltf_path), "--list-animations"], root)
    if "Walk" not in listed_gltf:
        raise AssertionError(f"expected Walk in glTF animation list:\n{listed_gltf}")

    gltf_mesh = assets / "gltf_morph.nwb"
    run_command([str(mesh_exe), str(gltf_path), "--asset-type", "mesh", "--yes", "-o", str(gltf_mesh)], root)
    assert_crlf(gltf_mesh)
    if "morph_targets" not in gltf_mesh.read_text(encoding=UTF8) or "smile" not in gltf_mesh.read_text(encoding=UTF8):
        raise AssertionError("expected morph_targets with 'smile' in converted glTF mesh")

    gltf_anim = assets / "walk.nwb"
    run_command([str(mesh_exe), str(gltf_path), "--asset-type", "animation", "--clip", "Walk", "--loop", "--root-motion-joint", "Root", "--root-motion-mode", "xz_translation", "--yes", "-o", str(gltf_anim)], root)
    assert_crlf(gltf_anim)
    walk_text = gltf_anim.read_text(encoding=UTF8)
    for token in ("animation asset;", "joint_tracks", "morph_tracks", "smile", "cubic_spline", "step", "xz_translation"):
        if token not in walk_text:
            raise AssertionError(f"missing '{token}' in converted glTF animation:\n{walk_text}")

    fbx_bunch = assets / "face_bunch.nwb"
    run_command([str(mesh_exe), str(fbx_path), "--asset-type", "bunch", "--include-animations", "--yes", "-o", str(fbx_bunch)], root)
    assert_crlf(fbx_bunch)
    if "animation " not in fbx_bunch.read_text(encoding=UTF8):
        raise AssertionError("expected animation asset inside FBX bunch output")

    listed_fbx = run_command([str(mesh_exe), str(fbx_path), "--list-animations"], root)
    if "Idle" not in listed_fbx:
        raise AssertionError(f"expected Idle in FBX animation list:\n{listed_fbx}")

    fbx_mesh = assets / "fbx_morph.nwb"
    run_command([str(mesh_exe), str(fbx_path), "--asset-type", "mesh", "--yes", "-o", str(fbx_mesh)], root)
    assert_crlf(fbx_mesh)
    if "morph_targets" not in fbx_mesh.read_text(encoding=UTF8) or "Smile" not in fbx_mesh.read_text(encoding=UTF8):
        raise AssertionError("expected morph_targets with 'Smile' in converted FBX mesh")

    fbx_anim = assets / "idle.nwb"
    run_command([str(mesh_exe), str(fbx_path), "--asset-type", "animation", "--clip", "Idle", "--yes", "-o", str(fbx_anim)], root)
    assert_crlf(fbx_anim)
    idle_text = fbx_anim.read_text(encoding=UTF8)
    if "animation asset;" not in idle_text or "Root" not in idle_text or "Smile" not in idle_text:
        raise AssertionError(f"unexpected FBX animation output:\n{idle_text}")

    mask_path = assets / "upper_mask.nwb"
    mask_path.write_text(
        'animation_mask asset;\n'
        'asset.default_joint_weight = 0.0;\n'
        'asset.include_branches = [{"root": "Tip", "weight": 1.0}];\n',
        encoding=UTF8,
    )

    graph_path = assets / "locomotion.nwb"
    graph_path.write_text(
        'animation_graph asset;\n'
        'asset.parameters = [{"name": "speed", "type": "float", "default": 0.0}];\n'
        'asset.layers = [{\n'
        '    "name": "base",\n'
        '    "mask": "project/upper_mask",\n'
        '    "entry_state": "walk",\n'
        '    "states": [{"name": "walk", "root": {"type": "clip", "clip": "project/walk"}}]\n'
        '}];\n',
        encoding=UTF8,
    )

    actor_path = assets / "actor.nwb"
    actor_path.write_text(
        'entity asset;\n'
        'animator_component anim;\n'
        'anim.graph = "project/locomotion";\n'
        'asset.components = [anim];\n',
        encoding=UTF8,
    )

    scene_path = assets / "stage.nwb"
    scene_path.write_text(
        'scene asset;\n'
        'asset.subsystems = ["animation"];\n'
        'asset.entities = ["project/actor"];\n',
        encoding=UTF8,
    )

    project_path = assets / "project.nwb"
    project_path.write_text(
        'project asset;\n'
        'asset.start_scene = "project/stage";\n',
        encoding=UTF8,
    )

    listing = root / "graph_deps.list"
    run_command([
        str(deps_exe),
        "--repo-root", str(repo_root),
        "--asset-root", str(assets),
        "--subsystem-root", str(repo_root / "impl" / "subsystems"),
        "--output", str(listing),
    ], root)
    dep_paths = {Path(line).resolve() for line in listing.read_text(encoding=UTF8).splitlines() if line.strip()}
    for required in (project_path, scene_path, actor_path, graph_path, gltf_anim, mask_path):
        if required.resolve() not in dep_paths:
            raise AssertionError(f"expected {required} in dependency closure, got {dep_paths}")

    cook_inputs = [gltf_mesh, gltf_anim, fbx_mesh, fbx_anim, mask_path, graph_path]
    run_command([
        str(builder_exe),
        "--repo-root", str(root),
        "--asset-root", str(assets),
        "--configuration", "tests",
        "--output", str(built),
        "--input", *map(str, cook_inputs),
    ], root)
    artifacts = read_artifacts(built)
    if len(artifacts) != len(cook_inputs):
        raise AssertionError(f"expected {len(cook_inputs)} cooked artifacts, got {len(artifacts)}")

    # Regression: staggered glTF channel start times must shift by shared animation minStartTime.
    stagger_path = raw / "stagger.gltf"
    chunks = bytearray()
    views = []
    accessors = []

    def add_acc(data: bytes, comp_type: int, acc_type: str, count: int) -> int:
        while len(chunks) % 4 != 0:
            chunks.append(0)
        offset = len(chunks)
        chunks.extend(data)
        view_idx = len(views)
        views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(data)})
        acc_idx = len(accessors)
        accessors.append({"bufferView": view_idx, "componentType": comp_type, "count": count, "type": acc_type})
        return acc_idx

    s_t0 = add_acc(struct.pack("<2f", 1.0, 2.0), 5126, "SCALAR", 2)
    s_t1 = add_acc(struct.pack("<2f", 1.5, 2.5), 5126, "SCALAR", 2)
    s_v0 = add_acc(struct.pack("<6f", 0.0, 0.0, 0.0, 1.0, 0.0, 0.0), 5126, "VEC3", 2)
    s_v1 = add_acc(struct.pack("<6f", 0.0, 0.0, 0.0, 0.0, 1.0, 0.0), 5126, "VEC3", 2)
    s_pos_unused = add_acc(struct.pack("<9f", 5.0, 5.0, 5.0, 6.0, 5.0, 5.0, 5.0, 6.0, 5.0), 5126, "VEC3", 3)
    s_pos_sel = add_acc(struct.pack("<9f", 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 0.0), 5126, "VEC3", 3)
    s_morph_sel = add_acc(struct.pack("<9f", 0.0, 0.0, 0.0, 0.4, 0.0, 0.0, 0.0, 0.0, 0.0), 5126, "VEC3", 3)
    s_bin = bytes(chunks)
    stagger_doc = {
        "asset": {"version": "2.0"},
        "buffers": [{"byteLength": len(s_bin), "uri": "data:application/octet-stream;base64," + base64.b64encode(s_bin).decode("ascii")}],
        "bufferViews": views,
        "accessors": accessors,
        "meshes": [
            {"name": "Unused", "primitives": [{"attributes": {"POSITION": s_pos_unused}}]},
            {"name": "Selected", "extras": {"targetNames": ["puff"]}, "primitives": [{"attributes": {"POSITION": s_pos_sel}, "targets": [{"POSITION": s_morph_sel}]}]},
        ],
        "nodes": [
            {"name": "UnusedNode", "mesh": 0},
            {"name": "SelectedNode", "mesh": 1},
        ],
        "animations": [{
            "name": "Stagger",
            "samplers": [
                {"input": s_t0, "output": s_v0, "interpolation": "LINEAR"},
                {"input": s_t1, "output": s_v1, "interpolation": "LINEAR"},
            ],
            "channels": [
                {"sampler": 0, "target": {"node": 0, "path": "translation"}},
                {"sampler": 1, "target": {"node": 1, "path": "translation"}},
            ],
        }],
        "scenes": [{"nodes": [0, 1]}],
        "scene": 0,
    }
    stagger_path.write_text(json.dumps(stagger_doc), encoding=UTF8)
    stagger_anim = assets / "stagger.nwb"
    run_command([str(mesh_exe), str(stagger_path), "--asset-type", "animation", "--clip", "Stagger", "--yes", "-o", str(stagger_anim)], root)
    stagger_text = stagger_anim.read_text(encoding=UTF8)
    if '"times": [0, 1]' not in stagger_text or '"times": [0.5, 1.5]' not in stagger_text:
        raise AssertionError(f"expected shared minStartTime shift in stagger animation:\n{stagger_text}")

    # Regression: glTF --mesh selection with morph targets must compact and remap morph vertex indices.
    selected_mesh = assets / "selected_morph.nwb"
    run_command([str(mesh_exe), str(stagger_path), "--asset-type", "mesh", "--mesh", "SelectedNode", "--yes", "-o", str(selected_mesh)], root)
    selected_text = selected_mesh.read_text(encoding=UTF8)
    if "morph_targets" not in selected_text or "puff" not in selected_text or "0.4" not in selected_text:
        raise AssertionError(f"expected remapped morph target 'puff' after compaction:\n{selected_text}")
    run_command([
        str(builder_exe),
        "--repo-root", str(root),
        "--asset-root", str(assets),
        "--configuration", "tests",
        "--output", str(built),
        "--input", str(selected_mesh),
    ], root)

    # Regression: skinned + morph --refresh-nwb must preserve skin alignment and reject mismatched skin counts.
    skinned_morph_nwb = assets / "skinned_morph_refresh.nwb"
    skinned_morph_nwb.write_text(
        'mesh asset;\n'
        'asset.positions = [[0, 0, 0], [1, 0, 0], [0, 1, 0]];\n'
        'asset.normals = [[0, 0, 1], [0, 0, 1], [0, 0, 1]];\n'
        'asset.tangents = [[1, 0, 0, 1]];\n'
        'asset.uv0 = [[0, 0]];\n'
        'asset.colors = [[1, 1, 1, 1]];\n'
        'asset.vertex_refs = [[0, 0, 0, 0, 0], [1, 1, 0, 0, 0], [2, 2, 0, 0, 0]];\n'
        'asset.indices = [[0, 1, 2]];\n'
        'asset.morph_targets = [{"name": "smile", "position_deltas": [[1, 0.25, 0, 0]]}];\n'
        'skin rig;\n'
        'rig.mesh = asset;\n'
        'rig.influences = [\n'
        '    {"joints": [0, 0, 0, 0], "weights": [1, 0, 0, 0]},\n'
        '    {"joints": [0, 0, 0, 0], "weights": [1, 0, 0, 0]},\n'
        '    {"joints": [0, 0, 0, 0], "weights": [1, 0, 0, 0]}\n'
        '];\n',
        encoding=UTF8,
    )
    run_command([str(mesh_exe), str(skinned_morph_nwb), "--refresh-nwb", "--yes", "--force"], root)

    bad_skinned_morph_nwb = assets / "bad_skinned_morph_refresh.nwb"
    bad_skinned_morph_nwb.write_text(
        'mesh asset;\n'
        'asset.positions = [[0, 0, 0], [1, 0, 0], [0, 1, 0]];\n'
        'asset.normals = [[0, 0, 1], [0, 0, 1], [0, 0, 1]];\n'
        'asset.tangents = [[1, 0, 0, 1]];\n'
        'asset.uv0 = [[0, 0]];\n'
        'asset.colors = [[1, 1, 1, 1]];\n'
        'asset.vertex_refs = [[0, 0, 0, 0, 0], [1, 1, 0, 0, 0], [2, 2, 0, 0, 0]];\n'
        'asset.indices = [[0, 1, 2]];\n'
        'asset.morph_targets = [{"name": "smile", "position_deltas": [[1, 0.25, 0, 0]]}];\n'
        'skin rig;\n'
        'rig.mesh = asset;\n'
        'rig.influences = [{"joints": [0, 0, 0, 0], "weights": [1, 0, 0, 0]}];\n',
        encoding=UTF8,
    )
    run_command([str(mesh_exe), str(bad_skinned_morph_nwb), "--refresh-nwb", "--yes", "--force"], root, failure=True)

    # Regression: FBX --include-animations with invalid --clip, --sample-rate 0, and substring --clip must fail with CLI11 ValidationError (105).
    run_expect_validation_error([str(mesh_exe), str(fbx_path), "--asset-type", "bunch", "--include-animations", "--clip", "MissingStack", "--yes", "-o", str(assets / "bad_bunch.nwb")], root, "No matching animation stacks found in FBX.")
    run_expect_validation_error([str(mesh_exe), str(fbx_path), "--asset-type", "animation", "--clip", "Idle", "--sample-rate", "0", "--yes", "-o", str(assets / "bad_rate.nwb")], root, "Sample rate must be a positive finite number.")
    run_expect_validation_error([str(mesh_exe), str(fbx_path), "--asset-type", "animation", "--clip", "Idl", "--yes", "-o", str(assets / "bad_substr.nwb")], root, "No matching animation stacks found in FBX.")


def run_expect_validation_error(command: list[str], working_directory: Path, expected_substring: str) -> str:
    result = subprocess.run(command, cwd=working_directory, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding=UTF8, errors="replace", timeout=30.0, check=False)
    if result.returncode != 105:
        raise AssertionError(f"command returned {result.returncode}, expected CLI11 ValidationError (105): {command}; output tail:\n{result.stdout[-4000:]}")
    if expected_substring not in result.stdout:
        raise AssertionError(f"expected {expected_substring!r} in output for {command}; output tail:\n{result.stdout[-4000:]}")
    return result.stdout


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--nwb-mesh", required=True, type=Path)
    parser.add_argument("--asset-builder", required=True, type=Path)
    parser.add_argument("--dependency-computer", required=True, type=Path)
    parser.add_argument("--repo-root", required=True, type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="nwb_anim_") as directory:
        verify(args.nwb_mesh.resolve(), args.asset_builder.resolve(), args.dependency_computer.resolve(), args.repo_root.resolve(), Path(directory).resolve())


if __name__ == "__main__":
    main()

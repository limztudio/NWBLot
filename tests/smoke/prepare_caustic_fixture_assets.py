#!/usr/bin/env python3
"""Prepare the private skinning catalog with a closed glass-body variant."""

import argparse
import ast
import hashlib
import math
import struct
from collections import defaultdict
from pathlib import Path

from scenes.vec3 import cross, sub

COMMON_PRELOAD_ASSETS = [
    "project/characters/body/model",
    "project/characters/caustic_closed_body/model",
    "project/characters/skinned_caustic_prism/model",
    "project/meshes/cube_hard_edges",
    "project/meshes/shadow_plane",
    "project/smoke/skinning_culling_benchmark/materials/solid",
    "project/smoke/transparent_multi/materials/ground",
    "project/smoke/transparent_multi/materials/shared",
]

BASE_RENDER_SUBSYSTEMS = [
    '"renderer"',
    '"mesh"',
    '"deferred"',
    '"bvh"',
    '"shadow"',
    '"gi"',
    '"reflection"',
    '"skinning"',
    '"transparent"',
    '"refractive"',
]


def make_project_nwb(scene_name, window_title, swap_chain_readback=0, async_compute=1):
    lines = [
        "project asset;",
        "",
        f'asset.start_scene = "project/scenes/{scene_name}";',
        f'asset.window_title = "{window_title}";',
        "asset.window_size = [1280, 900];",
        "asset.hdr10 = 0;",
    ]
    if swap_chain_readback:
        lines.append("asset.swap_chain_readback = 1;")
    if not async_compute:
        lines.append("asset.async_compute = 0;")
    return ("\r\n".join(lines) + "\r\n").encode("utf-8")


def make_scene_nwb(subsystems, preamble="", sub_var="smoke_sub", preload_assets=COMMON_PRELOAD_ASSETS):
    subs = ",\r\n".join(f'    {item}' for item in subsystems)
    parts = ["scene asset;", ""]
    if preamble:
        parts.append(preamble)
    if preload_assets:
        preload_lines = ",\r\n".join(f'    "{item}"' for item in preload_assets)
        parts.append(f"{sub_var}.preloadAssets = [\r\n{preload_lines}\r\n];")
    parts.append("")
    parts.append("asset.subsystems = [\r\n" + subs + "\r\n];")
    text = "\r\n".join(parts) + "\r\n"
    return text.encode("utf-8")


def generated_project_and_scene_files():
    specs = [
        ("skinning_culling_benchmark", "NWB Skinning Culling Benchmark", 0, 1, BASE_RENDER_SUBSYSTEMS + ["smoke_sub"], "skinning_culling_benchmark smoke_sub;", "smoke_sub"),
        ("skinned_caustic", "NWB Skinned Caustic Smoke", 1, 1, BASE_RENDER_SUBSYSTEMS + ['"csg"', "smoke_sub"], "skinned_caustic smoke_sub;", "smoke_sub"),
        ("stress_test", "NWB Stress Test Smoke", 0, 1, BASE_RENDER_SUBSYSTEMS + ['"csg"', "stress_sub"], "stress_test stress_sub;", "stress_sub"),
        (
            "hardware_shadow_boundary_healthy",
            "NWB Hardware Shadow Boundary Benchmark",
            0,
            1,
            BASE_RENDER_SUBSYSTEMS + ["stress_sub"],
            "stress_test stress_sub;\r\nstress_sub.hardwareShadowBoundaryBenchmark = 1;",
            "stress_sub",
        ),
        (
            "async_shadow_m4_sync",
            "NWB Async Shadow M4 Benchmark",
            0,
            0,
            BASE_RENDER_SUBSYSTEMS + ["stress_sub"],
            "stress_test stress_sub;\r\nstress_sub.asyncShadowM4Benchmark = 1;\r\nstress_sub.asyncComputeRequested = 0;",
            "stress_sub",
        ),
        (
            "async_shadow_m4_async",
            "NWB Async Shadow M4 Benchmark",
            0,
            1,
            BASE_RENDER_SUBSYSTEMS + ["stress_sub"],
            "stress_test stress_sub;\r\nstress_sub.asyncShadowM4Benchmark = 1;",
            "stress_sub",
        ),
        ("flicker_test", "NWB Flicker Test", 0, 1, BASE_RENDER_SUBSYSTEMS + ["smoke_sub"], "flicker_test smoke_sub;", "smoke_sub"),
        ("soft_shadow_test", "NWB Soft Shadow Test", 0, 1, BASE_RENDER_SUBSYSTEMS + ["smoke_sub"], "soft_shadow_test smoke_sub;", "smoke_sub"),
        ("gi_test", "NWB GI Test", 1, 1, BASE_RENDER_SUBSYSTEMS + ['"csg"', "smoke_sub"], "gi_test smoke_sub;", "smoke_sub"),
    ]
    files = {}
    for name, title, readback, async_compute, subsystems, preamble, sub_var in specs:
        files[f"projects/{name}.nwb"] = make_project_nwb(name, title, swap_chain_readback=readback, async_compute=async_compute)
        files[f"scenes/{name}.nwb"] = make_scene_nwb(subsystems, preamble=preamble, sub_var=sub_var)
    return files


def read_array(text, key):
    start = text.index(key + " = [") + len(key + " = ")
    depth = 0
    for end in range(start, len(text)):
        if text[end] == "[":
            depth += 1
        elif text[end] == "]":
            depth -= 1
            if depth == 0:
                return start, end + 1, ast.literal_eval(text[start:end + 1])
    raise ValueError(f"unterminated source array: {key}")


def select_closed_triangles(positions, references, indices):
    positions = [tuple(struct.unpack("f", struct.pack("f", value))[0] for value in row) for row in positions]
    if any(len(row) != 3 or not all(math.isfinite(value) for value in row) for row in positions):
        raise ValueError("source positions must be finite three-component vectors")
    triangles = []
    for row in indices:
        if len(row) != 3 or any(not isinstance(index, int) or index < 0 or index >= len(references) for index in row):
            raise ValueError("source triangle references are invalid")
        triangle = tuple(references[index][0] for index in row)
        if any(not isinstance(index, int) or index < 0 or index >= len(positions) for index in triangle):
            raise ValueError("source position references are invalid")
        triangles.append(triangle)

    parents = list(range(len(triangles)))

    def find(index):
        while parents[index] != index:
            parents[index] = parents[parents[index]]
            index = parents[index]
        return index

    edges = defaultdict(list)
    degenerate = set()
    for index, triangle in enumerate(triangles):
        a, b, c = (positions[vertex] for vertex in triangle)
        if len(set(triangle)) != 3 or cross(sub(b, a), sub(c, a)) == (0.0, 0.0, 0.0):
            degenerate.add(index)
        for first, second in zip(triangle, triangle[1:] + triangle[:1]):
            edges[min(first, second), max(first, second)].append((index, first < second))
    for entries in edges.values():
        root = find(entries[0][0])
        for index, _ in entries:
            parents[find(index)] = root

    components = defaultdict(list)
    for index in range(len(triangles)):
        components[find(index)].append(index)
    invalid = {find(index) for index in degenerate}
    for entries in edges.values():
        if len(entries) != 2 or entries[0][1] == entries[1][1]:
            invalid.update(find(index) for index, _ in entries)

    retained = set()
    closed_components = 0
    for root, rows in components.items():
        if root in invalid:
            continue
        origin = positions[triangles[rows[0]][0]]
        volumes = []
        for index in rows:
            a, b, c = (sub(positions[vertex], origin) for vertex in triangles[index])
            normal = cross(b, c)
            volumes.append(sum(value * direction for value, direction in zip(a, normal)))
        volume = math.fsum(volumes)
        if not math.isfinite(volume) or volume <= 0.0:
            raise ValueError("closed source component must have finite positive signed volume")
        retained.update(rows)
        closed_components += 1
    if not retained:
        raise ValueError("source contains no outward closed components")
    return [row for index, row in enumerate(indices) if index in retained], closed_components


def write_generated_root(output_root, contents):
    output = output_root.resolve()
    if output == Path(output.anchor):
        raise ValueError("output root must not be a filesystem root")
    output.mkdir(parents=True, exist_ok=True)
    for path in sorted(output.rglob("*"), reverse=True):
        if path.is_symlink():
            raise ValueError(f"private output must not contain symbolic links: {path}")
        if path.is_file() and path.relative_to(output).as_posix() not in contents:
            path.unlink()
    for relative, payload in contents.items():
        path = output / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(payload)
    mismatched = [
        relative for relative, payload in contents.items()
        if hashlib.sha256((output / relative).read_bytes()).digest() != hashlib.sha256(payload).digest()
    ]
    if mismatched:
        raise ValueError("private output payload verification failed: " + ", ".join(mismatched))
    return len(contents)


def prepare_caustic_assets(source_root, output_root):
    source = source_root.resolve()
    output = output_root.resolve()
    if output.is_relative_to(source) or source.is_relative_to(output):
        raise ValueError("output root must be separate from the authored source root")
    body = source / "characters/body.nwb"
    payload = body.read_bytes()
    text = payload.decode("utf-8")
    _, _, positions = read_array(text, "mesh.positions")
    _, _, references = read_array(text, "mesh.vertex_refs")
    start, end, indices = read_array(text, "mesh.indices")
    selected, components = select_closed_triangles(positions, references, indices)
    newline = "\r\n" if "\r\n" in text else "\n"
    replacement = "[" + newline + "".join(
        "    [" + ", ".join(str(value) for value in row) + "]," + newline for row in selected
    ) + "]"
    variant = (text[:start] + replacement + text[end:]).encode("utf-8")
    contents = {"characters/caustic_closed_body.nwb": variant}
    contents.update(generated_project_and_scene_files())
    count = write_generated_root(output, contents)
    if body.read_bytes() != payload:
        raise ValueError("authored body changed while preparing the private catalog")
    return count, len(indices), len(selected), components


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--source-root", type=Path, required=True)
    parser.add_argument("--output-root", type=Path, required=True)
    args = parser.parse_args(argv)
    try:
        count, original, retained, components = prepare_caustic_assets(args.source_root, args.output_root)
    except (OSError, ValueError, IndexError, TypeError, SyntaxError, OverflowError) as error:
        parser.error(str(error))
    print(f"Prepared {count} fixture assets; closed glass body retains {retained}/{original} triangles in {components} components")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

#!/usr/bin/env python3
"""Regenerate deterministic, closed meshes for the refraction smoke gallery.

The torus has its normal axis along +Z: tilt it nearly edge-on about Y to expose
both lobes to a camera looking along +Z. The two sphere shells are disconnected
components of ONE mesh and must be drawn by ONE renderer to exercise same-instance
re-entry. The prism has an equilateral XZ cross-section extruded along Y; oblique
placement stresses exit normals and may produce total internal reflection.

Run without arguments to write assets, or with --check to validate that checked-in
assets exactly match the generator. Only the Python standard library is required.
"""

from __future__ import annotations

import argparse
import math
from pathlib import Path

from scenes.mesh import (
    LIT_LINE_FEED,
    Mesh,
    serialize,
    validate,
)
from scenes.vec3 import Vec3, add, mul

LIT_MAIN = "__main__"
LIT_UTF_8 = "utf-8"
LIT_STORE_TRUE = "store_true"
ROOT = Path(__file__).resolve().parent / "assets" / "meshes"


def torus() -> Mesh:
    mesh = Mesh()
    major_segments, minor_segments = 40, 16
    major_radius, minor_radius = 0.85, 0.32
    for major in range(major_segments):
        theta = math.tau * major / major_segments
        for minor in range(minor_segments):
            phi = math.tau * minor / minor_segments
            radial = major_radius + minor_radius * math.cos(phi)
            mesh.smooth_vertex((radial * math.cos(theta), radial * math.sin(theta), minor_radius * math.sin(phi)), (math.cos(phi) * math.cos(theta), math.cos(phi) * math.sin(theta), math.sin(phi)), (-math.sin(theta), math.cos(theta), 0.0),
                (major / major_segments, minor / minor_segments),)
    for major in range(major_segments):
        for minor in range(minor_segments):
            a = major * minor_segments + minor
            b = ((major + 1) % major_segments) * minor_segments + minor
            c = major * minor_segments + (minor + 1) % minor_segments
            d = ((major + 1) % major_segments) * minor_segments + (minor + 1) % minor_segments
            mesh.triangle(a, b, c)
            mesh.triangle(b, d, c)
    return mesh


def append_sphere(mesh: Mesh, center: Vec3, radius: float) -> None:
    longitude_segments, latitude_segments = 20, 12
    top = mesh.smooth_vertex(add(center, (0.0, radius, 0.0)), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0), (0.5, 0.0))
    rings = []
    for latitude in range(1, latitude_segments):
        phi = math.pi * latitude / latitude_segments
        ring = []
        for longitude in range(longitude_segments):
            theta = math.tau * longitude / longitude_segments
            normal = (math.sin(phi) * math.cos(theta), math.cos(phi), math.sin(phi) * math.sin(theta))
            ring.append(mesh.smooth_vertex(add(center, mul(normal, radius)), normal, (-math.sin(theta), 0.0, math.cos(theta)), (longitude / longitude_segments, latitude / latitude_segments),))
        rings.append(ring)
    bottom = mesh.smooth_vertex(add(center, (0.0, -radius, 0.0)), (0.0, -1.0, 0.0), (0.0, 0.0, 1.0), (0.5, 1.0))
    for longitude in range(longitude_segments):
        next_longitude = (longitude + 1) % longitude_segments
        mesh.triangle(top, rings[0][longitude], rings[0][next_longitude])
        for ring, next_ring in zip(rings, rings[1:]):
            mesh.triangle(ring[longitude], next_ring[longitude], ring[next_longitude])
            mesh.triangle(ring[next_longitude], next_ring[longitude], next_ring[next_longitude])
        mesh.triangle(bottom, rings[-1][next_longitude], rings[-1][longitude])


def two_shells() -> Mesh:
    mesh = Mesh()
    centers = [(-0.25, 0.0, -0.9), (0.25, 0.0, 0.9)]
    radius = 0.75
    assert math.dist(*centers) > 2.0 * radius
    for center in centers:
        append_sphere(mesh, center, radius)
    return mesh


def prism() -> Mesh:
    mesh = Mesh()
    half_width, half_height = 0.95, 0.95
    triangle_height = math.sqrt(3.0) * half_width
    cross_section = [(-half_width, -triangle_height / 3.0), (half_width, -triangle_height / 3.0), (0.0, 2.0 * triangle_height / 3.0)]
    mesh.positions = [(x, y, z) for y in (-half_height, half_height) for x, z in cross_section]
    cap_uv = [(0.0, 0.0), (1.0, 0.0), (0.5, 1.0)]
    mesh.flat_polygon([0, 1, 2], cap_uv)
    mesh.flat_polygon([3, 4, 5], cap_uv)
    for index in range(3):
        following = (index + 1) % 3
        mesh.flat_polygon([index, following, following + 3, index + 3], [(0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0)])
    return mesh


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action=LIT_STORE_TRUE, help="Validate existing asset text without writing files")
    args = parser.parse_args()
    prism_height = math.sqrt(3.0) * 0.95
    assets = [("refraction_torus.nwb", torus(), 1, 0, ((-1.17, -1.17, -0.32), (1.17, 1.17, 0.32))), ("refraction_two_shells.nwb", two_shells(), 2, 4, ((-1.0, -0.75, -1.65), (1.0, 0.75, 1.65))),
        ("refraction_prism.nwb", prism(), 1, 2, ((-0.95, -0.95, -prism_height / 3.0), (0.95, 0.95, 2.0 * prism_height / 3.0))),]
    for filename, mesh, components, euler, bounds in assets:
        validate(mesh, components, euler, bounds)
        path = ROOT / filename
        content = serialize(mesh).replace(LIT_LINE_FEED, "\r\n").encode(LIT_UTF_8)
        if args.check:
            assert path.read_bytes() == content, f"Stale generated mesh or non-CRLF line endings: {path}"
        else:
            path.write_bytes(content)
        print(f"{filename}: {len(mesh.positions)} positions, {len(mesh.indices)} triangles, {components} closed components; bounds {bounds}")


if __name__ == LIT_MAIN:
    main()

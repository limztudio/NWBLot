from __future__ import annotations

import math
from collections import defaultdict
from dataclasses import dataclass, field

from scenes.vec3 import Vec3, cross, dot, mul, sub, unit

LIT_LINE_FEED = "\n"
Triangle = tuple[int, int, int]


@dataclass
class Mesh:
    positions: list[Vec3] = field(default_factory=list)
    normals: list[Vec3] = field(default_factory=list)
    tangents: list[tuple[float, float, float, float]] = field(default_factory=list)
    uv0: list[tuple[float, float]] = field(default_factory=list)
    vertex_refs: list[tuple[int, int, int, int, int]] = field(default_factory=list)
    indices: list[Triangle] = field(default_factory=list)

    def smooth_vertex(self, position: Vec3, normal: Vec3, tangent: Vec3, uv: tuple[float, float]) -> int:
        ref = len(self.vertex_refs)
        self.vertex_refs.append((len(self.positions), len(self.normals), len(self.tangents), len(self.uv0), 0))
        self.positions.append(position)
        self.normals.append(unit(normal, min_length=1e-12))
        self.tangents.append((*unit(tangent, min_length=1e-12), 1.0))
        self.uv0.append(uv)
        return ref

    def triangle(self, a: int, b: int, c: int) -> None:
        refs = [self.vertex_refs[index] for index in (a, b, c)]
        positions = [self.positions[ref[0]] for ref in refs]
        normal = cross(sub(positions[1], positions[0]), sub(positions[2], positions[0]))
        expected = tuple(sum(self.normals[ref[1]][axis] for ref in refs) for axis in range(3))
        self.indices.append((a, b, c) if dot(normal, expected) > 0.0 else (a, c, b))

    def flat_polygon(self, position_indices: list[int], uvs: list[tuple[float, float]]) -> None:
        points = [self.positions[index] for index in position_indices]
        normal = unit(cross(sub(points[1], points[0]), sub(points[2], points[0])), min_length=1e-12)
        center = mul(tuple(sum(point[axis] for point in points) for axis in range(3)), 1.0 / len(points))
        if dot(normal, center) < 0.0:
            position_indices = list(reversed(position_indices))
            uvs = list(reversed(uvs))
            points = list(reversed(points))
            normal = mul(normal, -1.0)
        normal_index, tangent_index = len(self.normals), len(self.tangents)
        self.normals.append(normal)
        self.tangents.append((*unit(sub(points[1], points[0]), min_length=1e-12), 1.0))
        refs = []
        for position_index, uv in zip(position_indices, uvs):
            refs.append(len(self.vertex_refs))
            self.vertex_refs.append((position_index, normal_index, tangent_index, len(self.uv0), 0))
            self.uv0.append(uv)
        for index in range(1, len(refs) - 1):
            self.triangle(refs[0], refs[index], refs[index + 1])


def validate(mesh: Mesh, expected_components: int, expected_euler: int, expected_bounds: tuple[Vec3, Vec3]) -> None:
    assert 0 < len(mesh.indices) <= 1500
    for values in (mesh.positions, mesh.normals, mesh.tangents, mesh.uv0):
        assert all(math.isfinite(value) for row in values for value in row)
    assert all(abs(dot(normal, normal) - 1.0) < 1e-12 for normal in mesh.normals)
    for position, normal, tangent, uv, color in mesh.vertex_refs:
        assert 0 <= position < len(mesh.positions) and 0 <= normal < len(mesh.normals)
        assert 0 <= tangent < len(mesh.tangents) and 0 <= uv < len(mesh.uv0) and color == 0
        assert abs(dot(mesh.normals[normal], mesh.tangents[tangent][:3])) < 1e-12
    edges = defaultdict(list)
    neighbors = defaultdict(set)
    position_triangles = []
    for triangle in mesh.indices:
        assert all(0 <= index < len(mesh.vertex_refs) for index in triangle)
        refs = [mesh.vertex_refs[index] for index in triangle]
        indices = tuple(ref[0] for ref in refs)
        points = [mesh.positions[index] for index in indices]
        face_normal = cross(sub(points[1], points[0]), sub(points[2], points[0]))
        assert dot(face_normal, face_normal) > 1e-16, "Degenerate triangle"
        average_normal = tuple(sum(mesh.normals[ref[1]][axis] for ref in refs) for axis in range(3))
        assert dot(face_normal, average_normal) > 1e-10, "Winding disagrees with outward normals"
        position_triangles.append(indices)
        for a, b in zip(indices, indices[1:] + indices[:1]):
            edges[min(a, b), max(a, b)].append((a, b))
            neighbors[a].add(b)
            neighbors[b].add(a)
    assert len(neighbors) == len(mesh.positions), "Unused position"
    assert all(len(pair) == 2 and pair[0] == pair[1][::-1] for pair in edges.values()), "Mesh is not a closed oriented manifold"
    assert len(mesh.positions) - len(edges) + len(mesh.indices) == expected_euler
    components = []
    remaining = set(neighbors)
    while remaining:
        pending, component = [min(remaining)], set()
        while pending:
            current = pending.pop()
            if current not in component:
                component.add(current)
                pending.extend(neighbors[current] - component)
        remaining.difference_update(component)
        components.append(component)
    assert len(components) == expected_components
    for component in components:
        origin = mesh.positions[min(component)]
        signed_volume = sum(dot(sub(mesh.positions[a], origin), cross(sub(mesh.positions[b], origin), sub(mesh.positions[c], origin))) / 6.0 for a, b, c in position_triangles if a in component)
        assert math.isfinite(signed_volume) and signed_volume > 0.0, "Component winding is inward or has zero volume"
    bounds = tuple(tuple(operation(point[axis] for point in mesh.positions) for axis in range(3)) for operation in (min, max))
    assert all(abs(actual - expected) < 1e-9 for row, expected_row in zip(bounds, expected_bounds) for actual, expected in zip(row, expected_row))


def serialize(mesh: Mesh) -> str:
    def number(value: float | int) -> str:
        if isinstance(value, int):
            return str(value)
        return f"{0.0 if abs(value) < 0.5e-9 else value:.9f}"

    lines = ["mesh asset;", ""]
    for name, rows in (("positions", mesh.positions), ("normals", mesh.normals), ("tangents", mesh.tangents), ("uv0", mesh.uv0), ("colors", [(1.0, 1.0, 1.0, 1.0)]), ("vertex_refs", mesh.vertex_refs), ("indices", mesh.indices),):
        lines.append(f"asset.{name} = [")
        lines.extend("    [" + ", ".join(number(value) for value in row) + "]," for row in rows)
        lines.extend(["];", ""])
    return LIT_LINE_FEED.join(lines)

from __future__ import annotations

import argparse
import pathlib
import struct
import sys
from collections import Counter

from asset_pipeline.artifacts import LIT_UINT32_LITTLE_ENDIAN, LIT_UTF_8
from asset_pipeline.commands import (
    LIT_ASSET_BUILDER,
    LIT_ASSET_GATHERER,
    LIT_ASSET_ROOT,
    LIT_CONFIGURATION,
    LIT_DEPENDENCY_COMPUTER,
    LIT_FILESYSTEM,
    LIT_INPUT,
    LIT_OUTPUT,
    LIT_REPO_ROOT,
    LIT_SKIP_BUILD,
    LIT_TESTS,
    LOGIC_ROOT,
    SUBSYSTEM_ROOT,
)

LIT_ASSETS = "assets"
LIT_PROJECT = "project"
LIT_IMPL = "impl"
PROJECT_MAGIC = 0x50524A31
SCENE_MAGIC = 0x53434E31
ENTITY_MAGIC = 0x454E5431
COMPONENT_MAGIC = 0x434D5031


def write_metadata(path: pathlib.Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.replace("\n", "\r\n").encode(LIT_UTF_8))


def root_arguments(roots: list[pathlib.Path], subsystem_roots: list[str] | None = None, logic_roots: list[str] | None = None) -> list[str]:
    arguments = []
    for flag, paths in ((LIT_ASSET_ROOT, roots), (LOGIC_ROOT, logic_roots), (SUBSYSTEM_ROOT, subsystem_roots)):
        for path in paths or ():
            arguments.extend((flag, str(path)))
    return arguments


def volume_command(args: argparse.Namespace, fixture: pathlib.Path, packed: pathlib.Path) -> list[str]:
    return [
        sys.executable, str(args.pipeline_launcher), LIT_SKIP_BUILD, LIT_REPO_ROOT, str(fixture), LIT_OUTPUT, str(packed), LIT_CONFIGURATION, LIT_TESTS,
        LIT_DEPENDENCY_COMPUTER, str(args.dependency_computer), LIT_ASSET_BUILDER, str(args.asset_builder), LIT_ASSET_GATHERER, str(args.asset_gatherer),
        LIT_FILESYSTEM, "volume",
    ]


def expect_payload_types(payloads: dict[bytes, bytes], expected: dict[int, int], label: str) -> None:
    counts = Counter(struct.unpack_from(LIT_UINT32_LITTLE_ENDIAN, payload)[0] for payload in payloads.values())
    if counts != expected:
        raise AssertionError(f"{label} volume payload types mismatch: {counts} != {expected}")


def dependency_command(args: argparse.Namespace, fixture: pathlib.Path, roots: list[pathlib.Path], inputs: list[str], manifest: pathlib.Path, subsystem_roots: list[str] | None = None, logic_roots: list[str] | None = None) -> list[str]:
    command = [str(args.dependency_computer), LIT_OUTPUT, str(manifest), LIT_REPO_ROOT, str(fixture)]
    if inputs:
        command.extend([LIT_INPUT, *inputs])
    command.extend(root_arguments(roots, subsystem_roots, logic_roots))
    return command


def expect_manifest(manifest: pathlib.Path, inputs: list[str], appended: list[pathlib.Path]) -> None:
    actual = manifest.read_text(encoding=LIT_UTF_8).splitlines()
    if actual[:len(inputs)] != inputs or len(actual) != len(inputs) + len(appended):
        raise AssertionError(f"dependency closure changed input spelling/order/duplicates or appended count: {actual}")
    for spelling, expected in zip(actual[len(inputs):], appended):
        actual_path = pathlib.Path(spelling)
        if not actual_path.is_absolute() or actual_path.resolve() != expected.resolve():
            raise AssertionError(f"dependency closure appended a different provider: {spelling}; expected {expected}")

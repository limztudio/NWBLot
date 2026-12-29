from __future__ import annotations

import argparse
import pathlib

from asset_pipeline.artifacts import (
    LIT_ASSETS_LIST,
    LIT_UTF_8,
    read_artifacts,
    read_volume,
)
from asset_pipeline.commands import (
    LIT_CONFIGURATION,
    LIT_FILESYSTEM,
    LIT_INPUT,
    LIT_INPUT_LIST,
    LIT_OUTPUT,
    LIT_REPO_ROOT,
    LIT_TESTS,
    run_command,
)
from asset_pipeline.dependencies import (
    LIT_ASSETS,
    LIT_IMPL,
    LIT_PROJECT,
    dependency_command,
    expect_manifest,
    root_arguments,
    volume_command,
    write_metadata,
)
from asset_pipeline.sampler import LIT_LINEAR, write_sampler
from asset_pipeline.skin_fixture import (
    LIT_ATLAS_NWB,
    LIT_TEXTURE_NWB,
    LIT_UI,
    TEXTURE_IDENTITY,
    copy_texture,
    write_skin,
)
from asset_pipeline.skin_package_evidence import UASTC_BLOCK_BYTES, SkinPackageEvidence

LIT_PROJECT_ASSETS_UI_UI_ATLAS_NWB = "project/assets/ui/../ui/atlas.nwb"
LIT_PROJECT_ASSETS_UI_UI = "project/assets/ui/../ui"
LIT_ORDER = "order"


def _run_package_tests(args: argparse.Namespace, fixture: pathlib.Path, roots: list[pathlib.Path], manifest: pathlib.Path, sidecar: pathlib.Path, invalid_skin: pathlib.Path) -> None:
    artifacts = fixture / "built"
    packed = fixture / "volume"
    build_command = [str(args.asset_builder), LIT_REPO_ROOT, str(fixture), LIT_INPUT_LIST, str(manifest), LIT_OUTPUT, str(artifacts), LIT_CONFIGURATION, LIT_TESTS,]
    build_command.extend(root_arguments(roots))
    gather_command = [str(args.asset_gatherer), LIT_FILESYSTEM, "volume", LIT_INPUT_LIST, str(artifacts / LIT_ASSETS_LIST), LIT_OUTPUT, str(packed), LIT_CONFIGURATION, LIT_TESTS,]
    run_command(build_command, fixture)
    original = read_artifacts(artifacts, require_manifest=True)
    skin_identity, texture_identity = SkinPackageEvidence.package_identities(original)
    payload_begin, primary_end = SkinPackageEvidence.cooked_texture_primary_range(original[texture_identity])
    if original[texture_identity][payload_begin:primary_end] != sidecar.read_bytes():
        raise AssertionError("cooker changed the paired raw texture sidecar bytes")
    run_command(gather_command, fixture)
    if read_volume(packed) != original:
        raise AssertionError("gathered skin volume differs from its exact two built payloads")

    blocks = bytearray(sidecar.read_bytes())
    if len(blocks) % UASTC_BLOCK_BYTES != 0:
        raise AssertionError("raw texture sidecar has an incomplete UASTC block")
    if len(blocks) < 2 * UASTC_BLOCK_BYTES:
        raise AssertionError("shipped texture sidecar has fewer than two complete UASTC blocks")
    first_block = blocks[:UASTC_BLOCK_BYTES]
    replacement = next((blocks[index:index + UASTC_BLOCK_BYTES] for index in range(UASTC_BLOCK_BYTES, len(blocks), UASTC_BLOCK_BYTES)
        if blocks[index:index + UASTC_BLOCK_BYTES] != first_block), None)
    if replacement is None:
        raise AssertionError("shipped texture has no distinct complete block for sidecar invalidation")
    blocks[:UASTC_BLOCK_BYTES] = replacement
    sidecar.write_bytes(blocks)
    run_command(build_command, fixture)
    refreshed = read_artifacts(artifacts, require_manifest=True)
    if SkinPackageEvidence.package_identities(refreshed) != (skin_identity, texture_identity):
        raise AssertionError("sidecar rebuild changed the skin or texture identity")
    if refreshed[skin_identity] != original[skin_identity]:
        raise AssertionError("texture sidecar change unexpectedly changed the skin payload")
    if refreshed[texture_identity] == original[texture_identity]:
        raise AssertionError("texture sidecar change reused a stale cooked texture")
    payload_begin, primary_end = SkinPackageEvidence.cooked_texture_primary_range(refreshed[texture_identity])
    if refreshed[texture_identity][payload_begin:primary_end] != sidecar.read_bytes():
        raise AssertionError("sidecar rebuild did not preserve the changed raw texture bytes")
    run_command(gather_command, fixture)
    if read_volume(packed) != refreshed:
        raise AssertionError("texture sidecar change was not reflected in the republished volume")

    launcher_command = volume_command(args, fixture, packed)
    launcher_command.extend([LIT_INPUT, str(fixture / LIT_PROJECT / LIT_ASSETS / LIT_UI / LIT_ATLAS_NWB)])
    launcher_command.extend(root_arguments(roots))
    run_command(launcher_command, fixture)
    if read_volume(packed) != refreshed:
        raise AssertionError("launcher did not forward dependency closure into the exact published volume")
    launcher_command[launcher_command.index(LIT_INPUT) + 1] = str(invalid_skin)
    run_command(launcher_command, fixture, failure=True)
    if read_volume(packed) != refreshed:
        raise AssertionError("failed dependency closure changed the already published volume")


def run_skin_dependency_tests(args: argparse.Namespace, root: pathlib.Path) -> None:
    fixture = root / "s"
    project_root = fixture / LIT_PROJECT / LIT_ASSETS
    engine_root = fixture / LIT_IMPL / LIT_ASSETS
    roots = [project_root, engine_root]
    skin = project_root / LIT_UI / LIT_ATLAS_NWB
    shared_skin = project_root / LIT_UI / "shared.nwb"
    texture = engine_root / LIT_UI / LIT_TEXTURE_NWB
    unrelated = project_root / "samplers" / "unrelated.nwb"
    bunch = project_root / "bundles" / "selected.nwb"
    manifest = fixture / "dependencies.txt"
    sidecar = copy_texture(args.repo_root, texture)
    write_skin(skin, TEXTURE_IDENTITY)
    write_skin(shared_skin, TEXTURE_IDENTITY)
    write_sampler(unrelated, LIT_LINEAR)
    write_metadata(bunch, 'sampler child;\nchild.min_filter = "linear";\nchild.mag_filter = "linear";\nchild.mip_filter = "linear";\nchild.address_u = "clamp";\nchild.address_v = "clamp";\nchild.address_w = "clamp";\nchild.reduction = "standard";\nchild.max_anisotropy = 1.0;\nchild.mip_bias = 0.0;\nasset_bunch bundle = [child];\n')
    write_metadata(project_root / "unrelated_bad.nwb", "unrelated malformed metadata {{{\n")
    write_metadata(project_root / "shaders" / "unrelated_bad.adhd", "unrelated malformed material interface {{{\n")

    original = [LIT_PROJECT_ASSETS_UI_UI_ATLAS_NWB, str(skin), LIT_PROJECT_ASSETS_UI_UI_ATLAS_NWB]
    run_command(dependency_command(args, fixture, roots, original, manifest), fixture)
    expect_manifest(manifest, original, [texture])
    good_manifest = manifest.read_bytes()

    cases = (([str(skin), str(shared_skin), str(skin)], roots, [texture]), ([str(skin), "impl/assets/ui/../ui/texture.nwb", str(skin)], roots, []), ([str(unrelated), str(unrelated)], roots, []), ([str(bunch)], roots, []),
        ([str(skin)], [project_root, engine_root, engine_root, engine_root / LIT_UI], [texture]), ([LIT_PROJECT_ASSETS_UI_UI], roots, [texture]), ([LIT_PROJECT_ASSETS_UI_UI, "impl/assets/ui"], roots, []),)
    scratch_manifest = fixture / "case.txt"
    for inputs, asset_roots, appended in cases:
        run_command(dependency_command(args, fixture, asset_roots, inputs, scratch_manifest), fixture)
        expect_manifest(scratch_manifest, inputs, appended)

    ordered_a = project_root / LIT_ORDER / "a.nwb"
    ordered_b = project_root / LIT_ORDER / "b.nwb"
    texture_a = project_root / "textures" / "a" / LIT_TEXTURE_NWB
    texture_b = engine_root / LIT_ORDER / "b" / LIT_TEXTURE_NWB
    copy_texture(args.repo_root, texture_a)
    copy_texture(args.repo_root, texture_b)
    write_skin(ordered_a, "project/textures/a/texture")
    write_skin(ordered_b, "engine/order/b/texture")
    sampler_root = fixture / "typed" / LIT_IMPL / LIT_ASSETS
    write_sampler(sampler_root / LIT_UI / LIT_TEXTURE_NWB, LIT_LINEAR)
    sorted_textures = sorted([texture_a, texture_b], key=lambda path: str(path.resolve()))
    ordered_cases = (([str(ordered_b), str(ordered_a), str(ordered_b)], roots, sorted_textures), ([str(ordered_a), str(ordered_b)], roots, sorted_textures), ([str(project_root / LIT_ORDER)], roots, sorted_textures), ([str(skin)], [project_root, sampler_root, engine_root], [texture]),)
    for inputs, asset_roots, appended in ordered_cases:
        run_command(dependency_command(args, fixture, asset_roots, inputs, scratch_manifest), fixture)
        expect_manifest(scratch_manifest, inputs, appended)

    fanout_names = ("zulu", "alpha", "mike", "bravo", "yankee", "charlie", "xray", "delta", "whiskey", "echo")
    fanout_samplers = []
    for name in fanout_names:
        sampler_path = engine_root / "fanout" / f"{name}.nwb"
        write_sampler(sampler_path, LIT_LINEAR)
        fanout_samplers.append(sampler_path)
    fanout_subsystem_root = fixture / LIT_PROJECT / "subsystems"
    fanout_child_a = fanout_subsystem_root / "fanout_child_a.adhd"
    fanout_child_b = fanout_subsystem_root / "fanout_child_b.adhd"
    write_metadata(fanout_child_a, '[asset("sampler")]\nclass Sampler {}\n[subsystem("fanout_child_a")]\nclass FanoutChildA : ISubsystem {\n    public Vector<AssetRef<Sampler>> basicSamplers;\n    public FanoutChildA(){\n        this.basicSamplers.push_back(AssetRef<Sampler>("engine/fanout/zulu"));\n        this.basicSamplers.push_back(AssetRef<Sampler>("engine/fanout/alpha"));\n    }\n}\n')
    write_metadata(fanout_child_b, '[asset("sampler")]\nclass Sampler {}\n[subsystem("fanout_child_b")]\nclass FanoutChildB : ISubsystem {\n    public Vector<AssetRef<Sampler>> basicSamplers;\n    public FanoutChildB(){\n        this.basicSamplers.push_back(AssetRef<Sampler>("engine/fanout/alpha"));\n        this.basicSamplers.push_back(AssetRef<Sampler>("engine/fanout/zulu"));\n    }\n}\n')
    fanout_subsystem = fanout_subsystem_root / "fanout.adhd"
    fanout_pushes = "\n".join(f'        this.basicSamplers.push_back(AssetRef<Sampler>("engine/fanout/{name}"));' for name in fanout_names)
    write_metadata(fanout_subsystem, f'[asset("sampler")]\nclass Sampler {{}}\n[subsystem("fanout"), subsystem_depends("fanout_child_b", "fanout_child_a")]\nclass FanoutSubsystem : ISubsystem {{\n    public Vector<AssetRef<Sampler>> basicSamplers;\n    public FanoutSubsystem(){{\n{fanout_pushes}\n    }}\n}}\n')
    fanout_scene = project_root / "scenes" / "fanout.nwb"
    write_metadata(fanout_scene, 'scene asset;\nasset.subsystems = ["fanout"];\n')
    fanout_seed = [str(fanout_scene)]
    run_command(dependency_command(args, fixture, roots, fanout_seed, scratch_manifest, [str(fanout_subsystem_root)]), fixture)
    expect_manifest(scratch_manifest, fanout_seed, sorted(fanout_samplers, key=lambda path: str(path.resolve())))

    missing_skin = project_root / "missing" / LIT_ATLAS_NWB
    write_skin(missing_skin, "engine/ui/missing")
    wrong_skin = project_root / "wrong" / LIT_ATLAS_NWB
    write_skin(wrong_skin, "engine/ui/wrong")
    write_sampler(engine_root / LIT_UI / "wrong.nwb", LIT_LINEAR)
    invalid_skin = project_root / "invalid" / LIT_ATLAS_NWB
    write_skin(invalid_skin, TEXTURE_IDENTITY, (16, 16))
    multiple_skin = project_root / "multiple" / LIT_ATLAS_NWB
    write_skin(multiple_skin, TEXTURE_IDENTITY)
    write_metadata(multiple_skin, multiple_skin.read_text(encoding=LIT_UTF_8) + "sampler extra;\n")
    duplicate_root = fixture / "other" / LIT_IMPL / LIT_ASSETS
    copy_texture(args.repo_root, duplicate_root / LIT_UI / LIT_TEXTURE_NWB)
    failures = (([str(missing_skin)], roots), ([str(wrong_skin)], roots), ([str(skin)], [*roots, duplicate_root]), ([str(invalid_skin)], roots), ([str(multiple_skin)], roots),)
    for inputs, asset_roots in failures:
        run_command(dependency_command(args, fixture, asset_roots, inputs, manifest), fixture, failure=True,)
        if manifest.read_bytes() != good_manifest:
            raise AssertionError("failed skin dependency closure replaced the previously accepted dependency list")

    _run_package_tests(args, fixture, roots, manifest, sidecar, invalid_skin)

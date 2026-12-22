from __future__ import annotations

import argparse
import json
import pathlib
import shutil
import struct
import sys
import types

from skin_package_evidence import (SkinPackageEvidence, ATLAS_EXTENT, LIT_ASSETS_LIST, LIT_UINT32_LITTLE_ENDIAN,
    SKIN_MAGIC, TEXTURE_MAGIC, UASTC_BLOCK_BYTES, UTF_8,)


LIT_IMPL = "impl"
LIT_ASSETS = "assets"
LIT_UI = "ui"
LIT_TEXTURE_NWB = "texture.nwb"
LIT_TEXTURE_TEX = "texture.tex"
LIT_TESTS = "tests"
LIT_PROJECT = "project"
LIT_ATLAS_NWB = "atlas.nwb"
LIT_LINEAR = "linear"
LIT_NEAREST = "nearest"
LIT_PROJECT_ASSETS_UI_UI_ATLAS_NWB = "project/assets/ui/../ui/atlas.nwb"
LIT_PROJECT_ASSETS_UI_UI = "project/assets/ui/../ui"
LIT_ORDER = "order"


REPO_ROOT = "--repo-root"
ASSET_ROOT = "--asset-root"
LOGIC_ROOT = "--logic-root"
SUBSYSTEM_ROOT = "--subsystem-root"
INPUT = "--input"
INPUT_LIST = "--input-list"
OUTPUT = "--output"
CONFIGURATION = "--configuration"
TEXTURE_IDENTITY = "engine/ui/texture"
PROJECT_MAGIC = 0x50524A31
SCENE_MAGIC = 0x53434E31
ENTITY_MAGIC = 0x454E5431
PREFAB_MAGIC = 0x50464231
COMPONENT_MAGIC = 0x434D5031
SAMPLER_MAGIC = 0x53414D31


def _write_metadata(path: pathlib.Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.replace("\n", "\r\n").encode(UTF_8))


def _write_skin(path: pathlib.Path, texture: str, extent: tuple[int, int] = ATLAS_EXTENT) -> None:
    roles = ("text.normal", "text.disabled", "text.tooltip", "edit.background", "edit.selection", "edit.inactive_selection", "edit.caret", "edit.preedit", "scrollbar.track", "scrollbar.thumb",
        "scrollbar.disabled", "popup.backdrop", "control.hover_tint", "control.pressed_tint", "control.disabled_tint", "progress.track_tint", "progress.fill_tint",)
    colors = [{"name": role, "rgba": [1.0, 1.0, 1.0, 1.0]} for role in roles]
    _write_metadata(path, ("ui_skin asset;\n" f'asset.texture = "{texture}";\n' f"asset.atlas_extent = [{extent[0]}, {extent[1]}];\n" "asset.reference_density = 1.0;\n" 'asset.regions = [{"name": "panel.normal", "rect": [0, 0, 24, 24]}];\n'
        f"asset.colors = {json.dumps(colors)};\n" 'asset.typography = {"default_font_size": 16.0};\n'))


def _copy_texture(repo: pathlib.Path, path: pathlib.Path) -> pathlib.Path:
    shipped = repo / LIT_IMPL / LIT_ASSETS / LIT_UI / "skins" / "default"
    path.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(shipped / LIT_TEXTURE_NWB, path)
    sidecar = path.parent / LIT_TEXTURE_TEX
    shutil.copyfile(shipped / LIT_TEXTURE_TEX, sidecar)
    return sidecar


def _dependency_command(args: argparse.Namespace, fixture: pathlib.Path, roots: list[pathlib.Path], inputs: list[str], manifest: pathlib.Path, subsystem_roots: list[str] | None = None, logic_roots: list[str] | None = None) -> list[str]:
    command = [str(args.dependency_computer), OUTPUT, str(manifest), REPO_ROOT, str(fixture)]
    if inputs:
        command.extend([INPUT, *inputs])
    for root in roots:
        command.extend([ASSET_ROOT, str(root)])
    for logic_root in logic_roots or ():
        command.extend([LOGIC_ROOT, logic_root])
    for subsystem_root in subsystem_roots or ():
        command.extend([SUBSYSTEM_ROOT, subsystem_root])
    return command


def _expect_manifest(manifest: pathlib.Path, inputs: list[str], appended: list[pathlib.Path]) -> None:
    actual = manifest.read_text(encoding=UTF_8).splitlines()
    if actual[:len(inputs)] != inputs or len(actual) != len(inputs) + len(appended):
        raise AssertionError(f"dependency closure changed input spelling/order/duplicates or appended count: {actual}")
    for spelling, expected in zip(actual[len(inputs):], appended):
        actual_path = pathlib.Path(spelling)
        if not actual_path.is_absolute() or actual_path.resolve() != expected.resolve():
            raise AssertionError(f"dependency closure appended a different provider: {spelling}; expected {expected}")


def _run_package_tests(args: argparse.Namespace, root: pathlib.Path, fixture: pathlib.Path, roots: list[pathlib.Path], manifest: pathlib.Path, sidecar: pathlib.Path, invalid_skin: pathlib.Path, helpers: types.ModuleType,) -> None:
    artifacts = fixture / "built"
    packed = fixture / "volume"
    build_command = [str(args.asset_builder), REPO_ROOT, str(fixture), INPUT_LIST, str(manifest), OUTPUT, str(artifacts), CONFIGURATION, LIT_TESTS,]
    for asset_root in roots:
        build_command.extend([ASSET_ROOT, str(asset_root)])
    gather_command = [str(args.asset_gatherer), helpers.LIT_FILESYSTEM, "volume", INPUT_LIST, str(artifacts / LIT_ASSETS_LIST), OUTPUT, str(packed), CONFIGURATION, LIT_TESTS,]
    helpers.run_command(build_command, fixture)
    original = SkinPackageEvidence.read_current_artifacts(artifacts, helpers)
    skin_identity, texture_identity = SkinPackageEvidence.package_identities(original)
    payload_begin, primary_end = SkinPackageEvidence.cooked_texture_primary_range(original[texture_identity])
    if original[texture_identity][payload_begin:primary_end] != sidecar.read_bytes():
        raise AssertionError("cooker changed the paired raw texture sidecar bytes")
    helpers.run_command(gather_command, fixture)
    if helpers.read_volume(packed) != original:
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
    helpers.run_command(build_command, fixture)
    refreshed = SkinPackageEvidence.read_current_artifacts(artifacts, helpers)
    if SkinPackageEvidence.package_identities(refreshed) != (skin_identity, texture_identity):
        raise AssertionError("sidecar rebuild changed the skin or texture identity")
    if refreshed[skin_identity] != original[skin_identity]:
        raise AssertionError("texture sidecar change unexpectedly changed the skin payload")
    if refreshed[texture_identity] == original[texture_identity]:
        raise AssertionError("texture sidecar change reused a stale cooked texture")
    payload_begin, primary_end = SkinPackageEvidence.cooked_texture_primary_range(refreshed[texture_identity])
    if refreshed[texture_identity][payload_begin:primary_end] != sidecar.read_bytes():
        raise AssertionError("sidecar rebuild did not preserve the changed raw texture bytes")
    helpers.run_command(gather_command, fixture)
    if helpers.read_volume(packed) != refreshed:
        raise AssertionError("texture sidecar change was not reflected in the republished volume")

    launcher_command = [sys.executable, str(args.pipeline_launcher), "--skip-build", REPO_ROOT, str(fixture), INPUT, str(fixture / LIT_PROJECT / LIT_ASSETS / LIT_UI / LIT_ATLAS_NWB), OUTPUT, str(packed),
        CONFIGURATION, LIT_TESTS, "--dependency-computer", str(args.dependency_computer), "--asset-builder", str(args.asset_builder), "--asset-gatherer", str(args.asset_gatherer), helpers.LIT_FILESYSTEM, "volume",]
    for asset_root in roots:
        launcher_command.extend([ASSET_ROOT, str(asset_root)])
    helpers.run_command(launcher_command, fixture)
    if helpers.read_volume(packed) != refreshed:
        raise AssertionError("launcher did not forward dependency closure into the exact published volume")
    launcher_command[launcher_command.index(INPUT) + 1] = str(invalid_skin)
    helpers.run_command(launcher_command, fixture, failure=True)
    if helpers.read_volume(packed) != refreshed:
        raise AssertionError("failed dependency closure changed the already published volume")


def _run_scene_subsystem_feature_tests(args: argparse.Namespace, root: pathlib.Path, helpers: types.ModuleType) -> None:
    fixture = root / "scene_root"
    project_root = fixture / LIT_PROJECT / LIT_ASSETS
    engine_root = fixture / LIT_IMPL / LIT_ASSETS
    project_logics_root = fixture / LIT_PROJECT / "logics"
    project_subsystems_root = fixture / LIT_PROJECT / "subsystems"
    engine_subsystems_root = fixture / LIT_IMPL / "subsystems"
    roots = [engine_root, project_root]
    logic_roots = [str(project_logics_root)]
    subsystem_roots = [str(engine_subsystems_root), str(project_subsystems_root)]

    project_manifest = project_root / "project.nwb"
    scene_manifest = project_root / "scenes" / "main.nwb"
    hero_logic_script = project_logics_root / "hero_spin.adhd"
    subsystem_script = engine_subsystems_root / "ui_custom.adhd"
    active_fx_script = project_subsystems_root / "active_fx.adhd"
    inactive_fx_script = project_subsystems_root / "inactive_fx.adhd"
    hero_entity_manifest = project_root / "entities" / "hero.nwb"
    unused_entity_manifest = project_root / "entities" / "unused.nwb"
    skin = project_root / LIT_UI / LIT_ATLAS_NWB
    texture = engine_root / LIT_UI / LIT_TEXTURE_NWB
    base_sampler = engine_root / "samplers" / "base.nwb"
    active_feature_sampler = engine_root / "samplers" / "active_fx.nwb"
    inactive_feature_sampler = engine_root / "samplers" / "inactive_fx.nwb"
    unreferenced_sampler = project_root / "samplers" / "unreferenced.nwb"

    _copy_texture(args.repo_root, texture)
    _write_skin(skin, TEXTURE_IDENTITY)
    helpers.write_sampler(base_sampler, LIT_LINEAR)
    helpers.write_sampler(active_feature_sampler, LIT_NEAREST)
    helpers.write_sampler(inactive_feature_sampler, LIT_LINEAR)
    helpers.write_sampler(unreferenced_sampler, LIT_NEAREST)

    _write_metadata(
        hero_logic_script,
        '[logic("hero_spin")]\nclass HeroSpin : ILogic {\n    public f32 speed = 1.0f;\n    public void onUpdate(mut LogicContext context, const f32 delta)override {}\n}\n',
    )
    _write_metadata(
        subsystem_script,
        '[asset("sampler")]\nclass Sampler {}\n[subsystem("ui_custom")]\nclass UiCustomSubsystem : ISubsystem {\n    public Vector<AssetRef<Sampler>> basicSamplers;\n    public UiCustomSubsystem(){\n        this.basicSamplers.push_back(AssetRef<Sampler>("engine/samplers/base"));\n    }\n}\n',
    )
    _write_metadata(
        active_fx_script,
        '[asset("sampler")]\nclass Sampler {}\n[asset("ui_skin")]\nclass UiSkin {}\n[subsystem("active_fx"), subsystem_depends("ui_custom")]\nclass ActiveFxSubsystem : ISubsystem {\n    public String label = "default";\n    public AssetRef<UiSkin> skin;\n    public Vector<AssetRef<Sampler>> basicSamplers;\n    public ActiveFxSubsystem(){\n        this.basicSamplers.push_back(AssetRef<Sampler>("engine/samplers/active_fx"));\n    }\n}\n',
    )
    _write_metadata(
        inactive_fx_script,
        '[asset("sampler")]\nclass Sampler {}\n[subsystem("inactive_fx")]\nclass InactiveFxSubsystem : ISubsystem {\n    public Vector<AssetRef<Sampler>> basicSamplers;\n    public InactiveFxSubsystem(){\n        this.basicSamplers.push_back(AssetRef<Sampler>("engine/samplers/inactive_fx"));\n    }\n}\n',
    )
    _write_metadata(
        hero_entity_manifest,
        (
            'entity asset;\n'
            'transform_component transform;\n'
            'transform.position = [1.0, 2.0, 3.0];\n'
            'camera_component camera;\n'
            'camera.vertical_fov_degrees = 60.0;\n'
            'light_component light;\n'
            'light.type = "point";\n'
            'light.range = 12.0;\n'
            'hero_spin spin;\n'
            'spin.speed = 2.5;\n'
            'asset.components = [\n'
            '    transform,\n'
            '    camera,\n'
            '    light,\n'
            '    spin,\n'
            '];\n'
        ),
    )
    _write_metadata(
        unused_entity_manifest,
        'entity asset;\ntransform_component transform;\nasset.components = [\n    transform,\n];\n',
    )
    _write_metadata(
        scene_manifest,
        'scene asset;\nactive_fx fx;\nfx.label = "override";\nfx.skin = "project/ui/atlas";\nasset.subsystems = ["ui_custom", fx, "ui_custom"];\nasset.entities = ["project/entities/hero"];\n',
    )
    _write_metadata(
        project_manifest,
        'project asset;\nasset.start_scene = "project/scenes/main";\n',
    )

    manifest = fixture / "scene_dependencies.txt"
    helpers.run_command(_dependency_command(args, fixture, roots, [], manifest, subsystem_roots, logic_roots), fixture)
    expected_files = sorted([project_manifest, scene_manifest, hero_entity_manifest, skin, base_sampler, active_feature_sampler, texture], key=lambda path: str(path.resolve()))
    _expect_manifest(manifest, [], expected_files)

    packed = fixture / "scene_volume"
    launcher_command = [
        sys.executable,
        str(args.pipeline_launcher),
        "--skip-build",
        REPO_ROOT,
        str(fixture),
        OUTPUT,
        str(packed),
        CONFIGURATION,
        LIT_TESTS,
        "--dependency-computer",
        str(args.dependency_computer),
        "--asset-builder",
        str(args.asset_builder),
        "--asset-gatherer",
        str(args.asset_gatherer),
        helpers.LIT_FILESYSTEM,
        "volume",
    ]
    for asset_root in roots:
        launcher_command.extend([ASSET_ROOT, str(asset_root)])
    for logic_root in logic_roots:
        launcher_command.extend([LOGIC_ROOT, logic_root])
    for subsystem_root in subsystem_roots:
        launcher_command.extend([SUBSYSTEM_ROOT, subsystem_root])
    helpers.run_command(launcher_command, fixture)
    volume_payloads = helpers.read_volume(packed)
    expected_volume_entry_count = len(expected_files) + 4
    if len(volume_payloads) != expected_volume_entry_count:
        raise AssertionError(f"scene-driven cook expected {expected_volume_entry_count} volume entries, got {len(volume_payloads)}")
    magic_counts: dict[int, int] = {}
    for payload in volume_payloads.values():
        magic = struct.unpack_from(LIT_UINT32_LITTLE_ENDIAN, payload)[0]
        magic_counts[magic] = magic_counts.get(magic, 0) + 1
    expected_magic_counts = {
        PROJECT_MAGIC: 1,
        SCENE_MAGIC: 1,
        ENTITY_MAGIC: 1,
        COMPONENT_MAGIC: 4,
        SKIN_MAGIC: 1,
        TEXTURE_MAGIC: 1,
        SAMPLER_MAGIC: 2,
    }
    if magic_counts != expected_magic_counts:
        raise AssertionError(f"scene-driven volume payload types mismatch: {magic_counts} != {expected_magic_counts}")


def _run_prefab_dependency_tests(args: argparse.Namespace, root: pathlib.Path, helpers: types.ModuleType) -> None:
    fixture = root / "prefab_root"
    project_root = fixture / LIT_PROJECT / LIT_ASSETS
    project_logics_root = fixture / LIT_PROJECT / "logics"
    project_subsystems_root = fixture / LIT_PROJECT / "subsystems"
    roots = [project_root]
    logic_roots = [str(project_logics_root)]
    subsystem_roots = [str(project_subsystems_root)]

    project_manifest = project_root / "project.nwb"
    scene_manifest = project_root / "scenes" / "main.nwb"
    host_subsystem = project_subsystems_root / "prefab_host.adhd"
    spawner_logic = project_logics_root / "spawner_logic.adhd"
    hero_entity = project_root / "entities" / "hero.nwb"
    spawner_prefab = project_root / "prefabs" / "spawner.nwb"
    bullet_prefab = project_root / "prefabs" / "bullet.nwb"
    unused_prefab = project_root / "prefabs" / "unused.nwb"

    _write_metadata(
        host_subsystem,
        '[asset("prefab")]\nclass PrefabAsset {}\n[subsystem("prefab_host")]\nclass PrefabHostSubsystem : ISubsystem {\n    public AssetRef<PrefabAsset> spawner;\n}\n',
    )
    _write_metadata(
        spawner_logic,
        '[asset("prefab")]\nclass PrefabAsset {}\n[logic("spawner_logic")]\nclass SpawnerLogic : ILogic {\n    public AssetRef<PrefabAsset> bullet;\n    public void onUpdate(mut LogicContext context, const f32 delta)override {}\n}\n',
    )
    _write_metadata(
        hero_entity,
        'entity asset;\ntransform_component transform;\nasset.components = [\n    transform,\n];\n',
    )
    _write_metadata(
        bullet_prefab,
        'prefab asset;\nasset.static = 1;\ntransform_component transform;\nasset.components = [\n    transform,\n];\n',
    )
    _write_metadata(
        spawner_prefab,
        'prefab asset;\ntransform_component transform;\nspawner_logic spawner;\nspawner.bullet = "project/prefabs/bullet";\nasset.components = [\n    transform,\n    spawner,\n];\n',
    )
    _write_metadata(
        unused_prefab,
        'prefab asset;\ntransform_component transform;\nasset.components = [\n    transform,\n];\n',
    )
    _write_metadata(
        scene_manifest,
        'scene asset;\nprefab_host host;\nhost.spawner = "project/prefabs/spawner";\nasset.subsystems = [host];\nasset.entities = ["project/entities/hero"];\n',
    )
    _write_metadata(
        project_manifest,
        'project asset;\nasset.start_scene = "project/scenes/main";\n',
    )

    manifest = fixture / "prefab_dependencies.txt"
    helpers.run_command(_dependency_command(args, fixture, roots, [], manifest, subsystem_roots, logic_roots), fixture)
    expected_files = sorted([project_manifest, scene_manifest, hero_entity, spawner_prefab, bullet_prefab], key=lambda path: str(path.resolve()))
    _expect_manifest(manifest, [], expected_files)

    packed = fixture / "prefab_volume"
    launcher_command = [
        sys.executable,
        str(args.pipeline_launcher),
        "--skip-build",
        REPO_ROOT,
        str(fixture),
        OUTPUT,
        str(packed),
        CONFIGURATION,
        LIT_TESTS,
        "--dependency-computer",
        str(args.dependency_computer),
        "--asset-builder",
        str(args.asset_builder),
        "--asset-gatherer",
        str(args.asset_gatherer),
        helpers.LIT_FILESYSTEM,
        "volume",
    ]
    for asset_root in roots:
        launcher_command.extend([ASSET_ROOT, str(asset_root)])
    for logic_root in logic_roots:
        launcher_command.extend([LOGIC_ROOT, logic_root])
    for subsystem_root in subsystem_roots:
        launcher_command.extend([SUBSYSTEM_ROOT, subsystem_root])
    helpers.run_command(launcher_command, fixture)
    volume_payloads = helpers.read_volume(packed)
    expected_magic_counts = {
        PROJECT_MAGIC: 1,
        SCENE_MAGIC: 1,
        ENTITY_MAGIC: 1,
        PREFAB_MAGIC: 2,
        COMPONENT_MAGIC: 4,
    }
    magic_counts: dict[int, int] = {}
    for payload in volume_payloads.values():
        magic = struct.unpack_from(LIT_UINT32_LITTLE_ENDIAN, payload)[0]
        magic_counts[magic] = magic_counts.get(magic, 0) + 1
    if magic_counts != expected_magic_counts:
        raise AssertionError(f"prefab volume payload types mismatch: {magic_counts} != {expected_magic_counts}")

    bad_manifest = fixture / "prefab_bad.txt"
    bad_scene_sub_ref = project_root / "scenes" / "bad_sub_ref.nwb"
    _write_metadata(
        bad_scene_sub_ref,
        'scene asset;\nprefab_host host;\nhost.spawner = "project/entities/hero";\nasset.subsystems = [host];\n',
    )
    bad_prefab_logic_ref = project_root / "prefabs" / "bad_logic_ref.nwb"
    _write_metadata(
        bad_prefab_logic_ref,
        'prefab asset;\ntransform_component transform;\nspawner_logic spawner;\nspawner.bullet = "project/entities/hero";\nasset.components = [\n    transform,\n    spawner,\n];\n',
    )
    bad_scene_entity_ref = project_root / "scenes" / "bad_entity_ref.nwb"
    _write_metadata(
        bad_scene_entity_ref,
        'scene asset;\nprefab_host host;\nhost.spawner = "project/prefabs/spawner";\nasset.subsystems = [host];\nasset.entities = ["project/prefabs/spawner"];\n',
    )
    for bad_input in (bad_scene_sub_ref, bad_prefab_logic_ref, bad_scene_entity_ref):
        helpers.run_command(_dependency_command(args, fixture, roots, [str(bad_input)], bad_manifest, subsystem_roots, logic_roots), fixture, failure=True)


def run_skin_dependency_tests(args: argparse.Namespace, root: pathlib.Path, helpers: types.ModuleType) -> None:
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
    sidecar = _copy_texture(args.repo_root, texture)
    _write_skin(skin, TEXTURE_IDENTITY)
    _write_skin(shared_skin, TEXTURE_IDENTITY)
    helpers.write_sampler(unrelated, LIT_LINEAR)
    _write_metadata(bunch, 'sampler child;\nchild.min_filter = "linear";\nchild.mag_filter = "linear";\nchild.mip_filter = "linear";\nchild.address_u = "clamp";\nchild.address_v = "clamp";\nchild.address_w = "clamp";\nchild.reduction = "standard";\nchild.max_anisotropy = 1.0;\nchild.mip_bias = 0.0;\nasset_bunch bundle = [child];\n')
    _write_metadata(project_root / "unrelated_bad.nwb", "unrelated malformed metadata {{{\n")
    _write_metadata(project_root / "shaders" / "unrelated_bad.adhd", "unrelated malformed material interface {{{\n")

    original = [LIT_PROJECT_ASSETS_UI_UI_ATLAS_NWB, str(skin), LIT_PROJECT_ASSETS_UI_UI_ATLAS_NWB]
    helpers.run_command(_dependency_command(args, fixture, roots, original, manifest), fixture)
    _expect_manifest(manifest, original, [texture])
    good_manifest = manifest.read_bytes()

    cases = (([str(skin), str(shared_skin), str(skin)], roots, [texture]), ([str(skin), "impl/assets/ui/../ui/texture.nwb", str(skin)], roots, []), ([str(unrelated), str(unrelated)], roots, []), ([str(bunch)], roots, []),
        ([str(skin)], [project_root, engine_root, engine_root, engine_root / LIT_UI], [texture]), ([LIT_PROJECT_ASSETS_UI_UI], roots, [texture]), ([LIT_PROJECT_ASSETS_UI_UI, "impl/assets/ui"], roots, []),)
    scratch_manifest = fixture / "case.txt"
    for inputs, asset_roots, appended in cases:
        helpers.run_command(_dependency_command(args, fixture, asset_roots, inputs, scratch_manifest), fixture)
        _expect_manifest(scratch_manifest, inputs, appended)

    ordered_a = project_root / LIT_ORDER / "a.nwb"
    ordered_b = project_root / LIT_ORDER / "b.nwb"
    texture_a = project_root / "textures" / "a" / LIT_TEXTURE_NWB
    texture_b = engine_root / LIT_ORDER / "b" / LIT_TEXTURE_NWB
    _copy_texture(args.repo_root, texture_a)
    _copy_texture(args.repo_root, texture_b)
    _write_skin(ordered_a, "project/textures/a/texture")
    _write_skin(ordered_b, "engine/order/b/texture")
    sampler_root = fixture / "typed" / LIT_IMPL / LIT_ASSETS
    helpers.write_sampler(sampler_root / LIT_UI / LIT_TEXTURE_NWB, LIT_LINEAR)
    sorted_textures = sorted([texture_a, texture_b], key=lambda path: str(path.resolve()))
    ordered_cases = (([str(ordered_b), str(ordered_a), str(ordered_b)], roots, sorted_textures), ([str(ordered_a), str(ordered_b)], roots, sorted_textures), ([str(project_root / LIT_ORDER)], roots, sorted_textures), ([str(skin)], [project_root, sampler_root, engine_root], [texture]),)
    for inputs, asset_roots, appended in ordered_cases:
        helpers.run_command(_dependency_command(args, fixture, asset_roots, inputs, scratch_manifest), fixture)
        _expect_manifest(scratch_manifest, inputs, appended)

    fanout_names = ("zulu", "alpha", "mike", "bravo", "yankee", "charlie", "xray", "delta", "whiskey", "echo")
    fanout_samplers = []
    for name in fanout_names:
        sampler_path = engine_root / "fanout" / f"{name}.nwb"
        helpers.write_sampler(sampler_path, LIT_LINEAR)
        fanout_samplers.append(sampler_path)
    fanout_subsystem_root = fixture / LIT_PROJECT / "subsystems"
    fanout_child_a = fanout_subsystem_root / "fanout_child_a.adhd"
    fanout_child_b = fanout_subsystem_root / "fanout_child_b.adhd"
    _write_metadata(fanout_child_a, '[asset("sampler")]\nclass Sampler {}\n[subsystem("fanout_child_a")]\nclass FanoutChildA : ISubsystem {\n    public Vector<AssetRef<Sampler>> basicSamplers;\n    public FanoutChildA(){\n        this.basicSamplers.push_back(AssetRef<Sampler>("engine/fanout/zulu"));\n        this.basicSamplers.push_back(AssetRef<Sampler>("engine/fanout/alpha"));\n    }\n}\n')
    _write_metadata(fanout_child_b, '[asset("sampler")]\nclass Sampler {}\n[subsystem("fanout_child_b")]\nclass FanoutChildB : ISubsystem {\n    public Vector<AssetRef<Sampler>> basicSamplers;\n    public FanoutChildB(){\n        this.basicSamplers.push_back(AssetRef<Sampler>("engine/fanout/alpha"));\n        this.basicSamplers.push_back(AssetRef<Sampler>("engine/fanout/zulu"));\n    }\n}\n')
    fanout_subsystem = fanout_subsystem_root / "fanout.adhd"
    fanout_pushes = "\n".join(f'        this.basicSamplers.push_back(AssetRef<Sampler>("engine/fanout/{name}"));' for name in fanout_names)
    _write_metadata(fanout_subsystem, f'[asset("sampler")]\nclass Sampler {{}}\n[subsystem("fanout"), subsystem_depends("fanout_child_b", "fanout_child_a")]\nclass FanoutSubsystem : ISubsystem {{\n    public Vector<AssetRef<Sampler>> basicSamplers;\n    public FanoutSubsystem(){{\n{fanout_pushes}\n    }}\n}}\n')
    fanout_scene = project_root / "scenes" / "fanout.nwb"
    _write_metadata(fanout_scene, 'scene asset;\nasset.subsystems = ["fanout"];\n')
    fanout_seed = [str(fanout_scene)]
    helpers.run_command(_dependency_command(args, fixture, roots, fanout_seed, scratch_manifest, [str(fanout_subsystem_root)]), fixture)
    _expect_manifest(scratch_manifest, fanout_seed, sorted(fanout_samplers, key=lambda path: str(path.resolve())))

    missing_skin = project_root / "missing" / LIT_ATLAS_NWB
    _write_skin(missing_skin, "engine/ui/missing")
    wrong_skin = project_root / "wrong" / LIT_ATLAS_NWB
    _write_skin(wrong_skin, "engine/ui/wrong")
    helpers.write_sampler(engine_root / LIT_UI / "wrong.nwb", LIT_LINEAR)
    invalid_skin = project_root / "invalid" / LIT_ATLAS_NWB
    _write_skin(invalid_skin, TEXTURE_IDENTITY, (16, 16))
    multiple_skin = project_root / "multiple" / LIT_ATLAS_NWB
    _write_skin(multiple_skin, TEXTURE_IDENTITY)
    _write_metadata(multiple_skin, multiple_skin.read_text(encoding=UTF_8) + "sampler extra;\n")
    duplicate_root = fixture / "other" / LIT_IMPL / LIT_ASSETS
    _copy_texture(args.repo_root, duplicate_root / LIT_UI / LIT_TEXTURE_NWB)
    failures = (([str(missing_skin)], roots), ([str(wrong_skin)], roots), ([str(skin)], [*roots, duplicate_root]), ([str(invalid_skin)], roots), ([str(multiple_skin)], roots),)
    for inputs, asset_roots in failures:
        helpers.run_command(_dependency_command(args, fixture, asset_roots, inputs, manifest), fixture, failure=True,)
        if manifest.read_bytes() != good_manifest:
            raise AssertionError("failed skin dependency closure replaced the previously accepted dependency list")

    _run_package_tests(args, root, fixture, roots, manifest, sidecar, invalid_skin, helpers)
    _run_scene_subsystem_feature_tests(args, root, helpers)
    _run_prefab_dependency_tests(args, root, helpers)

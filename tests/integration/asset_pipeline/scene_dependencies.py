from __future__ import annotations

import argparse
import pathlib

from asset_pipeline.artifacts import read_volume
from asset_pipeline.commands import run_command
from asset_pipeline.dependencies import (
    COMPONENT_MAGIC,
    ENTITY_MAGIC,
    LIT_ASSETS,
    LIT_IMPL,
    LIT_PROJECT,
    PROJECT_MAGIC,
    SCENE_MAGIC,
    dependency_command,
    expect_manifest,
    expect_payload_types,
    root_arguments,
    volume_command,
    write_metadata,
)
from asset_pipeline.sampler import LIT_LINEAR, LIT_NEAREST, SAMPLER_MAGIC, write_sampler
from asset_pipeline.skin_fixture import (
    LIT_ATLAS_NWB,
    LIT_TEXTURE_NWB,
    LIT_UI,
    TEXTURE_IDENTITY,
    copy_texture,
    write_skin,
)
from asset_pipeline.skin_package_evidence import SKIN_MAGIC, TEXTURE_MAGIC


def run_scene_subsystem_feature_tests(args: argparse.Namespace, root: pathlib.Path) -> None:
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

    copy_texture(args.repo_root, texture)
    write_skin(skin, TEXTURE_IDENTITY)
    write_sampler(base_sampler, LIT_LINEAR)
    write_sampler(active_feature_sampler, LIT_NEAREST)
    write_sampler(inactive_feature_sampler, LIT_LINEAR)
    write_sampler(unreferenced_sampler, LIT_NEAREST)

    write_metadata(
        hero_logic_script,
        '[logic("hero_spin")]\nclass HeroSpin : ILogic {\n    public f32 speed = 1.0f;\n    public void onUpdate(mut LogicContext context, const f32 delta)override {}\n}\n',
    )
    write_metadata(
        subsystem_script,
        '[asset("sampler")]\nclass Sampler {}\n[subsystem("ui_custom")]\nclass UiCustomSubsystem : ISubsystem {\n    public Vector<AssetRef<Sampler>> basicSamplers;\n    public UiCustomSubsystem(){\n        this.basicSamplers.push_back(AssetRef<Sampler>("engine/samplers/base"));\n    }\n}\n',
    )
    write_metadata(
        active_fx_script,
        '[asset("sampler")]\nclass Sampler {}\n[asset("ui_skin")]\nclass UiSkin {}\n[subsystem("active_fx"), subsystem_depends("ui_custom")]\nclass ActiveFxSubsystem : ISubsystem {\n    public String label = "default";\n    public AssetRef<UiSkin> skin;\n    public Vector<AssetRef<Sampler>> basicSamplers;\n    public ActiveFxSubsystem(){\n        this.basicSamplers.push_back(AssetRef<Sampler>("engine/samplers/active_fx"));\n    }\n}\n',
    )
    write_metadata(
        inactive_fx_script,
        '[asset("sampler")]\nclass Sampler {}\n[subsystem("inactive_fx")]\nclass InactiveFxSubsystem : ISubsystem {\n    public Vector<AssetRef<Sampler>> basicSamplers;\n    public InactiveFxSubsystem(){\n        this.basicSamplers.push_back(AssetRef<Sampler>("engine/samplers/inactive_fx"));\n    }\n}\n',
    )
    write_metadata(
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
    write_metadata(
        unused_entity_manifest,
        'entity asset;\ntransform_component transform;\nasset.components = [\n    transform,\n];\n',
    )
    write_metadata(
        scene_manifest,
        'scene asset;\nactive_fx fx;\nfx.label = "override";\nfx.skin = "project/ui/atlas";\nasset.subsystems = ["ui_custom", fx, "ui_custom"];\nasset.entities = ["project/entities/hero"];\n',
    )
    write_metadata(
        project_manifest,
        'project asset;\nasset.start_scene = "project/scenes/main";\n',
    )

    manifest = fixture / "scene_dependencies.txt"
    run_command(dependency_command(args, fixture, roots, [], manifest, subsystem_roots, logic_roots), fixture)
    expected_files = sorted([project_manifest, scene_manifest, hero_entity_manifest, skin, base_sampler, active_feature_sampler, texture], key=lambda path: str(path.resolve()))
    expect_manifest(manifest, [], expected_files)

    packed = fixture / "scene_volume"
    launcher_command = volume_command(args, fixture, packed)
    launcher_command.extend(root_arguments(roots, subsystem_roots, logic_roots))
    run_command(launcher_command, fixture)
    volume_payloads = read_volume(packed)
    expected_volume_entry_count = len(expected_files) + 4
    if len(volume_payloads) != expected_volume_entry_count:
        raise AssertionError(f"scene-driven cook expected {expected_volume_entry_count} volume entries, got {len(volume_payloads)}")
    expected_magic_counts = {
        PROJECT_MAGIC: 1,
        SCENE_MAGIC: 1,
        ENTITY_MAGIC: 1,
        COMPONENT_MAGIC: 4,
        SKIN_MAGIC: 1,
        TEXTURE_MAGIC: 1,
        SAMPLER_MAGIC: 2,
    }
    expect_payload_types(volume_payloads, expected_magic_counts, "scene-driven")

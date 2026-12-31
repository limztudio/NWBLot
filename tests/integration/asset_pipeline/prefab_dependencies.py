from __future__ import annotations

import argparse
import pathlib

from asset_pipeline.artifacts import read_volume
from asset_pipeline.commands import run_command
from asset_pipeline.dependencies import (
    COMPONENT_MAGIC,
    ENTITY_MAGIC,
    LIT_ASSETS,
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

PREFAB_MAGIC = 0x50464231


def run_prefab_dependency_tests(args: argparse.Namespace, root: pathlib.Path) -> None:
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

    write_metadata(
        host_subsystem,
        '[asset("prefab")]\nclass PrefabAsset {}\n[subsystem("prefab_host")]\nclass PrefabHostSubsystem : ISubsystem {\n    public AssetRef<PrefabAsset> spawner;\n}\n',
    )
    write_metadata(
        spawner_logic,
        '[asset("prefab")]\nclass PrefabAsset {}\n[logic("spawner_logic")]\nclass SpawnerLogic : ILogic {\n    public AssetRef<PrefabAsset> bullet;\n    public void onUpdate(mut LogicContext context, const f32 delta)override {}\n}\n',
    )
    write_metadata(
        hero_entity,
        'entity asset;\ntransform_component transform;\nasset.components = [\n    transform,\n];\n',
    )
    write_metadata(
        bullet_prefab,
        'prefab asset;\nasset.static = 1;\ntransform_component transform;\nasset.components = [\n    transform,\n];\n',
    )
    write_metadata(
        spawner_prefab,
        'prefab asset;\ntransform_component transform;\nspawner_logic spawner;\nspawner.bullet = "project/prefabs/bullet";\n'
        'particle_emitter_component sparks;\nsparks.program = "impact/sparks";\nsparks.seed = 4294967295;\n'
        'sparks.burst_count = 42;\nsparks.burst_on_start = 1;\n'
        'particle_emitter_component dust;\ndust.program = "impact/dust";\ndust.rate = 0.5;\n'
        'asset.components = [transform, spawner, sparks, dust];\n',
    )
    write_metadata(
        unused_prefab,
        'prefab asset;\ntransform_component transform;\nasset.components = [\n    transform,\n];\n',
    )
    write_metadata(
        scene_manifest,
        'scene asset;\nprefab_host host;\nhost.spawner = "project/prefabs/spawner";\nasset.subsystems = [host];\nasset.entities = ["project/entities/hero"];\n',
    )
    write_metadata(
        project_manifest,
        'project asset;\nasset.start_scene = "project/scenes/main";\n',
    )

    manifest = fixture / "prefab_dependencies.txt"
    run_command(dependency_command(args, fixture, roots, [], manifest, subsystem_roots, logic_roots), fixture)
    expected_files = sorted([project_manifest, scene_manifest, hero_entity, spawner_prefab, bullet_prefab], key=lambda path: str(path.resolve()))
    expect_manifest(manifest, [], expected_files)

    packed = fixture / "prefab_volume"
    launcher_command = volume_command(args, fixture, packed)
    launcher_command.extend(root_arguments(roots, subsystem_roots, logic_roots))
    run_command(launcher_command, fixture)
    volume_payloads = read_volume(packed)
    expected_magic_counts = {
        PROJECT_MAGIC: 1,
        SCENE_MAGIC: 1,
        ENTITY_MAGIC: 1,
        PREFAB_MAGIC: 2,
        COMPONENT_MAGIC: 6,
    }
    expect_payload_types(volume_payloads, expected_magic_counts, "prefab")

    bad_manifest = fixture / "prefab_bad.txt"
    invalid_emitter = project_root / "prefabs" / "invalid_emitter.nwb"
    for setting in ('program = " padded ";', 'capacity = 0;', 'burst_count = 0;', 'burst_count = -1;', 'burst_on_start = 2;', 'lifetime = 0.0;', 'cone_angle = 4.0;', 'seed = -1;', 'seed = 4294967296;', 'capacity = 1.5;', 'live_count = 1;'):
        program = "" if setting.startswith("program") else 'emitter.program = "impact/sparks";\n'
        write_metadata(invalid_emitter, f'prefab asset;\nparticle_emitter_component emitter;\n{program}emitter.{setting}\nasset.components = [emitter];\n')
        diagnostic = run_command(dependency_command(args, fixture, roots, [str(invalid_emitter)], bad_manifest, subsystem_roots, logic_roots), fixture, failure=True)
        if "particle emitter" not in diagnostic.lower():
            raise AssertionError(f"missing emitter diagnostic for {setting}: {diagnostic}")

    bad_scene_sub_ref = project_root / "scenes" / "bad_sub_ref.nwb"
    write_metadata(
        bad_scene_sub_ref,
        'scene asset;\nprefab_host host;\nhost.spawner = "project/entities/hero";\nasset.subsystems = [host];\n',
    )
    bad_prefab_logic_ref = project_root / "prefabs" / "bad_logic_ref.nwb"
    write_metadata(
        bad_prefab_logic_ref,
        'prefab asset;\ntransform_component transform;\nspawner_logic spawner;\nspawner.bullet = "project/entities/hero";\nasset.components = [\n    transform,\n    spawner,\n];\n',
    )
    bad_scene_entity_ref = project_root / "scenes" / "bad_entity_ref.nwb"
    write_metadata(
        bad_scene_entity_ref,
        'scene asset;\nprefab_host host;\nhost.spawner = "project/prefabs/spawner";\nasset.subsystems = [host];\nasset.entities = ["project/prefabs/spawner"];\n',
    )
    for bad_input in (bad_scene_sub_ref, bad_prefab_logic_ref, bad_scene_entity_ref):
        run_command(dependency_command(args, fixture, roots, [str(bad_input)], bad_manifest, subsystem_roots, logic_roots), fixture, failure=True)

import argparse
import importlib.util
import pathlib
import shutil
import sys
from unittest import mock

from asset_pipeline.artifacts import (
    ASSET_CACHE_DIRECTORY,
    LIT_NWBA,
    LIT_UTF_8,
    decode_artifact_bytes,
    encode_artifact_bytes,
    encode_volume_artifact,
    expected_cache_path,
    name_token,
    read_artifacts,
    read_manifest_artifact_paths,
    read_volume,
)
from asset_pipeline.commands import (
    LIT_ASSET_BUILDER,
    LIT_ASSET_GATHERER,
    LIT_ASSET_ROOT,
    LIT_CONFIGURATION,
    LIT_DEPENDENCY_COMPUTER,
    LIT_FILESYSTEM,
    LIT_INPUT,
    LIT_INPUT_LIST,
    LIT_OUTPUT,
    LIT_REPO_ROOT,
    LIT_SKIP_BUILD,
    LIT_TESTS,
    run_command,
)
from asset_pipeline.dependencies import LIT_ASSETS
from asset_pipeline.sampler import (
    LIT_LINEAR,
    LIT_LINE_FEED,
    LIT_NEAREST,
    sampler_filters,
    write_sampler,
)

LIT_SAMPLERS = "samplers"
LIT_ASSET_TYPE = "--asset-type"
LIT_EMPTY_ASSET_TYPE = ""
ASSET_TYPE_SENTINEL = "nwb_cli_test_unsupported"


def run_discovery_failures(args: argparse.Namespace, root: pathlib.Path, asset_root: pathlib.Path, output: pathlib.Path) -> None:
    specification = importlib.util.spec_from_file_location("nwb_test_pipeline_launcher", args.pipeline_launcher)
    if specification is None or specification.loader is None:
        raise AssertionError("could not load the pipeline launcher for discovery failure regression")
    pipeline_launcher = importlib.util.module_from_spec(specification)
    specification.loader.exec_module(pipeline_launcher)
    previous_volume = read_volume(output)
    missing_root = root / "missing_asset_root"
    missing_root_options = pipeline_launcher.parse_arguments([LIT_SKIP_BUILD, LIT_REPO_ROOT, str(root), LIT_ASSET_ROOT, str(missing_root), LIT_OUTPUT, str(output), LIT_CONFIGURATION, LIT_TESTS,
        LIT_DEPENDENCY_COMPUTER, str(args.dependency_computer), LIT_ASSET_BUILDER, str(args.asset_builder), LIT_ASSET_GATHERER, str(args.asset_gatherer),])
    invalid_input_options = pipeline_launcher.parse_arguments([LIT_SKIP_BUILD, LIT_REPO_ROOT, str(root), LIT_ASSET_ROOT, str(asset_root), LIT_INPUT, str(root / "missing_input.nwb"), LIT_OUTPUT, str(output), LIT_CONFIGURATION, LIT_TESTS,
        LIT_DEPENDENCY_COMPUTER, str(args.dependency_computer), LIT_ASSET_BUILDER, str(args.asset_builder), LIT_ASSET_GATHERER, str(args.asset_gatherer),])
    for bad_options in (missing_root_options, invalid_input_options):
        with mock.patch.object(pipeline_launcher, "run_stage") as stage:
            try:
                pipeline_launcher.cook(bad_options)
            except ValueError:
                pass
            else:
                raise AssertionError("pipeline launcher accepted a missing asset root or invalid input")
            stage.assert_not_called()
        if read_volume(output) != previous_volume:
            raise AssertionError("a preflight validation failure changed an already published volume")


def run_pipeline_tests(args: argparse.Namespace, root: pathlib.Path) -> None:
    available = run_command([str(args.asset_gatherer), "--list-filesystems"], root).splitlines()
    if "volume" not in available or available != sorted(set(available)):
        raise AssertionError(f"The gatherer must discover the volume filesystem, got {available}")
    volume_gatherer = [str(args.asset_gatherer), LIT_FILESYSTEM, "volume"]
    first_root = root / "first project" / LIT_ASSETS
    second_root = root / "second project" / LIT_ASSETS
    first_asset = first_root / LIT_SAMPLERS / "first.nwb"
    second_asset = second_root / LIT_SAMPLERS / "second.nwb"
    write_sampler(first_asset, LIT_LINEAR)
    write_sampler(second_asset, LIT_NEAREST)

    manifest = root / "dependencies.txt"
    input_values = [str(second_asset), str(first_asset), str(second_asset)]
    run_command([str(args.dependency_computer), LIT_INPUT, *input_values, "--output", str(manifest)], root)
    if manifest.read_text(encoding=LIT_UTF_8).splitlines() != input_values:
        raise AssertionError("dependency computation must preserve every input, its order, and duplicate values")

    root_options = [LIT_REPO_ROOT, str(root), LIT_ASSET_ROOT, str(first_root), str(second_root)]
    build_options = [*root_options, LIT_CONFIGURATION, LIT_TESTS]
    for executable, options in ((args.asset_builder, build_options), (args.dependency_computer, root_options)):
        for kind in ("logic", "subsystem", "shader"):
            rejected = root / f"invalid-{kind}-root"
            diagnostic = run_command([
                str(executable), *options, LIT_INPUT, str(first_asset), f"--{kind}-root", "bad=script", LIT_OUTPUT, str(rejected)
            ], root, failure=True)
            if f"failed to resolve {kind} root from 'bad=script'" not in diagnostic or rejected.exists():
                raise AssertionError(f"{executable.name} failed to reject an invalid {kind} root cleanly: {diagnostic[-4000:]}")

    failure_output = run_command([str(args.asset_builder), *build_options, LIT_INPUT, str(first_asset), LIT_OUTPUT, str(root / "unsupported"), LIT_ASSET_TYPE, ASSET_TYPE_SENTINEL], root, failure=True,)
    expected_message = f"unsupported --asset-type '{ASSET_TYPE_SENTINEL}'. Available types:"
    if expected_message not in failure_output or "[ERROR]:" not in failure_output:
        raise AssertionError(f"builder did not preserve handled unsupported-type diagnostics:\n{failure_output[-4000:]}")
    run_command([str(args.asset_builder), *build_options, LIT_INPUT, str(root / "missing.nwb"), LIT_OUTPUT, str(root / "missing-output")], root, failure=True,)

    combined_directory = root / "combined artifacts"
    run_command([str(args.asset_builder), *build_options, LIT_INPUT, str(first_asset), str(second_asset), LIT_OUTPUT, str(combined_directory)], root,)
    first_cache_path = expected_cache_path(root, first_asset)
    second_cache_path = expected_cache_path(root, second_asset)
    if not first_cache_path.is_file() or not second_cache_path.is_file():
        raise AssertionError("standalone cooked assets were not placed directly under __asset_cache/<sha1>.nwba")
    if list(combined_directory.rglob(LIT_NWBA)):
        raise AssertionError("asset builder duplicated standalone .nwba files outside __asset_cache")
    if set(read_manifest_artifact_paths(combined_directory)) != {first_cache_path.resolve(), second_cache_path.resolve()}:
        raise AssertionError("assets.list did not reference the shared __asset_cache .nwba files")
    combined_payloads = read_artifacts(combined_directory)
    if sampler_filters(combined_payloads) != [0, 1]:
        raise AssertionError("multiple input assets did not produce both runtime sampler descriptions")

    exemplar = first_cache_path.read_bytes()
    name_hash, _ = decode_artifact_bytes(exemplar, first_cache_path)[0]
    empty_artifact = encode_volume_artifact(name_hash, b"")
    first_empty = root / "empty-first.nwba"
    second_empty = root / "empty-second.nwba"
    first_empty.write_bytes(empty_artifact)
    second_empty.write_bytes(empty_artifact)
    empty_output = root / "empty-gathered"
    if len(available) == 1:
        run_command([str(args.asset_gatherer), LIT_INPUT, str(first_empty), str(second_empty), LIT_OUTPUT, str(empty_output)], root)
    else:
        run_command([*volume_gatherer, LIT_INPUT, str(first_empty), str(second_empty), LIT_OUTPUT, str(empty_output)], root)
    if read_volume(empty_output) != {name_hash: b""}:
        raise AssertionError("identical empty payloads did not gather into one empty asset")

    mixed = root / "empty-offset"
    mixed.mkdir()
    mixed_payloads = {bytes([i + 1]) * 64: payload for i, payload in enumerate((b"", b"a", b"b", b"c", b"d"))}
    for i, (key, payload) in enumerate(mixed_payloads.items()):
        (mixed / f"entry-{i}.nwba").write_bytes(encode_volume_artifact(key, payload))
    run_command([*volume_gatherer, LIT_INPUT, str(mixed), LIT_OUTPUT, str(empty_output)], root)
    if read_volume(empty_output) != mixed_payloads:
        raise AssertionError("compaction lost an empty asset sharing the following payload's offset")

    previous_build_files = {path.relative_to(combined_directory): path.read_bytes() for path in combined_directory.rglob("*") if path.is_file()}
    failure_output = run_command([str(args.asset_builder), *build_options, LIT_INPUT, str(first_asset), LIT_OUTPUT, str(combined_directory), LIT_ASSET_TYPE, LIT_EMPTY_ASSET_TYPE], root, failure=True,)
    if "unsupported --asset-type ''" not in failure_output:
        raise AssertionError(f"builder accepted or misreported an explicitly empty domain:\n{failure_output[-4000:]}")
    rejected_build_files = {path.relative_to(combined_directory): path.read_bytes() for path in combined_directory.rglob("*") if path.is_file()}
    if rejected_build_files != previous_build_files:
        raise AssertionError("an empty build domain changed existing artifacts or the manifest")

    individual_directories = []
    individual_payloads = {}
    for index, asset in enumerate((first_asset, second_asset)):
        directory = root / f"individual-{index}"
        list_path = root / f"input-{index}.txt"
        list_path.write_text(str(asset) + LIT_LINE_FEED, encoding=LIT_UTF_8)
        cache_hit_output = run_command([str(args.asset_builder), *build_options, LIT_INPUT_LIST, str(list_path), LIT_OUTPUT, str(directory)], root,)
        if "[ESSENTIAL INFO]:" not in cache_hit_output or "AssetBuilder: built 1 assets (1 cached)" not in cache_hit_output:
            raise AssertionError(f"builder did not report cached asset summary via [essential] info(...):\n{cache_hit_output[-4000:]}")
        payloads = read_artifacts(directory)
        if sampler_filters(payloads) != [1 - index]:
            raise AssertionError("explicit builder input selection included unselected assets or changed their data")
        for name_hash, payload in payloads.items():
            if name_hash in individual_payloads and individual_payloads[name_hash] != payload:
                raise AssertionError("independent builds disagreed on a shared artifact")
            individual_payloads[name_hash] = payload
        individual_directories.append(directory)
    if individual_payloads != combined_payloads:
        raise AssertionError("building multiple inputs differs from building the same assets independently")

    if sys.platform == "win32":
        case_directory = root / "case-input"
        run_command([str(args.asset_builder), *build_options, LIT_INPUT, str(first_root).upper(), LIT_OUTPUT, str(case_directory)], root,)
        if read_artifacts(case_directory) != read_artifacts(individual_directories[0]):
            raise AssertionError("Windows directory input selection changed when path spelling used uppercase letters")

    cooked_directory = root / "cooked"
    run_command([sys.executable, str(args.pipeline_launcher), LIT_SKIP_BUILD, *build_options, LIT_INPUT, str(first_asset), str(second_asset), LIT_DEPENDENCY_COMPUTER, str(args.dependency_computer), LIT_ASSET_BUILDER, str(args.asset_builder), LIT_ASSET_GATHERER, str(args.asset_gatherer),
         LIT_OUTPUT, str(cooked_directory), LIT_FILESYSTEM, "volume"], root,)
    if (root / ASSET_CACHE_DIRECTORY / "pipeline").exists():
        raise AssertionError("pipeline launcher created per-project intermediate cache subdirectories")
    if read_volume(cooked_directory) != combined_payloads:
        raise AssertionError("pipeline orchestration did not gather all built runtime payloads")

    bad_filesystem = "unregistered_project_fs"
    failure_output = run_command([sys.executable, str(args.pipeline_launcher), LIT_SKIP_BUILD, *build_options, LIT_INPUT, str(first_asset), LIT_DEPENDENCY_COMPUTER, str(args.dependency_computer), LIT_ASSET_BUILDER, str(args.asset_builder), LIT_ASSET_GATHERER, str(args.asset_gatherer),
         LIT_OUTPUT, str(cooked_directory), LIT_FILESYSTEM, bad_filesystem], root, failure=True)
    diagnostic = next((line for line in failure_output.splitlines() if f"unknown filesystem '{bad_filesystem}'" in line), "")
    if "volume" not in diagnostic or read_volume(cooked_directory) != combined_payloads:
        raise AssertionError(f"launcher lost the filesystem selection or replaced existing assets on failure:\n{failure_output[-4000:]}")

    first_asset.unlink()
    second_asset.unlink()
    gathered_directory = root / "gathered"
    run_command([*volume_gatherer, LIT_INPUT, *(str(path) for path in individual_directories), LIT_OUTPUT, str(gathered_directory), LIT_CONFIGURATION, LIT_TESTS], root,)
    if read_volume(gathered_directory) != combined_payloads:
        raise AssertionError("gathering independent build outputs changed or dropped runtime payloads")

    write_sampler(first_asset, LIT_NEAREST)
    run_command([str(args.asset_builder), *build_options, LIT_INPUT, str(first_asset), LIT_OUTPUT, str(combined_directory)], root,)
    refreshed_directory = root / "refreshed"
    run_command([*volume_gatherer, LIT_INPUT, str(combined_directory), LIT_OUTPUT, str(refreshed_directory)], root,)
    refreshed_payloads = read_volume(refreshed_directory)
    if set(refreshed_payloads) != set(read_artifacts(individual_directories[0])) or sampler_filters(refreshed_payloads) != [0]:
        raise AssertionError("gathering a rebuilt directory retained stale assets or an old runtime payload")

    for rejected in ("", "x" * 256, bad_filesystem):
        run_command([str(args.asset_gatherer), LIT_INPUT, str(combined_directory), LIT_OUTPUT, str(gathered_directory), LIT_FILESYSTEM, rejected], root, failure=True)
        if read_volume(gathered_directory) != combined_payloads:
            raise AssertionError("invalid filesystem selection changed a published volume")

    conflict_asset = second_root / LIT_SAMPLERS / "first.nwb"
    write_sampler(conflict_asset, LIT_LINEAR)
    conflict_directory = root / "conflict artifacts"
    run_command([str(args.asset_builder), *build_options, LIT_INPUT, str(conflict_asset), LIT_OUTPUT, str(conflict_directory)], root,)
    run_command([*volume_gatherer, LIT_INPUT, str(conflict_directory), str(combined_directory), LIT_OUTPUT, str(gathered_directory)], root, failure=True,)
    if read_volume(gathered_directory) != combined_payloads:
        raise AssertionError("conflicting duplicate assets changed an already published volume")

    run_command([*volume_gatherer, LIT_INPUT, str(root / "missing.nwba"), LIT_OUTPUT, str(gathered_directory)], root, failure=True,)
    if read_volume(gathered_directory) != combined_payloads:
        raise AssertionError("a missing gather input changed an already published volume")

    run_command([sys.executable, str(args.pipeline_launcher), LIT_SKIP_BUILD, *build_options, LIT_INPUT, str(first_asset), LIT_DEPENDENCY_COMPUTER, str(args.dependency_computer), LIT_ASSET_BUILDER, str(args.asset_builder), LIT_ASSET_GATHERER, str(args.asset_gatherer),
         LIT_OUTPUT, str(cooked_directory), LIT_ASSET_TYPE, ASSET_TYPE_SENTINEL], root, failure=True,)
    if read_volume(cooked_directory) != combined_payloads:
        raise AssertionError("a failed build stage did not preserve the previously cooked volume")

    failure_output = run_command([sys.executable, str(args.pipeline_launcher), LIT_SKIP_BUILD, *build_options, LIT_INPUT, str(first_asset), LIT_DEPENDENCY_COMPUTER, str(args.dependency_computer), LIT_ASSET_BUILDER, str(args.asset_builder), LIT_ASSET_GATHERER, str(args.asset_gatherer),
         LIT_OUTPUT, str(cooked_directory), LIT_ASSET_TYPE, LIT_EMPTY_ASSET_TYPE], root, failure=True,)
    if "unsupported --asset-type ''" not in failure_output:
        raise AssertionError(f"pipeline launcher accepted or replaced an explicitly empty domain:\n{failure_output[-4000:]}")
    if read_volume(cooked_directory) != combined_payloads:
        raise AssertionError("an empty launcher build domain changed the previously cooked volume")

    invalid_path = root / "invalid-metadata.nwba"
    token = name_token(name_hash)
    for label, flags, source, spelling in (
        ("empty virtual path", 0, b"", b""),
        ("mismatched virtual path", 0, b"", b"project/samplers/different"),
        ("embedded null", 0, b"", b"project/samplers/first\0unexpected"),
        ("mismatched identifier", 0, b"", name_token(bytes(64))),
        ("unknown flags", 2, b"", token),
        ("unknown standalone flags", 3, b"cache", token),
        ("missing cache source", 1, b"", token),
        ("embedded null in cache source", 1, b"cache\0source", token),
        ("unexpected cache source", 0, b"cache", token),
    ):
        invalid_path.write_bytes(encode_artifact_bytes(flags, bytes(32), source, [(0, bytes(64), name_hash, spelling, b"other")]))
        diagnostic = run_command([*volume_gatherer, LIT_INPUT, str(invalid_path), LIT_OUTPUT, str(gathered_directory)], root, failure=True)
        if "invalid built asset" not in diagnostic or read_volume(gathered_directory) != combined_payloads:
            raise AssertionError(f"the gatherer failed to reject {label} atomically")

    corrupt_path = root / "corrupt.nwba"
    artifact_bytes = bytearray(read_manifest_artifact_paths(combined_directory)[0].read_bytes())
    artifact_bytes[-1] ^= 0x01
    corrupt_path.write_bytes(artifact_bytes)
    run_command([*volume_gatherer, LIT_INPUT, str(corrupt_path), LIT_OUTPUT, str(gathered_directory)], root, failure=True,)
    if read_volume(gathered_directory) != combined_payloads:
        raise AssertionError("a corrupt gather input changed an already published volume")

    moved_directory = root / "copied artifacts"
    shutil.copytree(combined_directory, moved_directory)
    for artifact in combined_directory.glob(LIT_NWBA):
        artifact.unlink()
    moved_volume_directory = root / "copied-volume"
    run_command([*volume_gatherer, LIT_INPUT, str(moved_directory), LIT_OUTPUT, str(moved_volume_directory)], root,)
    if read_volume(moved_volume_directory) != refreshed_payloads:
        raise AssertionError("copied build outputs still depended on their original artifact directory")

    run_discovery_failures(args, root, first_asset.parent, cooked_directory)

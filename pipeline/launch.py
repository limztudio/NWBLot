#!/usr/bin/env python3
"""Build NWB assets and publish them with the selected filesystem."""

from __future__ import annotations

import argparse
from pathlib import Path
import subprocess
import sys
import tempfile
from typing import Sequence


REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))

from launcher.build import BuildController  # noqa: E402
from launcher.cli import LauncherCli  # noqa: E402
from launcher.cmake_settings import CmakeSettings  # noqa: E402
from launcher.host import HostProbe  # noqa: E402
from launcher.models import LaunchSettings  # noqa: E402
from launcher.constants import DEFAULT_DOMAIN  # noqa: E402


TARGET = "nwb_pipeline"
DEFAULT_GATHERER_TARGET = "nwb_asset_gatherer"
EXIT_SUCCESS = 0
EXIT_FAILURE = 1
TEXT_ENCODING = "utf-8"
MAIN_ENTRY = "__main__"
INPUT_LIST_LINE_END = "\n"
ASSET_EXTENSION = ".nwb"
INPUT_LIST_NAME = "inputs.list"
SHADER_LIST_NAME = "adhd_shaders.list"
SHADER_DEPENDENCIES_LIST_NAME = "shader_dependencies.list"
SHADER_COMPOSITION_MANIFEST_NAME = "shader_composition.manifest"
ASSET_CACHE_DIRECTORY = "__asset_cache"
ACTION_EXTEND = "extend"
OPTION_OUTPUT_SHORT = "-o"
OPTION_OUTPUT = "--output"
OPTION_ASSET_ROOT = "--asset-root"
OPTION_LOGIC_ROOT = "--logic-root"
OPTION_SUBSYSTEM_ROOT = "--subsystem-root"
OPTION_SHADER_ROOT = "--shader-root"
OPTION_CONFIGURATION = "--configuration"
OPTION_ASSET_TYPE = "--asset-type"
OPTION_FILESYSTEM = "--filesystem"
OPTION_LIST_FILESYSTEMS = "--list-filesystems"
OPTION_INPUT_LIST = "--input-list"
OPTION_SHADER_LIST = "--shader-list"
OPTION_SHADER_COMPOSITION_MANIFEST = "--shader-composition-manifest"
OPTION_REPO_ROOT = "--repo-root"
OPTION_DEPFILE = "--depfile"
OPTION_DEPFILE_TARGET = "--depfile-target"


def make_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    LauncherCli.add_build_options(parser)
    parser.add_argument(OPTION_ASSET_ROOT, type=Path, action=ACTION_EXTEND, nargs="+", help="Asset root directories. Required when cooking")
    parser.add_argument(OPTION_LOGIC_ROOT, action=ACTION_EXTEND, nargs="+", help="Logic script root directories")
    parser.add_argument(OPTION_SUBSYSTEM_ROOT, action=ACTION_EXTEND, nargs="+", help="Subsystem script root directories")
    parser.add_argument(OPTION_SHADER_ROOT, action=ACTION_EXTEND, nargs="+", help="Shader script root directories")
    parser.add_argument("--input", type=Path, action=ACTION_EXTEND, nargs="+", help="Explicit .nwb files or directories; defaults to the project.nwb root manifest")
    parser.add_argument(OPTION_SHADER_LIST, type=Path, action=ACTION_EXTEND, nargs="+", help="Optional newline-separated code-owned ADHD shader source list(s) (defaults to <build_dir>/adhd_shaders.list when present)")
    parser.add_argument(OPTION_OUTPUT_SHORT, OPTION_OUTPUT, type=Path, help="Output directory. Required when cooking")
    parser.add_argument("--build-directory", type=Path, help="Directory for build manifest and project-scoped .nwba artifacts")
    parser.add_argument(OPTION_DEPFILE, type=Path, help="Optional Makefile/Ninja depfile capturing cooked .nwb and shader dependencies")
    parser.add_argument(OPTION_DEPFILE_TARGET, help="Target path recorded inside --depfile (defaults to --output)")
    parser.add_argument(OPTION_CONFIGURATION, help="Asset configuration label; defaults to the selected --config")
    parser.add_argument(OPTION_ASSET_TYPE, default="graphics")
    filesystem = parser.add_mutually_exclusive_group()
    filesystem.add_argument(OPTION_FILESYSTEM, metavar="NAME", help="Choose a filesystem from --list-filesystems. Required when several are available")
    filesystem.add_argument(OPTION_LIST_FILESYSTEMS, action="store_true", help="List available filesystems without building assets")
    parser.add_argument("--tool-directory", type=Path, help="Directory containing the three built pipeline executables")
    parser.add_argument("--dependency-computer", type=Path)
    parser.add_argument("--asset-builder", type=Path)
    gatherer = parser.add_mutually_exclusive_group()
    gatherer.add_argument("--asset-gatherer", type=Path, help="Use an existing project gatherer executable")
    gatherer.add_argument("--asset-gatherer-target", help="Build and run this project CMake gatherer target")
    return parser


def parse_arguments(argv: Sequence[str]) -> argparse.Namespace:
    parser = make_parser()
    options = parser.parse_args(argv)
    if not options.list_filesystems and (options.asset_root is None or options.output is None):
        parser.error("provide --asset-root and --output to cook assets, or use --list-filesystems")
    if options.list_filesystems and any(value is not None for value in (options.input, options.output, options.asset_root, options.logic_root, options.subsystem_root, options.shader_root, options.build_directory, options.depfile, options.depfile_target, options.shader_list)):
        parser.error("--list-filesystems cannot be combined with asset inputs or outputs")
    return options


def resolve_path(root: Path, path: Path) -> Path:
    return (path if path.is_absolute() else root / path).resolve()


def pipeline_tools(options: argparse.Namespace, settings: LaunchSettings) -> list[tuple[str, Path | None]]:
    def tool(target: str, explicit: Path | None) -> tuple[str, Path | None]:
        if explicit is None and options.tool_directory is not None:
            name = HostProbe.target_default_executable_base_name(target)
            explicit = resolve_path(settings.root, options.tool_directory) / HostProbe.executable_name(name, settings.platform_name)
        return target, explicit

    target = options.asset_gatherer_target
    if target is not None and not target.strip():
        raise ValueError("--asset-gatherer-target requires a nonempty target name")
    gatherer = (target, None) if target else tool(DEFAULT_GATHERER_TARGET, options.asset_gatherer)
    if options.list_filesystems:
        return [gatherer]
    return [tool("nwb_dependency_computer", options.dependency_computer), tool("nwb_asset_builder", options.asset_builder), gatherer]


def resolve_tools(specs: Sequence[tuple[str, Path | None]], settings: LaunchSettings, dry_run: bool) -> tuple[Path, ...]:
    tools = []
    for target, explicit in specs:
        candidate = BuildController.resolve_executable_path(settings, target, explicit, None, dry_run)
        if not dry_run and not candidate.is_file():
            raise ValueError(f"Pipeline executable does not exist: {candidate}")
        tools.append(candidate)
    return tuple(tools)


def resolve_inputs(roots: list[Path], inputs: list[Path] | None, repo_root: Path) -> list[Path]:
    for root in roots:
        if not root.is_dir():
            raise ValueError(f"Asset root is not a directory: {root}")
    if inputs is None:
        return []

    resolved: list[Path] = []
    for value in inputs:
        candidate = resolve_path(repo_root, value)
        if not candidate.is_dir() and not (candidate.is_file() and candidate.suffix.lower() == ASSET_EXTENSION):
            raise ValueError(f"Input is not a .nwb file or directory: {candidate}")
        resolved.append(candidate)
    return resolved


def resolve_script_roots(repo_root: Path, raw_specs: list[str] | None, option_name: str) -> list[str]:
    if raw_specs is None:
        return []
    resolved: list[str] = []
    for raw_spec in raw_specs:
        dir_text = raw_spec.strip()
        if not dir_text or "=" in dir_text:
            raise ValueError(f"Invalid {option_name} directory (expected plain directory path without '='): {raw_spec}")
        resolved.append(str(resolve_path(repo_root, Path(dir_text))))
    return resolved


def resolve_logic_roots(repo_root: Path, raw_specs: list[str] | None) -> list[str]:
    return resolve_script_roots(repo_root, raw_specs, OPTION_LOGIC_ROOT)


def resolve_subsystem_roots(repo_root: Path, raw_specs: list[str] | None) -> list[str]:
    return resolve_script_roots(repo_root, raw_specs, OPTION_SUBSYSTEM_ROOT)


def resolve_shader_roots(repo_root: Path, raw_specs: list[str] | None) -> list[str]:
    return resolve_script_roots(repo_root, raw_specs, OPTION_SHADER_ROOT)


def write_inputs(path: Path, values: list[Path]) -> None:
    lines = []
    for value in values:
        spelling = str(value)
        if INPUT_LIST_LINE_END in spelling or "\r" in spelling:
            raise ValueError("Asset paths must not contain newlines")
        lines.append(spelling + INPUT_LIST_LINE_END)
    path.write_text("".join(lines), encoding=TEXT_ENCODING, newline=INPUT_LIST_LINE_END)


def run_stage(executable: Path, arguments: list[str], repo_root: Path) -> None:
    print(f"pipeline: {executable.stem}", flush=True)
    subprocess.run([str(executable), *arguments], cwd=repo_root, check=True)


def pipeline_commands(
    options: argparse.Namespace,
    repo_root: Path,
    roots: list[Path],
    logic_roots: list[str],
    subsystem_roots: list[str],
    shader_roots: list[str],
    shader_lists: list[Path],
    output: Path,
    built: Path,
    configuration: str,
    tools: tuple[Path, Path, Path],
    workspace: Path,
) -> list[tuple[Path, list[str]]]:
    dependency, builder, gatherer = tools
    dependency_list = workspace / "dependencies.list"
    dependency_arguments = [OPTION_REPO_ROOT, str(repo_root), OPTION_OUTPUT, str(dependency_list)]
    if options.input is not None:
        initial_list = workspace / INPUT_LIST_NAME
        dependency_arguments.extend([OPTION_INPUT_LIST, str(initial_list)])
    for root in roots:
        dependency_arguments.extend([OPTION_ASSET_ROOT, str(root)])
    for logic_root in logic_roots:
        dependency_arguments.extend([OPTION_LOGIC_ROOT, logic_root])
    for subsystem_root in subsystem_roots:
        dependency_arguments.extend([OPTION_SUBSYSTEM_ROOT, subsystem_root])
    for shader_root in shader_roots:
        dependency_arguments.extend([OPTION_SHADER_ROOT, shader_root])
    builder_arguments = [OPTION_INPUT_LIST, str(dependency_list), OPTION_REPO_ROOT, str(repo_root), OPTION_OUTPUT, str(built), OPTION_ASSET_TYPE, options.asset_type,]
    for root in roots:
        builder_arguments.extend([OPTION_ASSET_ROOT, str(root)])
    for logic_root in logic_roots:
        builder_arguments.extend([OPTION_LOGIC_ROOT, logic_root])
    for subsystem_root in subsystem_roots:
        builder_arguments.extend([OPTION_SUBSYSTEM_ROOT, subsystem_root])
    for shader_root in shader_roots:
        builder_arguments.extend([OPTION_SHADER_ROOT, shader_root])
    for shader_list in shader_lists:
        builder_arguments.extend([OPTION_SHADER_LIST, str(shader_list)])
    gatherer_arguments = [OPTION_INPUT_LIST, str(built / "assets.list"), OPTION_OUTPUT, str(output)]
    if options.filesystem is not None:
        gatherer_arguments.extend([OPTION_FILESYSTEM, options.filesystem])
    if configuration:
        builder_arguments.extend([OPTION_CONFIGURATION, configuration])
        gatherer_arguments.extend([OPTION_CONFIGURATION, configuration])
    return [(dependency, dependency_arguments), (builder, builder_arguments), (gatherer, gatherer_arguments),]


def escape_depfile_path(path_text: str) -> str:
    return path_text.replace("\\", "/").replace("$", "$$").replace(" ", "\\ ")


def write_cook_depfile(depfile: Path, target_text: str, repo_root: Path, dependency_list: Path, shader_dependency_list: Path, shader_lists: list[Path]) -> None:
    deps: set[str] = set()
    for list_file in (dependency_list, shader_dependency_list):
        if list_file.is_file():
            for raw_line in list_file.read_text(encoding=TEXT_ENCODING).splitlines():
                line = raw_line.strip()
                if not line:
                    continue
                resolved = resolve_path(repo_root, Path(line))
                deps.add(resolved.as_posix())
    for sl in shader_lists:
        deps.add(sl.resolve().as_posix())
    sorted_deps = " ".join(escape_depfile_path(p) for p in sorted(deps))
    content = f"{escape_depfile_path(target_text)}: {sorted_deps}\n" if sorted_deps else f"{escape_depfile_path(target_text)}:\n"
    depfile.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile("w", encoding=TEXT_ENCODING, newline="\n", dir=depfile.parent, delete=False) as tmp:
        tmp.write(content)
        tmp_path = Path(tmp.name)
    tmp_path.replace(depfile)


def cook(options: argparse.Namespace) -> None:
    settings = CmakeSettings.resolve_launch_settings(options, DEFAULT_DOMAIN)
    repo_root = settings.root
    roots = [resolve_path(repo_root, root) for root in options.asset_root or []]
    logic_roots = resolve_logic_roots(repo_root, options.logic_root)
    subsystem_roots = resolve_subsystem_roots(repo_root, options.subsystem_root)
    shader_roots = resolve_shader_roots(repo_root, options.shader_root)
    inputs = resolve_inputs(roots, options.input, repo_root)
    env = BuildController.build_environment(options)
    specs = pipeline_tools(options, settings)
    targets = [target for target, explicit in specs if explicit is None]
    if not options.skip_build and targets:
        CmakeSettings.maybe_configure(options, settings, {"NWB_BUILD_PIPELINE": "ON"}, env)
        settings = CmakeSettings.refresh_launch_settings(settings, options.domain)
        if not options.list_filesystems and len(targets) == len(specs) and options.asset_gatherer_target is None:
            BuildController.build_target(options, settings, TARGET, env)
        else:
            BuildController.build_targets(options, settings, targets, env)
    tools = resolve_tools(specs, settings, options.dry_run)
    if options.list_filesystems:
        if options.dry_run:
            CmakeSettings.run_checked([tools[0], OPTION_LIST_FILESYSTEMS], repo_root, env, dry_run=True)
        else:
            run_stage(tools[0], [OPTION_LIST_FILESYSTEMS], repo_root)
        return

    configuration = settings.config if options.configuration is None else options.configuration
    output = resolve_path(repo_root, options.output)
    cache = repo_root / ASSET_CACHE_DIRECTORY
    explicit_built = resolve_path(repo_root, options.build_directory) if options.build_directory else None
    depfile_path = resolve_path(repo_root, options.depfile) if options.depfile is not None else None
    shader_lists: list[Path] = []
    if options.shader_list is not None:
        for raw_shader_list in options.shader_list:
            resolved_sl = resolve_path(repo_root, raw_shader_list)
            if not options.dry_run and not resolved_sl.is_file():
                raise ValueError(f"Shader list file does not exist: {resolved_sl}")
            if resolved_sl not in shader_lists:
                shader_lists.append(resolved_sl)
    else:
        candidate = settings.build_dir / SHADER_LIST_NAME
        if candidate.is_file():
            shader_lists.append(candidate)
    if options.dry_run:
        workspace = cache / "pipeline-dry-run"
        built = explicit_built or (workspace / "built")
        for executable, arguments in pipeline_commands(options, repo_root, roots, logic_roots, subsystem_roots, shader_roots, shader_lists, output, built, configuration, tools, workspace):
            CmakeSettings.run_checked([executable, *arguments], repo_root, env, dry_run=True)
        return

    cache.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="pipeline-", dir=cache) as temporary:
        workspace = Path(temporary)
        built = explicit_built or (workspace / "built")
        if options.input is not None:
            write_inputs(workspace / INPUT_LIST_NAME, inputs)
        for executable, arguments in pipeline_commands(options, repo_root, roots, logic_roots, subsystem_roots, shader_roots, shader_lists, output, built, configuration, tools, workspace):
            if executable == tools[2]:
                manifest_candidate = built / SHADER_COMPOSITION_MANIFEST_NAME
                if manifest_candidate.is_file():
                    arguments = [*arguments, OPTION_SHADER_COMPOSITION_MANIFEST, str(manifest_candidate)]
            run_stage(executable, arguments, repo_root)
        if depfile_path is not None:
            depfile_target = options.depfile_target if options.depfile_target else str(output)
            write_cook_depfile(depfile_path, depfile_target, repo_root, workspace / "dependencies.list", built / SHADER_DEPENDENCIES_LIST_NAME, shader_lists)


def main(argv: Sequence[str]) -> int:
    options = parse_arguments(argv)
    try:
        cook(options)
    except (OSError, ValueError) as error:
        print(f"pipeline: {error}", file=sys.stderr)
        return EXIT_FAILURE
    except subprocess.CalledProcessError as error:
        print(f"pipeline: {Path(error.cmd[0]).stem} failed with exit code {error.returncode}", file=sys.stderr)
        return EXIT_FAILURE
    return EXIT_SUCCESS


if __name__ == MAIN_ENTRY:
    raise SystemExit(main(sys.argv[1:]))

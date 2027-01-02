#!/usr/bin/env python3

from __future__ import annotations

import argparse
import json
import os
import re
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

from launcher.build import BuildController
from launcher.cmake_file_api import CmakeFileApi
from launcher.cmake_settings import CmakeSettings
from launcher.constants import (
    CONFIGURE_ALWAYS,
    CONFIGURE_NEVER,
    DEFAULT_DOMAIN,
    LAUNCHER_ARTIFACT_DIRECTORIES,
    LAUNCHER_SCRIPT_NAME,
    LOG_PREFIX,
    SOLUTION_CMAKE_ENGINE_DIR_VAR,
    SOLUTION_DEFAULT_FILESYSTEM,
    SOLUTION_DEFAULT_PROJECT_DIR,
    SOLUTION_DEFAULT_WINDOW_SIZE,
    SOLUTION_MANIFEST_NAME,
)
from launcher.discovery import LauncherDiscovery


@dataclass(frozen=True)
class SubsystemLinkSpec:
    whole_archive: Tuple[str, ...]
    link: Tuple[str, ...]


@dataclass(frozen=True)
class SolutionManifest:
    name: str
    target: str
    namespace: str
    subsystem_nickname: str
    engine_dir: str
    project_dir: Optional[str]
    filesystem: str
    window_title: str
    window_size: Tuple[int, int]
    subsystems: Tuple[str, ...]


@dataclass(frozen=True)
class PlannedFileWrite:
    path: Path
    content: str
    managed: bool
    action: str


ENGINE_SUBSYSTEM_SPECS: Dict[str, SubsystemLinkSpec] = {
    "renderer": SubsystemLinkSpec(
        whole_archive=("nwb_assets_material", "nwb_assets_shader", "nwb_assets_texture", "nwb_assets_sampler", "nwb_assets_graphics", "nwb_subsystem_renderer"),
        link=("nwb_ecs_render",),
    ),
    "mesh": SubsystemLinkSpec(
        whole_archive=("nwb_assets_mesh", "nwb_assets_model", "nwb_subsystem_mesh"),
        link=("nwb_ecs_mesh", "nwb_ecs_model", "nwb_ecs_model_renderer"),
    ),
    "skinning": SubsystemLinkSpec(
        whole_archive=("nwb_assets_skeleton", "nwb_subsystem_skinning"),
        link=("nwb_ecs_skeleton", "nwb_ecs_mesh_skinning"),
    ),
    "physics": SubsystemLinkSpec(
        whole_archive=("nwb_assets_physics", "nwb_subsystem_physics"),
        link=("nwb_ecs_physics", "nwb_ecs_mesh_soft_body"),
    ),
    "ui": SubsystemLinkSpec(
        whole_archive=("nwb_assets_ui_skin", "nwb_assets_font", "nwb_assets_font_atlas", "nwb_subsystem_ui"),
        link=("nwb_ecs_ui", "nwb_ui_widgets"),
    ),
    "particles": SubsystemLinkSpec(
        whole_archive=("nwb_assets_particles", "nwb_subsystem_particles"),
        link=("nwb_ecs_particles",),
    ),
    "audio": SubsystemLinkSpec(
        whole_archive=("nwb_assets_audio", "nwb_subsystem_audio"),
        link=("nwb_audio_effects", "nwb_ecs_audio"),
    ),
    "csg": SubsystemLinkSpec(
        whole_archive=("nwb_subsystem_csg",),
        link=("nwb_assets_csg", "nwb_ecs_csg"),
    ),
}

DEFAULT_SUBSYSTEMS = ("renderer", "mesh")
BASE_WHOLE_ARCHIVE_TARGETS = ("nwb_assets_scene",)
BASE_LINK_TARGETS = ("nwb_common", "nwb_alloc", "nwb_loader", "nwb_ecs_scene")
VOLUME_FILESYSTEM_TARGET = "nwb_fs_volume"
PARTICLE_PHYSICS_LINK_TARGET = "nwb_particle_physics"

RESERVED_TARGET_NAMES = frozenset(("all", "clean", "install", "test", "package", "testbed", "global_foundation", "help"))
RESERVED_SCRIPT_NICKNAMES = frozenset(("asset_bunch", "metadata", "scene", "entity", "prefab", "project", "logic", "subsystem"))
ENGINE_SUBSYSTEM_NICKNAMES = frozenset(("renderer", "mesh", "deferred", "bvh", "shadow", "gi", "reflection", "transparent", "refractive", "skinning", "physics", "ui", "particles", "audio", "csg"))
RESERVED_SUBSYSTEM_NICKNAMES = RESERVED_SCRIPT_NICKNAMES | ENGINE_SUBSYSTEM_NICKNAMES
GENERATED_PRESET_DOMAINS = frozenset(("full", "namesym"))
COOLSTUFF_DIR_NAME = "CoolStuff"
SOLUTION_CMAKE_COOLSTUFF_VAR = "NWB_BUILD_COOLSTUFF_PROJECTS"

CATALOG_MANIFEST_KEYS = frozenset((
    "name",
    "target",
    "namespace",
    "subsystem_nickname",
    "engine_dir",
    "filesystem",
    "window_title",
    "window_size",
    "subsystems",
))
EXTERNAL_MANIFEST_KEYS = CATALOG_MANIFEST_KEYS | frozenset(("project_dir",))

NAME_PATTERN = re.compile(r"[A-Za-z][A-Za-z0-9_]*")
TARGET_PATTERN = re.compile(r"[a-z][a-z0-9_]*")
NAMESPACE_PATTERN = re.compile(r"[A-Za-z_][A-Za-z0-9_]*(::[A-Za-z_][A-Za-z0-9_]*)*")
SUBSYSTEM_NICKNAME_PATTERN = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
FILESYSTEM_PATTERN = re.compile(r"[a-z][a-z0-9]*(_[a-z0-9]+)*")
PROJECT_DIR_SEGMENT_PATTERN = re.compile(r"[A-Za-z0-9._-]+")
UNSAFE_CMAKE_CHARS = ("\x00", "\r", "\n", '"', ";")
MAX_SUBSYSTEM_NICKNAME_LENGTH = 127
WINDOW_EXTENT_MAX = 65535
TEXT_ENCODING = "utf-8"
CRLF = "\r\n"


def _check_safe_cmake_text(value: str, label: str) -> str:
    for ch in UNSAFE_CMAKE_CHARS:
        if ch in value:
            raise SystemExit(f"invalid {label}: contains unsupported character")
    return value


def _derive_project_name(directory_name: str) -> str:
    tokens = [token for token in re.split(r"[^A-Za-z0-9]+", directory_name) if token]
    if not tokens:
        return "NwbApp"
    joined = "".join(token[0].upper() + token[1:] for token in tokens)
    if not joined[0].isalpha():
        joined = "App" + joined
    return joined


def _derive_target_name(project_name: str) -> str:
    snake = re.sub(r"([A-Z]+)([A-Z][a-z])", r"\1_\2", project_name)
    snake = re.sub(r"([a-z0-9])([A-Z])", r"\1_\2", snake)
    snake = re.sub(r"[^a-z0-9]+", "_", snake.lower()).strip("_")
    if not snake or not snake[0].isalpha():
        snake = "app_" + snake if snake else "app"
    if snake.startswith("nwb_"):
        snake = "app_" + snake
    if snake in RESERVED_TARGET_NAMES:
        snake = f"{snake}_app"
    return snake


def _derive_subsystem_nickname(target: str) -> str:
    if target in RESERVED_SUBSYSTEM_NICKNAMES:
        return f"{target}_app"
    return target


def _derive_subsystem_class_name(project_name: str) -> str:
    if project_name.endswith("Subsystem"):
        return project_name
    return f"{project_name}Subsystem"


def _validate_project_name(value: str) -> str:
    if not NAME_PATTERN.fullmatch(value):
        raise SystemExit(f"invalid solution name '{value}'; expected identifier matching [A-Za-z][A-Za-z0-9_]*")
    return value


def _validate_target_name(value: str) -> str:
    if not TARGET_PATTERN.fullmatch(value):
        raise SystemExit(f"invalid target name '{value}'; expected lowercase snake_case identifier")
    if value.startswith("nwb_"):
        raise SystemExit(f"invalid target name '{value}'; user targets must not start with 'nwb_'")
    if value in RESERVED_TARGET_NAMES:
        raise SystemExit(f"invalid target name '{value}'; conflicts with a reserved CMake target")
    return value


def _validate_namespace(value: str) -> str:
    if not NAMESPACE_PATTERN.fullmatch(value):
        raise SystemExit(f"invalid namespace '{value}'; expected C++ identifier segments separated by '::'")
    return value


def _validate_subsystem_nickname(value: str) -> str:
    if len(value) > MAX_SUBSYSTEM_NICKNAME_LENGTH or not SUBSYSTEM_NICKNAME_PATTERN.fullmatch(value):
        raise SystemExit(f"invalid subsystem nickname '{value}'")
    if value in RESERVED_SUBSYSTEM_NICKNAMES:
        raise SystemExit(f"invalid subsystem nickname '{value}'; conflicts with a reserved or engine subsystem nickname")
    return value


def _validate_filesystem(value: str) -> str:
    if not FILESYSTEM_PATTERN.fullmatch(value):
        raise SystemExit(f"invalid filesystem name '{value}'; expected lower_snake_case")
    return value


def _validate_project_dir(value: str) -> str:
    _check_safe_cmake_text(value, "project directory")
    normalized = value.replace("\\", "/").strip("/")
    if not normalized:
        raise SystemExit("invalid --project-dir: must not be empty")
    raw_path = Path(normalized)
    if raw_path.is_absolute() or ":" in normalized:
        raise SystemExit(f"invalid --project-dir '{value}': must be a relative subdirectory")
    parts = [part for part in normalized.split("/") if part]
    for part in parts:
        if part in (".", "..") or not PROJECT_DIR_SEGMENT_PATTERN.fullmatch(part):
            raise SystemExit(f"invalid --project-dir '{value}': contains unsupported path segment '{part}'")
    if parts[0].lower() == "impl":
        raise SystemExit(f"invalid --project-dir '{value}': top-level 'impl' is reserved for engine assets")
    return "/".join(parts)


def _validate_window_title(value: str) -> str:
    if not value or not value.strip():
        raise SystemExit("window title must not be empty")
    for ch in UNSAFE_CMAKE_CHARS:
        if ch in value:
            raise SystemExit("window title contains unsupported characters")
    if any(ord(ch) < 0x20 for ch in value):
        raise SystemExit("window title contains control characters")
    return value


def _validate_window_size(value: object) -> Tuple[int, int]:
    if not isinstance(value, (list, tuple)) or len(value) != 2:
        raise SystemExit("window_size must be a 2-element integer array [width, height]")
    width, height = value
    if isinstance(width, bool) or isinstance(height, bool) or not isinstance(width, int) or not isinstance(height, int):
        raise SystemExit("window_size elements must be integers")
    if not (1 <= width <= WINDOW_EXTENT_MAX and 1 <= height <= WINDOW_EXTENT_MAX):
        raise SystemExit(f"window_size dimensions must be between 1 and {WINDOW_EXTENT_MAX}")
    return (width, height)


def _validate_subsystems(values: Sequence[str]) -> Tuple[str, ...]:
    if not values:
        raise SystemExit("at least one engine subsystem is required")
    selected = set()
    for item in values:
        if not isinstance(item, str) or item not in ENGINE_SUBSYSTEM_SPECS:
            valid = ", ".join(ENGINE_SUBSYSTEM_SPECS)
            raise SystemExit(f"unknown engine subsystem '{item}' (valid: {valid})")
        selected.add(item)
    return tuple(name for name in ENGINE_SUBSYSTEM_SPECS if name in selected)


def _resolve_engine_dir_string(solution_root: Path, engine_root: Path) -> str:
    try:
        relative = os.path.relpath(engine_root, solution_root)
    except ValueError:
        return engine_root.as_posix()
    return Path(relative).as_posix()


def _check_unmanaged_existing_solution(solution_root: Path, is_catalog: bool) -> None:
    if not solution_root.exists() or (solution_root / SOLUTION_MANIFEST_NAME).exists():
        return
    managed_names = ("CMakeLists.txt", LAUNCHER_SCRIPT_NAME) if is_catalog else ("CMakeLists.txt", "CMakePresets.json", LAUNCHER_SCRIPT_NAME)
    existing_managed = [name for name in managed_names if (solution_root / name).exists()]
    if existing_managed:
        raise SystemExit(
            f"solution path '{solution_root}' already contains unmanaged project files ({', '.join(existing_managed)}) without '{SOLUTION_MANIFEST_NAME}'"
        )


def _validate_solution_destination(solution_root: Path, engine_root: Path) -> bool:
    if solution_root.exists() and not solution_root.is_dir():
        raise SystemExit(f"solution path '{solution_root}' exists and is not a directory")
    if solution_root == engine_root:
        raise SystemExit(f"solution path '{solution_root}' must not be NWBLot engine root '{engine_root}'")
    if not solution_root.is_relative_to(engine_root):
        _check_unmanaged_existing_solution(solution_root, False)
        return False

    coolstuff_root = (engine_root / COOLSTUFF_DIR_NAME).resolve()
    if solution_root.parent != coolstuff_root:
        raise SystemExit(f"solution path '{solution_root}' inside NWBLot engine root '{engine_root}' must be a direct subdirectory of '{COOLSTUFF_DIR_NAME}/'")
    if solution_root.name in LAUNCHER_ARTIFACT_DIRECTORIES:
        raise SystemExit(f"solution path '{solution_root}' conflicts with reserved artifact directory '{solution_root.name}'")

    coolstuff_launcher = coolstuff_root / LAUNCHER_SCRIPT_NAME
    if not coolstuff_launcher.is_file():
        raise SystemExit(f"missing category launcher: {coolstuff_launcher}")

    launch_script = solution_root / LAUNCHER_SCRIPT_NAME
    command = LauncherDiscovery.validate_launch_command(
        LauncherDiscovery.launch_command_from_directory(launch_script),
        launch_script,
    )
    existing_launchers = LauncherDiscovery.discover_repo_launchers(engine_root)
    existing = existing_launchers.get(command)
    if existing is not None and (engine_root / existing.script).resolve() != launch_script.resolve():
        raise SystemExit(f"solution path '{solution_root}' conflicts with existing launcher command '{command}' ({existing.script})")
    _check_unmanaged_existing_solution(solution_root, True)
    return True


def _load_existing_manifest(manifest_path: Path, is_catalog: bool) -> Dict[str, object]:
    if manifest_path.is_dir():
        raise SystemExit(f"invalid solution manifest path '{manifest_path}': expected a file")
    if not manifest_path.exists():
        return {}
    try:
        raw_text = manifest_path.read_text(encoding=TEXT_ENCODING)
        data = json.loads(raw_text)
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as error:
        raise SystemExit(f"failed to read solution manifest '{manifest_path}': {error}") from error
    if not isinstance(data, dict):
        raise SystemExit(f"invalid solution manifest '{manifest_path}': expected JSON object")
    allowed_keys = CATALOG_MANIFEST_KEYS if is_catalog else EXTERNAL_MANIFEST_KEYS
    unknown_keys = sorted(set(data) - allowed_keys)
    if unknown_keys:
        raise SystemExit(f"invalid solution manifest '{manifest_path}': unknown keys {', '.join(unknown_keys)}")
    missing_keys = sorted(allowed_keys - set(data))
    if missing_keys:
        raise SystemExit(f"invalid solution manifest '{manifest_path}': missing keys {', '.join(missing_keys)}")
    string_keys = ("name", "target", "namespace", "subsystem_nickname", "engine_dir", "filesystem", "window_title")
    if not is_catalog:
        string_keys = (*string_keys, "project_dir")
    for string_key in string_keys:
        if not isinstance(data[string_key], str):
            raise SystemExit(f"invalid solution manifest '{manifest_path}': '{string_key}' must be a string")
    if not isinstance(data["subsystems"], list):
        raise SystemExit(f"invalid solution manifest '{manifest_path}': 'subsystems' must be an array")
    return data


def _build_manifest(args: argparse.Namespace, solution_root: Path, engine_root: Path, existing: Dict[str, object], is_catalog: bool) -> SolutionManifest:
    default_name = _derive_project_name(solution_root.name)
    raw_name = args.name if args.name is not None else (existing["name"] if existing else default_name)
    name = _validate_project_name(str(raw_name))

    default_target = _derive_target_name(name)
    raw_target = args.target if args.target is not None else (existing["target"] if existing else default_target)
    target = _validate_target_name(str(raw_target))

    default_namespace = f"NWB::Projects::{name}"
    raw_namespace = args.namespace if args.namespace is not None else (existing["namespace"] if existing else default_namespace)
    namespace = _validate_namespace(str(raw_namespace))

    raw_nickname = existing["subsystem_nickname"] if existing else _derive_subsystem_nickname(target)
    subsystem_nickname = _validate_subsystem_nickname(str(raw_nickname))

    if is_catalog:
        if args.project_dir is not None:
            raise SystemExit(f"invalid --project-dir '{args.project_dir}': CoolStuff catalog projects always use a flat layout")
        project_dir: Optional[str] = None
    else:
        raw_project_dir = args.project_dir if args.project_dir is not None else (existing["project_dir"] if existing else SOLUTION_DEFAULT_PROJECT_DIR)
        project_dir = _validate_project_dir(str(raw_project_dir))

    raw_filesystem = args.filesystem if args.filesystem is not None else (existing["filesystem"] if existing else SOLUTION_DEFAULT_FILESYSTEM)
    filesystem = _validate_filesystem(str(raw_filesystem))

    raw_title = args.window_title if args.window_title is not None else (existing["window_title"] if existing else name)
    window_title = _validate_window_title(str(raw_title))

    raw_size = existing["window_size"] if existing else list(SOLUTION_DEFAULT_WINDOW_SIZE)
    window_size = _validate_window_size(raw_size)

    raw_subsystems = args.subsystems if args.subsystems is not None else (existing["subsystems"] if existing else list(DEFAULT_SUBSYSTEMS))
    subsystems = _validate_subsystems(raw_subsystems)

    engine_dir = _check_safe_cmake_text(_resolve_engine_dir_string(solution_root, engine_root), "engine directory")

    if not is_catalog:
        assert project_dir is not None
        project_abs = (solution_root / project_dir).resolve()
        if project_abs == engine_root or engine_root.is_relative_to(project_abs) or (engine_root.is_relative_to(solution_root) and project_abs.is_relative_to(engine_root)):
            raise SystemExit(f"project directory '{project_dir}' overlaps engine directory '{engine_root}'")

    return SolutionManifest(
        name=name,
        target=target,
        namespace=namespace,
        subsystem_nickname=subsystem_nickname,
        engine_dir=engine_dir,
        project_dir=project_dir,
        filesystem=filesystem,
        window_title=window_title,
        window_size=window_size,
        subsystems=subsystems,
    )


def _render_manifest_json(manifest: SolutionManifest, is_catalog: bool) -> str:
    payload: Dict[str, object] = {
        "name": manifest.name,
        "target": manifest.target,
        "namespace": manifest.namespace,
        "subsystem_nickname": manifest.subsystem_nickname,
        "engine_dir": manifest.engine_dir,
    }
    if not is_catalog:
        assert manifest.project_dir is not None
        payload["project_dir"] = manifest.project_dir
    payload.update({
        "filesystem": manifest.filesystem,
        "window_title": manifest.window_title,
        "window_size": list(manifest.window_size),
        "subsystems": list(manifest.subsystems),
    })
    return json.dumps(payload, indent=2) + "\n"


def _render_root_cmake(manifest: SolutionManifest) -> str:
    if Path(manifest.engine_dir).is_absolute():
        engine_dir_lines = [
            f'set({SOLUTION_CMAKE_ENGINE_DIR_VAR} "{manifest.engine_dir}" CACHE PATH "Path to the NWBLot engine repository.")',
        ]
    else:
        engine_dir_lines = [
            f'get_filename_component(_nwb_default_engine_dir "${{CMAKE_CURRENT_LIST_DIR}}/{manifest.engine_dir}" ABSOLUTE)',
            f'set({SOLUTION_CMAKE_ENGINE_DIR_VAR} "${{_nwb_default_engine_dir}}" CACHE PATH "Path to the NWBLot engine repository.")',
            "unset(_nwb_default_engine_dir)",
        ]
    return "\n".join([
        "cmake_minimum_required(VERSION 3.25)",
        "",
        f"project({manifest.name} LANGUAGES C CXX)",
        "",
        *engine_dir_lines,
        f'if(NOT EXISTS "${{{SOLUTION_CMAKE_ENGINE_DIR_VAR}}}/CMakeLists.txt")',
        f'    message(FATAL_ERROR "NWBLot engine repository not found at \'${{{SOLUTION_CMAKE_ENGINE_DIR_VAR}}}\'. Set {SOLUTION_CMAKE_ENGINE_DIR_VAR} or run \'python -m launcher solution\'.")',
        "endif()",
        "",
        'option(NWB_BUILD_TESTBED "Build the engine testbed app." OFF)',
        f'option({SOLUTION_CMAKE_COOLSTUFF_VAR} "Build catalog projects under CoolStuff/." OFF)',
        'option(NWB_BUILD_TESTS "Build engine internal validation executables." OFF)',
        'option(NWB_BUILD_UTILITIES "Build standalone engine utility tools." OFF)',
        "",
        f'set(NWB_EXTERNAL_FILESYSTEM_PROJECT_DIRS "${{CMAKE_CURRENT_LIST_DIR}}/{manifest.project_dir}")',
        f'add_subdirectory("${{{SOLUTION_CMAKE_ENGINE_DIR_VAR}}}" "${{CMAKE_BINARY_DIR}}/nwb_engine")',
        "",
        "nwb_configure_external_solution()",
        "",
        'if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/custom.cmake")',
        '    include("${CMAKE_CURRENT_LIST_DIR}/custom.cmake")',
        "endif()",
        "",
        f'add_subdirectory("{manifest.project_dir}")',
        "",
        "nwb_finalize_solution()",
        "",
    ])


def _collect_target_libraries(manifest: SolutionManifest) -> Tuple[List[str], List[str]]:
    whole_archive: List[str] = []
    link: List[str] = []
    seen_whole = set()
    seen_link = set()

    for subsystem in manifest.subsystems:
        spec = ENGINE_SUBSYSTEM_SPECS[subsystem]
        for target in spec.whole_archive:
            if target not in seen_whole:
                seen_whole.add(target)
                whole_archive.append(target)
        for target in spec.link:
            if target not in seen_link:
                seen_link.add(target)
                link.append(target)

    for target in BASE_WHOLE_ARCHIVE_TARGETS:
        if target not in seen_whole:
            seen_whole.add(target)
            whole_archive.append(target)

    for target in BASE_LINK_TARGETS:
        if target not in seen_link:
            seen_link.add(target)
            link.append(target)

    if "particles" in manifest.subsystems and "physics" in manifest.subsystems and PARTICLE_PHYSICS_LINK_TARGET not in seen_link:
        seen_link.add(PARTICLE_PHYSICS_LINK_TARGET)
        link.append(PARTICLE_PHYSICS_LINK_TARGET)

    return whole_archive, link


def _render_project_cmake(manifest: SolutionManifest, isolated_runtime_dir: bool = False) -> str:
    whole_archive, link = _collect_target_libraries(manifest)
    whole_lines = [f"    {lib}" for lib in whole_archive]
    link_lines = " ".join(link)
    target = manifest.target
    fs_name = manifest.filesystem
    if isolated_runtime_dir:
        runtime_dir_lines = [
            f'set(_nwb_project_runtime_root "${{NWB_OUTPUT_ROOT}}/$<CONFIG>/{target}")',
            "foreach(_nwb_cfg IN LISTS NWB_BUILD_CONFIGURATIONS)",
            '    string(TOUPPER "${_nwb_cfg}" _nwb_cfg_upper)',
            f'    set_target_properties({target} PROPERTIES "RUNTIME_OUTPUT_DIRECTORY_${{_nwb_cfg_upper}}" "${{NWB_OUTPUT_ROOT}}/${{_nwb_cfg}}/{target}")',
            "endforeach()",
            "unset(_nwb_cfg)",
            "unset(_nwb_cfg_upper)",
            f'set_target_properties({target} PROPERTIES WIN32_EXECUTABLE ON VS_DEBUGGER_WORKING_DIRECTORY "${{_nwb_project_runtime_root}}")',
            "if(NOT WIN32)",
            f'    set_target_properties({target} PROPERTIES BUILD_RPATH "$ORIGIN:$ORIGIN/..")',
            "endif()",
        ]
        runtime_dll_lines = [
            "if(WIN32)",
            f"    add_custom_command(TARGET {target} POST_BUILD",
            f'        COMMAND "${{CMAKE_COMMAND}}" -E copy_if_different $<TARGET_RUNTIME_DLLS:{target}> "$<TARGET_FILE_DIR:{target}>"',
            "        COMMAND_EXPAND_LISTS",
            f'        COMMENT "Copying runtime DLLs next to {target}"',
            "        VERBATIM",
            "    )",
            "endif()",
            "",
        ]
    else:
        runtime_dir_lines = [
            'set(_nwb_project_runtime_root "${NWB_OUTPUT_ROOT}/$<CONFIG>")',
            f'set_target_properties({target} PROPERTIES WIN32_EXECUTABLE ON VS_DEBUGGER_WORKING_DIRECTORY "${{_nwb_project_runtime_root}}")',
        ]
        runtime_dll_lines = []
    return "\n".join([
        "if(TARGET nwb_impl_adhd_headers)",
        "    set(NWB_ADHD_HEADER_BUNDLE nwb_impl_adhd_headers)",
        "endif()",
        "",
        f"nwb_declare_executable({target})",
        'file(GLOB_RECURSE _nwb_project_adhd_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false "${CMAKE_CURRENT_LIST_DIR}/logics/*.adhd" "${CMAKE_CURRENT_LIST_DIR}/subsystems/*.adhd")',
        f'nwb_target_adhd_sources({target} NAMESPACE "{manifest.namespace}" SOURCES ${{_nwb_project_adhd_sources}})',
        "unset(_nwb_project_adhd_sources)",
        'file(GLOB_RECURSE _nwb_project_native_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false "${CMAKE_CURRENT_LIST_DIR}/source/*.c" "${CMAKE_CURRENT_LIST_DIR}/source/*.cc" "${CMAKE_CURRENT_LIST_DIR}/source/*.cxx" "${CMAKE_CURRENT_LIST_DIR}/source/*.cpp")',
        "if(_nwb_project_native_sources)",
        f"    target_sources({target} PRIVATE ${{_nwb_project_native_sources}})",
        f'    target_include_directories({target} PRIVATE "${{CMAKE_CURRENT_LIST_DIR}}/source")',
        "endif()",
        "unset(_nwb_project_native_sources)",
        *runtime_dir_lines,
        "set(_nwb_project_whole_archive_libs",
        *whole_lines,
        ")",
        f'if("{fs_name}" STREQUAL "{SOLUTION_DEFAULT_FILESYSTEM}")',
        f"    list(PREPEND _nwb_project_whole_archive_libs {VOLUME_FILESYSTEM_TARGET})",
        "else()",
        '    get_property(_nwb_project_filesystems GLOBAL PROPERTY "_NWB_PROJECT_FILESYSTEMS_${CMAKE_CURRENT_SOURCE_DIR}")',
        '    set(_nwb_project_fs_target "")',
        "    foreach(_nwb_fs_candidate IN LISTS _nwb_project_filesystems)",
        f'        if(_nwb_fs_candidate MATCHES "_fs_{fs_name}$")',
        '            set(_nwb_project_fs_target "${_nwb_fs_candidate}")',
        "            break()",
        "        endif()",
        "    endforeach()",
        "    if(_nwb_project_fs_target)",
        '        list(PREPEND _nwb_project_whole_archive_libs "${_nwb_project_fs_target}")',
        "    endif()",
        "    unset(_nwb_project_fs_target)",
        "    unset(_nwb_project_filesystems)",
        "endif()",
        f"nwb_target_link_libraries_whole_archive({target} ${{_nwb_project_whole_archive_libs}})",
        "unset(_nwb_project_whole_archive_libs)",
        f"target_link_libraries({target} PRIVATE {link_lines})",
        "",
        f"nwb_enable_shader_hot_reload({target})",
        'nwb_register_shader_hot_reload_include_dir("${CMAKE_CURRENT_SOURCE_DIR}")',
        'nwb_register_shader_hot_reload_include_dir("${CMAKE_CURRENT_SOURCE_DIR}/shaders")',
        "",
        f"nwb_copy_aftermath_runtime({target})",
        *runtime_dll_lines,
        "if(TARGET nwb_logserver)",
        f"    add_dependencies({target} nwb_logserver)",
        "endif()",
        "",
        'if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/custom.cmake")',
        '    include("${CMAKE_CURRENT_LIST_DIR}/custom.cmake")',
        "endif()",
        "",
        "if(TARGET nwb_asset_builder)",
        '    file(GLOB_RECURSE _nwb_project_asset_inputs CONFIGURE_DEPENDS LIST_DIRECTORIES false "${NWB_ENGINE_ROOT}/impl/assets/*" "${CMAKE_CURRENT_LIST_DIR}/assets/*")',
        '    file(GLOB_RECURSE _nwb_project_logic_inputs CONFIGURE_DEPENDS LIST_DIRECTORIES false "${CMAKE_CURRENT_LIST_DIR}/logics/*.adhd")',
        '    file(GLOB_RECURSE _nwb_project_subsystem_inputs CONFIGURE_DEPENDS LIST_DIRECTORIES false "${NWB_ENGINE_ROOT}/impl/subsystems/*.adhd" "${CMAKE_CURRENT_LIST_DIR}/subsystems/*.adhd")',
        '    file(GLOB_RECURSE _nwb_project_shader_inputs CONFIGURE_DEPENDS LIST_DIRECTORIES false "${NWB_ENGINE_ROOT}/impl/shaders/*.adhd" "${CMAKE_CURRENT_LIST_DIR}/shaders/*.adhd")',
        "",
        f'    set(_nwb_project_asset_stamp "${{_nwb_project_runtime_root}}/res/.nwb_{target}_assets.stamp")',
        '    add_custom_command(OUTPUT "${_nwb_project_asset_stamp}"',
        '        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_nwb_project_runtime_root}/res"',
        '        COMMAND "${Python3_EXECUTABLE}" "${NWB_ENGINE_ROOT}/pipeline/launch.py" --skip-build',
        '            --tool-directory "$<COMMAND_CONFIG:$<TARGET_FILE_DIR:nwb_asset_builder>>"',
        '            --repo-root "${NWB_ENGINE_ROOT}"',
        '            --asset-root "${NWB_ENGINE_ROOT}/impl/assets" --asset-root "${CMAKE_CURRENT_LIST_DIR}/assets"',
        '            --logic-root "${CMAKE_CURRENT_LIST_DIR}/logics"',
        '            --subsystem-root "${NWB_ENGINE_ROOT}/impl/subsystems" --subsystem-root "${CMAKE_CURRENT_LIST_DIR}/subsystems"',
        '            --shader-root "${NWB_ENGINE_ROOT}/impl/shaders" --shader-root "${CMAKE_CURRENT_LIST_DIR}/shaders"',
        '            --shader-list "${CMAKE_BINARY_DIR}/adhd_shaders.list"',
        f"            --filesystem {fs_name}",
        '            --output "${_nwb_project_runtime_root}/res"',
        '            --configuration "$<OUTPUT_CONFIG:$<IF:$<CONFIG:tooldbg>,dbg,$<CONFIG>>>"',
        '            --depfile "${_nwb_project_asset_stamp}.d"',
        '            --depfile-target "${_nwb_project_asset_stamp}"',
        '        COMMAND "${CMAKE_COMMAND}" -E touch "${_nwb_project_asset_stamp}"',
        '        DEPFILE "${_nwb_project_asset_stamp}.d"',
        "        DEPENDS nwb_dependency_computer nwb_asset_builder nwb_asset_gatherer",
        '            "${NWB_ENGINE_ROOT}/pipeline/launch.py" "${CMAKE_BINARY_DIR}/adhd_shaders.list"',
        "            ${_nwb_project_asset_inputs} ${_nwb_project_logic_inputs} ${_nwb_project_subsystem_inputs} ${_nwb_project_shader_inputs}",
        '        WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"',
        f'        COMMENT "Cooking NWB assets for {target} ($<CONFIG>)..."',
        "        VERBATIM",
        "        USES_TERMINAL",
        "    )",
        f'    add_custom_target(nwb_{target}_assets DEPENDS "${{_nwb_project_asset_stamp}}")',
        f"    set_property(GLOBAL APPEND PROPERTY _NWB_ADHD_SHADER_LIST_CONSUMERS nwb_{target}_assets)",
        f"    add_dependencies({target} nwb_{target}_assets)",
        "    unset(_nwb_project_asset_stamp)",
        "    unset(_nwb_project_asset_inputs)",
        "    unset(_nwb_project_logic_inputs)",
        "    unset(_nwb_project_subsystem_inputs)",
        "    unset(_nwb_project_shader_inputs)",
        "endif()",
        "unset(_nwb_project_runtime_root)",
        "",
    ])


def _render_cmake_presets(manifest: SolutionManifest) -> str:
    engine_prefix = manifest.engine_dir if Path(manifest.engine_dir).is_absolute() else f"${{sourceDir}}/{manifest.engine_dir}"
    configure_presets = [
        {"name": "base", "hidden": True, "binaryDir": "${sourceDir}/__cmake/build/${presetName}", "cacheVariables": {"CMAKE_EXPORT_COMPILE_COMMANDS": "ON"}},
        {"name": "arch-x64", "hidden": True, "cacheVariables": {"NWB_TARGET_ARCH": "x64"}},
        {"name": "arch-arm64", "hidden": True, "cacheVariables": {"NWB_TARGET_ARCH": "arm64"}},
        {"name": "output-full", "hidden": True, "cacheVariables": {"NWB_OUTPUT_DOMAIN": "full"}},
        {"name": "output-namesym", "hidden": True, "cacheVariables": {"NWB_OUTPUT_DOMAIN": "namesym"}},
        {"name": "variant-namesym", "hidden": True, "cacheVariables": {"NWB_BUILDMODE": "ON"}},
        {
            "name": "windows-clang-base",
            "hidden": True,
            "inherits": ["base"],
            "generator": "Ninja Multi-Config",
            "toolchainFile": f"{engine_prefix}/configuration/toolchains/windows-clang.cmake",
            "condition": {"type": "equals", "lhs": "${hostSystemName}", "rhs": "Windows"},
        },
        {
            "name": "linux-clang-base",
            "hidden": True,
            "inherits": ["base"],
            "generator": "Ninja Multi-Config",
            "toolchainFile": f"{engine_prefix}/configuration/toolchains/linux-clang.cmake",
            "condition": {"type": "equals", "lhs": "${hostSystemName}", "rhs": "Linux"},
        },
        {"name": "windows-clang-x64", "inherits": ["windows-clang-base", "arch-x64", "output-full"]},
        {"name": "windows-clang-namesym-x64", "inherits": ["windows-clang-base", "arch-x64", "variant-namesym", "output-namesym"]},
        {"name": "windows-clang-arm64", "inherits": ["windows-clang-base", "arch-arm64", "output-full"]},
        {"name": "windows-clang-namesym-arm64", "inherits": ["windows-clang-base", "arch-arm64", "variant-namesym", "output-namesym"]},
        {"name": "linux-clang-x64", "inherits": ["linux-clang-base", "arch-x64", "output-full"]},
        {"name": "linux-clang-namesym-x64", "inherits": ["linux-clang-base", "arch-x64", "variant-namesym", "output-namesym"]},
    ]
    build_matrix = (
        ("windows-clang-x64", "windows-clang"),
        ("windows-clang-namesym-x64", "windows-clang-namesym"),
        ("windows-clang-arm64", "windows-clang-arm64"),
        ("windows-clang-namesym-arm64", "windows-clang-namesym-arm64"),
        ("linux-clang-x64", "linux-clang"),
        ("linux-clang-namesym-x64", "linux-clang-namesym"),
    )
    build_presets = []
    for configure_preset, prefix in build_matrix:
        build_presets.extend([
            {"name": f"{prefix}-dbg", "configurePreset": configure_preset, "configuration": "fin", "targets": ["all:dbg"]},
            {"name": f"{prefix}-opt", "configurePreset": configure_preset, "configuration": "fin", "targets": ["all:opt"]},
            {"name": f"{prefix}-fin", "configurePreset": configure_preset, "configuration": "fin"},
            {"name": f"{prefix}-tooldbg", "configurePreset": configure_preset, "configuration": "tooldbg"},
        ])
    document = {
        "version": 6,
        "cmakeMinimumRequired": {"major": 3, "minor": 25, "patch": 0},
        "configurePresets": configure_presets,
        "buildPresets": build_presets,
    }
    return json.dumps(document, indent=2) + "\n"


def _render_solution_launch_py(manifest: SolutionManifest) -> str:
    if Path(manifest.engine_dir).is_absolute():
        engine_expr = f"Path({json.dumps(manifest.engine_dir)})"
    else:
        engine_expr = f"(SOLUTION_ROOT / {json.dumps(manifest.engine_dir)}).resolve()"
    target_literal = json.dumps(manifest.target)
    return "\n".join([
        "#!/usr/bin/env python3",
        "",
        "from __future__ import annotations",
        "",
        "import sys",
        "from pathlib import Path",
        "from typing import List, Sequence",
        "",
        "",
        "SOLUTION_ROOT = Path(__file__).resolve().parent",
        f"ENGINE_ROOT = {engine_expr}",
        f"DEFAULT_TARGET = {target_literal}",
        'MAIN_ENTRY = "__main__"',
        'COMMAND_SEPARATOR = "--"',
        'REPO_ROOT_FLAG = "--repo-root"',
        "",
        "",
        "def _has_repo_root_flag(args: Sequence[str]) -> bool:",
        "    for arg in args:",
        "        if arg == COMMAND_SEPARATOR:",
        "            return False",
        '        if arg == REPO_ROOT_FLAG or arg.startswith(REPO_ROOT_FLAG + "="):',
        "            return True",
        "    return False",
        "",
        "",
        "def _build_forwarded_args(argv: Sequence[str], discovered_commands: Sequence[str]) -> List[str]:",
        "    values = list(argv)",
        "    if values:",
        "        head = values[0]",
        '        if head == "update":',
        "            rest = values[1:]",
        "            if _has_repo_root_flag(rest):",
        '                return ["solution", str(SOLUTION_ROOT), *rest]',
        '            return ["solution", str(SOLUTION_ROOT), REPO_ROOT_FLAG, str(ENGINE_ROOT), *rest]',
        '        if head == "solution":',
        "            if _has_repo_root_flag(values[1:]):",
        "                return values",
        '            return ["solution", REPO_ROOT_FLAG, str(ENGINE_ROOT), *values[1:]]',
        '        if head in ("build", "run"):',
        "            rest = values[1:]",
        "            if _has_repo_root_flag(rest):",
        "                return values",
        "            return [head, REPO_ROOT_FLAG, str(SOLUTION_ROOT), *rest]",
        '        if head == "profiles" or head in discovered_commands:',
        "            return values",
        "    if _has_repo_root_flag(values):",
        '        return ["run", DEFAULT_TARGET, *values]',
        '    return ["run", REPO_ROOT_FLAG, str(SOLUTION_ROOT), DEFAULT_TARGET, *values]',
        "",
        "",
        "def main(argv: Sequence[str]) -> int:",
        "    if not ENGINE_ROOT.is_dir():",
        '        print(f"NWBLot engine directory not found: {ENGINE_ROOT}", file=sys.stderr)',
        "        return 1",
        "    engine_text = str(ENGINE_ROOT)",
        "    if engine_text not in sys.path:",
        "        sys.path.insert(0, engine_text)",
        "    from launcher.cli import LauncherCli  # noqa: E402",
        "    from launcher.discovery import LauncherDiscovery  # noqa: E402",
        "",
        "    discovered = tuple(LauncherDiscovery.discover_repo_launchers(ENGINE_ROOT))",
        "    return LauncherCli.main(_build_forwarded_args(argv, discovered))",
        "",
        "",
        "if __name__ == MAIN_ENTRY:",
        "    raise SystemExit(main(sys.argv[1:]))",
        "",
    ])


def _render_catalog_launch_py(manifest: SolutionManifest) -> str:
    if Path(manifest.engine_dir).is_absolute():
        engine_expr = f"Path({json.dumps(manifest.engine_dir)})"
    else:
        engine_expr = f"(PROJECT_ROOT / {json.dumps(manifest.engine_dir)}).resolve()"
    target_literal = json.dumps(manifest.target)
    return "\n".join([
        "#!/usr/bin/env python3",
        "",
        "from __future__ import annotations",
        "",
        "import sys",
        "from pathlib import Path",
        "from typing import List, Sequence",
        "",
        "",
        "PROJECT_ROOT = Path(__file__).resolve().parent",
        f"ENGINE_ROOT = {engine_expr}",
        f"DEFAULT_TARGET = {target_literal}",
        'MAIN_ENTRY = "__main__"',
        'COMMAND_SEPARATOR = "--"',
        'REPO_ROOT_FLAG = "--repo-root"',
        "",
        "",
        "def _has_repo_root_flag(args: Sequence[str]) -> bool:",
        "    for arg in args:",
        "        if arg == COMMAND_SEPARATOR:",
        "            return False",
        '        if arg == REPO_ROOT_FLAG or arg.startswith(REPO_ROOT_FLAG + "="):',
        "            return True",
        "    return False",
        "",
        "",
        "def _build_forwarded_args(argv: Sequence[str]) -> List[str]:",
        "    values = list(argv)",
        "    if values:",
        "        head = values[0]",
        '        if head == "update":',
        "            rest = values[1:]",
        "            if _has_repo_root_flag(rest):",
        '                return ["solution", str(PROJECT_ROOT), *rest]',
        '            return ["solution", str(PROJECT_ROOT), REPO_ROOT_FLAG, str(ENGINE_ROOT), *rest]',
        '        if head in ("build", "run", "solution"):',
        "            return values",
        '    return ["run", DEFAULT_TARGET, *values]',
        "",
        "",
        "def main(argv: Sequence[str]) -> int:",
        "    if not ENGINE_ROOT.is_dir():",
        '        print(f"NWBLot engine directory not found: {ENGINE_ROOT}", file=sys.stderr)',
        "        return 1",
        "    engine_text = str(ENGINE_ROOT)",
        "    if engine_text not in sys.path:",
        "        sys.path.insert(0, engine_text)",
        "    from launcher.cli import LauncherCli  # noqa: E402",
        "",
        "    return LauncherCli.main(_build_forwarded_args(argv))",
        "",
        "",
        "if __name__ == MAIN_ENTRY:",
        "    raise SystemExit(main(sys.argv[1:]))",
        "",
    ])


def _render_gitignore() -> str:
    return "\n".join([
        "__cmake/",
        "__exec/",
        "__asset_cache/",
        "__pycache__/",
        "*.pyc",
        "",
    ])


def _render_project_nwb(manifest: SolutionManifest) -> str:
    width, height = manifest.window_size
    title = json.dumps(manifest.window_title)
    return "\n".join([
        "project asset;",
        "",
        'asset.start_scene = "project/scenes/main";',
        f"asset.window_title = {title};",
        f"asset.window_size = [{width}, {height}];",
        "asset.hdr10 = 0;",
        "",
    ])


def _render_3d_scene_nwb(manifest: SolutionManifest) -> str:
    subsystems = [
        '    "renderer"',
        '    "mesh"',
        '    "deferred"',
    ]
    for name in manifest.subsystems:
        if name not in ("renderer", "mesh"):
            subsystems.append(f'    "{name}"')
    subsystems.append(f'    "{manifest.subsystem_nickname}"')
    subsystem_block = ",\n".join(subsystems)
    return "\n".join([
        "scene asset;",
        "",
        "asset.subsystems = [",
        subsystem_block,
        "];",
        "",
        "asset.entities = [",
        '    "project/entities/ground_plane"',
        "];",
        "",
    ])


def _render_generic_scene_nwb(manifest: SolutionManifest) -> str:
    lines = ["scene asset;", ""]
    subsystems: List[str] = []
    if "ui" in manifest.subsystems:
        lines.extend(["ui ui_sub;", "ui_sub.standalone = 1;", ""])
        subsystems.append("    ui_sub")
    for name in manifest.subsystems:
        if name != "ui":
            subsystems.append(f'    "{name}"')
    subsystems.append(f'    "{manifest.subsystem_nickname}"')
    subsystem_block = ",\n".join(subsystems)
    lines.extend([
        "asset.subsystems = [",
        subsystem_block,
        "];",
        "",
    ])
    return "\n".join(lines)


def _render_ground_plane_mesh_nwb() -> str:
    return "\n".join([
        "mesh plane;",
        "",
        "plane.positions = [",
        "    [-3.0, 0.0, -3.0],",
        "    [-3.0, 0.0,  3.0],",
        "    [ 3.0, 0.0,  3.0],",
        "    [ 3.0, 0.0, -3.0],",
        "];",
        "",
        "plane.normals = [",
        "    [0.0, 1.0, 0.0],",
        "];",
        "",
        "plane.tangents = [",
        "    [1.0, 0.0, 0.0, 1.0],",
        "];",
        "",
        "plane.uv0 = [",
        "    [0.0, 0.0],",
        "    [0.0, 1.0],",
        "    [1.0, 1.0],",
        "    [1.0, 0.0],",
        "];",
        "",
        "plane.colors = [",
        "    [1.0, 1.0, 1.0, 1.0],",
        "];",
        "",
        "plane.vertex_refs = [",
        "    [0, 0, 0, 0, 0],",
        "    [1, 0, 0, 1, 0],",
        "    [2, 0, 0, 2, 0],",
        "    [3, 0, 0, 3, 0],",
        "];",
        "",
        "plane.indices = [",
        "    [0, 1, 2],",
        "    [0, 2, 3],",
        "];",
        "",
        "",
        "model model;",
        "",
        "model.static_meshes = {",
        '    "plane": {',
        '        "mesh": plane,',
        "    },",
        "};",
        "",
        "",
        "asset_bunch bunch = [plane, model,];",
        "",
    ])


def _render_default_material_nwb() -> str:
    return "\n".join([
        "material asset;",
        "",
        'asset.surface_param = "surface";',
        'asset.surface = "default";',
        'asset.bxdf = "lambert";',
        "asset.transparent = 0;",
        "asset.two_sided = 0;",
        "asset.refractive = 0;",
        "asset.parameters = {",
        '    "surface": {',
        '        "base_color": "f16x4(0.85h, 0.85h, 0.85h, 1.0h)",',
        "    },",
        '    "runtime": {',
        '        "color_tint": "f16x4(1.0h, 1.0h, 1.0h, 1.0h)",',
        "    },",
        "};",
        "",
    ])


def _render_ground_plane_entity_nwb() -> str:
    return "\n".join([
        "entity asset;",
        "asset.static = 1;",
        "",
        "transform_component transform;",
        "",
        "model_component model;",
        'model.asset = "project/meshes/ground_plane/model";',
        "",
        "renderer_component renderer;",
        'renderer.material = "project/materials/default_opaque";',
        "",
        "asset.components = [",
        "    transform,",
        "    model,",
        "    renderer",
        "];",
        "",
    ])


def _render_surface_adhd(manifest: SolutionManifest) -> str:
    guard = f"{manifest.target.upper()}_SURFACE_INTERFACE_ADHD"
    sep = "/" * 128
    return "\n".join([
        sep,
        "",
        "",
        f"#ifndef {guard}",
        f"#define {guard}",
        "",
        "",
        sep,
        "",
        "",
        '#include "impl/ecs_render/material/surface_param.adhd"',
        "",
        "",
        sep,
        "",
        "",
        "[material_constant]",
        "class NwbSurfaceMaterial{",
        "    public f16x4 base_color = f16x4(1.0h, 1.0h, 1.0h, 1.0h);",
        "}",
        "",
        "[material_mutable]",
        "class NwbRuntimeMaterial{",
        "    public f16x4 color_tint = f16x4(1.0h, 1.0h, 1.0h, 1.0h);",
        "}",
        "",
        '[surface_param("surface")]',
        "class NwbSurfaceInterface{",
        "    public NwbSurfaceMaterial surface;",
        "    public NwbRuntimeMaterial runtime;",
        "}",
        "",
        "",
        sep,
        "",
        "",
        "#endif",
        "",
        "",
        sep,
        "",
        "",
    ])


def _render_surface_provider_adhd() -> str:
    sep = "/" * 128
    return "\n".join([
        sep,
        "",
        "",
        '#include "surface.adhd"',
        "",
        '#include "impl/graphics/common/math.adhd"',
        '#include "impl/ecs_render/material/surface.adhd"',
        "",
        "",
        sep,
        "",
        "",
        "VectorHalf NwbProjectSurfaceBaseColor(const NwbMeshMaterialContext material){",
        "    const NwbSurfaceInterface mat = GpuLoadMaterial<NwbSurfaceInterface>(material);",
        "    const VectorHalf combined = VectorHalf(mat.surface.base_color) * VectorHalf(mat.runtime.color_tint);",
        "    return Clamp(VectorHalf(combined.xyz, 0.0h), VectorHalf(0.0h), VectorHalf(1.0h));",
        "}",
        "",
        '[surface("default")]',
        "class NwbProjectSurfaceProvider : INwbMaterialSurfaceProvider{",
        "    public NwbMeshSurface evaluate(const NwbMeshSurfaceInputs inputs)const override{",
        "        return NwbMakeMeshSurface(NwbProjectSurfaceBaseColor(inputs.material), VectorSingle(inputs.normal));",
        "    }",
        "}",
        "",
        "",
        sep,
        "",
        "",
    ])


def _render_lambert_bxdf_adhd() -> str:
    sep = "/" * 128
    return "\n".join([
        sep,
        "",
        "",
        '#include "impl/ecs_render/deferred/bxdf_surface.adhd"',
        '#include "impl/ecs_render/scene/lighting.adhd"',
        "",
        "",
        sep,
        "",
        "",
        '[bxdf("lambert")]',
        "class NwbProjectLambertBxdf : INwbDeferredBxdf{",
        "    public VectorHalf evaluate(const NwbBxdfSurface surface, const i32x2u pixel, const DeferredBindlessResourceSlots resources)const override{",
        "        const VectorHalf normalH = VectorHalf(cast<f16>(surface.normal.x), cast<f16>(surface.normal.y), cast<f16>(surface.normal.z), 0.0h);",
        "        const VectorSingle worldPosition = VectorSingle(surface.worldPosition.x, surface.worldPosition.y, surface.worldPosition.z, 0.0f);",
        "        const VectorHalf baseColor = VectorHalf(surface.baseColor.x, surface.baseColor.y, surface.baseColor.z, 0.0h);",
        "        const VectorHalf indirectIrradiance = VectorHalf(surface.indirectIrradiance.x, surface.indirectIrradiance.y, surface.indirectIrradiance.z, 0.0h);",
        "",
        "        VectorHalf litColor = VectorHalf((baseColor * indirectIrradiance).xyz, 0.0h);",
        "        const u32 lightCount = NwbDeferredSceneLightCount(resources);",
        "        for(u32 i = 0u; i < lightCount; ++i){",
        "            const NwbSceneLight light = NwbDeferredSceneLight(resources, i);",
        "            VectorSingle lightVector = VectorSingle(0.0f);",
        "            VectorHalf lightRadiance = VectorHalf(0.0h);",
        "            NwbSceneResolveLight(light, worldPosition, lightVector, lightRadiance);",
        "            if(All(VectorHalf(lightRadiance.xyz, 0.0h) <= VectorHalf(0.0h)))",
        "                continue;",
        "            const VectorHalf transmittance = VectorHalf(NwbDeferredBxdfLightTransmittanceForSlot(resources, pixel, light.params.z).xyz, 0.0h);",
        "            if(All(VectorHalf(transmittance.xyz, 0.0h) <= VectorHalf(0.0h)))",
        "                continue;",
        "            const VectorHalf lightH = VectorHalf(cast<f16>(lightVector.x), cast<f16>(lightVector.y), cast<f16>(lightVector.z), 0.0h);",
        "            const f16 ndotl = Max(Dot(normalH.xyz, lightH.xyz), 0.0h);",
        "            litColor = litColor + VectorHalf((baseColor * lightRadiance * transmittance * ndotl).xyz, 0.0h);",
        "        }",
        "",
        "        return Max(VectorHalf(litColor.xyz, 0.0h), VectorHalf(0.0h));",
        "    }",
        "}",
        "",
        "",
        sep,
        "",
        "",
    ])


def _render_3d_subsystem_adhd(manifest: SolutionManifest) -> str:
    sep = "/" * 128
    class_name = _derive_subsystem_class_name(manifest.name)
    return "\n".join([
        sep,
        "",
        "",
        "#include <impl/ecs_scene/camera.adhd>",
        "#include <impl/ecs_scene/lighting.adhd>",
        "#include <impl/ecs_scene/module.adhd>",
        "#include <impl/ecs_render/module.adhd>",
        "#include <impl/subsystems/renderer.adhd>",
        "#include <impl/subsystems/mesh.adhd>",
        "",
        "",
        sep,
        "",
        "",
        "const f32 s_StarterCameraHeight = 1.6f;",
        "const f32 s_StarterCameraDistance = 4.0f;",
        "const f32 s_StarterLightPitch = s_Pi * 0.25f;",
        "const f32 s_StarterLightYaw = s_Pi * 0.25f;",
        "const f32x4 s_StarterLightColor(1.0f, 0.98f, 0.95f, 0.0f);",
        "",
        f'[subsystem("{manifest.subsystem_nickname}"), subsystem_depends("renderer", "mesh")]',
        f"class {class_name} : ISubsystem{{",
        "    private b8 m_initialized = false;",
        "    private b8 m_hasRuntime = false;",
        "",
        "    public b8 initialize(mut SubsystemContext context)override{",
        "        if(!context.hasSubsystem<RendererSubsystem>())",
        "            return false;",
        "        this.m_initialized = true;",
        "        if(!context.hasRuntime())",
        "            return true;",
        "        this.m_hasRuntime = true;",
        "        mut World world = context.world();",
        "        Entity activeCameraEntity = world.createEntity();",
        "        mut ActiveCameraComponent activeCamera = activeCameraEntity.addComponent<ActiveCameraComponent>();",
        "        activeCamera.camera = CreateSceneCameraEntity(world, VectorSingle(0.0f, s_StarterCameraHeight, s_StarterCameraDistance, 0.0f));",
        "        if(!activeCamera.camera.valid())",
        "            return false;",
        "        Entity cameraEntity = world.entity(activeCamera.camera);",
        "        mut TransformComponent cameraTransform = cameraEntity.getComponent<TransformComponent>();",
        "        cameraTransform.rotation = f32x4(QuaternionRotationRollPitchYawFromVector(VectorSingle(0.0f, s_Pi, 0.0f, 0.0f)));",
        "        const EntityID directionalLight = CreateDirectionalLightEntity(world, s_StarterLightPitch, s_StarterLightYaw, 0.0f, VectorSingle(s_StarterLightColor), 1.0f);",
        "        if(!directionalLight.valid())",
        "            return false;",
        f'        [essential] info("{manifest.name}: startup scene created");',
        "        return true;",
        "    }",
        "",
        "    public void deinitialize(mut SubsystemContext context)override{",
        "        const b8 hadRuntime = this.m_hasRuntime;",
        "        this.m_hasRuntime = false;",
        "        this.m_initialized = false;",
        "        if(hadRuntime)",
        f'            [essential] info("{manifest.name}: shutdown");',
        "    }",
        "}",
        "",
        "",
        sep,
        "",
        "",
    ])


def _render_generic_subsystem_adhd(manifest: SolutionManifest) -> str:
    sep = "/" * 128
    class_name = _derive_subsystem_class_name(manifest.name)
    return "\n".join([
        sep,
        "",
        "",
        f'[subsystem("{manifest.subsystem_nickname}")]',
        f"class {class_name} : ISubsystem{{",
        "    private b8 m_initialized = false;",
        "    private b8 m_hasRuntime = false;",
        "",
        "    public b8 initialize(mut SubsystemContext context)override{",
        "        this.m_initialized = true;",
        "        if(!context.hasRuntime())",
        "            return true;",
        "        this.m_hasRuntime = true;",
        f'        [essential] info("{manifest.name}: startup complete");',
        "        return true;",
        "    }",
        "",
        "    public void deinitialize(mut SubsystemContext context)override{",
        "        const b8 hadRuntime = this.m_hasRuntime;",
        "        this.m_hasRuntime = false;",
        "        this.m_initialized = false;",
        "        if(hadRuntime)",
        f'            [essential] info("{manifest.name}: shutdown");',
        "    }",
        "}",
        "",
        "",
        sep,
        "",
        "",
    ])


def _crlf_bytes(content: str) -> bytes:
    normalized = content.replace("\r\n", "\n").replace("\r", "\n")
    return normalized.replace("\n", CRLF).encode(TEXT_ENCODING)


def _plan_write(path: Path, content: str, managed: bool) -> PlannedFileWrite:
    if path.is_dir():
        raise SystemExit(f"invalid solution file path '{path}': expected a file, found a directory")
    if path.exists():
        if not managed:
            return PlannedFileWrite(path=path, content=content, managed=False, action="unchanged")
        if path.read_bytes() == _crlf_bytes(content):
            return PlannedFileWrite(path=path, content=content, managed=True, action="unchanged")
        return PlannedFileWrite(path=path, content=content, managed=True, action="update")
    return PlannedFileWrite(path=path, content=content, managed=managed, action="create")


def _plan_solution_files(solution_root: Path, manifest: SolutionManifest, is_update: bool, is_catalog: bool) -> List[PlannedFileWrite]:
    if is_catalog:
        project_root = solution_root
        plans: List[PlannedFileWrite] = [
            _plan_write(solution_root / SOLUTION_MANIFEST_NAME, _render_manifest_json(manifest, True), True),
            _plan_write(solution_root / "CMakeLists.txt", _render_project_cmake(manifest, isolated_runtime_dir=True), True),
            _plan_write(solution_root / LAUNCHER_SCRIPT_NAME, _render_catalog_launch_py(manifest), True),
        ]
    else:
        assert manifest.project_dir is not None
        project_root = solution_root / manifest.project_dir
        plans = [
            _plan_write(solution_root / SOLUTION_MANIFEST_NAME, _render_manifest_json(manifest, False), True),
            _plan_write(solution_root / "CMakeLists.txt", _render_root_cmake(manifest), True),
            _plan_write(project_root / "CMakeLists.txt", _render_project_cmake(manifest, isolated_runtime_dir=False), True),
            _plan_write(solution_root / "CMakePresets.json", _render_cmake_presets(manifest), True),
            _plan_write(solution_root / LAUNCHER_SCRIPT_NAME, _render_solution_launch_py(manifest), True),
        ]
    if is_update:
        return plans

    if not is_catalog:
        plans.append(_plan_write(solution_root / ".gitignore", _render_gitignore(), False))
    plans.append(_plan_write(project_root / "assets" / "project.nwb", _render_project_nwb(manifest), False))
    if "renderer" in manifest.subsystems and "mesh" in manifest.subsystems:
        plans.extend([
            _plan_write(project_root / "assets" / "scenes" / "main.nwb", _render_3d_scene_nwb(manifest), False),
            _plan_write(project_root / "assets" / "meshes" / "ground_plane.nwb", _render_ground_plane_mesh_nwb(), False),
            _plan_write(project_root / "assets" / "materials" / "default_opaque.nwb", _render_default_material_nwb(), False),
            _plan_write(project_root / "assets" / "entities" / "ground_plane.nwb", _render_ground_plane_entity_nwb(), False),
            _plan_write(project_root / "shaders" / "surface.adhd", _render_surface_adhd(manifest), False),
            _plan_write(project_root / "shaders" / "surface_provider.adhd", _render_surface_provider_adhd(), False),
            _plan_write(project_root / "shaders" / "lambert_bxdf.adhd", _render_lambert_bxdf_adhd(), False),
            _plan_write(project_root / "subsystems" / f"{manifest.target}_subsystem.adhd", _render_3d_subsystem_adhd(manifest), False),
        ])
    else:
        plans.extend([
            _plan_write(project_root / "assets" / "scenes" / "main.nwb", _render_generic_scene_nwb(manifest), False),
            _plan_write(project_root / "subsystems" / f"{manifest.target}_subsystem.adhd", _render_generic_subsystem_adhd(manifest), False),
        ])
    return plans


def _write_planned_file(planned: PlannedFileWrite) -> None:
    planned.path.parent.mkdir(parents=True, exist_ok=True)
    planned.path.write_bytes(_crlf_bytes(planned.content))


def _format_planned_action(planned: PlannedFileWrite) -> str:
    return f"{LOG_PREFIX}{planned.action} {planned.path}"


class SolutionController:
    @staticmethod
    def solution_command(args: argparse.Namespace) -> int:
        user_defines = CmakeSettings.parse_define_entries(args.defines)

        engine_root = CmakeSettings.resolve_repo_root(args.repo_root)
        _check_safe_cmake_text(engine_root.as_posix(), "engine root path")
        if not engine_root.is_dir() or not (engine_root / "CMakeLists.txt").is_file() or not (engine_root / "configuration" / "Project.cmake").is_file():
            raise SystemExit(f"invalid NWBLot engine root '{engine_root}'; expected CMakeLists.txt and configuration/Project.cmake")

        solution_root = args.path.expanduser().resolve()
        _check_safe_cmake_text(solution_root.as_posix(), "solution path")
        is_catalog = _validate_solution_destination(solution_root, engine_root)

        manifest_path = solution_root / SOLUTION_MANIFEST_NAME
        existing_manifest = _load_existing_manifest(manifest_path, is_catalog) if solution_root.exists() else {}
        manifest = _build_manifest(args, solution_root, engine_root, existing_manifest, is_catalog)

        if not is_catalog and not args.configure_preset:
            if args.platform not in ("windows", "linux"):
                raise SystemExit(f"unsupported solution platform '{args.platform}'; external presets support windows and linux")
            requested_domain = args.domain or DEFAULT_DOMAIN
            if requested_domain not in GENERATED_PRESET_DOMAINS:
                raise SystemExit(f"unsupported solution domain '{requested_domain}'; external presets support full and namesym")

        configure_root = engine_root if is_catalog else solution_root
        solution_args = argparse.Namespace(**vars(args))
        solution_args.repo_root = configure_root
        settings = CmakeSettings.resolve_launch_settings(solution_args, DEFAULT_DOMAIN)
        _check_safe_cmake_text(settings.build_dir.as_posix(), "build directory")

        if is_catalog:
            project_root = solution_root
        else:
            assert manifest.project_dir is not None
            project_root = solution_root / manifest.project_dir
        is_update = bool(existing_manifest) or (project_root / "assets" / "project.nwb").is_file()
        planned_writes = _plan_solution_files(solution_root, manifest, is_update, is_catalog)
        managed_cmake_changed = any(
            item.action != "unchanged" and item.path.name in ("CMakeLists.txt", "CMakePresets.json")
            for item in planned_writes
        )

        required_defines: Dict[str, str] = {}
        if is_catalog:
            if SOLUTION_CMAKE_COOLSTUFF_VAR not in user_defines:
                required_defines[SOLUTION_CMAKE_COOLSTUFF_VAR] = "ON"
        elif SOLUTION_CMAKE_ENGINE_DIR_VAR not in user_defines:
            required_defines[SOLUTION_CMAKE_ENGINE_DIR_VAR] = engine_root.as_posix()

        build_dir_was_configured = (settings.build_dir / "CMakeCache.txt").exists()
        needs_configure = args.configure != CONFIGURE_NEVER and (
            args.configure == CONFIGURE_ALWAYS
            or managed_cmake_changed
            or bool(args.defines)
            or not build_dir_was_configured
            or not CmakeFileApi.file_api_has_reply(settings.build_dir)
            or not CmakeSettings.cache_matches_required_defines(settings.build_dir, required_defines)
        )

        if not args.dry_run:
            solution_root.mkdir(parents=True, exist_ok=True)
            for subdir in ("assets", "logics", "subsystems", "shaders"):
                (project_root / subdir).mkdir(parents=True, exist_ok=True)
            for planned in planned_writes:
                if planned.action != "unchanged":
                    _write_planned_file(planned)

        for planned in planned_writes:
            if planned.managed or planned.action != "unchanged":
                print(_format_planned_action(planned), flush=True)

        if not needs_configure:
            return 0

        if not args.dry_run:
            CmakeFileApi.ensure_file_api_query(settings.build_dir)

        env = BuildController.build_environment(args)
        merged_defines = CmakeSettings.merged_required_defines(user_defines, required_defines)
        command = CmakeSettings.configure_command(settings, build_dir_was_configured, merged_defines)
        CmakeSettings.run_checked(command, configure_root, env, args.dry_run)
        return 0

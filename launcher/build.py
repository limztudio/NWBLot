#!/usr/bin/env python3

from __future__ import annotations

import os
from pathlib import Path
from typing import Dict, Optional, Sequence
from launcher.models import LaunchSettings
from launcher.cmake_settings import CmakeSettings
from launcher.cmake_file_api import CmakeFileApi
from launcher.host import HostProbe
from launcher.constants import (CMAKE_BUILD_FLAG, CMAKE_CONFIG_FLAG, CMAKE_CROSS_CONFIGS_KEY, CMAKE_PARALLEL_FLAG, CMAKE_TARGET_FLAG, CROSS_CONFIG_TARGET_SEPARATOR, DEFAULT_DOMAIN, FILE_API_TARGET_EXECUTABLE, MSG_NOT_EXECUTABLE, MSG_EXECUTABLE_ARTIFACT_REQUIRED, MSG_EXECUTABLE_METADATA_REQUIRED, MSG_NO_TARGETS, TOOL_CONFIG, TOOL_TARGETS, TOOLDBG_CONFIG,)


class BuildController:
    @staticmethod
    def effective_target_config(target: str, config: str) -> str:
        if config == TOOLDBG_CONFIG:
            return TOOLDBG_CONFIG
        if target in TOOL_TARGETS:
            return TOOL_CONFIG
        return config

    @staticmethod
    def uses_cross_config(settings: LaunchSettings) -> bool:
        cached = CmakeSettings.read_cmake_cache_value(settings.build_dir, CMAKE_CROSS_CONFIGS_KEY)
        if cached is None:
            return True
        return TOOL_CONFIG in [entry.strip() for entry in cached.split(";") if entry.strip()]

    @staticmethod
    def build_targets(args, settings: LaunchSettings, targets: Sequence[str], env: Dict[str, str]) -> None:
        if args.skip_build:
            return
        if not targets:
            raise ValueError(MSG_NO_TARGETS)

        if settings.config != TOOLDBG_CONFIG and BuildController.uses_cross_config(settings):
            build_config = TOOL_CONFIG
            resolved_targets = [
                target if CROSS_CONFIG_TARGET_SEPARATOR in target else f"{target}{CROSS_CONFIG_TARGET_SEPARATOR}{BuildController.effective_target_config(target, settings.config)}"
                for target in targets
            ]
        else:
            build_config = settings.config
            resolved_targets = list(targets)

        command = list(settings.cmake) + [CMAKE_BUILD_FLAG, str(settings.build_dir), CMAKE_TARGET_FLAG, *resolved_targets, CMAKE_CONFIG_FLAG, build_config,]
        if args.jobs:
            command += [CMAKE_PARALLEL_FLAG, str(args.jobs)]
        CmakeSettings.run_checked(command, settings.root, env, args.dry_run)

    @staticmethod
    def build_target(args, settings: LaunchSettings, target: str, env: Dict[str, str]) -> None:
        BuildController.build_targets(args, settings, (target,), env)

    @staticmethod
    def build_profile_targets(args, settings: LaunchSettings, env: Dict[str, str]) -> None:
        if not args.with_profile:
            return
        if args.profile_logserver_executable is not None:
            return
        BuildController.build_target(args, settings, args.profile_logserver_target, env)

    @staticmethod
    def resolve_executable_path(settings: LaunchSettings, target: str, executable_override: Optional[Path], executable_base_name: Optional[str], dry_run: bool,) -> Path:
        if executable_override is not None:
            return executable_override if executable_override.is_absolute() else settings.root / executable_override

        resolved_config = BuildController.effective_target_config(target, settings.config)
        if not dry_run:
            target_info = CmakeFileApi.load_cmake_target_info(settings.build_dir, target, resolved_config)
            if target_info is None:
                raise SystemExit(MSG_EXECUTABLE_METADATA_REQUIRED.format(target=target, config=resolved_config))
            if target_info.target_type != FILE_API_TARGET_EXECUTABLE:
                raise SystemExit(MSG_NOT_EXECUTABLE.format(target=target))
            if not target_info.artifacts:
                raise SystemExit(MSG_EXECUTABLE_ARTIFACT_REQUIRED.format(target=target, config=resolved_config))
            return target_info.artifacts[0]

        base_name = executable_base_name or HostProbe.target_default_executable_base_name(target)
        return HostProbe.output_root(settings.root, settings.platform_name, settings.arch, settings.domain) / resolved_config / HostProbe.executable_name(base_name, settings.platform_name,)

    @staticmethod
    def resolve_working_directory(settings: LaunchSettings, override: Optional[Path], default_directory: Path) -> Path:
        if override is None:
            return default_directory
        return CmakeSettings.resolve_path(settings.root, override)

    @staticmethod
    def build_environment(_args) -> Dict[str, str]:
        return os.environ.copy()

    @staticmethod
    def build_command(args) -> int:
        env = BuildController.build_environment(args)
        settings = CmakeSettings.resolve_launch_settings(args, DEFAULT_DOMAIN)
        CmakeSettings.maybe_configure(args, settings, {}, env)
        settings = CmakeSettings.refresh_launch_settings(settings, args.domain)
        BuildController.build_targets(args, settings, args.targets, env)
        return 0

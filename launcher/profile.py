#!/usr/bin/env python3

from __future__ import annotations

import math
import secrets
import subprocess
from pathlib import Path
from typing import Dict, Optional, Sequence
from launcher.readiness import READINESS_NOTIFY_PORT_OPTION, READINESS_OPTION, ReadinessChannel, ReadinessError
from launcher.models import LaunchSettings, ProfileSession
from launcher.build import BuildController
from launcher.cmake_settings import CmakeSettings
from launcher.process import ProcessLauncher
from launcher.constants import (CWD_PREFIX, LOGSERVER_LABEL, LOG_PREFIX, MSG_LAUNCHED_LOGSERVER, MSG_PORT_RANGE, MSG_POSITIVE_TIMEOUT,
    PROFILE_CLIENT_PORT_FLAG, PROFILE_LOG_DRY_RUN_PORT, PROFILE_LOG_PORT_AUTO, PROFILE_LOG_PORT_MAX, PROFILE_LOG_PORT_MIN,)


class ProfileSessionController:
    @staticmethod
    def resolve_profile_log_port(args) -> int:
        port = int(args.profile_log_port)
        if port < PROFILE_LOG_PORT_MIN or port > PROFILE_LOG_PORT_MAX:
            raise SystemExit(MSG_PORT_RANGE)
        if args.dry_run and port == PROFILE_LOG_PORT_AUTO:
            return PROFILE_LOG_DRY_RUN_PORT
        return port

    @staticmethod
    def wait_for_tcp_port(channel: ReadinessChannel, timeout_seconds: float, process: subprocess.Popen, token: str) -> int:
        try:
            return channel.wait(token, timeout_seconds, process)
        except ReadinessError as error:
            raise SystemExit(str(error)) from error

    @staticmethod
    def start_profile_session(args, settings: LaunchSettings, working_directory: Path, env: Dict[str, str],) -> Optional[ProfileSession]:
        if not args.with_profile:
            return None

        if not math.isfinite(args.profile_logserver_timeout) or args.profile_logserver_timeout <= 0.0:
            raise SystemExit(MSG_POSITIVE_TIMEOUT)

        log_port = ProfileSessionController.resolve_profile_log_port(args)
        logserver_executable = BuildController.resolve_executable_path(settings, args.profile_logserver_target, args.profile_logserver_executable, args.profile_logserver_name, args.dry_run,)
        ProcessLauncher.validate_launch_paths(logserver_executable, working_directory, args.dry_run)

        if args.dry_run:
            dry_command = [str(logserver_executable), PROFILE_CLIENT_PORT_FLAG, str(log_port)] + list(args.profile_logserver_args)
            print(LOG_PREFIX + CmakeSettings.format_command(dry_command), flush=True)
            print(CWD_PREFIX + str(working_directory), flush=True)
            return ProfileSession(log_port, logserver_executable, None)

        token = secrets.token_hex(16)
        with ReadinessChannel() as readiness_channel:
            command = [str(logserver_executable), PROFILE_CLIENT_PORT_FLAG, str(log_port), READINESS_OPTION, token, READINESS_NOTIFY_PORT_OPTION, str(readiness_channel.port)] + list(args.profile_logserver_args)
            print(LOG_PREFIX + CmakeSettings.format_command(command), flush=True)
            print(CWD_PREFIX + str(working_directory), flush=True)

            process: Optional[subprocess.Popen] = None
            published = False
            try:
                process = subprocess.Popen(command, cwd=working_directory, env=env)
                print(MSG_LAUNCHED_LOGSERVER.format(logserver_executable=logserver_executable, process=process, log_port=log_port), flush=True)
                bound_port = ProfileSessionController.wait_for_tcp_port(readiness_channel, args.profile_logserver_timeout, process, token)
                session = ProfileSession(bound_port, logserver_executable, process)
                published = True
                return session
            finally:
                if process is not None and not published:
                    ProcessLauncher.terminate_process(process, LOGSERVER_LABEL)

    @staticmethod
    def launch_with_optional_profile(args, settings: LaunchSettings, executable: Path, working_directory: Path, env: Dict[str, str], application_args: Sequence[str],) -> int:
        ProcessLauncher.validate_launch_paths(executable, working_directory, args.dry_run)
        profile_session = ProfileSessionController.start_profile_session(args, settings, working_directory, env)
        return ProcessLauncher.launch_process(args, executable, working_directory, env, application_args, profile_session, paths_validated=True)

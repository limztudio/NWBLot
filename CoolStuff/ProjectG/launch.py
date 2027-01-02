#!/usr/bin/env python3

from __future__ import annotations

import sys
from pathlib import Path
from typing import List, Sequence


PROJECT_ROOT = Path(__file__).resolve().parent
ENGINE_ROOT = (PROJECT_ROOT / "../..").resolve()
DEFAULT_TARGET = "project_g"
MAIN_ENTRY = "__main__"
COMMAND_SEPARATOR = "--"
REPO_ROOT_FLAG = "--repo-root"


def _has_repo_root_flag(args: Sequence[str]) -> bool:
    for arg in args:
        if arg == COMMAND_SEPARATOR:
            return False
        if arg == REPO_ROOT_FLAG or arg.startswith(REPO_ROOT_FLAG + "="):
            return True
    return False


def _build_forwarded_args(argv: Sequence[str]) -> List[str]:
    values = list(argv)
    if values:
        head = values[0]
        if head == "update":
            rest = values[1:]
            if _has_repo_root_flag(rest):
                return ["solution", str(PROJECT_ROOT), *rest]
            return ["solution", str(PROJECT_ROOT), REPO_ROOT_FLAG, str(ENGINE_ROOT), *rest]
        if head in ("build", "run", "solution"):
            return values
    return ["run", DEFAULT_TARGET, *values]


def main(argv: Sequence[str]) -> int:
    if not ENGINE_ROOT.is_dir():
        print(f"NWBLot engine directory not found: {ENGINE_ROOT}", file=sys.stderr)
        return 1
    engine_text = str(ENGINE_ROOT)
    if engine_text not in sys.path:
        sys.path.insert(0, engine_text)
    from launcher.cli import LauncherCli  # noqa: E402

    return LauncherCli.main(_build_forwarded_args(argv))


if __name__ == MAIN_ENTRY:
    raise SystemExit(main(sys.argv[1:]))

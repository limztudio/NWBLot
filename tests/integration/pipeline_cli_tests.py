#!/usr/bin/env python3

import argparse
import pathlib
import struct
import sys
import tempfile

from asset_pipeline.build_and_gather import run_pipeline_tests
from asset_pipeline.commands import (
    LIT_ASSET_BUILDER,
    LIT_ASSET_GATHERER,
    LIT_DEPENDENCY_COMPUTER,
    LIT_REPO_ROOT,
)
from asset_pipeline.prefab_dependencies import run_prefab_dependency_tests
from asset_pipeline.scene_dependencies import run_scene_subsystem_feature_tests
from asset_pipeline.skin_dependencies import run_skin_dependency_tests

LIT_MAIN = "__main__"


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser()
    parser.add_argument(LIT_DEPENDENCY_COMPUTER, type=pathlib.Path, required=True)
    parser.add_argument(LIT_ASSET_BUILDER, type=pathlib.Path, required=True)
    parser.add_argument(LIT_ASSET_GATHERER, type=pathlib.Path, required=True)
    parser.add_argument("--pipeline-launcher", type=pathlib.Path, required=True)
    parser.add_argument(LIT_REPO_ROOT, type=pathlib.Path, required=True)
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    try:
        for name in ("dependency_computer", "asset_builder", "asset_gatherer", "pipeline_launcher"):
            path = getattr(args, name).resolve()
            if not path.is_file():
                raise AssertionError(f"pipeline tool does not exist: {path}")
            setattr(args, name, path)
        args.repo_root = args.repo_root.resolve()
        with tempfile.TemporaryDirectory(prefix="nwb_pipeline_cli_") as temporary_directory:
            root = pathlib.Path(temporary_directory)
            run_pipeline_tests(args, root)
            run_skin_dependency_tests(args, root)
            run_scene_subsystem_feature_tests(args, root)
            run_prefab_dependency_tests(args, root)
    except (AssertionError, OSError, struct.error) as error:
        print(f"pipeline CLI integration failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == LIT_MAIN:
    sys.exit(main())

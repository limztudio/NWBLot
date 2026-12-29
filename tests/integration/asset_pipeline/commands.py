import pathlib
import subprocess

from asset_pipeline.artifacts import LIT_UTF_8

LIT_DEPENDENCY_COMPUTER = "--dependency-computer"
LIT_ASSET_BUILDER = "--asset-builder"
LIT_ASSET_GATHERER = "--asset-gatherer"
LIT_FILESYSTEM = "--filesystem"
LIT_TESTS = "tests"
LIT_REPO_ROOT = "--repo-root"
LIT_ASSET_ROOT = "--asset-root"
LIT_OUTPUT = "--output"
LIT_CONFIGURATION = "--configuration"
LIT_INPUT = "--input"
LIT_INPUT_LIST = "--input-list"
LIT_SKIP_BUILD = "--skip-build"
LOGIC_ROOT = "--logic-root"
SUBSYSTEM_ROOT = "--subsystem-root"
CHILD_TIMEOUT_SECONDS = 30.0


def run_command(command: list[str], working_directory: pathlib.Path, failure: bool = False) -> str:
    try:
        result = subprocess.run(command, cwd=working_directory, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding=LIT_UTF_8, errors="replace", timeout=CHILD_TIMEOUT_SECONDS, check=False,)
    except subprocess.TimeoutExpired as error:
        raise AssertionError(f"pipeline command timed out: {command}") from error
    allowed_codes = (1, 255, 0xFFFFFFFF) if failure else (0,)
    if result.returncode not in allowed_codes:
        raise AssertionError(f"pipeline command returned {result.returncode}, expected {allowed_codes}: {command}; " f"output tail:\n{result.stdout[-4000:]}")
    return result.stdout

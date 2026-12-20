#!/usr/bin/env python3

from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from pipeline_cli_tests import encode_artifact_bytes, run_command  # noqa: E402


def verify_project_gatherer(executable: Path, root: Path) -> None:
    first = root / "first.nwba"
    second = root / "second.nwba"
    output = root / "project output"
    payload = bytes(range(256)) * 17
    first.write_bytes(encode_artifact_bytes(0, bytes(32), b"", [(0, bytes(64), bytes([1]) * 64, b"", payload)]))
    second.write_bytes(encode_artifact_bytes(0, bytes(32), b"", [(0, bytes(64), bytes([2]) * 64, b"", b"replacement")]))
    command = [str(executable), "--output", str(output), "--input", str(first)]
    names = run_command([str(executable), "--list-filesystems"], root).splitlines()
    if names != ["single", "snapshot"]:
        raise AssertionError(f"Expected both project filesystems, got {names}")
    diagnostic = run_command(command, root, failure=True)
    if "multiple filesystems registered" not in diagnostic or "single, snapshot" not in diagnostic or output.exists():
        raise AssertionError(f"Expected selection before writing assets: {diagnostic[-2000:]}")
    run_command([*command, "--filesystem", "single"], root)
    project_file = output / "project.bin"
    if set(output.iterdir()) != {project_file} or project_file.read_bytes() != payload:
        raise AssertionError("The default-constructed project filesystem did not receive the exact payload")

    diagnostic = run_command([*command, "--filesystem", "volume"], root, failure=True)
    if "unknown filesystem 'volume'" not in diagnostic or "Registered filesystems: single, snapshot" not in diagnostic:
        raise AssertionError(f"Unexpected filesystem provider in project gatherer: {diagnostic[-2000:]}")

    diagnostic = run_command([*command, str(second), "--filesystem", "single"], root, failure=True)
    if "failed to write manifest payloads" not in diagnostic:
        raise AssertionError(f"The project filesystem did not reject the batch: {diagnostic[-2000:]}")
    if set(output.iterdir()) != {project_file} or project_file.read_bytes() != payload:
        raise AssertionError("Failed selection or rejected batch changed the published project file")

    manifest = root / "assets.list"
    manifest.write_text(second.name + "\n", encoding="utf-8")
    run_command([str(executable), "--filesystem", "single", "--input-list", str(manifest), "--output", str(output)], root)
    if set(output.iterdir()) != {project_file} or project_file.read_bytes() != b"replacement":
        raise AssertionError("An explicit project filesystem selection used the wrong publisher")

    snapshot = root / "snapshot output"
    run_command([str(executable), "--filesystem", "snapshot", "--input", str(first), "--output", str(snapshot)], root)
    snapshot_file = snapshot / "snapshot.bin"
    if set(snapshot.iterdir()) != {snapshot_file} or snapshot_file.read_bytes() != payload:
        raise AssertionError("The second filesystem did not receive the same asset")
    run_command([str(executable), "--list-filesystems", "--output", str(output)], root, failure=True)
    if project_file.read_bytes() != b"replacement":
        raise AssertionError("Listing filesystems unexpectedly published data")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="nwb-project-gather-") as directory:
        verify_project_gatherer(Path(sys.argv[1]).resolve(), Path(directory))

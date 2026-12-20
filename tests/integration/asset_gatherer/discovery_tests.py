#!/usr/bin/env python3

from pathlib import Path
import subprocess
import sys
import tempfile


def verify_discovery(cmake: str, generator: str, repo: Path, root: Path) -> None:
    source = root / "source"
    build = root / "build"
    source.mkdir()
    (source / "CMakeLists.txt").write_text(
        'cmake_minimum_required(VERSION 3.25)\n'
        'project(Discovery NONE)\n'
        'include("${NWB_REPOSITORY}/configuration/Filesystems.cmake")\n'
        'nwb_find_filesystem_packages("${CMAKE_CURRENT_SOURCE_DIR}" packages)\n'
        'file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/packages.txt" "${packages}")\n',
        encoding="utf-8",
    )

    def add(path: str) -> Path:
        file = source / path
        file.parent.mkdir(parents=True, exist_ok=True)
        file.touch()
        return file

    def check(*expected: Path) -> None:
        subprocess.run([cmake, "--build", str(build)], check=True)
        listed = (build / "packages.txt").read_text(encoding="utf-8")
        actual = [Path(value) for value in listed.split(";") if value]
        if sorted(actual) != sorted(expected):
            raise AssertionError(f"Expected filesystem packages {expected}, got {actual}")

    add("impl/fs_unused/helper.adhd")
    add("CoolStuff/First/assets/fs_art/filesystem.adhd")
    subprocess.run([cmake, "-S", str(source), "-B", str(build), "-G", generator, f"-DNWB_REPOSITORY={repo.as_posix()}"], check=True)
    check()
    engine = add("impl/fs_open/filesystem.adhd")
    first = add("CoolStuff/First/fs_a/filesystem.adhd")
    second = add("CoolStuff/First/fs_b/gather.adhd")
    check(engine.parent, first.parent, second.parent)
    override = add("CoolStuff/First/fs_a/gather.adhd")
    other = add("CoolStuff/Another Project/fs_c/filesystem.adhd")
    check(engine.parent, first.parent, second.parent, other.parent)
    override.unlink()
    second.unlink()
    engine.unlink()
    check(first.parent, other.parent)
    first.unlink()
    other.unlink()
    check()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="nwb-fs-discovery-") as directory:
        verify_discovery(sys.argv[1], sys.argv[2], Path(sys.argv[3]), Path(directory))

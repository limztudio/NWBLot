import os
import pathlib
import subprocess
import sys
import time

from .toolchain import run_subprocess_captured


def check_unchanged_output_mtime_preserved(compiler: pathlib.Path, root: pathlib.Path) -> None:
    stable_dir = root / "stable_mtime"
    stable_dir.mkdir()
    source = stable_dir / "stable.adhd"
    output = stable_dir / "out"
    command = [str(compiler), "--input", str(source), "--output", str(output)]

    source.write_text("const u32 s_Stable = 1u;\n", encoding="utf-8")
    first = run_subprocess_captured(command, cwd=stable_dir)
    if first.returncode != 0:
        raise AssertionError(f"initial compile failed: {first.stdout}\n{first.stderr}")

    header = output / "stable.adhd.h"
    generated = output / "stable.adhd.cpp"
    old_ns = header.stat().st_mtime_ns - 5_000_000_000
    os.utime(header, ns=(old_ns, old_ns))
    os.utime(generated, ns=(old_ns, old_ns))
    recorded_hdr_mtime = header.stat().st_mtime_ns
    recorded_cpp_mtime = generated.stat().st_mtime_ns

    second = run_subprocess_captured(command, cwd=stable_dir)
    if second.returncode != 0:
        raise AssertionError(f"unchanged recompile failed: {second.stdout}\n{second.stderr}")
    if header.stat().st_mtime_ns != recorded_hdr_mtime or generated.stat().st_mtime_ns != recorded_cpp_mtime:
        raise AssertionError("identical compiler output modified existing file mtime")

    source.write_text("const u32 s_Stable = 2u;\n", encoding="utf-8")
    third = run_subprocess_captured(command, cwd=stable_dir)
    if third.returncode != 0:
        raise AssertionError(f"changed recompile failed: {third.stdout}\n{third.stderr}")
    if "2u" not in header.read_text(encoding="utf-8") or header.stat().st_mtime_ns <= recorded_hdr_mtime:
        raise AssertionError("changed compiler output did not update file content and mtime")


def run_windows_output_publication_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    work = root / "publication"
    work.mkdir()
    source = work / "source.adhd"
    source.write_text("const u32 k = 1u;", encoding="utf-8")
    depfile = work / "source.d"
    depfile.write_text("sentinel", encoding="utf-8")
    command = [compiler, "--input", source, "--output", work / "out", "--depfile", depfile]
    with depfile.open("rb") as original, subprocess.Popen(
        command, cwd=work, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors="replace"
    ) as process:
        observed_backup = False
        deadline = time.monotonic() + 10
        while process.poll() is None and time.monotonic() < deadline:
            try:
                reservation = next(work.glob(".source.d.*.backup")).open("rb")
            except (StopIteration, FileNotFoundError, PermissionError):
                time.sleep(0.001)
                continue
            with reservation:
                observed_backup = True
                original.close()
                time.sleep(0.030)
            break
        stdout, stderr = process.communicate(timeout=15)
        if not observed_backup or process.returncode or depfile.read_text(encoding="utf-8") == "sentinel":
            raise AssertionError(f"temporary backup reader prevented publication: {stdout}\n{stderr}")

    depfile.write_text("sentinel", encoding="utf-8")
    with depfile.open("rb"):
        result = run_subprocess_captured(command, cwd=work, timeout=10)
    message = result.stdout + result.stderr
    if result.returncode == 0 or not all(part in message for part in ("source.d", "back up destination", "error 32")):
        raise AssertionError(f"locked depfile did not report the failed operation: {message}")
    if depfile.read_text(encoding="utf-8") != "sentinel" or any(work.glob(".source.d.*")):
        raise AssertionError("locked depfile changed or left unused staging files")


def check_output_collisions(compiler: pathlib.Path, root: pathlib.Path) -> None:
    source_dir = root / "source"
    include_dir = root / "include"
    output_dir = root / "output"
    source_dir.mkdir()
    include_dir.mkdir()
    source = source_dir / "input.adhd"
    source.write_text('#include "shared.adhd"\n', encoding="utf-8")
    (include_dir / "shared.adhd").write_text("", encoding="utf-8")
    command = [str(compiler), "--input", str(source), "--output", str(output_dir), "--include-dir", str(include_dir)]

    result = run_subprocess_captured(command, cwd=root)
    if result.returncode != 0:
        raise AssertionError(f"missing include did not fall back: {result.stdout}\n{result.stderr}")

    header = output_dir / "input.adhd.h"
    generated = output_dir / "input.adhd.cpp"
    header.write_text("header sentinel", encoding="utf-8")
    generated.write_text("source sentinel", encoding="utf-8")
    (source_dir / "shared.adhd").mkdir()
    result = run_subprocess_captured(command, cwd=root)
    if result.returncode == 0 or "failed to read include" not in result.stdout + result.stderr:
        raise AssertionError(f"unreadable include did not fail: {result.stdout}\n{result.stderr}")
    if header.read_text(encoding="utf-8") != "header sentinel" or generated.read_text(encoding="utf-8") != "source sentinel":
        raise AssertionError("failed include changed existing generated output")

    first_dir = root / "first"
    second_dir = root / "second"
    first_dir.mkdir()
    second_dir.mkdir()
    first = first_dir / "duplicate.adhd"
    first.write_text("", encoding="utf-8")
    output_header = output_dir / "duplicate.adhd.h"
    output_source = output_dir / "duplicate.adhd.cpp"
    output_header.write_text("header sentinel", encoding="utf-8")
    output_source.write_text("source sentinel", encoding="utf-8")
    variants = ("duplicate.adhd", "DUPLICATE.adhd") if sys.platform == "win32" else ("duplicate.adhd",)
    for variant in variants:
        second = second_dir / variant
        second.write_text("", encoding="utf-8")
        command = [str(compiler), "--input", str(first), "--input", str(second), "--output", str(output_dir)]
        result = run_subprocess_captured(command, cwd=root)
        if result.returncode == 0 or "same output name" not in result.stdout + result.stderr:
            raise AssertionError(f"colliding outputs did not fail: {result.stdout}\n{result.stderr}")
        if output_header.read_text(encoding="utf-8") != "header sentinel" or output_source.read_text(encoding="utf-8") != "source sentinel":
            raise AssertionError("colliding inputs changed existing generated output")

    absent_output = root / "not_created"
    command = [str(compiler), "--input", str(first), "--input", str(second), "--output", str(absent_output)]
    result = run_subprocess_captured(command, cwd=root)
    if result.returncode == 0 or absent_output.exists():
        raise AssertionError("colliding inputs created an output directory")

    for depfile in (first, output_header):
        command = [str(compiler), "--input", str(first), "--output", str(output_dir), "--depfile", str(depfile)]
        result = run_subprocess_captured(command, cwd=root)
        if result.returncode == 0 or first.read_text(encoding="utf-8") != "" or output_header.read_text(encoding="utf-8") != "header sentinel":
            raise AssertionError(f"depfile collision damaged input or output: {result.stdout}\n{result.stderr}")

    if sys.platform == "win32":
        drive_relative = first.drive + os.path.relpath(first, root)
        drive_rooted = str(first)[len(first.drive):]
        for depfile in (drive_relative, drive_rooted):
            command = [str(compiler), "--input", str(first), "--output", str(output_dir), "--depfile", depfile]
            result = run_subprocess_captured(command, cwd=root)
            if result.returncode == 0 or first.read_text(encoding="utf-8") != "" or output_header.read_text(encoding="utf-8") != "header sentinel":
                raise AssertionError(f"Windows path collision damaged input or output: {result.stdout}\n{result.stderr}")

    command = [str(compiler), "--input", str(first), "--input", str(output_header), "--output", str(output_dir)]
    result = run_subprocess_captured(command, cwd=root)
    if result.returncode == 0 or output_header.read_text(encoding="utf-8") != "header sentinel":
        raise AssertionError(f"output collision damaged a later input: {result.stdout}\n{result.stderr}")

    include_source = root / "include_source"
    include_source.mkdir()
    main_source = include_source / "with_include.adhd"
    included = include_source / "shared.adhd"
    main_source.write_text('#include "shared.adhd"\n', encoding="utf-8")
    included.write_text("", encoding="utf-8")
    command = [str(compiler), "--input", str(main_source), "--output", str(output_dir), "--depfile", str(included)]
    result = run_subprocess_captured(command, cwd=root)
    if result.returncode == 0 or included.read_text(encoding="utf-8") != "":
        raise AssertionError(f"depfile collision damaged an included source: {result.stdout}\n{result.stderr}")

    if sys.platform == "win32":
        source_forms = (main_source.drive + os.path.relpath(main_source, root), str(main_source)[len(main_source.drive):])
        for source_form in source_forms:
            command = [str(compiler), "--input", source_form, "--output", str(output_dir)]
            result = run_subprocess_captured(command, cwd=root)
            if result.returncode != 0:
                raise AssertionError(f"Windows source path failed to resolve its include: {result.stdout}\n{result.stderr}")

    invalid = second_dir / "invalid.adhd"
    invalid.write_text("class {", encoding="utf-8")
    command = [str(compiler), "--input", str(first), "--input", str(invalid), "--output", str(output_dir)]
    result = run_subprocess_captured(command, cwd=root)
    if result.returncode == 0 or output_header.read_text(encoding="utf-8") != "header sentinel" or output_source.read_text(encoding="utf-8") != "source sentinel":
        raise AssertionError(f"later compile failure changed earlier output: {result.stdout}\n{result.stderr}")

    distinct = second_dir / "distinct.adhd"
    distinct.write_text("", encoding="utf-8")
    output_header.write_text("header sentinel", encoding="utf-8")
    output_source.write_text("source sentinel", encoding="utf-8")
    blocked_source_output = output_dir / "distinct.adhd.cpp"
    blocked_source_output.mkdir()
    command = [str(compiler), "--input", str(first), "--input", str(distinct), "--output", str(output_dir)]
    result = run_subprocess_captured(command, cwd=root)
    if result.returncode == 0 or output_header.read_text(encoding="utf-8") != "header sentinel" or output_source.read_text(encoding="utf-8") != "source sentinel" or (output_dir / "distinct.adhd.h").exists():
        raise AssertionError(f"batch output write failure mutated earlier outputs: {result.stdout}\n{result.stderr}")
    blocked_source_output.rmdir()

    command = [str(compiler), "--input", str(first), "--input", str(distinct), "--output", str(output_dir)]
    result = run_subprocess_captured(command, cwd=root)
    if result.returncode != 0 or not (output_dir / "distinct.adhd.h").is_file():
        raise AssertionError(f"distinct outputs did not succeed: {result.stdout}\n{result.stderr}")

    hardlink_dep = root / "hardlink_dep.d"
    try:
        os.link(first, hardlink_dep)
    except OSError:
        print("SKIP: os.link unsupported on filesystem; skipping hardlinked depfile collision check")
        hardlink_dep = None
    if hardlink_dep is not None:
        command = [str(compiler), "--input", str(first), "--output", str(output_dir), "--depfile", str(hardlink_dep)]
        result = run_subprocess_captured(command, cwd=root)
        if result.returncode == 0:
            raise AssertionError("hardlinked depfile collision with input did not fail")
        hardlink_dep.unlink()

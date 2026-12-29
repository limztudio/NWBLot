import argparse
import os
import pathlib
import platform
import shutil
import subprocess
import sys
from collections.abc import Sequence

REPO_ROOT = pathlib.Path(__file__).resolve().parents[3]


def resolve_tool_arg(
    arg_value: str | None,
    missing_msg: str,
    *,
    required: bool,
    default_in_path: str | None = None,
    missing_default_msg: str = "",
) -> str | None:
    if arg_value:
        candidate = pathlib.Path(arg_value)
        if candidate.is_file():
            return os.path.abspath(arg_value)
        found = shutil.which(arg_value)
        if found:
            return found
        if required:
            raise AssertionError(missing_msg)
        return None
    if required and default_in_path and shutil.which(default_in_path) is None:
        raise AssertionError(missing_default_msg)
    return None


def run_subprocess_captured(
    command: Sequence[str | pathlib.Path],
    *,
    cwd: pathlib.Path,
    timeout: int = 30,
) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [str(part) for part in command],
        cwd=cwd,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=timeout,
        check=False,
    )


def run_adhd_compiler(
    compiler: pathlib.Path,
    args: Sequence[str | pathlib.Path],
    *,
    cwd: pathlib.Path,
    timeout: int = 30,
    expect_ok: bool | None = None,
    context: str = "",
) -> subprocess.CompletedProcess[str]:
    result = run_subprocess_captured([compiler, *args], cwd=cwd, timeout=timeout)
    if expect_ok is True and result.returncode != 0:
        label = context or "adhd_compiler"
        raise AssertionError(f"{label} failed:\n{result.stdout}\n{result.stderr}")
    if expect_ok is False and result.returncode == 0:
        label = context or "adhd_compiler"
        raise AssertionError(f"{label} unexpectedly succeeded:\n{result.stdout}\n{result.stderr}")
    return result
_CONFIGURED_CXX_COMPILER: str | None = None
_REQUIRE_CXX_COMPILER = False
_CONFIGURED_SPIRV_VAL: str | None = None
_REQUIRE_SPIRV_VAL = False
_LOGGED_CXX_SKIP = False
_LOGGED_SPIRV_VAL_SKIP = False
_CACHED_CLANG_ISA_FLAGS: dict[str, list[str]] = {}


def resolve_cxx_compiler() -> str | None:
    global _LOGGED_CXX_SKIP
    if _CONFIGURED_CXX_COMPILER is not None:
        return _CONFIGURED_CXX_COMPILER
    found = shutil.which("clang++")
    if found is None:
        if _REQUIRE_CXX_COMPILER:
            raise AssertionError("Required C++ compiler was not configured or found")
        if not _LOGGED_CXX_SKIP:
            print("SKIP: clang++ not found; skipping native C++ compile/run checks")
            _LOGGED_CXX_SKIP = True
    return found


def resolve_spirv_val(compiler: pathlib.Path | None = None) -> pathlib.Path | None:
    global _LOGGED_SPIRV_VAL_SKIP
    if _CONFIGURED_SPIRV_VAL is not None:
        return pathlib.Path(_CONFIGURED_SPIRV_VAL)
    exe_name = "spirv-val.exe" if sys.platform == "win32" else "spirv-val"
    if compiler is not None:
        same_dir = compiler.resolve().parent / exe_name
        if same_dir.is_file():
            return same_dir
    found = shutil.which("spirv-val")
    if found:
        return pathlib.Path(found)
    vulkan_sdk = os.environ.get("VULKAN_SDK")
    if vulkan_sdk:
        sdk_exe = pathlib.Path(vulkan_sdk) / "bin" / exe_name
        if sdk_exe.is_file():
            return sdk_exe
    if _REQUIRE_SPIRV_VAL:
        raise AssertionError("Required spirv-val tool was not configured or found")
    if not _LOGGED_SPIRV_VAL_SKIP:
        print("SKIP: spirv-val not found; skipping SPIR-V binary validation")
        _LOGGED_SPIRV_VAL_SKIP = True
    return None


def validate_spirv(
    spv_path: pathlib.Path,
    *,
    compiler: pathlib.Path,
    target_env: str = "vulkan1.2",
    label: str | None = None,
    extra_context: str = "",
) -> None:
    spirv_val = resolve_spirv_val(compiler)
    if spirv_val is None:
        return
    val_res = run_subprocess_captured([str(spirv_val), '--target-env', target_env, '--scalar-block-layout', str(spv_path)], cwd=spv_path.parent)
    if val_res.returncode != 0:
        desc = label or spv_path.name
        suffix = f"\n{extra_context}" if extra_context else ""
        raise AssertionError(f"spirv-val failed for {desc}:\n{val_res.stdout}\n{val_res.stderr}{suffix}")


def clang_isa_flags(clang_exe: str) -> list[str]:
    cached = _CACHED_CLANG_ISA_FLAGS.get(clang_exe)
    if cached is not None:
        return list(cached)
    stem = pathlib.Path(clang_exe).stem.lower()
    if stem in ("cl", "clang-cl"):
        _CACHED_CLANG_ISA_FLAGS[clang_exe] = []
        return []
    res = subprocess.run([clang_exe, "-dumpmachine"], capture_output=True, text=True, errors="replace", timeout=10, check=False)
    triple = res.stdout.strip().lower() if res.returncode == 0 else platform.machine().lower()
    flags = ["-mavx2", "-mfma", "-mf16c", "-msse4.2"] if triple.startswith(("x86_64", "amd64", "i686", "i386")) else []
    _CACHED_CLANG_ISA_FLAGS[clang_exe] = flags
    return list(flags)


def clang_cpp_common_flags(clang_exe: str, repo_root: pathlib.Path, gen_include_dir: pathlib.Path) -> list[str]:
    return [
        "-std=c++2c",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-fno-rtti",
        *clang_isa_flags(clang_exe),
        "-DFOUNDATION_DEBUG",
        "-D__TBB_NO_IMPLICIT_LINKAGE=1",
        "-D__TBBMALLOC_NO_IMPLICIT_LINKAGE=1",
        "-I", str(repo_root),
        "-I", str(gen_include_dir),
        "-isystem", str(repo_root / "3rd_parties" / "tsl"),
        "-isystem", str(repo_root / "3rd_parties" / "oneTBB" / "include"),
    ]


def find_slangc(compiler: pathlib.Path) -> pathlib.Path | None:
    exe_name = "slangc.exe" if sys.platform == "win32" else "slangc"
    same_dir = compiler.resolve().parent / exe_name
    if same_dir.is_file():
        return same_dir
    found = shutil.which("slangc")
    return pathlib.Path(found) if found else None


def require_slangc(compiler: pathlib.Path, context: str = "") -> pathlib.Path:
    slangc = find_slangc(compiler)
    if slangc is None:
        prefix = f"{context}: " if context else ""
        raise AssertionError(f"{prefix}slangc executable was not found in repository build tree or PATH")
    return slangc


def compile_slang_spirv(
    compiler: pathlib.Path,
    slangi_path: pathlib.Path,
    stage: str,
    entry: str,
    *,
    out_path: pathlib.Path | None = None,
    target: str = "spirv",
    profile: str | None = None,
    capability: str | None = "spirv_1_5",
    emit_directly: bool = False,
    extra_args: Sequence[str | pathlib.Path] = (),
    cwd: pathlib.Path | None = None,
    validate: bool = True,
    target_env: str = "vulkan1.2",
    label: str | None = None,
    extra_context: str = "",
) -> tuple[pathlib.Path, subprocess.CompletedProcess[str]]:
    slangc = require_slangc(compiler, label or entry)
    work_dir = cwd or slangi_path.parent
    dest = out_path or (work_dir / f"{entry}.spv")
    cmd: list[str | pathlib.Path] = [slangc, "-lang", "slang", slangi_path, "-target", target]
    if target in ("spirv", "spirv-asm"):
        for flag in ("-matrix-layout-row-major", "-fvk-use-scalar-layout"):
            if flag not in extra_args:
                cmd.append(flag)
    if emit_directly:
        cmd.extend(["-emit-spirv-directly", "-fvk-use-entrypoint-name"])
    if profile is not None:
        cmd.extend(["-profile", profile])
    elif capability is not None:
        cmd.extend(["-capability", capability])
    cmd.extend([*extra_args, "-stage", stage, "-entry", entry, "-o", dest])
    res = run_subprocess_captured(cmd, cwd=work_dir, timeout=30)
    if res.returncode != 0 or not dest.is_file() or dest.stat().st_size == 0:
        desc = label or f"{entry} ({stage})"
        suffix = f"\n{extra_context}" if extra_context else ""
        raise AssertionError(f"slangc {target} compilation of {desc} failed:\n{res.stdout}\n{res.stderr}{suffix}")
    if validate and target == "spirv":
        validate_spirv(dest, compiler=compiler, target_env=target_env, label=label or f"{entry} ({stage})", extra_context=extra_context)
    return dest, res


def compile_and_run_cxx(
    sources: Sequence[str | pathlib.Path],
    gen_include_dir: pathlib.Path,
    exe_path: pathlib.Path | None = None,
    *,
    extra_flags: Sequence[str] = (),
    cwd: pathlib.Path = REPO_ROOT,
    run_cwd: pathlib.Path | None = None,
    build_timeout: int = 60,
    run_timeout: int = 15,
    label: str = "C++ harness",
) -> subprocess.CompletedProcess[str] | None:
    clang_exe = resolve_cxx_compiler()
    if clang_exe is None:
        return None
    cmd: list[str] = [
        clang_exe,
        *extra_flags,
        *clang_cpp_common_flags(clang_exe, REPO_ROOT, gen_include_dir),
        *[str(src) for src in sources],
    ]
    if exe_path is not None:
        cmd.extend(["-o", str(exe_path)])
    build_res = run_subprocess_captured(cmd, cwd=cwd, timeout=build_timeout)
    if build_res.returncode != 0:
        raise AssertionError(f"clang++ build of {label} failed:\n{build_res.stdout}\n{build_res.stderr}")
    if exe_path is None:
        return build_res
    run_res = run_subprocess_captured([exe_path], cwd=run_cwd or exe_path.parent, timeout=run_timeout)
    if run_res.returncode != 0:
        raise AssertionError(f"{label} runtime check failed ({run_res.returncode}):\n{run_res.stdout}\n{run_res.stderr}")
    return run_res


def configure_tools(parsed: argparse.Namespace) -> pathlib.Path:
    global _CONFIGURED_CXX_COMPILER, _REQUIRE_CXX_COMPILER, _CONFIGURED_SPIRV_VAL, _REQUIRE_SPIRV_VAL

    _REQUIRE_CXX_COMPILER = bool(parsed.require_cxx_compiler)
    _CONFIGURED_CXX_COMPILER = resolve_tool_arg(
        parsed.cxx_compiler,
        f"Configured C++ compiler does not exist: {parsed.cxx_compiler}",
        required=_REQUIRE_CXX_COMPILER,
        default_in_path="clang++",
        missing_default_msg="--require-cxx-compiler set without --cxx-compiler or clang++ in PATH",
    )

    _REQUIRE_SPIRV_VAL = bool(parsed.require_spirv_val)
    _CONFIGURED_SPIRV_VAL = resolve_tool_arg(
        parsed.spirv_val,
        f"Configured spirv-val executable does not exist: {parsed.spirv_val}",
        required=_REQUIRE_SPIRV_VAL,
    )

    compiler = parsed.compiler.resolve()
    resolve_spirv_val(compiler)
    return compiler

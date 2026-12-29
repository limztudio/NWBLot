import os
import pathlib
import re
import shutil
import sys
import time

from .toolchain import run_adhd_compiler, run_subprocess_captured


def unescape_gcc_depfile_text(text: str) -> str:
    return re.sub(r"\\([ #:\\])", r"\1", text).replace("$$", "$").replace("\\", "/")


def ninja_escape(path: pathlib.Path) -> str:
    return path.as_posix().replace("$", "$$").replace(" ", "$ ").replace(":", "$:")


def run_canonical_include_regression_test(compiler: pathlib.Path, root: pathlib.Path) -> None:
    src_root = root / "canon_inc_src"
    sub_a_gpu = src_root / "sub_a" / "gpu"
    sub_b_gpu = src_root / "sub_b" / "gpu"
    sub_a_gpu.mkdir(parents=True)
    sub_b_gpu.mkdir(parents=True)

    (sub_a_gpu / "push_constants.adhd").write_text(
        "const u32 s_GroupSize = 16u;\n"
        "class SubAPush{\n"
        "    public u32 other = 0u;\n"
        "}\n",
        encoding="utf-8",
    )
    (sub_b_gpu / "push_constants.adhd").write_text(
        "const u32 s_GroupSizeB = 8u;\n"
        "class SubBPush{\n"
        "    public u32 value = 1u;\n"
        "}\n",
        encoding="utf-8",
    )
    (sub_b_gpu / "helper.adhd").write_text(
        '#include "push_constants.adhd"\n'
        "u32 HelperBias(const SubBPush push){ GroupMemoryBarrierWithGroupSync(); return push.value + 1u; }\n",
        encoding="utf-8",
    )
    pipe_adhd = sub_b_gpu / "pipe.adhd"
    pipe_adhd.write_text(
        '#include "helper.adhd"\n'
        "class CanonTestPipeline{\n"
        "    [numthreads(s_GroupSizeB, 1, 1)]\n"
        "    public void compute(const SubBPush push){\n"
        "        const u32 bias = HelperBias(push);\n"
        "    }\n"
        "}\n",
        encoding="utf-8",
    )

    out_dir = root / "canon_inc_out"
    out_dir.mkdir()
    result = run_adhd_compiler(compiler, ['--input', str(pipe_adhd), '--output', str(out_dir), '-I', str(src_root / 'sub_b'), '-I', str(src_root)], cwd=root)
    if result.returncode != 0:
        raise AssertionError(f"canonical include regression compile failed:\n{result.stdout}\n{result.stderr}")

    pipe_hdr = (out_dir / "pipe.adhd.h").read_text(encoding="utf-8")
    if '#include "sub_b/gpu/push_constants.adhd.h"' not in pipe_hdr:
        raise AssertionError(f"pipe.adhd.h missing canonical push_constants include:\n{pipe_hdr}")
    if "helper.adhd.h" in pipe_hdr:
        raise AssertionError(f"pipe.adhd.h unexpectedly included GPU helper header:\n{pipe_hdr}")

    gen_pipe_demo = src_root / "gen_pipe" / "impl" / "demo"
    gen_pipe_demo.mkdir(parents=True)
    (gen_pipe_demo / "pipe_stub.adhd").write_text("const u32 s_DemoPipeCount = 1u;\n", encoding="utf-8")
    host_dir = src_root / "impl" / "demo"
    host_dir.mkdir(parents=True)
    host_adhd = host_dir / "host.adhd"
    host_adhd.write_text(
        "#include <impl/demo/pipe_stub.adhd>\n"
        "u32 GetDemoCount(){ return s_DemoPipeCount; }\n",
        encoding="utf-8",
    )
    host_out = root / "canon_inc_host_out"
    host_out.mkdir()
    host_result = run_adhd_compiler(compiler, ['--input', str(host_adhd), '--output', str(host_out), '-I', str(src_root), '-I', str(src_root / 'gen_pipe')], cwd=root)
    if host_result.returncode != 0:
        raise AssertionError(f"canonical nested include compile failed:\n{host_result.stdout}\n{host_result.stderr}")
    host_hdr = (host_out / "host.adhd.h").read_text(encoding="utf-8")
    if '#include "impl/demo/pipe_stub.adhd.h"' not in host_hdr or "gen_pipe/" in host_hdr:
        raise AssertionError(f"host.adhd.h used wrong include path for nested -I root:\n{host_hdr}")

    ns_consts = src_root / "impl" / "demo" / "consts.adhd"
    ns_consts.write_text("const u32 s_CrossNsGroupSize = 16u;\n", encoding="utf-8")
    ns_smoke_dir = src_root / "tests" / "smoke"
    ns_smoke_dir.mkdir(parents=True)
    ns_pipe = ns_smoke_dir / "cross_ns_pipe.adhd"
    ns_pipe.write_text(
        "#include <impl/demo/consts.adhd>\n"
        "class CrossNsPipePipeline{\n"
        "    [numthreads(s_CrossNsGroupSize, 1, 1)]\n"
        "    public void compute(const u32 value){}\n"
        "}\n",
        encoding="utf-8",
    )
    ns_map = root / "canon_inc_namespaces.txt"
    ns_map.write_text(
        f"{ns_consts.resolve()}\tNWB::Impl\n{ns_pipe.resolve()}\tNWB::Tests::Smoke\n",
        encoding="utf-8",
    )
    ns_out = root / "canon_inc_ns_out"
    ns_out.mkdir()
    ns_res = run_adhd_compiler(compiler, ['--input', str(ns_pipe), '--output', str(ns_out), '--namespace', 'NWB::Tests::Smoke', '--namespace-map', str(ns_map), '-I', str(src_root)], cwd=root)
    if ns_res.returncode != 0:
        raise AssertionError(f"cross-ns numthreads compile failed:\n{ns_res.stdout}\n{ns_res.stderr}")
    ns_hdr = (ns_out / "cross_ns_pipe.adhd.h").read_text(encoding="utf-8")
    if "static_cast<::u32>(::NWB::Impl::s_CrossNsGroupSize)" not in ns_hdr:
        raise AssertionError(f"cross_ns_pipe.adhd.h missing qualified cross-namespace numthreads constant:\n{ns_hdr}")


def check_namespace_includes(compiler: pathlib.Path, root: pathlib.Path) -> None:
    ns_root = root / "ns_root"
    ns_sub = ns_root / "sub_pkg"
    ns_out = root / "ns_out"
    ns_sub.mkdir(parents=True)
    ns_input = ns_sub / "widget.adhd"
    ns_input.write_text("const u32 s_Value = 1u;\n", encoding="utf-8")
    rel_include_dir = os.path.relpath(ns_root, root)
    if sys.platform == "win32":
        rel_include_dir = rel_include_dir.upper()
    command = [str(compiler), "--input", str(ns_input), "--output", str(ns_out), "--include-dir", rel_include_dir]
    result = run_subprocess_captured(command, cwd=root)
    if result.returncode != 0 or "namespace NWB::SubPkg" not in (ns_out / "widget.adhd.h").read_text(encoding="utf-8"):
        raise AssertionError(f"relative/case-variant include-dir did not derive namespace: {result.stdout}\n{result.stderr}")

    bridge = ns_sub / "shader_bridge.adhd"
    bridge.write_text('#include "widget.adhd"\nu32 CurrentLane(){ return GpuIndex(); }\n', encoding="utf-8")
    host = ns_root / "host.adhd"
    host.write_text('#include "sub_pkg/shader_bridge.adhd"\nu32 ReadValue(){ return s_Value; }\n', encoding="utf-8")
    run_adhd_compiler(compiler, ["--input", host, "--output", ns_out], cwd=root, expect_ok=True,
                      context="nested local header imported through shader fragment without include directory")
    host_header = (ns_out / "host.adhd.h").read_text(encoding="utf-8")
    if '#include "sub_pkg/widget.adhd.h"' not in host_header or "shader_bridge.adhd.h" in host_header:
        raise AssertionError("transitive dependency lost its path relative to the host")

    operand = ns_sub / "operand.adhd"
    operand.write_text(
        "class Operand{\n"
        "    public u32 data = 0u;\n"
        "    public u32 operator-()const{ return GpuIndex(); }\n"
        "    public u32 operator-(const Operand rhs)const{ return rhs.data + GpuIndex(); }\n"
        "    public u32 operator[](const u32 index)const{ return index + GpuIndex(); }\n"
        "}\n", encoding="utf-8",
    )
    for access in ("-p", "p - p", "p[0u]"):
        host.write_text('#include "sub_pkg/operand.adhd"\n'
                        f'u32 Read(const Operand p){{ Vector<u32> host; return {access}; }}\n', encoding="utf-8")
        result = run_adhd_compiler(compiler, ["--input", host, "--output", ns_out], cwd=root,
                                   expect_ok=False, context=f"GPU-only operator {access} in host function")
        if "GPU-only operator cannot be used in CPU code" not in result.stdout + result.stderr:
            raise AssertionError(f"missing operator diagnostic for {access}\n{result.stdout}\n{result.stderr}")


def check_ninja_depfiles(compiler: pathlib.Path, root: pathlib.Path) -> None:
    ninja = shutil.which("ninja")
    if ninja:
        special_name = "source #$ space" if os.name == "nt" else "source #$ " + "\\ " + "\\" * 2 + " " + "\\" * 3 + " back\\slash:colon"
        special = root / special_name
        special.mkdir()
        dep_input = special / "input.adhd"
        dep_include = special / "shared #$.adhd"
        dep_input.write_text('#include "shared #$.adhd"\n', encoding="utf-8")
        dep_include.write_text("", encoding="utf-8")

        def make_escape(path: pathlib.Path) -> str:
            text = path.as_posix()
            out = []
            index = 0
            while index < len(text):
                if text[index] == "\\":
                    start = index
                    while index < len(text) and text[index] == "\\":
                        index += 1
                    count = index - start
                    out.append("\\" * (count * 2 if index < len(text) and text[index] == " " else count))
                    continue
                char = text[index]
                if char in " #:":
                    out.append("\\")
                elif char == "$":
                    out.append("$")
                out.append(char)
                index += 1
            return "".join(out)

        dep_second = special / "second.adhd"
        dep_second.write_text("", encoding="utf-8")
        for index, inputs in enumerate(((dep_input,), (dep_input, dep_second))):
            dep_output = root / f"dep_output_{index}"
            depfile = root / f"input_{index}.d"
            command = [str(compiler)]
            for item in inputs:
                command.extend(["--input", str(item)])
            command.extend(["--output", str(dep_output), "--depfile", str(depfile)])
            result = run_subprocess_captured(command, cwd=root)
            if result.returncode != 0:
                raise AssertionError(f"depfile compilation failed: {result.stdout}\n{result.stderr}")
            dep_content = depfile.read_text(encoding="utf-8")
            generated = tuple(dep_output / f"{item.stem}.adhd.{suffix}" for item in inputs for suffix in ("h", "cpp"))
            for path in generated:
                path.unlink()
            touch = "; ".join(f"open(r'{path.as_posix()}', 'a').close()" for path in generated)
            command_text = f'"{sys.executable}" -c "{touch}"'.replace("$", "$$")
            manifest = root / f"build_{index}.ninja"
            manifest.write_text(f"rule generate\n  command = {command_text}\n  depfile = {ninja_escape(depfile)}\n  deps = gcc\nbuild {' '.join(ninja_escape(path) for path in generated)}: generate\n", encoding="utf-8")
            result = run_subprocess_captured([ninja, '-f', str(manifest)], cwd=root)
            if result.returncode != 0:
                raise AssertionError(f"Ninja could not consume depfile: {result.stdout}\n{result.stderr}")
            result = run_subprocess_captured([ninja, '-f', str(manifest), '-t', 'deps', str(generated[0])], cwd=root)
            expected = (*inputs, dep_include)
            dependency_output = result.stdout.replace("\\", "/") if os.name == "nt" else result.stdout
            if result.returncode != 0 or any(path.as_posix() not in dependency_output for path in expected):
                raise AssertionError(f"Ninja lost depfile dependencies: {result.stdout}\n{result.stderr}")
            timestamp = generated[0].stat().st_mtime_ns + 2_000_000_000
            os.utime(dep_input, ns=(timestamp, timestamp))
            result = run_subprocess_captured([ninja, '-f', str(manifest)], cwd=root)
            if result.returncode != 0 or "[1/1]" not in result.stdout:
                raise AssertionError(f"Ninja did not rebuild after a dependency changed: {result.stdout}\n{result.stderr}")
            make = shutil.which("make") if os.name != "nt" else None
            if os.name != "nt" and not make:
                print("SKIP: make not found; skipping Make depfile rebuild check")
            if make:
                make_depfile = root / f"make_input_{index}.d"
                make_depfile.write_text(dep_content, encoding="utf-8")
                makefile = root / f"build_{index}.mk"
                makefile.write_text(f"include {make_depfile.name}\n{make_escape(generated[0])}:\n\t@:\n", encoding="utf-8")
                timestamp = time.time_ns() - 1_000_000_000
                os.utime(dep_input, ns=(timestamp, timestamp))
                os.utime(generated[0], ns=(timestamp - 1_000_000_000, timestamp - 1_000_000_000))
                result = run_subprocess_captured([make, '-q', '-f', str(makefile), str(generated[0])], cwd=root)
                if result.returncode != 1:
                    raise AssertionError(f"Make did not detect the changed dependency: {result.stdout}\n{result.stderr}")

        if os.name != "nt":
            bad_cases = (("source\tbad", False), ("source;bad", False), ("source\\#bad", False), ("source\\:bad", False), ("source\\$bad", False), ("source?bad", False), ("source%bad", False), ("source=bad", False), ("source[bad]", False), ("~", True))
            for index, (directory, relative_input) in enumerate(bad_cases):
                bad_dir = root / directory
                bad_dir.mkdir()
                bad_input = bad_dir / "input.adhd"
                bad_input.write_text("", encoding="utf-8")
                bad_output = root / f"bad_dep_output_{index}"
                bad_output.mkdir()
                bad_header = bad_output / "input.adhd.h"
                bad_source = bad_output / "input.adhd.cpp"
                bad_depfile = root / f"bad_input_{index}.d"
                for path in (bad_header, bad_source, bad_depfile):
                    path.write_text("sentinel", encoding="utf-8")
                input_arg = bad_input.relative_to(root) if relative_input else bad_input
                command = [str(compiler), "--input", str(input_arg), "--output", str(bad_output), "--depfile", str(bad_depfile)]
                result = run_subprocess_captured(command, cwd=root)
                if result.returncode == 0 or "cannot be represented safely" not in result.stdout + result.stderr:
                    raise AssertionError(f"unsafe depfile path {directory!r} was accepted: {result.stdout}\n{result.stderr}")
                if any(path.read_text(encoding="utf-8") != "sentinel" for path in (bad_header, bad_source, bad_depfile)):
                    raise AssertionError("unsafe depfile path changed existing outputs")

            tail_include = root / "tail;bad.adhd"
            tail_include.write_text("", encoding="utf-8")
            tail_input = root / "tail_input.adhd"
            tail_input.write_text('#include "tail;bad.adhd"\n', encoding="utf-8")
            tail_output = root / "tail_output"
            tail_output.mkdir()
            tail_header = tail_output / "tail_input.adhd.h"
            tail_source = tail_output / "tail_input.adhd.cpp"
            tail_depfile = root / "tail_input.d"
            for path in (tail_header, tail_source, tail_depfile):
                path.write_text("sentinel", encoding="utf-8")
            command = [str(compiler), "--input", str(tail_input), "--output", str(tail_output), "--depfile", str(tail_depfile)]
            result = run_subprocess_captured(command, cwd=root)
            if result.returncode == 0 or "cannot be represented safely" not in result.stdout + result.stderr:
                raise AssertionError(f"unsafe included depfile path was accepted: {result.stdout}\n{result.stderr}")
            if any(path.read_text(encoding="utf-8") != "sentinel" for path in (tail_header, tail_source, tail_depfile)):
                raise AssertionError("unsafe included depfile path changed existing outputs")

            for index, name in enumerate(("terminal:", "terminal\\")):
                terminal_input = root / name
                terminal_input.write_text("", encoding="utf-8")
                terminal_output = root / f"terminal_output_{index}"
                terminal_output.mkdir()
                terminal_header = terminal_output / f"{name}.adhd.h"
                terminal_source = terminal_output / f"{name}.adhd.cpp"
                terminal_depfile = root / f"terminal_{index}.d"
                for path in (terminal_header, terminal_source, terminal_depfile):
                    path.write_text("sentinel", encoding="utf-8")
                command = [str(compiler), "--input", str(terminal_input), "--output", str(terminal_output), "--depfile", str(terminal_depfile)]
                result = run_subprocess_captured(command, cwd=root)
                if result.returncode == 0 or "cannot be represented safely" not in result.stdout + result.stderr:
                    raise AssertionError(f"unsafe terminal depfile path {name!r} was accepted: {result.stdout}\n{result.stderr}")
                if any(path.read_text(encoding="utf-8") != "sentinel" for path in (terminal_header, terminal_source, terminal_depfile)):
                    raise AssertionError("unsafe terminal depfile path changed existing outputs")
    else:
        print("SKIP: Ninja depfile consumption check (Ninja not available)")

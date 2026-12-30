import os
import pathlib

from .dependencies import unescape_gcc_depfile_text
from .toolchain import run_adhd_compiler, run_subprocess_captured


def run_slang_extern_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    slang_root = root / "slang_import_cli"
    slang_inc = slang_root / "inc"
    sdk_dir = slang_inc / "shader_sdk"
    slang_src = slang_root / "src"
    slang_out = slang_root / "out"
    sdk_dir.mkdir(parents=True)
    slang_src.mkdir(parents=True)

    detail_header = sdk_dir / "native_detail.slangi"
    detail_header.write_text(
        "#pragma once\n"
        "enum NativeMode : uint32_t{\n"
        "    Off = 0u,\n"
        "    On = 1u\n"
        "};\n",
        encoding="utf-8",
    )
    ops_header = sdk_dir / "native_ops.slang"
    ops_header.write_text(
        "#pragma once\n"
        '#include "native_detail.slangi"\n'
        "#if defined(NWB_SLANG_CLI_ENABLED) && (NWB_SLANG_CLI_SCALE == 2)\n"
        "static const uint32_t kNativeScale = 2u;\n"
        "struct NativePacket{\n"
        "    uint count;\n"
        "    uint doubled() { return count * NWB_SLANG_CLI_SCALE; }\n"
        "};\n"
        "float NativeCompute(float x, NativeMode mode){\n"
        "    return mode == NativeMode::On ? x * kNativeScale : 0.0f;\n"
        "}\n"
        "#endif\n",
        encoding="utf-8",
    )

    consumer = slang_src / "consumer.adhd"
    consumer.write_text(
        '[gpu_kernel(1, 1, 1)]\n'
        "void main(){\n"
        "    NativePacket pkt;\n"
        "    pkt.count = kNativeScale;\n"
        "    const u32 d = pkt.doubled();\n"
        "    const f32 v = NativeCompute(cast<f32>(d), NativeMode::On);\n"
        "    if(v < 0.0f)\n"
        "        return;\n"
        "}\n",
        encoding="utf-8",
    )
    slang_depfile = slang_root / "consumer.d"
    emitted_externs = slang_root / "emitted.slang.extern.adhd"

    command = [
        str(compiler),
        "--input",
        str(consumer),
        "--output",
        str(slang_out),
        "--depfile",
        str(slang_depfile),
        "--slang-header",
        "shader_sdk/native_ops.slang",
        "--slang-include-dir",
        str(slang_inc),
        "--slang-define",
        "NWB_SLANG_CLI_ENABLED=1",
        "--slang-define",
        "NWB_SLANG_CLI_SCALE=2",
        "--emit-slang-externs",
        str(emitted_externs),
    ]
    result = run_subprocess_captured(command, cwd=root)
    if result.returncode != 0:
        raise AssertionError(f"--slang-header compilation failed: {result.stdout}\n{result.stderr}")

    gen_slang = (slang_out / "consumer.adhd.slangi").read_text(encoding="utf-8")
    if '#include "shader_sdk/native_ops.slang"' not in gen_slang:
        raise AssertionError(f"generated slang missing native header include:\n{gen_slang}")
    if "NativePacket" not in gen_slang or "NativeMode::On" not in gen_slang or "NativeCompute" not in gen_slang:
        raise AssertionError(f"generated slang missing imported native Slang symbols:\n{gen_slang}")

    externs_text = emitted_externs.read_text(encoding="utf-8")
    if 'slang_header("shader_sdk/native_ops.slang")' not in externs_text:
        raise AssertionError(f"emitted slang externs missing slang_header:\n{externs_text}")
    if "NativePacket" not in externs_text or "NativeCompute" not in externs_text:
        raise AssertionError(f"emitted slang externs missing imported decls:\n{externs_text}")

    dep_text = unescape_gcc_depfile_text(slang_depfile.read_text(encoding="utf-8")).lower()
    if ops_header.as_posix().lower() not in dep_text or detail_header.as_posix().lower() not in dep_text:
        raise AssertionError(f"depfile missing imported Slang headers:\n{dep_text}")

    standalone = slang_src / "standalone.adhd"
    standalone.write_text(
        '#include "emitted.slang.extern.adhd"\n'
        '[gpu_kernel(1, 1, 1)]\n'
        "void main(){\n"
        "    const f32 v = NativeCompute(1.0f, NativeMode::On);\n"
        "    if(v < 0.0f)\n"
        "        return;\n"
        "}\n",
        encoding="utf-8",
    )
    standalone_out = slang_root / "standalone_out"
    result = run_adhd_compiler(
        compiler,
        ['--input', str(standalone), '--output', str(standalone_out), '--include-dir', str(slang_root), '--slang-include-dir', str(slang_inc), '--slang-define', 'NWB_SLANG_CLI_ENABLED=1', '--slang-define', 'NWB_SLANG_CLI_SCALE=2'],
        cwd=root
    )
    if result.returncode != 0:
        raise AssertionError(f"standalone compile with emitted slang externs failed: {result.stdout}\n{result.stderr}")
    standalone_slang = (standalone_out / "standalone.adhd.slangi").read_text(encoding="utf-8")
    if '#include "shader_sdk/native_ops.slang"' not in standalone_slang or "NativeCompute(" not in standalone_slang:
        raise AssertionError(f"standalone slang output missing include or call:\n{standalone_slang}")


def run_shader_list_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    shader_root = root / "shader_list_cli"
    src_root = shader_root / "src"
    shader_dir = src_root / "impl" / "ecs_render" / "deferred" / "gpu"
    shader_dir.mkdir(parents=True)

    cs_file = shader_dir / "lighting_cs.adhd"
    cs_file.write_text(
        "class DeferredLightingPipeline{\r\n"
        "    [numthreads(8, 8, 1), shader_define(\"FOO\", \"0\", \"1\")]\r\n"
        "    public void compute(){}\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    ps_file = shader_dir / "overlay_ps.adhd"
    ps_file.write_text(
        "[gpu_pipeline]\r\n"
        "class OverlayPipe{\r\n"
        "    public f32x4 fragment(){ return f32x4(1.0f); }\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    gen_root = shader_root / "gen"
    list_out = gen_root / "impl" / "ecs_render" / "adhd_shaders.list"
    dep_out = gen_root / "impl" / "ecs_render" / "adhd_shaders.list.d"
    cmd = [
        str(compiler),
        "--input",
        str(cs_file),
        "--input",
        str(ps_file),
        "--emit-shader-list",
        str(list_out),
        "--depfile",
        str(dep_out),
        "-I",
        str(src_root),
    ]
    initial_list_result = run_subprocess_captured(cmd, cwd=root)
    if initial_list_result.returncode != 0:
        raise AssertionError(f"standalone --emit-shader-list failed: {initial_list_result.stdout}\n{initial_list_result.stderr}")
    list_lines = [line.strip() for line in list_out.read_text(encoding="utf-8").splitlines() if line.strip()]
    expected_list_lines = sorted([cs_file.resolve().as_posix(), ps_file.resolve().as_posix()])
    if list_lines != expected_list_lines:
        raise AssertionError(f"unexpected --emit-shader-list output: {list_lines!r} != {expected_list_lines!r}")
    dep_text = dep_out.read_text(encoding="utf-8")
    if "lighting_cs.adhd" not in dep_text or "overlay_ps.adhd" not in dep_text:
        raise AssertionError(f"shader_list depfile missing shader inputs:\n{dep_text}")

    inputs = shader_root / "source paths.list"
    inputs.write_bytes(f"\ufeff{cs_file}\r\n{ps_file}\r\n".encode("utf-8"))
    from_list = gen_root / "from_list.shaders"
    list_arguments = ["--input-list", inputs, "--emit-shader-list", from_list, "-I", src_root]
    run_adhd_compiler(compiler, list_arguments, cwd=root, expect_ok=True)
    if from_list.read_bytes() != list_out.read_bytes():
        raise AssertionError("The compiler lost shader inputs supplied by the build's input list")
    inputs.write_bytes(f"{cs_file}\n\n{ps_file}\n".encode("utf-8"))
    error = run_adhd_compiler(compiler, list_arguments, cwd=root, expect_ok=False)
    if "empty path" not in error.stdout + error.stderr or from_list.read_bytes() != list_out.read_bytes():
        raise AssertionError("An invalid compiler input list changed the published shader list")

    macro = shader_dir / "threads.adhd"
    macro.write_text('#define ENTRY [numthreads(8), shader_define("BROKEN", "0", "1")]\n', encoding="utf-8")
    consumer = shader_dir / "macro.adhd"
    consumer.write_text(
        '#include "threads.adhd"\nclass MacroPipe{\n    ENTRY public void compute(){\n'
        '#if BROKEN\n        Vector<u32> host;\n#endif\n    }\n}\n',
        encoding="utf-8",
    )
    macro_list = gen_root / "macro.list"
    macro_flags = ["--input", consumer, "-I", shader_dir]
    run_adhd_compiler(compiler, [*macro_flags, "--emit-shader-list", macro_list], cwd=root, expect_ok=True)
    if macro_list.read_text(encoding="utf-8").strip() != consumer.resolve().as_posix():
        raise AssertionError("included stage macro was missing from shader discovery")
    for extra in ([], ["--no-emit-slang"]):
        result = run_adhd_compiler(compiler, [*macro_flags, "-o", gen_root, *extra], cwd=root)
        if result.returncode == 0 or "[variant BROKEN=1]" not in result.stdout + result.stderr:
            raise AssertionError("included stage macro bypassed variant validation")

    old_ns = list_out.stat().st_mtime_ns - 5_000_000_000
    os.utime(list_out, ns=(old_ns, old_ns))
    recorded_mtime = list_out.stat().st_mtime_ns
    repeated_list_result = run_subprocess_captured(cmd, cwd=root)
    if repeated_list_result.returncode != 0:
        raise AssertionError(f"repeated --emit-shader-list failed: {repeated_list_result.stdout}\n{repeated_list_result.stderr}")
    if list_out.stat().st_mtime_ns != recorded_mtime:
        raise AssertionError("identical --emit-shader-list output modified existing file mtime")

    retired_res = run_adhd_compiler(compiler, ['--input', str(cs_file), '--emit-shader-ids', str(gen_root / 'retired.adhd'), '-I', str(src_root)], cwd=root)
    if retired_res.returncode == 0:
        raise AssertionError("retired --emit-shader-ids flag was unexpectedly accepted")

    non_shader = src_root / "helper.adhd"
    non_shader.write_text("const u32 kHelper = 1u;\r\n", encoding="utf-8")
    mixed_list_out = gen_root / "impl" / "ecs_render" / "mixed_shaders.list"
    kernel_src = src_root / "simple_kernel.adhd"
    kernel_src.write_text("[gpu_kernel(1)]\r\nvoid SimpleKernel(mut GpuSpan<u32> dst){ dst[GpuIndex()] = 1u; }\r\n", encoding="utf-8")
    res_mixed = run_adhd_compiler(compiler, ['--input', str(non_shader), '--input', str(cs_file), '--input', str(kernel_src), '--emit-shader-list', str(mixed_list_out), '-I', str(src_root)], cwd=root)
    if res_mixed.returncode != 0:
        raise AssertionError(f"mixed --emit-shader-list failed: {res_mixed.stdout}\n{res_mixed.stderr}")
    mixed_list_lines = [line.strip() for line in mixed_list_out.read_text(encoding="utf-8").splitlines() if line.strip()]
    expected_mixed_paths = sorted([cs_file.resolve().as_posix(), kernel_src.resolve().as_posix()])
    if mixed_list_lines != expected_mixed_paths:
        raise AssertionError(f"unexpected --emit-shader-list output: {mixed_list_lines!r} != {expected_mixed_paths!r}")

    leaf_inc = src_root / "leaf_inc.adhd"
    leaf_inc.write_text("const u32 s_LeafBias = 3u;\r\n", encoding="utf-8")
    mid_inc = src_root / "mid_inc.adhd"
    mid_inc.write_text('#include "leaf_inc.adhd"\r\nu32 MidBias(){ return s_LeafBias + 1u; }\r\n', encoding="utf-8")
    top_shader = src_root / "top_transitive_cs.adhd"
    top_shader.write_text('#include "mid_inc.adhd"\r\n[gpu_kernel(1)]\r\nvoid TopTransitive(mut GpuSpan<u32> dst){ dst[GpuIndex()] = MidBias(); }\r\n', encoding="utf-8")
    trans_list_out = gen_root / "impl" / "ecs_render" / "trans_shaders.list"
    trans_dep_out = gen_root / "impl" / "ecs_render" / "trans_shaders.list.d"
    res_trans = run_adhd_compiler(compiler, ['--input', str(top_shader), '--emit-shader-list', str(trans_list_out), '--depfile', str(trans_dep_out), '-I', str(src_root)], cwd=root)
    if res_trans.returncode != 0:
        raise AssertionError(f"transitive --emit-shader-list failed: {res_trans.stdout}\n{res_trans.stderr}")
    trans_dep_text = trans_dep_out.read_text(encoding="utf-8")
    if "mid_inc.adhd" not in trans_dep_text or "leaf_inc.adhd" not in trans_dep_text:
        raise AssertionError(f"shader_list depfile missing transitive includes:\n{trans_dep_text}")

    no_slang_out = gen_root / "no_slang_out"
    no_slang_dep = gen_root / "no_slang_out" / "top_transitive_cs.d"
    res_no_slang = run_adhd_compiler(compiler, ['--input', str(top_shader), '--output', str(no_slang_out), '--depfile', str(no_slang_dep), '--no-emit-slang', '-I', str(src_root)], cwd=root)
    if res_no_slang.returncode != 0:
        raise AssertionError(f"--no-emit-slang compile failed: {res_no_slang.stdout}\n{res_no_slang.stderr}")
    if not (no_slang_out / "top_transitive_cs.adhd.h").is_file() or not (no_slang_out / "top_transitive_cs.adhd.cpp").is_file():
        raise AssertionError("--no-emit-slang missing expected .adhd.h/.adhd.cpp outputs")
    if (no_slang_out / "top_transitive_cs.adhd.slangi").exists():
        raise AssertionError("--no-emit-slang unexpectedly wrote .adhd.slangi")
    no_slang_dep_text = no_slang_dep.read_text(encoding="utf-8")
    if ".adhd.slangi" in no_slang_dep_text or "leaf_inc.adhd" not in no_slang_dep_text:
        raise AssertionError(f"unexpected --no-emit-slang depfile:\n{no_slang_dep_text}")

    bad_generated_inc = src_root / "bad_generated_inc_cs.adhd"
    bad_generated_inc.write_text(
        "#include_generated \"foo/generated/bar.adhd\"\r\n"
        "[gpu_kernel(1, 1, 1)]\r\n"
        "void main(){}\r\n",
        encoding="utf-8",
    )
    deferred_out = root / "bad_generated_inc_out"
    res_generated_inc = run_adhd_compiler(compiler, ['--input', str(bad_generated_inc), '--output', str(deferred_out), '-I', str(src_root)], cwd=root)
    if res_generated_inc.returncode == 0:
        raise AssertionError("standalone shader with retired #include_generated directive was unexpectedly accepted")

    bad_missing_inc = src_root / "bad_missing_inc_cs.adhd"
    bad_missing_inc.write_text(
        "#include \"does_not_exist.adhd\"\r\n"
        "[gpu_kernel(1, 1, 1)]\r\n"
        "void main(){}\r\n",
        encoding="utf-8",
    )
    res_bad_inc = run_adhd_compiler(compiler, ['--input', str(bad_missing_inc), '--output', str(deferred_out), '-I', str(src_root)], cwd=root)
    if res_bad_inc.returncode == 0:
        raise AssertionError("standalone shader with missing non-generated include was unexpectedly accepted")

    bad_regular_gen_inc = src_root / "bad_regular_gen_inc_cs.adhd"
    bad_regular_gen_inc.write_text(
        "#include \"foo/generated/missing.adhd\"\r\n"
        "[gpu_kernel(1, 1, 1)]\r\n"
        "void main(){}\r\n",
        encoding="utf-8",
    )
    res_bad_gen_inc = run_adhd_compiler(compiler, ['--input', str(bad_regular_gen_inc), '--output', str(deferred_out), '-I', str(src_root)], cwd=root)
    if res_bad_gen_inc.returncode == 0:
        raise AssertionError("regular #include referencing missing generated/ path was unexpectedly skipped")

    bad_shader = src_root / "bad_cook.adhd"
    for bad_text, expected_diag in (
        ("[shader(\"compute\"), numthreads(1, 1, 1)]\r\nvoid main(){}\r\n", "'[shader(...)]' is retired"),
        ("[gpu_kernel(1, 1, 1), shader_mesh_compute_shadow(true)]\r\nvoid main(){}\r\n", "'shader_mesh_compute_shadow' attribute is prohibited"),
        ("[gpu_kernel(1, 1, 1), shader_ray_query]\r\nvoid main(){}\r\n", "'shader_ray_query' attribute is prohibited"),
        ("[gpu_kernel(1, 1, 1), require(spvGroupNonUniform)]\r\nvoid main(){}\r\n", "'require' attribute is prohibited"),
        ("[gpu_kernel(1, 1, 1), shader_name(\"impl/bad/cs\")]\r\nvoid main(){}\r\n", "'[shader_name]' attribute is prohibited in adhd"),
    ):
        bad_shader.write_text(bad_text, encoding="utf-8")
        res_bad = run_adhd_compiler(compiler, ['--input', str(bad_shader), '--emit-shader-list', str(list_out), '-I', str(src_root)], cwd=root)
        if res_bad.returncode == 0 or expected_diag not in res_bad.stdout + res_bad.stderr:
            raise AssertionError(f"retired shader attr was unexpectedly accepted by --emit-shader-list: {res_bad.stdout}\n{res_bad.stderr}")

    auto_src = root / "auto_deduce.adhd"
    auto_out = root / "auto_deduce_out"
    auto_src.write_text(
        "class EmbeddedValue{ public u32 value = 1u; }\n"
        "[reflect] class ReflectedOwner{\n"
        "    public EmbeddedValue item;\n"
        "    private Vector<u8> bytes;\n"
        "    private Vector<u8> cloneBytes()const{ return this.bytes; }\n"
        "    public usize run()const{ return this.cloneBytes().size(); }\n"
        "}\n",
        encoding="utf-8",
    )
    auto_res = run_adhd_compiler(compiler, ['--input', str(auto_src), '--output', str(auto_out)], cwd=root)
    if auto_res.returncode != 0:
        raise AssertionError(f"auto_deduce compile failed: {auto_res.stdout}\n{auto_res.stderr}")
    auto_hdr = (auto_out / "auto_deduce.adhd.h").read_text(encoding="utf-8")
    auto_cpp = (auto_out / "auto_deduce.adhd.cpp").read_text(encoding="utf-8")
    if "class EmbeddedValue" not in auto_hdr or "EmbeddedValue::reflectedFieldName" not in auto_cpp:
        raise AssertionError("same-TU [reflect] propagation did not emit reflection for EmbeddedValue")
    if "__adhd_caller_arena = (*this->__adhd_arena)" not in (auto_hdr + auto_cpp):
        raise AssertionError("private method on arena-bearing class did not auto-deduce owner-arena return")

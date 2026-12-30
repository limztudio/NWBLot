import pathlib
import re

from .toolchain import REPO_ROOT, compile_and_run_cxx, compile_slang_spirv, resolve_cxx_compiler, run_adhd_compiler


def run_shared_specialization_cli_test(compiler: pathlib.Path, root: pathlib.Path) -> None:
    folder = root / "shared_specialization"
    folder.mkdir()
    owner = folder / "cell.adhd"
    left = folder / "left.adhd"
    right = folder / "right.adhd"
    output = folder / "generated"
    owner.write_text(
        "class Slot{ public u32 count = 0u; }\n"
        "class Cell<T>{ public T value; public Slot slot; "
        "public void reset(){ mut Slot entry = this.slot; entry.count = 0u; } }\n",
        encoding="utf-8",
    )
    left.write_text(
        '#include "cell.adhd"\n'
        '[cpp_header("<sdk/width.h>"), cpp_name("SDK_WIDTH")] extern const u32 extWidth;\n'
        'type Word = u32;\nclass Left{ public Cell<Array<Word, 2u>> cell; public Array<u32, extWidth> values; }\n',
        encoding="utf-8",
    )
    right.write_text(
        '#include "cell.adhd"\n'
        'class Right{ public Cell<Array<u32, 2>> cell; public Cell<Array<u32, 3u>> wider; }\n',
        encoding="utf-8",
    )
    names = {owner: "Cells", left: "LeftClient", right: "RightClient"}
    namespace_map = folder / "namespaces.txt"
    namespace_map.write_text("".join(f"{path.resolve()}\t{namespace}\n" for path, namespace in names.items()), encoding="utf-8")
    guards = {}
    for path, namespace in names.items():
        result = run_adhd_compiler(compiler, ['--input', str(path), '--output', str(output), '--namespace', namespace, '--namespace-map', str(namespace_map), '-I', str(folder)], cwd=folder)
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)
        header = (output / (path.name + ".h")).read_text(encoding="utf-8")
        guards[path] = {line for line in header.splitlines() if line.startswith("#ifndef NWB_ADHD_CLASS_SPECIALIZATION_Cell_")}
        if path != owner and ("namespace Cells{" not in header or f"namespace {namespace}{{" not in header):
            raise AssertionError(f"specialization in the wrong namespace:\n{header}")
        if path == left and "#include <sdk/width.h>" not in header:
            raise AssertionError(f"array capacity omitted its external constant header:\n{header}")
        if path != owner and "entry->count" not in header:
            raise AssertionError(f"imported specialization did not lower its borrowed local:\n{header}")
    if len(guards[left]) != 1 or len(guards[right]) != 2 or not guards[left] < guards[right]:
        raise AssertionError(f"independent imports disagree on the specialization guards: {guards}")


def run_optimized_descriptor_indexing_test(compiler: pathlib.Path, root: pathlib.Path) -> None:
    source = root / "descriptor_indexing.adhd"
    source.write_text(
        "class Record{ public u32 first = 0u; public u32 count = 0u; }\n"
        "class DescriptorLookupPipeline{\n"
        "    [numthreads(64)]\n"
        "    public void compute(const GpuBuffer<u32> slots, mut GpuBuffer<u32> counts){\n"
        "        const u32 lane = GpuIndex3().x;\n"
        "        const GpuBuffer<Record> records = GpuBuffer<Record>(slots[lane]);\n"
        "        counts[lane] = records[1u].count;\n"
        "    }\n"
        "}\n",
        encoding="utf-8",
    )
    run_adhd_compiler(compiler, ["--input", source, "--output", root], cwd=root, expect_ok=True)
    for optimization in ("-O2", "-O3"):
        asm_path, _ = compile_slang_spirv(
            compiler, root / "descriptor_indexing.adhd.slangi", "compute", "DescriptorLookupPipeline_compute",
            target="spirv-asm", out_path=root / f"descriptor{optimization}.asm", emit_directly=True,
            profile="spirv_1_5", extra_args=[optimization, "-capability", "spvShaderNonUniform"],
        )
        assembly = asm_path.read_text(encoding="utf-8")
        decorated = set(re.findall(r"OpDecorate (%\w+) NonUniform\b", assembly))
        loads = dict(re.findall(r"(%\w+) = OpLoad %\w+ (%\w+)", assembly))
        stores = re.findall(r"OpStore %\w+ (%\w+)", assembly)
        indirect = {loads[value] for value in stores if value in loads}
        if not indirect or not indirect.issubset(decorated):
            raise AssertionError(f"{optimization} lost NonUniform on the lane-selected record load:\n{assembly}")


def run_gpu_diagnostics_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    diag_root = root / "gpu_diagnostics_e2e"
    diag_root.mkdir(parents=True)
    src = diag_root / "diag_kernel.adhd"
    src.write_text(
        "[gpu_kernel(64)]\r\n"
        "void DiagCompute(mut GpuSpan<u32> outBuf, const f32x3u pos){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    assert(idx < outBuf.size(), \"oob idx={}\", idx);\r\n"
        "    info(\"pos={}\", pos);\r\n"
        "    if(idx == 9999u)\r\n"
        "        warning(\"warn idx={}\", idx);\r\n"
        "    outBuf[idx] = idx;\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    out_dir = diag_root / "gen"
    res = run_adhd_compiler(compiler, ['--input', str(src), '--output', str(out_dir), '-I', str(diag_root)], cwd=root)
    if res.returncode != 0:
        raise AssertionError(f"gpu_diagnostics compile failed:\n{res.stdout}\n{res.stderr}")
    slangi = out_dir / "diag_kernel.adhd.slangi"
    slang_text = slangi.read_text(encoding="utf-8")
    if "#ifndef NWB_FINAL" not in slang_text or "printf(" not in slang_text or '#line 2 "diag_kernel.adhd"' not in slang_text or "#line 4" not in slang_text:
        raise AssertionError(f"unexpected gpu diagnostics slang output:\n{slang_text}")


    spv_g2 = out_dir / "diag_kernel_g2.spv"
    compile_slang_spirv(compiler, slangi, 'compute', 'DiagCompute', out_path=spv_g2, profile='spirv_1_6', extra_args=['-warnings-as-errors', 'all', '-g2'], cwd=out_dir, validate=False)
    g2_bytes = spv_g2.read_bytes()
    if b"NonSemantic.DebugPrintf" not in g2_bytes or b"diag_kernel.adhd" not in g2_bytes:
        raise AssertionError("expected NonSemantic.DebugPrintf and source filename in -g2 SPIR-V output")

    spv_fin = out_dir / "diag_kernel_fin.spv"
    compile_slang_spirv(compiler, slangi, 'compute', 'DiagCompute', out_path=spv_fin, profile='spirv_1_6', extra_args=['-warnings-as-errors', 'all', '-D', 'NWB_FINAL=1'], cwd=out_dir, validate=False)
    fin_bytes = spv_fin.read_bytes()
    if b"NonSemantic.DebugPrintf" in fin_bytes:
        raise AssertionError("NonSemantic.DebugPrintf was not stripped under -D NWB_FINAL=1")

    late_barrier = diag_root / "late_barrier.adhd"
    late_barrier.write_text(
        "class Cmd{\n"
        "    public void bindKernel(const Name id, const StringView variant, const u32 waveSize){}\n"
        "    public void declareKernelResources<B>(const B bindings){}\n"
        "    public void setPushConstants<P>(const P params){}\n"
        "    public void dispatch(const u32 x, const u32 y, const u32 z){}\n"
        "}\n"
        "void Launch(mut Cmd cmd, mut GpuSpan<u32> dst){\n"
        "    gpu_for(cmd, u32 i = 0u; i < 3u; ++i){ LateBarrier(); dst[i] = i; }\n"
        "}\n"
        "void LateBarrier(){ GroupMemoryBarrierWithGroupSync(); }\n",
        encoding="utf-8",
    )
    result = run_adhd_compiler(compiler, [late_barrier, "-o", out_dir], cwd=root, expect_ok=False)
    if "'gpu_for' cannot call group-synchronizing barriers" not in result.stdout + result.stderr:
        raise AssertionError(f"missing forward barrier diagnostic:\n{result.stdout}\n{result.stderr}")


def run_per_stage_and_typed_variants_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    variant_root = root / "wave1b_e2e"
    src_root = variant_root / "src"
    variant_dir = src_root / "impl" / "w1b"
    out_dir = variant_root / "gen"
    shaders_out = out_dir / "impl" / "w1b"
    consumer_out = out_dir / "impl" / "w1b_consumer"
    variant_dir.mkdir(parents=True)
    shaders_out.mkdir(parents=True)
    consumer_out.mkdir(parents=True)

    (out_dir / "impl" / "global.adhd.h").write_text("#pragma once\n", encoding="utf-8")

    (out_dir / "mock_w1b_cmd.h").write_text(
        "#pragma once\n"
        "#include <global/name.h>\n"
        "#include <global/gpu_span.h>\n"
        "#include <string>\n\n"
        "struct MockW1BCmd final{\n"
        "    ::Name boundId;\n"
        "    ::Name boundVsId;\n"
        "    ::Name boundFsId;\n"
        "    std::string boundVariant;\n"
        "    u32 dispatchX = 0u;\n"
        "    u32 drawCount = 0u;\n\n"
        "    void bindKernel(const ::Name id, const ::StringView variant, const ::u32){\n"
        "        boundId = id;\n"
        "        boundVariant = std::string(variant);\n"
        "    }\n"
        "    void bindGraphicsPipeline(const ::Name vsId, const ::Name fsId, const ::StringView variant, const ::u64){\n"
        "        boundVsId = vsId;\n"
        "        boundFsId = fsId;\n"
        "        boundVariant = std::string(variant);\n"
        "    }\n"
        "    template<typename PipelineT>\n"
        "    void bindDeclaredGraphicsPipeline(const ::AStringView variant){\n"
        "        bindGraphicsPipeline(PipelineT::s_VertexShaderAssetId, PipelineT::s_FragmentShaderAssetId, variant, PipelineT::s_StateKey);\n"
        "    }\n"
        "    ::b8 lastBindSucceeded()const{ return true; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){}\n"
        "    void dispatch(const u32 gx, const u32, const u32){ dispatchX = gx; }\n"
        "    void draw(const u32, const u32, const u32, const u32){ drawCount += 1u; }\n"
        "};\n",
        encoding="utf-8",
    )

    shaders_adhd = variant_dir / "shaders.adhd"
    shaders_adhd.write_text(
        "class W1BVertOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "}\r\n"
        "[gpu_kernel(32), shader_define(\"MODE\", \"0\", \"1\")]\r\n"
        "void ModeKernel(mut GpuSpan<u32> outWords, const u32 val){\r\n"
        "    outWords[GpuIndex()] = val;\r\n"
        "}\r\n"
        "[shader_define(\"SHARED\", \"0\", \"1\")]\r\n"
        "class AsymGfxPipe{\r\n"
        "    [shader_define(\"VS_SKIN\", \"0\", \"1\")]\r\n"
        "    public W1BVertOut vertex(const f32 scale){\r\n"
        "        W1BVertOut o;\r\n"
        "        o.svPos = f32x4(scale, 0.0f, 0.0f, 1.0f);\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    [shader_define(\"FS_ALPHA\", \"0\", \"1\")]\r\n"
        "    public f32x4 fragment(const W1BVertOut v, const f32 gain){\r\n"
        "        return f32x4(gain, gain, gain, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    consumer_adhd = variant_dir / "consumer.adhd"
    consumer_adhd.write_text(
        "#include \"impl/w1b/shaders.adhd\"\r\n"
        "[cpp_header(\"mock_w1b_cmd.h\"), cpp_name(\"::MockW1BCmd\")]\r\n"
        "extern class MockW1BCmd{\r\n"
        "    void bindKernel(const Name id, const StringView v, const u32 requiredWaveSize);\r\n"
        "    void bindGraphicsPipeline(const Name vsId, const Name fsId, const StringView v, const u64 sk);\r\n"
        "};\r\n"
        "ModeKernel::Mode FlipMode(const ModeKernel::Mode m){\r\n"
        "    switch(m){\r\n"
        "    case ModeKernel::Mode::V0: return ModeKernel::Mode::V1;\r\n"
        "    default: return ModeKernel::Mode::V0;\r\n"
        "    }\r\n"
        "}\r\n"
        "StringView HostCompositeVariant(const AsymGfxPipe::FsAlpha f, const AsymGfxPipe::Shared s, const AsymGfxPipe::VsSkin v){\r\n"
        "    return GpuVariantName(AsymGfxPipe, f, s, v);\r\n"
        "}\r\n"
        "StringView HostVertexVariant(const AsymGfxPipe::Shared s, const AsymGfxPipe::VsSkin v){\r\n"
        "    return GpuVariantName(AsymGfxPipe, \"vertex\", s, v);\r\n"
        "}\r\n"
        "StringView HostFragmentVariant(const AsymGfxPipe::FsAlpha f, const AsymGfxPipe::Shared s){\r\n"
        "    return GpuVariantName(AsymGfxPipe, \"fragment\", f, s);\r\n"
        "}\r\n"
        "void DispatchBothTyped(mut MockW1BCmd cmd, mut GpuSpan<u32> outWords){\r\n"
        "    const ModeKernel::Mode nextMode = FlipMode(ModeKernel::Mode::V0);\r\n"
        "    GpuDispatchVariant(cmd, ModeKernel, nextMode, 64u, outWords, 9u);\r\n"
        "}\r\n"
        "void DrawAsymTyped(mut MockW1BCmd cmd){\r\n"
        "    GpuDrawVariant(cmd, AsymGfxPipe, AsymGfxPipe::FsAlpha::V1, AsymGfxPipe::Shared::V0, AsymGfxPipe::VsSkin::V1, 3u, 1u, 0u, 0u, 1.0f, 2.0f);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    list_out = out_dir / "w1b_shaders.list"
    list_res = run_adhd_compiler(compiler, ['--input', str(shaders_adhd), '--emit-shader-list', str(list_out), '-I', str(src_root)], cwd=variant_root)
    if list_res.returncode != 0:
        raise AssertionError(f"wave1b --emit-shader-list failed:\n{list_res.stdout}\n{list_res.stderr}")
    list_text = list_out.read_text(encoding="utf-8")
    if shaders_adhd.resolve().as_posix() not in list_text:
        raise AssertionError(f"wave1b shader list missing shaders.adhd:\n{list_text}")

    ns_map = variant_root / "namespaces.txt"
    ns_map.write_text(
        f"{shaders_adhd.resolve()}\tNWB::Impl::Wave1B\n"
        f"{consumer_adhd.resolve()}\tNWB::Impl::Wave1BConsumer\n",
        encoding="utf-8",
    )

    for inp, outp, ns in (
        (shaders_adhd, shaders_out, "NWB::Impl::Wave1B"),
        (consumer_adhd, consumer_out, "NWB::Impl::Wave1BConsumer"),
    ):
        res = run_adhd_compiler(compiler, ['--input', str(inp), '--output', str(outp), '--namespace', ns, '--namespace-map', str(ns_map), '-I', str(src_root), '--cpp-include-dir', str(out_dir), '--cpp-include-dir', str(REPO_ROOT)], cwd=variant_root)
        if res.returncode != 0:
            raise AssertionError(f"wave1b compile failed for {inp.name}:\n{res.stdout}\n{res.stderr}")

    slangi = shaders_out / "shaders.adhd.slangi"
    for stage, entry, defs in (
        ("compute", "ModeKernel", ["-DMODE=1"]),
        ("vertex", "AsymGfxPipe_vertex", ["-DSHARED=1", "-DVS_SKIN=1"]),
        ("fragment", "AsymGfxPipe_fragment", ["-DSHARED=1", "-DFS_ALPHA=1"]),
    ):
        spv_out = shaders_out / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi, stage, entry, out_path=spv_out, emit_directly=True, profile='spirv_1_5', extra_args=['-warnings-as-errors', 'all', *defs], cwd=shaders_out, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w1b_driver.cpp"
        driver_exe = out_dir / "w1b_driver"
        driver_cpp.write_text(
            '#include "impl/w1b/shaders.adhd.h"\n'
            '#include "impl/w1b_consumer/consumer.adhd.h"\n'
            '#include "mock_w1b_cmd.h"\n'
            "#include <cassert>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::Wave1B;\n"
            "    using namespace NWB::Impl::Wave1BConsumer;\n\n"
            "    assert(AsymGfxPipe::s_VertexShaderAssetId == ::Name(\"impl/w1b/shaders/AsymGfxPipe_vertex\"));\n"
            "    assert(AsymGfxPipe::s_FragmentShaderAssetId == ::Name(\"impl/w1b/shaders/AsymGfxPipe_fragment\"));\n"
            "    assert(AsymGfxPipe::VariantName(AsymGfxPipe::FsAlpha::V1, AsymGfxPipe::Shared::V0, AsymGfxPipe::VsSkin::V1) == \"SHARED=0;VS_SKIN=1|FS_ALPHA=1;SHARED=0\");\n"
            "    assert(AsymGfxPipe::VertexVariantName(AsymGfxPipe::Shared::V1, AsymGfxPipe::VsSkin::V0) == \"SHARED=1;VS_SKIN=0\");\n"
            "    assert(AsymGfxPipe::FragmentVariantName(AsymGfxPipe::FsAlpha::V1, AsymGfxPipe::Shared::V1) == \"FS_ALPHA=1;SHARED=1\");\n\n"
            "    assert(HostCompositeVariant(AsymGfxPipe::FsAlpha::V1, AsymGfxPipe::Shared::V0, AsymGfxPipe::VsSkin::V1) == \"SHARED=0;VS_SKIN=1|FS_ALPHA=1;SHARED=0\");\n"
            "    assert(HostVertexVariant(AsymGfxPipe::Shared::V1, AsymGfxPipe::VsSkin::V0) == \"SHARED=1;VS_SKIN=0\");\n"
            "    assert(HostFragmentVariant(AsymGfxPipe::FsAlpha::V1, AsymGfxPipe::Shared::V1) == \"FS_ALPHA=1;SHARED=1\");\n\n"
            "    MockW1BCmd cmd;\n"
            "    ::GpuSpan<u32> words(7u, 64u);\n"
            "    DispatchBothTyped(cmd, words);\n"
            "    assert(cmd.boundId == ::Name(\"impl/w1b/shaders/ModeKernel\"));\n"
            "    assert(cmd.boundVariant == \"MODE=1\");\n"
            "    assert(cmd.dispatchX == 2u);\n\n"
            "    DrawAsymTyped(cmd);\n"
            "    assert(cmd.boundVsId == ::Name(\"impl/w1b/shaders/AsymGfxPipe_vertex\"));\n"
            "    assert(cmd.boundFsId == ::Name(\"impl/w1b/shaders/AsymGfxPipe_fragment\"));\n"
            "    assert(cmd.boundVariant == \"SHARED=0;VS_SKIN=1|FS_ALPHA=1;SHARED=0\");\n"
            "    assert(cmd.drawCount == 1u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, shaders_out / 'shaders.adhd.cpp', consumer_out / 'consumer.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')


def run_templated_gpu_kernels_and_pipelines_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    template_root = root / "w1c_e2e"
    src_root = template_root / "src"
    template_dir = src_root / "impl" / "w1c"
    consumer_dir = src_root / "impl" / "w1c_consumer"
    out_dir = template_root / "out"
    shaders_out = out_dir / "impl" / "w1c"
    consumer_out = out_dir / "impl" / "w1c_consumer"
    for p in (template_dir, consumer_dir, shaders_out, consumer_out):
        p.mkdir(parents=True)

    (out_dir / "mock_w1c_cmd.h").write_text(
        "#pragma once\n"
        "#include <global/name.h>\n"
        "#include <global/gpu_span.h>\n"
        "#include <string>\n\n"
        "enum class MockW1CRhiFormat : u32{\n"
        "    RG32_FLOAT = 2u,\n"
        "    RGBA32_FLOAT = 4u,\n"
        "};\n\n"
        "struct MockW1CVertexAttributeDesc final{\n"
        "    bool isInstanced = true;\n"
        "    MockW1CRhiFormat fmt = MockW1CRhiFormat::RG32_FLOAT;\n"
        "    u32 bufIdx = 0u;\n"
        "    u32 off = 0u;\n"
        "    u32 stride = 0u;\n"
        "    StringView attrName;\n"
        "    MockW1CVertexAttributeDesc& setFormat(const MockW1CRhiFormat f){ fmt = f; return *this; }\n"
        "    MockW1CVertexAttributeDesc& setBufferIndex(const u32 b){ bufIdx = b; return *this; }\n"
        "    MockW1CVertexAttributeDesc& setOffset(const u32 o){ off = o; return *this; }\n"
        "    MockW1CVertexAttributeDesc& setElementStride(const u32 s){ stride = s; return *this; }\n"
        "    MockW1CVertexAttributeDesc& setName(const StringView n){ attrName = n; return *this; }\n"
        "};\n\n"
        "struct MockW1CCmd final{\n"
        "    ::Name boundId;\n"
        "    ::Name boundVsId;\n"
        "    ::Name boundFsId;\n"
        "    std::string boundVariant;\n"
        "    u32 dispatchX = 0u;\n"
        "    u32 drawCount = 0u;\n\n"
        "    void bindKernel(const ::Name id, const ::StringView variant, const ::u32){\n"
        "        boundId = id;\n"
        "        boundVariant = std::string(variant);\n"
        "    }\n"
        "    void bindGraphicsPipeline(const ::Name vsId, const ::Name fsId, const ::StringView variant, const ::u64){\n"
        "        boundVsId = vsId;\n"
        "        boundFsId = fsId;\n"
        "        boundVariant = std::string(variant);\n"
        "    }\n"
        "    template<typename PipelineT>\n"
        "    void bindDeclaredGraphicsPipeline(const ::AStringView variant){\n"
        "        bindGraphicsPipeline(PipelineT::s_VertexShaderAssetId, PipelineT::s_FragmentShaderAssetId, variant, PipelineT::s_StateKey);\n"
        "    }\n"
        "    ::b8 lastBindSucceeded()const{ return true; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){}\n"
        "    void dispatch(const u32 gx, const u32, const u32){ dispatchX = gx; }\n"
        "    void draw(const u32, const u32, const u32, const u32){ drawCount += 1u; }\n"
        "};\n",
        encoding="utf-8",
    )

    shaders_adhd = template_dir / "shaders.adhd"
    shaders_adhd.write_text(
        "class VertIn<V>{\r\n"
        "    [semantic(\"POSITION\")] public V pos;\r\n"
        "    [semantic(\"TEXCOORD0\")] public f32x2u uv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "class VertOut<V>{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "    [semantic(\"COLOR0\")] public V color;\r\n"
        "}\r\n"
        "[gpu_kernel(BLOCK), shader_define(\"MODE\", \"0\", \"1\")]\r\n"
        "void ScaleKernel<T, const u32 BLOCK>(mut GpuSpan<T> outBuf, const T scale){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    Array<T, 2> scratch;\r\n"
        "    scratch[0u] = T(0);\r\n"
        "    scratch[1u] = T.max;\r\n"
        "    if(idx == 0u && scratch[0u] > scratch[1u])\r\n"
        "        return;\r\n"
        "    outBuf[idx] = outBuf[idx] * scale;\r\n"
        "}\r\n"
        "gpu_instantiate ScaleKernel<f32, 32>;\r\n"
        "gpu_instantiate ScaleKernel<u32, 64>;\r\n"
        "[shader_define(\"QUALITY\", \"low\", \"high\")]\r\n"
        "class GfxPipe<V>{\r\n"
        "    public VertOut<V> vertex(const VertIn<V> v, const VectorSingle tint){\r\n"
        "        VertOut<V> o;\r\n"
        "        o.svPos = f32x4(f32(v.uv.x), f32(v.uv.y), 0.0f, 1.0f);\r\n"
        "        o.color = V(VectorSingle(v.pos) + tint);\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(const VertOut<V> v, const VectorSingle tint){\r\n"
        "        return f32x4(f32(v.color.x), f32(tint.x), 0.0f, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n"
        "gpu_instantiate GfxPipe<f32x4>;\r\n"
        "class CompPipe<T, const u32 WG>{\r\n"
        "    [numthreads(WG, 1, 1)]\r\n"
        "    public void compute(mut GpuSpan<T> outBuf, const T bias){\r\n"
        "        const u32 idx = GpuIndex();\r\n"
        "        outBuf[idx] = outBuf[idx] + bias;\r\n"
        "    }\r\n"
        "}\r\n"
        "gpu_instantiate CompPipe<i32, 16>;\r\n"
        "const u32 s_BaseOffset = 13u;\r\n"
        "u32 AddOffset<const u32 N>(const u32 x){ return x + N; }\r\n"
        "u32 PairOffsets<const u32 Width>(const u32 x){ return AddOffset<Width>(x) + AddOffset<(Width + 1u)>(x); }\r\n"
        "[gpu_kernel(4)] void NestedOffsets(mut GpuSpan<u32> dst){\r\n"
        "    dst[GpuIndex()] = PairOffsets<(s_BaseOffset + 1u)>(GpuIndex());\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    consumer_adhd = consumer_dir / "consumer.adhd"
    consumer_adhd.write_text(
        "#include \"impl/w1c/shaders.adhd\"\r\n"
        "[cpp_header(\"mock_w1c_cmd.h\"), cpp_name(\"::MockW1CCmd\")]\r\n"
        "extern class MockW1CCmd{\r\n"
        "    void bindKernel(const Name id, const StringView v, const u32 requiredWaveSize);\r\n"
        "    void bindGraphicsPipeline(const Name vsId, const Name fsId, const StringView v, const u64 sk);\r\n"
        "};\r\n"
        "StringView KernelVariantNoTmpl(const ScaleKernel::Mode m){\r\n"
        "    return GpuVariantName(ScaleKernel, m);\r\n"
        "}\r\n"
        "StringView KernelVariantWithTmpl(const ScaleKernel::Mode m){\r\n"
        "    return GpuVariantName(ScaleKernel<u32, 64>, m);\r\n"
        "}\r\n"
        "StringView PipeVariantNoTmpl(const GfxPipe::Quality q){\r\n"
        "    return GpuVariantName(GfxPipe, q);\r\n"
        "}\r\n"
        "void DispatchScaleF32(mut MockW1CCmd cmd, mut GpuSpan<f32> buf){\r\n"
        "    GpuDispatchVariant(cmd, ScaleKernel<f32, 32>, ScaleKernel::Mode::V1, 64u, buf, 3.0f);\r\n"
        "}\r\n"
        "void DrawGfxF32x4(mut MockW1CCmd cmd){\r\n"
        "    GpuDrawVariant(cmd, GfxPipe<f32x4>, GfxPipe::Quality::High, 3u, 1u, 0u, 0u, VectorSingle(1.0f, 1.0f, 1.0f, 1.0f));\r\n"
        "}\r\n"
        "void RunScaleCpuF32(const u32 n, mut Span<f32> buf, const f32 s){\r\n"
        "    GpuRunCpu(ScaleKernel<f32, 32>, n, buf, s);\r\n"
        "}\r\n"
        "void RunScaleCpuU32(const u32 n, mut Span<u32> buf, const u32 s){\r\n"
        "    GpuRunCpu(ScaleKernel<u32, 64>, n, buf, s);\r\n"
        "}\r\n"
        "void RunCompCpuI32(const u32 gx, mut Span<i32> buf, const i32 b){\r\n"
        "    GpuRunCpu(CompPipe<i32, 16>, gx, 1u, 1u, buf, b);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    list_out = out_dir / "w1c_shaders.list"
    list_res = run_adhd_compiler(compiler, ['--input', str(shaders_adhd), '--emit-shader-list', str(list_out), '-I', str(src_root)], cwd=template_root)
    if list_res.returncode != 0:
        raise AssertionError(f"wave1c --emit-shader-list failed:\n{list_res.stdout}\n{list_res.stderr}")
    list_text = list_out.read_text(encoding="utf-8")
    if shaders_adhd.resolve().as_posix() not in list_text:
        raise AssertionError(f"wave1c shader list missing shaders.adhd:\n{list_text}")

    ns_map = template_root / "namespaces.txt"
    ns_map.write_text(
        f"{shaders_adhd.resolve()}\tNWB::Impl::Wave1C\n"
        f"{consumer_adhd.resolve()}\tNWB::Impl::Wave1CConsumer\n",
        encoding="utf-8",
    )

    for inp, outp, ns in (
        (shaders_adhd, shaders_out, "NWB::Impl::Wave1C"),
        (consumer_adhd, consumer_out, "NWB::Impl::Wave1CConsumer"),
    ):
        res = run_adhd_compiler(compiler, ['--input', str(inp), '--output', str(outp), '--namespace', ns, '--namespace-map', str(ns_map), '-I', str(src_root), '--cpp-include-dir', str(out_dir), '--cpp-include-dir', str(REPO_ROOT)], cwd=template_root)
        if res.returncode != 0:
            raise AssertionError(f"wave1c compile failed for {inp.name}:\n{res.stdout}\n{res.stderr}")

    hdr_text = (shaders_out / "shaders.adhd.h").read_text(encoding="utf-8")
    slangi = shaders_out / "shaders.adhd.slangi"
    cs_entries = re.findall(r's_EntryName = "([^"]+)";', hdr_text)
    vs_entries = re.findall(r's_VertexEntryName = "([^"]+)";', hdr_text)
    fs_entries = re.findall(r's_FragmentEntryName = "([^"]+)";', hdr_text)
    comp_entries = re.findall(r's_ComputeEntryName = "([^"]+)";', hdr_text)
    if len(cs_entries) != 3 or len(vs_entries) != 1 or len(fs_entries) != 1 or len(comp_entries) != 1:
        raise AssertionError(f"unexpected wave1c entrypoints: cs={cs_entries}, vs={vs_entries}, fs={fs_entries}, comp={comp_entries}")
    compile_targets = [
        *(("compute", entry, ["-DMODE=1"]) for entry in cs_entries),
        ("vertex", vs_entries[0], ["-DQUALITY=high"]),
        ("fragment", fs_entries[0], ["-DQUALITY=high"]),
        ("compute", comp_entries[0], []),
    ]
    for stage, entry, defs in compile_targets:
        spv_out = shaders_out / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi, stage, entry, out_path=spv_out, emit_directly=True, profile='spirv_1_5', extra_args=['-warnings-as-errors', 'all', *defs], cwd=shaders_out, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w1c_driver.cpp"
        driver_exe = out_dir / "w1c_driver"
        driver_cpp.write_text(
            '#include "impl/w1c/shaders.adhd.h"\n'
            '#include "impl/w1c_consumer/consumer.adhd.h"\n'
            '#include "mock_w1c_cmd.h"\n'
            "#include <cassert>\n"
            "#include <cstring>\n"
            "#include <string>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::Wave1C;\n"
            "    using namespace NWB::Impl::Wave1CConsumer;\n\n"
            "    assert((ScaleKernelGpuKernel<f32, 32>::s_ThreadGroupSizeX == 32u));\n"
            "    assert((ScaleKernelGpuKernel<u32, 64>::s_ThreadGroupSizeX == 64u));\n"
            "    assert((ScaleKernelGpuKernel<u32, 64>::s_ShaderAssetId == ::Name((std::string(\"impl/w1c/shaders/\") + ScaleKernelGpuKernel<u32, 64>::s_EntryName).c_str())));\n"
            "    assert((CompPipe<i32, 16>::s_ComputeThreadGroupSizeX == 16u));\n"
            "    assert(std::strcmp(ScaleKernelGpuKernel<f32, 32>::s_EntryName, ScaleKernelGpuKernel<u32, 64>::s_EntryName) != 0);\n\n"
            "    assert(KernelVariantNoTmpl(ScaleKernelGpuKernelVariants::Mode::V1) == \"MODE=1\");\n"
            "    assert(KernelVariantWithTmpl(ScaleKernelGpuKernelVariants::Mode::V0) == \"MODE=0\");\n"
            "    assert(PipeVariantNoTmpl(GfxPipeVariants::Quality::High) == \"QUALITY=high\");\n\n"
            "    MockW1CCmd cmd;\n"
            "    ::GpuSpan<f32> fGpu(1u, 64u);\n"
            "    DispatchScaleF32(cmd, fGpu);\n"
            "    assert(cmd.boundId == (ScaleKernelGpuKernel<f32, 32>::s_ShaderAssetId));\n"
            "    assert(cmd.boundVariant == \"MODE=1\");\n"
            "    assert(cmd.dispatchX == 2u);\n\n"
            "    DrawGfxF32x4(cmd);\n"
            "    assert(cmd.boundVsId == (GfxPipe<Float4>::s_VertexShaderAssetId));\n"
            "    assert(cmd.boundFsId == (GfxPipe<Float4>::s_FragmentShaderAssetId));\n"
            "    assert(cmd.boundVariant == \"QUALITY=high\");\n"
            "    assert(cmd.drawCount == 1u);\n\n"
            "    const auto attrs = GfxPipe<Float4>::BuildVertexAttributes<MockW1CVertexAttributeDesc, MockW1CRhiFormat>(1u);\n"
            "    assert(attrs.size() == 2u);\n"
            "    assert((GfxPipe<Float4>::s_VertexStride == 32u));\n"
            "    assert(attrs[0].off == 0u && attrs[0].fmt == MockW1CRhiFormat::RGBA32_FLOAT);\n"
            "    assert(attrs[1].off == 16u && attrs[1].fmt == MockW1CRhiFormat::RG32_FLOAT);\n"
            "    assert(attrs[0].stride == 32u && attrs[1].bufIdx == 1u && !attrs[1].isInstanced);\n\n"
            "    f32 fArr[4] = { 1.0f, 2.0f, 3.0f, 4.0f };\n"
            "    RunScaleCpuF32(4u, ::Span<f32>(fArr, 4u), 2.5f);\n"
            "    assert(fArr[0] == 2.5f && fArr[1] == 5.0f && fArr[2] == 7.5f && fArr[3] == 10.0f);\n\n"
            "    u32 uArr[4] = { 2u, 4u, 6u, 8u };\n"
            "    RunScaleCpuU32(4u, ::Span<u32>(uArr, 4u), 3u);\n"
            "    assert(uArr[0] == 6u && uArr[1] == 12u && uArr[2] == 18u && uArr[3] == 24u);\n\n"
            "    i32 iArr[16] = {};\n"
            "    for(u32 i = 0u; i < 16u; ++i) iArr[i] = static_cast<i32>(i);\n"
            "    RunCompCpuI32(1u, ::Span<i32>(iArr, 16u), 10);\n"
            "    assert(iArr[0] == 10 && iArr[15] == 25);\n"
            "    NestedOffsetsGpuKernel::RunCpu(3u, ::Span<u32>(uArr, 4u));\n"
            "    assert(uArr[0] == 29u && uArr[1] == 31u && uArr[2] == 33u && uArr[3] == 24u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, shaders_out / 'shaders.adhd.cpp', consumer_out / 'consumer.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')

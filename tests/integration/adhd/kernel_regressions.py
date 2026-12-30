import pathlib

from .toolchain import REPO_ROOT, compile_and_run_cxx, compile_slang_spirv, resolve_cxx_compiler, run_adhd_compiler


def run_kernel_dispatch_and_draw_regressions_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    work = root / "buckets1_to_3_e2e"
    src_root = work / "src"
    reg_dir = src_root / "impl" / "reg"
    out_dir = work / "out"
    shaders_out = out_dir / "impl" / "reg"
    reg_dir.mkdir(parents=True)
    shaders_out.mkdir(parents=True)

    (out_dir / "mock_reg_rhi.h").write_text(
        "#pragma once\n"
        "#include <global/gpu_span.h>\n"
        "#include <global/name.h>\n\n"
        "struct MockRegCmd final{\n"
        "    ::u32 bindCount = 0u;\n"
        "    ::u32 pushConstCount = 0u;\n"
        "    ::u32 drawCount = 0u;\n"
        "    ::u32 drawIndexedCount = 0u;\n"
        "    ::u32 dispatchCount = 0u;\n"
        "    ::u32 lastStartVertex = 0u;\n"
        "    ::u32 lastDrawStartInstance = 0u;\n"
        "    ::u32 lastStartIndex = 0u;\n"
        "    ::i32 lastBaseVertex = 0;\n"
        "    ::u32 lastIndexedStartInstance = 0u;\n"
        "    void bindKernel(const ::Name, const ::StringView, const ::u32){ ++bindCount; }\n"
        "    void bindGraphicsPipeline(const ::Name, const ::Name, const ::StringView, const ::u64){ ++bindCount; }\n"
        "    template<typename P>\n"
        "    void bindDeclaredGraphicsPipeline(const ::StringView v){\n"
        "        bindGraphicsPipeline(P::s_VertexShaderAssetId, P::s_FragmentShaderAssetId, v, P::s_StateKey);\n"
        "    }\n"
        "    ::b8 lastBindSucceeded()const{ return true; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<::usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){ ++pushConstCount; }\n"
        "    void draw(const ::u32, const ::u32, const ::u32 sv, const ::u32 si){\n"
        "        ++drawCount;\n"
        "        lastStartVertex = sv;\n"
        "        lastDrawStartInstance = si;\n"
        "    }\n"
        "    void drawIndexed(const ::u32, const ::u32, const ::u32 si, const ::i32 bv, const ::u32 sin){\n"
        "        ++drawIndexedCount;\n"
        "        lastStartIndex = si;\n"
        "        lastBaseVertex = bv;\n"
        "        lastIndexedStartInstance = sin;\n"
        "    }\n"
        "    void dispatch(const ::u32, const ::u32, const ::u32){ ++dispatchCount; }\n"
        "};\n",
        encoding="utf-8",
    )

    mock_adhd = reg_dir / "mock_reg.adhd"
    mock_adhd.write_text(
        "[cpp_header(\"mock_reg_rhi.h\"), cpp_name(\"::MockRegCmd\")]\r\n"
        "extern class MockRegCmd{\r\n"
        "    u32 bindCount;\r\n"
        "    u32 pushConstCount;\r\n"
        "    u32 drawCount;\r\n"
        "    u32 drawIndexedCount;\r\n"
        "    u32 dispatchCount;\r\n"
        "    u32 lastStartVertex;\r\n"
        "    u32 lastDrawStartInstance;\r\n"
        "    u32 lastStartIndex;\r\n"
        "    i32 lastBaseVertex;\r\n"
        "    u32 lastIndexedStartInstance;\r\n"
        "    void bindKernel(const Name id, const StringView v, const u32 requiredWaveSize);\r\n"
        "    void bindGraphicsPipeline(const Name vsId, const Name fsId, const StringView v, const u64 sk);\r\n"
        "    b8 lastBindSucceeded()const;\r\n"
        "    void declareKernelResources<B>(const B b);\r\n"
        "    void setPushConstants<P>(const P p);\r\n"
        "    void draw(const u32 vc, const u32 ic, const u32 sv, const u32 si);\r\n"
        "    void drawIndexed(const u32 ic, const u32 inc, const u32 si, const i32 bv, const u32 sin);\r\n"
        "    void dispatch(const u32 x, const u32 y, const u32 z);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    reg_adhd = reg_dir / "buckets_reg_e2e.adhd"
    reg_adhd.write_text(
        "#include \"impl/reg/mock_reg.adhd\"\r\n\r\n"
        "class RegHandleBox{\r\n"
        "    public GpuBuffer<u32> buf;\r\n"
        "    public u32 bias = 0u;\r\n"
        "    public u32 addBias(const u32 idx)const{ return this.buf[idx] + this.bias; }\r\n"
        "}\r\n"
        "class RegCpuHandleBox{\r\n"
        "    public Span<u32> buf;\r\n"
        "    public u32 bias = 0u;\r\n"
        "}\r\n"
        "class RegVertIn{\r\n"
        "    [semantic(\"POSITION\")] public f32x3u pos = f32x3u(0.0f);\r\n"
        "}\r\n"
        "class RegVertOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "}\r\n\r\n"
        "class RegWavesGfxPipe{\r\n"
        "    public RegVertOut vertex(const RegVertIn v, const f32 tint){\r\n"
        "        RegVertOut o;\r\n"
        "        o.svPos = f32x4(v.pos.x + tint, v.pos.y, v.pos.z, 1.0f);\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    [wavesize(32)]\r\n"
        "    public f32x4 fragment(const RegVertOut v, const f32 tint){\r\n"
        "        return f32x4(v.svPos.x, tint, 0.0f, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "class RegZeroCompPipe{\r\n"
        "    [numthreads(4, 1, 1)]\r\n"
        "    public void compute(mut GpuSpan<u32> outVals, const u32 add){\r\n"
        "        const u32 idx = GpuIndex();\r\n"
        "        if(idx < outVals.size())\r\n"
        "            outVals[idx] = outVals[idx] + add;\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(4)]\r\n"
        "void RegHandleMethodE2E(mut GpuSpan<u32> outVals, const RegHandleBox box){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    if(idx < outVals.size())\r\n"
        "        outVals[idx] = box.addBias(idx);\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(8)]\r\n"
        "void RegBarrierParityE2E(mut GpuSpan<u32> vals){\r\n"
        "    [groupshared] Array<u32, 8u> gs;\r\n"
        "    const u32 lid = GpuLocalIndex();\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    u32 loaded = 0u;\r\n"
        "    if(idx < vals.size()){ loaded = vals[idx]; }\r\n"
        "    gs[lid] = loaded;\r\n"
        "    GroupMemoryBarrierWithGroupSync();\r\n"
        "    if(idx < vals.size()){\r\n"
        "        u32 peer = gs[0u];\r\n"
        "        if(lid + 1u < 5u){ peer = gs[lid + 1u]; }\r\n"
        "        vals[idx] = gs[lid] + peer;\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(8)]\r\n"
        "void RegBuiltinsE2E(mut GpuSpan<u32> outU, mut GpuSpan<f32> outF){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    if(idx >= outU.size())\r\n"
        "        return;\r\n"
        "    const u32 lsb = LowestSetBit(idx + 0x18u);\r\n"
        "    const i32 ctz = CountTrailingZeros(idx + 0x18u);\r\n"
        "    const u32 pop = CountSetBits(lsb);\r\n"
        "    f32x3x3u m = f32x3x3u();\r\n"
        "    m._11 = 2.0f; m._12 = 1.0f; m._13 = 0.0f;\r\n"
        "    m._21 = 1.0f; m._22 = 3.0f; m._23 = 1.0f;\r\n"
        "    m._31 = 0.0f; m._32 = 1.0f; m._33 = 2.0f;\r\n"
        "    const f32x3x3u inv3 = Inverse(m);\r\n"
        "    const f32x3x4 m34 = MatrixIdentity<f32x3x4>();\r\n"
        "    const f32 det4 = MatrixDeterminant(MatrixIdentity<MatrixSingle>()).x;\r\n"
        "    outU[idx] = lsb + cast<u32>(ctz) + pop;\r\n"
        "    outF[idx] = Round(cast<f32>(idx) + 1.5f) + inv3._11 + m34._11 + det4;\r\n"
        "}\r\n\r\n"
        "class RegNarrowPipe{\r\n"
        "    [numthreads(1, 1, 1)]\r\n"
        "    public void compute(const i16 bias){ if(bias < 0){ GroupMemoryBarrier(); } }\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(1)]\r\n"
        "void RegHalfOnly(const f16 bias, const f16x3 rgb, mut GpuSpan<f32> dst){ dst[0u] = cast<f32>(bias) + cast<f32>(rgb.y); }\r\n"
        "class RegNarrowRow{ public u32 key = 0u; public i8 delta = 0; }\r\n"
        "[gpu_kernel(1)]\r\n"
        "void RegNarrowKernel(const i8 adjustment, const u8 tag, const i16 bias, const f16 gain, const u8x3 rgb, const Array<RegNarrowRow, 2> rows, mut GpuSpan<i32> dst){\r\n"
        "    dst[0u] = cast<i32>(adjustment) + cast<i32>(tag) + cast<i32>(bias) + cast<i32>(gain) + cast<i32>(rgb.z) + cast<i32>(rows[1u].delta);\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(1)]\r\n"
        "void RegNarrowSpill(const Array<RegNarrowRow, 15> rows, mut GpuSpan<i32> dst){ dst[0u] = cast<i32>(rows[14u].delta); }\r\n"
        "[gpu_kernel(1)]\r\n"
        "void RegWideSpill(const Array<u32, 32> values, mut GpuSpan<u32> dst){ dst[0u] = values[31u]; }\r\n\r\n"
        "[serialize]\r\n"
        "class RegPackedWord{ public u64 bits = 0u; }\r\n"
        "[gpu_kernel(1)]\r\n"
        "void RegIntegerEdgesE2E(const RegPackedWord word, mut GpuSpan<u64> dst){\r\n"
        "    const u64 bits = word.bits;\r\n"
        "    dst[0u] = ReverseBits(bits);\r\n"
        "    dst[1u] = cast<u64>(ReverseBits(cast<u8>(bits)));\r\n"
        "    dst[2u] = cast<u64>(CountSetBits(cast<i8>(bits)));\r\n"
        "    dst[3u] = cast<u64>(CountTrailingZeros(cast<i16>(bits)));\r\n"
        "    dst[4u] = FloorLog2(bits);\r\n"
        "    dst[5u] = cast<u64>(FloorLog2(cast<i64>(bits)));\r\n"
        "}\r\n\r\n"
        "class RegE2EDriver{\r\n"
        "    public void runCpuChecks(mut Span<u32> methodOut, const RegCpuHandleBox cpuBox, mut Span<u32> barrierVals){\r\n"
        "        GpuRunCpu(RegHandleMethodE2E, methodOut.size(), methodOut, cpuBox);\r\n"
        "        GpuRunCpu(RegBarrierParityE2E, barrierVals.size(), barrierVals);\r\n"
        "    }\r\n"
        "    public b8 checkZeroShortCircuits(mut MockRegCmd cmd, mut GpuSpan<u32> roSpan){\r\n"
        "        const b8 d0 = GpuDraw(cmd, RegWavesGfxPipe, 0u, 1u, 7u, 9u, 1.0f);\r\n"
        "        const b8 d1 = GpuDrawIndexed(cmd, RegWavesGfxPipe, 0u, 1u, 3u, 4, 5u, 1.0f);\r\n"
        "        const b8 c0 = GpuDispatchGroups(cmd, RegZeroCompPipe, 0u, 1u, 1u, roSpan, 1u);\r\n"
        "        return d0 && d1 && c0;\r\n"
        "    }\r\n"
        "    public b8 drawRange(mut MockRegCmd cmd, const i64 vertex, const u64 instance){\r\n"
        "        return GpuDraw(cmd, RegWavesGfxPipe, 3u, 1u, vertex, instance, 1.0f);\r\n"
        "    }\r\n"
        "    public b8 indexedRange(mut MockRegCmd cmd, const u64 start, const i64 base){\r\n"
        "        return GpuDrawIndexed(cmd, RegWavesGfxPipe, 3u, 1u, start, base, 0u, 1.0f);\r\n"
        "    }\r\n"
        "    public b8 launchOffsets(mut MockRegCmd cmd){\r\n"
        "        const b8 d0 = GpuDraw(cmd, RegWavesGfxPipe, 3u, 2u, 11u, 22u, 1.0f);\r\n"
        "        const b8 d1 = GpuDrawIndexed(cmd, RegWavesGfxPipe, 6u, 2u, 5u, -3, 17u, 1.0f);\r\n"
        "        return d0 && d1;\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    for inp_path, ns, o_dir in (
        (mock_adhd, 'NWB::Impl::RegE2E', shaders_out),
        (reg_adhd, 'NWB::Impl::RegE2E', shaders_out),
    ):
        comp_res = run_adhd_compiler(
            compiler,
            [
                '--input', str(inp_path),
                '--output', str(o_dir),
                '--namespace', ns,
                '-I', str(src_root),
                '--cpp-include-dir', str(out_dir),
                '--cpp-include-dir', str(REPO_ROOT),
            ],
            cwd=work,
        )
        if comp_res.returncode != 0:
            raise AssertionError(f"buckets1_to_3 compile failed for {inp_path.name}:\n{comp_res.stdout}\n{comp_res.stderr}")

    for invalid, expected in (
        ("-1, 1u", "draw start offset must fit"),
        ("0u, 2147483648ull", "indexed draw base vertex must fit"),
    ):
        bad_draw = reg_dir / "bad_draw.adhd"
        bad_draw.write_text(reg_adhd.read_text(encoding="utf-8").replace("start, base, 0u", invalid + ", 0u"), encoding="utf-8")
        result = run_adhd_compiler(
            compiler, ["--input", bad_draw, "--output", shaders_out, "-I", src_root, "--cpp-include-dir", out_dir,
                       "--cpp-include-dir", REPO_ROOT], cwd=work, expect_ok=False,
        )
        assert expected in result.stderr + result.stdout, result

    slangi = shaders_out / "buckets_reg_e2e.adhd.slangi"
    slangi_text = slangi.read_text(encoding="utf-8")
    barrier_idx = slangi_text.find("void RegBarrierParityE2E")
    if barrier_idx < 0:
        raise AssertionError("buckets_reg_e2e.adhd.slangi missing RegBarrierParityE2E")
    next_shader_idx = slangi_text.find("[shader(", barrier_idx + 1)
    barrier_body = slangi_text[barrier_idx:] if next_shader_idx < 0 else slangi_text[barrier_idx:next_shader_idx]
    if ".__adhd_count_x" in barrier_body:
        raise AssertionError("RegBarrierParityE2E unexpectedly contains automatic early return before GroupMemoryBarrierWithGroupSync")

    slangc_caps = [
        "-capability", "spvShaderNonUniform",
    ]
    for stage, entry in (
        ("compute", "RegHandleMethodE2E"),
        ("compute", "RegBarrierParityE2E"),
        ("compute", "RegBuiltinsE2E"),
        ("compute", "RegIntegerEdgesE2E"),
        ("compute", "RegNarrowPipe_compute"),
        ("compute", "RegNarrowKernel"),
        ("compute", "RegHalfOnly"),
        ("vertex", "RegWavesGfxPipe_vertex"),
        ("fragment", "RegWavesGfxPipe_fragment"),
        ("compute", "RegZeroCompPipe_compute"),
    ):
        compile_slang_spirv(
            compiler,
            slangi,
            stage,
            entry,
            out_path=shaders_out / f"{entry}.spv",
            emit_directly=True,
            profile='spirv_1_5',
            extra_args=['-warnings-as-errors', 'all', *slangc_caps],
            cwd=shaders_out,
            validate=True,
            label=entry,
        )

    for entry in ("RegNarrowSpill", "RegWideSpill"):
        compile_slang_spirv(compiler, slangi, "compute", entry, emit_directly=True, profile="spirv_1_5", extra_args=slangc_caps)
    for entry in ("RegNarrowPipe_compute", "RegNarrowKernel", "RegNarrowSpill", "RegHalfOnly"):
        asm_path, _ = compile_slang_spirv(
            compiler, slangi, "compute", entry, target="spirv-asm",
            out_path=shaders_out / f"{entry}.spvasm", emit_directly=True,
            profile="spirv_1_5", extra_args=slangc_caps, cwd=shaders_out,
        )
        asm = asm_path.read_text(encoding="utf-8", errors="replace")
        if entry == "RegHalfOnly" and "OpCapability Int16" in asm:
            raise AssertionError(f"{entry} should require only float16 arithmetic for half parameters\n{asm}")
        if "OpTypePointer PushConstant" not in asm or any(cap in asm for cap in (
            "OpCapability StoragePushConstant", "OpCapability UniformAndStorageBuffer8BitAccess",
            "OpCapability UniformAndStorageBuffer16BitAccess",
        )):
            raise AssertionError(f"{entry} must load narrow arguments from 32-bit storage\n{asm}")

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "reg_driver.cpp"
        driver_exe = out_dir / "reg_driver"
        driver_cpp.write_text(
            '#include "impl/reg/buckets_reg_e2e.adhd.h"\n'
            '#include "mock_reg_rhi.h"\n'
            "#include <cassert>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::RegE2E;\n\n"
            "    static_assert(RegWavesGfxPipe::s_FragmentWaveSize == 32u);\n"
            "    static_assert(RegWavesGfxPipe::s_VertexWaveSize == 0u);\n\n"
            "    ::u32 boxData[4] = { 2u, 4u, 6u, 8u };\n"
            "    ::u32 methodOut[4] = {};\n"
            "    RegCpuHandleBox cpuBox{};\n"
            "    cpuBox.buf = ::Span<::u32>(boxData, 4u);\n"
            "    cpuBox.bias = 10u;\n\n"
            "    ::u32 barrierVals[5] = { 10u, 20u, 30u, 40u, 50u };\n"
            "    RegE2EDriver drv;\n"
            "    drv.runCpuChecks(::Span<::u32>(methodOut, 4u), cpuBox, ::Span<::u32>(barrierVals, 5u));\n"
            "    assert(methodOut[0] == 12u && methodOut[1] == 14u && methodOut[2] == 16u && methodOut[3] == 18u);\n"
            "    assert(barrierVals[0] == 30u && barrierVals[1] == 50u && barrierVals[2] == 70u && barrierVals[3] == 90u && barrierVals[4] == 60u);\n\n"
            "    ::u64 edges[6] = {};\n"
            "    const auto output = ::Span<::u64>(edges, 6u);\n"
            "    static_assert(sizeof(RegNarrowPipe::Params) == 4u);\n"
            "    assert(RegNarrowPipe::Pack(-15).bias == -15);\n"
            "    using Narrow = RegNarrowKernelGpuKernel;\n"
            "    static_assert(offsetof(Narrow::Params, bias) == 6u && offsetof(Narrow::Params, gain) == 8u);\n"
            "    static_assert(offsetof(Narrow::Params, rgb) == 10u && offsetof(Narrow::Params, rows) == 16u);\n"
            "    static_assert(sizeof(RegNarrowRow) == 8u && offsetof(Narrow::Params, dst_slot) == 32u);\n"
            "    ::Array<RegNarrowRow, 2> rows{};\n"
            "    rows[1].delta = -127;\n"
            "    ::i32 result = 0;\n"
            "    Narrow::RunCpu(1u, -128, 255u, -32768, ::Float16(-3.5f), ::UChar3(0u, 1u, 253u), rows, ::Span<::i32>(&result, 1u));\n"
            "    assert(result == -128 + 255 - 32768 - 3 + 253 - 127);\n"
            "    static_assert(RegNarrowSpillGpuKernel::s_UsesParamSpill && sizeof(RegNarrowSpillGpuKernel::Params) == 136u);\n"
            "    ::Array<RegNarrowRow, 15> spilled{};\n"
            "    spilled[14].delta = -96;\n"
            "    RegNarrowSpillGpuKernel::RunCpu(1u, spilled, ::Span<::i32>(&result, 1u));\n"
            "    assert(result == -96);\n"
            "    static_assert(offsetof(RegIntegerEdgesE2EGpuKernel::Params, word) == 8u);\n"
            "    RegPackedWord word{};\n"
            "    RegIntegerEdgesE2EGpuKernel::RunCpu(1u, word, output);\n"
            "    assert(edges[3] == 16u && edges[4] == ~0ull && edges[5] == ~0ull);\n"
            "    word.bits = ~2ull;\n"
            "    RegIntegerEdgesE2EGpuKernel::RunCpu(1u, word, output);\n"
            "    assert(edges[0] == ~(1ull << 62u) && edges[1] == 0xbfu);\n"
            "    assert(edges[2] == 7u && edges[3] == 0u && edges[4] == 63u && edges[5] == 1u);\n\n"
            "    MockRegCmd cmd;\n"
            "    ::GpuSpan<::u32> dummySpan(1u, 16u, 0u);\n"
            "    assert(drv.checkZeroShortCircuits(cmd, dummySpan));\n"
            "    assert(cmd.bindCount == 0u && cmd.pushConstCount == 0u);\n"
            "    assert(cmd.drawCount == 0u && cmd.drawIndexedCount == 0u && cmd.dispatchCount == 0u);\n\n"
            "    assert(!drv.drawRange(cmd, -1ll, 0u));\n"
            "    assert(!drv.drawRange(cmd, 0ll, 0x100000000ull));\n"
            "    assert(!drv.indexedRange(cmd, 0x100000000ull, 0ll));\n"
            "    assert(!drv.indexedRange(cmd, 0u, -2147483649ll));\n"
            "    assert(!drv.indexedRange(cmd, 0u, 2147483648ll));\n"
            "    assert(cmd.bindCount == 0u && cmd.pushConstCount == 0u);\n"
            "    assert(drv.launchOffsets(cmd));\n"
            "    assert(cmd.drawCount == 1u && cmd.drawIndexedCount == 1u);\n"
            "    assert(cmd.lastStartVertex == 11u && cmd.lastDrawStartInstance == 22u);\n"
            "    assert(cmd.lastStartIndex == 5u && cmd.lastBaseVertex == -3 && cmd.lastIndexedStartInstance == 17u);\n"
            "    assert(drv.drawRange(cmd, 0xffffffffll, 0xffffffffull));\n"
            "    assert(cmd.lastStartVertex == 0xffffffffu && cmd.lastDrawStartInstance == 0xffffffffu);\n"
            "    assert(drv.indexedRange(cmd, 0xffffffffull, -2147483648ll));\n"
            "    assert(cmd.lastStartIndex == 0xffffffffu && cmd.lastBaseVertex == -2147483648ll);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx(
            [driver_cpp, shaders_out / 'mock_reg.adhd.cpp', shaders_out / 'buckets_reg_e2e.adhd.cpp'],
            out_dir,
            driver_exe,
            run_cwd=out_dir,
            label='C++ harness',
        )

    print("PASS: buckets 1-3 regressions e2e CLI tests")

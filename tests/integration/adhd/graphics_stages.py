import pathlib

from .toolchain import compile_and_run_cxx, compile_slang_spirv, resolve_cxx_compiler, run_adhd_compiler


def run_seamless_wave4_end_to_end_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    work = root / "seamless_wave4_e2e"
    src_root = work / "src"
    sub_dir = src_root / "impl" / "wave4"
    out_dir = work / "out"
    sub_dir.mkdir(parents=True)
    out_dir.mkdir()

    unified_adhd = sub_dir / "wave4_fx.adhd"
    unified_adhd.write_text(
        "const u32 s_TileX = 4u;\r\n"
        "const u32 s_TileY = 2u;\r\n"
        "class Wave4Ubo{\r\n"
        "    public u32 offset = 0u;\r\n"
        "    public u32 mul = 1u;\r\n"
        "}\r\n"
        "class Wave4VertIn{\r\n"
        "    [semantic(\"POSITION\")] public f32x3u pos = f32x3u(0.0f);\r\n"
        "    [semantic(\"TEXCOORD0\")] public f32x2u uv = f32x2u(0.0f);\r\n"
        "    [semantic(\"COLOR0\")] public f32x4u color = f32x4u(1.0f);\r\n"
        "}\r\n"
        "class Wave4VertOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "    [semantic(\"TEXCOORD0\")] public f32x2u uv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "class Wave4PrimOut{\r\n"
        "    [semantic(\"SV_PrimitiveID\")] public u32 primId = 0u;\r\n"
        "}\r\n"
        "[gpu_kernel(s_TileX, s_TileY), shader_define(\"PASS\", \"fast\", \"hq\")]\r\n"
        "void TiledGsCs(\r\n"
        "    const GpuTexture2D<f32x4> tex,\r\n"
        "    const GpuSampler smp,\r\n"
        "    mut GpuRWTexture2DArray<f32x4> rwSlices,\r\n"
        "    const GpuRawBuffer rawIn,\r\n"
        "    mut GpuRWRawBuffer rawOut\r\n"
        "){\r\n"
        "    [groupshared] Array<u32, 8u> s_Cache;\r\n"
        "    const u32 g = GpuGroupIndex();\r\n"
        "    s_Cache[g] = rawIn.loadUniform<u32>(0u);\r\n"
        "    GroupMemoryBarrierWithGroupSync();\r\n"
        "    const f32x4 c = tex.sampleLevelUniform(smp, f32x2u(0.5f, 0.5f), 0.0f);\r\n"
        "    rawOut.store<u32>(0u, s_Cache[g]);\r\n"
        "    rwSlices[u32x3u(GpuIndex(), GpuIndex2().y, 0u)] = c;\r\n"
        "}\r\n"
        "[gpu_kernel(64)]\r\n"
        "void CpuConstRawCs(const GpuConstant<Wave4Ubo> cfg, const GpuRawBuffer inBytes, mut GpuRWRawBuffer outBytes, mut GpuSpan<u32> words){\r\n"
        "    const u32 i = GpuIndex();\r\n"
        "    const Wave4Ubo u = cfg.load();\r\n"
        "    const u32 v = inBytes.load<u32>(i * 4u) * u.mul + u.offset;\r\n"
        "    outBytes.store<u32>(i * 4u, v);\r\n"
        "    words[i] = v;\r\n"
        "}\r\n"
        "[shader_define(\"MODE\", \"opaque\", \"wire\")]\r\n"
        "class Wave4GfxPipe{\r\n"
        "    public Wave4VertOut vertex(const Wave4VertIn v, const f32 scale){\r\n"
        "        Wave4VertOut o;\r\n"
        "        o.svPos = f32x4(VectorSingle(v.pos, 1.0f) * scale);\r\n"
        "        o.uv = v.uv;\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(const Wave4VertOut v, const GpuTexture2D<f32x4> tex, const GpuSampler smp, const f32 gain){\r\n"
        "        const f32x4 c = tex.sampleLevelUniform(smp, v.uv, 0.0f);\r\n"
        "        return f32x4(VectorSingle(c) * gain);\r\n"
        "    }\r\n"
        "}\r\n"
        "[shader_define(\"LOD\", \"l0\", \"l1\")]\r\n"
        "class Wave4MeshPipe{\r\n"
        "    [numthreads(1, 1, 1)]\r\n"
        "    public void mesh(const f32 scale, out OutputVertices<Wave4VertOut, 3u> verts, out OutputIndices<u32x3u, 1u> tris, out OutputPrimitives<Wave4PrimOut, 1u> prims){\r\n"
        "        SetMeshOutputCounts(3u, 1u);\r\n"
        "        verts[0u].svPos = f32x4(0.0f, 0.0f, 0.0f, 1.0f);\r\n"
        "        verts[1u].svPos = f32x4(scale, 0.0f, 0.0f, 1.0f);\r\n"
        "        verts[2u].svPos = f32x4(0.0f, scale, 0.0f, 1.0f);\r\n"
        "        tris[0u] = u32x3u(0u, 1u, 2u);\r\n"
        "        prims[0u].primId = 0u;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(const Wave4VertOut v){\r\n"
        "        return v.svPos;\r\n"
        "    }\r\n"
        "}\r\n"
        "class Wave4CompPipe{\r\n"
        "    [numthreads(8, 1, 1)]\r\n"
        "    public void compute(mut GpuSpan<u32> outVals){\r\n"
        "        const u32x3u tid = GpuIndex3();\r\n"
        "        const u32 gidx = GpuGroupIndex();\r\n"
        "        [groupshared] u32 s_Seed;\r\n"
        "        if(gidx == 0u){ s_Seed = 42u; }\r\n"
        "        GroupMemoryBarrierWithGroupSync();\r\n"
        "        outVals[tid.x] = s_Seed;\r\n"
        "    }\r\n"
        "}\r\n"
        "void HostRunCpu(\r\n"
        "    const Wave4Ubo cfg,\r\n"
        "    const Array<u8, 16u> inBytes,\r\n"
        "    mut Span<u8> outBytes,\r\n"
        "    mut Span<u32> words\r\n"
        "){\r\n"
        "    GpuRunCpu(CpuConstRawCs, words.size(), cfg, inBytes, outBytes, words);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    (out_dir / "impl").mkdir(parents=True, exist_ok=True)
    (out_dir / "impl" / "global.adhd.h").write_text("#pragma once\n", encoding="utf-8")

    compile_res = run_adhd_compiler(compiler, ['--input', str(unified_adhd), '--output', str(out_dir), '--namespace', 'NWB::Impl::Wave4', '--include-dir', str(src_root), '--cpp-include-dir', str(out_dir)], cwd=work)
    if compile_res.returncode != 0:
        raise AssertionError(f"compiling wave4_fx.adhd failed:\n{compile_res.stdout}\n{compile_res.stderr}")

    slangi_path = out_dir / "wave4_fx.adhd.slangi"
    for stage, entry in (
        ("compute", "TiledGsCs"),
        ("compute", "CpuConstRawCs"),
        ("vertex", "Wave4GfxPipe_vertex"),
        ("fragment", "Wave4GfxPipe_fragment"),
        ("mesh", "Wave4MeshPipe_mesh"),
        ("fragment", "Wave4MeshPipe_fragment"),
        ("compute", "Wave4CompPipe_compute"),
    ):
        spv_out = out_dir / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi_path, stage, entry, out_path=spv_out, cwd=out_dir, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "wave4_e2e_driver.cpp"
        driver_exe = out_dir / "wave4_e2e_driver"
        driver_cpp.write_text(
            '#include "wave4_fx.adhd.h"\n'
            "#include <cassert>\n"
            "#include <cstdint>\n"
            "#include <cstring>\n"
            "#include <string>\n"
            "#include <vector>\n\n"
            "struct MockFmt final{ enum Enum : u32{ RG32_FLOAT = 1u, RGB32_FLOAT = 2u, RGBA32_FLOAT = 3u }; };\n"
            "struct MockVertAttr final{\n"
            "    bool isInstanced = true;\n"
            "    MockFmt::Enum fmt = MockFmt::RG32_FLOAT;\n"
            "    u32 offset = 0u;\n"
            "    u32 stride = 0u;\n"
            "    u32 bufIdx = 0u;\n"
            "    ::AStringView name;\n"
            "    MockVertAttr& setFormat(MockFmt::Enum f){ fmt = f; return *this; }\n"
            "    MockVertAttr& setOffset(u32 o){ offset = o; return *this; }\n"
            "    MockVertAttr& setElementStride(u32 s){ stride = s; return *this; }\n"
            "    MockVertAttr& setBufferIndex(u32 b){ bufIdx = b; return *this; }\n"
            "    MockVertAttr& setName(::AStringView n){ name = n; return *this; }\n"
            "};\n\n"
            "struct MockCmd final{\n"
            "    ::Name csId;\n"
            "    ::Name vsId;\n"
            "    ::Name asId;\n"
            "    ::Name msId;\n"
            "    ::Name fsId;\n"
            "    std::string variant;\n"
            "    std::vector<::GpuResourceBinding> resources;\n"
            "    u32 gx = 0u, gy = 0u, gz = 0u;\n"
            "    u32 indirectBuf = 0u, indirectOff = 0u;\n"
            "    u32 drawCount = 0u, indexedCount = 0u, meshCount = 0u;\n"
            "    void bindKernel(const ::Name id, ::AStringView v, const ::u32){ csId = id; variant = std::string(v); }\n"
            "    void bindGraphicsPipeline(const ::Name vs, const ::Name fs, ::AStringView v, const ::u64){ vsId = vs; fsId = fs; variant = std::string(v); }\n"
            "    void bindMeshletPipeline(const ::Name a, const ::Name ms, const ::Name fs, ::AStringView v, const ::u64){ asId = a; msId = ms; fsId = fs; variant = std::string(v); }\n"
            "    template<typename P>\n"
            "    void bindDeclaredGraphicsPipeline(const ::AStringView v){\n"
            "        bindGraphicsPipeline(P::s_VertexShaderAssetId, P::s_FragmentShaderAssetId, v, P::s_StateKey);\n"
            "    }\n"
            "    template<typename P>\n"
            "    void bindDeclaredMeshletPipeline(const ::AStringView v){\n"
            "        ::Name a;\n"
            "        if constexpr (P::s_HasAmplificationStage) a = P::s_AmplificationShaderAssetId;\n"
            "        ::Name f;\n"
            "        if constexpr (P::s_HasFragmentStage) f = P::s_FragmentShaderAssetId;\n"
            "        bindMeshletPipeline(a, P::s_MeshShaderAssetId, f, v, P::s_StateKey);\n"
            "    }\n"
            "    ::b8 lastBindSucceeded()const{ return true; }\n"
            "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
            "    template<usize N>\n"
            "    void declareKernelResources(const ::GpuResourceBindings<N>& b){ resources.assign(b.begin(), b.end()); }\n"
            "    template<usize N, typename I>\n"
            "    I declareKernelResourcesWithIndirect(const ::GpuResourceBindings<N>& b, const I& ib){ resources.assign(b.begin(), b.end()); return ib; }\n"
            "    template<typename P>\n"
            "    void setPushConstants(const P&){}\n"
            "    void dispatch(u32 x, u32 y, u32 z){ gx = x; gy = y; gz = z; }\n"
            "    void dispatchIndirect(const ::GpuRawBuffer& b, u32 o){ indirectBuf = b.slot; indirectOff = o; }\n"
            "    void draw(u32, u32, u32, u32){ ++drawCount; }\n"
            "    void drawIndexed(u32, u32, u32, i32, u32){ ++indexedCount; }\n"
            "    void dispatchMesh(u32 x, u32 y, u32 z){ ++meshCount; gx = x; gy = y; gz = z; }\n"
            "};\n\n"
            "int main(){\n"
            "    static_assert(NWB::Impl::Wave4::TiledGsCsGpuKernel::s_ThreadGroupSizeX == 4u);\n"
            "    static_assert(NWB::Impl::Wave4::TiledGsCsGpuKernel::s_ThreadGroupSizeY == 2u);\n"
            "    MockCmd cmd;\n"
            "    ::GpuTexture2D<Float4> tex(1u);\n"
            "    ::GpuSampler smp(2u);\n"
            "    ::GpuRWTexture2DArray<Float4> rwArr(3u);\n"
            "    ::GpuRawBuffer rawIn(4u);\n"
            "    ::GpuRWRawBuffer rawOut(5u);\n"
            "    NWB::Impl::Wave4::TiledGsCsGpuKernel::DispatchGroups(\n"
            "        cmd, NWB::Impl::Wave4::TiledGsCsGpuKernel::Pass::Hq,\n"
            "        7u, 5u, tex, smp, rwArr, rawIn, rawOut\n"
            "    );\n"
            "    assert(cmd.csId == NWB::Impl::Wave4::TiledGsCsGpuKernel::s_ShaderAssetId);\n"
            "    assert(cmd.variant == \"PASS=hq\");\n"
            "    assert(cmd.gx == 7u && cmd.gy == 5u && cmd.gz == 1u);\n"
            "    assert(cmd.resources.size() == 5u);\n"
            "    assert(cmd.resources[2].kind == ::GpuResourceKind::RWTexture2DArray && cmd.resources[2].access == ::GpuResourceAccess::ReadWrite);\n"
            "    NWB::Impl::Wave4::TiledGsCsGpuKernel::DispatchIndirect(\n"
            "        cmd, NWB::Impl::Wave4::TiledGsCsGpuKernel::Pass::Fast,\n"
            "        ::GpuRawBuffer(88u), 12u, tex, smp, rwArr, rawIn, rawOut\n"
            "    );\n"
            "    assert(cmd.variant == \"PASS=fast\" && cmd.indirectBuf == 88u && cmd.indirectOff == 12u);\n\n"
            "    NWB::Impl::Wave4::Wave4GfxPipe::Draw(cmd, NWB::Impl::Wave4::Wave4GfxPipe::Mode::Wire, 3u, 1u, 0u, 0u, 1.0f, tex, smp, 0.5f);\n"
            "    NWB::Impl::Wave4::Wave4GfxPipe::DrawIndexed(cmd, NWB::Impl::Wave4::Wave4GfxPipe::Mode::Opaque, 6u, 1u, 0u, 0, 0u, 1.0f, tex, smp, 0.5f);\n"
            "    assert(cmd.vsId == ::Name(\"impl/wave4/wave4_fx/Wave4GfxPipe_vertex\") && cmd.fsId == ::Name(\"impl/wave4/wave4_fx/Wave4GfxPipe_fragment\"));\n"
            "    assert(cmd.drawCount == 1u && cmd.indexedCount == 1u);\n"
            "    NWB::Impl::Wave4::Wave4MeshPipe::DispatchMesh(cmd, NWB::Impl::Wave4::Wave4MeshPipe::Lod::L1, 3u, 2u, 1u, 1.0f);\n"
            "    assert(cmd.msId == ::Name(\"impl/wave4/wave4_fx/Wave4MeshPipe_mesh\") && cmd.meshCount == 1u && cmd.variant == \"LOD=l1\");\n"
            "    static_assert(NWB::Impl::Wave4::Wave4GfxPipe::s_VertexAttributeCount == 3u);\n"
            "    static_assert(NWB::Impl::Wave4::Wave4GfxPipe::s_VertexStride == 36u);\n"
            "    const auto attrs = NWB::Impl::Wave4::Wave4GfxPipe::BuildVertexAttributes<MockVertAttr, MockFmt::Enum>(2u);\n"
            "    assert(attrs[0].fmt == MockFmt::RGB32_FLOAT && attrs[0].offset == 0u && attrs[0].stride == 36u && attrs[0].bufIdx == 2u && !attrs[0].isInstanced);\n"
            "    assert(attrs[1].fmt == MockFmt::RG32_FLOAT && attrs[1].offset == 12u);\n"
            "    assert(attrs[2].fmt == MockFmt::RGBA32_FLOAT && attrs[2].offset == 20u);\n\n"
            "    NWB::Impl::Wave4::Wave4Ubo ubo;\n"
            "    ubo.offset = 10u;\n"
            "    ubo.mul = 3u;\n"
            "    ::Array<u8, 16u> inBytes{};\n"
            "    std::vector<u8> outBytes(16u, static_cast<u8>(0u));\n"
            "    for(u32 i = 0u; i < 4u; ++i){\n"
            "        const u32 v = i + 1u;\n"
            "        std::memcpy(inBytes.data() + i * 4u, &v, 4u);\n"
            "    }\n"
            "    std::vector<u32> words(4u, 0u);\n"
            "    NWB::Impl::Wave4::HostRunCpu(ubo, inBytes, ::Span<u8>(outBytes.data(), outBytes.size()), ::Span<u32>(words.data(), words.size()));\n"
            "    for(u32 i = 0u; i < 4u; ++i){\n"
            "        u32 outVal = 0u;\n"
            "        std::memcpy(&outVal, outBytes.data() + i * 4u, 4u);\n"
            "        assert(outVal == (i + 1u) * 3u + 10u);\n"
            "        assert(words[i] == (i + 1u) * 3u + 10u);\n"
            "    }\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, out_dir / 'wave4_fx.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')


def run_seamless_wave5_end_to_end_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    work = root / "seamless_wave5_e2e"
    src_root = work / "src"
    common_dir = src_root / "impl" / "wave5" / "common"
    gpu_dir = src_root / "impl" / "wave5" / "gpu"
    out_dir = work / "out"
    common_dir.mkdir(parents=True)
    gpu_dir.mkdir(parents=True)
    (out_dir / "impl" / "wave5" / "common").mkdir(parents=True)
    (out_dir / "impl" / "wave5" / "gpu").mkdir(parents=True)
    (out_dir / "impl" / "global.adhd.h").write_text("#pragma once\n", encoding="utf-8")

    slots_adhd = common_dir / "slots.adhd"
    slots_adhd.write_text(
        "const u32 s_Wave5BindIdx = 1u;\r\n"
        "const u32 s_Wave5BindSet = 0u;\r\n",
        encoding="utf-8",
    )
    unns_adhd = gpu_dir / "unns_math.adhd"
    unns_adhd.write_text(
        "const u32 s_Wave5Unused = 7u;\r\n"
        "u32 OffsetSlot(const u32 x){ return x + s_Wave5BindIdx; }\r\n",
        encoding="utf-8",
    )
    sg_child_adhd = gpu_dir / "sg_child.adhd"
    sg_child_adhd.write_text(
        "#include \"impl/wave5/common/slots.adhd\"\r\n"
        "u32 Wave5SlotVal(){ return OffsetSlot(1u); }\r\n",
        encoding="utf-8",
    )

    types_adhd = common_dir / "wave5_types.adhd"
    types_adhd.write_text(
        "class Wave5VertIn{\r\n"
        "    [semantic(\"POSITION\")] public f32x3u pos = f32x3u(0.0f);\r\n"
        "}\r\n"
        "class Wave5VertOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "}\r\n"
        "class Wave5AmpPayload{\r\n"
        "    public u32 scaleBits = 1u;\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    wave5_pipe_adhd = gpu_dir / "wave5_pipe.adhd"
    wave5_pipe_adhd.write_text(
        "#include \"impl/wave5/common/slots.adhd\"\r\n"
        "#include \"impl/wave5/common/wave5_types.adhd\"\r\n"
        "#include \"impl/wave5/gpu/unns_math.adhd\"\r\n"
        "#include \"impl/wave5/gpu/sg_child.adhd\"\r\n"
        "[gpu_pipeline]\r\n"
        "class Wave5DepthPipe{\r\n"
        "    public Wave5VertOut vertex(const Wave5VertIn v, const MatrixSingle mvp){\r\n"
        "        Wave5VertOut o;\r\n"
        "        o.svPos = f32x4(Mul(VectorSingle(v.pos, cast<f32>(Wave5SlotVal())), mvp));\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "}\r\n"
        "class Wave5AmpMeshPipe{\r\n"
        "    [numthreads(1, 1, 1)]\r\n"
        "    public void amplification(const f32 scale){\r\n"
        "        Wave5AmpPayload payload;\r\n"
        "        payload.scaleBits = cast<u32>(scale);\r\n"
        "        DispatchMesh(1u, 1u, 1u, payload);\r\n"
        "    }\r\n"
        "    [numthreads(1, 1, 1)]\r\n"
        "    public void mesh(const Wave5AmpPayload payload, out OutputVertices<Wave5VertOut, 3u> verts, out OutputIndices<u32x3u, 1u> tris){\r\n"
        "        SetMeshOutputCounts(3u, 1u);\r\n"
        "        verts[0u].svPos = f32x4(cast<f32>(payload.scaleBits), 0.0f, 0.0f, 1.0f);\r\n"
        "        tris[0u] = u32x3u(0u, 1u, 2u);\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    wave5_host_adhd = src_root / "impl" / "wave5" / "wave5_host.adhd"
    wave5_host_adhd.write_text(
        "#include \"impl/wave5/gpu/wave5_pipe.adhd\"\r\n"
        "class Wave5StepCfg{\r\n"
        "    public u32 add = 5u;\r\n"
        "}\r\n"
        "[gpu_kernel(64)]\r\n"
        "void Wave5LoopCs(const Wave5StepCfg cfg, mut GpuSpan<u32> outVals){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    u32 acc = cfg.add;\r\n"
        "    [unroll]\r\n"
        "    for(u32 k = 0u; k < 2u; ++k){\r\n"
        "        acc = acc + 3u;\r\n"
        "    }\r\n"
        "    outVals[idx] = acc + idx;\r\n"
        "}\r\n"
        "void HostWave5RunCpu(const Wave5StepCfg cfg, mut Span<u32> words){\r\n"
        "    GpuRunCpu(Wave5LoopCs, words.size(), cfg, words);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    ns_map = work / "namespaces.txt"
    ns_map.write_text(
        f"{slots_adhd}\tNWB::Impl::Wave5Common\n"
        f"{types_adhd}\tNWB::Impl::Wave5Common\n"
        f"{wave5_pipe_adhd}\tNWB::Impl::Wave5\n"
        f"{wave5_host_adhd}\tNWB::Impl::Wave5\n",
        encoding="utf-8",
    )

    for inp, rel_out, ns in (
        (wave5_pipe_adhd, out_dir / "impl" / "wave5" / "gpu", "NWB::Impl::Wave5"),
        (wave5_host_adhd, out_dir / "impl" / "wave5", "NWB::Impl::Wave5"),
    ):
        comp_res = run_adhd_compiler(compiler, ['--input', str(inp), '--output', str(rel_out), '--namespace', ns, '--namespace-map', str(ns_map), '--include-dir', str(src_root), '--cpp-include-dir', str(out_dir)], cwd=work)
        if comp_res.returncode != 0:
            raise AssertionError(f"compiling {inp.name} failed:\n{comp_res.stdout}\n{comp_res.stderr}")

    pipe_hdr = (out_dir / "impl" / "wave5" / "gpu" / "wave5_pipe.adhd.h").read_text(encoding="utf-8")
    host_hdr = (out_dir / "impl" / "wave5" / "wave5_host.adhd.h").read_text(encoding="utf-8")
    if "sg_child.adhd.h" in pipe_hdr or "unns_math.adhd.h" in pipe_hdr or "slots.adhd.h" in pipe_hdr or "wave5_types.adhd.h" in pipe_hdr:
        raise AssertionError(f"wave5_pipe.adhd.h did not prune Slang-only/unreferenced headers:\n{pipe_hdr}")
    if "impl/wave5/gpu/wave5_pipe.adhd.h" not in host_hdr:
        raise AssertionError(f"wave5_host.adhd.h wrongly pruned wave5_pipe.adhd.h:\n{host_hdr}")

    pipe_slangi = out_dir / "impl" / "wave5" / "gpu" / "wave5_pipe.adhd.slangi"
    for stage, entry in (
        ("vertex", "Wave5DepthPipe_vertex"),
        ("amplification", "Wave5AmpMeshPipe_amplification"),
        ("mesh", "Wave5AmpMeshPipe_mesh"),
    ):
        spv_out = out_dir / f"{entry}.spv"
        compile_slang_spirv(compiler, pipe_slangi, stage, entry, out_path=spv_out, emit_directly=True, profile='spirv_1_5', cwd=out_dir, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "wave5_e2e_driver.cpp"
        driver_exe = out_dir / "wave5_e2e_driver"
        driver_cpp.write_text(
            '#include "impl/wave5/wave5_host.adhd.h"\n'
            "#include <cassert>\n"
            "#include <string>\n"
            "#include <vector>\n\n"
            "struct MockCmd5 final{\n"
            "    ::Name vsId;\n"
            "    ::Name asId;\n"
            "    ::Name msId;\n"
            "    ::Name fsId;\n"
            "    u32 indCount = 0u;\n"
            "    u32 idxIndCount = 0u;\n"
            "    u32 meshCount = 0u;\n"
            "    void bindKernel(const ::Name, ::AStringView, const ::u32){}\n"
            "    void bindGraphicsPipeline(const ::Name vs, const ::Name fs, ::AStringView, const ::u64){ vsId = vs; fsId = fs; }\n"
            "    void bindMeshletPipeline(const ::Name a, const ::Name ms, const ::Name fs, ::AStringView, const ::u64){ asId = a; msId = ms; fsId = fs; }\n"
            "    template<typename P>\n"
            "    void bindDeclaredGraphicsPipeline(const ::AStringView v){\n"
            "        ::Name f;\n"
            "        if constexpr (P::s_HasFragmentStage) f = P::s_FragmentShaderAssetId;\n"
            "        bindGraphicsPipeline(P::s_VertexShaderAssetId, f, v, P::s_StateKey);\n"
            "    }\n"
            "    template<typename P>\n"
            "    void bindDeclaredMeshletPipeline(const ::AStringView v){\n"
            "        ::Name a;\n"
            "        if constexpr (P::s_HasAmplificationStage) a = P::s_AmplificationShaderAssetId;\n"
            "        ::Name f;\n"
            "        if constexpr (P::s_HasFragmentStage) f = P::s_FragmentShaderAssetId;\n"
            "        bindMeshletPipeline(a, P::s_MeshShaderAssetId, f, v, P::s_StateKey);\n"
            "    }\n"
            "    ::b8 lastBindSucceeded()const{ return true; }\n"
            "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
            "    template<usize N>\n"
            "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
            "    template<usize N, typename I>\n"
            "    I declareKernelResourcesWithIndirect(const ::GpuResourceBindings<N>&, const I& ib){ return ib; }\n"
            "    template<typename P>\n"
            "    void setPushConstants(const P&){}\n"
            "    void drawIndirect(const ::GpuRawBuffer&, u32, u32 dc){ indCount += dc; }\n"
            "    void drawIndexedIndirect(const ::GpuRawBuffer&, u32, u32 dc){ idxIndCount += dc; }\n"
            "    void dispatchMesh(u32, u32, u32){ ++meshCount; }\n"
            "};\n\n"
            "int main(){\n"
            "    static_assert(NWB::Impl::Wave5::Wave5DepthPipe::s_HasVertexStage);\n"
            "    static_assert(!NWB::Impl::Wave5::Wave5DepthPipe::s_HasFragmentStage);\n"
            "    static_assert(NWB::Impl::Wave5::Wave5AmpMeshPipe::s_HasAmplificationStage);\n"
            "    static_assert(NWB::Impl::Wave5::Wave5AmpMeshPipe::s_HasMeshStage);\n"
            "    static_assert(!NWB::Impl::Wave5::Wave5AmpMeshPipe::s_HasFragmentStage);\n"
            "    MockCmd5 cmd;\n"
            "    ::SIMDMatrix idMat = ::MatrixIdentity();\n"
            "    NWB::Impl::Wave5::Wave5DepthPipe::DrawIndirect(cmd, ::GpuRawBuffer(1u), 0u, 2u, idMat);\n"
            "    NWB::Impl::Wave5::Wave5DepthPipe::DrawIndexedIndirect(cmd, ::GpuRawBuffer(2u), 4u, 3u, idMat);\n"
            "    assert(cmd.vsId == ::Name(\"impl/wave5/gpu/wave5_pipe/Wave5DepthPipe_vertex\") && cmd.fsId == ::Name());\n"
            "    assert(cmd.indCount == 2u && cmd.idxIndCount == 3u);\n"
            "    NWB::Impl::Wave5::Wave5AmpMeshPipe::DispatchMesh(cmd, 1u, 1u, 1u, 4.0f);\n"
            "    assert(cmd.asId == ::Name(\"impl/wave5/gpu/wave5_pipe/Wave5AmpMeshPipe_amplification\") && cmd.msId == ::Name(\"impl/wave5/gpu/wave5_pipe/Wave5AmpMeshPipe_mesh\") && cmd.fsId == ::Name());\n"
            "    assert(cmd.meshCount == 1u);\n"
            "    NWB::Impl::Wave5::Wave5StepCfg cfg;\n"
            "    cfg.add = 7u;\n"
            "    std::vector<u32> words(4u, 0u);\n"
            "    NWB::Impl::Wave5::HostWave5RunCpu(cfg, ::Span<u32>(words.data(), words.size()));\n"
            "    for(u32 i = 0u; i < 4u; ++i){\n"
            "        assert(words[i] == 13u + i);\n"
            "    }\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, out_dir / 'impl' / 'wave5' / 'gpu' / 'wave5_pipe.adhd.cpp', out_dir / 'impl' / 'wave5' / 'wave5_host.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')

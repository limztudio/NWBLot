import pathlib

from .gpu_fixtures import MOCK_RENDER_STATE_CPP
from .toolchain import (
    REPO_ROOT,
    clang_cpp_common_flags,
    compile_and_run_cxx,
    compile_slang_spirv,
    resolve_cxx_compiler,
    run_adhd_compiler,
    run_subprocess_captured,
)


def run_declarative_pipeline_state_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    state_root = root / "w2_e2e"
    src_root = state_root / "src"
    state_dir = src_root / "impl" / "w2"
    out_dir = state_root / "out"
    shaders_out = out_dir / "impl" / "w2"
    for p in (state_dir, shaders_out):
        p.mkdir(parents=True)

    (out_dir / "mock_w2_rhi.h").write_text(
        "#pragma once\n"
        "#include <global/name.h>\n"
        "#include <global/gpu_span.h>\n"
        "#include <string>\n"
        "#include <vector>\n"
        "#include <array>\n\n"
        "enum class MockW2PrimitiveType : u32{ TriangleList = 1u, TriangleStrip = 2u };\n"
        "enum class MockW2Format : u32{ UNKNOWN = 0u, RGBA8_UNORM = 1u, RG16_FLOAT = 2u, RGBA16_FLOAT = 3u, RGBA32_FLOAT = 4u, D32 = 5u };\n\n"
        + MOCK_RENDER_STATE_CPP +
        "struct MockW2PipelineDesc final{\n"
        "    MockW2PrimitiveType primType = MockW2PrimitiveType::TriangleList;\n"
        "    u32 patchControlPoints = 0u;\n"
        "    MockRenderState renderState{};\n"
        "};\n"
        "struct MockW2MeshPipelineDesc final{\n"
        "    MockW2PrimitiveType primType = MockW2PrimitiveType::TriangleStrip;\n"
        "    MockRenderState renderState{};\n"
        "};\n"
        "struct MockW2FramebufferInfo final{\n"
        "    std::vector<MockW2Format> colorFormats;\n"
        "    MockW2Format depthFormat = MockW2Format::UNKNOWN;\n"
        "    u32 sampleCount = 1u;\n"
        "    void addColorFormat(const MockW2Format fmt){ colorFormats.push_back(fmt); }\n"
        "};\n"
        "struct MockW2VertexAttributeDesc final{\n"
        "    MockW2Format format = MockW2Format::UNKNOWN;\n"
        "    u32 bufferIndex = 0u;\n"
        "    u32 offset = 0u;\n"
        "    u32 elementStride = 0u;\n"
        "    bool isInstanced = false;\n"
        "    StringView attrName;\n"
        "    MockW2VertexAttributeDesc& setFormat(const MockW2Format f){ format = f; return *this; }\n"
        "    MockW2VertexAttributeDesc& setBufferIndex(const u32 b){ bufferIndex = b; return *this; }\n"
        "    MockW2VertexAttributeDesc& setOffset(const u32 o){ offset = o; return *this; }\n"
        "    MockW2VertexAttributeDesc& setElementStride(const u32 s){ elementStride = s; return *this; }\n"
        "    MockW2VertexAttributeDesc& setName(const StringView n){ attrName = n; return *this; }\n"
        "};\n"
        "struct MockW2HitGroup final{\n"
        "    StringView exportName;\n"
        "    bool hasClosestHit = false;\n"
        "    bool hasAnyHit = false;\n"
        "    bool hasIntersection = false;\n"
        "    bool isProcedural = false;\n"
        "};\n"
        "struct MockW2RtStateConfig final{\n"
        "    u32 maxPayloadSize = 0u;\n"
        "    u32 maxAttributeSize = 8u;\n"
        "    u32 maxRecursionDepth = 1u;\n"
        "    bool allowOpacityMicromaps = false;\n"
        "    bool allowClusterAccelerationStructures = false;\n"
        "    bool allowSpheres = false;\n"
        "    bool allowLinearSweptSpheres = false;\n"
        "    std::vector<MockW2HitGroup> hitGroups;\n"
        "    void addHitGroup(const StringView n, const bool c, const bool a, const bool i, const bool p){\n"
        "        hitGroups.push_back(MockW2HitGroup{ n, c, a, i, p });\n"
        "    }\n"
        "};\n"
        "struct MockW2Cmd final{\n"
        "    ::Name boundVsId, boundFsId, boundAsId, boundMsId, boundRgenId, boundMissId, boundChitId;\n"
        "    u64 boundGfxKey = 0u, boundMeshKey = 0u, boundRtKey = 0u;\n"
        "    u32 drawCount = 0u, meshCount = 0u, rtCount = 0u;\n"
        "    void bindGraphicsPipeline(const ::Name vs, const ::Name fs, const ::StringView, const ::u64 sk){\n"
        "        boundVsId = vs; boundFsId = fs; boundGfxKey = sk;\n"
        "    }\n"
        "    void bindMeshletPipeline(const ::Name asId, const ::Name ms, const ::Name fs, const ::StringView, const ::u64 sk){\n"
        "        boundAsId = asId; boundMsId = ms; boundFsId = fs; boundMeshKey = sk;\n"
        "    }\n"
        "    void bindRayTracingPipeline(const ::Name rg, const ::Name mi, const ::Name ch, const ::Name, const ::Name, const ::Name, const ::StringView, const ::u64 sk){\n"
        "        boundRgenId = rg; boundMissId = mi; boundChitId = ch; boundRtKey = sk;\n"
        "    }\n"
        "    template<typename P>\n"
        "    void bindDeclaredGraphicsPipeline(const ::StringView v){\n"
        "        ::Name f;\n"
        "        if constexpr (P::s_HasFragmentStage) f = P::s_FragmentShaderAssetId;\n"
        "        bindGraphicsPipeline(P::s_VertexShaderAssetId, f, v, P::s_StateKey);\n"
        "    }\n"
        "    template<typename P>\n"
        "    void bindDeclaredMeshletPipeline(const ::StringView v){\n"
        "        ::Name a;\n"
        "        if constexpr (P::s_HasAmplificationStage) a = P::s_AmplificationShaderAssetId;\n"
        "        ::Name f;\n"
        "        if constexpr (P::s_HasFragmentStage) f = P::s_FragmentShaderAssetId;\n"
        "        bindMeshletPipeline(a, P::s_MeshShaderAssetId, f, v, P::s_StateKey);\n"
        "    }\n"
        "    template<typename P>\n"
        "    void bindDeclaredRayTracingPipeline(const ::StringView v){\n"
        "        ::Name mi, ch, ah, isect, cb;\n"
        "        if constexpr (P::s_HasMissStage) mi = P::s_MissShaderAssetId;\n"
        "        if constexpr (P::s_HasClosestHitStage) ch = P::s_ClosesthitShaderAssetId;\n"
        "        if constexpr (P::s_HasAnyHitStage) ah = P::s_AnyhitShaderAssetId;\n"
        "        if constexpr (P::s_HasIntersectionStage) isect = P::s_IntersectionShaderAssetId;\n"
        "        if constexpr (P::s_HasCallableStage) cb = P::s_CallableShaderAssetId;\n"
        "        bindRayTracingPipeline(P::s_RaygenerationShaderAssetId, mi, ch, ah, isect, cb, v, P::s_StateKey);\n"
        "    }\n"
        "    ::b8 lastBindSucceeded()const{ return true; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){}\n"
        "    void draw(u32, u32, u32, u32){ ++drawCount; }\n"
        "    void dispatchMesh(u32, u32, u32){ ++meshCount; }\n"
        "    void dispatchRays(u32, u32, u32){ ++rtCount; }\n"
        "};\n",
        encoding="utf-8",
    )

    pipes_adhd = state_dir / "pipes.adhd"
    pipes_adhd.write_text(
        "class W2VertIn{\r\n"
        "    [semantic(\"POSITION\")] public f32x4u pos;\r\n"
        "    [semantic(\"NORMAL\"), vertex_format(\"RGBA16_FLOAT\")] public f32x4u normal;\r\n"
        "    [semantic(\"COLOR0\"), vertex_format(\"RGBA16_FLOAT\")] public f32x4u color;\r\n"
        "    [semantic(\"INST_TRANSFORM\"), vertex_stream(1u), vertex_instanced] public f32x4u inst;\r\n"
        "}\r\n"
        "class W2VertOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "    [semantic(\"COLOR0\")] public f32x4u color = f32x4u(0.0f);\r\n"
        "}\r\n"
        "class W2MeshPrim{\r\n"
        "    [semantic(\"SV_PrimitiveID\")] public u32 primId = 0u;\r\n"
        "}\r\n"
        "class W2ProcAttr{\r\n"
        "    public f32x4 data = f32x4(0.0f);\r\n"
        "}\r\n"
        "class W2RayPayload{\r\n"
        "    public f32x4 color = f32x4(0.0f);\r\n"
        "    public u32 hitKind = 0u;\r\n"
        "    public u32 p0 = 0u;\r\n"
        "    public u32 p1 = 0u;\r\n"
        "    public u32 p2 = 0u;\r\n"
        "}\r\n"
        "[\r\n"
        "    topology(\"TriangleStrip\"),\r\n"
        "    raster(fill = \"Wireframe\", cull = \"Front\", front_ccw = true, depth_clip = false, depth_bias = -3, slope_scaled_depth_bias = 0.5f, depth_bias_clamp = 0.125f),\r\n"
        "    depth_stencil(test = true, write = false, func = \"GreaterOrEqual\", stencil = true, stencil_read_mask = 0xAAu, stencil_write_mask = 0x55u, stencil_ref = 3u, dynamic_stencil_ref = true, front_fail = \"Keep\", front_depth_fail = \"IncrementAndClamp\", front_pass = \"Replace\", front_func = \"Equal\", back_fail = \"Zero\", back_depth_fail = \"DecrementAndWrap\", back_pass = \"Invert\", back_func = \"NotEqual\"),\r\n"
        "    blend(target = 0u, enable = true, src = \"SrcAlpha\", dst = \"InvSrcAlpha\", op = \"Add\", src_alpha = \"One\", dst_alpha = \"Zero\", op_alpha = \"Add\", mask = \"Red|Blue\", alpha_to_coverage = true),\r\n"
        "    blend(target = 1u, enable = false, mask = \"All\"),\r\n"
        "    rt_formats(\"RGBA16_FLOAT\", \"RG16_FLOAT\"),\r\n"
        "    depth_format(\"D32\"),\r\n"
        "    sample_count(4u)\r\n"
        "]\r\n"
        "class W2GfxPipe{\r\n"
        "    public W2VertOut vertex(const W2VertIn v, const f32 gain){\r\n"
        "        W2VertOut o;\r\n"
        "        o.svPos = f32x4(v.pos.x * gain, v.pos.y, v.pos.z, 1.0f);\r\n"
        "        o.color = f32x4u(VectorSingle(v.color) + VectorSingle(v.inst));\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(const W2VertOut v){\r\n"
        "        return f32x4(v.color.x, v.color.y, v.color.z, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n"
        "[\r\n"
        "    raster(cull = \"None\"),\r\n"
        "    depth_stencil(test = true, write = true, func = \"LessOrEqual\"),\r\n"
        "    blend(enable = true, src = \"One\", dst = \"One\", op = \"Add\"),\r\n"
        "    rt_formats(\"RGBA8_UNORM\")\r\n"
        "]\r\n"
        "class W2MeshPipe{\r\n"
        "    [numthreads(1, 1, 1)]\r\n"
        "    public void mesh(const f32 s, out OutputVertices<W2VertOut, 3u> verts, out OutputIndices<u32x3u, 1u> tris, out OutputPrimitives<W2MeshPrim, 1u> prims){\r\n"
        "        SetMeshOutputCounts(3u, 1u);\r\n"
        "        verts[0u].svPos = f32x4(s, 0.0f, 0.0f, 1.0f);\r\n"
        "        tris[0u] = u32x3u(0u, 1u, 2u);\r\n"
        "        prims[0u].primId = 0u;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(const W2VertOut v){\r\n"
        "        return v.svPos;\r\n"
        "    }\r\n"
        "}\r\n"
        "[\r\n"
        "    ray_tracing(max_recursion_depth = 3u, allow_opacity_micromaps = true),\r\n"
        "    ray_hit_group(name = \"Primary\", closest_hit = true, any_hit = true),\r\n"
        "    ray_hit_group(name = \"Proc\", closest_hit = true, intersection = true)\r\n"
        "]\r\n"
        "class W2RtPipe{\r\n"
        "    public void raygeneration(const GpuAccelStruct tlas, mut GpuRWTexture2D<f32x4> outImg){\r\n"
        "        outImg[u32x2u(0u, 0u)] = f32x4(1.0f);\r\n"
        "    }\r\n"
        "    public void miss(mut W2RayPayload payload){\r\n"
        "        payload.color = f32x4(0.0f);\r\n"
        "    }\r\n"
        "    public void closesthit(mut W2RayPayload payload, const BuiltInTriangleIntersectionAttributes attr){\r\n"
        "        payload.color = f32x4(attr.barycentrics.x, attr.barycentrics.y, 0.0f, 1.0f);\r\n"
        "    }\r\n"
        "    public void anyhit(mut W2RayPayload payload, const BuiltInTriangleIntersectionAttributes attr){}\r\n"
        "    public void intersection(){\r\n"
        "        W2ProcAttr attr;\r\n"
        "        if(InstanceIndex() > 0u){\r\n"
        "            ReportHit(RayTMin() + 0.5f, 0u, attr);\r\n"
        "        }\r\n"
        "    }\r\n"
        "}\r\n"
        "[cpp_header(\"mock_w2_rhi.h\"), cpp_name(\"::MockW2Cmd\")]\r\n"
        "extern class MockW2Cmd{\r\n"
        "    void bindGraphicsPipeline(const Name vs, const Name fs, const StringView v, const u64 sk);\r\n"
        "    void bindMeshletPipeline(const Name asId, const Name ms, const Name fs, const StringView v, const u64 sk);\r\n"
        "    void bindRayTracingPipeline(const Name rg, const Name mi, const Name ch, const Name ah, const Name isect, const Name cb, const StringView v, const u64 sk);\r\n"
        "    void declareKernelResources<B>(const B b);\r\n"
        "    void setPushConstants<P>(const P p);\r\n"
        "    void draw(const u32 vc, const u32 ic, const u32 fv, const u32 fi);\r\n"
        "    void dispatchMesh(const u32 x, const u32 y, const u32 z);\r\n"
        "    void dispatchRays(const u32 w, const u32 h, const u32 d);\r\n"
        "}\r\n"
        "void DispatchAll(mut MockW2Cmd cmd, const GpuAccelStruct tlas, mut GpuRWTexture2D<f32x4> rtOut){\r\n"
        "    GpuDraw(cmd, W2GfxPipe, 4u, 2u, 0u, 0u, 1.5f);\r\n"
        "    GpuDispatchMesh(cmd, W2MeshPipe, 2u, 1u, 1u, 2.0f);\r\n"
        "    GpuDispatchRays(cmd, W2RtPipe, 16u, 8u, 1u, tlas, rtOut);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    list_out = out_dir / "w2_shaders.list"
    list_res = run_adhd_compiler(compiler, ['--input', str(pipes_adhd), '--emit-shader-list', str(list_out), '-I', str(src_root)], cwd=state_root)
    if list_res.returncode != 0 or pipes_adhd.resolve().as_posix() not in list_out.read_text(encoding="utf-8"):
        raise AssertionError(f"wave2 --emit-shader-list failed:\n{list_res.stdout}\n{list_res.stderr}")

    comp_res = run_adhd_compiler(compiler, ['--input', str(pipes_adhd), '--output', str(shaders_out), '--namespace', 'NWB::Impl::Wave2', '-I', str(src_root), '--cpp-include-dir', str(out_dir), '--cpp-include-dir', str(REPO_ROOT)], cwd=state_root)
    if comp_res.returncode != 0:
        raise AssertionError(f"wave2 compile failed:\n{comp_res.stdout}\n{comp_res.stderr}")

    slangi = shaders_out / "pipes.adhd.slangi"
    for stage, entry in (
        ("vertex", "W2GfxPipe_vertex"),
        ("fragment", "W2GfxPipe_fragment"),
        ("mesh", "W2MeshPipe_mesh"),
        ("fragment", "W2MeshPipe_fragment"),
        ("raygeneration", "W2RtPipe_raygeneration"),
        ("miss", "W2RtPipe_miss"),
        ("closesthit", "W2RtPipe_closesthit"),
        ("anyhit", "W2RtPipe_anyhit"),
        ("intersection", "W2RtPipe_intersection"),
    ):
        spv_out = shaders_out / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi, stage, entry, out_path=spv_out, emit_directly=True, profile='spirv_1_5', cwd=shaders_out, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w2_driver.cpp"
        driver_exe = out_dir / "w2_driver"
        driver_cpp.write_text(
            '#include "impl/w2/pipes.adhd.h"\n'
            '#include "mock_w2_rhi.h"\n'
            "#include <cassert>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::Wave2;\n"
            "    static_assert(W2GfxPipe::s_HasDeclaredPipelineState);\n"
            "    static_assert(W2GfxPipe::s_HasDeclaredFramebufferInfo);\n"
            "    static_assert(W2GfxPipe::s_StateKey != 0ull);\n"
            "    static_assert(W2MeshPipe::s_HasDeclaredPipelineState);\n"
            "    static_assert(W2MeshPipe::s_StateKey != 0ull);\n"
            "    static_assert(W2RtPipe::s_HasDeclaredPipelineState);\n"
            "    static_assert(W2RtPipe::s_StateKey != 0ull);\n"
            "    static_assert(W2GfxPipe::s_StateKey != W2MeshPipe::s_StateKey);\n"
            "    static_assert(W2GfxPipe::s_StateKey != W2RtPipe::s_StateKey);\n\n"
            "    const auto rs = W2GfxPipe::BuildRenderState<MockRenderState>();\n"
            "    assert(rs.rasterState.fillMode == MockRasterFillMode::Wireframe);\n"
            "    assert(rs.rasterState.cullMode == MockRasterCullMode::Front);\n"
            "    assert(rs.rasterState.frontCounterClockwise);\n"
            "    assert(!rs.rasterState.depthClipEnable);\n"
            "    assert(rs.rasterState.depthBias == -3);\n"
            "    assert(rs.depthStencilState.depthTestEnable && !rs.depthStencilState.depthWriteEnable);\n"
            "    assert(rs.depthStencilState.depthFunc == MockComparisonFunc::GreaterOrEqual);\n"
            "    assert(rs.depthStencilState.stencilEnable && rs.depthStencilState.dynamicStencilRef);\n"
            "    assert(rs.depthStencilState.stencilReadMask == 0xAAu && rs.depthStencilState.stencilWriteMask == 0x55u && rs.depthStencilState.stencilRefValue == 3u);\n"
            "    assert(rs.depthStencilState.frontFaceStencil.depthFailOp == MockStencilOp::IncrementAndClamp);\n"
            "    assert(rs.depthStencilState.frontFaceStencil.passOp == MockStencilOp::Replace);\n"
            "    assert(rs.depthStencilState.backFaceStencil.failOp == MockStencilOp::Zero);\n"
            "    assert(rs.depthStencilState.backFaceStencil.passOp == MockStencilOp::Invert);\n"
            "    assert(rs.blendState.alphaToCoverageEnable);\n"
            "    assert(rs.blendState.targets[0].blendEnable);\n"
            "    assert(rs.blendState.targets[0].srcBlend == MockBlendFactor::SrcAlpha);\n"
            "    assert(rs.blendState.targets[0].destBlend == MockBlendFactor::InvSrcAlpha);\n"
            "    assert(static_cast<u8>(rs.blendState.targets[0].colorWriteMask) == 5u);\n"
            "    assert(!rs.blendState.targets[1].blendEnable);\n\n"
            "    const auto desc = W2GfxPipe::BuildPipelineDesc<MockW2PipelineDesc>();\n"
            "    assert(desc.primType == MockW2PrimitiveType::TriangleStrip);\n"
            "    assert(desc.patchControlPoints == 0u);\n\n"
            "    const auto mesh = W2MeshPipe::BuildPipelineDesc<MockW2MeshPipelineDesc>();\n"
            "    assert(mesh.primType == MockW2PrimitiveType::TriangleList);\n"
            "    assert(mesh.renderState.blendState.targets[0].blendEnable);\n\n"
            "    const auto fb = W2GfxPipe::BuildFramebufferInfo<MockW2FramebufferInfo>();\n"
            "    assert(fb.colorFormats.size() == 2u);\n"
            "    assert(fb.colorFormats[0] == MockW2Format::RGBA16_FLOAT);\n"
            "    assert(fb.colorFormats[1] == MockW2Format::RG16_FLOAT);\n"
            "    assert(fb.depthFormat == MockW2Format::D32);\n"
            "    assert(fb.sampleCount == 4u);\n\n"
            "    const auto attrs = W2GfxPipe::BuildVertexAttributes<MockW2VertexAttributeDesc, MockW2Format>(0u);\n"
            "    assert(attrs.size() == 4u);\n"
            "    assert(attrs[0].offset == 0u && attrs[0].elementStride == 32u && attrs[0].bufferIndex == 0u && !attrs[0].isInstanced);\n"
            "    assert(attrs[1].format == MockW2Format::RGBA16_FLOAT && attrs[1].offset == 16u && attrs[1].elementStride == 32u && attrs[1].bufferIndex == 0u);\n"
            "    assert(attrs[2].format == MockW2Format::RGBA16_FLOAT && attrs[2].offset == 24u && attrs[2].elementStride == 32u && attrs[2].bufferIndex == 0u);\n"
            "    assert(attrs[3].format == MockW2Format::RGBA32_FLOAT && attrs[3].offset == 0u && attrs[3].elementStride == 16u && attrs[3].bufferIndex == 1u && attrs[3].isInstanced);\n\n"
            "    const auto rtCfg = W2RtPipe::BuildRayTracingStateConfig<MockW2RtStateConfig>();\n"
            "    assert(rtCfg.maxPayloadSize == 32u);\n"
            "    assert(rtCfg.maxAttributeSize == 16u);\n"
            "    assert(rtCfg.maxRecursionDepth == 3u);\n"
            "    assert(rtCfg.allowOpacityMicromaps);\n"
            "    assert(rtCfg.hitGroups.size() == 2u);\n"
            "    assert(rtCfg.hitGroups[0].exportName == \"Primary\" && rtCfg.hitGroups[0].hasClosestHit && rtCfg.hitGroups[0].hasAnyHit && !rtCfg.hitGroups[0].isProcedural);\n"
            "    assert(rtCfg.hitGroups[1].exportName == \"Proc\" && rtCfg.hitGroups[1].hasClosestHit && rtCfg.hitGroups[1].hasIntersection && rtCfg.hitGroups[1].isProcedural);\n\n"
            "    MockW2Cmd cmd;\n"
            "    ::GpuAccelStruct tlas(9u);\n"
            "    ::GpuRWTexture2D<Float4> rtOut(10u);\n"
            "    DispatchAll(cmd, tlas, rtOut);\n"
            "    assert(cmd.drawCount == 1u && cmd.boundGfxKey == W2GfxPipe::s_StateKey);\n"
            "    assert(cmd.meshCount == 1u && cmd.boundMeshKey == W2MeshPipe::s_StateKey);\n"
            "    assert(cmd.rtCount == 1u && cmd.boundRtKey == W2RtPipe::s_StateKey);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, shaders_out / 'pipes.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')

        incomplete_cpp = out_dir / "incomplete_graphics_descriptor.cpp"
        incomplete_cpp.write_text(
            '#include "impl/w2/pipes.adhd.h"\n'
            '#include "mock_w2_rhi.h"\n'
            "auto desc = NWB::Impl::Wave2::W2GfxPipe::BuildPipelineDesc<MockW2MeshPipelineDesc>();\n",
            encoding="utf-8",
        )
        result = run_subprocess_captured(
            [clang_exe, *clang_cpp_common_flags(clang_exe, REPO_ROOT, out_dir), "-fsyntax-only", str(incomplete_cpp)],
            cwd=out_dir,
        )
        if result.returncode == 0 or "patchControlPoints" not in result.stderr:
            raise AssertionError(f"expected the graphics descriptor to require patchControlPoints:\n{result.stderr}")

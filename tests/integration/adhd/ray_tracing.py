import pathlib

from .gpu_fixtures import make_mock_spec_guard_cpp
from .toolchain import REPO_ROOT, compile_and_run_cxx, compile_slang_spirv, resolve_cxx_compiler, run_adhd_compiler


def run_ray_tracing_intrinsics_and_indirect_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    ray_tracing_root = root / "wave3a_rt"
    src_root = ray_tracing_root / "src" / "impl" / "w3a"
    out_dir = ray_tracing_root / "out"
    shaders_out = out_dir / "impl" / "w3a"
    src_root.mkdir(parents=True)
    shaders_out.mkdir(parents=True)

    mock_h = out_dir / "mock_w3a_rhi.h"
    mock_h.write_text(
        "#pragma once\n"
        "#include <global/name.h>\n"
        "#include <global/gpu_span.h>\n"
        "struct MockW3ACmd final{\n"
        "    ::Name boundRgen, boundMiss, boundChit, boundAhit, boundIsect, boundCall;\n"
        "    ::u64 boundKey = 0u;\n"
        "    ::u32 rtCount = 0u;\n"
        "    ::u32 rtIndirectCount = 0u;\n"
        "    ::u32 lastIndirectBufId = 0u;\n"
        "    ::u32 lastIndirectOffset = 0u;\n"
        "    void bindRayTracingPipeline(const ::Name rg, const ::Name mi, const ::Name ch, const ::Name ah, const ::Name is, const ::Name cb, const ::StringView, const ::u64 sk){\n"
        "        boundRgen = rg; boundMiss = mi; boundChit = ch; boundAhit = ah; boundIsect = is; boundCall = cb; boundKey = sk;\n"
        "    }\n"
        "    template<typename P>\n"
        "    void bindDeclaredRayTracingPipeline(const ::StringView v){\n"
        "        ::Name mi, ch, ah, is, cb;\n"
        "        if constexpr (P::s_HasMissStage) mi = P::s_MissShaderAssetId;\n"
        "        if constexpr (P::s_HasClosestHitStage) ch = P::s_ClosesthitShaderAssetId;\n"
        "        if constexpr (P::s_HasAnyHitStage) ah = P::s_AnyhitShaderAssetId;\n"
        "        if constexpr (P::s_HasIntersectionStage) is = P::s_IntersectionShaderAssetId;\n"
        "        if constexpr (P::s_HasCallableStage) cb = P::s_CallableShaderAssetId;\n"
        "        bindRayTracingPipeline(P::s_RaygenerationShaderAssetId, mi, ch, ah, is, cb, v, P::s_StateKey);\n"
        "    }\n"
        "    ::b8 lastBindSucceeded()const{ return true; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
        "    template<usize N, typename I>\n"
        "    I declareKernelResourcesWithIndirect(const ::GpuResourceBindings<N>&, const I& ib){ return ib; }\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){}\n"
        "    void dispatchRays(::u32, ::u32, ::u32){ ++rtCount; }\n"
        "    void dispatchRaysIndirect(const ::GpuRawBuffer& buf, const ::u32 offsetBytes){\n"
        "        ++rtIndirectCount; lastIndirectBufId = buf.slot; lastIndirectOffset = offsetBytes;\n"
        "    }\n"
        "};\n",
        encoding="utf-8",
    )

    rt_adhd = src_root / "rt_wave3a.adhd"
    rt_adhd.write_text(
        "class W3APayload{\r\n"
        "    public f32x4 color = f32x4(0.0f);\r\n"
        "}\r\n"
        "class W3ACallData{\r\n"
        "    public f32x4 tint = f32x4(1.0f);\r\n"
        "}\r\n"
        "class W3AProcAttr{\r\n"
        "    public f32x2u uv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "[\r\n"
        "    ray_tracing(max_recursion_depth = 2u)\r\n"
        "]\r\n"
        "class W3ARtPipe{\r\n"
        "    public void raygeneration(const GpuAccelStruct tlas, mut GpuRWTexture2D<f32x4> outImg, const f32 gain){\r\n"
        "        const u32x3u idx = DispatchRaysIndex();\r\n"
        "        const u32x3u dims = DispatchRaysDimensions();\r\n"
        "        RayDesc ray;\r\n"
        "        ray.Origin = f32x3u(0.0f, 0.0f, 0.0f);\r\n"
        "        ray.Direction = f32x3u(0.0f, 0.0f, 1.0f);\r\n"
        "        ray.TMin = 0.001f;\r\n"
        "        ray.TMax = 100.0f;\r\n"
        "        W3APayload p;\r\n"
        "        TraceRay(tlas.get(), RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES, 0xFFu, 0u, 1u, 0u, ray, p);\r\n"
        "        HitObject h = HitObject::MakeNop();\r\n"
        "        h = HitObject::TraceRay(tlas.get(), RAY_FLAG_NONE, 0xFFu, 0u, 1u, 0u, ray, p);\r\n"
        "        ReorderThread(h, 1u, 1u);\r\n"
        "        if(h.IsHit()){\r\n"
        "            const BuiltInTriangleIntersectionAttributes tri = h.GetAttributes<BuiltInTriangleIntersectionAttributes>();\r\n"
        "            const f32x3x4u m = h.GetObjectToWorld3x4();\r\n"
        "            const f32 tMin = h.GetRayTMin();\r\n"
        "            const f32 tCur = h.GetRayTCurrent();\r\n"
        "            HitObject::Invoke(tlas.get(), h, p);\r\n"
        "            p.color = f32x4(VectorSingle(p.color) + VectorSingle(tri.barycentrics.x, m[0].x + tCur, tMin, gain));\r\n"
        "        }\r\n"
        "        else{\r\n"
        "            p.color = f32x4(cast<f32>(idx.x), cast<f32>(dims.y), 0.0f, 1.0f);\r\n"
        "        }\r\n"
        "        outImg[u32x2u(idx.x, idx.y)] = p.color;\r\n"
        "    }\r\n"
        "    public void miss(mut W3APayload payload){\r\n"
        "        const f32x3u dir = WorldRayDirection();\r\n"
        "        payload.color = f32x4(dir.x, dir.y, dir.z, 1.0f);\r\n"
        "    }\r\n"
        "    public void closesthit(mut W3APayload payload, const BuiltInTriangleIntersectionAttributes attr){\r\n"
        "        const f32x3x4u o2w = ObjectToWorld3x4();\r\n"
        "        W3ACallData cd;\r\n"
        "        CallShader(0u, cd);\r\n"
        "        const u32 hk = HitKind();\r\n"
        "        payload.color = f32x4(o2w[0].x, attr.barycentrics.x, cd.tint.x, cast<f32>(hk));\r\n"
        "    }\r\n"
        "    public void anyhit(mut W3APayload payload, const BuiltInTriangleIntersectionAttributes attr){\r\n"
        "        if(HitKind() == HIT_KIND_TRIANGLE_BACK_FACE && PrimitiveIndex() == 0u){\r\n"
        "            IgnoreHit();\r\n"
        "        }\r\n"
        "        if(WorldRayOrigin().x > 100.0f){\r\n"
        "            AcceptHitAndEndSearch();\r\n"
        "        }\r\n"
        "    }\r\n"
        "    public void intersection(){\r\n"
        "        W3AProcAttr attr;\r\n"
        "        attr.uv = f32x2u(ObjectRayOrigin().x, WorldRayOrigin().y);\r\n"
        "        if(InstanceIndex() > 0u){\r\n"
        "            ReportHit(RayTMin() + 0.5f, 0u, attr);\r\n"
        "        }\r\n"
        "    }\r\n"
        "    public void callable(mut W3ACallData data){\r\n"
        "        const u32x3u idx = DispatchRaysIndex();\r\n"
        "        data.tint = f32x4(cast<f32>(idx.x), 0.5f, 0.25f, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n"
        "[cpp_header(\"mock_w3a_rhi.h\"), cpp_name(\"::MockW3ACmd\")]\r\n"
        "extern class MockW3ACmd{\r\n"
        "    void bindRayTracingPipeline(const Name rg, const Name mi, const Name ch, const Name ah, const Name isect, const Name cb, const StringView v, const u64 sk);\r\n"
        "    void declareKernelResources<B>(const B b);\r\n"
        "    I declareKernelResourcesWithIndirect<B, I>(const B b, const I ib);\r\n"
        "    void setPushConstants<P>(const P p);\r\n"
        "    void dispatchRays(const u32 w, const u32 h, const u32 d);\r\n"
        "    void dispatchRaysIndirect(const GpuRawBuffer buf, const u32 off);\r\n"
        "}\r\n"
        "void DispatchW3A(mut MockW3ACmd cmd, const GpuRawBuffer ibuf, const GpuAccelStruct tlas, mut GpuRWTexture2D<f32x4> rtOut){\r\n"
        "    GpuDispatchRays(cmd, W3ARtPipe, 8u, 4u, 1u, tlas, rtOut, 1.0f);\r\n"
        "    GpuDispatchRaysIndirect(cmd, W3ARtPipe, ibuf, 64u, tlas, rtOut, 2.0f);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    comp_res = run_adhd_compiler(
        compiler,
        ['--input', str(rt_adhd), '--output', str(shaders_out), '--namespace', 'NWB::Impl::Wave3A', '-I', str(ray_tracing_root / 'src'), '--cpp-include-dir', str(out_dir), '--cpp-include-dir', str(REPO_ROOT)],
        cwd=ray_tracing_root
    )
    if comp_res.returncode != 0:
        raise AssertionError(f"wave3a compile failed:\n{comp_res.stdout}\n{comp_res.stderr}")

    slangi = shaders_out / "rt_wave3a.adhd.slangi"
    slangc_caps = [
        "-capability", "spvRayQueryKHR",
        "-capability", "SPV_KHR_non_semantic_info",
        "-capability", "SPV_GOOGLE_user_type",
        "-capability", "spvDerivativeControl",
        "-capability", "spvImageQuery",
        "-capability", "spvImageGatherExtended",
        "-capability", "spvSparseResidency",
        "-capability", "spvMinLod",
        "-capability", "spvFragmentFullyCoveredEXT",
    ]
    for stage, entry in (
        ("raygeneration", "W3ARtPipe_raygeneration"),
        ("miss", "W3ARtPipe_miss"),
        ("closesthit", "W3ARtPipe_closesthit"),
        ("anyhit", "W3ARtPipe_anyhit"),
        ("intersection", "W3ARtPipe_intersection"),
        ("callable", "W3ARtPipe_callable"),
    ):
        spv_out = shaders_out / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi, stage, entry, out_path=spv_out, emit_directly=True, profile='spirv_1_5', extra_args=['-warnings-as-errors', 'all', *slangc_caps], cwd=shaders_out, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w3a_driver.cpp"
        driver_exe = out_dir / "w3a_driver"
        driver_cpp.write_text(
            '#include "impl/w3a/rt_wave3a.adhd.h"\n'
            '#include "mock_w3a_rhi.h"\n'
            "#include <cassert>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::Wave3A;\n"
            "    MockW3ACmd cmd;\n"
            "    ::GpuRawBuffer ibuf(99u);\n"
            "    ::GpuAccelStruct tlas(9u);\n"
            "    ::GpuRWTexture2D<Float4> rtOut(10u);\n"
            "    DispatchW3A(cmd, ibuf, tlas, rtOut);\n"
            "    assert(cmd.rtCount == 1u);\n"
            "    assert(cmd.rtIndirectCount == 1u);\n"
            "    assert(cmd.lastIndirectBufId == 99u);\n"
            "    assert(cmd.lastIndirectOffset == 64u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, shaders_out / 'rt_wave3a.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')


def run_attributes_and_shader_binding_tables_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    work = root / "group3_e2e"
    src_root = work / "src"
    binding_table_dir = src_root / "impl" / "g3"
    shared_dir = src_root / "impl" / "g3_shared"
    out_dir = work / "out"
    shaders_out = out_dir / "impl" / "g3"
    shared_out = out_dir / "impl" / "g3_shared"
    binding_table_dir.mkdir(parents=True)
    shared_dir.mkdir(parents=True)
    shaders_out.mkdir(parents=True)
    shared_out.mkdir(parents=True)

    (out_dir / "mock_g3_rhi.h").write_text(
        "#pragma once\n"
        "#include <global/gpu_span.h>\n"
        "#include <global/name.h>\n"
        "#include <vector>\n\n"
        + make_mock_spec_guard_cpp()
        + "struct MockG3Cmd final{\n"
        "    ::b8 nextBindOk = true;\n"
        "    ::u32 dispatchCount = 0u;\n"
        "    ::u32 lastGroupX = 0u;\n"
        "    std::vector<::u32> dispatchedGroupsX;\n"
        "    ::u32 drawCount = 0u;\n"
        "    ::u32 rtCount = 0u;\n"
        "    ::u32 specPushCount = 0u;\n"
        "    ::u32 specPopCount = 0u;\n"
        "    std::vector<char> lastVariant;\n"
        "    void bindKernel(const ::Name, const ::StringView v, const ::u32){ lastVariant.assign(v.begin(), v.end()); }\n"
        "    void bindGraphicsPipeline(const ::Name, const ::Name, const ::StringView v, const ::u64){\n"
        "        lastVariant.assign(v.begin(), v.end());\n"
        "    }\n"
        "    void bindGraphicsPipeline(const ::Name, const ::Name, const ::Name, const ::Name, const ::Name, const ::StringView v, const ::u64){\n"
        "        lastVariant.assign(v.begin(), v.end());\n"
        "    }\n"
        "    void bindRayTracingPipeline(const ::Name, const ::Name, const ::Name, const ::Name, const ::Name, const ::Name, const ::StringView v, const ::u64){\n"
        "        lastVariant.assign(v.begin(), v.end());\n"
        "    }\n"
        "    template<typename P>\n"
        "    void bindDeclaredGraphicsPipeline(const ::StringView v){\n"
        "        if constexpr (P::s_HasHullStage || P::s_HasDomainStage || P::s_HasGeometryStage){\n"
        "            ::Name hs, ds, gs, fs;\n"
        "            if constexpr (P::s_HasHullStage) hs = P::s_HullShaderAssetId;\n"
        "            if constexpr (P::s_HasDomainStage) ds = P::s_DomainShaderAssetId;\n"
        "            if constexpr (P::s_HasGeometryStage) gs = P::s_GeometryShaderAssetId;\n"
        "            if constexpr (P::s_HasFragmentStage) fs = P::s_FragmentShaderAssetId;\n"
        "            bindGraphicsPipeline(P::s_VertexShaderAssetId, hs, ds, gs, fs, v, P::s_StateKey);\n"
        "        }\n"
        "        else{\n"
        "            ::Name fs;\n"
        "            if constexpr (P::s_HasFragmentStage) fs = P::s_FragmentShaderAssetId;\n"
        "            bindGraphicsPipeline(P::s_VertexShaderAssetId, fs, v, P::s_StateKey);\n"
        "        }\n"
        "    }\n"
        "    template<typename P>\n"
        "    void bindDeclaredRayTracingPipeline(const ::StringView v){\n"
        "        ::Name mi, ch, ah, is, cb;\n"
        "        if constexpr (P::s_HasMissStage) mi = P::s_MissShaderAssetId;\n"
        "        if constexpr (P::s_HasClosestHitStage) ch = P::s_ClosesthitShaderAssetId;\n"
        "        if constexpr (P::s_HasAnyHitStage) ah = P::s_AnyhitShaderAssetId;\n"
        "        if constexpr (P::s_HasIntersectionStage) is = P::s_IntersectionShaderAssetId;\n"
        "        if constexpr (P::s_HasCallableStage) cb = P::s_CallableShaderAssetId;\n"
        "        bindRayTracingPipeline(P::s_RaygenerationShaderAssetId, mi, ch, ah, is, cb, v, P::s_StateKey);\n"
        "    }\n"
        "    ::b8 lastBindSucceeded()const{ return nextBindOk; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<typename S>\n"
        "    MockSpecGuard pushSpecializations(const S&){ ++specPushCount; return MockSpecGuard(&specPopCount); }\n"
        "    template<::usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){}\n"
        "    void dispatch(const ::u32 x, const ::u32, const ::u32){ ++dispatchCount; lastGroupX = x; dispatchedGroupsX.push_back(x); }\n"
        "    void draw(const ::u32, const ::u32, const ::u32, const ::u32){ ++drawCount; }\n"
        "    void dispatchRays(const ::u32, const ::u32, const ::u32){ ++rtCount; }\n"
        "};\n",
        encoding="utf-8",
    )

    mock_adhd = binding_table_dir / "mock_g3.adhd"
    mock_adhd.write_text(
        "[cpp_header(\"mock_g3_rhi.h\"), cpp_name(\"::MockG3Cmd\")]\r\n"
        "extern class MockG3Cmd{\r\n"
        "    b8 nextBindOk;\r\n"
        "    void bindKernel(const Name id, const StringView v, const u32 requiredWaveSize);\r\n"
        "    void bindGraphicsPipeline(const Name vs, const Name hs, const Name ds, const Name gs, const Name fs, const StringView v, const u64 sk);\r\n"
        "    void bindRayTracingPipeline(const Name rg, const Name mi, const Name ch, const Name ah, const Name isect, const Name cb, const StringView v, const u64 sk);\r\n"
        "    b8 lastBindSucceeded()const;\r\n"
        "    void declareKernelResources<B>(const B b);\r\n"
        "    void setPushConstants<P>(const P p);\r\n"
        "    void dispatch(const u32 x, const u32 y, const u32 z);\r\n"
        "    void draw(const u32 vc, const u32 ic, const u32 fv, const u32 fi);\r\n"
        "    void dispatchRays(const u32 w, const u32 h, const u32 d);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    shared_adhd = shared_dir / "shared_stage.adhd"
    shared_adhd.write_text(
        "class G3VertIn{\r\n"
        "    [semantic(\"POSITION\")] public f32x3u pos = f32x3u(0.0f);\r\n"
        "}\r\n"
        "class G3VertOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "}\r\n"
        "[gpu_pipeline]\r\n"
        "class G3SharedVertPipe{\r\n"
        "    public G3VertOut vertex(const G3VertIn vi, const f32 scale){\r\n"
        "        G3VertOut o;\r\n"
        "        o.svPos = f32x4(vi.pos.x * scale, vi.pos.y, vi.pos.z, 1.0f);\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    binding_table_source = binding_table_dir / "group3_e2e.adhd"
    binding_table_source.write_text(
        "#include \"impl/g3/mock_g3.adhd\"\r\n"
        "#include \"impl/g3_shared/shared_stage.adhd\"\r\n\r\n"
        "[spec_const] const u32 kG3Mul = 2u;\r\n"
        "[spec_const] const u32 kG3Add = 3u;\r\n\r\n"
        "class G3MatrixBox{\r\n"
        "    public f32x4x4 xform = f32x4x4(1.0f);\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(16)]\r\n"
        "void G3SpecCpuMatKernel(mut GpuBuffer<u32> outBuf, const u32 baseVal){\r\n"
        "    const u32 i = GpuIndex();\r\n"
        "    if(outBuf.valid())\r\n"
        "        outBuf[i] = (outBuf[i] + baseVal) * kG3Mul + kG3Add;\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(32)]\r\n"
        "void G3RowMajorMatKernel(mut GpuSpan<f32> outVec, const G3MatrixBox box, const VectorSingle vec){\r\n"
        "    const u32 i = GpuIndex();\r\n"
        "    if(i < outVec.size()){\r\n"
        "        const f32x4 r = f32x4(Mul(MatrixSingle(box.xform), vec));\r\n"
        "        outVec[i] = r.x * cast<f32>(kG3Mul);\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "[\r\n"
        "    gpu_kernel(32),\r\n"
        "    shader_define(\"AXIS_00\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_01\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_02\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_03\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_04\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_05\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_06\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_07\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_08\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_09\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_10\", \"off\", \"on\")\r\n"
        "]\r\n"
        "void G3OverflowKernel(mut GpuSpan<u32> outBuf){ outBuf[GpuIndex()] = 1u; }\r\n\r\n"
        "[gpu_pipeline]\r\n"
        "class G3DefaultCompPipe{\r\n"
        "    public void compute(mut GpuSpan<u32> buf, const u32 val){\r\n"
        "        const u32 i = GpuIndex();\r\n"
        "        if(i < buf.size())\r\n"
        "            buf[i] = buf[i] + val;\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "[\r\n"
        "    use_stage(G3SharedVertPipe),\r\n"
        "    topology(\"TriangleList\"),\r\n"
        "    rt_formats(\"RGBA8_UNORM\")\r\n"
        "]\r\n"
        "class G3BorrowedGfxPipe{\r\n"
        "    public f32x4 fragment(const G3VertOut vo, const f32 scale){\r\n"
        "        return f32x4(vo.svPos.x * scale, 0.5f, 0.25f, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "class G3MissRecord{\r\n"
        "    public f32x4 bg = f32x4(0.2f, 0.4f, 0.6f, 1.0f);\r\n"
        "}\r\n"
        "class G3HitRecord{\r\n"
        "    public f32x4 tint = f32x4(1.0f, 0.8f, 0.2f, 1.0f);\r\n"
        "    public f32 rough = 0.25f;\r\n"
        "    public u32 matId = 7u;\r\n"
        "    public u32 flags = 1u;\r\n"
        "    public f32 opacity = 1.0f;\r\n"
        "}\r\n"
        "class G3Payload{\r\n"
        "    public f32x4 color = f32x4(0.0f);\r\n"
        "}\r\n"
        "[\r\n"
        "    ray_tracing(max_recursion_depth = 2u),\r\n"
        "    ray_hit_group(name = \"HgMain\", closest_hit = \"hitMain\"),\r\n"
        "    ray_hit_group(name = \"HgAlt\", closest_hit = \"hitAlt\")\r\n"
        "]\r\n"
        "class G3MultiRtSbtPipe{\r\n"
        "    public void raygeneration(const GpuAccelStruct tlas, mut GpuRWTexture2D<f32x4> img){\r\n"
        "        RayDesc ray;\r\n"
        "        ray.Origin = f32x3u(0.0f);\r\n"
        "        ray.Direction = f32x3u(0.0f, 0.0f, 1.0f);\r\n"
        "        ray.TMin = 0.001f;\r\n"
        "        ray.TMax = 100.0f;\r\n"
        "        G3Payload p;\r\n"
        "        TraceRay(tlas.get(), RAY_FLAG_NONE, 0xFFu, 0u, 1u, 0u, ray, p);\r\n"
        "        img[u32x2u(0u, 0u)] = p.color;\r\n"
        "    }\r\n"
        "    [ray_stage(\"miss\")]\r\n"
        "    public void missSky(mut G3Payload p, [shader_record] const G3MissRecord rec){\r\n"
        "        p.color = rec.bg;\r\n"
        "    }\r\n"
        "    [ray_stage(\"miss\")]\r\n"
        "    public void missBlack(mut G3Payload p){\r\n"
        "        p.color = f32x4(WorldRayDirection().x, 0.0f, 0.0f, 1.0f);\r\n"
        "    }\r\n"
        "    [ray_stage(\"closesthit\")]\r\n"
        "    public void hitMain(mut G3Payload p, const BuiltInTriangleIntersectionAttributes a, [shader_record] const G3HitRecord rec){\r\n"
        "        p.color = f32x4(VectorSingle(rec.tint) * (RayTCurrent() + a.barycentrics.x));\r\n"
        "    }\r\n"
        "    [ray_stage(\"closesthit\")]\r\n"
        "    public void hitAlt(mut G3Payload p, const BuiltInTriangleIntersectionAttributes a){\r\n"
        "        p.color = f32x4(WorldRayOrigin().x, a.barycentrics.y, 0.0f, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "class G3HostDriver{\r\n"
        "    public b8 launchAll(mut MockG3Cmd cmd, const GpuSpan<u32> roSpan, const GpuSpan<f32> roFloat, const GpuAccelStruct tlas, const GpuRWTexture2D<f32x4> rtOut, mut Span<u32> cpuData){\r\n"
        "        G3SpecCpuMatKernel::SpecConstants specs;\r\n"
        "        specs.kG3Mul = 5u;\r\n"
        "        specs.kG3Add = 11u;\r\n"
        "        GpuRunCpu(G3SpecCpuMatKernel, specs, 4u, cpuData, 2u);\r\n"
        "        const GpuBuffer<u32> specBuf(14u);\r\n"
        "        const b8 okSpec = GpuDispatch(cmd, G3SpecCpuMatKernel, specs, 16u, specBuf, 2u);\r\n\r\n"
        "        G3MatrixBox box;\r\n"
        "        const b8 ok1 = GpuDispatch(cmd, G3RowMajorMatKernel, 64u, roFloat, box, VectorSingle(1.0f, 2.0f, 3.0f, 1.0f));\r\n"
        "        const b8 ok2 = GpuDispatch(cmd, G3DefaultCompPipe, 130u, roSpan, 9u);\r\n"
        "        const b8 ok3 = GpuDispatchVariant(cmd, G3OverflowKernel, G3OverflowKernel::Axis00::On, G3OverflowKernel::Axis01::Off, G3OverflowKernel::Axis02::On, G3OverflowKernel::Axis03::Off, G3OverflowKernel::Axis04::On, G3OverflowKernel::Axis05::Off, G3OverflowKernel::Axis06::On, G3OverflowKernel::Axis07::Off, G3OverflowKernel::Axis08::On, G3OverflowKernel::Axis09::Off, G3OverflowKernel::Axis10::On, 32u, roSpan);\r\n"
        "        const b8 ok4 = GpuDraw(cmd, G3BorrowedGfxPipe, 3u, 1u, 0u, 0u, 1.5f);\r\n"
        "        const b8 ok5 = GpuDispatchRays(cmd, G3MultiRtSbtPipe, 2u, 2u, 1u, tlas, rtOut);\r\n"
        "        const auto vAttrs = GpuBuildVertexAttributes(G3SharedVertPipe, 0u);\r\n"
        "        const auto fbInfo = GpuBuildFramebufferInfo(G3BorrowedGfxPipe);\r\n"
        "        return okSpec && ok1 && ok2 && ok3 && ok4 && ok5 && vAttrs.size() == 1u && !fbInfo.colorFormats.empty();\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    for inp_path, ns, o_dir in (
        (mock_adhd, 'NWB::Impl::G3E2E', shaders_out),
        (shared_adhd, 'NWB::Impl', shared_out),
        (binding_table_source, 'NWB::Impl::G3E2E', shaders_out),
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
            raise AssertionError(f"group3 compile failed for {inp_path.name}:\n{comp_res.stdout}\n{comp_res.stderr}")

    shared_slangi = shared_out / "shared_stage.adhd.slangi"
    slangi = shaders_out / "group3_e2e.adhd.slangi"
    slangc_caps = [
        "-capability", "spvRayQueryKHR",
        "-capability", "SPV_KHR_non_semantic_info",
        "-capability", "SPV_GOOGLE_user_type",
        "-capability", "spvDerivativeControl",
        "-capability", "spvImageQuery",
        "-capability", "spvImageGatherExtended",
        "-capability", "spvSparseResidency",
        "-capability", "spvMinLod",
        "-capability", "spvFragmentFullyCoveredEXT",
        "-capability", "spvShaderNonUniform",
    ]
    for src_slangi, stage, entry, validate_spv in (
        (slangi, "compute", "G3SpecCpuMatKernel", True),
        (slangi, "compute", "G3RowMajorMatKernel", True),
        (slangi, "compute", "G3OverflowKernel", True),
        (slangi, "compute", "G3DefaultCompPipe_compute", True),
        (shared_slangi, "vertex", "G3SharedVertPipe_vertex", True),
        (slangi, "fragment", "G3BorrowedGfxPipe_fragment", True),
        (slangi, "raygeneration", "G3MultiRtSbtPipe_raygeneration", True),
        (slangi, "miss", "G3MultiRtSbtPipe_missSky", True),
        (slangi, "miss", "G3MultiRtSbtPipe_missBlack", True),
        (slangi, "closesthit", "G3MultiRtSbtPipe_hitMain", True),
        (slangi, "closesthit", "G3MultiRtSbtPipe_hitAlt", True),
    ):
        compile_slang_spirv(
            compiler,
            src_slangi,
            stage,
            entry,
            out_path=shaders_out / f"{entry}.spv",
            emit_directly=True,
            profile='spirv_1_5',
            extra_args=['-warnings-as-errors', 'all', *slangc_caps],
            cwd=shaders_out,
            validate=validate_spv,
            label=entry,
        )

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "g3_driver.cpp"
        driver_exe = out_dir / "g3_driver"
        driver_cpp.write_text(
            '#include "impl/g3/group3_e2e.adhd.h"\n'
            '#include "mock_g3_rhi.h"\n'
            "#include <cassert>\n"
            "#include <cstddef>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::G3E2E;\n"
            "    MockG3Cmd cmd;\n"
            "    ::GpuSpan<::u32> roSpan(10u, 256u, 0u);\n"
            "    ::GpuSpan<::f32> roFloat(11u, 64u, 0u);\n"
            "    ::GpuAccelStruct tlas(12u);\n"
            "    ::GpuRWTexture2D<Float4> rtOut(13u);\n"
            "    ::u32 arr[4] = { 1u, 2u, 3u, 4u };\n"
            "    ::Span<::u32> cpuData(arr, 4u);\n\n"
            "    G3HostDriver drv;\n"
            "    assert(drv.launchAll(cmd, roSpan, roFloat, tlas, rtOut, cpuData));\n"
            "    assert(arr[0] == 26u && arr[1] == 31u && arr[2] == 36u && arr[3] == 41u);\n"
            "    assert(cmd.specPushCount == 1u && cmd.specPopCount == 1u);\n"
            "    assert(cmd.dispatchCount == 4u && cmd.dispatchedGroupsX.size() == 4u);\n"
            "    assert(cmd.dispatchedGroupsX[0] == 1u && cmd.dispatchedGroupsX[1] == 2u && cmd.dispatchedGroupsX[2] == 3u && cmd.dispatchedGroupsX[3] == 1u);\n"
            "    assert(cmd.drawCount == 1u);\n"
            "    assert(cmd.rtCount == 1u);\n\n"
            "    constexpr ::GpuVariantString overVar = G3OverflowKernelGpuKernel::VariantName(\n"
            "        G3OverflowKernelGpuKernel::Axis00::On,\n"
            "        G3OverflowKernelGpuKernel::Axis01::Off,\n"
            "        G3OverflowKernelGpuKernel::Axis02::On,\n"
            "        G3OverflowKernelGpuKernel::Axis03::Off,\n"
            "        G3OverflowKernelGpuKernel::Axis04::On,\n"
            "        G3OverflowKernelGpuKernel::Axis05::Off,\n"
            "        G3OverflowKernelGpuKernel::Axis06::On,\n"
            "        G3OverflowKernelGpuKernel::Axis07::Off,\n"
            "        G3OverflowKernelGpuKernel::Axis08::On,\n"
            "        G3OverflowKernelGpuKernel::Axis09::Off,\n"
            "        G3OverflowKernelGpuKernel::Axis10::On\n"
            "    );\n"
            "    assert(overVar.view().find(\"AXIS_00=on\") != AStringView::npos);\n"
            "    assert(overVar.view().find(\"AXIS_10=on\") != AStringView::npos);\n"
            "    const ::AStringView overSv = overVar;\n"
            "    assert(overSv == overVar.view());\n\n"
            "    static_assert(G3MultiRtSbtPipe::s_MissShaderCount == 2u);\n"
            "    static_assert(G3MultiRtSbtPipe::s_HitGroupCount == 2u);\n"
            "    static_assert(sizeof(G3MultiRtSbtPipe::MissSkyRecord) == sizeof(::Float4));\n"
            "    static_assert(sizeof(G3MultiRtSbtPipe::HitMainRecord) == 32u);\n"
            "    assert(G3MultiRtSbtPipe::s_HitGroups[0].closestHitShaderId != G3MultiRtSbtPipe::s_HitGroups[1].closestHitShaderId);\n\n"
            "    static_assert(G3BorrowedGfxPipe::s_VertexShaderAssetId == ::NWB::Impl::G3SharedVertPipe::s_VertexShaderAssetId);\n\n"
            "    cmd.nextBindOk = false;\n"
            "    assert(!G3BorrowedGfxPipe::Draw(cmd, 3u, 1u, 0u, 0u, 1.0f));\n"
            "    assert(cmd.drawCount == 1u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx(
            [driver_cpp, shared_out / 'shared_stage.adhd.cpp', shaders_out / 'mock_g3.adhd.cpp', shaders_out / 'group3_e2e.adhd.cpp'],
            out_dir,
            driver_exe,
            run_cwd=out_dir,
            label='C++ harness',
        )

    print("PASS: group3 attributes ergonomics and rt sbt e2e CLI tests")

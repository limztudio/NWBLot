import pathlib

from .gpu_fixtures import MOCK_RENDER_STATE_CPP
from .toolchain import REPO_ROOT, compile_and_run_cxx, compile_slang_spirv, resolve_cxx_compiler, run_adhd_compiler, validate_spirv


def run_mesh_amplification_and_per_primitive_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    mesh_root = root / "wave3b_mesh_amp"
    src_root = mesh_root / "src" / "impl" / "w3b"
    out_dir = mesh_root / "out"
    shaders_out = out_dir / "impl" / "w3b"
    src_root.mkdir(parents=True)
    shaders_out.mkdir(parents=True)

    mock_h = out_dir / "mock_w3b_rhi.h"
    mock_h.write_text(
        "#pragma once\n"
        "#include <global/name.h>\n"
        "#include <global/gpu_span.h>\n"
        "struct MockW3BCmd final{\n"
        "    ::Name boundAmp, boundMesh, boundFrag;\n"
        "    ::u64 boundKey = 0u;\n"
        "    ::u32 meshCount = 0u;\n"
        "    ::u32 lastGx = 0u, lastGy = 0u, lastGz = 0u;\n"
        "    ::u32 lastPushSize = 0u;\n"
        "    void bindMeshletPipeline(const ::Name asId, const ::Name msId, const ::Name fsId, const ::StringView, const ::u64 sk){\n"
        "        boundAmp = asId; boundMesh = msId; boundFrag = fsId; boundKey = sk;\n"
        "    }\n"
        "    template<typename P>\n"
        "    void bindDeclaredMeshletPipeline(const ::StringView v){\n"
        "        ::Name a, f;\n"
        "        if constexpr (P::s_HasAmplificationStage) a = P::s_AmplificationShaderAssetId;\n"
        "        if constexpr (P::s_HasFragmentStage) f = P::s_FragmentShaderAssetId;\n"
        "        bindMeshletPipeline(a, P::s_MeshShaderAssetId, f, v, P::s_StateKey);\n"
        "    }\n"
        "    ::b8 lastBindSucceeded()const{ return true; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){ lastPushSize = static_cast<::u32>(sizeof(P)); }\n"
        "    void dispatchMesh(const ::u32 gx, const ::u32 gy, const ::u32 gz){\n"
        "        ++meshCount; lastGx = gx; lastGy = gy; lastGz = gz;\n"
        "    }\n"
        "};\n",
        encoding="utf-8",
    )

    mesh_adhd = src_root / "mesh_wave3b.adhd"
    mesh_adhd.write_text(
        "class Wave3BMeshUniforms{\r\n"
        "    public f32 scale = 2.0f;\r\n"
        "}\r\n"
        "class Wave3BMeshPayload{\r\n"
        "    public u32 meshletBase = 0u;\r\n"
        "    public f32 ampWeight = 1.0f;\r\n"
        "}\r\n"
        "class Wave3BVertOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 pos = f32x4(0.0f);\r\n"
        "    public f32x2u uv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "class Wave3BPrimOut{\r\n"
        "    [semantic(\"SV_PrimitiveID\")] public u32 primId = 0u;\r\n"
        "    public u32 matId = 0u;\r\n"
        "    public f32x4 tint = f32x4(1.0f);\r\n"
        "}\r\n"
        "class Wave3BMeshPrimPipe{\r\n"
        "    [numthreads(4, 1, 1)]\r\n"
        "    public void amplification(const Wave3BMeshUniforms u){\r\n"
        "        const u32 gid = GpuGroupId();\r\n"
        "        const u32 lidx = GpuLocalIndex();\r\n"
        "        Wave3BMeshPayload pay;\r\n"
        "        pay.meshletBase = gid * 4u + lidx;\r\n"
        "        pay.ampWeight = u.scale;\r\n"
        "        DispatchMesh(1u, 1u, 1u, pay);\r\n"
        "    }\r\n"
        "    [numthreads(4, 1, 1)]\r\n"
        "    public void mesh(\r\n"
        "        const Wave3BMeshPayload pay,\r\n"
        "        out OutputPrimitives<Wave3BPrimOut, 1> prims,\r\n"
        "        out OutputVertices<Wave3BVertOut, 3> verts,\r\n"
        "        out OutputIndices<u32x3u, 1> tris,\r\n"
        "        const Wave3BMeshUniforms u\r\n"
        "    ){\r\n"
        "        const u32 lidx = GpuLocalIndex();\r\n"
        "        const u32 gid = GpuGroupId();\r\n"
        "        const u32 gidx = GpuGroupIndex();\r\n"
        "        SetMeshOutputCounts(3u, 1u);\r\n"
        "        if(lidx < 3u){\r\n"
        "            verts[lidx].pos = f32x4(cast<f32>(lidx), cast<f32>(gid + gidx) * 0.0f, 0.0f, 1.0f);\r\n"
        "            verts[lidx].uv = f32x2u(cast<f32>(lidx), pay.ampWeight * u.scale);\r\n"
        "        }\r\n"
        "        if(lidx == 0u){\r\n"
        "            tris[0u] = u32x3u(0u, 1u, 2u);\r\n"
        "            prims[0u].primId = pay.meshletBase;\r\n"
        "            prims[0u].matId = pay.meshletBase + 7u;\r\n"
        "            prims[0u].tint = f32x4(1.0f, 0.5f, 0.25f, 1.0f);\r\n"
        "        }\r\n"
        "    }\r\n"
        "    public f32x4 fragment(const Wave3BVertOut v, const Wave3BPrimOut p, const Wave3BMeshUniforms u){\r\n"
        "        return f32x4(VectorSingle(p.tint) * VectorSingle(v.uv.x + cast<f32>(p.primId + p.matId) * u.scale));\r\n"
        "    }\r\n"
        "}\r\n"
        "class Wave3BImplicitPrimPipe{\r\n"
        "    [numthreads(1, 1, 1)]\r\n"
        "    public void mesh(out OutputPrimitives<Wave3BPrimOut, 1> prims, out OutputVertices<Wave3BVertOut, 3> verts, out OutputIndices<u32x3u, 1> tris){\r\n"
        "        SetMeshOutputCounts(3u, 1u);\r\n"
        "        verts[0u].pos = f32x4(0.0f, 0.0f, 0.0f, 1.0f); verts[0u].uv = f32x2u(0.0f, 0.0f);\r\n"
        "        verts[1u].pos = f32x4(1.0f, 0.0f, 0.0f, 1.0f); verts[1u].uv = f32x2u(1.0f, 0.0f);\r\n"
        "        verts[2u].pos = f32x4(0.0f, 1.0f, 0.0f, 1.0f); verts[2u].uv = f32x2u(0.0f, 1.0f);\r\n"
        "        tris[0u] = u32x3u(0u, 1u, 2u);\r\n"
        "        prims[0u].primId = 1u;\r\n"
        "        prims[0u].matId = 2u;\r\n"
        "        prims[0u].tint = f32x4(1.0f);\r\n"
        "    }\r\n"
        "    public f32x4 fragment(const Wave3BVertOut v, const Wave3BPrimOut p){\r\n"
        "        return f32x4(VectorSingle(p.tint) * VectorSingle(v.uv.x + cast<f32>(p.primId + p.matId)));\r\n"
        "    }\r\n"
        "}\r\n"
        "[cpp_header(\"mock_w3b_rhi.h\"), cpp_name(\"::MockW3BCmd\")]\r\n"
        "extern class MockW3BCmd{\r\n"
        "    void bindMeshletPipeline(const Name asId, const Name msId, const Name fsId, const StringView v, const u64 sk);\r\n"
        "    void declareKernelResources<B>(const B b);\r\n"
        "    void setPushConstants<P>(const P p);\r\n"
        "    void dispatchMesh(const u32 gx, const u32 gy, const u32 gz);\r\n"
        "}\r\n"
        "void DispatchW3B(mut MockW3BCmd cmd, const Wave3BMeshUniforms u){\r\n"
        "    GpuDispatchMesh(cmd, Wave3BMeshPrimPipe, 4u, 2u, 1u, u);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    comp_res = run_adhd_compiler(compiler, ['--input', str(mesh_adhd), '--output', str(shaders_out), '--namespace', 'NWB::Impl::Wave3B', '-I', str(mesh_root / 'src'), '--cpp-include-dir', str(out_dir), '--cpp-include-dir', str(REPO_ROOT)], cwd=mesh_root)
    if comp_res.returncode != 0:
        raise AssertionError(f"wave3b compile failed:\n{comp_res.stdout}\n{comp_res.stderr}")

    slangi = shaders_out / "mesh_wave3b.adhd.slangi"
    slangc_caps = [
        "-capability", "SPV_KHR_non_semantic_info",
        "-capability", "SPV_GOOGLE_user_type",
        "-capability", "spvDerivativeControl",
        "-capability", "spvImageQuery",
        "-capability", "spvImageGatherExtended",
        "-capability", "spvSparseResidency",
        "-capability", "spvMinLod",
        "-capability", "spvFragmentFullyCoveredEXT",
    ]
    spvasm_by_entry = {}
    for stage, entry in (
        ("amplification", "Wave3BMeshPrimPipe_amplification"),
        ("mesh", "Wave3BMeshPrimPipe_mesh"),
        ("fragment", "Wave3BMeshPrimPipe_fragment"),
        ("mesh", "Wave3BImplicitPrimPipe_mesh"),
        ("fragment", "Wave3BImplicitPrimPipe_fragment"),
    ):
        spv_out = shaders_out / f"{entry}.spv"
        spvasm_out = shaders_out / f"{entry}.spvasm"
        for target, out_file in (("spirv", spv_out), ("spirv-asm", spvasm_out)):
            compile_slang_spirv(compiler, slangi, stage, entry, out_path=out_file, target=target, emit_directly=True, profile='spirv_1_5', extra_args=['-warnings-as-errors', 'all', *slangc_caps], cwd=shaders_out, validate=False)
        spvasm_by_entry[entry] = spvasm_out.read_text(encoding="utf-8", errors="replace")
        validate_spirv(spv_out, compiler=compiler, label=f"{entry} ({stage})", extra_context=spvasm_by_entry[entry])

    def assert_spv_contains(entry_name: str, snippets: tuple[str, ...]) -> None:
        asm = spvasm_by_entry[entry_name]
        for s in snippets:
            if s not in asm:
                raise AssertionError(f"Expected {s!r} in SPIR-V asm for {entry_name}:\n{asm}")

    def extract_spv_id(asm: str, op_name_quoted: str) -> str:
        prefix = 'OpName %'
        for line in asm.splitlines():
            if prefix in line and op_name_quoted in line:
                parts = line.strip().split()
                if len(parts) >= 3 and parts[2] == op_name_quoted:
                    return parts[1]
        raise AssertionError(f"Could not find OpName {op_name_quoted} in SPIR-V asm:\n{asm}")

    for mesh_entry, frag_entry in (
        ("Wave3BMeshPrimPipe_mesh", "Wave3BMeshPrimPipe_fragment"),
        ("Wave3BImplicitPrimPipe_mesh", "Wave3BImplicitPrimPipe_fragment"),
    ):
        assert_spv_contains(mesh_entry, ('OpCapability MeshShadingEXT', 'OpExtension "SPV_EXT_mesh_shader"'))
        assert_spv_contains(frag_entry, ('OpCapability MeshShadingEXT', 'OpExtension "SPV_EXT_mesh_shader"'))

        mesh_asm = spvasm_by_entry[mesh_entry]
        m_uv = extract_spv_id(mesh_asm, '"verts.uv"')
        m_mat = extract_spv_id(mesh_asm, '"prims.matId"')
        m_tint = extract_spv_id(mesh_asm, '"prims.tint"')
        assert_spv_contains(mesh_entry, (
            f"OpDecorate {m_uv} Location 0",
            f"OpDecorate {m_mat} Location 1",
            f"OpDecorate {m_mat} PerPrimitiveEXT",
            f"OpDecorate {m_tint} Location 2",
            f"OpDecorate {m_tint} PerPrimitiveEXT",
        ))

        frag_asm = spvasm_by_entry[frag_entry]
        f_uv = extract_spv_id(frag_asm, '"v.uv"')
        f_mat = extract_spv_id(frag_asm, '"p.matId"')
        f_tint = extract_spv_id(frag_asm, '"p.tint"')
        assert_spv_contains(frag_entry, (
            f"OpDecorate {f_uv} Location 0",
            f"OpDecorate {f_mat} Location 1",
            f"OpDecorate {f_mat} Flat",
            f"OpDecorate {f_mat} PerPrimitiveEXT",
            f"OpDecorate {f_tint} Location 2",
            f"OpDecorate {f_tint} PerPrimitiveEXT",
            "OpDecorate %gl_PrimitiveID BuiltIn PrimitiveId",
        ))
        if "OpDecorate %gl_PrimitiveID PerPrimitiveEXT" in frag_asm:
            raise AssertionError(f"Unexpected PerPrimitiveEXT on fragment BuiltIn %gl_PrimitiveID in {frag_entry}:\n{frag_asm}")

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w3b_driver.cpp"
        driver_exe = out_dir / "w3b_driver"
        driver_cpp.write_text(
            '#include "impl/w3b/mesh_wave3b.adhd.h"\n'
            '#include "mock_w3b_rhi.h"\n'
            "#include <cassert>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::Wave3B;\n"
            "    MockW3BCmd cmd;\n"
            "    Wave3BMeshUniforms u{};\n"
            "    u.scale = 3.0f;\n"
            "    DispatchW3B(cmd, u);\n"
            "    assert(cmd.meshCount == 1u);\n"
            "    assert(cmd.lastGx == 4u && cmd.lastGy == 2u && cmd.lastGz == 1u);\n"
            '    assert(cmd.boundAmp == ::Name("impl/w3b/mesh_wave3b/Wave3BMeshPrimPipe_amplification"));\n'
            '    assert(cmd.boundMesh == ::Name("impl/w3b/mesh_wave3b/Wave3BMeshPrimPipe_mesh"));\n'
            '    assert(cmd.boundFrag == ::Name("impl/w3b/mesh_wave3b/Wave3BMeshPrimPipe_fragment"));\n'
            "    assert(cmd.lastPushSize == static_cast<::u32>(sizeof(Wave3BMeshUniforms)));\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, shaders_out / 'mesh_wave3b.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')


def run_tessellation_and_geometry_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    tessellation_root = root / "wave3c_tess_geom"
    src_root = tessellation_root / "src" / "impl" / "w3c"
    out_dir = tessellation_root / "out"
    shaders_out = out_dir / "impl" / "w3c"
    src_root.mkdir(parents=True)
    shaders_out.mkdir(parents=True)

    mock_h = out_dir / "mock_w3c_rhi.h"
    mock_h.write_text(
        "#pragma once\n"
        "#include <global/name.h>\n"
        "#include <global/gpu_span.h>\n"
        "#include <cstdint>\n"
        "#include <array>\n"
        + MOCK_RENDER_STATE_CPP +
        "struct MockW3CPipelineDesc{\n"
        "    enum class PrimType : ::u32 { TriangleList, PatchList };\n"
        "    PrimType primType = PrimType::TriangleList;\n"
        "    ::u32 patchControlPoints = 0u;\n"
        "    MockRenderState renderState{};\n"
        "};\n"
        "struct MockW3CCmd final{\n"
        "    ::Name boundVs, boundHs, boundDs, boundGs, boundFs;\n"
        "    ::u64 boundKey = 0u;\n"
        "    ::u32 drawCount = 0u;\n"
        "    ::u32 lastVc = 0u, lastIc = 0u;\n"
        "    ::u32 lastPushSize = 0u;\n"
        "    void bindGraphicsPipeline(const ::Name vs, const ::Name hs, const ::Name ds, const ::Name gs, const ::Name fs, const ::StringView, const ::u64 sk){\n"
        "        boundVs = vs; boundHs = hs; boundDs = ds; boundGs = gs; boundFs = fs; boundKey = sk;\n"
        "    }\n"
        "    template<typename P>\n"
        "    void bindDeclaredGraphicsPipeline(const ::StringView v){\n"
        "        ::Name hs, ds, gs, fs;\n"
        "        if constexpr (P::s_HasHullStage) hs = P::s_HullShaderAssetId;\n"
        "        if constexpr (P::s_HasDomainStage) ds = P::s_DomainShaderAssetId;\n"
        "        if constexpr (P::s_HasGeometryStage) gs = P::s_GeometryShaderAssetId;\n"
        "        if constexpr (P::s_HasFragmentStage) fs = P::s_FragmentShaderAssetId;\n"
        "        bindGraphicsPipeline(P::s_VertexShaderAssetId, hs, ds, gs, fs, v, P::s_StateKey);\n"
        "    }\n"
        "    ::b8 lastBindSucceeded()const{ return true; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){ lastPushSize = static_cast<::u32>(sizeof(P)); }\n"
        "    void draw(const ::u32 vc, const ::u32 ic, const ::u32, const ::u32){\n"
        "        ++drawCount; lastVc = vc; lastIc = ic;\n"
        "    }\n"
        "};\n",
        encoding="utf-8",
    )

    tess_adhd = src_root / "tess_geom_wave3c.adhd"
    tess_adhd.write_text(
        "class W3CVertIn{\r\n"
        "    [semantic(\"POSITION\")] public f32x4 pos = f32x4(0.0f);\r\n"
        "    [semantic(\"TEXCOORD0\")] public f32x2u uv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "class W3CVSOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 pos = f32x4(0.0f);\r\n"
        "    public f32x2u uv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "class W3CHSOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 pos = f32x4(0.0f);\r\n"
        "    public f32x2u uv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "class W3CPatchConstTri{\r\n"
        "    [semantic(\"SV_TessFactor\")] public Array<f32, 3> edges;\r\n"
        "    [semantic(\"SV_InsideTessFactor\")] public f32 inside = 1.0f;\r\n"
        "    public f32 weight = 1.0f;\r\n"
        "}\r\n"
        "class W3CPatchConstQuad{\r\n"
        "    [semantic(\"SV_TessFactor\")] public Array<f32, 4> edges;\r\n"
        "    [semantic(\"SV_InsideTessFactor\")] public Array<f32, 2> inside;\r\n"
        "}\r\n"
        "class W3CDSOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 pos = f32x4(0.0f);\r\n"
        "    public f32x2u uv = f32x2u(0.0f);\r\n"
        "    public f32 weight = 1.0f;\r\n"
        "}\r\n"
        "class W3CGSOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 pos = f32x4(0.0f);\r\n"
        "    public f32x2u uv = f32x2u(0.0f);\r\n"
        "    public f32 weight = 1.0f;\r\n"
        "}\r\n"
        "class W3CTriTessGeomPipe{\r\n"
        "    public W3CVSOut vertex(const W3CVertIn vin, const f32 tessLevel){\r\n"
        "        W3CVSOut o;\r\n"
        "        o.pos = vin.pos;\r\n"
        "        o.uv = f32x2u(vin.uv.x * tessLevel, vin.uv.y * tessLevel);\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    private W3CPatchConstTri patchConst(const InputPatch<W3CVSOut, 3> patch, [semantic(\"SV_PrimitiveID\")] const u32 primId, const f32 tessLevel){\r\n"
        "        W3CPatchConstTri pc;\r\n"
        "        const f32 lv = Max(1.0f, tessLevel + cast<f32>(primId & 1u) * 0.01f);\r\n"
        "        pc.edges[0u] = lv; pc.edges[1u] = lv; pc.edges[2u] = lv;\r\n"
        "        pc.inside = lv;\r\n"
        "        pc.weight = patch[0u].uv.x;\r\n"
        "        return pc;\r\n"
        "    }\r\n"
        "    [partitioning(\"fractional_odd\"), outputtopology(\"triangle_cw\"), maxtessfactor(16.0f)]\r\n"
        "    public W3CHSOut hull(const InputPatch<W3CVSOut, 3> patch, [semantic(\"SV_OutputControlPointID\")] const u32 cpId){\r\n"
        "        W3CHSOut o;\r\n"
        "        o.pos = patch[cpId].pos;\r\n"
        "        o.uv = patch[cpId].uv;\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    public W3CDSOut domain(const W3CPatchConstTri pc, [semantic(\"SV_DomainLocation\")] const f32x3u bary, const OutputPatch<W3CHSOut, 3> patch){\r\n"
        "        W3CDSOut o;\r\n"
        "        o.pos = f32x4(VectorSingle(patch[0u].pos) * bary.x + VectorSingle(patch[1u].pos) * bary.y + VectorSingle(patch[2u].pos) * bary.z);\r\n"
        "        o.uv = f32x2u(patch[0u].uv.x * bary.x + patch[1u].uv.x * bary.y + patch[2u].uv.x * bary.z, patch[0u].uv.y * bary.x + patch[1u].uv.y * bary.y + patch[2u].uv.y * bary.z);\r\n"
        "        o.weight = pc.weight;\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    [maxvertexcount(3), instance(2)]\r\n"
        "    public void geometry(const Array<W3CDSOut, 3> verts, mut TriangleStream<W3CGSOut> stream, [semantic(\"SV_GSInstanceID\")] const u32 instId, const f32 tessLevel){\r\n"
        "        for(u32 i = 0u; i < 3u; ++i){\r\n"
        "            W3CGSOut o;\r\n"
        "            o.pos = f32x4(VectorSingle(verts[i].pos) + VectorSingle(0.0f, cast<f32>(instId) * tessLevel * 0.01f, 0.0f, 0.0f));\r\n"
        "            o.uv = verts[i].uv;\r\n"
        "            o.weight = verts[i].weight;\r\n"
        "            stream.Append(o);\r\n"
        "        }\r\n"
        "        stream.RestartStrip();\r\n"
        "    }\r\n"
        "    public f32x4 fragment(const W3CGSOut fin){\r\n"
        "        return f32x4(fin.uv.x, fin.uv.y, fin.weight, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n"
        "class W3CQuadTessPipe{\r\n"
        "    public W3CVSOut vertex(const W3CVertIn vin){ W3CVSOut o; o.pos = vin.pos; o.uv = vin.uv; return o; }\r\n"
        "    private W3CPatchConstQuad quadPc(const InputPatch<W3CVSOut, 4> patch){\r\n"
        "        W3CPatchConstQuad pc;\r\n"
        "        pc.edges[0u] = 2.0f; pc.edges[1u] = 2.0f; pc.edges[2u] = 2.0f; pc.edges[3u] = 2.0f;\r\n"
        "        pc.inside[0u] = 2.0f; pc.inside[1u] = 2.0f;\r\n"
        "        return pc;\r\n"
        "    }\r\n"
        "    [partitioning(\"fractional_even\"), outputtopology(\"triangle_ccw\")]\r\n"
        "    public W3CHSOut hull(const InputPatch<W3CVSOut, 4> patch, [semantic(\"SV_OutputControlPointID\")] const u32 cpId){\r\n"
        "        W3CHSOut o; o.pos = patch[cpId].pos; o.uv = patch[cpId].uv; return o;\r\n"
        "    }\r\n"
        "    public W3CDSOut domain(const W3CPatchConstQuad pc, [semantic(\"SV_DomainLocation\")] const f32x2u uv, const OutputPatch<W3CHSOut, 4> patch){\r\n"
        "        const VectorSingle top = Lerp(VectorSingle(patch[0u].pos), VectorSingle(patch[1u].pos), uv.x);\r\n"
        "        const VectorSingle bot = Lerp(VectorSingle(patch[3u].pos), VectorSingle(patch[2u].pos), uv.x);\r\n"
        "        W3CDSOut o; o.pos = f32x4(Lerp(top, bot, uv.y)); o.uv = f32x2u(uv.x, uv.y); o.weight = pc.edges[0u] + pc.inside[0u]; return o;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(const W3CDSOut fin){ return f32x4(fin.uv.x, fin.uv.y, fin.weight, 1.0f); }\r\n"
        "}\r\n"
        "class W3CLineGeomPipe{\r\n"
        "    public W3CDSOut vertex(const W3CVertIn vin){ W3CDSOut o; o.pos = vin.pos; o.uv = vin.uv; o.weight = 1.0f; return o; }\r\n"
        "    [maxvertexcount(2)]\r\n"
        "    public void geometry(const Array<W3CDSOut, 2> seg, mut LineStream<W3CGSOut> stream){\r\n"
        "        for(u32 i = 0u; i < 2u; ++i){\r\n"
        "            W3CGSOut o; o.pos = seg[i].pos; o.uv = seg[i].uv; o.weight = seg[i].weight; stream.Append(o);\r\n"
        "        }\r\n"
        "        stream.RestartStrip();\r\n"
        "    }\r\n"
        "}\r\n"
        "[cpp_header(\"mock_w3c_rhi.h\"), cpp_name(\"::MockW3CCmd\")]\r\n"
        "extern class MockW3CCmd{\r\n"
        "    void bindGraphicsPipeline(const Name vs, const Name hs, const Name ds, const Name gs, const Name fs, const StringView v, const u64 sk);\r\n"
        "    void declareKernelResources<B>(const B b);\r\n"
        "    void setPushConstants<P>(const P p);\r\n"
        "    void draw(const u32 vc, const u32 ic, const u32 fv, const u32 fi);\r\n"
        "}\r\n"
        "void DrawW3C(mut MockW3CCmd cmd, const f32 tessLevel){\r\n"
        "    GpuDraw(cmd, W3CTriTessGeomPipe, 3u, 1u, 0u, 0u, tessLevel);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    comp_res = run_adhd_compiler(
        compiler,
        ['--input', str(tess_adhd), '--output', str(shaders_out), '--namespace', 'NWB::Impl::Wave3C', '-I', str(tessellation_root / 'src'), '--cpp-include-dir', str(out_dir), '--cpp-include-dir', str(REPO_ROOT)],
        cwd=tessellation_root
    )
    if comp_res.returncode != 0:
        raise AssertionError(f"wave3c compile failed:\n{comp_res.stdout}\n{comp_res.stderr}")

    slangi = shaders_out / "tess_geom_wave3c.adhd.slangi"
    slangc_caps = [
        "-capability", "SPV_KHR_non_semantic_info",
        "-capability", "SPV_GOOGLE_user_type",
        "-capability", "spvDerivativeControl",
        "-capability", "spvImageQuery",
        "-capability", "spvImageGatherExtended",
        "-capability", "spvSparseResidency",
        "-capability", "spvMinLod",
        "-capability", "spvFragmentFullyCoveredEXT",
    ]
    spvasm_by_entry = {}
    for stage, entry in (
        ("vertex", "W3CTriTessGeomPipe_vertex"),
        ("hull", "W3CTriTessGeomPipe_hull"),
        ("domain", "W3CTriTessGeomPipe_domain"),
        ("geometry", "W3CTriTessGeomPipe_geometry"),
        ("fragment", "W3CTriTessGeomPipe_fragment"),
        ("vertex", "W3CQuadTessPipe_vertex"),
        ("hull", "W3CQuadTessPipe_hull"),
        ("domain", "W3CQuadTessPipe_domain"),
        ("fragment", "W3CQuadTessPipe_fragment"),
        ("vertex", "W3CLineGeomPipe_vertex"),
        ("geometry", "W3CLineGeomPipe_geometry"),
    ):
        spv_out = shaders_out / f"{entry}.spv"
        spvasm_out = shaders_out / f"{entry}.spvasm"
        for target, out_file in (("spirv", spv_out), ("spirv-asm", spvasm_out)):
            compile_slang_spirv(compiler, slangi, stage, entry, out_path=out_file, target=target, emit_directly=True, profile='spirv_1_5', extra_args=['-warnings-as-errors', 'all', *slangc_caps], cwd=shaders_out, validate=False)
        spvasm_by_entry[entry] = spvasm_out.read_text(encoding="utf-8", errors="replace")
        validate_spirv(spv_out, compiler=compiler, label=f"{entry} ({stage})", extra_context=spvasm_by_entry[entry])

    for hull_entry in ("W3CTriTessGeomPipe_hull", "W3CQuadTessPipe_hull"):
        asm = spvasm_by_entry[hull_entry]
        if "OpCapability Tessellation" not in asm or "BuiltIn TessLevelOuter" not in asm or "BuiltIn TessLevelInner" not in asm:
            raise AssertionError(f"Missing tessellation capabilities/builtins in {hull_entry}:\n{asm}")
    for dom_entry in ("W3CTriTessGeomPipe_domain", "W3CQuadTessPipe_domain"):
        asm = spvasm_by_entry[dom_entry]
        if "OpCapability Tessellation" not in asm:
            raise AssertionError(f"Missing Tessellation capability in {dom_entry}:\n{asm}")
    tri_hull_asm = spvasm_by_entry["W3CTriTessGeomPipe_hull"]
    if "BuiltIn PrimitiveId" not in tri_hull_asm:
        raise AssertionError(f"Expected PrimitiveId builtin in W3CTriTessGeomPipe_hull:\n{tri_hull_asm}")
    tri_geom_asm = spvasm_by_entry["W3CTriTessGeomPipe_geometry"]
    for snippet in ("OpCapability Geometry", "OutputVertices 3", "Invocations 2"):
        if snippet not in tri_geom_asm:
            raise AssertionError(f"Expected {snippet!r} in W3CTriTessGeomPipe_geometry:\n{tri_geom_asm}")
    line_geom_asm = spvasm_by_entry["W3CLineGeomPipe_geometry"]
    for snippet in ("OpCapability Geometry", "InputLines", "OutputLineStrip", "OutputVertices 2"):
        if snippet not in line_geom_asm:
            raise AssertionError(f"Expected {snippet!r} in W3CLineGeomPipe_geometry:\n{line_geom_asm}")

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w3c_driver.cpp"
        driver_exe = out_dir / "w3c_driver"
        driver_cpp.write_text(
            '#include "impl/w3c/tess_geom_wave3c.adhd.h"\n'
            '#include "mock_w3c_rhi.h"\n'
            "#include <cassert>\n"
            "#include <string_view>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::Wave3C;\n"
            "    static_assert(W3CTriTessGeomPipe::s_HasHullStage);\n"
            "    static_assert(W3CTriTessGeomPipe::s_HasDomainStage);\n"
            "    static_assert(W3CTriTessGeomPipe::s_HasGeometryStage);\n"
            "    static_assert(W3CTriTessGeomPipe::s_PatchControlPoints == 3u);\n"
            '    assert(::std::string_view(W3CTriTessGeomPipe::s_PrimitiveTypeName) == "PatchList");\n'
            "    static_assert(W3CQuadTessPipe::s_HasHullStage);\n"
            "    static_assert(W3CQuadTessPipe::s_HasDomainStage);\n"
            "    static_assert(!W3CQuadTessPipe::s_HasGeometryStage);\n"
            "    static_assert(W3CQuadTessPipe::s_PatchControlPoints == 4u);\n"
            "    auto pipeDesc = W3CTriTessGeomPipe::BuildPipelineDesc<MockW3CPipelineDesc>();\n"
            "    assert(pipeDesc.primType == MockW3CPipelineDesc::PrimType::PatchList);\n"
            "    assert(pipeDesc.patchControlPoints == 3u);\n"
            "    MockW3CCmd cmd;\n"
            "    DrawW3C(cmd, 4.0f);\n"
            "    assert(cmd.drawCount == 1u);\n"
            "    assert(cmd.lastVc == 3u && cmd.lastIc == 1u);\n"
            '    assert(cmd.boundVs == ::Name("impl/w3c/tess_geom_wave3c/W3CTriTessGeomPipe_vertex"));\n'
            '    assert(cmd.boundHs == ::Name("impl/w3c/tess_geom_wave3c/W3CTriTessGeomPipe_hull"));\n'
            '    assert(cmd.boundDs == ::Name("impl/w3c/tess_geom_wave3c/W3CTriTessGeomPipe_domain"));\n'
            '    assert(cmd.boundGs == ::Name("impl/w3c/tess_geom_wave3c/W3CTriTessGeomPipe_geometry"));\n'
            '    assert(cmd.boundFs == ::Name("impl/w3c/tess_geom_wave3c/W3CTriTessGeomPipe_fragment"));\n'
            "    assert(cmd.lastPushSize == 4u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, shaders_out / 'tess_geom_wave3c.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')

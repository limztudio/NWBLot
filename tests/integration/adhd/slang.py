import pathlib
import re

from .toolchain import compile_and_run_cxx, compile_slang_spirv, resolve_cxx_compiler, run_adhd_compiler, run_subprocess_captured


def run_slang_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    slang_src = root / "slang_src"
    slang_out = root / "slang_out"
    slang_src.mkdir()
    slang_out.mkdir()

    common_adhd = slang_src / "shared_types.adhd"
    common_adhd.write_text(
        "enum<u32> KernelMode{\n"
        "    Fast = 0u,\n"
        "    Accurate = 1u,\n"
        "}\n"
        "flag<u32> KernelFlags{\n"
        "    None = 0u,\n"
        "    NormalizeInput,\n"
        "    ClampOutput,\n"
        "}\n"
        "interface IScaler{\n"
        "    f32 evaluate(const f32 x)const;\n"
        "    void setBias(const f32 b);\n"
        "}\n"
        "class LinearScaler : IScaler{\n"
        "    public u8 tag = 7u;\n"
        "    public f32 scale;\n"
        "    public f32 bias = 0.25f;\n"
        "    public LinearScaler(const f32 s){\n"
        "        this.scale = s;\n"
        "    }\n"
        "    public f32 evaluate(const f32 x)const override{\n"
        "        return Clamp(x * this.scale + this.bias, 0.0f, f32.max);\n"
        "    }\n"
        "    public void setBias(const f32 b)override{\n"
        "        this.bias = b;\n"
        "    }\n"
        "}\n"
        "class BodyState{\n"
        "    public f32x3u position = f32x3u(0.0f, 0.0f, 0.0f);\n"
        "    public f32x3u velocity = f32x3u(0.0f, 0.0f, 0.0f);\n"
        "    public f32 mass = 1.0f;\n"
        "}\n",
        encoding="utf-8",
    )

    kernel_adhd = slang_src / "shared_kernel.adhd"
    kernel_adhd.write_text(
        '#include "shared_types.adhd"\n'
        "const f32 kMix = 0.5f;\n"
        "class CpuOnlyStats{\n"
        "    public u32 iterations = 0u;\n"
        "}\n"
        "class MockCmdList{\n"
        "    public u32 pushCalls = 0u;\n"
        "    public u32 dispatchCalls = 0u;\n"
        "    public u32 lastGroupX = 0u;\n"
        "    public u32 lastCountX = 0u;\n"
        "    public void bindKernel(const Name shaderAssetId, const StringView variantName, const u32 requiredWaveSize){\n"
        "    }\n"
        "    public b8 lastBindSucceeded()const{ return true; }\n"
        "    public b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    public void declareKernelResources<BindingsT>(const BindingsT bindings){\n"
        "    }\n"
        "    public void setPushConstants<ParamsT>(const ParamsT p){\n"
        "        this.pushCalls = this.pushCalls + 1u;\n"
        "    }\n"
        "    public void dispatch(const u32 gx, const u32 gy, const u32 gz){\n"
        "        this.dispatchCalls = this.dispatchCalls + 1u;\n"
        "        this.lastGroupX = gx;\n"
        "        this.lastCountX = gy * gz;\n"
        "    }\n"
        "}\n"
        "f32 RunSharedStep<T : IScaler>(mut T scaler, const f32x3u v, const KernelMode mode, const KernelFlags flags){\n"
        "    scaler.setBias(0.5f);\n"
        "    const VectorSingle vec = VectorSingle(v, 1.0f);\n"
        "    const f32 lenSq = LengthSq(vec.xyz);\n"
        "    Array<f32, 2> weights = Array<f32, 2>(0.25f, 0.75f);\n"
        "    f32 wSum = 0.0f;\n"
        "    for(const f32 w : weights){\n"
        "        wSum = wSum + w;\n"
        "    }\n"
        "    Optional<f32> maybe;\n"
        "    if((flags & KernelFlags::ClampOutput) != KernelFlags::None){\n"
        "        maybe = Optional<f32>(scaler.evaluate(lenSq + wSum));\n"
        "    }\n"
        "    f32 outVal = Lerp(kMix, scaler.evaluate(wSum), 0.5f);\n"
        "    if(maybe.has_value()){\n"
        "        outVal = maybe.value();\n"
        "    }\n"
        "    const u32 bits = bit_cast<u32>(outVal);\n"
        "    outVal = bit_cast<f32>(bits);\n"
        "    switch(mode){\n"
        "    case KernelMode::Fast:{\n"
        "        return outVal;\n"
        "    }\n"
        "    default:{\n"
        "        return Sqrt(Max(outVal, 0.0f));\n"
        "    }\n"
        "    }\n"
        "}\n"
        "[gpu_kernel(64)]\n"
        "void StepBodies(mut GpuSpan<BodyState> bodies, const VectorSingle gravity, const f32 dt, const b8 active){\n"
        "    const u32 i = GpuIndex();\n"
        "    if(!active){\n"
        "        return;\n"
        "    }\n"
        "    LinearScaler scaler = LinearScaler(2.0f);\n"
        "    const f32 scale = RunSharedStep(scaler, bodies[i].position, KernelMode::Accurate, KernelFlags::ClampOutput);\n"
        "    const VectorSingle vel = VectorSingle(bodies[i].velocity, 0.0f) + gravity * (dt * scale);\n"
        "    const VectorSingle pos = VectorSingle(bodies[i].position, 0.0f) + vel * dt;\n"
        "    bodies[i].velocity = vel.xyz;\n"
        "    bodies[i].position = pos.xyz;\n"
        "}\n"
        "class PipeVertIn{\n"
        "    public f32x3u pos;\n"
        "}\n"
        "class PipeVertOut{\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\n"
        "    public f32x3u color = f32x3u(0.0f);\n"
        "}\n"
        "[gpu_pipeline]\n"
        "class SimpleShader{\n"
        "    private f32x4 tintColor(const f32x3u c, const VectorSingle tint)const{\n"
        "        return f32x4(VectorSingle(c, 1.0f) * tint);\n"
        "    }\n"
        "    public PipeVertOut vertex(const PipeVertIn v, const MatrixSingle mvp){\n"
        "        PipeVertOut o;\n"
        "        o.svPos = Mul(mvp, VectorSingle(v.pos, 1.0f));\n"
        "        o.color = v.pos;\n"
        "        return o;\n"
        "    }\n"
        "    public f32x4 fragment(const PipeVertOut v, const VectorSingle tint){\n"
        "        return this.tintColor(v.color, tint);\n"
        "    }\n"
        "}\n"
        "void LaunchSimulation(mut MockCmdList cmd, mut GpuSpan<BodyState> bodies, const VectorSingle gravity, const f32 dt){\n"
        "    CpuOnlyStats stats;\n"
        "    stats.iterations = 1u;\n"
        "    GpuDispatch(cmd, StepBodies, bodies.size(), bodies, gravity, dt, true);\n"
        "    gpu_for(cmd, u32 i = 0u; i < bodies.size(); ++i){\n"
        "        bodies[i].mass = bodies[i].mass * dt;\n"
        "    }\n"
        "}\n",
        encoding="utf-8",
    )

    rejected_target_cmd = [
        str(compiler),
        "--input",
        str(common_adhd),
        "--output",
        str(slang_out),
        "--target",
        "slang",
    ]
    rejected_target_res = run_subprocess_captured(rejected_target_cmd, cwd=root)
    if rejected_target_res.returncode == 0:
        raise AssertionError("removed '--target' option unexpectedly succeeded")

    ns_map = root / "slang_namespaces.txt"
    ns_map.write_text(
        f"{common_adhd.resolve()}\tNWB::ShaderShared\n"
        f"{kernel_adhd.resolve()}\tNWB::ShaderShared\n",
        encoding="utf-8",
    )

    pure_cpu_dep = root / "pure_cpu.d"
    pure_cpu_res = run_adhd_compiler(compiler, ['--input', str(common_adhd), '--output', str(slang_out), '--include-dir', str(slang_src), '--namespace', 'NWB::ShaderShared', '--namespace-map', str(ns_map), '--depfile', str(pure_cpu_dep)], cwd=root)
    if pure_cpu_res.returncode != 0:
        raise AssertionError(f"pure CPU compile of shared_types.adhd failed:\n{pure_cpu_res.stdout}\n{pure_cpu_res.stderr}")
    if not (slang_out / "shared_types.adhd.h").is_file() or not (slang_out / "shared_types.adhd.cpp").is_file():
        raise AssertionError("shared_types.adhd missing C++ outputs")
    if (slang_out / "shared_types.adhd.slangi").exists():
        raise AssertionError("pure CPU shared_types.adhd unexpectedly emitted .adhd.slangi")
    if ".adhd.slangi" in pure_cpu_dep.read_text(encoding="utf-8"):
        raise AssertionError("pure CPU depfile unexpectedly tracked .adhd.slangi")

    mixed_dep = root / "mixed_gpu.d"
    mixed_res = run_adhd_compiler(compiler, ['--input', str(kernel_adhd), '--output', str(slang_out), '--include-dir', str(slang_src), '--namespace', 'NWB::ShaderShared', '--namespace-map', str(ns_map), '--depfile', str(mixed_dep)], cwd=root)
    if mixed_res.returncode != 0:
        raise AssertionError(f"unified compile of shared_kernel.adhd failed:\n{mixed_res.stdout}\n{mixed_res.stderr}")

    for suffix in (".adhd.h", ".adhd.cpp", ".adhd.slangi"):
        if not (slang_out / f"shared_kernel{suffix}").is_file():
            raise AssertionError(f"missing expected output shared_kernel{suffix}")

    dep_text = mixed_dep.read_text(encoding="utf-8")
    if "shared_kernel.adhd.slangi" not in dep_text or "shared_types.adhd" not in dep_text:
        raise AssertionError(f"depfile did not list .adhd.slangi or included .adhd:\n{dep_text}")

    kernel_slangi = slang_out / "shared_kernel.adhd.slangi"
    kernel_slangi_text = kernel_slangi.read_text(encoding="utf-8")
    if any(line.lstrip().startswith("#include") and '.adhd.slangi"' in line for line in kernel_slangi_text.splitlines()):
        raise AssertionError(f"self-contained .adhd.slangi still contains nested #include:\n{kernel_slangi_text}")
    if "CpuOnlyStats" in kernel_slangi_text or "void LaunchSimulation" in kernel_slangi_text:
        raise AssertionError(f"CPU-only declarations leaked into .adhd.slangi:\n{kernel_slangi_text}")
    if "struct BodyState" not in kernel_slangi_text or "struct LinearScaler" not in kernel_slangi_text:
        raise AssertionError(f"imported GPU-reachable types missing from self-contained .adhd.slangi:\n{kernel_slangi_text}")

    gpu_for_match = re.search(r"void\s+(GpuFor_\w+)\(", kernel_slangi_text)
    if not gpu_for_match:
        raise AssertionError(f"synthesized gpu_for kernel missing from .adhd.slangi:\n{kernel_slangi_text}")
    gpu_for_entry = gpu_for_match.group(1)

    for stage_name, entry_name in (
        ("compute", "StepBodies"),
        ("compute", gpu_for_entry),
        ("vertex", "SimpleShader_vertex"),
        ("fragment", "SimpleShader_fragment"),
    ):
        spv_out = slang_out / f"{entry_name}.spv"
        compile_slang_spirv(compiler, kernel_slangi, stage_name, entry_name, out_path=spv_out, cwd=slang_out, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = slang_out / "host_dispatch_driver.cpp"
        driver_exe = slang_out / "host_dispatch_driver"
        driver_cpp.write_text(
            '#include "shared_kernel.adhd.h"\n'
            "#include <cassert>\n"
            "#include <cstring>\n\n"
            "struct CaptureCmd final{\n"
            "    NWB::ShaderShared::StepBodiesGpuKernel::Params stepParams{};\n"
            "    NWB::ShaderShared::SimpleShader::Params pipeParams{};\n"
            "    u32 pushCount = 0u;\n"
            "    u32 dispatchCount = 0u;\n"
            "    u32 lastGroupX = 0u;\n"
            "    u32 lastGroupY = 0u;\n"
            "    u32 lastGroupZ = 0u;\n"
            "    void bindKernel(const ::Name&, ::AStringView, const ::u32){\n"
            "    }\n"
            "    ::b8 lastBindSucceeded()const{ return true; }\n"
            "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
            "    template<usize N>\n"
            "    void declareKernelResources(const ::GpuResourceBindings<N>&){\n"
            "    }\n"
            "    void setPushConstants(const NWB::ShaderShared::StepBodiesGpuKernel::Params& p){\n"
            "        this->stepParams = p;\n"
            "        this->pushCount += 1u;\n"
            "    }\n"
            "    void setPushConstants(const NWB::ShaderShared::SimpleShader::Params& p){\n"
            "        this->pipeParams = p;\n"
            "        this->pushCount += 1u;\n"
            "    }\n"
            "    template<typename ParamsT>\n"
            "    void setPushConstants(const ParamsT&){\n"
            "        this->pushCount += 1u;\n"
            "    }\n"
            "    void dispatch(u32 gx, u32 gy, u32 gz){\n"
            "        this->dispatchCount += 1u;\n"
            "        this->lastGroupX = gx;\n"
            "        this->lastGroupY = gy;\n"
            "        this->lastGroupZ = gz;\n"
            "    }\n"
            "};\n\n"
            "int main(){\n"
            "    ::GpuSpan<NWB::ShaderShared::BodyState> bodies{};\n"
            "    bodies.slot = 7u;\n"
            "    bodies.count = 130u;\n"
            "    bodies.byteOffset = 64u;\n"
            "    CaptureCmd cap;\n"
            "    NWB::ShaderShared::StepBodiesGpuKernel::Dispatch(\n"
            "        cap, bodies.size(), bodies, ::VectorSet(0.0f, -9.8f, 0.0f, 0.0f), 0.25f, true\n"
            "    );\n"
            "    assert(cap.pushCount == 1u);\n"
            "    assert(cap.dispatchCount == 1u);\n"
            "    assert(cap.lastGroupX == 3u && cap.lastGroupY == 1u && cap.lastGroupZ == 1u);\n"
            "    assert(cap.stepParams.__adhd_count_x == 130u);\n"
            "    assert(cap.stepParams.bodies_slot == 7u && cap.stepParams.bodies_count == 130u && cap.stepParams.bodies_byteOffset == 64u);\n"
            "    assert(cap.stepParams.active == 1u);\n"
            "    assert(cap.stepParams.dt == 0.25f);\n"
            "    assert(std::strcmp(NWB::ShaderShared::SimpleShader::s_VertexEntryName, \"SimpleShader_vertex\") == 0);\n"
            "    assert(std::strcmp(NWB::ShaderShared::SimpleShader::s_FragmentEntryName, \"SimpleShader_fragment\") == 0);\n"
            "    NWB::ShaderShared::SimpleShader::BindPushConstants(cap, ::MatrixIdentity(), ::VectorSet(1.0f, 2.0f, 3.0f, 4.0f));\n"
            "    assert(cap.pushCount == 2u);\n"
            "    assert(cap.pipeParams.tint.x == 1.0f && cap.pipeParams.tint.w == 4.0f);\n"
            "    NWB::ShaderShared::MockCmdList mockCmd;\n"
            "    NWB::ShaderShared::LaunchSimulation(mockCmd, bodies, ::VectorSet(0.0f, -9.8f, 0.0f, 0.0f), 0.5f);\n"
            "    assert(mockCmd.pushCalls == 2u && mockCmd.dispatchCalls == 2u && mockCmd.lastGroupX == 3u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, slang_out / 'shared_types.adhd.cpp', slang_out / 'shared_kernel.adhd.cpp'], slang_out, driver_exe, run_cwd=slang_out, label='C++ harness')

    shader_cases = (
        (
            "compute_stage.adhd",
            "class PushData{ public f16 scale = 0.0h; public u32 count = 0u; }\n"
            "[groupshared] Array<u32, 8> s_Cache;\n"
            "[gpu_kernel(8, 1, 1)]\n"
            "void ComputeMain(const PushData g_Push, mut GpuSpan<u32> g_Out){\n"
            "    const u32x3u tid = GpuIndex3();\n"
            "    const u32 gidx = GpuGroupIndex();\n"
            "    f16 acc = 1.0h;\n"
            "    [unroll(2)]\n"
            "    for(u32 i = 0u; i < 2u; ++i){\n"
            "        acc = acc + g_Push.scale;\n"
            "    }\n"
            "    s_Cache[gidx] = cast<u32>(acc);\n"
            "    GroupMemoryBarrierWithGroupSync();\n"
            "    if(gidx < g_Push.count){\n"
            "        g_Out[tid.x] = s_Cache[gidx];\n"
            "    }\n"
            "}\n",
            (("compute", "ComputeMain", []),),
        ),
        (
            "graphics_stages.adhd",
            "class PushData{ public u32 texIdx = 0u; public f32 alphaCutoff = 0.5f; }\n"
            "class VsIn{ public f32x3u pos; public f32x2u uv; }\n"
            "class VsOut{ [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f); public f32x2u uv; }\n"
            "class GraphicsStagesPipe{\n"
            "    public VsOut vertex(const VsIn input){\n"
            "        VsOut vout;\n"
            "        vout.svPos = f32x4(input.pos.x, input.pos.y, input.pos.z, 1.0f);\n"
            "        vout.uv = input.uv;\n"
            "        return vout;\n"
            "    }\n"
            "    [earlydepthstencil]\n"
            "    public f32x4 fragment(const VsOut fin, const PushData g_Push, const Array<GpuTexture2D<f32x4>, 4> g_Textures, const GpuSampler g_Sampler){\n"
            "        const f32x4 color = g_Textures[NonUniformResourceIndex(g_Push.texIdx)].sample(g_Sampler, fin.uv);\n"
            "        [branch]\n"
            "        if(color.a < g_Push.alphaCutoff){\n"
            "            discard;\n"
            "        }\n"
            "        return color;\n"
            "    }\n"
            "}\n",
            (("vertex", "GraphicsStagesPipe_vertex", []), ("fragment", "GraphicsStagesPipe_fragment", [])),
        ),
        (
            "mesh_stage.adhd",
            "class MeshPayload{ public u32 baseVertex = 0u; }\n"
            "class MeshVertex{ [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f); public f16x4 color = f16x4(0.0h); }\n"
            "class MeshStagePipe{\n"
            "    [numthreads(1, 1, 1)]\n"
            "    public void mesh(out OutputVertices<MeshVertex, 3> verts, out OutputIndices<u32x3u, 1> tris, const MeshPayload p){\n"
            "        SetMeshOutputCounts(3u, 1u);\n"
            "        MeshVertex v;\n"
            "        v.svPos = f32x4(0.0f, 0.0f, 0.0f, 1.0f);\n"
            "        v.color = f16x4(1.0h, 0.5h, 0.25h, 1.0h);\n"
            "        [loop]\n"
            "        for(u32 i = 0u; i < 3u; ++i){\n"
            "            verts[i] = v;\n"
            "        }\n"
            "        tris[0] = u32x3u(p.baseVertex, p.baseVertex + 1u, p.baseVertex + 2u);\n"
            "    }\n"
            "}\n",
            (("mesh", "MeshStagePipe_mesh", ["-capability", "spirv_1_5"]),),
        ),
        (
            "rayquery_stage.adhd",
            "[gpu_kernel(1, 1, 1)]\n"
            "void RayQueryMain(const GpuAccelStruct g_Tlas, mut GpuRWRawBuffer g_Out){\n"
            "    const u32x3u tid = GpuIndex3();\n"
            "    RayDesc ray;\n"
            "    ray.Origin = f32x3u(0.0f, 0.0f, 0.0f);\n"
            "    ray.TMin = 0.001f;\n"
            "    ray.Direction = f32x3u(0.0f, 0.0f, 1.0f);\n"
            "    ray.TMax = 100.0f;\n"
            "    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;\n"
            "    q.TraceRayInline(g_Tlas.get(), RAY_FLAG_NONE, 255u, ray);\n"
            "    while(q.Proceed()){\n"
            "    }\n"
            "    if(q.CommittedStatus() == COMMITTED_TRIANGLE_HIT){\n"
            "        g_Out.storeU32(tid.x * 4u, 1u);\n"
            "    }\n"
            "}\n",
            (("compute", "RayQueryMain", ["-capability", "spirv_1_5+spvRayQueryKHR"]),),
        ),
    )

    stage_out = root / "shader_stage_out"
    stage_out.mkdir()
    for filename, source_text, invocations in shader_cases:
        adhd_file = slang_src / filename
        adhd_file.write_text(source_text, encoding="utf-8")

        compile_res = run_adhd_compiler(compiler, ['--input', str(adhd_file), '--output', str(stage_out), '--namespace', 'NWB::ShaderStage'], cwd=root)
        if compile_res.returncode != 0:
            raise AssertionError(f"unified compile failed for {filename}:\n{compile_res.stdout}\n{compile_res.stderr}")

        emitted_slang = stage_out / f"{adhd_file.stem}.adhd.slangi"
        if not emitted_slang.is_file():
            raise AssertionError(f"missing emitted slang file for {filename}")

        for stage_name, entry_name, extra_args in invocations:
            spv_stage = stage_out / f"{adhd_file.stem}_{entry_name}.spv"
            has_explicit_cap = "-capability" in extra_args
            compile_slang_spirv(
                compiler,
                emitted_slang,
                stage_name,
                entry_name,
                out_path=spv_stage,
                profile=None,
                capability=None if has_explicit_cap else "spirv_1_5",
                extra_args=["-I", str(stage_out), *extra_args],
                cwd=stage_out,
                validate=False,
                label=f"{filename} ({stage_name}:{entry_name})",
                extra_context=f"Emitted Slang:\n{emitted_slang.read_text(encoding='utf-8')}",
            )

    shared_simd_src = slang_src / "shared_math_simd.adhd"
    shared_simd_src.write_text(
        "class SharedMaterial{\r\n"
        "    public f32x4u tint = f32x4u(1.0f, 0.5f, 0.25f, 1.0f);\r\n"
        "    public f32x3u normal = f32x3u(0.0f, 1.0f, 0.0f);\r\n"
        "}\r\n"
        "f32 EvaluateSharedSimd(const SharedMaterial mat, const f32x3u pos3, const f32x2u uvA, const f32x2u uvB, const f32x3x4u xform, const MatrixSingle viewProj, mut f32x4u outVec, mut u32x4u outBits){\r\n"
        "    const VectorSingle regPos = VectorSingle(pos3, 1.0f);\r\n"
        "    const VectorSingle regPad = VectorSingle(pos3);\r\n"
        "    const VectorSingle regNormal = VectorSingle(mat.normal);\r\n"
        "    const MatrixSingle regXform = MatrixSingle(xform);\r\n"
        "    const MatrixDouble regDoubleId = MatrixIdentity<MatrixDouble>();\r\n"
        "    const VectorSingle regCross = Cross(regPos, VectorSingle(0.0f, 1.0f, 0.0f, 0.0f));\r\n"
        "    const VectorSingle regNorm = Normalize(regPos.xyz);\r\n"
        "    const VectorSingle regRefl = Reflect(regNorm.xyz, regNormal.xyz);\r\n"
        "    const VectorSingle regRefr = Refract(regNorm.xyz, regNormal.xyz, 0.75f);\r\n"
        "    const VectorSingle regMul = Mul(regPos, Inverse(viewProj));\r\n"
        "    const VectorSingle regMulXf = Mul(regXform, VectorSingle(regRefl.xyz, 1.0f));\r\n"
        "    const f32 detVal = Determinant(regXform) + Determinant(viewProj) + MatrixDeterminant(viewProj).x + cast<f32>(Determinant(regDoubleId));\r\n"
        "    const VectorSingle c1 = VectorSingle(uvA, uvB);\r\n"
        "    const VectorSingle c2 = VectorSingle(mat.tint);\r\n"
        "    const VectorSingle comb = c1 + c2 * 0.5f;\r\n"
        "    const VectorSingle swiz = comb.yxwz;\r\n"
        "    VectorSingle sVec = VectorSingle(0.0f);\r\n"
        "    VectorSingle cVec = VectorSingle(0.0f);\r\n"
        "    SinCos(Radians(Degrees(regNorm)), sVec, cVec);\r\n"
        "    const VectorSingle curve = Fma(Frac(sVec), Rcp(Max(Abs(cVec), VectorSingle(0.25f))), Mad(Sign(regMulXf), SmoothStep(VectorSingle(0.0f), VectorSingle(1.0f), Step(VectorSingle(0.1f), regRefr)), LdExp(VectorSingle(1.0f), VectorSingle(2.0f))));\r\n"
        "    const VectorSingle finalVec = regMul + regCross + regRefl + regRefr + regPad + swiz;\r\n"
        "    outVec = f32x4u(finalVec);\r\n"
        "    const u32x4 uBits = bit_cast<u32x4>(comb);\r\n"
        "    const u32 halfBits = F32ToF16(curve.x);\r\n"
        "    const f32 roundTrip = F16ToF32(halfBits);\r\n"
        "    outBits = u32x4u(uBits.x + ReverseBits(halfBits), uBits.y + cast<u32>(CountSetBits(halfBits)), cast<u32>(IsNaN(comb) || IsInf(comb)), cast<u32>(Select(IsFinite(curve), 1u, 0u)));\r\n"
        "    return Dot(finalVec.xyz, curve.xyz) + Dot(regNorm.xyz, regPos.xyz) + detVal + roundTrip;\r\n"
        "}\r\n"
        "[gpu_kernel(64)]\r\n"
        "void RunSharedSimdKernel(const SharedMaterial mat, const MatrixSingle viewProj, mut GpuSpan<f32> outF, mut GpuSpan<u32x4> outU){\r\n"
        "    const u32 tid = GpuIndex();\r\n"
        "    f32x4u outVec = f32x4u(0.0f);\r\n"
        "    u32x4u outBits = u32x4u(0u);\r\n"
        "    const f32x3x4u xform = f32x3x4u(1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f);\r\n"
        "    outF[tid] = EvaluateSharedSimd(mat, f32x3u(1.0f, 2.0f, 3.0f), f32x2u(0.1f, 0.2f), f32x2u(0.3f, 0.4f), xform, viewProj, outVec, outBits);\r\n"
        "    outU[tid] = u32x4(outBits);\r\n"
        "}\r\n\r\n",
        encoding="utf-8",
    )
    shared_simd_out = root / "shared_simd_out"
    shared_simd_out.mkdir()
    shared_simd_res = run_adhd_compiler(compiler, ['--input', str(shared_simd_src), '--output', str(shared_simd_out), '--namespace', 'NWB::ShaderSharedMath'], cwd=root)
    if shared_simd_res.returncode != 0:
        raise AssertionError(f"unified compile failed for shared_math_simd.adhd:\n{shared_simd_res.stdout}\n{shared_simd_res.stderr}")

    shared_slang = shared_simd_out / "shared_math_simd.adhd.slangi"
    shared_cpp = shared_simd_out / "shared_math_simd.adhd.cpp"
    shared_spv = shared_simd_out / "shared_math_simd.spv"
    compile_slang_spirv(compiler, shared_slang, 'compute', 'RunSharedSimdKernel', out_path=shared_spv, cwd=shared_simd_out, validate=False)

    if clang_exe is not None:
        compile_and_run_cxx([shared_cpp], shared_simd_out, extra_flags=('-fsyntax-only',), label='generated shared_math_simd.adhd.cpp failed')

    feature_shader = slang_src / "phase1_shader_features.adhd"
    feature_shader.write_text(
        "class PushLayout{\r\n"
        "    public f32x4x4 model = f32x4x4(0.0f);\r\n"
        "    public f32 gain = 1.0f;\r\n"
        "    public u32x3u pad = u32x3u(0u);\r\n"
        "}\r\n"
        "class Phase1VsOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "    public u32 flatId = 0u;\r\n"
        "    [noperspective] public f32x2u linUv = f32x2u(0.0f);\r\n"
        "    [sample] public f32 sampleWeight = 1.0f;\r\n"
        "    [centroid] public f32x2u centroidUv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "VectorSingle TransformWithRowMajor(const MatrixSingle mat, const VectorSingle v){\r\n"
        "    return Mul(mat, v);\r\n"
        "}\r\n"
        "[gpu_kernel(4, 1, 1)]\r\n"
        "void main(const PushLayout g_Push, const GpuBuffer<f32x4> g_In, [globallycoherent] mut GpuSpan<u32> g_Out, const GpuAccelStruct g_Tlas){\r\n"
        "    const u32x3u tid = GpuIndex3();\r\n"
        "    const VectorSingle v = TransformWithRowMajor(MatrixSingle(g_Push.model), VectorSingle(g_In[tid.x]));\r\n"
        "    const b8x4 cmp = v < VectorSingle(1.0f);\r\n"
        "    const VectorHalf hv = Normalize(VectorHalf(f16x3(1.0h, 2.0h, 3.0h)).xyz) + VectorHalf(0.5h);\r\n"
        "    const f16x4 hStore = f16x4(hv);\r\n"
        "    RayDesc ray;\r\n"
        "    ray.Origin = f32x3u(0.0f, 0.0f, 0.0f);\r\n"
        "    ray.TMin = 0.001f;\r\n"
        "    ray.Direction = f32x3u(0.0f, 0.0f, 1.0f);\r\n"
        "    ray.TMax = 100.0f;\r\n"
        "    RayQuery<RAY_FLAG_NONE> q;\r\n"
        "    q.TraceRayInline(g_Tlas.get(), RAY_FLAG_NONE, 255u, ray);\r\n"
        "    while(q.Proceed()){\r\n"
        "        if(q.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE){\r\n"
        "            const f32 candT = q.CandidateTriangleRayT();\r\n"
        "            const f32x3x4u candW2O = q.CandidateWorldToObject3x4();\r\n"
        "            if(candT > 0.0f && candW2O[0].x >= -1000.0f){\r\n"
        "                q.CommitNonOpaqueTriangleHit();\r\n"
        "            }\r\n"
        "        }\r\n"
        "    }\r\n"
        "    if(All(cmp) && hStore.x >= 0.0h && q.CommittedStatus() == COMMITTED_TRIANGLE_HIT){\r\n"
        "        const f32x3x4u o2w = q.CommittedObjectToWorld3x4();\r\n"
        "        g_Out[tid.x] = cast<u32>(o2w[0].x >= -1000.0f);\r\n"
        "    }\r\n"
        "}\r\n"
        "[gpu_pipeline]\r\n"
        "class Phase1Pipe{\r\n"
        "    public Phase1VsOut vertex(){\r\n"
        "        Phase1VsOut o;\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "}\r\n\r\n",
        encoding="utf-8",
    )
    feature_result = run_adhd_compiler(compiler, ['--input', str(feature_shader), '--output', str(stage_out), '--namespace', 'NWB::Phase1Shader'], cwd=root)
    if feature_result.returncode != 0:
        raise AssertionError(f"unified compile failed for phase1_shader_features.adhd:\n{feature_result.stdout}\n{feature_result.stderr}")
    feature_slangi = stage_out / "phase1_shader_features.adhd.slangi"
    for feature_stage, feature_entry, feature_capability in (
        ("compute", "main", "spirv_1_5+spvRayQueryKHR"),
        ("vertex", "Phase1Pipe_vertex", "spirv_1_5"),
    ):
        feature_spirv = stage_out / f"phase1_shader_features_{feature_entry}.spv"
        compile_slang_spirv(compiler, feature_slangi, feature_stage, feature_entry, out_path=feature_spirv, capability=feature_capability, extra_args=['-I', str(stage_out)], cwd=stage_out, validate=False)

    cook_shader = slang_src / "phase1_cook_foundation.adhd"
    cook_shader.write_text(
        "const u32 s_GroupSize = 32u;\r\n"
        "[gpu_kernel(s_GroupSize, 1, 1)]\r\n"
        "void CookFoundationMain(const GpuRawBuffer g_Ro, mut GpuRWRawBuffer g_AliasRw, out GpuRWRawBuffer g_Out){\r\n"
        "    const u32x3u tid = GpuIndex3();\r\n"
        "    const f32x4u rawF = bit_cast<f32x4u>(g_Ro.loadU32x4(tid.x * 16u));\r\n"
        "    const u32x4u rawU = bit_cast<u32x4u>(rawF);\r\n"
        "    const i32x4u rawI = bit_cast<i32x4u>(rawF);\r\n"
        "    const f32 sum = WaveActiveSum(rawF.x + cast<f32>(rawU.y) + cast<f32>(rawI.z));\r\n"
        "    if(WaveIsFirstLane()){\r\n"
        "        g_Out.storeU32(tid.x * 4u, bit_cast<u32>(sum));\r\n"
        "        g_AliasRw.storeU32(0u, rawU.x);\r\n"
        "    }\r\n"
        "}\r\n\r\n",
        encoding="utf-8",
    )
    cook_result = run_adhd_compiler(compiler, ['--input', str(cook_shader), '--output', str(stage_out), '--namespace', 'NWB::Phase1Cook'], cwd=root)
    if cook_result.returncode != 0:
        raise AssertionError(f"unified compile failed for phase1_cook_foundation.adhd:\n{cook_result.stdout}\n{cook_result.stderr}")
    cook_slangi = stage_out / "phase1_cook_foundation.adhd.slangi"
    cook_spirv = stage_out / "phase1_cook_foundation_CookFoundationMain.spv"
    compile_slang_spirv(compiler, cook_slangi, 'compute', 'CookFoundationMain', out_path=cook_spirv, emit_directly=True, profile='spirv_1_5', extra_args=['-warnings-as-errors', 'all'], cwd=stage_out, validate=False)

    bad_cases = (
        ("bad_storage_add.adhd", "f32 Bad(const f32x4 a){ const f32x4 b = a + a; return b.x; }\r\n\r\n"),
        ("bad_unaligned_add.adhd", "f32 Bad(const f32x3u a){ const f32x3u b = a + a; return b.x; }\r\n\r\n"),
        ("bad_storage_norm.adhd", "f32 Bad(const f32x3u a){ return Normalize(a).x; }\r\n\r\n"),
        ("bad_storage_swiz.adhd", "f32 Bad(const f32x4 a){ const f32x2u s = a.xy; return s.x; }\r\n\r\n"),
        ("bad_half_storage.adhd", "[gpu_kernel] void Bad(mut GpuSpan<f16x4> s){ const f16x4 b = s[0] + s[0]; }\r\n\r\n"),
        ("bad_gpu_vec.adhd", "[gpu_kernel] void BadGpu(){ Vector<u32> v; v.push_back(1u); }\r\n\r\n"),
        ("bad_old_pixel.adhd", "[shader(\"pixel\")] f32x4 OldPixel(){ return f32x4(1.0f); }\r\n\r\n"),
        ("bad_old_shader.adhd", "[shader(\"compute\"), numthreads(1, 1, 1)] void OldCompute(){}\r\n\r\n"),
        ("bad_old_vk_binding.adhd", "[vk_binding(0, 0)] RWStructuredBuffer<u32> g_Bad;\r\n\r\n"),
        ("bad_old_push_constant.adhd", "class BadPc{ public u32 x = 0u; }\r\n[push_constant] ConstantBuffer<BadPc> g_BadPc;\r\n\r\n"),
        ("bad_old_unbounded.adhd", "UnboundedArray<Texture2D<f32x4>> g_BadTex;\r\n\r\n"),
        ("bad_old_f16x3u.adhd", "[gpu_kernel(1, 1, 1)] void OldVec(){ const f16x3u v = f16x3u(1.0h); }\r\n\r\n"),
    )
    for bad_name, bad_code in bad_cases:
        bad_path = slang_src / bad_name
        bad_path.write_text(bad_code, encoding="utf-8")
        bad_res = run_adhd_compiler(compiler, ['--input', str(bad_path), '--output', str(stage_out), '--namespace', 'NWB::BadUnified'], cwd=root)
        if bad_res.returncode == 0:
            raise AssertionError(f"invalid module {bad_name} unexpectedly succeeded")

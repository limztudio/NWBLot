import pathlib
import re

from .toolchain import compile_and_run_cxx, compile_slang_spirv, resolve_cxx_compiler, run_adhd_compiler


def run_wave5a_gpu_hardware_features_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    out_dir = root / "wave5a_e2e_out"
    shaders_out = out_dir / "impl" / "w5"
    out_dir.mkdir(parents=True, exist_ok=True)
    shaders_out.mkdir(parents=True, exist_ok=True)

    adhd_file = root / "wave5a_hw_features.adhd"
    adhd_file.write_text(
        "class W5E2ENode{\r\n"
        "    public Ptr<W5E2ENode> next;\r\n"
        "    public f32 val = 0.0f;\r\n"
        "}\r\n"
        "class W5E2ECoherentBundle{\r\n"
        "    [globallycoherent] public GpuBuffer<f32> rwBuf;\r\n"
        "    [globallycoherent] public GpuRWRawBuffer rwRaw;\r\n"
        "    public GpuBuffer<f32> roBuf;\r\n"
        "}\r\n"
        "[wavesize(32), gpu_kernel(32)]\r\n"
        "void W5E2EPtrWaveQuadKernel(const Ptr<W5E2ENode> nodes, mut Ptr<f32> rwPtr, mut GpuSpan<u32> outWords, mut GpuSpan<f32> outFloats){\r\n"
        "    const u32 tid = GpuIndex();\r\n"
        "    const W5E2ENode n0 = nodes[0u];\r\n"
        "    const Ptr<W5E2ENode> nNext = n0.next;\r\n"
        "    const Ptr<W5E2ENode> nOff = nodes.offset(1u);\r\n"
        "    const u32x4 ballot = WaveActiveBallot((tid & 1u) == 0u);\r\n"
        "    const u32 pSum = WavePrefixSum(tid + 1u);\r\n"
        "    const u32 aProd = WaveActiveProduct(tid + 1u);\r\n"
        "    const f32 pProd = WavePrefixProduct(1.5f);\r\n"
        "    const u32 aXor = WaveActiveBitXor(tid + 1u);\r\n"
        "    const f32 qx = QuadReadAcrossX(n0.val);\r\n"
        "    const f32 qy = QuadReadAcrossY(nNext.load().val);\r\n"
        "    const f32 qd = QuadReadAcrossDiagonal(pProd);\r\n"
        "    const f32 ql = QuadReadLaneAt(qd, 2u);\r\n"
        "    const f32 prevMin = rwPtr.atomicMin(tid, qx);\r\n"
        "    const f32 prevMax = rwPtr.atomicMax(tid, qy);\r\n"
        "    const f32 prevCas = rwPtr.atomicCompareExchange(tid, 1.5f, ql);\r\n"
        "    outWords[tid] = ballot.x + pSum + aProd + aXor + cast<u32>(nOff.address);\r\n"
        "    outFloats[tid] = prevMin + prevMax + prevCas + ql;\r\n"
        "}\r\n"
        "[gpu_kernel(32)]\r\n"
        "void W5E2ECoherentF32AtomicKernel([globallycoherent] mut GpuSpan<f32> rwSpan, [globallycoherent] mut GpuRWRawBuffer rwRaw, mut W5E2ECoherentBundle bundle, mut GpuSpan<f32> outVals){\r\n"
        "    const u32 tid = GpuIndex();\r\n"
        "    const f32 roLoaded = bundle.roBuf.asStructuredBuffer().Load(cast<i32>(tid));\r\n"
        "    const f32 sMin = rwSpan.atomicMin(tid, roLoaded);\r\n"
        "    const f32 sMax = rwSpan.atomicMax(tid, roLoaded + 1.0f);\r\n"
        "    const f32 sCas = rwSpan.atomicCompareExchange(tid, 0.0f, 2.0f);\r\n"
        "    const f32 rMin = rwRaw.atomicMinF32(tid * 4u, 1.0f);\r\n"
        "    const f32 rMax = rwRaw.atomicMaxF32(tid * 4u, 4.0f);\r\n"
        "    const f32 rCas = rwRaw.atomicCompareExchangeF32(tid * 4u, 1.0f, 5.0f);\r\n"
        "    bundle.rwBuf[tid] = sMin + sMax + sCas;\r\n"
        "    bundle.rwRaw.storeU32(tid * 4u, tid);\r\n"
        "    outVals[tid] = sCas + rMin + rMax + rCas;\r\n"
        "}\r\n"
        "[gpu_kernel(16)]\r\n"
        "void W5E2ECoopVecKernel(const GpuBuffer<u32> inVecBuf, const GpuBuffer<u32> matBuf, const GpuBuffer<u32> biasBuf, mut GpuBuffer<u32> rwOutMatBuf, mut GpuBuffer<u32> rwBiasBuf){\r\n"
        "    const CoopVec<f16, 16> cvIn = CoopVec<f16, 16>::load(inVecBuf.rawBuffer(), 0);\r\n"
        "    const CoopVec<f16, 16> cvRep = CoopVec<f16, 16>::replicate(cast<f16>(1.0f));\r\n"
        "    const CoopVec<f16, 16> cvSum = cvIn + cvRep;\r\n"
        "    const CoopVec<f16, 16> mm = coopVecMatMul<f16, 16>(cvSum, CoopVecComponentType::Float16, matBuf.rawBuffer(), 0, CoopVecComponentType::Float16, CoopVecMatrixLayout::InferencingOptimal, false, 32u);\r\n"
        "    const CoopVec<f16, 16> mma = coopVecMatMulAdd<f16, 16>(mm, CoopVecComponentType::Float16, matBuf.rawBuffer(), 0, CoopVecComponentType::Float16, biasBuf.rawBuffer(), 0, CoopVecComponentType::Float16, CoopVecMatrixLayout::InferencingOptimal, false, 32u);\r\n"
        "    coopVecOuterProductAccumulate(cvIn, mma, rwOutMatBuf.rawBuffer(), 0, 32u, CoopVecMatrixLayout::TrainingOptimal, CoopVecComponentType::Float16);\r\n"
        "    coopVecReduceSumAccumulate(mma, rwBiasBuf.rawBuffer(), 0);\r\n"
        "}\r\n"
        "[wavesize(16), gpu_kernel(16)]\r\n"
        "void W5E2ECpuWaveQuadCasKernel(\r\n"
        "    mut GpuSpan<u32> outBallotX,\r\n"
        "    mut GpuSpan<u32> outPrefixSum,\r\n"
        "    mut GpuSpan<u32> outPrefixProd,\r\n"
        "    mut GpuSpan<u32> outActiveProd,\r\n"
        "    mut GpuSpan<u32> outActiveXor,\r\n"
        "    mut GpuSpan<u32> outQuadX,\r\n"
        "    mut GpuSpan<u32> outQuadLane2,\r\n"
        "    mut GpuSpan<f32> casSpan,\r\n"
        "    mut GpuSpan<u32> outCasBits\r\n"
        "){\r\n"
        "    const u32 tid = GpuIndex();\r\n"
        "    const u32x4 ballot = WaveActiveBallot((tid & 1u) == 0u);\r\n"
        "    u32 pf = 1u;\r\n"
        "    if(tid == 1u){ pf = 2u; }\r\n"
        "    if(tid == 2u){ pf = 3u; }\r\n"
        "    outBallotX[tid] = ballot.x;\r\n"
        "    outPrefixSum[tid] = WavePrefixSum(tid + 1u);\r\n"
        "    outPrefixProd[tid] = WavePrefixProduct(pf);\r\n"
        "    outActiveProd[tid] = WaveActiveProduct(pf);\r\n"
        "    outActiveXor[tid] = WaveActiveBitXor(tid + 1u);\r\n"
        "    outQuadX[tid] = QuadReadAcrossX(tid + 10u);\r\n"
        "    outQuadLane2[tid] = QuadReadLaneAt(tid + 10u, 2u);\r\n"
        "    if(tid == 0u){\r\n"
        "        casSpan[0u] = -0.0f;\r\n"
        "        outCasBits[0u] = bit_cast<u32>(casSpan.atomicCompareExchange(0u, 0.0f, 1.0f));\r\n"
        "        outCasBits[1u] = bit_cast<u32>(casSpan.atomicCompareExchange(0u, -0.0f, 2.0f));\r\n"
        "        outCasBits[2u] = bit_cast<u32>(casSpan[0u]);\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    result = run_adhd_compiler(compiler, ['--input', str(adhd_file), '--output', str(shaders_out)], cwd=root)
    if result.returncode != 0:
        raise AssertionError(f"wave5a CLI compile failed:\n{result.stdout}\n{result.stderr}")

    slangi = shaders_out / "wave5a_hw_features.adhd.slangi"
    if not slangi.is_file():
        raise AssertionError(f"missing generated wave5a .slangi: {slangi}")

    v15_caps = [
        "-capability", "spvGroupNonUniform",
        "-capability", "spvGroupNonUniformBallot",
        "-capability", "spvGroupNonUniformVote",
        "-capability", "spvGroupNonUniformArithmetic",
        "-capability", "spvGroupNonUniformQuad",
        "-capability", "spvInt64Atomics",
        "-capability", "spvAtomicFloat32AddEXT",
        "-capability", "spvAtomicFloat32MinMaxEXT",
        "-capability", "spvShaderNonUniform",
    ]
    for entry in ("W5E2EPtrWaveQuadKernel", "W5E2ECoherentF32AtomicKernel", "W5E2ECpuWaveQuadCasKernel"):
        spv_out = shaders_out / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi, 'compute', entry, out_path=spv_out, emit_directly=True, profile='spirv_1_5', extra_args=[*v15_caps], cwd=shaders_out, label=entry)

    coop_spv = shaders_out / "W5E2ECoopVecKernel.spv"
    compile_slang_spirv(compiler, slangi, 'compute', 'W5E2ECoopVecKernel', out_path=coop_spv, emit_directly=True, profile='spirv_1_6', cwd=shaders_out, target_env='vulkan1.3', label='W5E2ECoopVecKernel')

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w5_driver.cpp"
        driver_exe = out_dir / "w5_driver"
        driver_cpp.write_text(
            '#include "impl/w5/wave5a_hw_features.adhd.h"\n'
            "#include <cassert>\n"
            "#include <new>\n"
            "#include <vector>\n\n"
            "int main(){\n"
            "    using namespace NWB;\n"
            "    assert(W5E2EPtrWaveQuadKernelGpuKernel::s_WaveSize == 32u);\n"
            "    assert(W5E2ECpuWaveQuadCasKernelGpuKernel::s_WaveSize == 16u);\n"
            "    assert(W5E2EPtrWaveQuadKernelGpuKernel::s_SupportsCpuRun);\n"
            "    assert(!W5E2ECoopVecKernelGpuKernel::s_SupportsCpuRun);\n"
            "    std::vector<::u32> outBallot(16u, 0u);\n"
            "    std::vector<::u32> outPSum(16u, 0u);\n"
            "    std::vector<::u32> outPProd(16u, 0u);\n"
            "    std::vector<::u32> outAProd(16u, 0u);\n"
            "    std::vector<::u32> outAXor(16u, 0u);\n"
            "    std::vector<::u32> outQX(16u, 0u);\n"
            "    std::vector<::u32> outQL2(16u, 0u);\n"
            "    std::vector<::f32> casVec(1u, 0.0f);\n"
            "    std::vector<::u32> casBits(3u, 0u);\n"
            "    W5E2ECpuWaveQuadCasKernelGpuKernel::RunCpu(\n"
            "        16u,\n"
            "        ::Span<::u32>(outBallot.data(), outBallot.size()),\n"
            "        ::Span<::u32>(outPSum.data(), outPSum.size()),\n"
            "        ::Span<::u32>(outPProd.data(), outPProd.size()),\n"
            "        ::Span<::u32>(outAProd.data(), outAProd.size()),\n"
            "        ::Span<::u32>(outAXor.data(), outAXor.size()),\n"
            "        ::Span<::u32>(outQX.data(), outQX.size()),\n"
            "        ::Span<::u32>(outQL2.data(), outQL2.size()),\n"
            "        ::Span<::f32>(casVec.data(), casVec.size()),\n"
            "        ::Span<::u32>(casBits.data(), casBits.size())\n"
            "    );\n"
            "    assert(outBallot[0] == 0x5555u);\n"
            "    assert(outPSum[3] == 6u);\n"
            "    assert(outPProd[3] == 6u);\n"
            "    assert(outAProd[0] == 6u);\n"
            "    assert(outAXor[0] == 16u);\n"
            "    assert(outQX[0] == 11u && outQX[1] == 10u);\n"
            "    assert(outQL2[0] == 12u && outQL2[5] == 16u);\n"
            "    assert(casBits[0] == 0x80000000u && casBits[1] == 0x80000000u && casBits[2] == 0x40000000u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, shaders_out / 'wave5a_hw_features.adhd.cpp'], out_dir, driver_exe, cwd=root, run_cwd=root, build_timeout=30, run_timeout=30, label='C++ harness')

    print("PASS: wave5a e2e CLI tests")


def run_wave5b_textures_and_multi_tlas_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    out_dir = root / "wave5b_e2e_out"
    shaders_out = out_dir / "impl" / "w5b"
    out_dir.mkdir(parents=True, exist_ok=True)
    shaders_out.mkdir(parents=True, exist_ok=True)

    adhd_file = root / "wave5b_textures_multi_tlas.adhd"
    adhd_file.write_text(
        "[gpu_kernel(32)]\r\n"
        "void W5BE2ETexturesKernel(\r\n"
        "    const GpuTexture1D<f32x4> tex1d,\r\n"
        "    [globallycoherent] mut GpuRWTexture1D<u32> rwTex1d,\r\n"
        "    const GpuTexture2DMS<f32x4> tex2dms,\r\n"
        "    const GpuTextureCubeArray<f32x4> texCubeArr,\r\n"
        "    const GpuSampler samp,\r\n"
        "    const GpuSamplerComparison cmpSamp,\r\n"
        "    mut GpuSpan<f32x4> outFloats,\r\n"
        "    mut GpuSpan<u32> outWords\r\n"
        "){\r\n"
        "    const u32 tid = GpuIndex();\r\n"
        "    const u32 d1 = tex1d.getDimensions();\r\n"
        "    const u32 rw1 = rwTex1d.getDimensions();\r\n"
        "    const u32x3u d2ms = tex2dms.getDimensions();\r\n"
        "    const u32x3u dcube = texCubeArr.getDimensions();\r\n"
        "    const f32x4 s1 = tex1d.sampleLevel(samp, 0.5f, 0.0f);\r\n"
        "    const f32 c1 = tex1d.sampleCmpLevelZero(cmpSamp, 0.5f, 0.25f);\r\n"
        "    const f32x4 l1 = tex1d.load(i32x2u(0, 0));\r\n"
        "    const f32x4 ms = tex2dms.load(i32x2u(0, 0), 0);\r\n"
        "    const f32x4 ca = texCubeArr.sampleLevel(samp, f32x4u(1.0f, 0.0f, 0.0f, 0.0f), 0.0f);\r\n"
        "    const f32x4 gr = texCubeArr.gatherRed(samp, f32x4u(0.0f, 1.0f, 0.0f, 0.0f));\r\n"
        "    const f32 cc = texCubeArr.sampleCmpLevelZero(cmpSamp, f32x4u(0.0f, 0.0f, 1.0f, 0.0f), 0.5f);\r\n"
        "    const u32 prev = rwTex1d.atomicAdd(tid, 1u);\r\n"
        "    rwTex1d.store(tid, prev + 2u);\r\n"
        "    outFloats[tid] = f32x4(VectorSingle(s1) + VectorSingle(l1) + VectorSingle(ms) + VectorSingle(ca) + VectorSingle(gr) + VectorSingle(c1, cc, 0.0f, 1.0f));\r\n"
        "    outWords[tid] = d1 + rw1 + d2ms.z + dcube.z + prev;\r\n"
        "}\r\n"
        "[gpu_kernel(16)]\r\n"
        "void W5BE2EMultiTlasKernel(const GpuAccelStruct tlasA, const GpuAccelStruct tlasB, mut GpuSpan<u32> outHits){\r\n"
        "    RayQuery<RAY_FLAG_NONE> rqA;\r\n"
        "    RayQuery<RAY_FLAG_NONE> rqB;\r\n"
        "    RayDesc ray;\r\n"
        "    ray.Origin = f32x3u(0.0f, 0.0f, 0.0f);\r\n"
        "    ray.TMin = 0.01f;\r\n"
        "    ray.Direction = f32x3u(0.0f, 0.0f, 1.0f);\r\n"
        "    ray.TMax = 100.0f;\r\n"
        "    rqA.TraceRayInline(tlasA.get(), 0u, 0xffu, ray);\r\n"
        "    rqB.TraceRayInline(tlasB.get(), 0u, 0xffu, ray);\r\n"
        "    u32 hits = 0u;\r\n"
        "    if(rqA.Proceed()){ hits += 1u; }\r\n"
        "    if(rqB.Proceed()){ hits += 2u; }\r\n"
        "    outHits[GpuIndex()] = hits;\r\n"
        "}\r\n"
        "[gpu_kernel(8, 1, 1)]\r\n"
        "void W5BE2ENativeTexGlobalsKernel(const GpuTexture1D<f32x4> g_NativeTex1D, mut GpuRWTexture1D<u32> g_NativeRwTex1D, const GpuTexture2DMS<f32x4> g_NativeTex2DMS, const GpuTextureCubeArray<f32x4> g_NativeTexCubeArr, const GpuSampler g_NativeSampler, mut GpuSpan<f32x4> g_NativeOut){\r\n"
        "    const u32x3u tid = GpuIndex3();\r\n"
        "    const f32x4 t1 = g_NativeTex1D.sampleLevel(g_NativeSampler, 0.5f, 0.0f);\r\n"
        "    const f32x4 ms = g_NativeTex2DMS.load(i32x2u(0, 0), 0);\r\n"
        "    const f32x4 ca = g_NativeTexCubeArr.sampleLevel(g_NativeSampler, f32x4u(1.0f, 0.0f, 0.0f, 0.0f), 0.0f);\r\n"
        "    const f32x4 gr = g_NativeTexCubeArr.gatherRed(g_NativeSampler, f32x4u(0.0f, 1.0f, 0.0f, 0.0f));\r\n"
        "    g_NativeRwTex1D.store(tid.x, g_NativeRwTex1D.load(tid.x) + 1u);\r\n"
        "    g_NativeOut[tid.x] = f32x4(VectorSingle(t1) + VectorSingle(ms) + VectorSingle(ca) + VectorSingle(gr));\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    result = run_adhd_compiler(compiler, ['--input', str(adhd_file), '--output', str(shaders_out)], cwd=root)
    if result.returncode != 0:
        raise AssertionError(f"wave5b CLI compile failed:\n{result.stdout}\n{result.stderr}")

    slangi = shaders_out / "wave5b_textures_multi_tlas.adhd.slangi"
    header = shaders_out / "wave5b_textures_multi_tlas.adhd.h"
    if not slangi.is_file() or not header.is_file():
        raise AssertionError(f"missing generated wave5b outputs under {shaders_out}")
    hdr_text = header.read_text(encoding="utf-8", errors="replace")
    if "GpuResourceKind::Texture1D" not in hdr_text or "GpuResourceKind::Texture2DMS" not in hdr_text or "GpuResourceKind::TextureCubeArray" not in hdr_text:
        raise AssertionError(f"wave5b header missing expected texture GpuResourceKind entries:\n{hdr_text}")
    if hdr_text.count("GpuResourceKind::AccelStruct") < 2:
        raise AssertionError(f"wave5b header missing 2 AccelStruct resource bindings:\n{hdr_text}")

    v15_caps = [
        "-capability", "spvRayQueryKHR",
        "-capability", "spvShaderNonUniform",
    ]
    for entry in ("W5BE2ETexturesKernel", "W5BE2EMultiTlasKernel", "W5BE2ENativeTexGlobalsKernel"):
        spv_out = shaders_out / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi, 'compute', entry, out_path=spv_out, emit_directly=True, profile='spirv_1_5', extra_args=[*v15_caps], cwd=shaders_out, label=entry)

    entry = "W5BE2EMultiTlasKernel"
    asm_path, _ = compile_slang_spirv(
        compiler, slangi, "compute", entry, target="spirv-asm",
        out_path=shaders_out / f"{entry}.spvasm", emit_directly=True,
        profile="spirv_1_5", extra_args=v15_caps, cwd=shaders_out,
    )
    asm = asm_path.read_text(encoding="utf-8", errors="replace")
    addresses = re.findall(r"OpConvertUToAccelerationStructureKHR\s+%\S+\s+(%\S+)", asm)
    if len(set(addresses)) != 2 or "OpCapability Int64" in asm:
        raise AssertionError(f"{entry} requires two independent two-word TLAS addresses without shaderInt64\n{asm}")

    print("PASS: wave5b e2e CLI tests")


def run_wave5c_spec_constants_and_wavesize_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    out_dir = root / "wave5c_e2e_out"
    shaders_out = out_dir / "impl" / "w5c"
    out_dir.mkdir(parents=True, exist_ok=True)
    shaders_out.mkdir(parents=True, exist_ok=True)

    adhd_file = shaders_out / "wave5c_spec_wavesize.adhd"
    adhd_file.write_text(
        "[cpp_header(\"<core/graphics/rhi/shader.h>\"), cpp_name(\"::NWB::Core::ShaderSpecialization\")]\r\n"
        "extern class ShaderSpecialization{\r\n"
        "    u32 constantID;\r\n"
        "    u32 rawBits()const;\r\n"
        "}\r\n"
        "[spec_const]\r\n"
        "const u32 c_Mode = 7u;\r\n"
        "[spec_const]\r\n"
        "const b8 c_Enable = true;\r\n"
        "[spec_const]\r\n"
        "const f32 c_Gain = 2.5f;\r\n"
        "[spec_const]\r\n"
        "const i32 c_Offset = -3;\r\n"
        "u32 HelperReadSpec(const u32 x){\r\n"
        "    if(c_Enable)\r\n"
        "        return x + c_Mode;\r\n"
        "    return x;\r\n"
        "}\r\n"
        "[gpu_kernel(32), wavesize(32)]\r\n"
        "void W5CE2ESpecKernel(mut GpuSpan<u32> outWords, mut GpuSpan<f32> outFloats){\r\n"
        "    const u32 tid = GpuIndex();\r\n"
        "    outWords[tid] = HelperReadSpec(tid);\r\n"
        "    outFloats[tid] = c_Gain + cast<f32>(c_Offset);\r\n"
        "}\r\n"
        "[gpu_kernel(16)]\r\n"
        "void W5CE2EDefaultWaveKernel(mut GpuSpan<u32> outWords){\r\n"
        "    outWords[GpuIndex()] = c_Mode;\r\n"
        "}\r\n"
        "class W5CE2EVOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "}\r\n"
        "[rt_formats(\"RGBA16_FLOAT\")]\r\n"
        "class W5CE2EPipe{\r\n"
        "    [wavesize(64)]\r\n"
        "    public W5CE2EVOut vertex(){\r\n"
        "        W5CE2EVOut o;\r\n"
        "        o.svPos = f32x4(0.0f);\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    [wavesize(32)]\r\n"
        "    public f32x4 fragment(const W5CE2EVOut v){\r\n"
        "        return f32x4(VectorSingle(v.svPos) + VectorSingle(c_Gain, 0.0f, 0.0f, 1.0f));\r\n"
        "    }\r\n"
        "    [numthreads(16, 1, 1), wavesize(16)]\r\n"
        "    public void compute(mut GpuSpan<u32> outWords){\r\n"
        "        outWords[GpuIndex()] = c_Mode;\r\n"
        "    }\r\n"
        "}\r\n"
        "class WaveAwareMockGuard{\r\n"
        "    private mut WaveAwareMockCmd m_owner;\r\n"
        "    public WaveAwareMockGuard(mut WaveAwareMockCmd owner){ this.m_owner = owner; }\r\n"
        "    public ~WaveAwareMockGuard(){ this.m_owner.restoredCount = this.m_owner.restoredCount + 1u; }\r\n"
        "}\r\n"
        "class WaveAwareMockCmd{\r\n"
        "    public u32 bindCalls = 0u;\r\n"
        "    public u32 lastWaveSize = 0u;\r\n"
        "    public u32 pushedCount = 0u;\r\n"
        "    public u32 restoredCount = 0u;\r\n"
        "    public WaveAwareMockGuard pushSpecializations(const Span<ShaderSpecialization> specs){\r\n"
        "        this.pushedCount = this.pushedCount + cast<u32>(specs.size());\r\n"
        "        return WaveAwareMockGuard(this);\r\n"
        "    }\r\n"
        "    public void bindKernel(const Name id, const StringView v, const u32 requiredWaveSize){\r\n"
        "        this.bindCalls = this.bindCalls + 1u;\r\n"
        "        this.lastWaveSize = requiredWaveSize;\r\n"
        "    }\r\n"
        "    public b8 lastBindSucceeded()const{ return true; }\r\n"
        "    public b8 hasCommandRecordingFailed()const{ return false; }\r\n"
        "    public void declareKernelResources<B>(const B b){}\r\n"
        "    public void setPushConstants<P>(const P p){}\r\n"
        "    public void dispatch(const u32 x, const u32 y, const u32 z){}\r\n"
        "}\r\n"
        "u32 Verify5CHostValues(\r\n"
        "    mut WaveAwareMockCmd waveCmd,\r\n"
        "    mut GpuSpan<u32> outWords,\r\n"
        "    mut GpuSpan<f32> outFloats\r\n"
        "){\r\n"
        "    const u32 kw = GpuWaveSize(W5CE2ESpecKernel);\r\n"
        "    const u32 dw = GpuWaveSize(W5CE2EDefaultWaveKernel);\r\n"
        "    const u32 vw = GpuWaveSize(W5CE2EPipe, \"vertex\");\r\n"
        "    const u32 fw = GpuWaveSize(W5CE2EPipe, \"fragment\");\r\n"
        "    const u32 cw = GpuWaveSize(W5CE2EPipe, \"compute\");\r\n"
        "    const u32 enableId = GpuSpecConstId(c_Enable);\r\n"
        "    const u32 gainId = GpuSpecConstId(c_Gain);\r\n"
        "    const u32 modeId = GpuSpecConstId(c_Mode);\r\n"
        "    const u32 offsetId = GpuSpecConstId(c_Offset);\r\n"
        "    const ShaderSpecialization singleDef = GpuSpecConst(c_Mode);\r\n"
        "    const ShaderSpecialization singleOv = GpuSpecConst(c_Mode, 11u);\r\n"
        "    const auto defSpecs = GpuBuildSpecializations(W5CE2ESpecKernel);\r\n"
        "    const auto ovSpecs = GpuBuildSpecializations(W5CE2ESpecKernel, false, 4.0f, 19u, -5);\r\n"
        "    W5CE2ESpecKernel::SpecConstants spec;\r\n"
        "    spec.c_Enable = false;\r\n"
        "    spec.c_Gain = 4.0f;\r\n"
        "    spec.c_Mode = 19u;\r\n"
        "    spec.c_Offset = -5;\r\n"
        "    GpuDispatch(waveCmd, W5CE2ESpecKernel, spec, 8u, outWords, outFloats);\r\n"
        "    GpuDispatch(waveCmd, W5CE2EDefaultWaveKernel, 8u, outWords);\r\n"
        "    GpuDispatchGroups(waveCmd, W5CE2EPipe, 1u, 1u, 1u, outWords);\r\n"
        "    if(kw != 32u || dw != 0u || vw != 64u || fw != 32u || cw != 16u)\r\n"
        "        return 1u;\r\n"
        "    if((modeId & 0x80000000u) != 0u || singleDef.constantID != modeId || singleDef.rawBits() != 7u || singleOv.rawBits() != 11u)\r\n"
        "        return 2u;\r\n"
        "    if(enableId == gainId || enableId == modeId || enableId == offsetId || modeId == gainId || modeId == offsetId || gainId == offsetId)\r\n"
        "        return 7u;\r\n"
        "    if(defSpecs.size() != 4u || defSpecs[0u].constantID != enableId || defSpecs[0u].rawBits() != 1u || defSpecs[1u].constantID != gainId || defSpecs[1u].rawBits() != bit_cast<u32>(2.5f) || defSpecs[2u].constantID != modeId || defSpecs[2u].rawBits() != 7u || defSpecs[3u].constantID != offsetId || defSpecs[3u].rawBits() != cast<u32>(-3))\r\n"
        "        return 3u;\r\n"
        "    if(ovSpecs[0u].rawBits() != 0u || ovSpecs[1u].rawBits() != bit_cast<u32>(4.0f) || ovSpecs[2u].rawBits() != 19u || ovSpecs[3u].rawBits() != cast<u32>(-5))\r\n"
        "        return 4u;\r\n"
        "    if(waveCmd.bindCalls != 3u || waveCmd.lastWaveSize != 16u || waveCmd.pushedCount != 4u || waveCmd.restoredCount != 1u)\r\n"
        "        return 5u;\r\n"
        "    return 0u;\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    result = run_adhd_compiler(compiler, ['--input', str(adhd_file), '--output', str(shaders_out)], cwd=root)
    if result.returncode != 0:
        raise AssertionError(f"wave5c CLI compile failed:\n{result.stdout}\n{result.stderr}")

    bad_retired = shaders_out / "bad_retired_spec.adhd"
    bad_retired.write_text("[vk_constant_id(0)]\r\nconst u32 c_Bad = 1u;\r\n", encoding="utf-8")
    if run_adhd_compiler(compiler, ['--input', str(bad_retired), '--output', str(shaders_out)], cwd=root).returncode == 0:
        raise AssertionError("expected retired [vk_constant_id] to fail CLI compilation")
    bad_arg = shaders_out / "bad_spec_arg.adhd"
    bad_arg.write_text("[spec_const(1)]\r\nconst u32 c_Bad = 1u;\r\n", encoding="utf-8")
    if run_adhd_compiler(compiler, ['--input', str(bad_arg), '--output', str(shaders_out)], cwd=root).returncode == 0:
        raise AssertionError("expected parameterized [spec_const(1)] to fail CLI compilation")

    slangi = shaders_out / "wave5c_spec_wavesize.adhd.slangi"
    header = shaders_out / "wave5c_spec_wavesize.adhd.h"
    cpp_file = shaders_out / "wave5c_spec_wavesize.adhd.cpp"
    if not slangi.is_file() or not header.is_file() or not cpp_file.is_file():
        raise AssertionError(f"missing generated wave5c outputs under {shaders_out}")

    for stage, entry in (
        ("compute", "W5CE2ESpecKernel"),
        ("compute", "W5CE2EDefaultWaveKernel"),
        ("vertex", "W5CE2EPipe_vertex"),
        ("fragment", "W5CE2EPipe_fragment"),
        ("compute", "W5CE2EPipe_compute"),
    ):
        spv_out = shaders_out / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi, stage, entry, out_path=spv_out, emit_directly=True, profile='spirv_1_5', cwd=shaders_out, label=entry)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w5c_driver.cpp"
        driver_exe = out_dir / "w5c_driver"
        driver_cpp.write_text(
            '#include "impl/w5c/wave5c_spec_wavesize.adhd.h"\n'
            "#include <cassert>\n"
            "int main(){\n"
            "    using namespace NWB;\n"
            "    WaveAwareMockCmd waveCmd{};\n"
            "    ::GpuSpan<::u32> outWords{};\n"
            "    ::GpuSpan<::f32> outFloats{};\n"
            "    assert(W5CE2ESpecKernelGpuKernel::s_WaveSize == 32u);\n"
            "    assert(W5CE2ESpecKernelGpuKernel::s_SpecConstCount == 4u);\n"
            "    assert(W5CE2EDefaultWaveKernelGpuKernel::s_WaveSize == 0u);\n"
            "    assert(W5CE2EDefaultWaveKernelGpuKernel::s_SpecConstCount == 1u);\n"
            "    assert(W5CE2EPipe::s_VertexWaveSize == 64u);\n"
            "    assert(W5CE2EPipe::s_FragmentWaveSize == 32u);\n"
            "    assert(W5CE2EPipe::s_ComputeWaveSize == 16u);\n"
            "    assert(W5CE2EPipe::s_SpecConstCount == 2u);\n"
            "    const ::u32 rc = Verify5CHostValues(waveCmd, outWords, outFloats);\n"
            "    assert(rc == 0u);\n"
            "    ::u32 cpuWords[4] = {};\n"
            "    ::f32 cpuFloats[4] = {};\n"
            "    W5CE2ESpecKernelGpuKernel::RunCpu(4u, ::Span<::u32>(cpuWords, 4u), ::Span<::f32>(cpuFloats, 4u));\n"
            "    assert(cpuWords[2] == 9u && cpuFloats[2] == -0.5f);\n"
            "    W5CE2ESpecKernelGpuKernel::SpecConstants cpuSpec{};\n"
            "    cpuSpec.c_Enable = false;\n"
            "    cpuSpec.c_Gain = 4.0f;\n"
            "    cpuSpec.c_Mode = 19u;\n"
            "    cpuSpec.c_Offset = -5;\n"
            "    W5CE2ESpecKernelGpuKernel::RunCpu(cpuSpec, 4u, ::Span<::u32>(cpuWords, 4u), ::Span<::f32>(cpuFloats, 4u));\n"
            "    assert(cpuWords[2] == 2u && cpuFloats[2] == -1.0f);\n"
            "    return rc == 0u ? 0 : static_cast<int>(rc);\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, cpp_file], out_dir, driver_exe, cwd=root, run_cwd=root, build_timeout=30, run_timeout=30, label='C++ harness')

    print("PASS: wave5c e2e CLI tests")

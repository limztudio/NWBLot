import pathlib
import re

from .gpu_fixtures import (
    make_mock_resident_adhd,
    make_mock_resident_methods_cpp,
    make_mock_spec_guard_cpp,
    make_mock_wb_handles_adhd,
    make_mock_wb_handles_cpp,
)
from .toolchain import REPO_ROOT, compile_and_run_cxx, compile_slang_spirv, resolve_cxx_compiler, run_adhd_compiler


def run_cpu_gpu_task_dependencies_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    work = root / "group2_unification_e2e"
    src_root = work / "src"
    graph_dir = src_root / "impl" / "g2"
    out_dir = work / "out"
    shaders_out = out_dir / "impl" / "g2"
    graph_dir.mkdir(parents=True)
    shaders_out.mkdir(parents=True)

    (out_dir / "mock_g2_rhi.h").write_text(
        "#pragma once\n"
        "#include <core/task/gpu/types.h>\n"
        "#include <global/expected.h>\n"
        "#include <global/gpu_span.h>\n"
        "#include <global/name.h>\n"
        "#include <string>\n"
        "#include <vector>\n\n"
        + make_mock_wb_handles_cpp("MockG2", include_bool=True)
        + "struct MockG2Cmd final{\n"
        "    MockG2Cmd& writeBackBatch(){ return *this; }\n"
        "    void discardLastUnrecorded(::u32){ ++discardCount; }\n"
        "    ::u32 discardCount = 0u;\n"
        "    ::u32 dispatchCount = 0u;\n"
        "    ::u32 indirectResourceCalls = 0u;\n"
        "    ::u32 indirectDispatches = 0u;\n"
        "    ::u32 uploadSpanCount = 0u;\n"
        "    std::vector<::b8> uploadInitialHistory;\n"
        "    ::u32 committedCount = 0u;\n"
        "    std::vector<::GpuResourceBinding> lastResources;\n"
        "    void bindKernel(const ::Name, ::AStringView, const ::u32){}\n"
        "    ::b8 lastBindSucceeded()const{ return true; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<::usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>& b){ lastResources.assign(b.begin(), b.end()); }\n"
        "    template<::usize N, typename I>\n"
        "    I declareKernelResourcesWithIndirect(const ::GpuResourceBindings<N>& b, const I& ib){\n"
        "        lastResources.assign(b.begin(), b.end());\n"
        "        ++indirectResourceCalls;\n"
        "        return ib;\n"
        "    }\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){}\n"
        "    template<typename P>\n"
        "    ::u32 uploadKernelParams(const P&){ return 400u; }\n"
        "    void dispatch(::u32, ::u32, ::u32){ ++dispatchCount; }\n"
        "    void dispatchIndirect(const ::GpuRawBuffer&, ::u32){ ++indirectDispatches; }\n"
        "    template<typename T>\n"
        "    ::GpuSpan<T> uploadReadOnlySpan(const ::Span<const T> s){\n"
        "        ++uploadSpanCount;\n"
        "        return ::GpuSpan<T>(201u, static_cast<::u32>(s.size()), 0u);\n"
        "    }\n"
        "    template<typename T>\n"
        "    MockG2WbHandle<T> stageWriteBackSpan(const ::Span<T> s, const ::b8 uploadInitial){\n"
        "        uploadInitialHistory.push_back(uploadInitial);\n"
        "        MockG2WbHandle<T> h;\n"
        "        h.span = ::GpuSpan<T>(301u, static_cast<::u32>(s.size()), 0u);\n"
        "        h.valid = !s.empty();\n"
        "        h.uploadInitial = uploadInitial;\n"
        "        return h;\n"
        "    }\n"
        "    template<typename T>\n"
        "    void commitWriteBackSpan(const MockG2WbHandle<T>& h){ if(h.valid) ++committedCount; }\n"
        "    MockG2WbHandle<::f32> stageWriteBackSimdFloat4(const ::SIMDVectorSingle&, const ::b8 uploadInitial){\n"
        "        uploadInitialHistory.push_back(uploadInitial);\n"
        "        MockG2WbHandle<::f32> h;\n"
        "        h.span = ::GpuSpan<::f32>(360u, 4u, 0u);\n"
        "        h.valid = true;\n"
        "        h.uploadInitial = uploadInitial;\n"
        "        return h;\n"
        "    }\n"
        "    MockG2WbHandle<::f64> stageWriteBackSimdDouble4(const ::SIMDVectorDouble&, const ::b8 uploadInitial){\n"
        "        uploadInitialHistory.push_back(uploadInitial);\n"
        "        MockG2WbHandle<::f64> h;\n"
        "        h.span = ::GpuSpan<::f64>(361u, 4u, 0u);\n"
        "        h.valid = true;\n"
        "        h.uploadInitial = uploadInitial;\n"
        "        return h;\n"
        "    }\n"
        "    ::b8 hasPendingWriteBackSimdFloat4(const ::SIMDVectorSingle&)const noexcept{ return false; }\n"
        "    ::b8 hasPendingWriteBackSimdDouble4(const ::SIMDVectorDouble&)const noexcept{ return false; }\n"
        "    MockG2BoolWbHandle stageWriteBackBool(const ::Span<::b8> s, const ::b8 uploadInitial){\n"
        "        uploadInitialHistory.push_back(uploadInitial);\n"
        "        MockG2BoolWbHandle h;\n"
        "        h.span = ::GpuSpan<::u32>(350u, static_cast<::u32>(s.size()), 0u);\n"
        "        h.valid = !s.empty();\n"
        "        h.uploadInitial = uploadInitial;\n"
        "        return h;\n"
        "    }\n"
        "    void commitWriteBackBool(const MockG2BoolWbHandle& h){ if(h.valid) ++committedCount; }\n"
        + make_mock_resident_methods_cpp()
        + "};\n\n"
        "struct MockG2GraphPass final{\n"
        "    struct Options{ ::u32 requiredWaveSize = 32u; };\n"
        "    Options shaderLoadOptions()const{ return {}; }\n"
        "    MockG2Cmd cmd;\n"
        "    ::b8 upstreamDeps = false;\n"
        "    mutable ::u32 hasUpstreamCalls = 0u;\n"
        "    ::u32 depCount = 0u;\n"
        "    ::u32 cpuBarriers = 0u;\n"
        "    ::u32 submits = 0u;\n"
        "    ::u32 indirectSubmits = 0u;\n"
        "    void addTaskDependency(const ::NWB::Core::GpuTaskId& dep){ if(dep.valid()) ++depCount; }\n"
        "    template<::usize N>\n"
        "    ::b8 hasUpstreamGraphDependencies(const ::GpuResourceBindings<N>&)const{\n"
        "        ++hasUpstreamCalls;\n"
        "        return upstreamDeps;\n"
        "    }\n"
        "    ::Expected<::NWB::Core::GpuTaskId> submitCpuCompletedBarrier(){ ++cpuBarriers; return ::NWB::Core::GpuTaskId{ 1ull, cpuBarriers }; }\n"
        "    template<::usize N, typename FnT>\n"
        "    ::Expected<::NWB::Core::GpuTaskId> submit(const ::GpuResourceBindings<N>&, const ::StringView var, FnT&& fn){\n"
        "        ++submits;\n"
        "        fn(cmd, var);\n"
        "        return ::NWB::Core::GpuTaskId{ 1ull, submits };\n"
        "    }\n"
        "    template<::usize N, typename IndT, typename FnT>\n"
        "    ::Expected<::NWB::Core::GpuTaskId> submitWithIndirect(const ::GpuResourceBindings<N>&, const IndT& ib, const ::StringView var, FnT&& fn){\n"
        "        ++indirectSubmits;\n"
        "        fn(cmd, var, ib);\n"
        "        return ::NWB::Core::GpuTaskId{ 1ull, indirectSubmits };\n"
        "    }\n"
        "    template<typename T>\n"
        "    ::GpuSpan<T> uploadReadOnlySpan(const ::Span<const T> s){ return cmd.uploadReadOnlySpan<T>(s); }\n"
        "    template<typename T>\n"
        "    MockG2WbHandle<T> stageWriteBackSpan(const ::Span<T> s, const ::b8 u){ return cmd.stageWriteBackSpan<T>(s, u); }\n"
        "    template<typename T>\n"
        "    void commitWriteBackSpan(const MockG2WbHandle<T>& h){ cmd.commitWriteBackSpan<T>(h); }\n"
        "    MockG2WbHandle<::f32> stageWriteBackSimdFloat4(const ::SIMDVectorSingle& v, const ::b8 u){ return cmd.stageWriteBackSimdFloat4(v, u); }\n"
        "    MockG2WbHandle<::f64> stageWriteBackSimdDouble4(const ::SIMDVectorDouble& v, const ::b8 u){ return cmd.stageWriteBackSimdDouble4(v, u); }\n"
        "    ::b8 hasPendingWriteBackSimdFloat4(const ::SIMDVectorSingle& v)const noexcept{ return cmd.hasPendingWriteBackSimdFloat4(v); }\n"
        "    ::b8 hasPendingWriteBackSimdDouble4(const ::SIMDVectorDouble& v)const noexcept{ return cmd.hasPendingWriteBackSimdDouble4(v); }\n"
        "    MockG2BoolWbHandle stageWriteBackBool(const ::Span<::b8> s, const ::b8 u){ return cmd.stageWriteBackBool(s, u); }\n"
        "    void commitWriteBackBool(const MockG2BoolWbHandle& h){ cmd.commitWriteBackBool(h); }\n"
        + make_mock_resident_methods_cpp("cmd.")
        + "};\n",
        encoding="utf-8",
    )

    mock_adhd = graph_dir / "mock_g2.adhd"
    mock_adhd.write_text(
        make_mock_wb_handles_adhd("mock_g2_rhi.h", "MockG2", include_bool=True)
        + "[cpp_header(\"mock_g2_rhi.h\"), cpp_name(\"::MockG2Cmd\")]\r\n"
        "extern class MockG2Cmd{\r\n"
        "    void bindKernel(const Name id, const StringView v, const u32 requiredWaveSize);\r\n"
        "    void declareKernelResources<B>(const B b);\r\n"
        "    I declareKernelResourcesWithIndirect<B, I>(const B b, const I ib);\r\n"
        "    void setPushConstants<P>(const P p);\r\n"
        "    void dispatch(const u32 x, const u32 y, const u32 z);\r\n"
        "    void dispatchIndirect(const GpuRawBuffer b, const u32 off);\r\n"
        "    GpuSpan<T> uploadReadOnlySpan<T>(const Span<T> s);\r\n"
        "    MockG2WbHandle<T> stageWriteBackSpan<T>(mut Span<T> d, const b8 uploadInitial);\r\n"
        "    void commitWriteBackSpan<T>(const MockG2WbHandle<T> h);\r\n"
        "    MockG2WbHandle<f32> stageWriteBackSimdFloat4(mut VectorSingle v, const b8 uploadInitial);\r\n"
        "    MockG2WbHandle<f64> stageWriteBackSimdDouble4(mut VectorDouble v, const b8 uploadInitial);\r\n"
        "    b8 hasPendingWriteBackSimdFloat4(const VectorSingle v)const;\r\n"
        "    b8 hasPendingWriteBackSimdDouble4(const VectorDouble v)const;\r\n"
        "    MockG2BoolWbHandle stageWriteBackBool(mut Span<b8> d, const b8 uploadInitial);\r\n"
        "    void commitWriteBackBool(const MockG2BoolWbHandle h);\r\n"
        + make_mock_resident_adhd()
        + "}\r\n"
        "[cpp_header(\"mock_g2_rhi.h\"), cpp_name(\"::MockG2GraphPass\")]\r\n"
        "extern class MockG2GraphPass{\r\n"
        "    void addTaskDependency(const GpuTaskId dep);\r\n"
        "    b8 hasUpstreamGraphDependencies<const usize N>(const GpuResourceBindings<N> b)const;\r\n"
        "    Expected<GpuTaskId> submitCpuCompletedBarrier();\r\n"
        "    Expected<GpuTaskId> submit<const usize N, FnT>(const GpuResourceBindings<N> b, const StringView v, const FnT f);\r\n"
        "    Expected<GpuTaskId> submitWithIndirect<const usize N, IndT, FnT>(const GpuResourceBindings<N> b, const IndT ib, const StringView v, const FnT f);\r\n"
        "    GpuSpan<T> uploadReadOnlySpan<T>(const Span<T> s);\r\n"
        "    MockG2WbHandle<T> stageWriteBackSpan<T>(mut Span<T> d, const b8 uploadInitial);\r\n"
        "    void commitWriteBackSpan<T>(const MockG2WbHandle<T> h);\r\n"
        "    MockG2WbHandle<f32> stageWriteBackSimdFloat4(mut VectorSingle v, const b8 uploadInitial);\r\n"
        "    MockG2WbHandle<f64> stageWriteBackSimdDouble4(mut VectorDouble v, const b8 uploadInitial);\r\n"
        "    b8 hasPendingWriteBackSimdFloat4(const VectorSingle v)const;\r\n"
        "    b8 hasPendingWriteBackSimdDouble4(const VectorDouble v)const;\r\n"
        "    MockG2BoolWbHandle stageWriteBackBool(mut Span<b8> d, const b8 uploadInitial);\r\n"
        "    void commitWriteBackBool(const MockG2BoolWbHandle h);\r\n"
        + make_mock_resident_adhd()
        + "}\r\n",
        encoding="utf-8",
    )

    graph_source = graph_dir / "group2_fx.adhd"
    graph_source.write_text(
        "#include \"impl/g2/mock_g2.adhd\"\r\n\r\n"
        "class GpuOwnedDualRawBuffer{\r\n"
        "    private GpuRawBuffer m_ro;\r\n"
        "    private Array<u8, 12u> m_host;\r\n"
        "    public const Array<u8, 12u> readCpu()const{ return this.m_host; }\r\n"
        "    public GpuRWRawBuffer gpuRaw()const{ return GpuRWRawBuffer(this.m_ro.slot); }\r\n"
        "    public void setSlot(const u32 slot){ this.m_ro = GpuRawBuffer(slot); }\r\n"
        "    public GpuRawBuffer acquireGpuRead(mut MockG2Cmd c)const{ return this.m_ro; }\r\n"
        "    public GpuRawBuffer prepareGraphRead(mut MockG2GraphPass p)const{ return this.m_ro; }\r\n"
        "}\r\n\r\n"
        "class G2RedStruct{\r\n"
        "    public u32 total = 0u;\r\n"
        "    public f32 weight = 1.0f;\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(4)]\r\n"
        "void G2Stage5Kernel(const Ptr<u32> roPtr, const GpuSpan<u32> inVals, mut GpuSpan<u32> mutVals, out GpuSpan<u32> outVals){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    const u32 v = roPtr[idx] + inVals[idx];\r\n"
        "    mutVals[idx] = mutVals[idx] + v;\r\n"
        "    outVals[idx] = v * 2u;\r\n"
        "}\r\n\r\n"
        "class G2Runner{\r\n"
        "    public void addToAcc(const u32 v, mut f32 acc){ acc += cast<f32>(v); }\r\n\r\n"
        "    public void runRangeIndirectAndReductions(\r\n"
        "        mut MockG2Cmd cmd,\r\n"
        "        mut MockG2GraphPass pass,\r\n"
        "        const Vector<u32> inVec,\r\n"
        "        mut Vector<u32> uncondVec,\r\n"
        "        mut Vector<u32> condVec,\r\n"
        "        mut Vector<u32> rangeMutVec,\r\n"
        "        const GpuOwnedDualRawBuffer indDualRaw,\r\n"
        "        mut u32 prodOut,\r\n"
        "        mut f64 sumF64,\r\n"
        "        mut f16 sumF16,\r\n"
        "        mut VectorSingle sumVecF,\r\n"
        "        mut VectorDouble sumVecD,\r\n"
        "        mut G2RedStruct redStruct,\r\n"
        "        mut b8 anyBig,\r\n"
        "        mut b8 allNonZero,\r\n"
        "        mut f32 methAcc,\r\n"
        "        const u64 thr\r\n"
        "    ){\r\n"
        "        [numthreads(4, 1, 1), cpu_threshold(thr)]\r\n"
        "        gpu_for(cmd, mut auto elem : rangeMutVec){\r\n"
        "            elem = elem + 10u;\r\n"
        "        }\r\n\r\n"
        "        [numthreads(4, 1, 1), cpu_threshold(thr)]\r\n"
        "        gpu_for stepThr(pass, u32 i = 0u; i < 4u; ++i){\r\n"
        "            const u32 v = inVec[i];\r\n"
        "            uncondVec[i] = v * 3u;\r\n"
        "            if(i >= 1u){ condVec[i] = v + 1u; }\r\n"
        "            prodOut *= (v + 1u);\r\n"
        "            sumF64 += cast<f64>(v);\r\n"
        "            sumF16 += cast<f16>(1.0f);\r\n"
        "            sumVecF += VectorSingle(cast<f32>(v), 1.0f, 0.5f, 0.25f);\r\n"
        "            sumVecD += VectorDouble(cast<f64>(v), 2.0, 0.5, 0.25);\r\n"
        "            redStruct.total += v;\r\n"
        "            redStruct.weight *= 2.0f;\r\n"
        "            anyBig = anyBig || (v >= 3u);\r\n"
        "            allNonZero = allNonZero && (v > 0u);\r\n"
        "            this.addToAcc(v, methAcc);\r\n"
        "        }\r\n\r\n"
        "        gpu_for(pass, indirect(indDualRaw, 0u), u32 i) : stepThr {\r\n"
        "            condVec[i] = condVec[i] + 5u;\r\n"
        "        }\r\n"
        "    }\r\n\r\n"
        "    public b8 runStage5GraphDispatch(const u32 count,\r\n"
        "        mut MockG2GraphPass pass,\r\n"
        "        const Ptr<u32> roPtr,\r\n"
        "        const Vector<u32> hostIn,\r\n"
        "        mut Vector<u32> hostMut,\r\n"
        "        mut Vector<u32> hostOut\r\n"
        "    ){\r\n"
        "        const Expected<GpuTaskId> tid = GpuGraphDispatch(pass, G2Stage5Kernel, count, roPtr, hostIn, hostMut, hostOut);\r\n"
        "        return tid.has_value() && tid.value().valid();\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    comp_res = run_adhd_compiler(
        compiler,
        [
            '--input', str(mock_adhd),
            '--input', str(graph_source),
            '--output', str(shaders_out),
            '--namespace', 'NWB::Impl::G2E2E',
            '-I', str(src_root),
            '--cpp-include-dir', str(out_dir),
            '--cpp-include-dir', str(REPO_ROOT),
        ],
        cwd=work,
    )
    if comp_res.returncode != 0:
        raise AssertionError(f"group2_fx compile failed:\n{comp_res.stdout}\n{comp_res.stderr}")

    slangi = shaders_out / "group2_fx.adhd.slangi"
    slang_text = slangi.read_text(encoding="utf-8", errors="replace")
    entries = re.findall(r"\[shader\(\"compute\"\)\]\s*(?:\[[^\]]+\]\s*)*void\s+([A-Za-z0-9_]+)\s*\(", slang_text)
    if len(entries) != 4:
        raise AssertionError(f"Expected 4 compute entry points in group2_fx, got {entries!r}")

    slangc_caps = [
        "-capability", "SPV_KHR_non_semantic_info",
        "-capability", "SPV_GOOGLE_user_type",
        "-capability", "spvGroupNonUniform",
        "-capability", "spvGroupNonUniformBallot",
        "-capability", "spvGroupNonUniformVote",
        "-capability", "spvGroupNonUniformArithmetic",
        "-capability", "spvGroupNonUniformQuad",
        "-capability", "spvAtomicFloat32AddEXT",
        "-capability", "spvAtomicFloat32MinMaxEXT",
        "-capability", "spvInt64Atomics",
        "-capability", "spvShaderNonUniform",
    ]
    for entry in entries:
        spv_out = shaders_out / f"{entry}.spv"
        compile_slang_spirv(
            compiler,
            slangi,
            'compute',
            entry,
            out_path=spv_out,
            emit_directly=True,
            profile='spirv_1_5',
            extra_args=[*slangc_caps],
            cwd=shaders_out,
            label=entry,
        )

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "g2_driver.cpp"
        driver_exe = out_dir / "g2_driver"
        driver_cpp.write_text(
            '#include "impl/g2/group2_fx.adhd.h"\n'
            '#include "mock_g2_rhi.h"\n'
            "#include <cassert>\n"
            "#include <cmath>\n"
            "#include <new>\n"
            "#include <vector>\n\n"
            "struct TestArenaG2 final{\n"
            "    void* allocate(usize alignment, usize bytes){ return ::operator new(bytes, std::align_val_t(alignment)); }\n"
            "    void deallocate(void* ptr, usize alignment, usize){ ::operator delete(ptr, std::align_val_t(alignment)); }\n"
            "};\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::G2E2E;\n"
            "    TestArenaG2 arena;\n"
            "    G2Runner runner;\n"
            "    MockG2Cmd cmd;\n"
            "    MockG2GraphPass pass;\n"
            "    GpuOwnedDualRawBuffer indDual;\n"
            "    indDual.setSlot(99u);\n\n"
            "    ::Vector<::u32, TestArenaG2> inVec(arena);\n"
            "    inVec.push_back(1u); inVec.push_back(2u); inVec.push_back(3u); inVec.push_back(4u);\n"
            "    ::Vector<::u32, TestArenaG2> uncondVec(4u, 0u, arena);\n"
            "    ::Vector<::u32, TestArenaG2> condVec(4u, 0u, arena);\n"
            "    ::Vector<::u32, TestArenaG2> rangeVec(4u, 5u, arena);\n"
            "    ::u32 prodOut = 1u;\n"
            "    ::f64 sumF64 = 0.0;\n"
            "    ::Float16 sumF16 = ::Float16(0.0f);\n"
            "    ::SIMDVectorSingle sumVecF = ::VectorZero();\n"
            "    ::SIMDVectorDouble sumVecD = ::VectorDoubleZero();\n"
            "    G2RedStruct redStruct;\n"
            "    ::b8 anyBig = false;\n"
            "    ::b8 allNonZero = true;\n"
            "    ::f32 methAcc = 0.0f;\n\n"
            "    runner.runRangeIndirectAndReductions(\n"
            "        cmd, pass, inVec, uncondVec, condVec, rangeVec, indDual,\n"
            "        prodOut, sumF64, sumF16, sumVecF, sumVecD, redStruct, anyBig, allNonZero, methAcc, 1024ull\n"
            "    );\n"
            "    assert(cmd.dispatchCount == 0u);\n"
            "    assert(pass.hasUpstreamCalls == 1u);\n"
            "    assert(pass.cpuBarriers == 1u);\n"
            "    assert(pass.depCount == 1u);\n"
            "    assert(pass.submits == 0u);\n"
            "    assert(pass.indirectSubmits == 1u);\n"
            "    assert(pass.cmd.indirectResourceCalls == 1u);\n"
            "    assert(pass.cmd.indirectDispatches == 1u);\n"
            "    for(u32 i = 0u; i < 4u; ++i){\n"
            "        assert(rangeVec[i] == 15u);\n"
            "        assert(uncondVec[i] == (i + 1u) * 3u);\n"
            "    }\n"
            "    assert(condVec[0] == 0u && condVec[1] == 3u && condVec[2] == 4u && condVec[3] == 5u);\n"
            "    assert(prodOut == 2u * 3u * 4u * 5u);\n"
            "    assert(std::fabs(sumF64 - 10.0) < 1e-9);\n"
            "    assert(std::fabs(static_cast<float>(sumF16) - 4.0f) < 1e-2f);\n"
            "    assert(std::fabs(::VectorGetX(sumVecF) - 10.0f) < 1e-4f && std::fabs(::VectorGetY(sumVecF) - 4.0f) < 1e-4f);\n"
            "    assert(std::fabs(::VectorDoubleGetX(sumVecD) - 10.0) < 1e-9 && std::fabs(::VectorDoubleGetY(sumVecD) - 8.0) < 1e-9);\n"
            "    assert(redStruct.total == 10u && std::fabs(redStruct.weight - 16.0f) < 1e-4f);\n"
            "    assert(anyBig && allNonZero);\n"
            "    assert(std::fabs(methAcc - 10.0f) < 1e-4f);\n\n"
            "    pass.upstreamDeps = true;\n"
            "    pass.cmd.uploadInitialHistory.clear();\n"
            "    runner.runRangeIndirectAndReductions(\n"
            "        cmd, pass, inVec, uncondVec, condVec, rangeVec, indDual,\n"
            "        prodOut, sumF64, sumF16, sumVecF, sumVecD, redStruct, anyBig, allNonZero, methAcc, 1024ull\n"
            "    );\n"
            "    assert(pass.hasUpstreamCalls == 2u);\n"
            "    assert(pass.cpuBarriers == 1u);\n"
            "    assert(pass.depCount == 2u);\n"
            "    assert(pass.submits == 1u);\n"
            "    assert(pass.indirectSubmits == 2u);\n"
            "    assert(!pass.cmd.uploadInitialHistory.empty() && pass.cmd.uploadInitialHistory[0] == false);\n\n"
            "    ::GpuPtr<::u32> roPtr(0x12340000ull);\n"
            "    ::Vector<::u32, TestArenaG2> mutVec(4u, 7u, arena);\n"
            "    ::Vector<::u32, TestArenaG2> outVec(4u, 9u, arena);\n"
            "    pass.cmd.uploadInitialHistory.clear();\n"
            "    assert(runner.runStage5GraphDispatch(0u, pass, roPtr, inVec, mutVec, outVec));\n"
            "    assert(pass.cpuBarriers == 2u && pass.submits == 1u && pass.cmd.uploadInitialHistory.empty());\n"
            "    assert(runner.runStage5GraphDispatch(4u, pass, roPtr, inVec, mutVec, outVec));\n"
            "    assert(pass.submits == 2u);\n"
            "    assert(pass.cmd.uploadInitialHistory.size() == 2u);\n"
            "    assert(pass.cmd.uploadInitialHistory[0] == true && pass.cmd.uploadInitialHistory[1] == false);\n"
            "    assert(pass.cmd.lastResources.size() == 4u);\n"
            "    assert(pass.cmd.lastResources[0].kind == ::GpuResourceKind::DeviceAddress && pass.cmd.lastResources[0].deviceAddress == 0x12340000ull);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, shaders_out / 'mock_g2.adhd.cpp', shaders_out / 'group2_fx.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')

    print("PASS: group2 cpu-gpu unification e2e CLI tests")


def run_cpu_portability_and_auto_dispatch_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    work = root / "group4_e2e"
    src_root = work / "src"
    auto_dispatch_dir = src_root / "impl" / "g4"
    out_dir = work / "out"
    shaders_out = out_dir / "impl" / "g4"
    auto_dispatch_dir.mkdir(parents=True)
    shaders_out.mkdir(parents=True)

    (out_dir / "mock_g4_rhi.h").write_text(
        "#pragma once\n"
        "#include <core/task/gpu/types.h>\n"
        "#include <global/expected.h>\n"
        "#include <global/gpu_span.h>\n"
        "#include <global/name.h>\n"
        "#include <vector>\n\n"
        + make_mock_spec_guard_cpp()
        + make_mock_wb_handles_cpp("MockG4", include_bool=False)
        + "struct MockG4Cmd{\n"
        "    ::u32 dispatchCount = 0u;\n"
        "    ::u32 lastGroupX = 0u;\n"
        "    ::u32 specPushCount = 0u;\n"
        "    ::u32 specPopCount = 0u;\n"
        "    ::u32 resourceDeclCount = 0u;\n"
        "    ::u32 stageWriteBackCount = 0u;\n"
        "    ::u32 commitWriteBackCount = 0u;\n"
        "    ::u32 uploadRawCount = 0u;\n"
        "    ::u32 uploadConstantCount = 0u;\n"
        "    void bindKernel(const ::Name, const ::StringView, const ::u32){}\n"
        "    ::b8 bindOk = true;\n"
        "    ::u32 discarded = 0u;\n"
        "    MockG4Cmd& writeBackBatch(){ return *this; }\n"
        "    void discardLastUnrecorded(::u32){ ++discarded; }\n"
        "    ::b8 lastBindSucceeded()const{ return bindOk; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<typename S>\n"
        "    MockSpecGuard pushSpecializations(const S&){ ++specPushCount; return MockSpecGuard(&specPopCount); }\n"
        "    template<::usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){ ++resourceDeclCount; }\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){}\n"
        "    void dispatch(const ::u32 x, const ::u32, const ::u32){ ++dispatchCount; lastGroupX = x; }\n"
        + make_mock_resident_methods_cpp()
        + "    template<typename T>\n"
        "    MockG4WbHandle<T> stageWriteBackSpan(const ::Span<T>& dst, const ::b8 uploadInitial){\n"
        "        ++stageWriteBackCount;\n"
        "        MockG4WbHandle<T> h;\n"
        "        h.span = ::GpuSpan<T>(401u + stageWriteBackCount, static_cast<::u32>(dst.size()), 0u);\n"
        "        h.valid = !dst.empty();\n"
        "        h.uploadInitial = uploadInitial;\n"
        "        return h;\n"
        "    }\n"
        "    template<typename T>\n"
        "    void commitWriteBackSpan(const MockG4WbHandle<T>& h){ if(h.valid) ++commitWriteBackCount; }\n"
        "    ::GpuRawBuffer uploadReadOnlyRaw(const ::Span<const ::u8>&){\n"
        "        ++uploadRawCount;\n"
        "        return ::GpuRawBuffer(501u + uploadRawCount);\n"
        "    }\n"
        "    template<typename T>\n"
        "    ::GpuConstant<T> uploadConstant(const T&){\n"
        "        ++uploadConstantCount;\n"
        "        return ::GpuConstant<T>(601u + uploadConstantCount);\n"
        "    }\n"
        "};\n"
        "struct MockG4GraphPass final : MockG4Cmd{\n"
        "    struct RawWriteBack{ ::GpuRWRawBuffer buffer; ::u32 entryIndex = 0u; ::b8 valid = true; ::b8 reused = false; };\n"
        "    ::b8 upstream = false;\n"
        "    ::u32 barriers = 0u;\n"
        "    ::GpuResourceBinding queried{};\n"
        "    ::GpuRawBuffer findResidentRaw(::Span<const ::u8>)const{ return ::GpuRawBuffer(701u); }\n"
        "    ::b8 hasUpstreamGraphDependencies(const ::GpuResourceBindings<1u>& bindings){ queried = bindings[0u]; return upstream; }\n"
        "    RawWriteBack stageWriteBackRaw(::Span<::u8>, ::b8){ return { ::GpuRWRawBuffer(701u) }; }\n"
        "    void commitWriteBackRaw(const RawWriteBack&){ ++commitWriteBackCount; }\n"
        "    ::Expected<::NWB::Core::GpuTaskId> submitCpuCompletedBarrier(){ return ::NWB::Core::GpuTaskId{ 1ull, ++barriers }; }\n"
        "    template<::usize N, typename FnT>\n"
        "    ::Expected<::NWB::Core::GpuTaskId> submit(const ::GpuResourceBindings<N>&, ::StringView variant, FnT&& fn){\n"
        "        fn(*this, variant);\n"
        "        return ::NWB::Core::GpuTaskId{ 1ull, dispatchCount };\n"
        "    }\n"
        "};\n",
        encoding="utf-8",
    )

    mock_adhd = auto_dispatch_dir / "mock_g4.adhd"
    mock_adhd.write_text(
        make_mock_wb_handles_adhd("mock_g4_rhi.h", "MockG4", include_bool=False)
        + "[cpp_header(\"mock_g4_rhi.h\"), cpp_name(\"::MockG4Cmd\")]\r\n"
        "extern class MockG4Cmd{\r\n"
        "    u32 dispatchCount;\r\n"
        "    u32 lastGroupX;\r\n"
        "    void bindKernel(const Name id, const StringView v, const u32 requiredWaveSize);\r\n"
        "    b8 lastBindSucceeded()const;\r\n"
        "    void declareKernelResources<B>(const B b);\r\n"
        "    void setPushConstants<P>(const P p);\r\n"
        "    void dispatch(const u32 x, const u32 y, const u32 z);\r\n"
        + make_mock_resident_adhd()
        + "    MockG4WbHandle<T> stageWriteBackSpan<T>(mut Span<T> s, const b8 upload);\r\n"
        "    void commitWriteBackSpan<T>(const MockG4WbHandle<T> h);\r\n"
        "    GpuRawBuffer uploadReadOnlyRaw(const Span<u8> s);\r\n"
        "    GpuConstant<T> uploadConstant<T>(const T c);\r\n"
        "}\r\n"
        "[cpp_header(\"mock_g4_rhi.h\"), cpp_name(\"::MockG4GraphPass\")]\r\n"
        "extern class MockG4GraphPass{\r\n"
        "    Expected<GpuTaskId> submit<const usize N, FnT>(const GpuResourceBindings<N> b, const StringView v, const FnT f);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    auto_dispatch_source = auto_dispatch_dir / "group4_e2e.adhd"
    auto_dispatch_source.write_text(
        "#include \"impl/g4/mock_g4.adhd\"\r\n\r\n"
        "[spec_const] const u32 kG4Mul = 2u;\r\n\r\n"
        "interface IG4Op{\r\n"
        "    f32 apply(const f32 x);\r\n"
        "    f32 currentScale()const;\r\n"
        "}\r\n"
        "class G4FixedOp : IG4Op{\r\n"
        "    public const GpuSpan<f32> weights;\r\n"
        "    public f32 apply(const f32 x)override{ return x * this.currentScale(); }\r\n"
        "    public f32 currentScale()const override{ return 13.0f + cast<f32>(this.weights.size()); }\r\n"
        "}\r\n"
        "class G4OpState : IG4Op{\r\n"
        "    public f32 scale = 2.0f;\r\n"
        "    public f32 bias = 1.0f;\r\n"
        "    public f32 apply(const f32 x)override{\r\n"
        "        this.scale = this.scale + 1.0f;\r\n"
        "        return x * this.scale + this.bias;\r\n"
        "    }\r\n"
        "    public f32 currentScale()const override{ return this.scale; }\r\n"
        "}\r\n"
        "class G4MutArr{\r\n"
        "    public Array<u32, 4u> slots;\r\n"
        "    public mut u32 operator[](const u32 i){ return this.slots[i]; }\r\n"
        "    public const u32 operator[](const u32 i)const{ return this.slots[i]; }\r\n"
        "}\r\n"
        "class G4Box<T>{\r\n"
        "    public GpuBuffer<T> items;\r\n"
        "}\r\n"
        "class G4Table{\r\n"
        "    public GpuBuffer<u32> rwBuf;\r\n"
        "    public GpuRWRawBuffer rawOut;\r\n"
        "    public GpuRWTexture2D<f32x4> texOut;\r\n"
        "    public GpuTexture1D<f32> tex1d;\r\n"
        "}\r\n"
        "T G4LoadAtTmpl<T>(const GpuBuffer<T> b, const u32 idx){ return b[idx]; }\r\n"
        "u32x4u G4ReadVecU(const GpuRawBuffer raw, const u32 off){ return raw.loadU32x4(off); }\r\n"
        "G4Box<u32> G4LoadBox(const GpuRawBuffer raw){ return raw.load<G4Box<u32>>(0u); }\r\n\r\n"
        "[gpu_kernel(16)]\r\n"
        "void G4ParityKernel(mut GpuSpan<f32> outVals, mut GpuSpan<u32> outWords, mut GpuRWRawBuffer stateBuf){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    const f32x3_i32 mi(1.0f, 2.0f, 3.0f, 4);\r\n"
        "    const f32x3_u32 mu(1.0f, 2.0f, 3.0f, 5u);\r\n"
        "    const u32 al = cast<u32>(align_of<f32x3_u32>());\r\n"
        "    Array<u32, 4u> a;\r\n"
        "    a.fill(6u);\r\n"
        "    a[0u] = 10u;\r\n"
        "    G4MutArr ma;\r\n"
        "    ma[2u] = a.front() + a.back() + a.at(1u) + al;\r\n"
        "    const f32 factor = 2.0f;\r\n"
        "    const i32 miW = mi.w;\r\n"
        "    const Func<16, f32(const f32)> fn = lambda[const factor, const miW](const f32 x) -> f32{ return x * factor + cast<f32>(miW); };\r\n"
        "    const f32 arg = fn(cast<f32>(mu.w));\r\n"
        "    const u32 stride = GpuInterfaceStateByteSize<G4OpState>();\r\n"
        "    const f32 iv = GpuDispatchInterface<IG4Op>(0u, stateBuf, idx * stride, 0.0f).apply(arg);\r\n"
        "    outVals[idx] = iv;\r\n"
        "    for(mut u32 w : outWords){\r\n"
        "        if(idx == 0u)\r\n"
        "            w = ma[2u];\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(16), cpu_threshold(8u)]\r\n"
        "void G4AutoKernel<T>(mut GpuSpan<u32> outVals, const GpuConstant<G4Table> tbl, const GpuRawBuffer rawVec, const GpuRawBuffer rawBox, const T mulVal){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    if(idx >= outVals.size())\r\n"
        "        return;\r\n"
        "    G4Table t = tbl.loadUniform();\r\n"
        "    const u32x4u vu = G4ReadVecU(rawVec, 0u);\r\n"
        "    const G4Box<u32> box = G4LoadBox(rawBox);\r\n"
        "    const u32 p1d = cast<u32>(t.tex1d.load(i32x2u(0, 0)));\r\n"
        "    const u32 v = (vu.x + G4LoadAtTmpl<u32>(box.items, 0u) + kG4Mul + p1d) * cast<u32>(mulVal);\r\n"
        "    outVals[idx] = v + idx;\r\n"
        "    t.rwBuf[idx] = v;\r\n"
        "    t.rawOut.storeU32(idx * 4u, v + 1u);\r\n"
        "    t.texOut.store(u32x2u(idx, 0u), f32x4(cast<f32>(v), 1.0f, 2.0f, 3.0f));\r\n"
        "}\r\n"
        "gpu_instantiate G4AutoKernel<u32>;\r\n\r\n"
        "[cpu_threshold(8u)]\r\n"
        "class G4AutoPipe{\r\n"
        "    [numthreads(4, 1, 1)]\r\n"
        "    public void compute(mut GpuSpan<u32> outVals, const u32 addVal){\r\n"
        "        const u32x3u tid = GpuIndex3();\r\n"
        "        if(tid.x < outVals.size())\r\n"
        "            outVals[tid.x] = outVals[tid.x] + addVal;\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(4), cpu_threshold(8u)]\r\n"
        "void G4RawAutoKernel(mut GpuRWRawBuffer bytes){\r\n"
        "    bytes.storeU32(GpuIndex() * 4u, GpuGroupIndex() + 1u);\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(2, 2, 2), cpu_threshold(8u)]\r\n"
        "void G4GridKernel(mut GpuSpan<u32> output){\r\n"
        "    const u32x3u tid = GpuIndex3();\r\n"
        "    if(tid.x == 65535u && tid.y == 65535u && tid.z < output.size())\r\n"
        "        output[tid.z] = tid.z + 1u;\r\n"
        "}\r\n\r\n"
        "class G4HostDriver{\r\n"
        "    public b8 checkFixedOp(const Span<u8> stateBytes){\r\n"
        "        const G4FixedOp op = G4FixedOp();\r\n"
        "        GpuRegisterCpuInterface<IG4Op, G4FixedOp>(1u, op);\r\n"
        "        const f32 direct = GpuDispatchInterface<IG4Op>(1u, -1.0f).currentScale();\r\n"
        "        const f32 withState = GpuDispatchInterface<IG4Op>(1u, stateBytes, 0u, -1.0f).currentScale();\r\n"
        "        GpuUnregisterCpuInterface<IG4Op>(1u);\r\n"
        "        GpuRegisterCpuInterface<IG4Op, G4OpState>(1u);\r\n"
        "        const f32 restored = GpuDispatchInterface<IG4Op>(1u, stateBytes, 0u, -1.0f).currentScale();\r\n"
        "        GpuUnregisterCpuInterface<IG4Op>(1u);\r\n"
        "        return direct == 13.0f && withState == -1.0f && restored == 0.0f;\r\n"
        "    }\r\n"
        "    public b8 runGridDirect(mut MockG4Cmd cmd, const u32 height, mut Span<u32> result){\r\n"
        "        return GpuDispatch(cmd, G4GridKernel, 8u, height, 1u, result);\r\n"
        "    }\r\n"
        "    public b8 runGridOverflow(mut MockG4Cmd cmd, mut Span<u32> result){\r\n"
        "        return GpuDispatchAuto(cmd, G4GridKernel, 1u << 24u, 1u << 20u, 1u << 20u, result);\r\n"
        "    }\r\n"
        "    public b8 runRawAuto(mut MockG4GraphPass pass, mut Span<u8> bytes){\r\n"
        "        const auto task = GpuDispatchAuto(pass, G4RawAutoKernel, 3u, bytes);\r\n"
        "        return task.has_value();\r\n"
        "    }\r\n"
        "    public b8 runCpuParity(mut Span<f32> outVals, mut Span<u32> outWords, mut Span<u8> stateBytes, out f32 unpackedScale){\r\n"
        "        G4OpState op;\r\n"
        "        op.scale = 3.0f;\r\n"
        "        op.bias = 5.0f;\r\n"
        "        GpuRegisterCpuInterface<IG4Op, G4OpState>(0u);\r\n"
        "        const u32 stride = GpuInterfaceStateByteSize<G4OpState>();\r\n"
        "        if(stateBytes.size() < outVals.size() * stride)\r\n"
        "            return false;\r\n"
        "        for(u32 i = 0u; i < outVals.size(); ++i){\r\n"
        "            if(!GpuPackInterfaceState(op, stateBytes, i * stride))\r\n"
        "                return false;\r\n"
        "        }\r\n"
        "        GpuRunCpu(G4ParityKernel, outVals.size(), outVals, outWords, stateBytes);\r\n"
        "        G4OpState afterOp;\r\n"
        "        if(!GpuUnpackInterfaceState(stateBytes, 0u, afterOp))\r\n"
        "            return false;\r\n"
        "        unpackedScale = afterOp.scale;\r\n"
        "        return true;\r\n"
        "    }\r\n"
        "    public b8 runDispatchAuto(mut MockG4Cmd cmd, mut Span<u32> outCpu, const G4Table tbl, const Span<u8> rawVec, const Span<u8> rawBox){\r\n"
        "        G4AutoKernel<u32>::SpecConstants sp;\r\n"
        "        sp.kG4Mul = 4u;\r\n"
        "        const b8 okSmallK = GpuDispatchAuto(cmd, G4AutoKernel<u32>, sp, 4u, outCpu, tbl, rawVec, rawBox, 3u);\r\n"
        "        const b8 okSmallP = GpuDispatchAuto(cmd, G4AutoPipe, 4u, outCpu, 10u);\r\n"
        "        const b8 okLargeK = GpuDispatchAuto(cmd, G4AutoKernel<u32>, sp, 16u, outCpu, tbl, rawVec, rawBox, 3u);\r\n"
        "        const b8 okLargeP = GpuDispatchAuto(cmd, G4AutoPipe, 16u, outCpu, 10u);\r\n"
        "        return okSmallK && okSmallP && okLargeK && okLargeP;\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    for inp_path, ns, o_dir in (
        (mock_adhd, 'NWB::Impl::G4E2E', shaders_out),
        (auto_dispatch_source, 'NWB::Impl::G4E2E', shaders_out),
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
            raise AssertionError(f"group4 compile failed for {inp_path.name}:\n{comp_res.stdout}\n{comp_res.stderr}")

    slangi = shaders_out / "group4_e2e.adhd.slangi"
    slangi_text = slangi.read_text(encoding="utf-8")
    tmpl_match = re.search(r"void\s+(G4AutoKernel\w+)\(", slangi_text)
    if tmpl_match is None:
        raise AssertionError("group4_e2e.adhd.slangi missing instantiated G4AutoKernel entrypoint")
    auto_kernel_entry = tmpl_match.group(1)

    for entry in ("G4ParityKernel", auto_kernel_entry, "G4AutoPipe_compute", "G4RawAutoKernel", "G4GridKernel"):
        compile_slang_spirv(
            compiler,
            slangi,
            "compute",
            entry,
            out_path=shaders_out / f"{entry}.spv",
            emit_directly=True,
            profile='spirv_1_5',
            extra_args=['-capability', 'spvShaderNonUniform'],
            cwd=shaders_out,
            validate=True,
            label=entry,
        )

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "g4_driver.cpp"
        driver_exe = out_dir / "g4_driver"
        driver_cpp.write_text(
            '#include "impl/g4/group4_e2e.adhd.h"\n'
            '#include "mock_g4_rhi.h"\n'
            "#include <cassert>\n"
            "#include <cmath>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::G4E2E;\n\n"
            "    ::f32 pOutVals[1] = { 0.0f };\n"
            "    ::u32 pOutWords[2] = { 0u, 0u };\n"
            "    ::u8 pState[64] = {};\n"
            "    ::f32 unpackedScale = 0.0f;\n"
            "    G4HostDriver drv;\n"
            "    assert(drv.checkFixedOp(::Span<const ::u8>(pState, sizeof(pState))));\n"
            "    using Registry = ::GpuCpuInterfaceDispatchRegistry<IG4Op>;\n"
            "    G4OpState op;\n"
            "    op.scale = 7.0f;\n"
            "    assert(Registry::RegisterValue(7u, op));\n"
            "    const auto first = Registry::Acquire(7u);\n"
            "    op.scale = 8.0f;\n"
            "    assert(Registry::RegisterValue(263u, op));\n"
            "    assert(Registry::RegisterStatic<G4OpState>(7u));\n"
            "    assert(Registry::Acquire(7u).instance()->currentScale() == 2.0f);\n"
            "    Registry::Unregister(7u);\n"
            "    assert(Registry::Acquire(263u).instance()->currentScale() == 8.0f);\n"
            "    assert(!Registry::Acquire(7u).instance());\n"
            "    ::Atomic<::b8> ready{false};\n"
            "    ::Thread reader([&](){\n"
            "        const auto snapshot = Registry::Acquire(263u);\n"
            "        ready.store(true);\n"
            "        for(::u32 i = 0u; i < 8192u; ++i){\n"
            "            const auto slot = Registry::Acquire(263u);\n"
            "            if(slot.instance())\n"
            "                assert(slot.instance()->currentScale() == 8.0f);\n"
            "        }\n"
            "        assert(snapshot.instance()->currentScale() == 8.0f);\n"
            "    });\n"
            "    while(!ready.load()) ::YieldThread();\n"
            "    for(::u32 i = 0u; i < 4096u; ++i){\n"
            "        assert(Registry::RegisterValue(263u, op));\n"
            "        if((i & 1u) != 0u) Registry::Unregister(263u);\n"
            "    }\n"
            "    Registry::Clear();\n"
            "    reader.join();\n"
            "    assert(!Registry::Acquire(263u).instance());\n"
            "    assert(first.instance()->currentScale() == 7.0f);\n"
            "    assert(drv.runCpuParity(::Span<::f32>(pOutVals, 1u), ::Span<::u32>(pOutWords, 2u), ::Span<::u8>(pState, sizeof(pState)), unpackedScale));\n"
            "    assert(std::fabs(unpackedScale - 4.0f) < 1e-4f);\n"
            "    assert(std::fabs(pOutVals[0] - 61.0f) < 1e-4f);\n"
            "    assert(pOutWords[0] == 38u && pOutWords[1] == 38u);\n\n"
            "    ::u32 boxItemData[4] = { 5u, 0u, 0u, 0u };\n"
            "    ::u32 vecData[4] = { 7u, 8u, 9u, 10u };\n"
            "    ::u32 rwBufData[4] = {};\n"
            "    ::u8 rawOutData[32] = {};\n"
            "    ::Float4 texOutData[4] = {};\n"
            "    ::f32 tex1dData[2] = { 3.0f, 0.0f };\n"
            "    G4Box<::u32> boxSlot{};\n"
            "    boxSlot.items = ::GpuBuffer<::u32>(20u);\n"
            "    G4Table tblHost{};\n"
            "    tblHost.rwBuf = ::GpuBuffer<::u32>(21u);\n"
            "    tblHost.rawOut = ::GpuRWRawBuffer(22u);\n"
            "    tblHost.texOut = ::GpuRWTexture2D<::Float4>(23u);\n"
            "    tblHost.tex1d = ::GpuTexture1D<::f32>(24u);\n"
            "    ::GpuCpuBindlessTable bindless;\n"
            "    bindless.bindBuffer(20u, ::Span<::u32>(boxItemData, 4u));\n"
            "    bindless.bindBuffer<::u32>(21u, ::Span<::u32>(rwBufData, 4u));\n"
            "    bindless.bindRawBuffer(22u, ::Span<::u8>(rawOutData, sizeof(rawOutData)));\n"
            "    bindless.bindTexture2D(23u, ::GpuCpuTexture2D<::Float4>(::Span<::Float4>(texOutData, 4u), 4u, 1u, 4u));\n"
            "    bindless.bindTexture1D(24u, ::GpuCpuTexture1D<const ::f32>(::Span<const ::f32>(tex1dData, 2u), 2u));\n"
            "    ::u32 autoOut[16] = {};\n"
            "    MockG4Cmd cmd;\n"
            "    {\n"
            "        ::GpuCpuBindlessScope scope(bindless);\n"
            "        assert(drv.runDispatchAuto(cmd, ::Span<::u32>(autoOut, 16u), tblHost, ::Span<::u8>(reinterpret_cast<::u8*>(vecData), sizeof(vecData)), ::Span<::u8>(reinterpret_cast<::u8*>(&boxSlot), sizeof(boxSlot))));\n"
            "    }\n"
            "    assert(rwBufData[0] == 57u && rwBufData[3] == 57u);\n"
            "    assert(autoOut[0] == 67u && autoOut[1] == 68u && autoOut[2] == 69u && autoOut[3] == 70u);\n"
            "    assert(std::fabs(texOutData[2].x - 57.0f) < 1e-4f);\n"
            "    ::u32 rawWord0 = 0u;\n"
            "    std::memcpy(&rawWord0, rawOutData, sizeof(rawWord0));\n"
            "    assert(rawWord0 == 58u);\n"
            "    assert(cmd.dispatchCount == 2u);\n"
            "    assert(cmd.specPushCount == 1u && cmd.specPopCount == 1u);\n"
            "    assert(cmd.resourceDeclCount == 2u);\n"
            "    assert(cmd.stageWriteBackCount == 2u && cmd.commitWriteBackCount == 2u);\n"
            "    assert(cmd.uploadRawCount == 2u && cmd.uploadConstantCount == 1u);\n"
            "    MockG4GraphPass pass;\n"
            "    ::u32 words[4] = {};\n"
            "    const auto bytes = ::Span<::u8>(reinterpret_cast<::u8*>(words), sizeof(words));\n"
            "    assert(drv.runRawAuto(pass, bytes));\n"
            "    assert(pass.queried.slot == 701u && pass.queried.access == ::GpuResourceAccess::ReadWrite);\n"
            "    assert(pass.barriers == 1u && pass.dispatchCount == 0u && pass.commitWriteBackCount == 0u);\n"
            "    assert(words[0] == 1u && words[2] == 3u && words[3] == 0u);\n"
            "    pass.upstream = true;\n"
            "    assert(drv.runRawAuto(pass, bytes));\n"
            "    assert(pass.barriers == 1u && pass.dispatchCount == 1u && pass.commitWriteBackCount == 1u);\n"
            "    ::u32 cpuGroups = 0u;\n"
            "    G4RawAutoKernelGpuKernel::RunCpuWith([&](::u32 count, auto&&){ cpuGroups = count; }, ~0u, bytes);\n"
            "    assert(cpuGroups == (1u << 30u));\n"
            "    assert(G4RawAutoKernelGpuKernel::Dispatch(cmd, ~0u, ::GpuRWRawBuffer(701u)) && cmd.lastGroupX == cpuGroups);\n"
            "    assert(G4AutoPipe::Dispatch(cmd, ~0u, ::GpuSpan<::u32>(1u, 16u), 1u) && cmd.lastGroupX == cpuGroups);\n"
            "    ::u32 grid[2] = {};\n"
            "    const auto gridOutput = ::Span<::u32>(grid, 2u);\n"
            "    ::u64 scheduled = 0u;\n"
            "    const auto probe = [&](::u32 count, auto&& fn){ assert(count > 0u); scheduled += count; fn(count - 1u); };\n"
            "    G4GridKernelGpuKernel::RunCpuWith(probe, 65536u, 65536u, 0u, gridOutput);\n"
            "    assert(scheduled == 0u);\n"
            "    G4GridKernelGpuKernel::RunCpuWith(probe, 65536u, 65536u, 2u, gridOutput);\n"
            "    assert(scheduled == (1ull << 33u) && grid[1] == 2u);\n"
            "    scheduled = 0u;\n"
            "    G4AutoPipe::RunCpuWith(probe, 2048u, 2048u, 1024u, gridOutput, 1u);\n"
            "    assert(scheduled == (1ull << 32u));\n"
            "    MockG4Cmd noWork;\n"
            "    assert(drv.runGridDirect(noWork, 0u, gridOutput));\n"
            "    assert(noWork.stageWriteBackCount == 0u && noWork.dispatchCount == 0u);\n"
            "    noWork.bindOk = false;\n"
            "    assert(!drv.runGridDirect(noWork, 1u, gridOutput));\n"
            "    assert(!drv.runGridOverflow(noWork, gridOutput));\n"
            "    assert(noWork.stageWriteBackCount == 2u && noWork.commitWriteBackCount == 0u && noWork.discarded == 2u);\n"
            "    MockG4Cmd overflowCmd;\n"
            "    assert(drv.runGridOverflow(overflowCmd, gridOutput));\n"
            "    assert(overflowCmd.dispatchCount == 1u && overflowCmd.lastGroupX == (1u << 23u));\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx(
            [driver_cpp, shaders_out / 'mock_g4.adhd.cpp', shaders_out / 'group4_e2e.adhd.cpp'],
            out_dir,
            driver_exe,
            run_cwd=out_dir,
            label='C++ harness',
        )

    print("PASS: group4 parity, runcpu portability, and dispatch auto e2e CLI tests")

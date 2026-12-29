import pathlib

from .toolchain import REPO_ROOT, compile_and_run_cxx, compile_slang_spirv, resolve_cxx_compiler, run_adhd_compiler


def run_simd_lane_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    out_dir = root / "simd_lanes"
    out_dir.mkdir()
    src = root / "lanes.adhd"

    def kernel(precision: str, row: str, suffix: str) -> str:
        vector = f"Vector{precision}"
        scalar = "f32" if precision == "Single" else "f64"
        return f"""[gpu_kernel(1)]
void Check{precision}(const {vector} a, const {vector} b, mut GpuSpan<{row}> outputs){{
    outputs[0u] = {row}(Dot(a.xy, b.xy), Dot(a.xyz, b.xyz), Dot(a, b), Dot(a.zx, b.zx));
    outputs[1u] = {row}(Length(a.xy), Length(a.xyz), Length(a), Length(a.zx));
    outputs[2u] = {row}(LengthSq(a.xy), LengthSq(a.xyz), LengthSq(a), LengthSq(a.zx));
    outputs[3u] = {row}(Normalize(a.xy));
    outputs[4u] = {row}(Normalize(a.xyz));
    outputs[5u] = {row}(Normalize(a));
    outputs[6u] = {row}(Cross(a.xyz, b.xyz));
    outputs[7u] = {row}(Cross(a.yzx, b.yzx));
    outputs[8u] = {row}(Cross({vector}(1.0{suffix}, 0.0{suffix}, 0.0{suffix}, 0.0{suffix}), {vector}(0.0{suffix}, 1.0{suffix}, 0.0{suffix}, 0.0{suffix})));
    outputs[9u] = {row}(Cross(a.xy, b.xy), Cross(a.zx, b.zx), Dot(a.xyz, Cross(a.xyz, b.xyz)), Dot(a.xy, b));
    const {vector} ray = {vector}(0.0{suffix}, -1.0{suffix}, 0.0{suffix}, a.w);
    const {vector} normal = {vector}(0.0{suffix}, 1.0{suffix}, 0.0{suffix}, b.w);
    outputs[10u] = {row}(Refract(ray.xyz, normal.xyz, 0.5{suffix}));
    outputs[11u] = {row}(Normalize((a - a).xy));
    outputs[12u] = {row}(cast<{scalar}>(IsFinite(a.xyz)), cast<{scalar}>(IsInf(a.xyz)), cast<{scalar}>(IsNaN((a - a).xyz)), cast<{scalar}>(IsInf(a)));
    outputs[13u] = {row}(Normalize(-a.xyz));
    outputs[14u] = {row}(Normalize(a.xy - b.xy));
    outputs[15u] = {row}(Cross(a.xy - b.xy, b.xy), Dot(-a.xyz, b), Length(a.xy - b.xy), LengthSq(-a.xyz));
}}

"""

    src.write_text(kernel("Single", "f32x4u", "f") + kernel("Double", "f64x4u", ""), encoding="utf-8")
    args = ["--input", src, "--output", out_dir, "--namespace", "NWB::SimdLanes", "-I", REPO_ROOT]
    run_adhd_compiler(compiler, args, cwd=root, expect_ok=True, context="SIMD lane selection")
    for entry in ("CheckSingle", "CheckDouble"):
        compile_slang_spirv(compiler, out_dir / "lanes.adhd.slangi", "compute", entry, emit_directly=True)

    driver = out_dir / "lanes_driver.cpp"
    driver.write_text(
        """#include "lanes.adhd.h"
#include <cassert>
#include <cmath>
#include <limits>

template<typename Row, typename Run, typename Vector>
void check(Run run, Vector a, Vector b, Vector infiniteW, double tolerance){
    Row rows[16]{};
    run(1u, a, b, ::Span<Row>(rows, 16u));
    const auto expect = [&](unsigned index, double x, double y, double z, double w){
        assert(std::fabs(rows[index].x - x) < tolerance);
        assert(std::fabs(rows[index].y - y) < tolerance);
        assert(std::fabs(rows[index].z - z) < tolerance);
        assert(std::fabs(rows[index].w - w) < tolerance);
    };
    expect(0, 2, 62, -190, 66);
    expect(1, 5, 13, 85, std::sqrt(153.0));
    expect(2, 25, 169, 7225, 153);
    expect(3, 3.0/5, 4.0/5, 0, 0);
    expect(4, 3.0/13, 4.0/13, 12.0/13, 0);
    expect(5, 3.0/85, 4.0/85, 12.0/85, 84.0/85);
    expect(6, 32, 9, -11, 0);
    expect(7, 9, -11, 32, 0);
    expect(8, 0, 0, 1, 0);
    expect(9, -11, 9, 0, 2);
    expect(10, 0, -1, 0, 0);
    expect(11, 0, 0, 0, 0);
    expect(12, 1, 0, 0, 0);
    expect(13, -3.0/13, -4.0/13, -12.0/13, 0);
    expect(14, 1.0/std::sqrt(26.0), 5.0/std::sqrt(26.0), 0, 0);
    expect(15, -11, -62, std::sqrt(26.0), 169);
    run(1u, infiniteW, b, ::Span<Row>(rows, 16u));
    assert(rows[0].y == 62 && std::isinf(rows[0].z));
    assert(rows[1].y == 13 && std::isinf(rows[1].z));
    expect(4, 3.0/13, 4.0/13, 12.0/13, 0);
    expect(6, 32, 9, -11, 0);
    expect(9, -11, 9, 0, 2);
    expect(10, 0, -1, 0, 0);
    expect(11, 0, 0, 0, 0);
    expect(12, 1, 0, 0, 1);
}
int main(){
    using namespace NWB::SimdLanes;
    check<::Float4U>(CheckSingleGpuKernel::RunCpu, ::VectorSet(3, 4, 12, 84), ::VectorSet(2, -1, 5, -3),
        ::VectorSet(3, 4, 12, std::numeric_limits<float>::infinity()), 1e-5);
    check<::Double4U>(CheckDoubleGpuKernel::RunCpu, ::VectorDoubleSet(3, 4, 12, 84), ::VectorDoubleSet(2, -1, 5, -3),
        ::VectorDoubleSet(3, 4, 12, std::numeric_limits<double>::infinity()), 1e-12);
}
""",
        encoding="utf-8",
    )
    compile_and_run_cxx([driver, out_dir / "lanes.adhd.cpp"], out_dir, out_dir / "lanes_driver", label="SIMD lane selection")

    for invalid, expected in (
        ("f32 Bad(const f32 a){ return Dot(a, a); }", "requires a vector register"),
        ("f32 Bad(const f32 a){ return Length(a); }", "requires a vector register"),
        ("VectorSingle Bad(const VectorSingle a, const VectorDouble b){ return Cross(a.xyz, b.xyz); }", "requires matching vector precisions"),
    ):
        src.write_text(invalid + "\n", encoding="utf-8")
        rejected = run_adhd_compiler(compiler, args, cwd=root, expect_ok=False, context=invalid)
        if expected not in rejected.stdout + rejected.stderr:
            raise AssertionError(f"missing diagnostic for {invalid}\n{rejected.stdout}\n{rejected.stderr}")

    for dim in (2, 3, 4):
        for vector, prefix in (("VectorSingle", "Vector"), ("VectorDouble", "VectorDouble")):
            operations = ["Dot", "Length", "LengthSq", "Normalize", "Cross"]
            if dim == 3:
                operations.append("IsFinite")
            if dim >= 3:
                operations.extend(("IsInfinite", "IsNaN"))
            if dim == 3 or vector == "VectorSingle":
                operations.append("Refract")
            for op in operations:
                name = f"{prefix}{dim}{op}"
                result = "b8" if op.startswith("Is") else vector
                params = "a, a" if op in ("Dot", "Cross") else "a"
                if op == "Refract":
                    params = "a, a, 0.5f" if vector == "VectorSingle" else "a, a, 0.5"
                src.write_text(
                    f"#include <global/simd/vector{dim}.adhd>\n"
                    f"{result} Bad(const {vector} a){{ return {name}({params}); }}\n",
                    encoding="utf-8",
                )
                rejected = run_adhd_compiler(compiler, args, cwd=root, expect_ok=False, context=name)
                diagnostic = rejected.stdout + rejected.stderr
                replacement = "IsInf" if op == "IsInfinite" else op
                if name not in diagnostic or f"{replacement}(" not in diagnostic:
                    raise AssertionError(f"missing diagnostic for {name}\n{rejected.stdout}\n{rejected.stderr}")


def run_language_cpu_ergonomics_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    work = root / "lang_cpu_ergonomics_e2e"
    src_root = work / "src"
    sub_dir = src_root / "impl" / "erg"
    out_dir = work / "out"
    sub_dir.mkdir(parents=True)
    out_dir.mkdir()

    erg_adhd = sub_dir / "erg_fx.adhd"
    erg_adhd.write_text(
        "class ErgCmdMock{\r\n"
        "    public void bindKernel(const Name id, const StringView v, const u32 requiredWaveSize){}\r\n"
        "    public b8 lastBindSucceeded()const{ return true; }\r\n"
        "    public b8 hasCommandRecordingFailed()const{ return false; }\r\n"
        "    public void declareKernelResources<B>(const B b){}\r\n"
        "    public void setPushConstants<P>(const P p){}\r\n"
        "    public void dispatch(const u32 x, const u32 y, const u32 z){}\r\n"
        "    public u32 dispatchCount = 0u;\r\n"
        "}\r\n"
        "class MultiWaveErgPipe{\r\n"
        "    [numthreads(40)]\r\n"
        "    public void compute(\r\n"
        "        mut GpuSpan<u32> outScalar,\r\n"
        "        mut GpuSpan<f32x4> outVec,\r\n"
        "        mut GpuSpan<u32> outSharedTotal\r\n"
        "    ){\r\n"
        "        const u32x3u tid = GpuIndex3();\r\n"
        "        [groupshared] u32 shAccum;\r\n"
        "        if(GpuLocalIndex() == 0u){ shAccum = 0u; }\r\n"
        "        DeviceMemoryBarrierWithGroupSync();\r\n"
        "        const u32 lane = WaveGetLaneIndex();\r\n"
        "        const u32 wcount = WaveGetLaneCount();\r\n"
        "        const u32 fullSum = WaveActiveSum(lane + 1u);\r\n"
        "        const u32 fullMin = WaveActiveMin(lane + 10u);\r\n"
        "        const u32 fullMax = WaveActiveMax(lane + 10u);\r\n"
        "        const u32 bitOr = WaveActiveBitOr(1u << (lane & 7u));\r\n"
        "        const u32 bitAnd = WaveActiveBitAnd(lane | 256u);\r\n"
        "        const b8 allPos = WaveActiveAllTrue((lane + 1u) > 0u);\r\n"
        "        const b8 anyEq5 = WaveActiveAnyTrue(lane == 5u);\r\n"
        "        const u32 activeCnt = WaveActiveCountBits((lane & 1u) == 0u);\r\n"
        "        const u32 prefixCnt = WavePrefixCountBits((lane & 1u) == 0u);\r\n"
        "        const u32 readFirst = WaveReadLaneFirst(lane + 100u);\r\n"
        "        const u32 readAt2 = WaveReadLaneAt(lane * 3u, 2u);\r\n"
        "        u32 divSum = 0u;\r\n"
        "        if(lane < 4u){\r\n"
        "            divSum = WaveActiveSum(lane + 1u);\r\n"
        "        }\r\n"
        "        else{\r\n"
        "            divSum = WaveActiveSum(100u);\r\n"
        "        }\r\n"
        "        if(WaveIsFirstLane()){\r\n"
        "            InterlockedAdd(shAccum, fullSum);\r\n"
        "        }\r\n"
        "        GroupMemoryBarrier();\r\n"
        "        DeviceMemoryBarrierWithGroupSync();\r\n"
        "        const VectorSingle vsum = WaveActiveSum(VectorSingle(1.0f, 2.0f, 3.0f, 4.0f));\r\n"
        "        outVec[tid.x] = f32x4(vsum);\r\n"
        "        u32 packed = fullSum;\r\n"
        "        if(wcount == 32u && allPos && Any(VectorSingle(0.0f, 1.0f, 0.0f, 0.0f)) && All(VectorSingle(1.0f, 2.0f, 3.0f, 4.0f)) && !All(VectorSingle(0.0f, 1.0f, 2.0f, 3.0f))){\r\n"
        "            packed = packed + (fullMin * 1000u);\r\n"
        "        }\r\n"
        "        if(anyEq5){\r\n"
        "            packed = packed + (fullMax * 100000u);\r\n"
        "        }\r\n"
        "        if(readFirst == 100u && readAt2 == 6u && bitOr == 255u && bitAnd == 256u){\r\n"
        "            outScalar[tid.x] = divSum + (activeCnt * 1000u) + (prefixCnt * 100000u);\r\n"
        "        }\r\n"
        "        if(tid.x == 0u){\r\n"
        "            outScalar[39u] = shAccum + packed;\r\n"
        "        }\r\n"
        "        outSharedTotal[tid.x] = shAccum;\r\n"
        "    }\r\n"
        "}\r\n"
        "class WaveDoubleAndLoopEpochPipe{\r\n"
        "    [numthreads(32)]\r\n"
        "    public void compute(mut GpuSpan<f64> outD, mut GpuSpan<u32> outI){\r\n"
        "        const u32x3u tid = GpuIndex3();\r\n"
        "        f64 acc = 0.0;\r\n"
        "        for(u32 it = 0u; it < 3u; ++it){\r\n"
        "            acc = acc + WaveActiveSum(cast<f64>(it + 1u));\r\n"
        "        }\r\n"
        "        const VectorDouble vd = WaveActiveSum(VectorDouble(1.0, 2.0, 3.0, 4.0));\r\n"
        "        const f64x4 dv = f64x4(vd);\r\n"
        "        outD[tid.x] = acc + dv.x;\r\n"
        "        u32 intSimdOk = 0u;\r\n"
        "        if(All(i32x4(1, 2, 3, 4)) && !All(i32x4(1, 0, 3, 4)) && Any(i32x4(0, 0, 5, 0)) && !Any(i32x4(0, 0, 0, 0))){\r\n"
        "            intSimdOk = 1u;\r\n"
        "        }\r\n"
        "        outI[tid.x] = intSimdOk;\r\n"
        "    }\r\n"
        "}\r\n"
        "[gpu_kernel(2, 2)]\r\n"
        "void TextureFallbacksKernel(\r\n"
        "    const GpuTexture3D<f32x4> tex3d,\r\n"
        "    const GpuTexture2DArray<f32x4> texArr,\r\n"
        "    const GpuTexture2D<f32x4> tex2d,\r\n"
        "    const GpuSampler smp,\r\n"
        "    const GpuSamplerComparison cmpSmp,\r\n"
        "    mut GpuRWTexture3D<u32> rw3d,\r\n"
        "    mut GpuRWTexture2DArray<u32> rwArr,\r\n"
        "    mut GpuSpan<f32x4> outVec,\r\n"
        "    mut GpuSpan<f32> outCmp,\r\n"
        "    mut GpuSpan<u32> outDims\r\n"
        "){\r\n"
        "    const u32x2u i2 = GpuIndex2();\r\n"
        "    const f32x4 smpArr = texArr.sample(smp, f32x3u(0.5f, 0.5f, 1.0f));\r\n"
        "    if(i2.x == 0u && i2.y == 0u){\r\n"
        "        const u32x3u d3 = tex3d.getDimensions();\r\n"
        "        const u32x3u dA = texArr.getDimensions();\r\n"
        "        outDims[0u] = d3.x + d3.y * 10u + d3.z * 100u;\r\n"
        "        outDims[1u] = dA.x + dA.y * 10u + dA.z * 100u;\r\n"
        "        outVec[0u] = tex3d.sampleLevel(smp, f32x3u(0.5f, 0.5f, 0.5f), 0.0f);\r\n"
        "        outVec[1u] = smpArr;\r\n"
        "        outVec[2u] = tex2d.gatherRed(smp, f32x2u(0.5f, 0.5f));\r\n"
        "        outVec[3u] = texArr.gatherGreen(smp, f32x3u(0.5f, 0.5f, 1.0f));\r\n"
        "        outCmp[0u] = tex2d.sampleCmpLevelZero(cmpSmp, f32x2u(0.5f, 0.5f), 2.5f);\r\n"
        "        outCmp[1u] = texArr.sampleCmpLevelZero(cmpSmp, f32x3u(0.5f, 0.5f, 1.0f), 1.5f);\r\n"
        "    }\r\n"
        "    rw3d.atomicAdd(u32x3u(0u, 0u, 0u), 3u);\r\n"
        "    rwArr.atomicAdd(u32x3u(0u, 0u, 1u), 5u);\r\n"
        "}\r\n"
        "u32 RunLanguageCpuErgonomicsE2E(){\r\n"
        "    Array<u32, 40u> outScalar;\r\n"
        "    Array<f32x4, 40u> outVec;\r\n"
        "    Array<u32, 40u> outSharedTotal;\r\n"
        "    for(u32 i = 0u; i < 40u; ++i){\r\n"
        "        outScalar[i] = 0u;\r\n"
        "        outVec[i] = f32x4(0.0f);\r\n"
        "        outSharedTotal[i] = 0u;\r\n"
        "    }\r\n"
        "    GpuRunCpu(MultiWaveErgPipe, 1u, 1u, 1u, outScalar, outVec, outSharedTotal);\r\n"
        "    if(outSharedTotal[0u] != 564u || outSharedTotal[39u] != 564u){ return 1u; }\r\n"
        "    if(outScalar[2u] != 116010u){ return 2u; }\r\n"
        "    if(outScalar[5u] != 318800u){ return 3u; }\r\n"
        "    if(outScalar[33u] != 104010u || outScalar[37u] != 304400u){ return 4u; }\r\n"
        "    if(outVec[0u].x < 31.9f || outVec[0u].x > 32.1f || outVec[39u].x < 7.9f || outVec[39u].x > 8.1f){ return 5u; }\r\n"
        "    Array<f32x4, 8u> tex3dData;\r\n"
        "    for(u32 z = 0u; z < 2u; ++z){\r\n"
        "        for(u32 y = 0u; y < 2u; ++y){\r\n"
        "            for(u32 x = 0u; x < 2u; ++x){\r\n"
        "                const f32 base = cast<f32>(x + y * 2u + z * 4u + 1u);\r\n"
        "                tex3dData[z * 4u + y * 2u + x] = f32x4(base, base * 2.0f, 0.0f, 1.0f);\r\n"
        "            }\r\n"
        "        }\r\n"
        "    }\r\n"
        "    const GpuCpuTexture3D<f32x4> t3(tex3dData, 2u, 2u, 2u);\r\n"
        "    Array<f32x4, 8u> arrData;\r\n"
        "    arrData[0u] = f32x4(1.0f, 10.0f, 0.0f, 1.0f); arrData[1u] = f32x4(2.0f, 20.0f, 0.0f, 1.0f);\r\n"
        "    arrData[2u] = f32x4(3.0f, 30.0f, 0.0f, 1.0f); arrData[3u] = f32x4(4.0f, 40.0f, 0.0f, 1.0f);\r\n"
        "    arrData[4u] = f32x4(1.0f, 100.0f, 0.0f, 1.0f); arrData[5u] = f32x4(2.0f, 200.0f, 0.0f, 1.0f);\r\n"
        "    arrData[6u] = f32x4(3.0f, 300.0f, 0.0f, 1.0f); arrData[7u] = f32x4(4.0f, 400.0f, 0.0f, 1.0f);\r\n"
        "    const GpuCpuTexture2DArray<f32x4> ta(arrData, 2u, 2u, 2u);\r\n"
        "    Array<f32x4, 4u> tex2dData;\r\n"
        "    tex2dData[0u] = f32x4(1.0f, 0.0f, 0.0f, 1.0f); tex2dData[1u] = f32x4(2.0f, 0.0f, 0.0f, 1.0f);\r\n"
        "    tex2dData[2u] = f32x4(3.0f, 0.0f, 0.0f, 1.0f); tex2dData[3u] = f32x4(4.0f, 0.0f, 0.0f, 1.0f);\r\n"
        "    const GpuCpuTexture2D<f32x4> t2(tex2dData, 2u, 2u);\r\n"
        "    Array<u32, 8u> rw3dData;\r\n"
        "    Array<u32, 8u> rwArrData;\r\n"
        "    for(u32 i = 0u; i < 8u; ++i){ rw3dData[i] = 0u; rwArrData[i] = 0u; }\r\n"
        "    GpuCpuTexture3D<u32> rw3d(rw3dData, 2u, 2u, 2u);\r\n"
        "    GpuCpuTexture2DArray<u32> rwArr(rwArrData, 2u, 2u, 2u);\r\n"
        "    Array<f32x4, 4u> texOutVec;\r\n"
        "    Array<f32, 2u> texOutCmp;\r\n"
        "    Array<u32, 2u> texOutDims;\r\n"
        "    const GpuSampler smp = GpuSampler();\r\n"
        "    const GpuSamplerComparison cmpSmp = GpuSamplerComparison();\r\n"
        "    GpuRunCpu(TextureFallbacksKernel, 2u, 2u, t3, ta, t2, smp, cmpSmp, rw3d, rwArr, texOutVec, texOutCmp, texOutDims);\r\n"
        "    if(texOutDims[0u] != 222u || texOutDims[1u] != 222u){ return 6u; }\r\n"
        "    if(texOutVec[0u].x < 4.49f || texOutVec[0u].x > 4.51f){ return 7u; }\r\n"
        "    if(texOutVec[1u].x < 2.49f || texOutVec[1u].x > 2.51f){ return 8u; }\r\n"
        "    if(texOutVec[2u].x != 3.0f || texOutVec[2u].y != 4.0f || texOutVec[2u].z != 2.0f || texOutVec[2u].w != 1.0f){ return 9u; }\r\n"
        "    if(texOutVec[3u].x != 300.0f || texOutVec[3u].y != 400.0f || texOutVec[3u].z != 200.0f || texOutVec[3u].w != 100.0f){ return 10u; }\r\n"
        "    if(texOutCmp[0u] < 0.49f || texOutCmp[0u] > 0.51f){ return 11u; }\r\n"
        "    if(texOutCmp[1u] < 0.74f || texOutCmp[1u] > 0.76f){ return 12u; }\r\n"
        "    if(rw3dData[0u] != 12u || rwArrData[4u] != 20u){ return 13u; }\r\n"
        "    Array<u32, 8u> gfArr;\r\n"
        "    for(u32 i = 0u; i < 8u; ++i){ gfArr[i] = 99u; }\r\n"
        "    GpuDualSpan<u32> gfDual(GpuSpan<u32>(0u, 8u), gfArr);\r\n"
        "    ErgCmdMock cmd;\r\n"
        "    [numthreads(4), cpu_threshold(1024u)]\r\n"
        "    gpu_for(cmd, u32 i = 1u; i <= 7u; i += 2u){\r\n"
        "        if(i == 3u){ continue; }\r\n"
        "        u32 innerAcc = 0u;\r\n"
        "        for(u32 k = 0u; k < 4u; ++k){\r\n"
        "            if(k == 1u){ continue; }\r\n"
        "            innerAcc = innerAcc + k;\r\n"
        "        }\r\n"
        "        gfDual[i] = i * 10u + innerAcc;\r\n"
        "    }\r\n"
        "    if(gfArr[1u] != 15u || gfArr[3u] != 99u || gfArr[5u] != 55u || gfArr[7u] != 75u){ return 14u; }\r\n"
        "    Array<f64, 32u> outD;\r\n"
        "    Array<u32, 32u> outI;\r\n"
        "    for(u32 i = 0u; i < 32u; ++i){ outD[i] = 0.0; outI[i] = 0u; }\r\n"
        "    GpuRunCpu(WaveDoubleAndLoopEpochPipe, 1u, 1u, 1u, outD, outI);\r\n"
        "    if(outD[0u] < 223.9 || outD[0u] > 224.1){ return 15u; }\r\n"
        "    if(outI[0u] != 1u){ return 16u; }\r\n"
        "    [numthreads(4), cpu_threshold(1024u)]\r\n"
        "    gpu_for(cmd, i32 negIdx = 2; negIdx < -1; ++negIdx){\r\n"
        "        gfDual[0u] = 777u;\r\n"
        "    }\r\n"
        "    if(gfArr[0u] != 99u){ return 17u; }\r\n"
        "    return 0u;\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    (out_dir / "impl").mkdir(parents=True, exist_ok=True)
    (out_dir / "impl" / "global.adhd.h").write_text("#pragma once\n", encoding="utf-8")

    compile_res = run_adhd_compiler(compiler, ['--input', str(erg_adhd), '--output', str(out_dir), '--namespace', 'NWB::Impl::ErgE2E', '--include-dir', str(src_root), '--cpp-include-dir', str(out_dir)], cwd=work)
    if compile_res.returncode != 0:
        raise AssertionError(f"compiling erg_fx.adhd failed:\n{compile_res.stdout}\n{compile_res.stderr}")

    slangi_path = out_dir / "erg_fx.adhd.slangi"
    for entry in ("MultiWaveErgPipe_compute", "TextureFallbacksKernel"):
        spv_out = out_dir / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi_path, 'compute', entry, out_path=spv_out, cwd=out_dir, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "erg_e2e_driver.cpp"
        driver_exe = out_dir / "erg_e2e_driver"
        driver_cpp.write_text(
            '#include "erg_fx.adhd.h"\n'
            "#include <cassert>\n\n"
            "int main(){\n"
            "    assert(NWB::Impl::ErgE2E::RunLanguageCpuErgonomicsE2E() == 0u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, out_dir / 'erg_fx.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')

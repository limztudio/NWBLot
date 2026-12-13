import pathlib
import re


def run_execution_parity_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    from adhd_compiler_cli_tests import compile_and_run_cxx, compile_slang_spirv, run_adhd_compiler

    source = root / "execution.adhd"
    source.write_text(
        """class MockCmd{
    public u32 gx = 0u;
    public void bindKernel(in Name id, in StringView v, in u32 requiredWaveSize){}
    public b8 lastBindSucceeded()const{ return true; }
    public b8 hasCommandRecordingFailed()const{ return false; }
    public void declareKernelResources<B>(in B b){}
    public void setPushConstants<P>(in P p){}
    public void dispatch(in u32 x, in u32 y, in u32 z){ this.gx = x; }
}

u32 CheckBounds(in i32 count){
    MockCmd cmd;
    GpuSpan<u32> dst(4u, 128u, 0u);
    gpu_for(cmd, u32 i = 0u; i < count + 0; ++i){ dst[i] = i; }
    gpu_for(cmd, u32 i = 0u; i < -1; ++i){ dst[i] = i; }
    return cmd.gx;
}

u32 Strided(in i32 stride){
    MockCmd cmd;
    GpuSpan<u32> dst(4u, 129u, 0u);
    gpu_for(cmd, u32 i = 0u; i <= 128u; i += stride){ dst[i] = i; }
    return cmd.gx;
}

void Scale<T>(mut MockCmd cmd, mut GpuSpan<T> dst, in T factor){
    gpu_for(cmd, u32 i = 0u; i < dst.size(); ++i){ dst[i] = dst[i] * factor; }
}

void Forward<T>(mut MockCmd cmd, mut GpuSpan<T> dst, in T factor){
    Scale(cmd, dst, factor);
}

class Scaler<T>{
    public void apply(mut MockCmd cmd, mut GpuSpan<T> dst, in T factor){
        gpu_for(cmd, u32 i = 0u; i < dst.size(); ++i){ dst[i] = dst[i] * factor; }
    }
}

u32 Substituted(){
    MockCmd cmd;
    GpuSpan<u32> x(4u, 65u, 0u);
    GpuSpan<f32> y(5u, 12u, 0u);
    Scale<u32>(cmd, x, 5u);
    Forward(cmd, y, 2.0f);
    Scale(cmd, x, 3u);
    Scaler<u32> scaler;
    scaler.apply(cmd, x, 3u);
    return cmd.gx;
}

f16x3 Rounded(in f16x3 src){
    const VectorHalf x = VectorHalf(src, 0.0h);
    const VectorHalf y = (x + VectorHalf(1.0h)) - x;
    return f16x3(y.xyz);
}

f16x3 Fused(in f16x3 src){
    const VectorHalf x = VectorHalf(src, 0.0h);
    const VectorHalf y = Fma(x, VectorHalf(1.0h), VectorHalf(1.0h)) - x;
    return f16x3(y.xyz);
}

f32 DotDifference(in f16x3 src){
    const VectorHalf x = VectorHalf(src, 0.0h);
    return cast<f32>(Dot(x.xy, VectorHalf(1.0h).xy)) - cast<f32>(x.x);
}

[gpu_kernel(1)]
void FusedKernel(in GpuSpan<f16x3> src, mut GpuSpan<f16x3> dst, mut GpuSpan<f32> differences){
    dst[GpuIndex()] = Fused(src[GpuIndex()]);
    differences[GpuIndex()] = DotDifference(src[GpuIndex()]);
}

[gpu_kernel(8)]
void RoundedKernel(in GpuSpan<f16x3> src, mut GpuSpan<f16x3> dst){
    dst[GpuIndex()] = Rounded(src[GpuIndex()]);
}
""",
        encoding="utf-8",
    )
    run_adhd_compiler(compiler, ["--input", source, "-o", root, "--namespace", "NWB::Execution"],
                      cwd=root, expect_ok=True, context="signed dispatch and binary16 rounding")
    compile_slang_spirv(compiler, root / "execution.adhd.slangi", "compute", "RoundedKernel", emit_directly=True)
    slangi = root / "execution.adhd.slangi"
    compile_slang_spirv(compiler, slangi, "compute", "FusedKernel", emit_directly=True)
    entries = re.findall(r"void (GpuFor_Scale\w+__\w+)\(", slangi.read_text(encoding="utf-8"))
    if len(entries) != 3 or len(set(entries)) != 3:
        raise AssertionError(f"unexpected gpu_for specializations {entries}")
    for entry in entries:
        compile_slang_spirv(compiler, slangi, "compute", entry, emit_directly=True)
    imported = root / "imported.adhd"
    imported.write_text(
        '#include "execution.adhd"\n'
        'void TestImport(mut MockCmd cmd, mut GpuSpan<i32> dst){ Forward<i32>(cmd, dst, 2); }\n',
        encoding="utf-8",
    )
    shader_list = root / "imported.list"
    run_adhd_compiler(compiler, ["--input", imported, "-I", root, "--emit-shader-list", shader_list],
                      cwd=root, expect_ok=True, context="imported gpu_for template discovery")
    if shader_list.read_text(encoding="utf-8").strip() != imported.resolve().as_posix():
        raise AssertionError("missed shader specialization in importing file")
    run_adhd_compiler(compiler, ["--input", imported, "-I", root, "-o", root, "--namespace", "NWB::Execution"],
                      cwd=root, expect_ok=True, context="imported gpu_for template")
    imported_slang = root / "imported.adhd.slangi"
    imported_entries = re.findall(r"void (GpuFor_Scale_\w+__i32__\w+)\(", imported_slang.read_text(encoding="utf-8"))
    if len(imported_entries) != 1:
        raise AssertionError(f"unexpected imported gpu_for specializations {imported_entries}")
    compile_slang_spirv(compiler, imported_slang, "compute", imported_entries[0], emit_directly=True)
    overflow = root / "overflow.adhd"
    overflow.write_text(
        '#include "execution.adhd"\n'
        'void Overflow(mut MockCmd cmd, mut GpuSpan<u32> dst){\n'
        '    gpu_for(cmd, u32 i = 0u; i <= 4294967295u; ++i){ dst[i] = i; }\n}\n',
        encoding="utf-8",
    )
    rejected = run_adhd_compiler(compiler, ["--input", overflow, "-I", root, "-o", root],
                                 cwd=root, expect_ok=False, context="gpu_for iteration overflow")
    if "iteration count exceeds 32 bits" not in rejected.stdout + rejected.stderr:
        raise AssertionError(f"missing gpu_for overflow diagnostic {rejected.stderr}")
    driver = root / "driver.cpp"
    driver.write_text(
        """#include "execution.adhd.h"
#include <cassert>
using namespace NWB::Execution;
int main(){
    static_assert(sizeof(Half3) == 6u);
    static_assert(::__hidden_gpu_span::GpuForStride<u32>(-1) == 0u);
    static_assert(::__hidden_gpu_span::GpuForStride<i32>(0xffffffffu) == 0);
    static_assert(::__hidden_gpu_span::GpuForStride<u32>(1) == 1u);
    static_assert(::__hidden_gpu_span::GpuForTripCount(-7, 3u, 3, true) == 4u);
    static_assert(::__hidden_gpu_span::GpuForTripCount(5u, -3, 1, false) == 0u);
    static_assert(::__hidden_gpu_span::GpuForTripCount(-1, -1, 1, true) == 1u);
    static_assert(::__hidden_gpu_span::GpuForTripCount(0ull, 0xffffffffull, 1u, false) == 0xffffffffu);
    static_assert(::__hidden_gpu_span::GpuForTripCount(0ull, 0xffffffffffffffffull, 0xffffffffffffffffull, true) == 2u);
    assert(Substituted() == 2u);
    assert(CheckBounds(-1) == 0u);
    assert(CheckBounds(65) == 2u);
    assert(Strided(-2) == 0u);
    assert(Strided(0) == 0u);
    assert(Strided(2) == 2u);
    Half3 in[] = { Half3(2048.0f, 2047.0f, -2048.0f), Half3(0.0f, 0.0f, 4096.0f) };
    Half3 out[2]{};
    RoundedKernelGpuKernel::RunCpu(2, Span<const Half3>(in, 2), Span<Half3>(out, 2));
    assert(out[0].x == 0.f && out[0].y == 1.f && out[0].z == 1.f);
    assert(out[1].x == 1.f && out[1].y == 1.f && out[1].z == 0.f);
    assert(Fused(in[0]).x == 0.f);
    assert(DotDifference(Half3(2048.0f, 1.0f, 0.0f)) == 0.f);
    return 0;
}
""",
        encoding="utf-8",
    )
    compile_and_run_cxx([driver, root / "execution.adhd.cpp", root / "imported.adhd.cpp"], root, root / "execution.exe",
                        cwd=root, label="signed gpu_for and half-precision CPU execution")

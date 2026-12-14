import pathlib


def run_simd_conversion_tests(compiler: pathlib.Path, out: pathlib.Path) -> None:
    from adhd_compiler_cli_tests import compile_and_run_cxx, compile_slang_spirv, run_adhd_compiler

    source = out / "simd_conversion.adhd"
    source.write_text(
        """[gpu_kernel(1)]
void NumericLanes(in GpuSpan<i32x4> src, in GpuSpan<u32x4u> counts, in GpuSpan<f64x4> wide, mut GpuSpan<f32> dst){
    const VectorSingle a = VectorSingle(src[0u]);
    const VectorDouble b = VectorDouble(src[0u]);
    const VectorHalf h = VectorHalf(src[0u]);
    const VectorDouble exact = VectorDouble(counts[0u]);
    const VectorSingle withW = VectorSingle(src[0u], 15.0f);
    dst[0u] = a.x;
    dst[1u] = cast<f32>(b.y);
    dst[2u] = cast<f32>(h.z);
    dst[3u] = cast<f32>(exact.x - 4294967294.0);
    dst[4u] = withW.w;

    const VectorDouble d = VectorDouble(wide[0u]);
    const VectorSingle f = VectorSingle(d);
    const f32x3_i32 s = f32x3_i32(d, -1);
    const f64x3_i64 t = f64x3_i64(f, 3ll);
    dst[5u] = s.x;
    dst[6u] = cast<f32>(s.w);
    dst[7u] = cast<f32>(t.y);
    dst[8u] = cast<f32>(t.w);

    const i32x4 ints = i32x4(f);
    const i32x4u packed = i32x4u(d);
    const i64x4 larger = i64x4(src[0u]);
    dst[9u] = cast<f32>(ints.x);
    dst[10u] = cast<f32>(packed.y);
    dst[11u] = cast<f32>(larger.x);

    const i32x4 v = src[0u];
    const VectorSingle prefix = VectorSingle(v.x, v.y, v.z, v.w);
    dst[12u] = prefix.y;
    const VectorSingle implicit = src[0u];
    dst[13u] = implicit.z;
    const i32x4 replaced = i32x4(f, -7.5f);
    dst[14u] = cast<f32>(replaced.w);

    const auto a3 = f32x3_i32(d.xyz, -7);
    const auto b3 = f64x3_i64(f.xyz, -7ll);
    const auto c3 = f32x3_i32(d.x, d.y, d.z, -7.0f);
    const auto d3 = f32x3_i32(f.xyz, -7);
    const auto e3 = f32x3_i32(f, -7.0f);
    dst[15u] = a3.x + cast<f32>(a3.w);
    dst[16u] = cast<f32>(b3.y) + cast<f32>(b3.w);
    dst[17u] = c3.z + cast<f32>(c3.w);
    dst[18u] = d3.y + cast<f32>(d3.w);
    dst[19u] = e3.z + cast<f32>(e3.w);
    const auto storage = f32x3_i32(f64x3u(d), -8);
    const auto changed = f64x3_i64(storage, 9ll);
    const auto integer = f32x3_i32(src[0u], 3);
    const auto padded = f64x3_i64(f32x3u(f), -1ll);
    dst[20u] = storage.x + cast<f32>(storage.w);
    dst[21u] = cast<f32>(changed.y + cast<f64>(changed.w));
    dst[22u] = integer.y + cast<f32>(integer.w);
    dst[23u] = cast<f32>(padded.z + cast<f64>(padded.w));
}

[gpu_kernel(1)] void SmallLanes(in GpuSpan<i16x4> src, in GpuSpan<u8x2> src2, mut GpuSpan<f32> dst){
    const VectorSingle a = VectorSingle(src[0u]);
    const VectorHalf h = VectorHalf(src[0u]);
    const VectorDouble b = VectorDouble(src2[0u]);
    const i16x4 w = i16x4(a);
    const u8x2 u = u8x2(b);
    dst[0u] = a.x;
    dst[1u] = cast<f32>(h.y);
    dst[2u] = cast<f32>(b.z);
    dst[3u] = cast<f32>(w.x);
    dst[4u] = cast<f32>(u.y);
}
""",
        encoding="utf-8",
    )
    run_adhd_compiler(
        compiler, ["--input", source, "--output", out], cwd=out, expect_ok=True,
        context="numeric SIMD lane conversion",
    )
    for entry in ("NumericLanes", "SmallLanes"):
        compile_slang_spirv(
            compiler, out / "simd_conversion.adhd.slangi", "compute", entry,
            emit_directly=True, extra_args=("-warnings-as-errors", "all"),
        )
    driver = out / "simd_conversion_driver.cpp"
    driver.write_text(
        """#include "simd_conversion.adhd.h"
#include <cassert>

int main(){
    using namespace NWB;
    const Int4 signedValues[]{{-11, -27, 2051, 31}};
    const UInt4U counts[]{{4294967295u, 8u, 10u, 14u}};
    const Double4 wide[]{{-3.75, 9.5, -2.0, 0.125}};
    f32 dst[24]{};
    NumericLanesGpuKernel::RunCpu(
        1u, Span<const Int4>(signedValues, 1u), Span<const UInt4U>(counts, 1u),
        Span<const Double4>(wide, 1u), Span<f32>(dst, 24u)
    );
    const f32 expected[]{-11, -27, 2052, 1, 15, -3.75f, -1, 9.5f, 3, -3, 9, -11, -27, 2051, -7, -10.75f, 2.5f, -9, 2.5f, -9, -11.75f, 18.5f, -24, -3};
    for(usize i = 0u; i < 24u; ++i)
        assert(dst[i] == expected[i]);

    const Short4 shorts[]{{-23100, 2051, -28, 6}};
    const UChar2 bytes[]{{252u, 249u}};
    f32 compact[5]{};
    SmallLanesGpuKernel::RunCpu(1u, Span<const Short4>(shorts, 1u), Span<const UChar2>(bytes, 1u), Span<f32>(compact, 5u));
    assert(compact[0] == -23100.0f && compact[1] == 2052.0f && compact[2] == 0.0f);
    assert(compact[3] == -23100.0f && compact[4] == 249.0f);
}
""",
        encoding="utf-8",
    )
    compile_and_run_cxx(
        [driver, out / "simd_conversion.adhd.cpp"], out, out / "simd_conversion.exe", cwd=out,
        label="numeric SIMD lane conversion",
    )

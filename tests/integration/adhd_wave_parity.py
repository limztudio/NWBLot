import pathlib


def run_wave_parity_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    from adhd_compiler_cli_tests import compile_and_run_cxx, compile_slang_spirv, run_adhd_compiler

    out = root / "wave_parity"
    out.mkdir()
    source = out / "wave_parity.adhd"
    source.write_text(
        """b8 Check(){
    return WaveActiveAnyTrue(true);
}

u32 Count(const b8 predicate){
    return WaveActiveCountBits(predicate);
}

[gpu_kernel(8)]
void Nested(mut GpuSpan<u32> dst){
    const u32 i = GpuIndex();
    const b8 even = (i % 2u) == 0u;
    dst[4u * i] = WaveActiveCountBits(even && WaveActiveAnyTrue(true));
    dst[4u * i + 1u] = Count(even && WaveActiveAnyTrue(true));
    dst[4u * i + 2u] = cast<u32>(even && Check()) + WaveActiveCountBits(true);
    dst[4u * i + 3u] = WaveReadLaneAt(GpuLocalIndex(), cast<u32>(even && Check()));
}

[gpu_kernel(8)]
void Split(mut GpuSpan<u32> dst){
    const u32 i = GpuIndex();
    const b8 even = (i % 2u) == 0u;
    const b8 predicate = even && WaveActiveAnyTrue(true);
    const u32 selected = cast<u32>(even && Check());
    dst[4u * i] = WaveActiveCountBits(predicate);
    dst[4u * i + 1u] = Count(predicate);
    dst[4u * i + 2u] = selected + WaveActiveCountBits(true);
    dst[4u * i + 3u] = WaveReadLaneAt(GpuLocalIndex(), selected);
}
""",
        encoding="utf-8",
    )
    run_adhd_compiler(
        compiler, ["--input", source, "--output", out, "--namespace", "NWB::WaveParity"],
        cwd=out, expect_ok=True, context="nested CPU wave operations",
    )
    for entry in ("Nested", "Split"):
        compile_slang_spirv(compiler, out / "wave_parity.adhd.slangi", "compute", entry, emit_directly=True)

    driver = out / "wave_parity_driver.cpp"
    driver.write_text(
        """#include "wave_parity.adhd.h"
#include <cassert>

int main(){
    constexpr ::u32 count = 11u;
    ::u32 nested[count * 4]{};
    ::u32 split[count * 4]{};
    NWB::WaveParity::NestedGpuKernel::RunCpu(count, ::Span<::u32>(nested, count * 4));
    NWB::WaveParity::SplitGpuKernel::RunCpu(count, ::Span<::u32>(split, count * 4));
    for(::u32 i = 0; i < count; ++i){
        const ::u32 active = i < 8u ? 8u : 3u;
        const ::u32 selected = (i % 2u) == 0u ? 1u : 0u;
        const ::u32 evens = (active + 1u) / 2u;
        const ::u32 expected[] = {evens, evens, active + selected, selected};
        for(::u32 j = 0; j < 4; ++j){
            assert(split[4u * i + j] == expected[j]);
            assert(nested[4u * i + j] == expected[j]);
        }
    }
    return 0;
}
""",
        encoding="utf-8",
    )
    compile_and_run_cxx(
        [driver, out / "wave_parity.adhd.cpp"], out, out / "wave_parity.exe",
        cwd=out, label="nested CPU wave operations",
    )


def run_mask_parity_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    from adhd_compiler_cli_tests import compile_and_run_cxx, compile_slang_spirv, run_adhd_compiler

    out = root / "mask_parity"
    out.mkdir()
    source = out / "mask_parity.adhd"
    source.write_text(
        """[gpu_kernel(1)]
void Masks(mut GpuSpan<u32> dst){
    const VectorSingle a = VectorSingle(1.0f, 2.0f, 3.0f, 4.0f);
    const VectorSingle b = VectorSingle(3.0f, 0.0f, 3.0f, 8.0f);
    const b8x2 pair = a.xy < b;
    const b8x2 both = a.xy < a.zw;
    const b8x4 full = a <= b;
    dst[0u] = cast<u32>(All(both) && All(a.xy < a.zw));
    dst[1u] = cast<u32>(Any(pair == both) && !All(pair != both));
    dst[2u] = cast<u32>(All((a.xy + a.xy) <= a.zw) && !Any(0.0f >= a.xy));
    dst[3u] = cast<u32>(All((pair && both) || !pair) && full.w && !full.y);
    const VectorSingle wide = Select(pair, a, b);
    const VectorSingle narrow = Select(a.xy < b.xy, a.yx, b.zw);
    dst[4u] = cast<u32>(wide.x + wide.y + wide.z + wide.w);
    dst[5u] = cast<u32>(narrow.x + narrow.y + narrow.z + narrow.w);

    const VectorDouble x = VectorDouble(1.0, 2.0, 3.0, 4.0);
    const VectorDouble y = VectorDouble(3.0, 0.0, 3.0, 8.0);
    b8x3 triple = x.zxy <= y.zxy;
    const VectorDouble chosen = Select(triple, x, y);
    dst[6u] = cast<u32>(chosen.x + chosen.y + chosen.z + chosen.w);
    dst[7u] = cast<u32>(All(x.xyz > 0.0) && !Any(x.xyz <= 0.0));
    triple |= b8x3(false, false, true);
    triple &= b8x3(false, true, true);
    triple ^= b8x3(true, false, false);
    dst[8u] = cast<u32>(All(triple));

    const VectorSingle sum = Select(pair, a, b.xy + a.xy);
    const VectorSingle shifted = Select(pair, a, b.yx + 1.0f);
    const VectorDouble negative = Select(triple, x, -y.zxy);
    dst[9u] = cast<u32>(sum.z + sum.w);
    dst[10u] = cast<u32>(shifted.y + shifted.z + shifted.w);
    dst[11u] = cast<u32>(negative.w == 0.0);
}
""",
        encoding="utf-8",
    )
    run_adhd_compiler(
        compiler, ["--input", source, "--output", out, "--namespace", "NWB::MaskParity"],
        cwd=out, expect_ok=True, context="CPU and shader SIMD masks",
    )
    compile_slang_spirv(compiler, out / "mask_parity.adhd.slangi", "compute", "Masks", emit_directly=True)

    driver = out / "mask_parity_driver.cpp"
    driver.write_text(
        """#include "mask_parity.adhd.h"
#include <cassert>

int main(){
    constexpr ::u32 expected[] = {1u, 1u, 1u, 1u, 12u, 10u, 14u, 1u, 1u, 0u, 6u, 1u};
    ::u32 dst[12]{};
    NWB::MaskParity::MasksGpuKernel::RunCpu(1u, ::Span<::u32>(dst, 12u));
    for(::u32 i = 0; i < 12u; ++i)
        assert(dst[i] == expected[i]);
    return 0;
}
""",
        encoding="utf-8",
    )
    compile_and_run_cxx(
        [driver, out / "mask_parity.adhd.cpp"], out, out / "mask_parity.exe",
        cwd=out, label="CPU SIMD masks",
    )

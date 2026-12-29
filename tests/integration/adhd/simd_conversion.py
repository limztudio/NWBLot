import pathlib
import re

from .toolchain import compile_and_run_cxx, compile_slang_spirv, run_adhd_compiler


def run_simd_conversion_tests(compiler: pathlib.Path, out: pathlib.Path) -> None:
    provider = out / "simd_constants.adhd"
    provider.write_text(
        """const f32x4 s_ImportedLanes = VectorSingle(5.25f);
const f32 s_ImportedValue = s_ImportedLanes.z;
const f32x4 s_FixedLanes = f32x4(1.0f, 2.0f, 3.0f, 4.0f);
class ImportedPoint{ public f32x3u point = VectorSingle(6.5f); }
const ImportedPoint s_ImportedPoint();
""",
        encoding="utf-8",
    )
    run_adhd_compiler(
        compiler, ["--input", provider, "--output", out], cwd=out, expect_ok=True,
        context="imported SIMD constants",
    )
    source = out / "simd_conversion.adhd"
    source.write_text(
        """#include "simd_constants.adhd"

i32x4 Truncate(const VectorSingle value){ return value; }
f32x3u Pack3(const VectorDouble value){ return value; }
i16x4 SmallInts(const VectorSingle value){ return value; }
f32 ReadPosition(const f32x3u value){ return value.y; }
f32 ReadShort(const i16x4 value){ return cast<f32>(value.z); }

[gpu_kernel(1)]
void NumericLanes(const GpuSpan<i32x4> src, const GpuSpan<u32x4u> counts, const GpuSpan<f64x4> wide, mut GpuSpan<f32> dst){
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
    const VectorSingle down = d;
    i32x4 assigned = down;
    dst[24u] = cast<f32>(assigned.x);
    assigned = d;
    dst[25u] = cast<f32>(assigned.y);
    dst[26u] = cast<f32>(Truncate(down).z);
    dst[27u] = Pack3(d).x;
    VectorSingle padded3 = Pack3(d);
    dst[28u] = padded3.w;
    padded3 = d;
    dst[29u] = padded3.y;
    const f32x4 storedFloat = src[0u];
    dst[30u] = storedFloat.y;
    dst[31u] = ReadPosition(d);
}

[gpu_kernel(1)] void SmallLanes(const GpuSpan<i16x4> src, const GpuSpan<u8x2> src2, mut GpuSpan<f32> dst){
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
    dst[5u] = cast<f32>(SmallInts(a).y);
    const VectorSingle padded = src2[0u];
    dst[6u] = padded.x + padded.w;
    const i16x4 compact = a;
    dst[7u] = cast<f32>(compact.z);
    dst[8u] = ReadShort(a);
}

class CopiedSample{
    public f32 value = s_Deferred;
    public f32 temporary = Samples().point.x;
}
const CopiedSample s_CopiedSample();
const f32 s_Deferred = s_BoxValue;
class SampleBox<T>{ public T sample; }
type NestedSample = SampleBox<Samples>;

class Samples{
    public i32x4 ints = VectorSingle(-2.5f);
    public f32x3u point = VectorDouble(3.5);
    public f32x3u axis(VectorSingle(4.75f));
}

const f32x4 s_Normal = VectorSingle(2.5f);
const f32x3u s_Weights(VectorDouble(-3.75));
const i32x4 s_Codes = i32x4(VectorSingle(-7.75f));
const f32x4 s_Copy = s_Normal;
const Samples s_Initial();
const f32 s_Derived = s_Normal.x;
const f32 s_Combined = s_Derived + 1.0f;
const f32 s_PointY = s_Initial.point.y;
const u32 s_Fixed = 4u;
const f32x4 s_FixedCopy = f32x4(s_FixedLanes);
const f32x4 s_FixedDirect(s_FixedCopy);
const f32 s_FixedLane = s_FixedDirect.y;
const f32 s_FromImported = s_ImportedValue;
const f32 s_ImportedY = s_ImportedPoint.point.y;
const NestedSample s_Box();
const f32 s_BoxValue = s_Box.sample.axis.z;
const f32 s_Temporary = Samples().point.x;
f32 AddOne(const f32 value){ return value + 1.0f; }
const f32 s_Offset = AddOne(s_CopiedSample.value);
const f32 s_DoubledOffset = s_Offset + s_Offset;

[gpu_kernel(1)]
void Defaults(mut GpuSpan<f32> dst){
    Samples v;
    dst[0u] = cast<f32>(v.ints.x);
    dst[1u] = v.point.y;
    dst[2u] = v.axis.z;
    dst[3u] = s_Normal.w;
    dst[4u] = s_Weights.x;
    dst[5u] = cast<f32>(s_Codes.x);
    dst[6u] = s_Copy.y;
    dst[7u] = s_Combined;
    dst[8u] = s_PointY;
    dst[9u] = s_FromImported;
    dst[10u] = s_ImportedY;
    dst[11u] = s_CopiedSample.value;
    dst[12u] = s_DoubledOffset;
    dst[13u] = s_Temporary + s_CopiedSample.temporary;
}
""",
        encoding="utf-8",
    )
    run_adhd_compiler(
        compiler, ["--input", source, "--output", out], cwd=out, expect_ok=True,
        context="numeric SIMD lane conversion",
    )
    for entry in ("NumericLanes", "SmallLanes", "Defaults"):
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
    f32 dst[32]{};
    NumericLanesGpuKernel::RunCpu(
        1u, Span<const Int4>(signedValues, 1u), Span<const UInt4U>(counts, 1u),
        Span<const Double4>(wide, 1u), Span<f32>(dst, 32u)
    );
    const f32 expected[]{-11, -27, 2052, 1, 15, -3.75f, -1, 9.5f, 3, -3, 9, -11, -27, 2051, -7, -10.75f, 2.5f, -9, 2.5f, -9, -11.75f, 18.5f, -24, -3, -3, 9, -2, -3.75f, 0, 9.5f, -27, 9.5f};
    for(usize i = 0u; i < 32u; ++i)
        assert(dst[i] == expected[i]);

    const Short4 shorts[]{{-23100, 2051, -28, 6}};
    const UChar2 bytes[]{{252u, 249u}};
    f32 compact[9]{};
    SmallLanesGpuKernel::RunCpu(1u, Span<const Short4>(shorts, 1u), Span<const UChar2>(bytes, 1u), Span<f32>(compact, 9u));
    assert(compact[0] == -23100.0f && compact[1] == 2052.0f && compact[2] == 0.0f);
    assert(compact[3] == -23100.0f && compact[4] == 249.0f);
    assert(compact[5] == 2051.0f && compact[6] == 252.0f && compact[7] == -28.0f && compact[8] == -28.0f);

    static_assert(s_Fixed == 4u && s_FixedLane == 2.0f);
    static_assert(DefaultsGpuKernel::s_NeedsFloat64);
    f32 defaults[14]{};
    DefaultsGpuKernel::RunCpu(1u, Span<f32>(defaults, 14u));
    const f32 expectedDefaults[]{-2, 3.5f, 4.75f, 2.5f, -3.75f, -7, 2.5f, 3.5f, 3.5f, 5.25f, 6.5f, 4.75f, 11.5f, 7.0f};
    for(usize i = 0u; i < 14u; ++i)
        assert(defaults[i] == expectedDefaults[i]);
}
""",
        encoding="utf-8",
    )
    compile_and_run_cxx(
        [driver, out / "simd_conversion.adhd.cpp"], out, out / "simd_conversion.exe", cwd=out,
        label="numeric SIMD lane conversion",
    )

    invalid = out / "writable_conversion.adhd"
    invalid.write_text(
        "void Change(mut i16x4 value){ value.x = cast<i16>(1); }\n"
        "[gpu_kernel(1)] void Bad(){ VectorSingle value = VectorSingle(0.0f); Change(value); }\n",
        encoding="utf-8",
    )
    result = run_adhd_compiler(
        compiler, ["--input", invalid, "--output", out], cwd=out, expect_ok=False,
        context="writable SIMD storage conversion",
    )
    if "writable SIMD storage argument must match" not in result.stdout + result.stderr:
        raise AssertionError(f"expected a writable SIMD type diagnostic\n{result.stdout}\n{result.stderr}")


def run_double_to_half_tests(compiler: pathlib.Path, out: pathlib.Path) -> None:
    source = out / "narrow_double.adhd"
    source.write_text(
        """f16 Down(const f64 value){ return value; }
f32 Read(const f16 value){ return cast<f32>(value); }

[gpu_kernel(1)]
void NarrowDouble(const GpuSpan<f64x4> src, mut GpuSpan<f32> dst){
    const VectorDouble a = VectorDouble(src[0u]);
    VectorHalf h = a;
    dst[0u] = cast<f32>(h.x);
    h.xy = VectorHalf(a.yx);
    dst[1u] = cast<f32>(h.x);
    h.x = a.z;
    dst[2u] = cast<f32>(h.x);
    h = VectorHalf(a.xy, a.wz);
    dst[3u] = cast<f32>(h.z);
    h = VectorHalf(a.xyz, a.w);
    dst[4u] = cast<f32>(h.x);
    f16 x = a.y;
    dst[5u] = cast<f32>(x);
    x = cast<f16>(a.z);
    dst[6u] = cast<f32>(x);
    x = a.w;
    dst[7u] = cast<f32>(x);
    dst[8u] = cast<f32>(Down(a.x));
    dst[9u] = Read(a.y);
    h.xy = a.z;
    dst[10u] = cast<f32>(h.y);
    h = a;
    dst[11u] = cast<f32>(h.w);
    h = VectorHalf(src[0u]);
    dst[12u] = cast<f32>(h.x);
}

[gpu_kernel(1)]
void MixedCoordinates(const GpuSpan<f64x3_i64> wide, const GpuSpan<f32x3_u32> narrow, mut GpuSpan<f32> dst){
    const VectorHalf rounded = VectorHalf(wide[0u]);
    const VectorSingle narrowed = VectorSingle(wide[0u], 7.5f);
    const VectorDouble widened = VectorDouble(narrow[0u], 16777217.0);
    const VectorHalf adjusted = VectorHalf(widened, 123.0h);
    const VectorSingle replaced = VectorSingle(rounded, -1.5f);
    dst[0u] = cast<f32>(rounded.x);
    dst[1u] = cast<f32>(rounded.w);
    dst[2u] = narrowed.w;
    dst[3u] = cast<f32>(widened.w - 16777216.0);
    dst[4u] = cast<f32>(adjusted.w);
    dst[5u] = replaced.w;
}
""",
        encoding="utf-8",
    )
    run_adhd_compiler(
        compiler, ["--input", source, "--output", out], cwd=out, expect_ok=True,
        context="double precision to half through single precision",
    )
    slangi = out / "narrow_double.adhd.slangi"
    for entry in ("NarrowDouble", "MixedCoordinates"):
        strict = ("-warnings-as-errors", "all")
        compile_slang_spirv(compiler, slangi, "compute", entry, emit_directly=True, extra_args=strict)
        asm_path, _ = compile_slang_spirv(
            compiler, slangi, "compute", entry, target="spirv-asm", emit_directly=True,
            out_path=out / f"{entry}.spvasm", extra_args=strict,
        )
        asm = asm_path.read_text(encoding="utf-8")
        types = dict(re.findall(r"^(%\S+) = Op\w+ (%\S+)", asm, flags=re.MULTILINE))
        half_inputs = re.findall(r"OpFConvert %(v\d)?half (%\S+)", asm)
        if not half_inputs or any(types.get(value) != f"%{width}float" for width, value in half_inputs):
            raise AssertionError(f"{entry} bypassed the native f32 intermediate")
        if "OpBitwiseAnd %uint" not in asm or "OpBitcast %uint " not in asm:
            raise AssertionError(f"{entry} omitted round-to-nearest-even before half conversion")
    driver = out / "narrow_double_driver.cpp"
    driver.write_text(
        """#include "narrow_double.adhd.h"
#include <cassert>

int main(){
    using namespace NWB;
    const Double4 src[]{{2049.00001, 2050.99999, -2049.00001, -2050.99999}};
    f32 dst[13]{};
    NarrowDoubleGpuKernel::RunCpu(1u, Span<const Double4>(src, 1u), Span<f32>(dst, 13u));
    const f32 expected[]{2048, 2052, -2048, -2052};
    for(u32 i = 0u; i < 13u; ++i)
        assert(dst[i] == expected[i % 4u]);

    const Double3Int wide[]{{2049.00001, 2.0, 3.0, 99}};
    const Float3UInt narrow[]{{1.0f, 2.0f, 3.0f, 4u}};
    f32 lanes[6]{};
    MixedCoordinatesGpuKernel::RunCpu(1u, Span<const Double3Int>(wide, 1u), Span<const Float3UInt>(narrow, 1u), Span<f32>(lanes, 6u));
    assert(lanes[0] == 2048.0f && lanes[1] == 0.0f && lanes[2] == 7.5f);
    assert(lanes[3] == 1.0f && lanes[4] == 123.0f && lanes[5] == -1.5f);
}
""",
        encoding="utf-8",
    )
    compile_and_run_cxx(
        [driver, out / "narrow_double.adhd.cpp"], out, out / "narrow_double.exe", cwd=out,
        label="double-to-half midpoint rounding",
    )

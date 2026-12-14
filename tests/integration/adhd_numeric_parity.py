import pathlib
import re


def run_numeric_parity_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    from adhd_compiler_cli_tests import compile_and_run_cxx, compile_slang_spirv, run_adhd_compiler

    out = root / "numeric_parity"
    out.mkdir()
    run_generated_swizzle_tests(compiler, out)
    source = out / "numeric.adhd"
    source.write_text(
        """VectorSingle Fraction(in VectorSingle v, mut VectorSingle whole){
    return ModF(v, whole);
}

VectorDouble CpuHyperbolic(in VectorDouble v){
    return TanH(v);
}

[gpu_kernel(1)]
void Single(in VectorSingle v, mut GpuSpan<f32x4> dst, mut GpuSpan<u32x4> bits){
    VectorSingle whole = VectorSingle(0.0f);
    dst[0u] = f32x4(Fraction(v, whole));
    dst[1u] = f32x4(whole);
    dst[2u] = f32x4(Truncate(v));
    dst[3u] = f32x4(FMod(v, 2.0f));
    dst[4u] = f32x4(TanH(v));
    const auto encoded = F32ToF16(v);
    bits[0u] = encoded;
    dst[5u] = F16ToF32(encoded);
}

[gpu_kernel(1)]
void Double(in VectorDouble v, mut GpuSpan<f64x4> dst){
    VectorDouble whole = VectorDouble(0.0);
    dst[0u] = f64x4(ModF(v, whole));
    dst[1u] = f64x4(whole);
    dst[2u] = f64x4(Truncate(v));
    dst[3u] = f64x4(FMod(v, VectorDouble(2.0)));
    dst[4u] = f64x4(Sqrt(Abs(v)));
}

class WideValue{
    public f64 value = 0.0;
}

[gpu_kernel(1)]
void WideStorage(mut GpuSpan<WideValue> data){
    data[0u].value = 1.0;
}

f32 ViaDouble(in f32 value){
    return cast<f32>(Remainder(cast<f64>(value), 2.0));
}

[gpu_kernel(1)]
void HiddenDouble(mut GpuSpan<f32> data){
    data[0u] = ViaDouble(data[0u]);
}

type HalfLane = f16;
type HalfRegister = VectorHalf;
const HalfLane s_HalfOne = 0.5h + 0.5h;

HalfLane AddBias(in HalfLane value, in f32 bias){
    return cast<f32>(value) + bias;
}

[gpu_kernel(1)]
void HalfRounding(in GpuSpan<f16x4> src, in GpuSpan<f32x4> wide, mut GpuSpan<f16x4> dst){
    const HalfRegister x = HalfRegister(src[0u]);
    const HalfRegister y = HalfRegister(src[1u]);
    const HalfRegister delta = (x + y) - x;
    const HalfRegister fused = Fma(x, y, y) - x;
    const HalfLane dot = Dot(x.yx, y.xy) - x.x;
    const HalfLane scalar = (x.x + s_HalfOne) - x.x;
    dst[0u] = f16x4(delta.x, fused.y, dot, scalar);
    HalfRegister updated = x;
    updated *= y;
    updated /= x;
    const VectorSingle a = VectorSingle(wide[0u]);
    const VectorSingle b = VectorSingle(wide[1u]);
    const VectorHalf narrowed = VectorHalf(a - b);
    const f16 lane = cast<f16>(a.y + b.z);
    dst[1u] = f16x4(updated.x, updated.y, narrowed.z, lane);
    HalfLane implicitValue = a.x + b.x;
    implicitValue = cast<f32>(implicitValue) - b.y;
    updated.x = a.z + b.w;
    dst[2u] = f16x4(implicitValue, updated.x, AddBias(a.y - b.y, a.z), lane);
}

[gpu_kernel(1)]
void HalfOutputs(in GpuSpan<f16x3> src, mut GpuSpan<f16x3> dst){
    const VectorHalf x = VectorHalf(src[0u], 0.0h);
    VectorHalf y = x;
    y += VectorHalf(1.0h);
    y -= x;
    dst[0u] = f16x3(y.xyz);
    y.x = 2049.0f;
    const VectorHalf delta = y - x;
    VectorHalf s = VectorHalf(0.0h);
    VectorHalf c = VectorHalf(0.0h);
    SinCos(x, s, c);
    const VectorHalf ds = s - VectorHalf(0.84130859375h);
    const VectorHalf dc = c - VectorHalf(0.54052734375h);
    dst[1u] = f16x3(delta.x, ds.y, dc.y);
    f16 scalarWhole = 0.0h;
    const f16 scalarFraction = ModF(x.z, scalarWhole);
    VectorHalf whole = VectorHalf(0.0h);
    const VectorHalf fraction = ModF(x, whole);
    dst[2u] = f16x3(scalarFraction, scalarWhole, fraction.z);
    const VectorHalf unit = Normalize(x.xyz);
    dst[3u] = f16x3(unit.x, Length(x.xyz), LengthSq(x.yz));
}

[gpu_kernel(1)]
void Storage(in GpuSpan<f32x3u> src, mut GpuSpan<u32x3u> bits, mut GpuSpan<f32x3u> dst){
    const auto packed = F32ToF16(src[0u]);
    bits[0u] = packed;
    dst[0u] = F16ToF32(packed);
    const f32x2u pair = f32x2u(src[0u].x, src[0u].y);
    const f32x2u restored = F16ToF32(F32ToF16(pair));
    dst[1u] = f32x3u(restored.x, restored.y, 0.0f);
    const f32x4u wide = f32x4u(src[0u].x, 0.0f, src[0u].y, src[0u].z);
    const f32x4u roundTrip = F16ToF32(F32ToF16(wide));
    dst[2u] = f32x3u(roundTrip.x, roundTrip.z, roundTrip.w);
}

[gpu_kernel(1)]
void MixedScalars(mut GpuSpan<f32x4> dst, in f32 a, in f16 b, in i32 exponent){
    const f16 step = b;
    const f32 fma = -1.0f;
    const auto rem = Remainder(a, b);
    dst[0u] = f32x4(Step(a, step), Fma(a, b, fma), FMod(a, b), rem);
    dst[1u] = f32x4(Mad(b, a, -1.0f), SmoothStep(0.0h, 2.0f, a), ATan2(a, b), Pow(a, exponent));
    dst[2u] = f32x4(cast<f32>(Remainder(3.0h, b + b)), cast<f32>(LdExp(b, 0.5h)), Remainder(5.0f, -2.0f), Remainder(-7.0f, -2.0f));
    const VectorHalf v = VectorHalf(3.0h, -3.0h, 5.0h, 7.0h);
    const VectorHalf r = Remainder(v, 2.0h);
    dst[3u] = f32x4(cast<f32>(r.x), cast<f32>(r.y), cast<f32>(r.z), cast<f32>(r.w));
    dst[4u] = f32x4(Remainder(3, exponent), Sqrt(exponent), Fma(2049, exponent, 1), LdExp(exponent, -2));
    const i32 large = 16777215 + exponent;
    dst[5u] = f32x4(Step(large, large - 1), Mad(large, 1, 1) - large, Lerp(large, large + 1, 1) - large, SmoothStep(0, exponent, 1));
}

[gpu_kernel(1)]
void MixedDouble(mut GpuSpan<f64x4> dst, in f64 x, in f32 y){
    const VectorDouble v = VectorDouble(x, -x, 7.0, -5.0);
    dst[0u] = f64x4(Remainder(v, 2.0));
    const auto wide = Fma(y, x, -3.0f);
    dst[1u] = f64x4(Step(x, 3.0f), wide, FMod(x, y), Remainder(x, y));
}
""",
        encoding="utf-8",
    )
    run_adhd_compiler(
        compiler, ["--input", source, "--output", out, "--namespace", "NWB::Numeric"],
        cwd=out, expect_ok=True, context="numeric CPU and GPU builtins",
    )
    slangi = out / "numeric.adhd.slangi"
    for entry in ("Single", "Double", "HalfOutputs", "HalfRounding", "Storage", "MixedScalars", "MixedDouble", "WideStorage", "HiddenDouble"):
        compile_slang_spirv(compiler, slangi, "compute", entry, emit_directly=True)

    asm_path, _ = compile_slang_spirv(
        compiler, slangi, "compute", "HalfRounding", target="spirv-asm",
        out_path=out / "HalfRounding.spvasm", emit_directly=True, profile="spirv_1_5",
        extra_args=("-warnings-as-errors", "all"),
    )
    asm = asm_path.read_text(encoding="utf-8")
    decorations = re.findall(r"OpDecorate (%\S+) NoContraction\b", asm)
    if len(set(decorations)) != len(decorations):
        raise AssertionError("duplicate NoContraction decoration on a half operation")
    operations = re.findall(
        r"(%\S+) = (OpFAdd|OpFSub|OpFMul|OpFDiv|OpDot|OpExtInst %\S+ %\S+ Fma|OpFConvert %(?:v\d)?half)\b", asm,
    )
    if not operations or not any(op == "OpDot" for _, op in operations):
        raise AssertionError(f"missing arithmetic in half precision shader:\n{asm}")
    for result, operation in operations:
        if operation == "OpDot":
            if f"{result} = OpDot %float " not in asm or not re.search(rf"OpFConvert %half {re.escape(result)}\b", asm):
                raise AssertionError(f"expected a full precision dot product rounded to half: {result}")
        if result not in decorations:
            raise AssertionError(f"missing NoContraction on {result} = {operation} before Vulkan shader creation")

    storage = out / "half_storage.adhd"
    storage.write_text(
        "[gpu_kernel(1)] void CopyHalf(in GpuSpan<f16x4> src, mut GpuSpan<f16x4> dst){ dst[0u] = src[0u]; }\n",
        encoding="utf-8",
    )
    run_adhd_compiler(
        compiler, ["--input", storage, "--output", out, "--namespace", "NWB::Numeric"],
        cwd=out, expect_ok=True, context="half storage without arithmetic",
    )
    copy_shader = out / "half_storage.adhd.slangi"
    if "__adhd_round_half" in copy_shader.read_text(encoding="utf-8"):
        raise AssertionError("copying half storage emitted unused rounding helpers")
    compile_slang_spirv(compiler, copy_shader, "compute", "CopyHalf", emit_directly=True)

    specialized = out / "half_specialization.adhd"
    specialized.write_text(
        "[gpu_kernel(1)] void Narrow<T>(in f32 a, mut GpuSpan<f32> dst){ dst[0u] = cast<f32>(T(a)); }\n"
        "gpu_instantiate Narrow<f16>;\n"
        "gpu_instantiate Narrow<f64>;\n",
        encoding="utf-8",
    )
    run_adhd_compiler(
        compiler, ["--input", specialized, "--output", out, "--namespace", "NWB::Numeric"],
        cwd=out, expect_ok=True, context="half constructor in specialized kernel",
    )
    shader = out / "half_specialization.adhd.slangi"
    entries = re.findall(r"void (Narrow__f16__\w+)\(", shader.read_text(encoding="utf-8"))
    if len(entries) != 1:
        raise AssertionError(f"expected a single half specialization, got {entries}")
    compile_slang_spirv(compiler, shader, "compute", entries[0], emit_directly=True)

    driver = out / "numeric_driver.cpp"
    driver.write_text(
        """#include "numeric.adhd.h"
#include "half_specialization.adhd.h"
#include <cassert>
#include <cmath>

struct NumericDevice{
    bool nativeDouble;
    NumericDevice& graphics(){ return *this; }
    NumericDevice& getDevice(){ return *this; }
    bool supportsShaderFloat64()const{ return nativeDouble; }
};

static void CheckDoubleSelection(){
    using namespace NWB::Numeric;
    static_assert(!SingleGpuKernel::s_NeedsFloat64 && !MixedScalarsGpuKernel::s_NeedsFloat64);
    static_assert(DoubleGpuKernel::s_NeedsFloat64 && MixedDoubleGpuKernel::s_NeedsFloat64);
    static_assert(WideStorageGpuKernel::s_NeedsFloat64 && HiddenDoubleGpuKernel::s_NeedsFloat64);
    static_assert(!NarrowGpuKernel<Float16>::s_NeedsFloat64 && NarrowGpuKernel<f64>::s_NeedsFloat64);
    NumericDevice cmd{false};
    const AdhdComputeLaunch<HiddenDoubleGpuKernel> cpu(cmd);
    assert(cpu.cpuAllowed() && cpu.requiresCpu());
    auto cost = cpu.cost(cmd, false);
    assert(cost.shouldRunCpu(1000000u));
    cost.requiresGpu = true;
    assert(!cost.shouldRunCpu(1000000u));
    assert(!AdhdComputeLaunch<SingleGpuKernel>(cmd).requiresCpu());
    cmd.nativeDouble = true;
    const AdhdComputeLaunch<HiddenDoubleGpuKernel> gpu(cmd);
    assert(!gpu.requiresCpu() && !gpu.cost(cmd, true).shouldRunCpu(1000000u));
}

static void CheckMixedScalarMath(){
    Float4 a[6]{};
    Double4 b[2]{};
    const float x = 1.000244140625f;
    NWB::Numeric::MixedScalarsGpuKernel::RunCpu(1u, Span<Float4>(a, 6u), x, Float16(1.0f), 2);
    assert(a[0].x == 0 && a[0].y == x - 1 && a[0].z == x - 1 && a[0].w == x - 1);
    assert(a[1].x == x - 1 && a[1].y > 0.5f && a[1].z > 0.78545f && std::abs(a[1].w - x * x) < 2e-7f);
    assert(a[2].x == -1 && a[2].y > 1.41f && a[2].y < 1.42f && a[2].z == 1 && a[2].w == 1);
    assert(a[3].x == -1 && a[3].y == 1 && a[3].z == 1 && a[3].w == -1);
    assert(a[4].x == -1 && std::abs(a[4].y - std::sqrt(2.0f)) < 1e-6f && a[4].z == 4099 && a[4].w == 0.5f);
    assert(a[5].x == 0 && a[5].y == 1 && a[5].z == 1 && a[5].w == 0.5f);
    const double d = 3.0 + 0x1p-35;
    NWB::Numeric::MixedDoubleGpuKernel::RunCpu(1u, Span<Double4>(b, 2u), d, 1.0f);
    assert(b[0].x == d - 4 && b[0].y == 4 - d && b[0].z == -1 && b[0].w == -1);
    assert(b[1].x == 0 && b[1].y == d - 3 && b[1].z == d - 3 && b[1].w == d - 3);
}

int main(){
    CheckDoubleSelection();
    CheckMixedScalarMath();
    f32 narrowed[1]{};
    NWB::Numeric::NarrowGpuKernel<::Float16>::RunCpu(1u, 2048.75f, ::Span<f32>(narrowed, 1));
    assert(narrowed[0] == 2048.0f);
    Float4 values[6]{};
    UInt4 bits[1]{};
    const auto v = ::VectorSet(-3.5f, -2.0f, -0.0f, 3.5f);
    NWB::Numeric::SingleGpuKernel::RunCpu(1u, v, ::Span<Float4>(values, 6), ::Span<UInt4>(bits, 1));
    assert(values[0].x == -0.5f && std::signbit(values[0].y) && std::signbit(values[0].z));
    assert(values[1].x == -3.0f && values[1].w == 3.0f && values[2].x == values[1].x);
    assert(values[3].x == -1.5f && values[3].w == 1.5f && std::signbit(values[3].y));
    assert(std::abs(values[4].x - std::tanh(-3.5f)) < 1.0e-5f);
    assert(bits[0].x == 0xc300u && bits[0].z == 0x8000u);
    assert(values[5].x == -3.5f && std::signbit(values[5].z));
    Double4 doubles[5]{};
    const auto d = ::VectorDoubleSet(-3.5, -2.0, -0.0, 3.5);
    NWB::Numeric::DoubleGpuKernel::RunCpu(1u, d, ::Span<Double4>(doubles, 5));
    assert(doubles[0].x == -0.5 && std::signbit(doubles[0].y) && std::signbit(doubles[0].z));
    assert(doubles[1].x == doubles[2].x && doubles[1].x == -3.0);
    assert(doubles[3].x == -1.5 && doubles[3].w == 1.5);
    assert(std::abs(::VectorDoubleGetX(NWB::Numeric::CpuHyperbolic(d)) - std::tanh(-3.5)) < 1.0e-12);
    const Half3 halfIn[1] = { Half3(2048.0f, 1.0f, -1.5f) };
    Half3 halfOut[4]{};
    NWB::Numeric::HalfOutputsGpuKernel::RunCpu(1u, ::Span<const Half3>(halfIn, 1), ::Span<Half3>(halfOut, 4));
    assert(halfOut[0].x == 0.0f && halfOut[0].y == 1.0f && halfOut[0].z == 1.0f);
    assert(halfOut[1].x == 0.0f && halfOut[1].y == 0.0f && halfOut[1].z == 0.0f);
    assert(halfOut[2].x == -0.5f && halfOut[2].y == -1.0f && halfOut[2].z == -0.5f);
    assert(halfOut[3].x == 1.0f && halfOut[3].y == 2048.0f && halfOut[3].z == 3.25f);
    const Float3U src[1] = { Float3U(-0.0f, 1.0f, 65504.0f) };
    UInt3U packed[1]{};
    Float3U unpacked[3]{};
    NWB::Numeric::StorageGpuKernel::RunCpu(1u, ::Span<const Float3U>(src, 1), ::Span<UInt3U>(packed, 1), ::Span<Float3U>(unpacked, 3));
    assert(packed[0].x == 0x8000u && packed[0].y == 0x3c00u && packed[0].z == 0x7bffu);
    for(const auto& row : unpacked)
        assert(std::signbit(row.x) && row.y == 1.0f);
    assert(unpacked[0].z == 65504.0f && unpacked[2].z == 65504.0f);
}
""",
        encoding="utf-8",
    )
    compile_and_run_cxx(
        [driver, out / "numeric.adhd.cpp", out / "half_specialization.adhd.cpp"], out, out / "numeric.exe",
        cwd=out, label="signed SIMD remainders and vector half conversions",
    )

    for call in ("SinCos(x, y, z)", "ModF(y, z)"):
        source.write_text(
            f"void Bad(in VectorHalf x, mut VectorSingle y, mut VectorHalf z){{ {call}; }}\n",
            encoding="utf-8",
        )
        result = run_adhd_compiler(
            compiler, ["--input", source, "--output", out], cwd=out, expect_ok=False, context=call,
        )
        if "require output types to match the input type" not in result.stdout + result.stderr:
            raise AssertionError(f"missing diagnostic for {call}:\n{result.stdout}\n{result.stderr}")

    for call in ("SinCos(x.xy, s.xy, c.xy)", "ModF(x.xy, s.xy)"):
        source.write_text(
            "void Invalid(in VectorHalf x){ VectorHalf s = x; VectorHalf c = x; " + call + "; }\n",
            encoding="utf-8",
        )
        result = run_adhd_compiler(
            compiler, ["--input", source, "--output", out], cwd=out, expect_ok=False, context=call,
        )
        if "cannot pass a SIMD lane or swizzle" not in result.stdout + result.stderr:
            raise AssertionError(f"missing swizzle output diagnostic for {call}:\n{result.stdout}\n{result.stderr}")

    for receiver, scalar, operation, diagnostic in (
        ("mut GpuRWTexture1D", "u32", "atomicMul", "'atomicMul' is only supported on GPU buffer"),
        ("in GpuTexture1D", "u32", "atomicAdd", "atomic operation is not supported on this GPU handle"),
        ("mut GpuSpan", "u32", "atomicAdd64", "atomic operation is not supported on this GPU handle"),
        ("mut GpuSpan", "f32", "atomicAnd", "floating-point GPU buffer/ptr handles only support"),
    ):
        for generic in (False, True):
            elem = "T" if generic else scalar
            code = (
                f"[gpu_kernel(1)] void Bad{'<T>' if generic else ''}({receiver}<{elem}> dst)"
                f"{{ dst.{operation}(0u, {elem}(1)); }}\n"
            )
            if generic:
                code += f"gpu_instantiate Bad<{scalar}>;\n"
            source.write_text(code, encoding="utf-8")
            result = run_adhd_compiler(
                compiler, ["--input", source, "--output", out], cwd=out, expect_ok=False, context=code,
            )
            if (result.stdout + result.stderr).count(diagnostic) != 1:
                raise AssertionError(f"expected one atomic diagnostic for {code}{result.stdout}\n{result.stderr}")

    unsupported = ("Sin", "Cos", "Tan", "ASin", "ACos", "ATan", "ATan2", "TanH",
                   "Exp", "Exp2", "Log", "Log2", "Pow", "Radians", "Degrees", "LdExp", "SinCos")
    for scalar, stored in (("f64", "f64"), ("VectorDouble", "f64x4")):
        lines = []
        for name in unsupported:
            args = "x, x" if name in ("ATan2", "Pow", "LdExp") else "x"
            if name == "SinCos":
                lines.append(f"    {scalar} s = x; {scalar} c = x; SinCos(x, s, c); y += s + c;")
            else:
                lines.append(f"    y += {name}({args});")
        source.write_text(
            f"{scalar} Shared(in {scalar} x){{\n    {scalar} y = x;\n"
            + "\n".join(lines)
            + "\n    return y;\n}\n"
            + f"[gpu_kernel(1)] void Bad(in {scalar} x, mut GpuSpan<{stored}> dst){{ dst[0u] = {stored}(Shared(x)); }}\n",
            encoding="utf-8",
        )
        result = run_adhd_compiler(
            compiler, ["--input", source, "--output", out], cwd=out, expect_ok=False,
            context=f"double precision GPU diagnostics for {scalar}",
        )
        messages = result.stdout + result.stderr
        for name in unsupported:
            if f"'{name}' does not support double precision on the GPU" not in messages:
                raise AssertionError(f"missing {name} diagnostic for {scalar}:\n{messages}")

    for expr, expected in (
        ("Sin(-f64(x))", "'Sin' does not support double precision on the GPU"),
        ("F16ToF32(VectorSingle(x))", "F16ToF32 requires an integer scalar"),
        ("F32ToF16(VectorDouble(x))", "F32ToF16 requires a numeric scalar"),
    ):
        source.write_text(
            f"[gpu_kernel(1)] void Invalid(in f32 x, mut GpuSpan<f64> dst){{ dst[0u] = {expr}; }}\n",
            encoding="utf-8",
        )
        result = run_adhd_compiler(
            compiler, ["--input", source, "--output", out], cwd=out, expect_ok=False, context=expr,
        )
        if expected not in result.stdout + result.stderr:
            raise AssertionError(f"missing diagnostic for {expr}:\n{result.stdout}\n{result.stderr}")


def run_generated_swizzle_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    from adhd_compiler_cli_tests import compile_and_run_cxx, compile_slang_spirv, run_adhd_compiler

    source = root / "swizzles.adhd"
    kernels = [
        "class Params{ public u32 bias = u32(); public f32 scale = f32(); }",
        "T ClearValue<T>(in T value){ return T(); }",
        'StringView PickMode(in b8 flag, in StringView mode){ return Select(flag, mode, "default"); }',
        'StringView PickDefault(in b8 flag, in StringView mode){ return Select(flag, "default", mode); }',
        'StringView PickLiteral(in b8 flag){ return Select(flag, "a", "b"); }',
    ]
    vectors = (("Half", "f16x4", "Half4", "h"), ("Single", "f32x4", "Float4", "f"), ("Double", "f64x4", "Double4", ""))
    lanes = (1, 2, 3, 4)
    checks = []
    for precision, storage, cpp_row, suffix in vectors:
        register = f"Vector{precision}"
        kernel = f"Swizzle{precision}"
        kernels.append(f"[gpu_kernel(1)] void {kernel}(in GpuSpan<Params> src, mut GpuSpan<{storage}> dst){{")
        values = ", ".join(f"{x}.0{suffix}" for x in lanes)
        kernels.append(f"    const {register} v = {register}({values});")
        kernels.append(f"    {register} t = v;")
        rows = []

        def store(expression, expected):
            kernels.append(f"    dst[{len(rows)}u] = {storage}({expression});")
            rows.append(expected)

        for width in (2, 3, 4):
            for start in range(4):
                order = tuple((start + i) % 4 for i in range(width))
                mask = "".join("xyzw"[i] for i in order)
                selected = [lanes[i] for i in order]
                kernels.append(f"    t = v.{mask};")
                store("t", selected + [0] * (4 - width))
                for op in ("=", "+=", "-="):
                    kernels.append("    t = v;")
                    kernels.append(f"    t.{mask} {op} t.{mask[::-1]};")
                    expected = list(lanes)
                    for i, rhs in zip(order, reversed(selected)):
                        expected[i] = {"=": rhs, "+=": lanes[i] + rhs, "-=": lanes[i] - rhs}[op]
                    store("t", expected)
        kernels.extend(["    t = v;", "    t.bgr.gr = v.xz;", f"    t.xw *= 2.0{suffix};"])
        store("t", [2, 1, 3, 8])
        kernels.append(f"    t.yz /= 0.5{suffix};")
        store("t", [2, 2, 6, 8])
        kernels.append(f"    t.x = cast<{storage[:-2]}>(ClearValue(src[0u].bias));")
        store("t", [0, 2, 6, 8])
        kernels.append(f"    t.wz[0u] = 3.0{suffix};")
        kernels.append("    u32 lane = GpuIndex();")
        kernels.append(f"    t.yzx[lane++] += 2.0{suffix};")
        kernels.append(f"    t.x = cast<{storage[:-2]}>(lane);")
        store("t", [1, 4, 6, 3])
        kernels.append(f"    const {storage[:-2]} old = t.yzx[lane++]++;")
        kernels.append(f"    const {storage[:-2]} next = --t.y;")
        store(f"old, next, t.z, cast<{storage[:-2]}>(lane)", [6, 3, 7, 2])
        kernels.append("    t.x = t.w--;")
        kernels.append("    t.y = ++t.x;")
        store("t", [4, 4, 7, 2])
        kernels.append(f"    const {register} splat = (t = 3.0{suffix});")
        kernels.append(f"    const {register} sum = (t += v);")
        store("splat + sum", [7, 8, 9, 10])
        store(f"Cross(v.xy + 1.0{suffix}, v.zyx)", [3, -2, -5, 0])
        store("Cross(v.zyx, -(v.yx - v))", [-1, -1, 5, 0])
        axis = f"{register}(-1.0{suffix}, 0.0{suffix}, 0.0{suffix}, 0.0{suffix})"
        store(f"Reflect(v.xy + 1.0{suffix}, {axis}.xyz)", [-2, 3, 0, 0])
        store(f"Refract(v.xy + 1.0{suffix}, {axis}.xyz, 1.0{suffix})", [2, 3, 0, 0])
        store(f"Reflect(1.0{suffix}, {axis}.xyz)", [-1, 1, 1, 0])
        store(f"Reflect(v.xy, 1.0{suffix})", [-5, -4, 0, 0])
        store(f"Refract(1.0{suffix}, {axis}.xy, 1.0{suffix})", [1, 1, 0, 0])
        eta = f"{register}(1.0{suffix}, 0.0{suffix}, 2.0{suffix}, 1.0{suffix})"
        store(f"Refract(-{axis}.xyz, -{axis}.yxz, {eta})", [1, -1, 0, 0])

        increment = f"cast<{storage[:-2]}>(lane++)"
        store(increment, [2] * 4)
        kernels.append(f"    const {storage}u unaligned({increment});")
        store(f"{register}(unaligned)", [3] * 4)
        if precision != "Half":
            kernels.append(f"    const {storage}x4 square = {storage}x4({increment});")
            kernels.append(f"    const Matrix{precision} filled({increment});")
            store(f"Mul(Matrix{precision}(square), v)", [40] * 4)
            store("Mul(filled, v)", [50] * 4)
        store(f"cast<{storage[:-2]}>(lane)", [4 if precision == "Half" else 6] * 4)

        def store_converted(values, expected):
            store(", ".join(f"cast<{storage[:-2]}>({value})" for value in values), expected)

        store_converted(("All(v.xy)", "All(v.yxz)", "All(v.xy * v.xy)",
                          f"All({register}(v.x, v.y, 0.0{suffix}, 0.0{suffix}))"), [1, 1, 1, 0])
        store_converted(("IsFinite(v.xy / v.xy)", "IsInf(v / v.xy)", "IsNaN(v.xy / v.xy)",
                          "Any(v.xy - v)"), [1, 0, 0, 0])
        store_converted(("All(v.xy == v.xy)", "Any(v.xy != v.xy)", "All(v.xyz - v.xyz)",
                          "IsFinite(-(v / v.yzx))"), [1, 0, 0, 1])
        kernels.append(f"    const auto picked = Select(v.xy > 1.5{suffix}, 7.0{suffix}, v);")
        store("picked", [1, 7, 3, 4])
        store(f"Select(v.xy > 1.5{suffix}, v, 3.0{suffix})", [3, 2, 3, 3])
        store(f"Select(v.xy > 1.5{suffix}, 7.0{suffix}, 9.0{suffix})", [9, 7, 9, 9])
        kernels.append(f"    const auto ints = Select(v.xy > 1.5{suffix}, 7u, 9u);")
        kernels.append(f"    const auto mask = Select(v.xyz < 2.5{suffix}, false, true);")
        kernels.append(f"    const auto neg = Select(v > 1.5{suffix}, -2, 4);")
        store_converted(("ints.x", "ints.y", "mask.z", "neg.w"), [9, 7, 1, -2])
        kernels.append(f"    const auto ids = Select(v.xy > 1.5{suffix}, cast<u16>(2u), cast<u16>(8u));")
        kernels.append("    const auto maskOr = Select(mask, true, !mask);")
        kernels.append("    const auto maskAnd = Select(mask, !mask, false);")
        store_converted(("maskOr.x", "maskOr.z", "maskAnd.x", "maskAnd.z"), [1, 1, 0, 0])
        kernels.append("    const auto pairDot = Dot(v.xy, v.yx);")
        kernels.append("    const auto bias = v.x + v.y;")
        kernels.append("    const auto unit = 1u;")
        kernels.append("    const auto chosen = Select(true, 1.0h, 2.0f);")
        store_converted(("ids.x", "ids.y", "pairDot", "bias"), [8, 2, 4, 3])
        store_converted(("unit", "chosen", "v.z", "v.w"), [1, 1, 3, 4])
        if precision == "Half":
            store("Reflect(1.0h, 1.0h), Refract(1.0h, -1.0h, 1.0h), Reflect(2.0h, 0.0h), Refract(1.0h, 0.0h, 2.0h)",
                  [-1, 1, 2, 0])
            kernels.append("    f16x4u raw = f16x4u(cast<u16>(0x3c00u), 2.0h, 3.0f, cast<u16>(0xc400u));")
            store("VectorHalf(raw)", [1, 2, 3, -4])
            kernels.append("    u32 index = GpuIndex();")
            kernels.append("    raw[index++] = cast<u16>(0x4500u);")
            kernels.append("    raw.z = raw.x;")
            store("VectorHalf(raw)", [5, 2, 5, -4])
            kernels.append("    const f16x4u packed = f16x4u(v);")
            kernels.append("    const f16x2u pair = f16x2u(v.zy);")
            store("VectorHalf(packed)", [1, 2, 3, 4])
            store("VectorHalf(pair)", [3, 2, 0, 0])
            store_converted(("raw.x == cast<u16>(0x4500u)", "packed[index] == cast<u16>(0x4000u)",
                             "pair.x == cast<u16>(0x4200u)", "index"), [1, 1, 1, 1])
            kernels.append("    f16 scalar = 1.0h;")
            kernels.append("    const f16 first = scalar++;")
            kernels.append("    const f16 second = ++scalar;")
            kernels.append("    const f16 third = --scalar;")
            kernels.append("    t = VectorHalf(2048.0h);")
            kernels.append("    const VectorHalf rounded = (t += VectorHalf(1.0h));")
            store("first, second, third, rounded.x - 2048.0h", [1, 3, 2, 0])
        kernels.append("}")
        checks.append(f"    {cpp_row} out{precision}[{len(rows)}]{{}};")
        checks.append(f"    {kernel}GpuKernel::RunCpu(1u, params, ::Span<{cpp_row}>(out{precision}, {len(rows)}));")
        for index, values in enumerate(rows):
            check = " && ".join(f"out{precision}[{index}].{lane} == {value}.0f" for lane, value in zip("xyzw", values))
            checks.append(f"    assert({check});")

    source.write_text("\n".join(kernels) + "\n", encoding="utf-8")
    run_adhd_compiler(
        compiler, ["--input", source, "--output", root, "--namespace", "NWB::Swizzles"],
        cwd=root, expect_ok=True, context="generated swizzle reads and writes",
    )
    slangi = root / "swizzles.adhd.slangi"
    if slangi.read_text(encoding="utf-8").count("all(v.xy)") != len(vectors):
        raise AssertionError("All(v.xy) must ignore inactive register lanes in every precision")
    for precision, *_ in vectors:
        compile_slang_spirv(compiler, slangi, "compute", f"Swizzle{precision}",
                            emit_directly=True, extra_args=("-warnings-as-errors", "all"))
    bindings = root / "bindings.adhd"
    bindings.write_text(
        "[gpu_kernel(1)] void BindType<Params>(in Params p, mut GpuSpan<Params> dst){ dst[0u] = p + Params(1u); }\n"
        "gpu_instantiate BindType<u32>;\n"
        "[gpu_kernel(1)] void BindValue(in u32 Params, mut GpuSpan<u32> dst){ dst[0u] = Params; }\n"
        "[gpu_kernel(1)] void BindNames(in u32 countX, in u32 groupX, in u32 cmd, in u32 pass, in u32 variantName, "
        "in u32 byteOffset, in u32 IsParallel, in u32 WaveSize, in u32 forEachIndex, mut GpuSpan<u32> dst){\n"
        "    dst[0u] = countX + groupX + cmd + pass + variantName + byteOffset + IsParallel + WaveSize + forEachIndex;\n"
        "}\n",
        encoding="utf-8",
    )
    run_adhd_compiler(compiler, ["--input", bindings, "--output", root, "--namespace", "NWB::Bindings"],
                      cwd=root, expect_ok=True, context="source names shared with generated bindings")
    shader = root / "bindings.adhd.slangi"
    bound = re.findall(r"void (BindType__u32__\w+)\(", shader.read_text(encoding="utf-8"))
    if len(bound) != 1:
        raise AssertionError(f"expected one BindType specialization, found {bound}")
    for entry in (bound[0], "BindValue", "BindNames"):
        compile_slang_spirv(compiler, shader, "compute", entry, emit_directly=True)
    driver = root / "swizzles_driver.cpp"
    driver.write_text(
        '#include "swizzles.adhd.h"\n#include "bindings.adhd.h"\n#include <cassert>\n'
        'int main(){\n    using namespace NWB::Swizzles;\n'
        '    assert(PickMode(true, "chosen") == "chosen" && PickMode(false, "other") == "default");\n'
        '    assert(PickDefault(true, "chosen") == "default" && PickDefault(false, "other") == "other");\n'
        '    assert(PickLiteral(true) == "a" && PickLiteral(false) == "b");\n'
        '    const Params data[1]{};\n    const ::Span<const Params> params(data, 1);\n'
        '    u32 names[1]{};\n'
        '    NWB::Bindings::BindNamesGpuKernel::RunCpu(1u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, ::Span<u32>(names, 1));\n'
        '    assert(names[0] == 45u);\n'
        + "\n".join(checks) + "\n}\n",
        encoding="utf-8",
    )
    compile_and_run_cxx([driver, root / "swizzles.adhd.cpp", root / "bindings.adhd.cpp"], root, root / "swizzles.exe",
                        cwd=root, label="generated swizzle CPU references")
    source.write_text(
        "f32 Channel(in VectorHalf v){ return cast<f32>(v.x); }\n"
        "f32 Channel(in VectorSingle v){ return v.x; }\n",
        encoding="utf-8",
    )
    result = run_adhd_compiler(compiler, ["--input", source, "--output", root], cwd=root,
                               expect_ok=False, context="native SIMD overload collision")
    if "CPU overloads cannot differ only by VectorHalf and VectorSingle" not in result.stdout + result.stderr:
        raise AssertionError(f"missing native overload diagnostic\n{result.stdout}\n{result.stderr}")
    for body in (
        "VectorSingle Read(in GpuRawBuffer src){ return src.load<f32x4>(0u); }",
        "void Take(in VectorSingle v){} void Pass(in GpuSpan<f32x4> src){ Take(src[0u]); }",
        "class Record{ public f32x3u p; } VectorSingle Read(in Record r){ return r.p; }",
    ):
        source.write_text(body + "\n", encoding="utf-8")
        result = run_adhd_compiler(compiler, ["--input", source, "--output", root], cwd=root,
                                   expect_ok=False, context=body)
        if "load SIMD storage with VectorSingle(value)" not in result.stdout + result.stderr:
            raise AssertionError(f"missing SIMD load diagnostic for {body}\n{result.stdout}\n{result.stderr}")
    for assignment, diagnostic in (
        ("v = Select(v.xy > 0.0f, v, VectorDouble(1.0))", "Select requires matching vector precisions"),
        ("const auto bad = Select(v.xy > 0.0f, true, v.xyz > 0.0f)", "Select requires matching boolean mask widths"),
        ("const auto bad = Select(v, 1.0f, 0.0f)", "Select requires a boolean scalar or mask condition"),
        ("v = Refract(v, 1.0f, VectorDouble(1.0))", "vector math requires matching vector precisions"),
        ("v = Reflect(v, true)", "vector math requires numeric scalars or vector registers"),
        ("v = Clamp(1.0f, v, VectorDouble(1.0))", "vector math requires matching vector precisions"),
        ("const auto bad = Remainder<i32>(3, 2)", "floating-point math requires f16, f32 or f64"),
        ("v.xx = v.xy", "distinct destination lanes"),
        ("v.rgr += v.xyz", "distinct destination lanes"),
        ("v = v.xy.zw", "invalid SIMD swizzle component"),
        ("v = v.xyzwx", "invalid SIMD swizzle component"),
        ("v.xy[2u] = 1.0f", "swizzle index exceeds"),
        ("u32 __adhd_countX = 1u", "reserved for compiler-generated names"),
    ):
        source.write_text("void Invalid(mut VectorSingle v){ " + assignment + "; }\n", encoding="utf-8")
        result = run_adhd_compiler(compiler, ["--input", source, "--output", root], cwd=root,
                                   expect_ok=False, context=assignment)
        if diagnostic not in result.stdout + result.stderr:
            raise AssertionError(f"missing diagnostic for {assignment}\n{result.stdout}\n{result.stderr}")

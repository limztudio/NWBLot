import pathlib
import re

from .generic_dependencies import run_generic_dependency_cli_tests
from .simd_conversion import run_double_to_half_tests, run_simd_conversion_tests
from .swizzles import run_generated_swizzle_tests
from .toolchain import compile_and_run_cxx, compile_slang_spirv, run_adhd_compiler


def run_numeric_parity_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    out = root / "numeric_parity"
    out.mkdir()
    run_generic_dependency_cli_tests(compiler, out)
    run_simd_conversion_tests(compiler, out)
    run_generated_swizzle_tests(compiler, out)
    run_double_to_half_tests(compiler, out)
    imported = out / "imported_precision.adhd"
    imported.write_text(
        """f32 ImportedResidual(const f32 input){
    return cast<f32>(input * 1.0000000000000002 - input);
}

class ImportedSample{
    public f32 value;
    public ImportedSample(){ this.value = ImportedResidual(1.0f); }
    public ImportedSample(const f32 input){ this.value = ImportedResidual(input); }
}

class ImportedDefault{ public ImportedSample sample; }
class ImportedBox<T>{ public T sample; }
class ImportedGrid<T>{ public Array<Array<Array<T, 3u>, 2u>, 2u> rows; }
class ImportedTagged<T>{
    public T sample;
    public u32 tag;
    public ImportedTagged(const u32 tag){ this.tag = tag; }
}
class ImportedWeighted<T>{
    public T sample;
    public f32 weight = 2.0f;
}
class ImportedExplicit{ public ImportedSample sample(2.0f); }
const ImportedSample s_ImportedSample(4.0f);

class ImportedVertex{ public f32 x = 3.0f; }
f32 ImportedArrayValue(){
    Array<ImportedVertex, 3u> vertices;
    return vertices[2u].x;
}
""",
        encoding="utf-8",
    )
    run_adhd_compiler(
        compiler, ["--input", imported, "--output", out, "--namespace", "NWB::Numeric"],
        cwd=out, expect_ok=True, context="imported constructor precision",
    )
    source = out / "numeric.adhd"
    source.write_text(
        """#include "imported_precision.adhd"

u32 ByteHelper(const u32 bits){
    return cast<u32>(ReverseBits(cast<i8>(bits)));
}

[gpu_kernel(1)]
void ByteMath(mut GpuSpan<u32> data){
    data[0u] = ByteHelper(data[0u]);
}

[gpu_kernel(1)]
void ByteStorage(const GpuSpan<u8x2> src, mut GpuSpan<f32> dst){
    const VectorDouble v = VectorDouble(src[0u]);
    dst[0u] = cast<f32>(v.x + v.y);
}

[gpu_kernel(1)]
void ByteRaw(const GpuRawBuffer src, mut GpuSpan<u32> dst){
    dst[0u] = cast<u32>(src.load<u8>(0u));
}

[gpu_kernel(1)]
void ByteRawWrite(mut GpuRWRawBuffer dst, const u8 val){
    dst.store(0u, val);
    dst.storeUniform(1u, cast<i8>(val));
}

[gpu_kernel(1)]
void ByteUniform(const GpuConstant<u8> src, mut GpuSpan<u32> dst){
    dst[0u] = cast<u32>(src.load());
}
[gpu_kernel(1)]
void ByteWithUbo(const GpuConstant<u32> seed, const GpuSpan<u8> src, mut GpuSpan<u32> dst){
    dst[0u] = cast<u32>(src[0u]) + seed.load();
}
[gpu_kernel(1)]
void ByteWideUniform(const GpuConstant<u16> src, mut GpuSpan<u32> dst){
    dst[0u] = cast<u32>(src.load());
}

[gpu_kernel(1)]
void ByteGeneric<T>(const GpuSpan<T> src, mut GpuSpan<u32> dst){
    dst[0u] = cast<u32>(src[0u]);
}

gpu_instantiate ByteGeneric<u8>;
gpu_instantiate ByteGeneric<u16>;

[gpu_kernel(1)]
void ImportedFields(mut GpuSpan<f32> dst){
    ImportedDefault a;
    ImportedExplicit b;
    dst[0u] = a.sample.value;
    dst[1u] = b.sample.value;
}

[gpu_kernel(1)]
void ImportedGeneric(mut GpuSpan<f32> dst){
    ImportedBox<ImportedSample> box;
    dst[0u] = box.sample.value;
}

[gpu_kernel(1)]
void ImportedTemporaries(mut GpuSpan<f32> dst){
    const auto box = ImportedBox<ImportedSample>();
    ImportedTagged<ImportedSample> tagged(2u);
    dst[0u] = box.sample.value;
    dst[1u] = tagged.sample.value * cast<f32>(tagged.tag);
    dst[2u] = ImportedTagged<ImportedSample>(4u).sample.value;
}

[gpu_kernel(1)]
void ImportedMixed(mut GpuSpan<f32> dst){
    ImportedWeighted<ImportedSample> box;
    dst[0u] = box.sample.value * box.weight;
}

type SampleRow<T> = Array<T, 3u>;
const SampleRow<ImportedSample> s_SampleRow();

[gpu_kernel(1)]
void ImportedArrays(mut GpuSpan<f32> dst){
    SampleRow<ImportedSample> row;
    ImportedBox<ImportedGrid<ImportedSample>> box;
    dst[0u] = row[2u].value;
    dst[1u] = box.sample.rows[1u][1u][2u].value;
    dst[2u] = s_SampleRow[2u].value + Array<ImportedSample, 3u>()[2u].value;
    dst[3u] = ImportedArrayValue();
}

[gpu_kernel(1)]
void ImportedGlobal(mut GpuSpan<f32> dst){
    dst[0u] = s_ImportedSample.value;
}

VectorSingle Fraction(const VectorSingle v, mut VectorSingle whole){
    return ModF(v, whole);
}

VectorDouble CpuHyperbolic(const VectorDouble v){
    return TanH(v);
}

[gpu_kernel(1)]
void Single(const VectorSingle v, mut GpuSpan<f32x4> dst, mut GpuSpan<u32x4> bits){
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
void Double(const VectorDouble v, mut GpuSpan<f64x4> dst){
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

f32 ViaDouble(const f32 value){
    return cast<f32>(Remainder(cast<f64>(value), 2.0));
}

[gpu_kernel(1)]
void HiddenDouble(mut GpuSpan<f32> data){
    data[0u] = ViaDouble(data[0u]);
}

f32 DoubleRoundingError(const f32 lhs, const f32 rhs){
    return cast<f32>(lhs * 1.0000000000000002 - rhs);
}

class RoundedOperand{
    public f32 value = 0.0f;

    public f32 operator-(const RoundedOperand other)const{
        return DoubleRoundingError(this.value, other.value);
    }

    public f32 operator-()const{
        return DoubleRoundingError(this.value, this.value);
    }

    public f32 operator[](const u32 index)const{
        return DoubleRoundingError(this.value, cast<f32>(index));
    }
}

class RoundedCtor{
    public f32 value;

    public RoundedCtor(const f32 input){
        this.value = DoubleRoundingError(input, input);
    }
}

const RoundedCtor s_FirstRounded(1.0f);
const RoundedCtor s_SecondRounded = RoundedCtor(2.0f);

[gpu_kernel(1)]
void HiddenGlobals(mut GpuSpan<f32> data){
    data[0u] = s_FirstRounded.value + s_SecondRounded.value;
}

[gpu_kernel(1)]
void HiddenOperators(mut GpuSpan<f32> data){
    RoundedOperand x;
    x.value = data[0u];
    data[0u] = x - x;
    data[1u] = -x;
    data[2u] = x[1u];
}

[gpu_kernel(1)]
void HiddenConstructor(mut GpuSpan<f32> data){
    RoundedCtor x(data[0u]);
    data[0u] = x.value;
}

[gpu_kernel(1)]
void HiddenTemporary(mut GpuSpan<f32> data){
    const RoundedCtor y = RoundedCtor(data[0u]);
    data[0u] = y.value;
}

f32 FieldError(const f64 input){
    return cast<f32>(input * 1.0000000000000002 - input);
}

class RoundedField{
    public f32 value = FieldError(1.0f);
}

type RoundedAlias = RoundedField;

[gpu_kernel(1)]
void HiddenField(mut GpuSpan<f32> data){
    RoundedAlias x;
    data[0u] = x.value;
}

type HalfLane = f16;
type HalfRegister = VectorHalf;
const HalfLane s_HalfOne = 0.5h + 0.5h;

HalfLane AddBias(const HalfLane value, const f32 bias){
    return cast<f32>(value) + bias;
}

[gpu_kernel(1)]
void HalfRounding(const GpuSpan<f16x4> src, const GpuSpan<f32x4> wide, mut GpuSpan<f16x4> dst){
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
void HalfOutputs(const GpuSpan<f16x3> src, mut GpuSpan<f16x3> dst){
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
void Storage(const GpuSpan<f32x3u> src, mut GpuSpan<u32x3u> bits, mut GpuSpan<f32x3u> dst){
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
void MixedScalars(mut GpuSpan<f32x4> dst, const f32 a, const f16 b, const i32 exponent){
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

u32 Kind(const VectorSingle v){ return 100u + cast<u32>(v.x); }
u32 Kind(const HalfRegister v){ return 200u + cast<u32>(v.x); }
class ChannelReader{
    public u32 pick(const VectorSingle v)const{ return 10u + cast<u32>(v.x); }
    public u32 pick(const VectorHalf v)const{ return 20u + cast<u32>(v.x); }
}
void Update(mut VectorHalf v){ v += VectorHalf(1.0h); }
void Update(mut VectorSingle v){ v += VectorSingle(2.0f); }

[gpu_kernel(1)]
void PrecisionOverloads(mut GpuSpan<u32> dst){
    HalfRegister h = HalfRegister(1.0h);
    VectorSingle s = VectorSingle(1.0f);
    Update(h);
    Update(s);
    ChannelReader r;
    dst[0u] = Kind(h);
    dst[1u] = Kind(s);
    dst[2u] = Kind(VectorHalf(s));
    dst[3u] = Kind(VectorSingle(h));
    dst[4u] = Kind(h + h);
    dst[5u] = r.pick(h.wzyx);
    dst[6u] = r.pick(s);
    dst[7u] = Kind(Abs(-h));
}

Optional<VectorHalf> HalfOption(const VectorHalf v){ return v; }
Expected<VectorHalf> HalfExpected(const VectorHalf v){ return v; }
u32 CheckWrappedHalf(){
    Func<u32(const VectorHalf)> channel = Kind;
    const auto a = HalfOption(VectorHalf(3.0h));
    const auto b = HalfExpected(VectorHalf(4.0h));
    return channel(a.value()) + Kind(b.value());
}

VectorDouble Widen(const VectorSingle v){ return v; }
f32 WideLane(const VectorDouble v){ return cast<f32>(v.x); }

[gpu_kernel(1)]
void PrecisionTransfers(const GpuSpan<f32x4> f, const GpuSpan<f64x4> d, const GpuSpan<f16x4> h, mut GpuSpan<f32> dst){
    const VectorDouble a = VectorDouble(f[0u]);
    const VectorSingle b = VectorSingle(d[0u]);
    const VectorHalf c = VectorHalf(d[0u]);
    const VectorDouble e = VectorDouble(h[0u]);
    const VectorHalf q = VectorHalf(f[0u]);
    const VectorHalf packed = VectorHalf(b.xy, b.zw);
    const VectorHalf joined = VectorHalf(b.xyz, b.w);
    dst[0u] = cast<f32>(a.x);
    dst[1u] = b.y;
    dst[2u] = cast<f32>(c.z);
    dst[3u] = cast<f32>(e.w);
    dst[4u] = VectorSingle(q).x;
    dst[5u] = VectorSingle(packed).x;
    dst[6u] = VectorSingle(joined).x;
    dst[7u] = WideLane(b);
    dst[8u] = cast<f32>(Widen(b).x);
}

[gpu_kernel(1)]
void MixedDouble(mut GpuSpan<f64x4> dst, const f64 x, const f32 y){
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
    for entry in ("Single", "Double", "PrecisionOverloads", "PrecisionTransfers", "HalfOutputs", "HalfRounding", "Storage", "MixedScalars", "MixedDouble", "WideStorage", "HiddenDouble"):
        compile_slang_spirv(compiler, slangi, "compute", entry, emit_directly=True)

    byte_entries = re.findall(r"void (ByteGeneric__\w+)\(", slangi.read_text(encoding="utf-8"))
    if len(byte_entries) != 2:
        raise AssertionError(f"missing specialized byte-buffer kernels {byte_entries}")
    for entry in ("ByteMath", "ByteStorage", "ByteRaw", "ByteRawWrite", "ByteUniform", "ByteWithUbo", "ByteWideUniform", *byte_entries):
        asm_path, _ = compile_slang_spirv(
            compiler, slangi, "compute", entry, target="spirv-asm", out_path=out / f"{entry}.spvasm",
            emit_directly=True, profile="spirv_1_5",
        )
        capabilities = set(re.findall(r"OpCapability (\w+)", asm_path.read_text(encoding="utf-8")))
        byte = entry != "ByteWideUniform" and not entry.startswith("ByteGeneric__u16__")
        if entry in ("ByteUniform", "ByteWithUbo") and "UniformAndStorageBuffer8BitAccess" not in capabilities:
            raise AssertionError(f"{entry} lost the uniform byte requirement")
        if entry == "ByteWideUniform" and "UniformAndStorageBuffer16BitAccess" not in capabilities:
            raise AssertionError(f"{entry} lost the uniform 16-bit requirement")
        storage = bool(capabilities & {"UniformAndStorageBuffer8BitAccess", "StorageBuffer8BitAccess"})
        if ("Int8" in capabilities) != byte or storage != (byte and entry != "ByteMath") or ("Float64" in capabilities) != (entry == "ByteStorage"):
            raise AssertionError(f"{entry} has unexpected numeric capabilities {capabilities}")

    for entry in (
        "HiddenOperators", "HiddenConstructor", "HiddenTemporary", "HiddenGlobals",
        "ImportedFields", "ImportedGlobal", "ImportedGeneric", "ImportedMixed", "ImportedArrays", "ImportedTemporaries",
    ):
        asm_path, _ = compile_slang_spirv(
            compiler, slangi, "compute", entry, target="spirv-asm", out_path=out / f"{entry}.spvasm",
            emit_directly=True, profile="spirv_1_5",
        )
        asm = asm_path.read_text(encoding="utf-8")
        if "OpConstant %double 1.0000000000000002" not in asm or "OpFMul %double" not in asm:
            raise AssertionError(f"{entry} lost the double precision literal or arithmetic")
        if entry == "ImportedArrays" and not re.search(r"OpConstant %float 3\b", asm):
            raise AssertionError("imported array lost its element initializer")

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
            if f"{result} = OpDot %float " not in asm or not re.search(rf"OpBitcast %uint {re.escape(result)}\b", asm):
                raise AssertionError(f"expected a full precision dot product rounded to half: {result}")
        if result not in decorations:
            raise AssertionError(f"missing NoContraction on {result} = {operation} before Vulkan shader creation")

    constructors = out / "constructor_indices.adhd"
    lane_class = """class Lane{
    public u32 value;
    public Lane(){ this.value = GpuIndex(); }
    public Lane(const u32 offset){ this.value = GpuGroupIndex() + offset; }
}
"""
    constructors.write_text(
        lane_class + """
class LocalLane{
    public u32 value;
    public LocalLane(){ this.value = GpuLocalIndex(); }
}

class Slot<T>{ public T lane; }
class LaneGroup<T>{
    public T lane;
    public LaneGroup(){}
}

u32 LocalOffset(){
    Array<Slot<LocalLane>, 2u> slots();
    return slots[1u].lane.value + Slot<LocalLane>().lane.value + LaneGroup<LocalLane>().lane.value;
}

u32 ReadLane(){
    Lane a;
    Lane b(1u);
    const Lane c = Lane(2u);
    return a.value + b.value + c.value + LocalOffset();
}

[gpu_kernel(8)]
void ReadIndices(mut GpuSpan<u32> dst){
    dst[GpuIndex()] = ReadLane();
}
""",
        encoding="utf-8",
    )
    run_adhd_compiler(
        compiler, ["--input", constructors, "--output", out], cwd=out,
        expect_ok=True, context="thread and group indices through overloaded constructors",
    )
    indices_asm, _ = compile_slang_spirv(
        compiler, out / "constructor_indices.adhd.slangi", "compute", "ReadIndices", target="spirv-asm",
        out_path=out / "ReadIndices.spvasm", emit_directly=True, profile="spirv_1_5",
        extra_args=("-warnings-as-errors", "all"),
    )
    indices = indices_asm.read_text(encoding="utf-8")
    for builtin in ("GlobalInvocationId", "LocalInvocationIndex", "LocalInvocationId"):
        if f"BuiltIn {builtin}" not in indices:
            raise AssertionError(f"constructor did not receive {builtin}")

    for field, read in (("u32 value = GpuIndex()", "value"), ("Lane lane(1u)", "lane.value"), ("Lane lane = Lane(1u)", "lane.value")):
        constructors.write_text(
            lane_class + f"class InvalidField{{ public {field}; }}\n"
            f"[gpu_kernel(1)] void Invalid(mut GpuSpan<u32> dst){{ InvalidField x; dst[0u] = x.{read}; }}\n",
            encoding="utf-8",
        )
        result = run_adhd_compiler(
            compiler, ["--input", constructors, "--output", out], cwd=out,
            expect_ok=False, context=f"kernel index in a field initializer {field}",
        )
        if "GPU field initializers cannot use thread/group indices" not in result.stdout + result.stderr:
            raise AssertionError(f"missing index diagnostic for {field}:\n{result.stdout}\n{result.stderr}")

    for element, read in (("Lane", "value"), ("Slot<Lane>", "lane.value")):
        constructors.write_text(
            lane_class + "class Slot<T>{ public T lane; }\n"
            f"const Array<{element}, 2u> s_Lanes();\n"
            f"[gpu_kernel(1)] void Invalid(mut GpuSpan<u32> dst){{ dst[0u] = s_Lanes[1u].{read}; }}\n",
            encoding="utf-8",
        )
        result = run_adhd_compiler(
            compiler, ["--input", constructors, "--output", out], cwd=out,
            expect_ok=False, context=f"thread index in a file-level array of {element}",
        )
        if "GPU global constants cannot use thread/group indices" not in result.stdout + result.stderr:
            raise AssertionError(f"missing global array diagnostic\n{result.stdout}\n{result.stderr}")

    storage = out / "half_storage.adhd"
    storage.write_text(
        "[gpu_kernel(1)] void CopyHalf(const GpuSpan<f16x4> src, mut GpuSpan<f16x4> dst){ dst[0u] = src[0u]; }\n",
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
        "[gpu_kernel(1)] void Narrow<T>(const f32 a, mut GpuSpan<f32> dst){ dst[0u] = cast<f32>(T(a)); }\n"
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
    bool nativeInt8 = false;
    bool byteStorage = false;
    bool byteUniform = false;
    bool shortUniform = false;
    NumericDevice& graphics(){ return *this; }
    NumericDevice& getDevice(){ return *this; }
    bool supportsShaderFloat64()const{ return nativeDouble; }
    bool supportsShaderInt8()const{ return nativeInt8; }
    bool supportsStorageBuffer8BitAccess()const{ return byteStorage; }
    bool supportsUniformAndStorageBuffer8BitAccess()const{ return byteUniform; }
    bool supportsUniformAndStorageBuffer16BitAccess()const{ return shortUniform; }
};

static void CheckNumericSelection(){
    using namespace NWB::Numeric;
    static_assert(ByteMathGpuKernel::s_NeedsInt8 && !ByteMathGpuKernel::s_NeedsStorageBuffer8BitAccess);
    static_assert(ByteStorageGpuKernel::s_NeedsInt8 && ByteStorageGpuKernel::s_NeedsStorageBuffer8BitAccess && ByteStorageGpuKernel::s_NeedsFloat64);
    static_assert(ByteRawGpuKernel::s_NeedsInt8 && ByteRawGpuKernel::s_NeedsStorageBuffer8BitAccess);
    static_assert(ByteRawWriteGpuKernel::s_NeedsInt8 && ByteRawWriteGpuKernel::s_NeedsStorageBuffer8BitAccess);
    static_assert(ByteGenericGpuKernel<u8>::s_NeedsStorageBuffer8BitAccess && !ByteGenericGpuKernel<u16>::s_NeedsStorageBuffer8BitAccess);
    static_assert(ByteUniformGpuKernel::s_NeedsUniformAndStorageBuffer8BitAccess && ByteWithUboGpuKernel::s_NeedsUniformAndStorageBuffer8BitAccess);
    static_assert(ByteWideUniformGpuKernel::s_NeedsUniformAndStorageBuffer16BitAccess);
    for(unsigned mask = 0; mask < 32; ++mask){
        NumericDevice device{bool(mask & 1), bool(mask & 2), bool(mask & 4), bool(mask & 8), bool(mask & 16)};
        const bool needsByteCpu = !device.nativeInt8 || !device.byteStorage;
        assert(AdhdComputeLaunch<ByteUniformGpuKernel>(device).requiresCpu() == (needsByteCpu || !device.byteUniform));
        assert(AdhdComputeLaunch<ByteWithUboGpuKernel>(device).requiresCpu() == (needsByteCpu || !device.byteUniform));
        assert(AdhdComputeLaunch<ByteWideUniformGpuKernel>(device).requiresCpu() == !device.shortUniform);
        assert(AdhdComputeLaunch<ByteMathGpuKernel>(device).requiresCpu() == !device.nativeInt8);
        assert(AdhdComputeLaunch<ByteStorageGpuKernel>(device).requiresCpu() == (needsByteCpu || !device.nativeDouble));
        assert(AdhdComputeLaunch<ByteRawGpuKernel>(device).requiresCpu() == needsByteCpu);
        assert(AdhdComputeLaunch<ByteGenericGpuKernel<u8>>(device).requiresCpu() == needsByteCpu);
        assert(!AdhdComputeLaunch<ByteGenericGpuKernel<u16>>(device).requiresCpu());
    }
    static_assert(BitCast<u32>(Abs(-0.0f)) == 0u);
    static_assert(BitCast<u64>(Abs(-0.0)) == 0ull);
    static_assert(BitCast<u32>(Abs(BitCast<f32>(0xffc12345u))) == 0x7fc12345u);
    static_assert(!SingleGpuKernel::s_NeedsFloat64 && !MixedScalarsGpuKernel::s_NeedsFloat64);
    static_assert(DoubleGpuKernel::s_NeedsFloat64 && MixedDoubleGpuKernel::s_NeedsFloat64);
    static_assert(WideStorageGpuKernel::s_NeedsFloat64 && HiddenDoubleGpuKernel::s_NeedsFloat64);
    static_assert(HiddenOperatorsGpuKernel::s_NeedsFloat64);
    static_assert(HiddenConstructorGpuKernel::s_NeedsFloat64 && HiddenTemporaryGpuKernel::s_NeedsFloat64);
    f32 values[4]{1.0f, 0.0f, 0.0f, 0.0f};
    HiddenOperatorsGpuKernel::RunCpu(1u, Span<f32>(values, 3u));
    for(f32 value : Span<f32>(values, 3u))
        assert(value == 0x1p-52f);
    values[0] = 1.0f;
    HiddenConstructorGpuKernel::RunCpu(1u, Span<f32>(values, 1u));
    assert(values[0] == 0x1p-52f);
    values[0] = 1.0f;
    HiddenTemporaryGpuKernel::RunCpu(1u, Span<f32>(values, 1u));
    assert(values[0] == 0x1p-52f);
    static_assert(HiddenGlobalsGpuKernel::s_NeedsFloat64);
    HiddenGlobalsGpuKernel::RunCpu(1u, Span<f32>(values, 1u));
    assert(values[0] == 3.0f * 0x1p-52f);
    static_assert(ImportedFieldsGpuKernel::s_NeedsFloat64 && ImportedGlobalGpuKernel::s_NeedsFloat64);
    ImportedFieldsGpuKernel::RunCpu(1u, Span<f32>(values, 2u));
    assert(values[0] == 0x1p-52f && values[1] == 0x1p-51f);
    ImportedGlobalGpuKernel::RunCpu(1u, Span<f32>(values, 1u));
    assert(values[0] == 0x1p-50f);
    static_assert(ImportedGenericGpuKernel::s_NeedsFloat64 && ImportedMixedGpuKernel::s_NeedsFloat64);
    ImportedGenericGpuKernel::RunCpu(1u, Span<f32>(values, 1u));
    assert(values[0] == 0x1p-52f);
    ImportedMixedGpuKernel::RunCpu(1u, Span<f32>(values, 1u));
    assert(values[0] == 0x1p-51f);
    static_assert(ImportedTemporariesGpuKernel::s_NeedsFloat64);
    ImportedTemporariesGpuKernel::RunCpu(1u, Span<f32>(values, 3u));
    assert(values[0] == 0x1p-52f && values[1] == 0x1p-51f && values[2] == 0x1p-52f);
    static_assert(ImportedArraysGpuKernel::s_NeedsFloat64);
    ImportedArraysGpuKernel::RunCpu(1u, Span<f32>(values, 4u));
    assert(values[3] == 3.0f);
    assert(values[0] == 0x1p-52f && values[1] == 0x1p-52f && values[2] == 0x1p-51f);
    static_assert(HiddenFieldGpuKernel::s_NeedsFloat64);
    values[0] = 0.0f;
    HiddenFieldGpuKernel::RunCpu(1u, Span<f32>(values, 1u));
    assert(values[0] == 0x1p-52f);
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
    assert(NWB::Numeric::CheckWrappedHalf() == 407u);
    const Float4 singles[]{{2049.0f, 1.0f, 2.0f, 3.0f}};
    const Double4 wides[]{{2049.0, -4.25, 2049.0, 0.0}};
    const Half4 halves[]{Half4::FromFloatVec(VectorReplicate(5.0f))};
    f32 transfers[9]{};
    NWB::Numeric::PrecisionTransfersGpuKernel::RunCpu(1u, Span<const Float4>(singles, 1u), Span<const Double4>(wides, 1u),
        Span<const Half4>(halves, 1u), Span<f32>(transfers, 9u));
    const f32 expectedTransfers[]{2049.0f, -4.25f, 2048.0f, 5.0f, 2048.0f, 2048.0f, 2048.0f, 2049.0f, 2049.0f};
    for(u32 i = 0; i < 9; ++i)
        assert(transfers[i] == expectedTransfers[i]);
    u32 markers[8]{};
    NWB::Numeric::PrecisionOverloadsGpuKernel::RunCpu(1u, Span<u32>(markers, 8u));
    const u32 expectedMarkers[]{202, 103, 203, 102, 204, 22, 13, 202};
    for(u32 i = 0; i < 8; ++i)
        assert(markers[i] == expectedMarkers[i]);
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
    CheckNumericSelection();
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
        [driver, out / "numeric.adhd.cpp", out / "imported_precision.adhd.cpp", out / "half_specialization.adhd.cpp"], out, out / "numeric.exe",
        cwd=out, label="signed SIMD remainders and vector half conversions",
    )

    for call in ("SinCos(x, y, z)", "ModF(y, z)"):
        source.write_text(
            f"void Bad(const VectorHalf x, mut VectorSingle y, mut VectorHalf z){{ {call}; }}\n",
            encoding="utf-8",
        )
        result = run_adhd_compiler(
            compiler, ["--input", source, "--output", out], cwd=out, expect_ok=False, context=call,
        )
        if "require output types to match the input type" not in result.stdout + result.stderr:
            raise AssertionError(f"missing diagnostic for {call}:\n{result.stdout}\n{result.stderr}")

    for call in ("SinCos(x.xy, s.xy, c.xy)", "ModF(x.xy, s.xy)"):
        source.write_text(
            "void Invalid(const VectorHalf x){ VectorHalf s = x; VectorHalf c = x; " + call + "; }\n",
            encoding="utf-8",
        )
        result = run_adhd_compiler(
            compiler, ["--input", source, "--output", out], cwd=out, expect_ok=False, context=call,
        )
        if "cannot pass a SIMD lane or swizzle" not in result.stdout + result.stderr:
            raise AssertionError(f"missing swizzle output diagnostic for {call}:\n{result.stdout}\n{result.stderr}")

    for receiver, scalar, operation, diagnostic in (
        ("mut GpuRWTexture1D", "u32", "atomicMul", "'atomicMul' is only supported on GPU buffer"),
        ("const GpuTexture1D", "u32", "atomicAdd", "atomic operation is not supported on this GPU handle"),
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
            f"{scalar} Shared(const {scalar} x){{\n    {scalar} y = x;\n"
            + "\n".join(lines)
            + "\n    return y;\n}\n"
            + f"[gpu_kernel(1)] void Bad(const {scalar} x, mut GpuSpan<{stored}> dst){{ dst[0u] = {stored}(Shared(x)); }}\n",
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
            f"[gpu_kernel(1)] void Invalid(const f32 x, mut GpuSpan<f64> dst){{ dst[0u] = {expr}; }}\n",
            encoding="utf-8",
        )
        result = run_adhd_compiler(
            compiler, ["--input", source, "--output", out], cwd=out, expect_ok=False, context=expr,
        )
        if expected not in result.stdout + result.stderr:
            raise AssertionError(f"missing diagnostic for {expr}:\n{result.stdout}\n{result.stderr}")

import pathlib
import re


def run_execution_parity_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    from adhd_compiler_cli_tests import compile_and_run_cxx, compile_slang_spirv, run_adhd_compiler

    source = root / "execution.adhd"
    source.write_text(
        """class MockCmd{
    public u32 gx = 0u;
    public void bindKernel(const Name id, const StringView v, const u32 requiredWaveSize){}
    public b8 lastBindSucceeded()const{ return true; }
    public b8 hasCommandRecordingFailed()const{ return false; }
    public void declareKernelResources<B>(const B b){}
    public void setPushConstants<P>(const P p){}
    public void dispatch(const u32 x, const u32 y, const u32 z){ this.gx = x; }
}

[gpu_kernel(64)]
void Fill(mut GpuSpan<u32> dst){ dst[GpuIndex()] = 9u; }

u32 CheckedDispatch(const i32 count, const u64 wide){
    MockCmd cmd;
    GpuSpan<u32> dst(4u, 128u, 0u);
    GpuDispatch(cmd, Fill, count, dst);
    GpuDispatchGroups(cmd, Fill, wide, dst);
    return cmd.gx;
}

void CheckedRunCpu(const u64 count, mut Span<u32> dst){
    GpuRunCpu(Fill, count, dst);
}

u32 ByteIndex(const i64 start, const i32 end, const u32 stride){
    MockCmd cmd;
    GpuSpan<u32> dst(4u, 256u, 0u);
    gpu_for(cmd, u8 i = start; i < end; i += stride){ dst[GpuIndex()] = cast<u32>(i); }
    return cmd.gx;
}

void SignedIndex(mut MockCmd cmd, mut GpuSpan<i32> dst){
    gpu_for(cmd, i32 i = -2000000000; i < 300000000; i += 1100000000){ dst[GpuIndex()] = i; }
}

u32 CheckBounds(const i32 count){
    MockCmd cmd;
    GpuSpan<u32> dst(4u, 128u, 0u);
    gpu_for(cmd, u32 i = 0u; i < count + 0; ++i){ dst[i] = i; }
    gpu_for(cmd, u32 i = 0u; i < -1; ++i){ dst[i] = i; }
    return cmd.gx;
}

u32 Strided(const i32 stride){
    MockCmd cmd;
    GpuSpan<u32> dst(4u, 129u, 0u);
    gpu_for(cmd, u32 i = 0u; i <= 128u; i += stride){ dst[i] = i; }
    return cmd.gx;
}

void Scale<T>(mut MockCmd cmd, mut GpuSpan<T> dst, const T factor){
    gpu_for(cmd, u32 i = 0u; i < dst.size(); ++i){ dst[i] = dst[i] * factor; }
}

void Forward<T>(mut MockCmd cmd, mut GpuSpan<T> dst, const T factor){
    Scale(cmd, dst, factor);
}

class Scaler<T>{
    public void apply(mut MockCmd cmd, mut GpuSpan<T> dst, const T factor){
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

GpuSpan<T> ViewFrom<T>(const GpuSpan<T> src, const u32 start){
    return src.subspan(start);
}

u32 NextViewIndex(mut u32 i){
    ++i;
    return i;
}

class MappedViewEntry{
    public GpuSpan<u32> values;
}

[gpu_kernel(1)]
void MappedViews(const GpuSpan<MappedViewEntry> src, mut GpuSpan<u32> dst){
    const auto tail = src.subspan(1u, 2u);
    const GpuSpan<MappedViewEntry> byByte(src, 2u, 12u);
    dst[0u] = u32(tail.byteSize());
    if(byByte.valid())
        dst[1u] = byByte[0u].values[0u];
}

[gpu_kernel(1)]
void PointerViews(const Ptr<u32> src, mut Ptr<u32> dst){
    const Ptr<u32> copied(src);
    const auto fromExpr = Ptr<u32>(copied);
    dst.store(fromExpr.load(1u));
    dst.store(1u, copied.offset(1u).load(1u));
    dst[2u] = copied.byteOffset(12u).load();
}

void RunPointers(const Ptr<u32> src, mut Ptr<u32> dst){
    GpuRunCpu(PointerViews, 1u, src, dst);
}

void RunCpuPointers(const GpuCpuPtr<u32> src, mut GpuCpuPtr<u32> dst){
    GpuRunCpu(PointerViews, 1u, src, dst);
}

[gpu_kernel(1)]
void WidePointerViews(const Ptr<u32> src, mut Ptr<u32> dst){
    dst.store(4294967297ull, src.load(4294967298ull));
    if(src.offset(4294967300ull).valid() && dst.offset(4294967299ull).valid())
        dst[4294967299ull] = src[4294967300ull];
    dst.atomicAdd(4294967301ull, 1u);
    const u64 overflow = 0x4000000000000000ull;
    dst.store(overflow, 99u);
    dst.atomicAdd(overflow, 1u);
    dst.store(1u, dst.load(1u) + src.load(overflow) + src.offset(overflow).load());
}

class PointerEntry{
    public Ptr<u32> data;
}

[gpu_kernel(1)]
void PointerAddresses(const u64 address, const Ptr<PointerEntry> entries, mut GpuSpan<u32> dst){
    const Ptr<u32> direct(address);
    const Ptr<u32> nested = entries.load(1u).data;
    dst[0u] = direct.load(1u);
    dst[1u] = nested.load(2u);
    dst[2u] = 0u;
    if(direct.valid() && nested.valid() && direct.raw() == address && nested.address == address)
        dst[2u] = 1u;
    if(direct.byteOffset(0xffffffffffffffffull).valid() || direct.offset(0x4000000000000000ull).valid())
        dst[2u] = 2u;
}

[gpu_kernel(1)]
void RawDimensions(const GpuRawBuffer src, mut GpuRWRawBuffer dst){
    dst.storeU32(0u, src.sizeBytes());
    dst.storeU32(4u, dst.sizeBytes());
    dst.storeU32(8u, src.loadU32x3(4u).z);
    dst.storeU32(12u, src.loadU32(12u));
    dst.storeU32(16u, src.loadU32x2(8u).y);
    dst.storeU32(20u, src.loadU32x4(0u).w);
}

class SlotData{
    public u32 value = 0u;
}

[gpu_kernel(1)]
void SlotHandles(mut GpuSpan<u32> dst, const u64 slot){
    const GpuRawBuffer raw(slot);
    const GpuRawBuffer rawCopy(raw);
    const auto rw = GpuRWRawBuffer(slot);
    const GpuTexture2D<f32x4> texture(slot);
    const auto textureCopy = GpuTexture2D<f32x4>(texture);
    const auto image = GpuRWTexture2D<f32x4>(slot);
    const GpuConstant<SlotData> constants(slot);
    const auto state = GpuSampler(slot);
    const GpuSamplerComparison comparison(slot);
    const auto scene = GpuAccelStruct(slot);
    u32 mask = 0u;
    if(rawCopy.valid()) mask |= 1u;
    if(rw.valid()) mask |= 2u;
    if(textureCopy.valid()) mask |= 4u;
    if(image.valid()) mask |= 8u;
    if(constants.valid()) mask |= 16u;
    if(state.valid()) mask |= 32u;
    if(comparison.valid()) mask |= 64u;
    if(scene.valid()) mask |= 128u;
    dst[0u] = mask;
}

[gpu_kernel(1)]
void SlotEffects(mut GpuSpan<u32> dst){
    u32 index = 0u;
    const GpuBuffer<u32> buffer(NextViewIndex(index));
    const auto view = GpuSpan<u32>(2u, NextViewIndex(index), 0u);
    const GpuRawBuffer raw(NextViewIndex(index));
    dst[0u] = index;
    dst[1u] = view.size();
    if(buffer.valid() && raw.valid())
        dst[1u] += 1u;
}

[gpu_kernel(1)]
void SlotViews(mut GpuSpan<u32> dst, const u64 slot, const i64 count, const i64 offset){
    const GpuBuffer<u32> buffer(slot);
    const auto copy = GpuBuffer<u32>(buffer);
    const GpuBuffer<u32> another(copy);
    if(another.valid())
        dst[4u] = another[0u];
    else
        dst[4u] = 0u;
    const GpuSpan<u32> direct(slot, count, offset);
    const auto expression = GpuSpan<u32>(slot, count, offset);
    dst[0u] = direct.size();
    dst[1u] = expression.size();
    if(direct.valid() && expression.valid())
        dst[2u] = 1u;
    else
        dst[2u] = 0u;
    if(!direct.empty())
        dst[3u] = direct[0u];
}

[gpu_kernel(1)]
void WideViews(const GpuSpan<u32> src, mut GpuSpan<u32> dst, const u64 first, const i64 length){
    const GpuSpan<u32> part(src, length, first);
    const auto tail = src.subspan(first, length);
    dst[0u] = part.size();
    dst[1u] = tail.size();
}

[gpu_kernel(1)]
void TestViews(const GpuSpan<u32> src, const GpuBuffer<u32> buf, mut GpuSpan<u32> dst){
    const GpuSpan<u32> sourceCopy(src);
    const GpuSpan<u32> part(sourceCopy, 3u, 4u);
    const GpuSpan<u32> tail = GpuSpan<u32>(part, 2u, 4u);
    const GpuSpan<u32> fromBuf(buf, 3u, 4u);
    const GpuSpan<u32> fromBuffer = GpuSpan<u32>(buf, 3u, 4u);
    const auto nested = part.subspan(1u, 2u);
    const auto s = buf.subspan(1u, 2u);
    const auto remainder = src.subspan(2u);
    GpuSpan<u32> write = dst.subspan(2u, 3u);
    dst[0u] = part[0u] + fromBuf[0u];
    dst[1u] = tail[0u] + fromBuffer[1u];
    if(nested.byteSize() == 8ull)
        write[0u] = nested[1u];
    write[1u] = s[1u];
    write[2u] = remainder[0u] + remainder.size();
    u32 i = 0u;
    const auto cropped = buf.subspan(NextViewIndex(i), 8u);
    dst[5u] = cropped.size() + i;
    const auto returnedView = ViewFrom(src, 2u);
    dst[6u] = returnedView[1u] + returnedView.size();
    dst[7u] = buf.subspan(5u, 1u).size();
    dst[8u] = src.subspan(0xffffffffu).size();
}

T FirstElement<T>(const GpuSpan<T> src){
    return src[0u];
}

T FirstBufferElement<T>(const GpuBuffer<T> src){
    return src[0u];
}

T SummedMagnitude<T>(const GpuSpan<T> src){
    return Abs(src[0u]) + Abs(src[1u]);
}

T ScaledMagnitude<T, const u32 N>(const T value){
    return Abs(value) * T(N);
}

class NumericTransform<T>{
    public T factor;

    public T scaled(const T value)const{
        return this.factor * value;
    }

    public T squared(const T value)const{
        return value * value;
    }

    public T magnitude(const T value)const{
        return Abs(value);
    }
}

class NumericLength<T>{
    public f32 lengthOf(const T value)const{
        return Length(value.xyz);
    }
}

class NumericReader{
    public T magnitude<T>(const GpuSpan<T> src)const{
        return Abs(src[0u]);
    }
}

class NumericScale{
    public f32 lengthOf<T>(const T value)const{
        return Length(value.xyz);
    }

    public T apply<T, const u32 N>(const T value)const{
        return Abs(value) * T(N);
    }
}

[gpu_kernel(1)]
void NumericViews(const GpuSpan<f32> src, mut GpuSpan<f32> dst, mut GpuBuffer<f32> buffer){
    NumericTransform<f32> transform;
    NumericScale scale;
    dst[0u] = SummedMagnitude(src);
    dst[1u] = FirstElement(dst);
    dst[2u] = FirstBufferElement(buffer);
    dst[3u] = transform.squared(src[0u]);
    dst[4u] = transform.magnitude(src[1u]);
    dst[5u] = scale.apply<f32, 3u>(src[1u]);
    dst[6u] = ScaledMagnitude<f32, 2u>(src[0u]);
    dst[7u] = ScaledMagnitude<f32, 4u>(src[1u]);
    const VectorSingle sampleVector = VectorSingle(3.0f, 4.0f, 0.0f, 12.0f);
    dst[8u] = NumericLength<VectorSingle>().lengthOf(sampleVector);
    dst[9u] = scale.lengthOf(sampleVector);
    dst[10u] = NumericReader().magnitude(src);
    transform.factor = -2.0f;
    dst[11u] = transform.scaled(src[1u]);
}

T NumericAbs<T>(const T value){
    return Abs(value);
}

void NumericOut<T>(const T value, out T result){
    result = Abs(value);
}

T NumericRound<T>(const T value){
    return Round(NumericAbs(value));
}

T NumericStep<T>(const T value){
    const T increment = T(1.0h);
    return Fma(value, increment, increment) - value;
}

T NumericUnit<T>(const T value){
    return Normalize(value);
}

[gpu_kernel(1)]
void NumericTemplate<T>(const GpuSpan<T> src, mut GpuSpan<T> dst){
    dst[GpuIndex()] = NumericRound(src[GpuIndex()]);
}

gpu_instantiate NumericTemplate<f32>;

enum<u32> DispatchMode{
    First = cast<u8>(257u),
    Second = 257u,
    AliasFirst = 1u,
}

[gpu_kernel(1)]
void EnumProfile<const DispatchMode Profile>(mut GpuSpan<u32> results){
    results[0u] = cast<u32>(Profile == DispatchMode::First);
    results[1u] = cast<u32>(DispatchMode::Second != Profile);
    results[2u] = cast<u32>(Profile == DispatchMode::AliasFirst);
    results[3u] = cast<u32>(Profile >= Profile);
    results[4u] = cast<u32>(Profile < Profile);
}

gpu_instantiate EnumProfile<DispatchMode::First>;
gpu_instantiate EnumProfile<DispatchMode::Second>;
gpu_instantiate EnumProfile<cast<DispatchMode>(2u)>;

[gpu_kernel(1)]
void NumericSpecial<const i32 Delta, const i64 Base, const u64 Mask, const u32 Count>(mut GpuSpan<u32> outValues){
    outValues[0u] = cast<u32>(10 + Delta);
    outValues[1u] = cast<u32>(Base >> 32u);
    outValues[2u] = cast<u32>(Mask >> 32u);
    outValues[3u] = cast<u32>((~Count) >> 31u);
}

gpu_instantiate NumericSpecial<-7, -4294967296ll, 0xffffffffffffffffull, 1u>;
gpu_instantiate NumericSpecial<cast<i8>(263u), -9223372036854775807ll - 1ll, (0xffffffffffffffffull >> 63u), ((~0u) >> 31u)>;

[cpp_name("::Limit<::u8>::s_Max")] extern const u8 s_ExternalMaximum;
const usize s_CounterCapacity = s_ExternalMaximum + 1u;
const usize s_CounterCount = 100u / size_of<u32>();

class CounterCapacity<const usize N>{
    public usize size()const{ return N; }
}

usize HostCounterCapacity(){
    CounterCapacity<s_CounterCapacity> counters;
    return counters.size();
}

u32 FoldArgument<const u32 N, const b8 Positive>(){
    return N * cast<u32>(Positive);
}

[gpu_kernel(1)]
void Folded<const i32 SignBit, const u32 Wrapped, const b8 High, const b8 Low, const u32 Rounded>(mut GpuSpan<u32> dst){
    dst[0u] = cast<u32>(SignBit);
    dst[1u] = Wrapped;
    dst[2u] = cast<u32>(High);
    dst[3u] = cast<u32>(Low);
    dst[4u] = CountSetBits(4294967296);
    dst[5u] = CountTrailingZeros(0x100000000);
    dst[6u] = cast<u32>(0xffffffffffffffff >> 63u);
    dst[7u] = cast<u32>(4294967296u >> 32u);
    dst[8u] = CountTrailingZeros(0ul);
    dst[9u] = CountTrailingZeros(0L);
    dst[10u] = CountTrailingZeros(1L << 33u);
    dst[11u] = 'A';
    dst[12u] = '\\n';
    dst[13u] = '\\xFF';
    dst[14u] = 010u;
    dst[15u] = 08;
    dst[16u] = FoldArgument<(u8(Wrapped + 258u)), High>();
    dst[17u] = FoldArgument<Rounded, High>();
}

gpu_instantiate Folded<
    ((1 << 31ull) >> 31ull), (0xffffffff + u8(258u)),
    ((0xffffffffffffffffull > 0ull) && (0xffffffffu > -1ll) && (2048.0h + 1.0h == 2048.0h)),
    ((-1 < 1u) || (!true && b8(1 / 0))),
    (u32((16777216.0f + 1.0f) - 16777216.0f) + cast<u32>(f32(7.75)) + s_CounterCount + align_of<u16>())
>;

[gpu_kernel(1)]
void NumericKernel(const GpuSpan<f16x4> src, mut GpuSpan<f16x4> dst, mut GpuSpan<f32> scalar){
    const VectorHalf v = VectorHalf(src[GpuIndex()]);
    dst[0u] = f16x4(NumericStep(v));
    dst[1u] = f16x4(NumericRound<VectorHalf>(v));
    dst[2u] = f16x4(NumericUnit(VectorHalf(0.0h, 1.0h, 0.0h, 0.0h)));
    f32 magnitude = 0.0f;
    NumericOut<f32>(-2.5f, magnitude);
    scalar[GpuIndex()] = magnitude + NumericRound(-2.25f);
}

f16x3 Rounded(const f16x3 src){
    const VectorHalf x = VectorHalf(src, 0.0h);
    const VectorHalf y = (x + VectorHalf(1.0h)) - x;
    return f16x3(y.xyz);
}

f16x3 Fused(const f16x3 src){
    const VectorHalf x = VectorHalf(src, 0.0h);
    const VectorHalf y = Fma(x, VectorHalf(1.0h), VectorHalf(1.0h)) - x;
    return f16x3(y.xyz);
}

f32 DotDifference(const f16x3 src){
    const VectorHalf x = VectorHalf(src, 0.0h);
    return cast<f32>(Dot(x.xy, VectorHalf(1.0h).xy)) - cast<f32>(x.x);
}

[gpu_kernel(1)]
void FusedKernel(const GpuSpan<f16x3> src, mut GpuSpan<f16x3> dst, mut GpuSpan<f32> differences){
    dst[GpuIndex()] = Fused(src[GpuIndex()]);
    differences[GpuIndex()] = DotDifference(src[GpuIndex()]);
}

[gpu_kernel(8)]
void RoundedKernel(const GpuSpan<f16x3> src, mut GpuSpan<f16x3> dst){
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
    for entry in ("GpuFor_ByteIndex_0", "GpuFor_SignedIndex_0", "NumericKernel", "NumericViews", "TestViews", "WideViews", "MappedViews", "SlotViews", "SlotEffects", "SlotHandles", "PointerViews", "WidePointerViews", "PointerAddresses", "RawDimensions"):
        compile_slang_spirv(compiler, slangi, "compute", entry, emit_directly=True)
    raw_asm, _ = compile_slang_spirv(
        compiler, slangi, "compute", "RawDimensions", target="spirv-asm", out_path=root / "raw.spvasm",
        emit_directly=True, extra_args=("-O3",), validate=False,
    )
    dimensions = raw_asm.read_text(encoding="utf-8").count("OpArrayLength")
    if not 0 < dimensions <= 4:
        raise AssertionError(f"expected shared raw buffer dimension checks, found {dimensions}")
    pointer_asm, _ = compile_slang_spirv(
        compiler, slangi, "compute", "WidePointerViews", target="spirv-asm", out_path=root / "pointer.spvasm",
        emit_directly=True, validate=False,
    )
    constants = pointer_asm.read_text(encoding="utf-8")
    for index in range(1, 6):
        if str((1 << 32) + index) not in constants:
            raise AssertionError(f"pointer index {(1 << 32) + index} was truncated")
    enum_shader = slangi.read_text(encoding="utf-8")
    enum_header = (root / "execution.adhd.h").read_text(encoding="utf-8")
    for backend, generated in (("Slang", enum_shader), ("C++", enum_header)):
        if re.search(r"(DispatchMode::\w+)\s*(?:==|!=|<=|>=|<|>)\s*\1\b", generated):
            raise AssertionError(f"{backend} retained a specialized enum self-comparison")
    enum_entries = re.findall(r"void (EnumProfile__\w+)\(", enum_shader)
    if len(enum_entries) != 3:
        raise AssertionError(f"unexpected enum kernel specializations {enum_entries}")
    for entry in enum_entries:
        compile_slang_spirv(compiler, slangi, "compute", entry, emit_directly=True)
    folded = re.findall(r"void (Folded__\w+)\(", enum_shader)
    if len(folded) != 1:
        raise AssertionError(f"unexpected folded kernel specializations {folded}")
    folded_asm, _ = compile_slang_spirv(
        compiler, slangi, "compute", folded[0], target="spirv-asm", out_path=root / "folded.spvasm",
        emit_directly=True, extra_args=("-warnings-as-errors", "all"),
    )
    if "4294967296" not in folded_asm.read_text(encoding="utf-8"):
        raise AssertionError("64-bit integer literal lost its high bit")
    wide_entries = re.findall(r"void (NumericSpecial__\w+)\(", enum_shader)
    if len(wide_entries) != 2:
        raise AssertionError(f"unexpected signed and unsigned kernel specializations {wide_entries}")
    for entry in wide_entries:
        compile_slang_spirv(compiler, slangi, "compute", entry, emit_directly=True)
    numeric_entries = re.findall(r"void (NumericTemplate__f32__\w+)\(", slangi.read_text(encoding="utf-8"))
    if len(numeric_entries) != 1:
        raise AssertionError(f"unexpected numeric kernel specializations {numeric_entries}")
    compile_slang_spirv(compiler, slangi, "compute", numeric_entries[0], emit_directly=True)
    entries = re.findall(r"void (GpuFor_Scale\w+__\w+)\(", slangi.read_text(encoding="utf-8"))
    if len(entries) != 3 or len(set(entries)) != 3:
        raise AssertionError(f"unexpected gpu_for specializations {entries}")
    for entry in entries:
        compile_slang_spirv(compiler, slangi, "compute", entry, emit_directly=True)
    layout = root / "offset_layout.adhd"
    layout.write_text(
        'class OffsetLayout<const u32 N>{ public Array<u32, N> values; }\n'
        'const u32 s_OffsetWidth = 2u;\n',
        encoding="utf-8",
    )
    run_adhd_compiler(compiler, ["--input", layout, "-o", root, "--namespace", "NWB::Execution"],
                      cwd=root, expect_ok=True, context="imported shader template layout")
    mixed = root / "mixed.adhd"
    mixed.write_text(
        'u32 SharedOffset(const u32 i){ return i + 1u; }\n'
        'u32 ShaderOffset(){ return SharedOffset(GpuIndex()); }\n',
        encoding="utf-8",
    )
    run_adhd_compiler(compiler, ["--input", mixed, "-I", root, "-o", root, "--namespace", "NWB::Execution"],
                      cwd=root, expect_ok=True, context="mixed CPU and GPU helpers")
    bridge = root / "bridge.adhd"
    bridge.write_text(
        '#include "offset_layout.adhd"\n'
        'u32 ShaderOnlyTemplate(){ OffsetLayout<s_OffsetWidth> data; data.values[0u] = 0u; return GpuIndex() + data.values[0u]; }\n'
        '#include "mixed.adhd"\n'
        'const u32 s_OffsetBias = 0u;\n'
        'u32 ShaderForward(){ return ShaderOffset() + s_OffsetBias; }\n',
        encoding="utf-8",
    )
    run_adhd_compiler(compiler, ["--input", bridge, "-I", root, "-o", root, "--namespace", "NWB::Execution"],
                      cwd=root, expect_ok=True, context="transitive shader import")
    imported = root / "imported.adhd"
    imported.write_text(
        '#include "execution.adhd"\n'
        '#include "bridge.adhd"\n'
        'u32 HostOffset(const u32 i){ return SharedOffset(i); }\n'
        'void TestImport(mut MockCmd cmd, mut GpuSpan<i32> dst){ Forward<i32>(cmd, dst, 2); }\n',
        encoding="utf-8",
    )
    shader_list = root / "imported.list"
    run_adhd_compiler(compiler, ["--input", imported, "-I", root, "--emit-shader-list", shader_list],
                      cwd=root, expect_ok=True, context="imported gpu_for template discovery")
    if shader_list.read_text(encoding="utf-8").strip() != imported.resolve().as_posix():
        raise AssertionError("missed shader specialization in importing file")
    with imported.open("a", encoding="utf-8") as stream:
        stream.write('[gpu_kernel(1)] void ImportedNumeric(mut GpuSpan<f32> dst){ dst[GpuIndex()] = NumericRound(-2.25f) + cast<f32>(ShaderForward()); }\n')
    run_adhd_compiler(compiler, ["--input", imported, "-I", root, "-o", root, "--namespace", "NWB::Execution"],
                      cwd=root, expect_ok=True, context="imported gpu_for template")
    imported_header = (root / "imported.adhd.h").read_text(encoding="utf-8")
    if re.search(r"\bShader(?:Forward|Offset)\(", imported_header):
        raise AssertionError("GPU-only helper leaked into native code through a mixed import")
    imported_slang = root / "imported.adhd.slangi"
    compile_slang_spirv(compiler, imported_slang, "compute", "ImportedNumeric", emit_directly=True)
    imported_entries = re.findall(r"void (GpuFor_Scale_\w+__i32__\w+)\(", imported_slang.read_text(encoding="utf-8"))
    if len(imported_entries) != 1:
        raise AssertionError(f"unexpected imported gpu_for specializations {imported_entries}")
    compile_slang_spirv(compiler, imported_slang, "compute", imported_entries[0], emit_directly=True)
    view_source = root / "views.adhd"
    for code, diagnostic in (
        ("dst[0u] = src.subspan(1u, 2u)[0u];", ""),
        ("GpuSpan<u32> read(src, 2u, 4u); read[0u] = 1u;", "cannot mutate 'const' variable"),
        ("auto read = src.subspan(0u, 1u); read[0u] = 1u;", "cannot mutate 'const' variable"),
        ("GpuSpan<f32> read(src, 2u, 4u);", "must preserve the source element type"),
        ("const auto read = src.subspan(-1, 4u);", "GPU view offsets and lengths"),
        ("GpuSpan<u32> read(1u);", "slot-based GpuSpan requires"),
        ("GpuBuffer<u32> read(4294967297ull);", "GPU view offsets and lengths"),
        ("GpuBuffer<u32> read(src); read[0u] = 2u;", "cannot mutate 'const' variable"),
        ("auto read = GpuBuffer<u32>(src); read[0u] = 2u;", "cannot mutate 'const' variable"),
        ("GpuBuffer<f32> read(src);", "must preserve the source element type"),
        ("GpuBuffer<u32> read(src.subspan(1u, 2u));", "GPU resource requires a slot"),
        ("GpuRawBuffer read(4294967297ull);", "GPU slot indices"),
        ("const auto read = GpuTexture2D<f32x4>(-1);", "GPU slot indices"),
        ("GpuSampler state(4294967297ull);", "GPU slot indices"),
        ("GpuRawBuffer read(src);", "GPU resource requires a slot"),
        ("Ptr<u32> read(src);", "Ptr requires an address"),
        ("Ptr<u32> read(1.0f);", "Ptr requires an integer address"),
        ("Ptr<u32> read(4294967297ull);", ""),
        ("Ptr<u32> a(1ull); Ptr<f32> b(a);", "must preserve the source element type"),
        ("GpuSpan<u32> read(1u, 2u, 3u, 4u);", "slot-based GpuSpan requires"),
        ("GpuSpan<u32> read(1u, -1);", "GPU view offsets and lengths"),
        ("const auto read = GpuSpan<u32>(4294967297ull, 1u);", "GPU view offsets and lengths"),
        ("GpuSpan<u32> read(1u, 2u, 4294967297ull);", "GPU view offsets and lengths"),
        ("const auto read = src.subspan(0u, 4294967297ull);", "GPU view offsets and lengths"),
        ("GpuSpan<u32> read(src, 2u, 1.0f);", "GPU view offsets and lengths"),
        ("WriteFirst(src.subspan(0u, 1u));", "cannot pass a read-only GPU view"),
        ("WriteFirst(dst.subspan(0u, 1u));", "bind the GPU subspan to a mutable variable"),
        ("dst.subspan(0u, 1u)[0u] = 2u;", "bind the GPU subspan to a mutable variable"),
        ("GpuSpan<u32> v(dst, 2u); v = src.subspan(0u, 2u);", "cannot assign read-only GPU"),
    ):
        view_source.write_text(
            'void WriteFirst<T>(mut GpuSpan<T> values){values[0u] = T(1u);}'
            '[gpu_kernel(1)] void Views(const GpuBuffer<u32> src, mut GpuBuffer<u32> dst){' + code + '}',
            encoding="utf-8",
        )
        result = run_adhd_compiler(compiler, ["--input", view_source, "-I", root, "-o", root],
                                   cwd=root, expect_ok=not diagnostic, context=code)
        if not diagnostic:
            view_slang = root / "views.adhd.slangi"
            compile_slang_spirv(compiler, view_slang, "compute", "Views", emit_directly=True)
            assembly, _ = compile_slang_spirv(
                compiler, view_slang, "compute", "Views", target="spirv-asm", out_path=root / "views.spvasm",
                emit_directly=True, validate=False,
            )
            if re.search(r"OpCapability\s+Int64\b", assembly.read_text(encoding="utf-8")):
                raise AssertionError("32-bit GPU views unexpectedly enabled Int64")
        elif diagnostic not in result.stdout + result.stderr:
            raise AssertionError(f"missing {diagnostic} for {code}: {result.stderr}")
    duplicate = root / "duplicate_profile.adhd"
    duplicate.write_text(source.read_text(encoding="utf-8") + "\ngpu_instantiate EnumProfile<DispatchMode::AliasFirst>;\n",
                         encoding="utf-8")
    result = run_adhd_compiler(compiler, ["--input", duplicate, "-o", root], cwd=root,
                               expect_ok=False, context="duplicate narrowed enum specialization")
    if "duplicate 'gpu_instantiate'" not in result.stdout + result.stderr:
        raise AssertionError(f"missed duplicate enum specialization after narrowing\n{result.stdout}\n{result.stderr}")
    bounds = root / "bounds.adhd"
    for scalar, argument in (
        ("u8", "257u"), ("i16", "-32769"), ("u32", "-1"), ("i32", "0xffffffffu"),
        ("i64", "0xffffffffffffffffull"), ("u64", "-1ll"),
    ):
        bounds.write_text(
            f"[gpu_kernel(1)] void Bounds<const {scalar} N>(mut GpuSpan<u32> dst){{dst[0u] = cast<u32>(N);}}"
            f"gpu_instantiate Bounds<{argument}>;", encoding="utf-8",
        )
        result = run_adhd_compiler(compiler, ["--input", bounds, "-o", root], cwd=root,
                                   expect_ok=False, context=f"out-of-range {scalar} template argument {argument}")
        if "integer template argument does not fit" not in result.stdout + result.stderr:
            raise AssertionError(f"missed invalid {scalar} template argument {argument}\n{result.stdout}\n{result.stderr}")
    for scalar, expr, diagnostic in (
        ("u32", "(1u << 32ull)", "must evaluate to compile-time"),
        ("u32", "(cast<u8>(1u) >> 32u)", "must evaluate to compile-time"),
        ("u32", "(1u == 1u)", "cannot pass boolean constant"),
        ("b8", "1u", "expected boolean constant"),
        ("b8", "(true || missing)", "expected constant value argument"),
        ("b8", "(true || b8(missing))", "expected constant value argument"),
        ("u32", "(u32(-1.5f))", "must evaluate to compile-time"),
        ("i32", "(cast<i32>(2147483648.0f))", "must evaluate to compile-time"),
        ("u64", "(u64(18446744073709551616.0))", "must evaluate to compile-time"),
    ):
        bounds.write_text(
            f"[gpu_kernel(1)] void Check<const {scalar} N>(){{}}gpu_instantiate Check<{expr}>;",
            encoding="utf-8",
        )
        result = run_adhd_compiler(compiler, ["--input", bounds, "-o", root], cwd=root,
                                   expect_ok=False, context=f"invalid template expression {expr}")
        if diagnostic not in result.stdout + result.stderr:
            raise AssertionError(f"expected {diagnostic} for {expr}\n{result.stdout}\n{result.stderr}")
    for scalar, expr in (("u32", "u32(-1.5f)"), ("u32", "1u / (N - 1u)"), ("b8", "b8(1u / 0u)")):
        bounds.write_text(
            f"u32 Argument<const {scalar} X>(){{return cast<u32>(X);}}"
            "[gpu_kernel(1)] void Check<const u32 N>(mut GpuSpan<u32> dst){"
            f"dst[0u] = Argument<({expr})>();"
            "}gpu_instantiate Check<1u>;", encoding="utf-8",
        )
        result = run_adhd_compiler(compiler, ["--input", bounds, "-o", root], cwd=root,
                                   expect_ok=False, context=f"invalid helper argument {expr}")
        if "must evaluate to compile-time" not in result.stdout + result.stderr:
            raise AssertionError(f"invalid helper argument {expr} reached code generation\n{result.stdout}\n{result.stderr}")
    overflow = root / "overflow.adhd"
    for code, diagnostic in (
        ("gpu_for(cmd, u32 i = 0u; i <= 4294967295u; ++i){}", "iteration count exceeds 32 bits"),
        ("gpu_for(cmd, u64 i = 0ull; i < 0xffffffffffffffffull; ++i){}", "iteration count exceeds 32 bits"),
        ("gpu_for(cmd, u8 i = 250u; i < 260u; ++i){}", "last index does not fit"),
        ("gpu_for(cmd, i8 i = 127; i <= 128; ++i){}", "last index does not fit"),
        ("gpu_for(cmd, u32 i = 4294967297ull; i < 5u; ++i){}", "start does not fit"),
        ("gpu_for(cmd, u8 i = 0u; i < 5u; i += 256u){}", "stride does not fit"),
        ("GpuDispatch(cmd, Fill, -1, dst);", "GPU launch count"),
        ("GpuDispatch(cmd, Fill, cast<i32>(cast<i8>(255u)), dst);", "GPU launch count"),
        ("GpuRunCpu(Fill, cast<i64>(cast<i16>(65535u)), host);", "GPU launch count"),
        ("GpuDispatchGroups(cmd, Fill, 4294967297ull, dst);", "GPU launch count"),
        ("GpuDispatchAuto(cmd, Fill, -1, host);", "GPU launch count"),
        ("GpuRunCpu(Fill, 4294967297ull, host);", "GPU launch count"),
        ("GpuRunCpuParallel(Fill, -1, host);", "GPU launch count"),
        ("MockCmd x = NumericStep(cmd);", "unconstrained template operator"),
    ):
        overflow.write_text(
            '#include "execution.adhd"\n'
            'void Overflow(mut MockCmd cmd, mut GpuSpan<u32> dst, mut Span<u32> host){\n'
            f'    {code}\n}}\n',
            encoding="utf-8",
        )
        rejected = run_adhd_compiler(compiler, ["--input", overflow, "-I", root, "-o", root],
                                     cwd=root, expect_ok=False, context=code)
        if diagnostic not in rejected.stdout + rejected.stderr:
            raise AssertionError(f"missing {diagnostic} for {code}: {rejected.stderr}")
    driver = root / "driver.cpp"
    driver.write_text(
        """#include "imported.adhd.h"
#include <cassert>
using namespace NWB::Execution;
int main(){
    assert(HostOffset(7u) == 8u);
    u32 profileChecks[5]{};
    EnumProfileGpuKernel<DispatchMode::First>::RunCpu(1u, Span<u32>(profileChecks, 5u));
    assert(profileChecks[0] && profileChecks[1] && profileChecks[2] && profileChecks[3] && !profileChecks[4]);
    EnumProfileGpuKernel<DispatchMode::Second>::RunCpu(1u, Span<u32>(profileChecks, 5u));
    assert(!profileChecks[0] && !profileChecks[1] && !profileChecks[2] && profileChecks[3] && !profileChecks[4]);
    EnumProfileGpuKernel<static_cast<DispatchMode::Enum>(2u)>::RunCpu(1u, Span<u32>(profileChecks, 5u));
    assert(!profileChecks[0] && profileChecks[1] && !profileChecks[2] && profileChecks[3] && !profileChecks[4]);
    u32 constants[4]{};
    NumericSpecialGpuKernel<-7, -4294967296ll, 0xffffffffffffffffull, 1u>::RunCpu(1u, Span<u32>(constants, 4u));
    assert(constants[0] == 3u && constants[1] == 0xffffffffu && constants[2] == 0xffffffffu && constants[3] == 1u);
    NumericSpecialGpuKernel<7, -9223372036854775807ll - 1ll, 1ull, 1u>::RunCpu(1u, Span<u32>(constants, 4u));
    assert(constants[0] == 17u && constants[1] == 0x80000000u && constants[2] == 0u && constants[3] == 1u);
    assert(HostCounterCapacity() == 256u);
    u32 folded[18]{};
    FoldedGpuKernel<-1, 1u, true, false, 34u>::RunCpu(1u, Span<u32>(folded, 18u));
    assert(folded[0] == 0xffffffffu && folded[1] == 1u && folded[2] == 1u && folded[3] == 0u);
    assert(folded[4] == 1u && folded[5] == 32u && folded[6] == 1u && folded[7] == 1u);
    assert(folded[8] == 64u && folded[9] == 64u && folded[10] == 33u);
    assert(folded[11] == 65u && folded[12] == 10u && folded[13] == 255u);
    assert(folded[14] == 10u && folded[15] == 8u);
    assert(folded[16] == 3u && folded[17] == 34u);
    static_assert(sizeof(Half3) == 6u);
    static_assert(::GpuSpanDetail::GpuForStride<u32>(-1) == 0u);
    static_assert(::GpuSpanDetail::GpuForStride<i32>(0xffffffffu) == 0);
    static_assert(::GpuSpanDetail::GpuForStride<u32>(1) == 1u);
    static_assert(::GpuSpanDetail::GpuForTripCount<i32>(-7, 3u, 3, true) == 4u);
    static_assert(::GpuSpanDetail::GpuForTripCount<u32>(5u, -3, 1, false) == 0u);
    static_assert(::GpuSpanDetail::GpuForTripCount<i32>(-1, -1, 1, true) == 1u);
    static_assert(::GpuSpanDetail::GpuForTripCount<u64>(0ull, 0xffffffffull, 1u, false) == 0xffffffffu);
    static_assert(::GpuSpanDetail::GpuForTripCount<u64>(0ull, 0xffffffffull, 1u, true) == 0u);
    static_assert(::GpuSpanDetail::GpuForTripCount<i32>(-1, 0xffffffffull, 1u, false) == 0u);
    static_assert(::GpuSpanDetail::GpuForTripCount<u64>(0ull, 0xffffffffffffffffull, 0xffffffffffffffffull, true) == 2u);
    static_assert(::GpuSpanDetail::LaunchCount(0xffffffffull) == 0xffffffffu);
    assert(CheckedDispatch(-1, 4294967297ull) == 0u);
    assert(CheckedDispatch(65, 0ull) == 2u);
    assert(CheckedDispatch(0, 7ull) == 7u);
    u32 value = 0u;
    CheckedRunCpu(4294967297ull, Span<u32>(&value, 1));
    assert(value == 0u);
    CheckedRunCpu(1ull, Span<u32>(&value, 1));
    assert(value == 9u);
    assert(ByteIndex(0, 256, 1) == 4u);
    assert(ByteIndex(250, 260, 5) == 1u);
    assert(ByteIndex(250, 260, 1) == 0u);
    assert(ByteIndex(-1, 256, 1) == 0u);
    assert(ByteIndex(257, 5, 1) == 0u);
    assert(ByteIndex(0, 5, 257) == 0u);
    i32 indices[3]{};
    GpuFor_SignedIndex_0GpuKernel::RunCpu(3, Span<i32>(indices, 3), -2000000000, 1100000000);
    assert(indices[0] == -2000000000 && indices[1] == -900000000 && indices[2] == 200000000);
    assert(Substituted() == 2u);
    const f32 samples[2] = { -2.0f, -3.0f };
    f32 viewResults[12]{};
    f32 bufferValue = 17.0f;
    NumericViewsGpuKernel::RunCpu(1u, Span<const f32>(samples, 2u), Span<f32>(viewResults, 12u), Span<f32>(&bufferValue, 1u));
    const f32 expectedViews[12] = { 5.0f, 5.0f, 17.0f, 4.0f, 3.0f, 9.0f, 4.0f, 12.0f, 5.0f, 5.0f, 2.0f, 6.0f };
    for(u32 i = 0u; i < 12u; ++i)
        assert(viewResults[i] == expectedViews[i]);
    const u32 sourceWords[4] = { 1u, 2u, 3u, 4u };
    const u32 bufferWords[4] = { 10u, 20u, 30u, 40u };
    u32 viewWords[9]{};
    {
        u32 src[] = { 99u, 1u, 2u, 3u, 4u };
        u32 dst[3]{};
        GpuCpuPtr<u32> cpuSrc(src + 1);
        GpuCpuPtr<u32> cpuDst(dst);
        const GpuCpuPtr<const u32> bounded(Span<const u32>(src + 1, 2u));
        assert(bounded.valid() && bounded[1] == 2u && !bounded.offset(2u).valid());
        assert(bounded.byteOffset(1u).rawPointer() == nullptr && bounded.load(2u) == 0u);
        assert(!GpuCpuPtr<const u32>(Span<const u32>(src, 0u)).valid());
        assert(!GpuCpuPtr<const u32>(cpuSrc.raw()).valid());
        assert(cpuDst.rawPointer(3u) == nullptr);
        assert(cpuDst.offset(1u).offset(2u).rawPointer() == nullptr);
        assert(cpuDst.offset(1u).rawPointer(1u) == dst + 2u);
        auto editedHost = cpuSrc;
        editedHost.address = cpuSrc.raw() + sizeof(u32);
        assert(!editedHost.valid() && !editedHost.offset(1u).valid());
        editedHost.store(0u, 900u);
        assert(src[2u] == 2u);
        auto editedBounded = bounded;
        editedBounded.address = bounded.raw() + 2u * sizeof(u32);
        assert(!editedBounded.valid() && editedBounded.load() == 0u);
        RunCpuPointers(cpuSrc, cpuDst);
        assert(dst[0] == 2u && dst[1] == 3u && dst[2] == 4u);
        assert(GpuCpuPtr<const u32>(cpuSrc, true).isParallel);
        GpuPtr<u32> gpuSrc(0x100000004ull);
        GpuPtr<u32> gpuDst(0x200000000ull);
        assert(!GpuCpuPtr<const u32>(gpuSrc).valid());
        assert(GpuCpuPtr<const u32>(gpuSrc).load() == 0u);
        PointerEntry entries[2]{};
        entries[1].data = GpuPtr<u32>(cpuSrc.raw());
        PointerAddressesGpuKernel::RunCpu(1u, cpuSrc.raw(), Span<const PointerEntry>(entries, 2u), Span<u32>(dst, 3u));
        assert(dst[0] == 0u && dst[1] == 0u && dst[2] == 0u);
        entries[1].data = GpuPtr<u32>(1u);
        PointerAddressesGpuKernel::RunCpu(1u, 1u, Span<const PointerEntry>(entries, 2u), Span<u32>(dst, 3u));
        assert(dst[0] == 0u && dst[1] == 0u && dst[2] == 0u);
        entries[1].data = gpuSrc;
        const GpuPtr<PointerEntry> gpuEntries(0x300000000ull);
        GpuCpuBindlessTable table;
        assert(table.bindBufferDeviceAddress(gpuEntries.raw(), Span<const PointerEntry>(entries, 2u)));
        assert(table.bindBufferDeviceAddress(0x100000000ull, Span<const u32>(src, 5u)));
        assert(table.bindRawBufferDeviceAddress(gpuDst.raw(), Span<u8>(reinterpret_cast<u8*>(dst), sizeof(dst))));
        u32 adjacent[] = { 701u, 702u };
        assert(table.bindBufferDeviceAddress(gpuSrc.raw() + 16u, Span<u32>(adjacent, 2u)));
        assert(table.bindBufferDeviceAddress(gpuDst.raw() + 12u, Span<u32>(adjacent, 2u)));
        assert(!table.bindBufferDeviceAddress(gpuSrc.raw() + 12u, Span<u32>(adjacent, 2u)));
        assert(!table.bindBufferDeviceAddress(gpuSrc.raw() - 8u, Span<u32>(adjacent, 2u)));
        assert(!table.bindRawBufferDeviceAddress(gpuDst.raw() + 8u, Span<u8>(reinterpret_cast<u8*>(dst), sizeof(dst))));
        assert(!table.bindBufferDeviceAddress(0x1001ull, Span<u32>(adjacent, 2u)));
        assert(!table.bindBufferDeviceAddress(0xfffffffffffffffcull, Span<u32>(adjacent, 2u)));
        assert(!table.bindRawBufferDeviceAddress(0xfffffffffffffffcull, Span<u8>(reinterpret_cast<u8*>(dst), sizeof(dst))));
        GpuCpuBindlessScope scope(table);
        RunCpuPointers(cpuSrc, cpuDst);
        assert(dst[0] == 2u && dst[1] == 3u && dst[2] == 4u);
        assert(!GpuCpuPtr<u32>(gpuSrc).valid());
        assert(!GpuCpuPtr<const u32>(gpuSrc.byteOffset(1u)).valid());
        dst[0] = dst[1] = dst[2] = 0u;
        RunPointers(gpuSrc, gpuDst);
        assert(dst[0] == 2u && dst[1] == 3u && dst[2] == 4u);
        u32 highDst[] = { 10u, 11u, 12u, 13u, 14u, 15u };
        const u64 highBytes = 0x100000000ull * sizeof(u32);
        assert(table.bindBufferDeviceAddress(gpuSrc.raw() + highBytes, Span<const u32>(src, 5u)));
        assert(table.bindBufferDeviceAddress(gpuDst.raw() + highBytes, Span<u32>(highDst, 6u)));
        WidePointerViewsGpuKernel::RunCpu(1u, gpuSrc, gpuDst);
        assert(highDst[1] == 11u && highDst[3] == 13u && highDst[5] == 15u);
        assert(dst[0] == 2u && dst[1] == 3u && dst[2] == 4u);
        const GpuCpuPtr<const u32> resolved(gpuSrc);
        assert(resolved.valid() && resolved.raw() == gpuSrc.raw() && resolved[2u] == 3u);
        assert(!resolved.offset(4u).valid() && resolved.load(4u) == 0u);
        assert(!resolved.offset(2u).offset(2u).valid() && resolved.rawPointer(4u) == nullptr);
        assert(resolved.load(4294967298ull) == 0u);
        assert(GpuCpuPtr<const u32>(gpuSrc.raw() + 16u).load() == 701u);
        assert(GpuCpuPtr<const u32>(gpuSrc.raw() + highBytes).load(2u) == 2u);
        assert(!GpuCpuPtr<const u32>(gpuSrc.raw() - 8u).offset(2u).valid());
        assert(!table.resolveBufferDeviceAddress<const u32>(gpuSrc.raw()).offset(4u).valid());
        assert(!resolved.byteOffset(0xffffffffffffffffull).valid());
        assert(!resolved.offset(0x4000000000000000ull).valid());
        const GpuCpuPtr<u32> rw(gpuDst);
        auto editedDevice = rw;
        editedDevice.address = cpuDst.raw();
        assert(!editedDevice.valid());
        editedDevice.store(0u, 900u);
        assert(dst[0u] == 2u);
        editedDevice.address = gpuDst.raw() + 12u;
        assert(!editedDevice.valid() && !editedDevice.offset(1u).valid());
        rw.store(3u, 9u);
        assert(rw.atomicAdd(3u, 1u) == 0u);
        rw.offset(1u).store(2u, 9u);
        assert(adjacent[0] == 701u && adjacent[1] == 702u);
        assert(rw.atomicAdd(1u, 5u) == 3u && dst[1] == 8u);
        PointerAddressesGpuKernel::RunCpu(1u, gpuSrc.raw(), gpuEntries, Span<u32>(dst, 3u));
        assert(dst[0] == 2u && dst[1] == 3u && dst[2] == 1u);
        entries[1].data = GpuPtr<u32>(0x400000000ull);
        PointerAddressesGpuKernel::RunCpu(1u, 0x400000000ull, gpuEntries, Span<u32>(dst, 3u));
        assert(dst[0] == 0u && dst[1] == 0u && dst[2] == 0u);
    }
    {
        const Span<const u8> bytes(reinterpret_cast<const u8*>(sourceWords), sizeof(sourceWords));
        Span<u8> output(reinterpret_cast<u8*>(viewWords), 12u);
        RawDimensionsGpuKernel::RunCpu(1u, bytes, output);
        assert(viewWords[0] == 16u && viewWords[1] == 12u && viewWords[2] == 4u);
        const GpuCpuRawBuffer raw(bytes);
        const GpuCpuRWRawBuffer rw(output);
        assert(raw.loadU32x2(0xfffffffcu).y == 0u && raw.loadU32x3(0xfffffffcu).z == 0u);
        assert(rw.loadU32x2(0xfffffffcu).y == 0u && rw.loadU32x3(0xfffffffcu).z == 0u);
        rw.storeU32x4(0xfffffffcu, UInt4(5u, 6u, 7u, 8u));
        assert(viewWords[0] == 16u && viewWords[1] == 12u && viewWords[2] == 4u);
    }
    TestViewsGpuKernel::RunCpu(1u, Span<const u32>(sourceWords, 4u), Span<const u32>(bufferWords, 4u), Span<u32>(viewWords, 9u));
    assert(viewWords[0] == 22u && viewWords[1] == 33u && viewWords[2] == 4u && viewWords[3] == 30u && viewWords[4] == 5u);
    assert(viewWords[5] == 4u && viewWords[6] == 6u && viewWords[7] == 0u && viewWords[8] == 0u);
    const auto checkWide = [&](const u64 first, const i64 length, const u32 expectedSpanCount, const u32 expectedElements){
        WideViewsGpuKernel::RunCpu(1u, Span<const u32>(sourceWords, 4u), Span<u32>(viewWords, 2u), first, length);
        assert(viewWords[0] == expectedSpanCount && viewWords[1] == expectedElements);
    };
    checkWide(0ull, 3ll, 3u, 3u);
    checkWide(4ull, 3ll, 3u, 0u);
    checkWide(4294967296ull, 3ll, 0u, 0u);
    checkWide(0ull, 4294967297ll, 0u, 0u);
    checkWide(0ull, -1ll, 0u, 0u);
    SlotEffectsGpuKernel::RunCpu(1u, Span<u32>(viewWords, 2u));
    assert(viewWords[0u] == 3u && viewWords[1u] == 0u);
    {
        GpuCpuBindlessTable table;
        assert(table.bindBuffer(2u, Span<const u32>(sourceWords, 4u)));
        u8 bytes[4]{};
        Float4 pixel[1]{};
        SlotData data{};
        GpuCpuAccelTriangle triangle{};
        assert(table.bindRawBuffer(1u, Span<u8>(bytes, 4u)));
        assert(!table.bindRawBuffer(4294967297ull, Span<u8>{}));
        assert(!table.bindTexture2D(4294967297ull, GpuCpuTexture2D<Float4>(pixel, 1u, 1u)));
        assert(!table.bindSampler(0xffffffffu, GpuCpuSampler{}));
        assert(table.bindTexture2D(1u, GpuCpuTexture2D<Float4>(pixel, 1u, 1u)));
        assert(table.bindConstant(1u, data));
        assert(table.bindSampler(1u, GpuCpuSampler(GpuSampler(1u))));
        assert(table.bindSamplerComparison(1u, GpuCpuSamplerComparison(GpuSamplerComparison(1u))));
        assert(table.bindAccelStruct(1u, GpuCpuAccelStruct(Span<const GpuCpuAccelTriangle>(&triangle, 1u))));
        GpuCpuBindlessScope scope(table);
        const auto checkHandles = [&](const u64 slot, const u32 expected){
            SlotHandlesGpuKernel::RunCpu(1u, Span<u32>(viewWords, 1u), slot);
            assert(viewWords[0] == expected);
        };
        checkHandles(1ull, 255u);
        checkHandles(4294967297ull, 0u);
        checkHandles(0xffffffffull, 0u);
        SlotEffectsGpuKernel::RunCpu(1u, Span<u32>(viewWords, 2u));
        assert(viewWords[0u] == 3u && viewWords[1u] == 2u);
        const auto checkSlot = [&](const u64 slot, const i64 count, const i64 offset, const u32 expected, const b8 valid){
            SlotViewsGpuKernel::RunCpu(1u, Span<u32>(viewWords, 5u), slot, count, offset);
            assert(viewWords[4] == (slot == 2u ? sourceWords[0u] : 0u));
            assert(viewWords[0] == expected && viewWords[1] == expected && viewWords[2] == u32(valid));
            if(expected)
                assert(viewWords[3] == sourceWords[offset / 4]);
        };
        checkSlot(2u, 3, 4, 3u, true);
        checkSlot(2u, 8, 8, 2u, true);
        checkSlot(2u, 0, 0, 0u, true);
        checkSlot(2u, 8, 16, 0u, true);
        checkSlot(2u, 1, 20, 0u, false);
        checkSlot(2u, -1, 0, 0u, false);
        checkSlot(2u, 1, -4, 0u, false);
        checkSlot(2u, 4294967297ll, 0, 0u, false);
        checkSlot(2u, 1, 4294967296ll, 0u, false);
        checkSlot(4294967298ull, 1, 0, 0u, false);
        MappedViewEntry entries[2]{};
        assert(table.bindBuffer(3u, Span<MappedViewEntry>(entries, 2u)));
        assert(!AdhdCpuSpanValid(table.resolveSpan<MappedViewEntry>(3u, 1u, 4u)));
        assert(table.resolveSpan<MappedViewEntry>(3u, 1u, 12u).data() == entries + 1u);
    }
    const auto mapped = MakeGpuCpuMappedSpan<u64>(Span<const u32>(sourceWords, 4u),
        +[](const u32& value, b8)noexcept -> u64{ return value; }, false);
    const auto mappedTail = AdhdCpuByteSubspan(mapped, 2u, 4u);
    assert(AdhdCpuSpanValid(mappedTail) && mappedTail.size_bytes() == 8u && mappedTail[1u] == 3ull);
    assert(!AdhdCpuSpanValid(AdhdCpuByteSubspan(mapped, 2u, 4294967296ull)));
    struct MirrorViewEntry{ Span<u32> values; };
    static_assert(sizeof(MappedViewEntry) == 12u);
    MirrorViewEntry mirror[3]{};
    mirror[1].values = Span<u32>(viewWords, 9u);
    u32 mappedResults[2]{};
    MappedViewsGpuKernel::RunCpu(1u, Span<const MirrorViewEntry>(mirror, 3u), Span<u32>(mappedResults, 2u));
    assert(mappedResults[0] == 24u && mappedResults[1] == viewWords[0]);
    static_assert(!GpuBuffer<u32>(4294967298ull).valid());
    static_assert(!GpuRawBuffer(4294967297ull).valid());
    static_assert(!GpuTexture2D<Float4>(4294967297ull).valid());
    static_assert(!GpuSampler(4294967297ull).valid());
    static_assert(!GpuConstant<SlotData>(4294967297ull).valid());
    static_assert(!GpuAccelStruct(4294967297ull).valid());
    static_assert(GpuPtr<u32>(4294967297ull).address == 4294967297ull);
    static_assert(!GpuPtr<u32>(5u).offset(0x4000000000000000ull).valid());
    static_assert(!GpuPtr<u32>(5u).byteOffset(0xffffffffffffffffull).valid());
    static_assert(!GpuSpan<u32>(4294967298ull, 1u).valid());
    static_assert(!GpuSpan<u32>(2u, 4294967297ull).valid());
    static_assert(!GpuSpan<u32>(2u, 1u, 4294967296ull).valid());
    static_assert(!GpuSpan<MappedViewEntry>(2u, 1u, 4u).valid());
    static_assert(GpuSpan<u32>(2u, 0u).valid());
    constexpr GpuSpan<u32> baseView(7u, 5u, 12u);
    constexpr auto tail = baseView.subspan(2u, 9u);
    static_assert(tail.slot == 7u && tail.byteOffset == 20u && tail.size() == 3u);
    static_assert(!baseView.subspan(6u).valid());
    static_assert(!baseView.subspan(4294967296ull).valid());
    static_assert(!baseView.subspan(0u, 4294967297ull).valid());
    static_assert(!GpuSpan<u32>(baseView, 2u, 4294967296ull).valid());
    static_assert(!GpuSpan<u32>(baseView, 4294967297ull, 4u).valid());
    static_assert(!baseView.subspan(0xffffffffu).valid());
    static_assert(!GpuSpan<u32>(baseView, 3u, 1u).valid());
    static_assert(!GpuSpan<u32>(GpuBuffer<u32>{}, 5u).valid());
    static_assert(GpuSpan<u32>(GpuBuffer<u32>{}, 5u).empty());
    static_assert(!GpuSpan<u32>(7u, 3u, 0xfffffffcu).subspan(1u).valid());
    GpuDualSpan<u32> dualSpan(baseView, Span<u32>(viewWords, 5u));
    GpuDualBuffer<u32> dualBuffer(GpuBuffer<u32>(8u), Span<u32>(viewWords, 5u));
    const GpuSpan<u32> spanSlice(dualSpan, 5u, 4u);
    const GpuSpan<u32> bufferSlice(dualBuffer, 4u, 4u);
    assert(spanSlice.slot == 7u && spanSlice.byteOffset == 16u && spanSlice.size() == 4u);
    assert(bufferSlice.slot == 8u && bufferSlice.byteOffset == 4u && bufferSlice.size() == 4u);
    assert(CheckBounds(-1) == 0u);
    assert(CheckBounds(65) == 2u);
    assert(Strided(-2) == 0u);
    assert(Strided(0) == 0u);
    assert(Strided(2) == 2u);
    const Half4 input(2048.0f, -2.25f, 1.875f, 0.0f);
    Half4 results[3]{};
    f32 scalar = 0.0f;
    NumericKernelGpuKernel::RunCpu(1, Span<const Half4>(&input, 1), Span<Half4>(results, 3), Span<f32>(&scalar, 1));
    assert(results[0].x == 0.f && results[0].y == 1.f);
    assert(results[1].y == 2.f && results[1].z == 2.f);
    assert(results[2].x == 0.f && results[2].y == 1.f);
    assert(scalar == 4.5f);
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

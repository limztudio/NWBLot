import pathlib
import re


def run_dispatch_parity_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    from adhd_compiler_cli_tests import (
        compile_and_run_cxx,
        compile_slang_spirv,
        make_mock_resident_methods_cpp,
        make_mock_wb_handles_cpp,
        run_adhd_compiler,
    )

    run_staged_write_lifetime_cli_tests(compiler, root)
    out = root / "dispatch_parity"
    out.mkdir()
    (out / "dispatch_cmd.h").write_text(
        """#pragma once
#include <global/gpu_span.h>
#include <global/name.h>
"""
        + make_mock_wb_handles_cpp("Dispatch", include_bool=False)
        + "struct DispatchStaging{\n"
        + make_mock_resident_methods_cpp()
        + """};
struct DispatchCmd : DispatchStaging{
    ::AdhdDispatchProfile profile{};
    DispatchCmd& graphics(){ return *this; }
    DispatchCmd& getDevice(){ return *this; }
    DispatchCmd& getDescriptorHeap(){ return *this; }
    ::b8 resourceViewsOverlap(::u32 a, ::u64 ao, ::u64 as, ::u32 b, ::u64 bo, ::u64 bs)const{
        return a == 20u && b == 21u && ao + as > bo + 8u && bo + 8u + bs > ao;
    }
    struct LaneCounts{ ::u32 minWaveLaneCount = 0u, maxWaveLaneCount = 0u; } lanes;
    struct Options{ ::u32 requiredWaveSize = 0u; } options;
    LaneCounts getWaveLaneCounts()const{ return lanes; }
    Options shaderLoadOptions()const{ return options; }
    ::u32 rejections = 0u;
    ::b8 ready = true;
    ::b8 canSubmit()const{ return ready; }
    void rejectDispatch(){ ++rejections; }
    const ::AdhdDispatchProfile& adhdDispatchProfile()const{ return profile; }
    ::b8 pending = false;
    template<typename T> ::b8 hasPendingWriteBack(::Span<const T>)const{ return pending; }
    ::u32 dispatches = 0u;
    ::u32 commits = 0u;
    ::u32 discarded = 0xffffffffu;
    DispatchCmd& writeBackBatch(){ return *this; }
    void discardLastUnrecorded(::u32 index){ discarded = index; }
    void bindKernel(::Name, ::StringView, ::u32){}
    ::b8 lastBindSucceeded()const{ return true; }
    ::b8 hasCommandRecordingFailed()const{ return false; }
    template<typename T> void declareKernelResources(const T&){}
    template<typename T, typename B> B declareKernelResourcesWithIndirect(const T&, const B& args){ return args; }
    ::u32 indirectOffset = 0u;
    template<typename B> void dispatchIndirect(const B&, ::u32 offset){ ++dispatches; indirectOffset = offset; }
    template<typename T> void setPushConstants(const T&){}
    void dispatch(::u32, ::u32, ::u32){ ++dispatches; }
    template<typename T> ::GpuSpan<T> uploadReadOnlySpan(::Span<const T> src){
        return ::GpuSpan<T>(7u, static_cast<::u32>(src.size()), 0u);
    }
    template<typename T> DispatchWbHandle<T> stageWriteBackSpan(::Span<T> dst, ::b8 upload){
        DispatchWbHandle<T> h;
        h.span = ::GpuSpan<T>(8u, static_cast<::u32>(dst.size()), 0u);
        h.uploadInitial = upload;
        h.valid = true;
        return h;
    }
    template<typename T> void commitWriteBackSpan(const DispatchWbHandle<T>&){ ++commits; }
};
""",
        encoding="utf-8",
    )
    source = out / "dispatch_parity.adhd"
    source.write_text(
        """[cpp_header("dispatch_cmd.h"), cpp_name("::DispatchCmd")]
extern class DispatchCmd{}

[gpu_kernel(4), shader_define("MODE", "0", "1")]
void Add<T>(mut GpuSpan<T> dst, const T delta){
    const u32 i = GpuIndex();
    dst[i] += delta;
}

gpu_instantiate Add<u32>;

class VertexOut{
    [semantic("SV_Position")] public f32x4 position = f32x4(0.0f);
}

class CopyPipe{
    public VertexOut vertex(const f32 bias){
        VertexOut v;
        v.position = f32x4(bias, 0.0f, 0.0f, 1.0f);
        return v;
    }
    [numthreads(4)]
    public void compute(const GpuSpan<u32> src, out GpuSpan<u32> dst){
        const u32 i = GpuIndex();
        if(i < dst.size())
            dst[i] = src[i];
    }
}

[gpu_kernel(4), cpu_threshold(2u)]
void Fixed(mut GpuSpan<u32> dst){
    dst[GpuIndex()] += 10u;
}

[gpu_kernel(4), cpu_threshold(8u)]
void RequireViews(const GpuTextureCube<f32x4> tex, const GpuAccelStruct accel){}

[gpu_kernel(32)]
void ShaderOnly(mut GpuSpan<f32> dst){
    CoopVec<f32, 4> v;
    v.fill(1.0f);
    dst[GpuIndex()] = v[0];
}

[gpu_kernel(64), cpu_threshold(128u)]
void WaveWidth(mut GpuSpan<u32> dst){
    dst[GpuIndex()] = WaveActiveCountBits(true);
}

u32 ReadSlot(const GpuSpan<u32> data){ return data.slot; }

[gpu_kernel(1)]
void Descriptor(const GpuSpan<u32> src, mut GpuSpan<u32> dst){
    dst[GpuIndex()] = ReadSlot(src);
}

class Launch{
    public b8 indirect(mut DispatchCmd cmd, const GpuSpan<u32> args, const i64 offset, mut Span<u32> values){
        return GpuDispatchIndirect(cmd, Fixed, args, offset, values);
    }
    public b8 directDual(mut DispatchCmd cmd, mut GpuDualSpan<u32> values){
        return GpuDispatch(cmd, Fixed, 4u, values);
    }
    public b8 indirectDual(mut DispatchCmd cmd, const GpuDualSpan<u32> args, mut Span<u32> values){
        return GpuDispatchIndirect(cmd, Fixed, args, 0u, values);
    }
    public b8 directViews(mut DispatchCmd cmd, const GpuDualTextureCube<f32x4> tex, const GpuDualAccelStruct accel){
        return GpuDispatch(cmd, RequireViews, 4u, tex, accel);
    }
    public b8 mixedAuto(mut DispatchCmd cmd, const GpuSpan<u32> src, mut GpuDualSpan<u32> dst){
        return GpuDispatchAuto(cmd, CopyPipe, 4u, 0.0f, src, dst);
    }
    public void indirectLoop(mut DispatchCmd cmd, const GpuSpan<u32> args, const i64 offset, mut Span<u32> values){
        gpu_for(cmd, indirect(args, offset), u32 i){ values[i] += 1u; }
    }
    public void selectMode(mut DispatchCmd cmd, const StringView mode, const i32 threshold, mut Span<u32> values){
        [shader_define("MODE", "0", "1"), shader_variant(mode), cpu_threshold(threshold + 1)]
        gpu_for(cmd, mut u32 item : values){ item += 3u; }
    }
    public void selectedMode(mut DispatchCmd cmd, const b8 normal, const Span<u32> thresholds, mut Span<u32> values){
        [shader_define("MODE", "0", "1"), shader_variant(Select(normal, "MODE=0", "MODE=1")), cpu_threshold(thresholds[0u])]
        gpu_for(cmd, mut u32 item : values){ item += 4u; }
    }
    public b8 wave(mut DispatchCmd cmd, mut GpuDualSpan<u32> dst){
        return GpuDispatchAuto(cmd, WaveWidth, 64u, dst);
    }
    public void dualRange(mut DispatchCmd cmd, mut GpuDualSpan<u32> values){
        gpu_for(cmd, mut u32 item : values){ item += 7u; }
    }
    public void forcedGpuRange(mut DispatchCmd cmd, mut GpuDualSpan<u32> values){
        [cpu_threshold(1u)]
        gpu_for(cmd, mut u32 item : values){ item += 9u; }
    }
    public void dualViews(mut DispatchCmd cmd, const GpuDualTextureCube<f32x4> tex, const GpuDualAccelStruct accel, mut Span<u32> dst){
        gpu_for(cmd, u32 i = 0u; i < 4u; ++i){
            if(tex.valid() && accel.valid())
                dst[i] = 9u;
        }
    }
    public void loop(mut DispatchCmd cmd, mut Span<u32> dst){
        gpu_for(cmd, mut u32 value : dst){ value += 17u; }
    }
    public b8 add(mut DispatchCmd cmd, mut Span<u32> dst, const u32 count){
        return GpuDispatchAuto(cmd, Add<u32>, count, dst, 1u);
    }
    public b8 generic<T>(mut DispatchCmd cmd, mut Span<T> dst, const T delta){
        return GpuDispatchAuto(cmd, Add<T>, 4u, dst, delta);
    }
    public b8 defaultMode(mut DispatchCmd cmd, mut GpuDualSpan<u32> dst){
        return GpuDispatchAutoVariant(cmd, Add<u32>, Add<u32>::Mode::V0, 4u, dst, 2u);
    }
    public b8 alternateMode(mut DispatchCmd cmd, mut GpuDualSpan<u32> dst){
        return GpuDispatchAutoVariant(cmd, Add<u32>, Add<u32>::Mode::V1, 4u, dst, 2u);
    }
    public b8 copy(mut DispatchCmd cmd, const Span<u32> src, mut Span<u32> dst){
        return GpuDispatchAuto(cmd, CopyPipe, 4u, 0.0f, src, dst);
    }
    public b8 directCopy(mut DispatchCmd cmd, const Span<u32> src, mut Span<u32> dst){
        return GpuDispatch(cmd, CopyPipe, 4u, 0.0f, src, dst);
    }
    public b8 deviceCopy(mut DispatchCmd cmd, const GpuSpan<u32> src, mut GpuSpan<u32> dst){
        return GpuDispatch(cmd, CopyPipe, 4u, 0.0f, src, dst);
    }
    public b8 fixed(mut DispatchCmd cmd, mut Span<u32> dst, const u32 count){
        return GpuDispatchAuto(cmd, Fixed, count, dst);
    }
    public b8 views(mut DispatchCmd cmd, const GpuDualTextureCube<f32x4> tex, const GpuDualAccelStruct accel){
        return GpuDispatchAuto(cmd, RequireViews, 4u, tex, accel);
    }
    public b8 gpuHandle(mut DispatchCmd cmd, mut GpuSpan<u32> dst){
        return GpuDispatchAuto(cmd, Add<u32>, 4u, dst, 1u);
    }
    public b8 shaderOnly(mut DispatchCmd cmd, mut Span<f32> dst){
        return GpuDispatchAuto(cmd, ShaderOnly, 4u, dst);
    }
}
""",
        encoding="utf-8",
    )
    run_adhd_compiler(
        compiler, ["--input", source, "--output", out, "--namespace", "NWB::DispatchParity"],
        cwd=out, expect_ok=True, context="automatic CPU/GPU dispatch selection",
    )
    emitted = (out / "dispatch_parity.adhd.h").read_text(encoding="utf-8")
    emitted += (out / "dispatch_parity.adhd.cpp").read_text(encoding="utf-8")
    assert ".host(__adhd_arg_3, true, false)" in emitted
    assert ".host(__adhd_arg_4, false, false).host(__adhd_arg_5, true, true)" in emitted
    assert ".dual(__adhd_arg_4, false)" in emitted
    assert ".shouldRunCpu(__adhd_total)" in emitted
    assert "::IsDefaultVariant(__adhd_var_0)" in emitted
    assert "ShaderOnlyGpuKernel::RunCpu(" not in emitted

    shader = out / "dispatch_parity.adhd.slangi"
    add_entry = re.search(r"void (Add__\w+)\(", shader.read_text(encoding="utf-8"))
    assert add_entry
    for entry in ("CopyPipe_compute", add_entry.group(1), "WaveWidth", "Descriptor"):
        compile_slang_spirv(compiler, shader, "compute", entry, emit_directly=True)

    invalid = out / "invalid.adhd"
    for operation, expected in (
        ("data.slot", "Descriptor -> ReadSlot -> GpuSpan.slot"),
        ("data.byteOffset", "Descriptor -> ReadSlot -> GpuSpan.byteOffset"),
        ("data.load(0u)", "unsupported typed GPU resource operation 'GpuSpan.load'"),
    ):
        invalid.write_text(
            source.read_text(encoding="utf-8").replace("return data.slot;", f"return {operation};")
            + "void Run(const Span<u32> src, mut Span<u32> dst){ GpuRunCpu(Descriptor, 1u, src, dst); }",
            encoding="utf-8",
        )
        diag = run_adhd_compiler(compiler, ["--input", invalid, "--output", out], cwd=out)
        assert diag.returncode != 0 and expected in diag.stdout + diag.stderr, diag

    for fragment, replacement, expected in (
        ("Fixed, args, offset,", "Fixed, args, -1,", "indirect byte offset must fit"),
        ("indirect(args, offset)", "indirect(args, 0x100000000ull)", "indirect byte offset must fit"),
        ("cpu_threshold(threshold + 1)", "cpu_threshold(-1)", "cannot be negative"),
    ):
        invalid.write_text(source.read_text(encoding="utf-8").replace(fragment, replacement), encoding="utf-8")
        diag = run_adhd_compiler(compiler, ["--input", invalid, "--output", out], cwd=out)
        assert diag.returncode != 0 and expected in diag.stdout + diag.stderr, diag

    driver = out / "dispatch_parity_driver.cpp"
    driver.write_text(
        """#include "dispatch_parity.adhd.h"
#include <cassert>

struct PartialStaging{
    ::b8 hasPendingWriteBackRaw(::Span<const ::u8>)const;
};
struct WordStaging : DispatchStaging{
    template<typename T> requires (std::is_same_v<T, ::u32>)
    ::GpuSpan<T> findResidentSpan(::Span<const T> src)const{ return ::GpuSpan<T>(21u, static_cast<::u32>(src.size())); }
};
struct PartialOwner{
    ::Span<::u32> cpuData;
    ::b8 isGpuDirty()const{ return false; }
    ::Span<const ::u32> readCpu()const{ return cpuData; }
    ::Span<const ::u32> acquireCpuRead()const{ return readCpu(); }
    ::Span<::u32> acquireCpuWrite(::b8){ return cpuData; }
};
struct DispatchOwner : PartialOwner{
    ::b8 pending = false;
    ::b8 canRunCpu()const{ return !pending && !isGpuDirty(); }
    ::u64 pendingUploadBytes()const{ return cpuData.size_bytes(); }
};
struct TemporaryOwner : DispatchOwner{
    ::Array<::u32, 4u> acquireCpuRead()const;
};
static_assert(::AdhdStagingContext<DispatchStaging>);
static_assert(::AdhdStagingContext<WordStaging, ::u32>);
static_assert(!::AdhdStagingContext<WordStaging, ::u8>);
static_assert(!std::is_constructible_v<::GpuDualSpan<::u32>, ::GpuSpan<::u32>, TemporaryOwner&>);
static_assert(!::AdhdStagingContext<PartialStaging>);
static_assert(!std::is_constructible_v<::GpuDualSpan<::u32>, ::GpuSpan<::u32>, PartialOwner&>);

int main(){
    NWB::DispatchParity::Launch launch;
    DispatchCmd cmd;
    DispatchWbHandle<::u32> rollback;
    rollback.entryIndex = 7u;
    ::AdhdDiscardWriteBack(cmd, rollback);
    assert(cmd.discarded == 0xffffffffu);
    rollback.valid = true;
    rollback.reused = true;
    ::AdhdDiscardWriteBack(cmd, rollback);
    assert(cmd.discarded == 0xffffffffu);
    rollback.reused = false;
    ::AdhdDiscardWriteBack(cmd, rollback);
    assert(cmd.discarded == 7u);
    static_assert(!::NWB::DispatchParity::DescriptorGpuKernel::s_SupportsCpuRun);
    DispatchCmd wave;
    ::u32 lanes[64]{};
    ::GpuDualSpan<::u32> waveDst(::GpuSpan<::u32>(11u, 64u), ::Span<::u32>(lanes, 64u));
    wave.lanes = {32u, 64u};
    assert(launch.wave(wave, waveDst) && wave.dispatches == 1u && lanes[63] == 0u);
    wave.lanes = {64u, 64u};
    assert(launch.wave(wave, waveDst) && wave.dispatches == 1u && lanes[63] == 64u);
    wave.options.requiredWaveSize = 32u;
    assert(launch.wave(wave, waveDst) && wave.dispatches == 1u && lanes[63] == 32u);
    DispatchCmd loop;
    ::u32 items[4]{};
    ::Span<::u32> view(items, 4u);
    launch.loop(loop, view);
    assert(loop.dispatches == 0u && items[3] == 17u);
    loop.pending = true;
    launch.loop(loop, view);
    assert(loop.dispatches == 1u && loop.commits == 1u && items[3] == 17u);
    loop.ready = false;
    loop.pending = false;
    assert(!launch.add(loop, view, 4u) && items[3] == 17u);
    launch.loop(loop, view);
    assert(loop.dispatches == 1u && loop.rejections == 1u && items[3] == 17u);
    DispatchCmd indirect;
    ::GpuSpan<::u32> args(12u, 8u);
    assert(!launch.indirect(indirect, args, -1, view));
    launch.indirectLoop(indirect, args, 0x100000000ll, view);
    assert(indirect.rejections == 1u && indirect.dispatches == 0u && indirect.commits == 0u);
    assert(launch.indirect(indirect, args, 8, view));
    assert(indirect.indirectOffset == 8u && indirect.dispatches == 1u && indirect.commits == 1u);
    launch.indirectLoop(indirect, args, 12, view);
    assert(indirect.indirectOffset == 12u && indirect.dispatches == 2u && indirect.commits == 2u);
    DispatchCmd variants;
    launch.selectMode(variants, "MODE=0", 4, view);
    assert(items[3] == 20u && variants.dispatches == 0u);
    launch.selectMode(variants, "MODE=1", 4, view);
    assert(items[3] == 20u && variants.dispatches == 1u);
    launch.selectMode(variants, "MODE=0", -2, view);
    assert(items[3] == 20u && variants.dispatches == 2u);
    ::u32 cutoff = 5u;
    launch.selectedMode(variants, true, ::Span<::u32>(&cutoff, 1u), view);
    assert(items[3] == 24u && variants.dispatches == 2u);
    launch.selectedMode(variants, false, ::Span<::u32>(&cutoff, 1u), view);
    assert(items[3] == 24u && variants.dispatches == 3u);
    cutoff = 4u;
    launch.selectedMode(variants, true, ::Span<::u32>(&cutoff, 1u), view);
    assert(items[3] == 24u && variants.dispatches == 4u);
    ::u32 values[4]{};
    ::Span<::u32> dst(values, 4u);
    ::GpuSpan<::u32> handle(9u, 4u, 0u);
    DispatchCmd ranged;
    ::u32 hostOnly[2048]{};
    ::GpuDualSpan<::u32> cpuRange(::GpuSpan<::u32>{}, ::Span<::u32>(hostOnly, 2048u));
    launch.dualRange(ranged, cpuRange);
    assert(hostOnly[0] == 7u && hostOnly[2047] == 7u && ranged.dispatches == 0u);
    assert(!launch.alternateMode(ranged, cpuRange));
    assert(!launch.directDual(ranged, cpuRange));
    assert(!launch.mixedAuto(ranged, handle, cpuRange));
    assert(!launch.indirectDual(ranged, cpuRange, view));
    assert(ranged.dispatches == 0u && ranged.commits == 0u);
    launch.forcedGpuRange(ranged, cpuRange);
    assert(ranged.rejections == 1u && ranged.dispatches == 0u && hostOnly[0] == 7u);
    ::GpuDualSpan<::u32> shortHost(handle, dst.first(2u));
    assert(!shortHost.canRunCpu());
    launch.dualRange(ranged, shortHost);
    assert(ranged.dispatches == 1u && values[0] == 0u);
    ::GpuDualSpan<::u32> dual(handle, dst);
    assert(::AdhdFindResidentSpan<const ::u32>(WordStaging{}, dst).slot == 21u);
    DispatchOwner owner;
    owner.cpuData = dst;
    ::GpuDualSpan<::u32> borrowed(handle, owner);
    assert(borrowed.canRunCpu());
    assert(::AdhdDispatchCost{}.dual(borrowed, false).uploadBytes == 16u);
    assert(::AdhdDispatchCost{}.dual(borrowed, true).uploadBytes == 0u);
    owner.pending = true;
    assert(!borrowed.canRunCpu() && ::AdhdDispatchCost{}.dual(borrowed, true).requiresGpu);
    owner.pending = false;
    owner.cpuData = {};
    assert(!borrowed.canRunCpu());
    assert(launch.add(cmd, dst, 0u));
    assert(values[0] == 0u && cmd.dispatches == 0u);
    assert(launch.add(cmd, dst, 4u));
    assert(values[3] == 1u && cmd.dispatches == 0u);
    assert(launch.defaultMode(cmd, dual));
    assert(values[3] == 3u && cmd.dispatches == 0u);
    assert(launch.alternateMode(cmd, dual));
    assert(values[3] == 3u && cmd.dispatches == 1u);
    ::u32 data[] = {4u, 5u, 6u, 7u};
    assert(launch.copy(cmd, ::Span<::u32>(data, 4u), dst));
    assert(values[3] == 7u && cmd.dispatches == 1u);
    assert(launch.fixed(cmd, dst, 1u));
    assert(values[0] == 14u && cmd.dispatches == 1u);
    assert(launch.fixed(cmd, dst, 2u));
    assert(values[0] == 14u && cmd.dispatches == 2u && cmd.commits == 1u);
    assert(launch.gpuHandle(cmd, handle));
    assert(cmd.dispatches == 3u);
    ::f32 floats[4]{};
    ::Span<::f32> gpuOnly(floats, 4u);
    assert(launch.shaderOnly(cmd, gpuOnly));
    assert(cmd.dispatches == 4u && cmd.commits == 2u);
    ::u32 large[4096]{};
    ::Span<::u32> many(large, 4096u);
    assert(launch.add(cmd, many, 4096u));
    assert(cmd.dispatches == 5u && cmd.commits == 3u);
    ::GpuDualSpan<::u32> missing(handle, ::Span<::u32>{});
    assert(launch.defaultMode(cmd, missing));
    assert(cmd.dispatches == 6u);
    assert(launch.generic<::u32>(cmd, dst, 5u));
    assert(values[3] == 12u && cmd.dispatches == 6u);
    cmd.pending = true;
    assert(launch.add(cmd, dst, 4u));
    assert(values[3] == 12u && cmd.dispatches == 7u && cmd.commits == 4u);
    ::Float4 pixels[6]{};
    ::GpuCpuAccelTriangle triangle{};
    ::GpuDualTextureCube<::Float4> tex(::GpuTextureCube<::Float4>(10u), ::GpuCpuTextureCube<::Float4>(pixels, 1u));
    ::GpuDualAccelStruct accel(::GpuAccelStruct(11u), ::Span<const ::GpuCpuAccelTriangle>(&triangle, 1u));
    const ::GpuDualTextureCube<::Float4> cpuTex(::GpuTextureCube<::Float4>{}, tex.cpu);
    assert(!launch.directViews(cmd, cpuTex, accel));
    assert(launch.views(cmd, tex, accel));
    assert(cmd.dispatches == 7u);
    launch.dualViews(ranged, tex, accel, view);
    assert(items[3] == 9u && ranged.dispatches == 1u);
    accel.cpu = {};
    launch.dualViews(ranged, tex, accel, view);
    assert(ranged.dispatches == 2u);
    assert(launch.views(cmd, tex, accel));
    assert(cmd.dispatches == 8u);
    accel.cpu = ::GpuCpuAccelStruct(::Span<const ::GpuCpuAccelTriangle>(&triangle, 1u));
    tex.cpu = {};
    launch.dualViews(ranged, tex, accel, view);
    assert(ranged.dispatches == 3u);
    assert(launch.views(cmd, tex, accel));
    assert(cmd.dispatches == 9u);

    DispatchCmd overlapCmd;
    ::u32 working[8]{ 7u, 8u, 9u, 10u };
    ::Span<::u32> head(working, 4u), middle(working + 2u, 4u), tail(working + 4u, 4u);
    assert(!launch.copy(overlapCmd, head, middle));
    assert(!launch.directCopy(overlapCmd, head, middle));
    assert(working[2] == 9u && overlapCmd.dispatches == 0u && overlapCmd.commits == 0u);
    assert(launch.copy(overlapCmd, head, tail));
    assert(working[4] == 7u && working[7] == 10u);
    assert(launch.directCopy(overlapCmd, head, tail));
    assert(overlapCmd.dispatches == 1u && overlapCmd.commits == 1u);
    assert(AdhdLaunchOverlaps(::GpuSpan<::u32>(4u, 4u), ::GpuSpan<::u32>(4u, 2u, 12u)));
    assert(!AdhdLaunchOverlaps(::GpuSpan<::u32>(4u, 4u), ::GpuSpan<::u32>(4u, 4u, 16u)));
    assert(!AdhdLaunchOverlaps(::GpuSpan<::u32>(4u, 4u), ::GpuSpan<::u32>(5u, 2u, 12u)));
    assert(!AdhdLaunchOverlaps(::GpuSpan<::u32>(4u, 4u), ::GpuSpan<::u32>(4u, 0u)));
    const ::GpuSpan<::u32> srcView(20u, 4u);
    ::GpuSpan<::u32> sharedView(21u, 4u), distinctView(21u, 4u, 8u);
    assert(!launch.deviceCopy(overlapCmd, srcView, sharedView));
    assert(overlapCmd.dispatches == 1u);
    assert(launch.deviceCopy(overlapCmd, srcView, distinctView));
    assert(overlapCmd.dispatches == 2u);
    assert(AdhdLaunchOverlaps({{srcView, false}, {sharedView, true}}, overlapCmd));
    assert(!AdhdLaunchOverlaps({{srcView, false}, {distinctView, true}}, overlapCmd));
    assert(!AdhdLaunchOverlaps({{srcView, false}, {sharedView, false}}, overlapCmd));
    const ::GpuSpan<::u32> deviceHead(4u, 4u);
    const ::GpuSpan<::u32> overlap(4u, 2u, 12u);
    const ::GpuSpan<::u32> deviceTail(4u, 4u, 16u);
    assert(AdhdLaunchOverlaps({{deviceHead, true}, {deviceTail, false}, {overlap, false}}));
    assert(!AdhdLaunchOverlaps({{deviceHead, true}, {deviceTail, false}, {deviceTail, false}}));
    assert(AdhdLaunchOverlaps({{deviceHead, false}, {::GpuRWRawBuffer(4u), true}}));
    assert(AdhdLaunchOverlaps(::GpuTexture2D<::u32>(2u), ::GpuRWTexture2D<::u32>(2u)));

    ::Array<::u8, 16u> uuid{};
    uuid[0] = 0xafu;
    constexpr auto encoded = "v1:af000000000000000000000000000000:123:0:0:64:128";
    DispatchCmd tuned;
    tuned.profile = ::AdhdDispatchProfile::Parse(encoded, uuid, 123u);
    assert(tuned.profile.calibrated);
    assert(!::AdhdDispatchCost::For(tuned, false).host(dst, true, false).shouldRunCpu(1u));
    assert(::AdhdDispatchCost::For(tuned, true).shouldRunCpu(64u));
    assert(!::AdhdDispatchCost::For(tuned, true).shouldRunCpu(65u));
    assert(::AdhdDispatchCost::For(tuned, true).host(many, true, false).shouldRunCpu(128u));
    assert(!::AdhdDispatchCost::For(tuned, true).host(many, true, false).shouldRunCpu(129u));
    assert(launch.add(tuned, dst, 4u) && tuned.dispatches == 1u);
    assert(launch.fixed(tuned, dst, 1u) && tuned.dispatches == 1u);
    tuned.profile = ::AdhdDispatchProfile::Parse("v1:af000000000000000000000000000000:123:4096:8192:0:0", uuid, 123u);
    assert(tuned.profile.calibrated);
    assert(launch.add(tuned, many, 4096u) && tuned.dispatches == 1u && large[4095] == 1u);
    tuned.pending = true;
    assert(launch.add(tuned, many, 4096u) && tuned.dispatches == 2u && large[4095] == 1u);
    tuned.pending = false;
    assert(launch.alternateMode(tuned, dual) && tuned.dispatches == 3u);
    assert(launch.defaultMode(tuned, missing) && tuned.dispatches == 4u);
    assert(!::AdhdDispatchProfile::Parse(encoded, uuid, 124u).calibrated);
    for(const auto invalid : {
        "v2:af000000000000000000000000000000:123:0:0:64:128",
        "v1:af000000000000000000000000000000:123:1:0:64:128",
        "v1:af000000000000000000000000000000:123:0:0:64:65537",
        "v1:af000000000000000000000000000000:123:0:0:64:128:",
        "v1:af000000000000000000000000000000:123:0:0:64",
        "v1:af000000000000000000000000000000:123:0:0:64:-1",
        "v1:af000000000000000000000000000000:123:0:0:64:18446744073709551616",
        "v1:af"
    }){
        assert(!::AdhdDispatchProfile::Parse(invalid, uuid, 123u).calibrated);
    }
    uuid[1] = 1u;
    tuned.profile = ::AdhdDispatchProfile::Parse(encoded, uuid, 123u);
    assert(!tuned.profile.calibrated);
    assert(launch.add(tuned, dst, 4u) && tuned.dispatches == 4u);
    return 0;
}
""",
        encoding="utf-8",
    )
    compile_and_run_cxx(
        [driver, out / "dispatch_parity.adhd.cpp"], out, out / "dispatch_parity.exe",
        cwd=out, label="automatic CPU/GPU dispatch selection",
    )


def run_staged_write_lifetime_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    from adhd_compiler_cli_tests import run_adhd_compiler

    out = root / "write_back_lifetime"
    out.mkdir()
    common = """
class GpuTaskId{}
class GpuGraphComputeScope{
    public b8 executeAndSync(){ return true; }
    public b8 flushAsync(){ return true; }
}
class GpuGraphComputePass{
    public b8 applyPendingWriteBacks(){ return true; }
}
class GpuGraphComputeBatch{
    public GpuGraphComputeBatch(mut GpuGraphComputePass pass){}
    public b8 finish(){ return true; }
}
class GpuKernelCommandContext{
    public b8 applyPendingWriteBacks(){ return true; }
}

[gpu_kernel(4)]
void Fill(mut GpuSpan<u32> dst){ dst[GpuIndex()] = 123u; }

[gpu_kernel(4)]
void Blend(const GpuSpan<u32> src, mut GpuSpan<u32> dst){ dst[GpuIndex()] += src[GpuIndex()]; }

void Stage(mut GpuGraphComputeScope graph, mut Vector<u32> data){
    GpuGraphDispatch(graph, Fill, 4u, data);
}
void ForwardStage(mut GpuGraphComputeScope graph, mut Vector<u32> data){ Stage(graph, data); }
void StageCount(mut GpuGraphComputeScope graph, mut Vector<u32> data, const u32 count){
    GpuGraphDispatch(graph, Fill, count, data);
}
void StageLoop(mut GpuGraphComputeScope graph, mut Vector<u32> data, const u32 count){
    gpu_for(graph, u32 i = 0u; i < count; ++i){ data[i] = i; }
}
mut Vector<u32> HostBuffer(mut Vector<u32> data){ return data; }
mut Vector<u32> Choose(mut Vector<u32> left, mut Vector<u32> right, const b8 select){
    if(select) return left;
    return right;
}
mut Vector<u32> Prepare(mut Vector<u32> data, const b8 select){
    if(select){ const usize n = data.size(); }
    return data;
}
mut Vector<u32> SameStorage(mut Vector<u32> data, const b8 select){
    if(select) return data;
    return data;
}
mut Span<u32> HostView(mut Span<u32> data){ return data; }
class Container{
    public Vector<u32> data;
    public mut Vector<u32> host(){ return this.data; }
}
mut Vector<u32> Field(mut Container storage){ return storage.data; }
mut GpuGraphComputeScope SelectScope(mut GpuGraphComputeScope left, mut GpuGraphComputeScope right, const b8 select){
    if(select) return left;
    return right;
}
mut Container SelectHost(mut Container left, mut Container right, const b8 select){
    if(select) return left;
    return right;
}
void Grow(mut Vector<u32> data){ data.resize(16u); }
void GrowAgain(mut Vector<u32> data){ Grow(data); }
void Drain(mut GpuGraphComputeScope graph){ graph.executeAndSync(); }
void Consume(const Vector<u32> data){ const u32 first = data[0u]; }
void Inspect(const Vector<u32> data){ Consume(data); }
void ObserveStatus(const b8 status){}
void ResetStatus(mut b8 status){ status = false; }
void OutputStatus(out b8 status){ status = false; }
class Writer{
    public void stage(mut GpuGraphComputeScope graph, mut Vector<u32> data){ ForwardStage(graph, data); }
}
"""
    write = "gpu_for(scope, u32 i = 0u; i < 4u; ++i){ dst[i] = i; }"
    local = "Vector<u32> dst(4u, 0u);"
    graph = "const auto task = GpuGraphDispatch(scope, Fill, 4u, dst);"
    auto = "const auto task = GpuDispatchAuto(scope, Fill, 4u, dst);"
    dispatch = "GpuDispatch(cmd, Fill, 4u, dst)"
    direct = "const b8 queued = " + dispatch + ";"
    mutable_direct = direct.removeprefix("const ")
    optional = "GpuGraphDispatch(scope, Fill, 4u, dst).has_value()"
    apply = "cmd.applyPendingWriteBacks();"
    guard = "if(!queued){ return; }" + apply
    mutable_graph = graph.removeprefix("const ")
    graph_guard = "if(!task.has_value()){ return; } scope.executeAndSync();"
    saved_graph = mutable_graph + "b8 accepted = task.has_value();"
    accepted_guard = "if(!accepted){ return; } scope.executeAndSync();"
    alias_status = "mut b8 status = queued;"
    observe_status = "ObserveStatus(queued);"
    unrelated = "caller[0u] += 1u;"
    recording = "GpuGraphComputeBatch batch(pass);" + graph.replace("scope", "batch")
    batch = recording + "batch.finish();"
    finish = recording + "b8 done = batch.finish();"
    finish_guard = "if(!done){ return; } pass.applyPendingWriteBacks();"
    sync = "scope.executeAndSync();"
    view = graph.replace("dst", "view")
    repeat = "for(u32 j = 0u; j < 2u; ++j){"
    switch = "switch(cast<u32>(sync)){ case 1u: "
    half = "Vector<u32> dst(8u, 0u); mut Span<u32> full(dst); mut Span<u32> view = full.subspan(4u, 4u);"
    named = write.replace("gpu_for(", "gpu_for fill(")
    rewrite = "gpu_for update(scope, u32 i = 0u; i < 4u; ++i) : fill { dst[i] += 1u; }"
    continuation = "parallel post : update { caller[0u] = dst[0u]; } wait(post);"
    empty_update = rewrite.replace("i < 4u", "i < 0u")
    dynamic_update = rewrite.replace("i < 4u", "i < cast<u32>(sync)")
    empty_tail = empty_update.replace("update(", "tail(").replace(": fill", ": update")
    dynamic_tail = dynamic_update.replace("update(", "tail(").replace(": fill", ": update")
    tail_consumer = continuation.replace(": update", ": tail")
    two_outputs = local + "Vector<u32> aux(4u, 0u);"
    two_producers = two_outputs + named + named.replace("fill(", "seed(").replace("dst[i]", "aux[i]")
    both_inputs = dynamic_update.replace(": fill", ": fill, seed")
    both_updates = both_inputs.replace("dst[i] += 1u;", "aux[i] += 2u; dst[i] += 1u;")
    both_reads = continuation.replace("dst[0u]", "dst[0u] + aux[0u]")
    slice_write = named.replace("dst[i]", "view[i]")
    slice_read = continuation.replace("dst[0u]", "view[0u]")
    slice_update = empty_update.replace("dst[i]", "piece[i]")
    dependent = "gpu_for consume(scope, u32 i = 0u; i < dst[0u]; ++i) : fill { caller[i] = i; }"
    reduction = "u32 total = 0u; gpu_for(scope, u32 i = 0u; i < 4u; ++i){ total += i; }"
    capture = "auto copy = lambda[const dst, mut caller]() -> void { caller[0u] = dst[0u]; };"
    by_reference = "auto read = lambda[mut dst, mut caller]() -> void { caller[0u] = dst[0u]; };"
    chosen = "mut Vector<u32> view = Choose(caller, dst, sync);"
    box = "Container storage; mut Container box = SelectHost(firstBox, storage, sync);"
    field_write = graph.replace("dst", "box.data")
    select_scope = "mut GpuGraphComputeScope selected = SelectScope(scope, other, sync);"
    selected_write = graph.replace("scope", "selected")
    stage_lambda = "auto stage = lambda[mut scope](mut Vector<u32> storage) -> void { GpuGraphDispatch(scope, Fill, 4u, storage); };"
    stage_capture = "auto stage = lambda[mut scope, mut dst]() -> void { GpuGraphDispatch(scope, Fill, 4u, dst); };"
    stage_flag = "auto stage = lambda[mut scope, mut dst]() -> b8 { GpuGraphDispatch(scope, Fill, 4u, dst); return false; };"
    for case, body, valid in (
        ("selected scope unsynced", local + select_scope + selected_write, False),
        ("selected scope sync", select_scope + local + selected_write + "selected.executeAndSync();", True),
        ("selected scope wrong sync", select_scope + local + selected_write + sync, False),
        ("selected scope ambiguous sync", local + select_scope + graph + "selected.executeAndSync();", False),
        ("chosen field", box + field_write, False),
        ("chosen caller field", box.replace("storage, sync", "secondBox, sync") + field_write, True),
        ("chosen field projection", box + "mut Vector<u32> view = Field(box);" + view, False),
        ("chosen method projection", box + "mut Vector<u32> view = box.host();" + view, False),
        ("chosen field pending", box + graph.replace("dst", "storage.data") + "box.data[0u] = 1u;" + sync, False),
        ("chosen field read", box + field_write + "storage.data[0u] = 3u;" + sync, False),
        ("chosen field resize", box + graph.replace("dst", "storage.data") + "box.data.resize(8u);" + sync, False),
        ("chosen field drained", box + field_write + sync + "storage.data[0u] = 3u;", True),
        ("branched return", local + chosen + view, False),
        ("branched synced", local + chosen + view + sync, True),
        ("branched literal caller", local + chosen.replace(", sync", ", true") + view, True),
        ("branched literal local", local + chosen.replace(", sync", ", false") + view, False),
        ("branched caller", chosen.replace("dst", "caller") + view, True),
        ("branched same", local + "mut Vector<u32> view = SameStorage(dst, sync);" + view, False),
        ("branched preparation", local + "mut Vector<u32> view = Prepare(dst, sync);" + view, False),
        ("branched alias read", local + chosen + graph + "caller[0u] = view[0u];" + sync, False),
        ("branched alias resize", local + chosen + graph + "view.resize(16u);" + sync, False),
        ("branched alias helper read", local + chosen + graph + "Inspect(view);" + sync, False),
        ("branched destination read", local + chosen + view + "dst[0u] = 7u;" + sync, False),
        ("returned reference", local + "mut Vector<u32> view = HostBuffer(dst);" + view, False),
        ("returned caller reference", "mut Vector<u32> view = HostBuffer(caller);" + view, True),
        ("returned span", local + "mut Span<u32> full(dst); mut Span<u32> view = HostView(full);" + view, False),
        ("returned member", "Container storage; mut Vector<u32> view = storage.host();" + view, False),
        ("returned field", "Container storage; mut Vector<u32> view = Field(storage);" + view, False),
        ("host launch bound", local + graph + "gpu_for(scope, u32 i = 0u; i < dst[0u]; ++i){ caller[i] = i; }" + sync, False),
        ("host launch start", local + graph + "gpu_for(scope, u32 i = dst[0u]; i < 4u; ++i){ caller[i] = i; }" + sync, False),
        ("host threshold", local + graph + "[cpu_threshold(dst[0u])] gpu_for(scope, u32 i = 0u; i < 4u; ++i){ caller[i] = i; }" + sync, False),
        ("pending reduction capture", reduction + "gpu_for(scope, u32 i = 0u; i < 4u; ++i){ caller[i] = total; }" + sync, False),
        ("drained reduction capture", reduction + sync + "gpu_for(scope, u32 i = 0u; i < 4u; ++i){ caller[i] = total; }" + sync, True),
        ("gpu resident reuse", local + graph + "gpu_for(scope, u32 i = 0u; i < 4u; ++i){ caller[i] = dst[i]; }" + sync, True),
        ("parallel read", local + graph + "parallel read { caller[0u] = dst[0u]; } wait(read);" + sync, False),
        ("parallel for read", local + graph + "parallel_for(u32 j = 0u; j < 4u; ++j){ caller[j] = dst[j]; }" + sync, False),
        ("empty republish", local + named + empty_update + continuation, True),
        ("empty nonzero start", local + named + rewrite.replace("i = 0u", "i = 4u") + continuation, True),
        ("dynamic republish", local + named + dynamic_update + continuation, True),
        ("empty republish join", local + named + empty_update + "wait(update); caller[0u] = dst[0u];", True),
        ("empty first and last", local + named.replace("i < 4u", "i < 0u") + empty_update + continuation, True),
        ("range republish", local + named + "gpu_for update(scope, mut u32 item : dst) : fill { item += 1u; }" + continuation, True),
        ("empty republish chain", local + named + empty_update + empty_tail + tail_consumer, True),
        ("dynamic then empty", local + named + dynamic_update + empty_tail + tail_consumer, True),
        ("empty then dynamic", local + named + empty_update + dynamic_tail + tail_consumer, True),
        ("dynamic republish chain", local + named + dynamic_update + dynamic_tail + "wait(tail);", True),
        ("empty multi input", two_producers + both_updates.replace("cast<u32>(sync)", "0u") + both_reads, True),
        ("dynamic multi input", two_producers + both_updates + both_reads, True),
        ("dynamic multi input reversed", two_producers + both_updates.replace("fill, seed", "seed, fill") + both_reads, True),
        ("dynamic unrelated parent", two_producers + both_inputs + both_reads + sync, False),
        ("dynamic unrelated output", two_outputs + named.replace("dst[i] = i;", "dst[i] = i; aux[i] = i;") + dynamic_update + both_reads + sync, False),
        ("empty unrelated target", local + named + empty_update.replace("scope", "other") + continuation + sync, False),
        ("empty unrelated write", local + named + empty_update.replace("dst[i]", "caller[i]") + continuation + sync, False),
        ("dynamic mismatched range", half + named + dynamic_update.replace("dst[i]", "view[i]") + continuation + sync, False),
        ("empty same range", half + slice_write + empty_update.replace("dst[i]", "view[i]") + slice_read, True),
        ("empty equivalent slices", half + "mut Span<u32> piece = full.subspan(4u, 4u);" + slice_write + slice_update + slice_read, True),
        ("empty overlapping slices", half + "mut Span<u32> piece = full.subspan(2u, 4u);" + slice_write + slice_update + slice_read + sync, False),
        ("empty disjoint slices", half + "mut Span<u32> piece = full.first(4u);" + slice_write + slice_update + slice_read + sync, False),
        ("empty early read", local + named + empty_update + "caller[0u] = dst[0u];" + continuation, False),
        ("empty nonzero launch", local + write.replace("i = 0u", "i = 4u"), True),
        ("republished write", local + named + rewrite + continuation, True),
        ("republished join", local + named + rewrite + "wait(update);", True),
        ("republished early read", local + named + rewrite + "caller[0u] = dst[0u];" + continuation, False),
        ("unrelated write", local + named + rewrite.replace("dst[i]", "caller[i]") + continuation + sync, False),
        ("unrelated write range", half + named + rewrite.replace("dst[i]", "view[i]") + continuation + sync, False),
        ("same write range", half + slice_write + rewrite.replace("dst[i]", "view[i]") + slice_read, True),
        ("parallel consumer", local + named + "parallel read : fill { caller[0u] = dst[0u]; } wait(read);", True),
        ("cpu dependency joins", local + named + "parallel prep : fill {}" + dependent.replace(": fill", ": prep"), True),
        ("direct dependency joins", local + named + dependent.replace("scope", "cmd") + "cmd.applyPendingWriteBacks();", True),
        ("graph dependency alone", local + named + dependent + sync, False),
        ("host lambda copy", local + graph + capture + sync, False),
        ("host lambda drained", local + graph + sync + capture, True),
        ("lambda reads before sync", local + by_reference + graph + "read();" + sync, False),
        ("lambda reads after sync", local + by_reference + graph + sync + "read();", True),
        ("lambda stage local", local + stage_lambda + "stage(dst);", False),
        ("lambda stage caller", local + stage_lambda + "stage(caller);", True),
        ("lambda stage capture", local + stage_capture + "stage();", False),
        ("lambda stage sync", local + stage_capture + "stage();" + sync, True),
        ("copied stage", local + stage_capture + "auto copy = stage; copy();", False),
        ("copied stage synced", local + stage_capture + "auto copy = stage; copy();" + sync, True),
        ("copied reader", local + by_reference + "auto copy = read; auto again = copy;" + graph + "again();" + sync, False),
        ("copied reader drained", local + by_reference + "auto copy = read;" + graph + sync + "copy();", True),
        ("arbitrary lambda result", local + stage_flag + "if(stage()){ " + sync + " }", False),
        ("uninvoked stage", local + stage_capture, True),
        ("empty loop", local + "for(u32 i = 0u; i < 0u; ++i){" + graph + "}", True),
        ("empty loop read", local + graph + "for(u32 i = 4u; i < 1u; ++i){ caller[i] = dst[i]; }" + sync, True),
        ("inclusive loop read", local + graph + "for(u32 i = 1u; i <= 1u; ++i){ caller[i] = dst[i]; }" + sync, False),
        ("dead short circuit launch", local + "const b8 ok = false && GpuDispatch(cmd, Fill, 4u, dst);", True),
        ("short circuit sync", local + graph + "const b8 ok = true && scope.executeAndSync();", True),
        ("skipped sync", local + graph + "const b8 ok = true || scope.executeAndSync();", False),
        ("inline dispatch access", local + "const b8 ok = " + dispatch + " && dst[0u] == 0u;" + apply, False),
        ("inline dispatch sync", local + "const b8 ok = " + dispatch + " && " + apply, True),
        ("inline dispatch skipped sync", local + "const b8 ok = " + dispatch + " || " + apply, False),
        ("inline dispatch nested", local + "const b8 ok = sync && " + dispatch + " && " + apply, True),
        ("inline optional access", local + "const b8 ok = " + optional + " && dst[0u] == 0u;" + sync, False),
        ("inline optional sync", local + "const b8 ok = !" + optional + " || " + sync, True),
        ("stored dispatch sync", local + direct + "const b8 ok = queued && " + apply, True),
        ("mutable dispatch guard", local + mutable_direct + guard, True),
        ("mutable dispatch sync", local + mutable_direct + "const b8 ok = queued && " + apply, True),
        ("mutable optional guard", local + mutable_graph + "if(task.has_value()){ " + sync + " }", True),
        ("delayed dispatch guard", local + mutable_direct + "u32 n = 0u;" + unrelated + guard, True),
        ("delayed dispatch sync", local + mutable_direct + observe_status + "const b8 ok = !queued || " + apply, True),
        ("delayed optional guard", local + mutable_graph + unrelated + graph_guard, True),
        ("delayed optional reset", local + mutable_graph + "task.reset();" + graph_guard, False),
        ("saved optional status", local + saved_graph + unrelated + accepted_guard, True),
        ("saved optional reset source", local + saved_graph + "task.reset();" + accepted_guard, True),
        ("saved optional reset copy", local + saved_graph + "accepted = false;" + accepted_guard, False),
        ("saved optional reset before copy", local + mutable_graph + "task.reset(); b8 accepted = task.has_value();" + accepted_guard, False),
        ("saved optional negation", local + graph + "const b8 failed = !task.has_value(); if(failed){ return; }" + sync, True),
        ("saved optional unrelated value", local + mutable_graph + "b8 accepted = sync;" + accepted_guard, False),
        ("saved dispatch status", local + mutable_direct + "b8 accepted = queued; queued = false; if(accepted){ " + apply + " }", True),
        ("saved dispatch reset copy", local + mutable_direct + "b8 accepted = queued; ResetStatus(accepted); if(accepted){ " + apply + " }", False),
        ("delayed status read", local + mutable_direct + observe_status + guard, True),
        ("delayed status mut", local + mutable_direct + "ResetStatus(queued);" + guard, False),
        ("delayed status out", local + mutable_direct + "OutputStatus(queued);" + guard, False),
        ("delayed alias read", local + mutable_direct + alias_status + "ObserveStatus(status);" + guard, True),
        ("delayed alias guard", local + mutable_direct + alias_status + guard.replace("queued", "status"), True),
        ("delayed alias mutation", local + mutable_direct + alias_status + "status = false;" + guard, False),
        ("delayed alias helper", local + mutable_direct + alias_status + "ResetStatus(status);" + guard, False),
        ("delayed lambda mutation", local + mutable_direct + "auto reset = lambda[mut queued]() -> void { queued = false; }; reset();" + guard, False),
        ("delayed status branch", local + mutable_direct + "if(sync){" + unrelated + "}else{" + observe_status + "}" + guard, True),
        ("delayed status branch mutation", local + mutable_direct + "if(sync){ queued = false; }" + guard, False),
        ("delayed status drained branch", local + mutable_direct + "if(sync){ queued = false;" + apply + "}" + guard, True),
        ("delayed status drained else", local + mutable_direct + "if(sync){" + unrelated + "}else{ queued = false;" + apply + "}" + guard, True),
        ("delayed status nested", local + mutable_direct + "if(sync){" + guard + "}else{" + guard + "}", True),
        ("delayed status loop", local + mutable_direct + repeat + unrelated + "}" + guard, True),
        ("delayed status loop mutation", local + mutable_direct + repeat + "queued = false; }" + guard, False),
        ("delayed status dead mutation", local + mutable_direct + "while(false){ queued = false; }" + guard, True),
        ("delayed status join", local + mutable_direct + "parallel bg {" + unrelated + "} wait(bg);" + guard, True),
        ("delayed status join mutation", local + mutable_direct + "parallel bg { queued = false; } wait(bg);" + guard, False),
        ("overwritten dispatch result", local + mutable_direct + "queued = false; if(queued){ " + apply + " }", False),
        ("inline overwrite before guard", local + mutable_direct + "if((queued = false) || queued){ " + apply + " }", False),
        ("stored optional sync", local + graph + "const b8 ok = task.has_value() && " + sync, True),
        ("guarded access", local + graph + "if(sync && scope.executeAndSync()){ caller[0u] = dst[0u]; }" + sync, True),
        ("unguarded access", local + graph + "if(sync || scope.executeAndSync()){ caller[0u] = dst[0u]; }" + sync, False),
        ("dead branch", local + "if(false){" + graph + "}", True),
        ("constant sync", local + graph + "if(true){" + sync + "}", True),
        ("dead read", local + graph + "while(false){ return; }" + sync, True),
        ("disjoint at", half + view + "caller[0u] = full.at(0u);" + sync, True),
        ("overlapping at", half + view + "caller[0u] = full.at(5u);" + sync, False),
        ("stage helper", local + "Stage(scope, dst);", False),
        ("empty helper", local + "StageCount(scope, dst, 0u);", True),
        ("nonempty helper", local + "StageCount(scope, dst, 1u);", False),
        ("empty loop helper", local + "StageLoop(scope, dst, 0u);", True),
        ("nonempty loop helper", local + "StageLoop(scope, dst, 1u);", False),
        ("nested stage helper", local + "ForwardStage(scope, dst);", False),
        ("method stage helper", local + "Writer w; w.stage(scope, dst);", False),
        ("stage and drain helpers", local + "ForwardStage(scope, dst); Drain(scope);", True),
        ("stage and wrong drain", local + "Stage(scope, dst); Drain(other);", False),
        ("helper resize", local + graph + "Grow(dst);" + sync, False),
        ("helper unrelated resize", local + graph + "Grow(caller);" + sync, True),
        ("helper read", local + auto + "Inspect(dst);" + sync, False),
        ("helper drained", local + auto + "Drain(scope); Inspect(dst);", True),
        ("host write", local + graph + "dst[0u] = 17u;" + sync, False),
        ("host read", local + auto + "caller[0u] = dst[0u];" + sync, False),
        ("host front", local + auto + "caller[0u] = dst.front();" + sync, False),
        ("host back", local + auto + "caller[0u] = dst.back();" + sync, False),
        ("host pointer", local + write + "auto p = dst.data();" + sync, False),
        ("host size", local + auto + "const usize n = dst.size();" + sync, True),
        ("host copy", local + graph + "Vector<u32> copy = dst;" + sync, False),
        ("host assignment", local + graph + "caller = dst;" + sync, False),
        ("host iteration", local + graph + "for(const u32 item : dst){ caller[0u] = item; }" + sync, False),
        ("explicit CPU run", local + graph + "GpuRunCpu(Fill, 4u, dst);" + sync, False),
        ("disjoint index", half + view + "caller[0u] = dst[3u];" + sync, True),
        ("overlapping index", half + view + "caller[0u] = dst[4u];" + sync, False),
        ("overlapping alias", half + view + "full[6u] += 1u;" + sync, False),
        ("outliving host vector", local + write, False),
        ("early destruction", "GpuGraphComputeScope own;" + local + write.replace("scope", "own"), False),
        ("async flush", local + write + "scope.flushAsync();", False),
        ("other scope", local + write + "other.executeAndSync();", False),
        ("sync before launch", local + "scope.executeAndSync();" + write, False),
        ("conditional sync", local + write + "if(sync){ scope.executeAndSync(); }", False),
        ("early return", local + write + "if(sync){ return; } scope.executeAndSync();", False),
        ("both branches sync", local + write + "if(sync){ scope.executeAndSync(); }else{ scope.executeAndSync(); }", True),
        ("nested local", "{" + local + write + "} scope.executeAndSync();", False),
        ("range", local + "gpu_for(scope, mut u32 x : dst){ x += 1u; }", False),
        ("scalar reduction", "u32 total = 0u; gpu_for(scope, u32 i = 0u; i < 4u; ++i){ total += i; }", False),
        ("graph", local + graph, False),
        ("automatic", local + auto, False),
        ("direct automatic", local + auto.replace("scope", "cmd"), False),
        ("pass", local + graph.replace("scope", "pass"), False),
        ("local span", local + "Span<u32> view(dst);" + graph.replace("dst", "view"), False),
        ("direct dispatch", local + direct, False),
        ("direct zero", local + direct.replace("4u", "0u"), True),
        ("direct applies", local + direct + "if(!queued){ return; } cmd.applyPendingWriteBacks();", True),
        ("direct loop", local + write.replace("scope", "cmd"), False),
        ("direct loop applies", local + write.replace("scope", "cmd") + "cmd.applyPendingWriteBacks();", True),
        ("batch finish", local + batch, False),
        ("batch applies", local + batch + "pass.applyPendingWriteBacks();", True),
        ("batch premature apply", local + recording + "pass.applyPendingWriteBacks(); batch.finish();", False),
        ("batch conditional finish", local + recording + "if(sync){ batch.finish(); } pass.applyPendingWriteBacks();", False),
        ("batch checked finish", local + recording + "if(!batch.finish()){ return; } pass.applyPendingWriteBacks();", True),
        ("mutable batch finish", local + finish + finish_guard, True),
        ("delayed batch finish", local + finish + unrelated + finish_guard, True),
        ("delayed batch reset", local + finish + "ResetStatus(done);" + finish_guard, False),
        ("saved batch status", local + finish + "const b8 accepted = done; done = false;" + finish_guard.replace("done", "accepted"), True),
        ("saved batch reset", local + finish + "b8 accepted = done; accepted = false;" + finish_guard.replace("done", "accepted"), False),
        ("batch other pass", local + batch + "cmd.applyPendingWriteBacks();", False),
        ("subspan", local + "mut Span<u32> full(dst); mut Span<u32> view = full.subspan(0u, 4u);" + view, False),
        ("temporary subspan", local + "Span<u32> view = Span<u32>(dst).subspan(0u, 4u);" + view, False),
        ("data pointer", local + "mut Span<u32> view(dst.data(), dst.size());" + view, False),
        ("local pointer", local + "auto ptr = dst.data(); mut Span<u32> view(ptr, dst.size());" + view, False),
        ("pointer offset", "Vector<u32> dst(8u, 0u); mut Span<u32> view(dst.data() + 1u, 4u);" + view, False),
        ("derived pointer resize", "Vector<u32> dst(8u, 0u); auto p = dst.data(); mut Span<u32> view(p + 1u, 4u);" + view + "dst.resize(16u);" + sync, False),
        ("caller pointer offset", "auto p = caller.data() + 1u; mut Span<u32> view(p, 4u);" + view, True),
        ("caller pointer", "auto ptr = caller.data(); mut Span<u32> view(ptr, caller.size());" + view, True),
        ("resize", local + graph + "dst.resize(8u);" + sync, False),
        ("reserve", local + direct + "dst.reserve(8u); cmd.applyPendingWriteBacks();", False),
        ("clear alias", local + "mut Vector<u32> alias = dst;" + write + "alias.clear();" + sync, False),
        ("drained resize", local + graph + sync + "dst.resize(8u);", True),
        ("resize unrelated", local + graph + "caller.resize(8u);" + sync, True),
        ("loop return", local + graph + "while(sync){ return; }" + sync, False),
        ("continue", repeat + local + graph + "if(sync){ continue; }" + sync + "}", False),
        ("drain outside", local + repeat + graph + "if(sync){ continue; }}" + sync, True),
        ("reallocate next iteration", local + repeat + "dst.resize(4u);" + graph + "}" + sync, False),
        ("switch return", local + graph + switch + "return; default: break; }" + sync, False),
        ("switch drained", local + graph + switch + sync + "break; default: " + sync + "break; }", True),
        ("local scope drains first", local + "GpuGraphComputeScope own;" + write.replace("scope", "own"), True),
        ("scope sync", local + write + "scope.executeAndSync();", True),
        ("graph sync", local + graph + "if(!scope.executeAndSync()){ return; }", True),
        ("automatic sync", local + auto + "scope.executeAndSync();", True),
        ("failed dispatch", local + graph + "if(!task.has_value()){ return; } scope.executeAndSync();", True),
        ("accepted dispatch", local + graph + "if(task.has_value()){ scope.executeAndSync(); }", True),
        ("pass applies", local + graph.replace("scope", "pass") + "pass.applyPendingWriteBacks();", True),
        ("named task", local + named + "wait(fill);", True),
        ("both producers joined", two_producers + "wait(seed, fill); caller[0u] = dst[0u] + aux[0u];", True),
        ("only one joined", two_producers + "wait(seed); caller[0u] = dst[0u];" + sync, False),
        ("joined consumer", local + named + "parallel next : fill {} parallel last : next {} wait(last);", True),
        ("unrelated join", local + named + "parallel otherTask {} wait(otherTask);", False),
        ("outer destination", local + "if(sync){" + write + "} scope.executeAndSync();", True),
        ("caller lifetime", write.replace("dst", "caller"), True),
        ("borrowed span", "Span<u32> dst(caller);" + graph, True),
        ("read only", local + "gpu_for(scope, u32 i = 0u; i < 4u; ++i){ caller[i] = dst[i]; }", True),
    ):
        source = out / (case.replace(" ", "_") + ".adhd")
        source.write_text(
            common + "void Run(mut GpuGraphComputeScope scope, mut GpuGraphComputeScope other, "
            "mut GpuGraphComputePass pass, mut GpuKernelCommandContext cmd, mut Container firstBox, "
            "mut Container secondBox, mut Vector<u32> caller, const b8 sync){\n"
            + body + "\n}\n",
            encoding="utf-8",
        )
        result = run_adhd_compiler(
            compiler, ["--input", source, "--output", out], cwd=out, expect_ok=valid, context=case,
        )
        if not valid and "GPU write-back may outlive local" not in result.stdout + result.stderr:
            raise AssertionError(f"missing host write-back lifetime diagnostic for {case}\n{result.stdout}\n{result.stderr}")


    for target in ("scope", "cmd"):
        source = out / f"producer_order_{target}.adhd"
        source.write_text(
            common + "void Run(mut GpuGraphComputeScope scope, mut GpuKernelCommandContext cmd, mut Vector<u32> data){\n"
            "    u32 preparedCount = 0u;\n"
            "    gpu_for seed(scope, u32 i = 0u; i < 4u; ++i){ data[i] = i; }\n"
            "    parallel prep : seed { preparedCount = 3u; }\n"
            "    parallel finish : prep { preparedCount += 1u; }\n"
            f"    gpu_for consume({target}, u32 i = 0u; i < preparedCount; ++i) : finish, seed {{ data[i] += 1u; }}\n"
            "    scope.executeAndSync();\n}\n",
            encoding="utf-8",
        )
        run_adhd_compiler(compiler, ["--input", source, "--output", out], cwd=out, expect_ok=True, context=source.stem)
        emitted = "".join((out / (source.name + suffix)).read_text(encoding="utf-8") for suffix in (".cpp", ".h"))
        wait = emitted.index("s_AdhdTaskScheduler.wait(__adhd_task_finish)")
        assert emitted.index(".flushAsync();") < wait < emitted.index("GpuForTripCount<u32>(0u, preparedCount,")
        assert "addTaskDependency(__adhd_gpu_task_seed)" not in emitted

    helpers = out / "write_back_helpers.adhd"
    helpers.write_text(common, encoding="utf-8")
    for case, body, valid in (
        ("imported choice", local + "Vector<u32> tmp(4u, 0u); mut Vector<u32> view = Choose(tmp, dst, tmp.empty());" + view, False),
        ("imported alias", local + "mut Vector<u32> view = HostBuffer(dst);" + view, False),
        ("imported stage", local + "ForwardStage(scope, dst);", False),
        ("imported resize", local + graph + "Grow(dst);" + sync, False),
        ("imported nested resize", local + graph + "GrowAgain(dst);" + sync, False),
        ("imported nested read", local + graph + "Inspect(dst);" + sync, False),
        ("imported sync", local + "ForwardStage(scope, dst); Drain(scope);", True),
    ):
        source = out / (case.replace(" ", "_") + ".adhd")
        source.write_text(
            '#include "write_back_helpers.adhd"\nvoid Run(mut GpuGraphComputeScope scope){' + body + "}\n",
            encoding="utf-8",
        )
        result = run_adhd_compiler(
            compiler, ["--input", source, "--output", out, "-I", out], cwd=out, expect_ok=valid, context=case,
        )
        if not valid:
            assert "GPU write-back may outlive local" in result.stdout + result.stderr, case

    blend = "GpuGraphDispatch(scope, Blend, 4u, left, view);"
    loop = "gpu_for(scope, u32 i = 0u; i < 4u; ++i){ view[i] += left[i]; }"
    for case, left, operation, valid in (
        ("whole and subspan", "full", blend, False),
        ("overlap", "full.subspan(1u, 4u)", blend, False),
        ("disjoint", "full.subspan(0u, 4u)", blend, True),
        ("overlap loop", "full.subspan(2u, 4u)", loop, False),
        ("disjoint loop", "full.subspan(0u, 4u)", loop, True),
        ("dynamic", "full.subspan(offset, 4u)", blend, True),
        ("dynamic loop", "full.subspan(offset, 4u)", loop, True),
    ):
        source = out / (case.replace(" ", "_") + ".adhd")
        source.write_text(
            common + "void Run(mut GpuGraphComputeScope scope, const usize offset){"
            + half + "mut Span<u32> left = " + left + ";" + operation + sync + "}\n",
            encoding="utf-8",
        )
        result = run_adhd_compiler(
            compiler, ["--input", source, "--output", out], cwd=out, expect_ok=valid, context=case,
        )
        if not valid:
            assert "aliased GPU resource" in result.stdout + result.stderr
        else:
            emitted = "".join((out / (source.name + suffix)).read_text(encoding="utf-8") for suffix in (".cpp", ".h"))
            assert ("AdhdLaunchOverlaps" in emitted) == case.startswith("dynamic"), case

    resources = """
class Inner{ public Array<GpuSpan<u32>, 2u> words; }
class Outer{ public Inner inner; public GpuRWRawBuffer raw; }
class GpuOwnedDualTexture2D<T>{
    private GpuTexture2D<T> m_srv;
    public GpuTexture2D<T> gpuSrv()const{ return this.m_srv; }
}
class Constants{ public u32 value = 0u; }
[gpu_kernel(4)]
void CopyTex(const GpuTexture2D<f32x4> src, mut GpuRWTexture2D<f32x4> dst){}
[gpu_kernel(4)]
void CopyConstants(const GpuConstant<Constants> src, mut GpuSpan<u32> dst){}
[gpu_kernel(4)]
void Nested(mut Outer state, const GpuSpan<u32> other){
    state.inner.words[0u][GpuIndex()] = other[GpuIndex()];
}
[gpu_kernel(4)]
void Single(mut Outer state){ state.inner.words[0u][GpuIndex()] = 1u; }
"""
    for case, body, marker in (
        ("managed_texture", "GpuGraphDispatch(scope, CopyTex, 4u, src, texture);", "__adhd_arg_3, __adhd_arg_4"),
        ("managed_texture_alias", "GpuGraphDispatch(scope, CopyTex, 4u, texture.gpuSrv(), texture);", None),
        ("cpu_texture", "GpuRunCpu(CopyTex, 4u, cpuIn, cpuOut);", "__adhd_arg_2, __adhd_arg_3"),
        ("constant_buffer", "GpuGraphDispatch(scope, CopyConstants, 4u, constants, dest);", "__adhd_arg_3, __adhd_arg_4"),
        ("nested", "GpuGraphDispatch(scope, Nested, 4u, state, other);", "__adhd_arg_4, false"),
        ("aggregate", "GpuGraphDispatch(scope, Single, 4u, state);", "__adhd_arg_3.inner.words[1], true"),
        ("aggregate_loop", "gpu_for(scope, u32 i = 0u; i < 4u; ++i){ state.inner.words[1u][i] = other[i]; }", "__adhd_gf_raw_0.inner.words[1], true"),
        ("nested_alias", "GpuGraphDispatch(scope, Nested, 4u, state, state.inner.words[1u]);", None),
        ("indirect", "gpu_for(scope, indirect(other, 0u), u32 i){ dest[i] = i; }", "__adhd_gf_indirect, __adhd_gf_raw_"),
        ("indirect_alias", "gpu_for(scope, indirect(dest, 0u), u32 i){ dest[i] = i; }", None),
    ):
        source = out / (case + ".adhd")
        source.write_text(
            common + resources + "void Run(mut GpuGraphComputeScope scope, mut Outer state, "
            "const GpuTexture2D<f32x4> src, mut GpuOwnedDualTexture2D<f32x4> texture, const GpuConstant<Constants> constants, "
            "const GpuCpuTexture2D<f32x4> cpuIn, mut GpuCpuTexture2D<f32x4> cpuOut, "
            "const GpuSpan<u32> other, mut GpuSpan<u32> dest){" + body + "}\n",
            encoding="utf-8",
        )
        result = run_adhd_compiler(
            compiler, ["--input", source, "--output", out], cwd=out, expect_ok=marker is not None, context=case,
        )
        if marker is None:
            assert "aliased GPU resource" in result.stdout + result.stderr, case
        else:
            emitted = "".join((out / (source.name + suffix)).read_text(encoding="utf-8") for suffix in (".cpp", ".h"))
            assert "AdhdLaunchOverlaps" in emitted and marker in emitted, case

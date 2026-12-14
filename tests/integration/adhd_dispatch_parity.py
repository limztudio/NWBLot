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
void Add<T>(mut GpuSpan<T> dst, in T delta){
    const u32 i = GpuIndex();
    dst[i] += delta;
}

gpu_instantiate Add<u32>;

class VertexOut{
    [semantic("SV_Position")] public f32x4 position = f32x4(0.0f);
}

class CopyPipe{
    public VertexOut vertex(in f32 bias){
        VertexOut v;
        v.position = f32x4(bias, 0.0f, 0.0f, 1.0f);
        return v;
    }
    [numthreads(4)]
    public void compute(in GpuSpan<u32> src, out GpuSpan<u32> dst){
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
void RequireViews(in GpuTextureCube<f32x4> tex, in GpuAccelStruct accel){}

[gpu_kernel(32)]
void ShaderOnly(mut GpuSpan<f32> dst){
    CoopVec<f32, 4> v;
    v.fill(1.0f);
    dst[GpuIndex()] = v[0];
}

class Launch{
    public b8 add(mut DispatchCmd cmd, mut Span<u32> dst, in u32 count){
        return GpuDispatchAuto(cmd, Add<u32>, count, dst, 1u);
    }
    public b8 generic<T>(mut DispatchCmd cmd, mut Span<T> dst, in T delta){
        return GpuDispatchAuto(cmd, Add<T>, 4u, dst, delta);
    }
    public b8 defaultMode(mut DispatchCmd cmd, mut GpuDualSpan<u32> dst){
        return GpuDispatchAutoVariant(cmd, Add<u32>, Add<u32>::Mode::V0, 4u, dst, 2u);
    }
    public b8 alternateMode(mut DispatchCmd cmd, mut GpuDualSpan<u32> dst){
        return GpuDispatchAutoVariant(cmd, Add<u32>, Add<u32>::Mode::V1, 4u, dst, 2u);
    }
    public b8 copy(mut DispatchCmd cmd, in Span<u32> src, mut Span<u32> dst){
        return GpuDispatchAuto(cmd, CopyPipe, 4u, 0.0f, src, dst);
    }
    public b8 fixed(mut DispatchCmd cmd, mut Span<u32> dst, in u32 count){
        return GpuDispatchAuto(cmd, Fixed, count, dst);
    }
    public b8 views(mut DispatchCmd cmd, in GpuDualTextureCube<f32x4> tex, in GpuDualAccelStruct accel){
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
    for entry in ("CopyPipe_compute", add_entry.group(1)):
        compile_slang_spirv(compiler, shader, "compute", entry, emit_directly=True)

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
    ::u32 values[4]{};
    ::Span<::u32> dst(values, 4u);
    ::GpuSpan<::u32> handle(9u, 4u, 0u);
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
    assert(launch.views(cmd, tex, accel));
    assert(cmd.dispatches == 7u);
    accel.cpu = {};
    assert(launch.views(cmd, tex, accel));
    assert(cmd.dispatches == 8u);
    accel.cpu = ::GpuCpuAccelStruct(::Span<const ::GpuCpuAccelTriangle>(&triangle, 1u));
    tex.cpu = {};
    assert(launch.views(cmd, tex, accel));
    assert(cmd.dispatches == 9u);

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
"""
    write = "gpu_for(scope, u32 i = 0u; i < 4u; ++i){ dst[i] = i; }"
    local = "Vector<u32> dst(4u, 0u);"
    graph = "const auto task = GpuGraphDispatch(scope, Fill, 4u, dst);"
    auto = "const auto task = GpuDispatchAuto(scope, Fill, 4u, dst);"
    direct = "const b8 queued = GpuDispatch(cmd, Fill, 4u, dst);"
    recording = "GpuGraphComputeBatch batch(pass);" + graph.replace("scope", "batch")
    batch = recording + "batch.finish();"
    sync = "scope.executeAndSync();"
    view = graph.replace("dst", "view")
    repeat = "for(u32 j = 0u; j < 2u; ++j){"
    switch = "switch(cast<u32>(sync)){ case 1u: "
    for case, body, valid in (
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
        ("named task", local + write.replace("gpu_for(", "gpu_for fill(") + "wait(fill);", True),
        ("joined consumer", local + write.replace("gpu_for(", "gpu_for fill(") + "parallel next : fill {} parallel last : next {} wait(last);", True),
        ("unrelated join", local + write.replace("gpu_for(", "gpu_for fill(") + "parallel otherTask {} wait(otherTask);", False),
        ("outer destination", local + "if(sync){" + write + "} scope.executeAndSync();", True),
        ("caller lifetime", write.replace("dst", "caller"), True),
        ("borrowed span", "Span<u32> dst(caller);" + graph, True),
        ("read only", local + "gpu_for(scope, u32 i = 0u; i < 4u; ++i){ caller[i] = dst[i]; }", True),
    ):
        source = out / (case.replace(" ", "_") + ".adhd")
        source.write_text(
            common + "void Run(mut GpuGraphComputeScope scope, mut GpuGraphComputeScope other, "
            "mut GpuGraphComputePass pass, mut GpuKernelCommandContext cmd, mut Vector<u32> caller, in b8 sync){\n"
            + body + "\n}\n",
            encoding="utf-8",
        )
        result = run_adhd_compiler(
            compiler, ["--input", source, "--output", out], cwd=out, expect_ok=valid, context=case,
        )
        if not valid and "GPU write-back may outlive local" not in result.stdout + result.stderr:
            raise AssertionError(f"missing host write-back lifetime diagnostic for {case}\n{result.stdout}\n{result.stderr}")

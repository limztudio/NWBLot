import pathlib
import re


def run_generic_dependency_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    from adhd_compiler_cli_tests import compile_and_run_cxx, compile_slang_spirv, run_adhd_compiler

    source = root / "generic_dependencies.adhd"
    source.write_text(
        """f32 Error(const f32 f){ return cast<f32>(f * 1.0000000000000002 - f); }

class Entry{
    public f32 x;
    public Entry(){ this.x = Error(1.0f); }
}

class Narrow{ public f32 x = 3.0f; }
class Box<T>{ public T x; }

Box<U> GetBox<U>(){
    Box<U> v;
    return v;
}

U GetValue<U>(const U seed){
    Array<U, 2u> v;
    return v[0u];
}

U Make<U>(){ return U(); }

class Reader{
    public u32 slot = 0u;
    public T read<T>()const{
        Array<T, 2u> values;
        return values[this.slot];
    }
    public f32 sample<T>()const{
        Array<T, 2u> values;
        return values[this.slot].x;
    }
}

class Factory<U>{
    public Reader reader;
    public U create()const{
        return this.reader.read<U>();
    }
}

type EntryPair = Array<Entry, 2u>;
type Offset = Narrow;

EntryPair MakePair<T>(){
    Array<T, 2u> values;
    return values;
}

Entry MakeEntry<T>(const Offset offset){
    Array<T, 2u> values;
    Entry result = values[0u];
    result.x *= offset.x;
    return result;
}

VectorSingle MakeSample<T>(){
    Array<T, 2u> values;
    return VectorSingle(values[0u].x);
}

f32 ReadStored(){
    const f32x4 sample = MakeSample<Entry>();
    return sample.x;
}

f32 ReadSample(){
    Reader reader;
    return reader.sample<Entry>();
}

Entry ReadMember(){
    Factory<Entry> factory;
    return factory.create();
}

[gpu_kernel(1)]
void LoadBox<T>(mut GpuSpan<f32> dst){
    dst[0u] = GetBox<T>().x.x;
}

gpu_instantiate LoadBox<Entry>;
gpu_instantiate LoadBox<Narrow>;

[gpu_kernel(1)]
void LoadArray(const GpuSpan<Entry> src, mut GpuSpan<f32> dst){
    dst[0u] = GetValue(src[0u]).x;
}

[gpu_kernel(1)]
void LoadTemporary(mut GpuSpan<f32> dst){
    dst[0u] = Make<Box<Entry>>().x.x;
}

[gpu_kernel(1)]
void LoadMember(mut GpuSpan<f32> dst){
    dst[0u] = ReadMember().x;
    dst[1u] = ReadSample();
    dst[2u] = MakePair<Entry>()[0u].x;
    Offset offset;
    dst[3u] = MakeEntry<Entry>(offset).x;
    dst[4u] = ReadStored();
}
""",
        encoding="utf-8",
    )
    run_adhd_compiler(
        compiler, ["--input", source, "--output", root, "--namespace", "NWB::Generic"],
        cwd=root, expect_ok=True, context="generic helper default constructor dependencies",
    )
    shader = root / "generic_dependencies.adhd.slangi"
    entries = re.findall(r"void (LoadBox__\w+|LoadArray|LoadTemporary|LoadMember)\(", shader.read_text(encoding="utf-8"))
    if len(entries) != 5:
        raise AssertionError(f"expected two specialized kernels and three ordinary kernels, got {entries}")
    for entry in entries:
        asm_path, _ = compile_slang_spirv(
            compiler, shader, "compute", entry, target="spirv-asm", out_path=root / f"{entry}.spvasm",
            emit_directly=True, profile="spirv_1_5",
        )
        asm = asm_path.read_text(encoding="utf-8")
        if entry.startswith("LoadBox__Narrow__"):
            if "OpCapability Float64" in asm or not re.search(r"OpConstant %float 3\b", asm):
                raise AssertionError("narrow specialization lost its field default or inherited Float64")
        elif "OpFMul %double" not in asm:
            raise AssertionError(f"{entry} lost its default constructor arithmetic")

    driver = root / "generic_dependencies.cpp"
    driver.write_text(
        """#include "generic_dependencies.adhd.h"
#include <cassert>

int main(){
    using namespace NWB::Generic;
    static_assert(LoadBoxGpuKernel<Entry>::s_NeedsFloat64);
    static_assert(!LoadBoxGpuKernel<Narrow>::s_NeedsFloat64);
    static_assert(LoadArrayGpuKernel::s_NeedsFloat64);
    static_assert(LoadTemporaryGpuKernel::s_NeedsFloat64);
    static_assert(LoadMemberGpuKernel::s_NeedsFloat64);
    f32 dst[5]{};
    LoadBoxGpuKernel<Entry>::RunCpu(1u, Span<f32>(dst, 1u));
    assert(dst[0u] == 0x1p-52f);
    LoadBoxGpuKernel<Narrow>::RunCpu(1u, Span<f32>(dst, 1u));
    assert(dst[0u] == 3.0f);
    LoadTemporaryGpuKernel::RunCpu(1u, Span<f32>(dst, 1u));
    assert(dst[0u] == 0x1p-52f);
    dst[0u] = 0.0f;
    LoadMemberGpuKernel::RunCpu(1u, Span<f32>(dst, 5u));
    assert(dst[0u] == 0x1p-52f && dst[1u] == 0x1p-52f);
    assert(dst[2u] == 0x1p-52f && dst[3u] == 3.0f * 0x1p-52f);
    assert(dst[4u] == 0x1p-52f);
    Entry seed;
    seed.x = 0.0f;
    LoadArrayGpuKernel::RunCpu(1u, Span<const Entry>(&seed, 1u), Span<f32>(dst, 1u));
    assert(dst[0u] == 0x1p-52f);
}
""",
        encoding="utf-8",
    )
    compile_and_run_cxx(
        [driver, root / "generic_dependencies.adhd.cpp"], root, root / "generic_dependencies.exe",
        cwd=root, label="generic helper default constructor dependencies",
    )

    invalid = root / "missing_default.adhd"
    for body, diagnostic in (
        ("Box<U> v; return v;", "uninitialized variable declaration"),
        ("return Box<U>();", "aggregate requires default-constructible members"),
    ):
        invalid.write_text(
            "class Item{ public f32 x; public Item(const f32 value){ this.x = value; } }\n"
            "class Box<T>{ public T x; }\n"
            f"Box<U> GetBox<U>(){{ {body} }}\n"
            "[gpu_kernel(1)] void Load(mut GpuSpan<f32> dst){ dst[0u] = GetBox<Item>().x.x; }\n",
            encoding="utf-8",
        )
        result = run_adhd_compiler(
            compiler, ["--input", invalid, "--output", root], cwd=root, expect_ok=False,
            context="non-default-constructible generic member",
        )
        if diagnostic not in result.stdout + result.stderr:
            raise AssertionError(f"expected {diagnostic} for {body}\n{result.stdout}\n{result.stderr}")

    provider = root / "injected_provider.adhd"
    provider.write_text(
        "class Provider{\n"
        "    public f32 value;\n"
        "    public Provider(){ this.value = cast<f32>(GpuLocalIndex()); }\n"
        "    public Provider(const f32 value){ this.value = value; }\n"
        "}\n",
        encoding="utf-8",
    )
    injected = root / "injected_kernel.adhd"
    injected.write_text(
        "[gpu_kernel(4)]\n"
        "void Injected<T>(mut GpuSpan<f32> dst){\n"
        "    const T local = T();\n"
        "    const T offset = T(1.0f);\n"
        "    dst[GpuIndex()] = local.value + offset.value;\n"
        "}\n",
        encoding="utf-8",
    )
    run_adhd_compiler(
        compiler, ["--input", injected, "--output", root, "--include-dir", root,
                   "--gpu-instantiate", f"Injected<Provider>@{provider.as_posix()}", "--emit-only-programmatic-gpu"],
        cwd=root, expect_ok=True, context="injected module constructors in a specialized kernel",
    )
    shader = root / "injected_kernel.adhd.slangi"
    entries = re.findall(r"void (Injected__\w+)\(", shader.read_text(encoding="utf-8"))
    if len(entries) != 1:
        raise AssertionError(f"expected one injected kernel, got {entries}")
    asm_path, _ = compile_slang_spirv(
        compiler, shader, "compute", entries[0], target="spirv-asm", out_path=root / "injected_kernel.spvasm",
        emit_directly=True, profile="spirv_1_5",
    )
    if "LocalInvocationId" not in asm_path.read_text(encoding="utf-8"):
        raise AssertionError("injected constructor lost its local invocation index")

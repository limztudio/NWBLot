import pathlib
import subprocess

from .toolchain import (
    REPO_ROOT,
    compile_and_run_cxx,
    compile_slang_spirv,
    resolve_cxx_compiler,
    run_adhd_compiler,
    run_subprocess_captured,
    validate_spirv,
)


def run_layout_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    source = root / "layout.adhd"
    consumer = root / "consumer_layout.adhd"
    output = root / "layout_output"
    source.write_text(
        "namespace_wrapper EXAMPLE_LAYOUT;\n"
        '[cpp_header("<tests/common/probe_opaque.h>"), cpp_name("::ProbeOpaque")] extern void ProbeOpaque();\n'
        "class Entry<T, U>{ public T key; public U value; }\n"
        "class Catalog{ private Vector<u8> bytes; [owner_result] public Vector<u8> snapshot()const{ return this.bytes; } }\n"
        "class Item{ [owner_result] public Vector<u8> read()const{ return Vector<u8>(); } }\n"
        "interface IBacking{ b8 valid()const; } class Backing : IBacking{ public b8 valid()const override{ return true; } } "
        "class Converted{ public Converted(const Backing input){} } type ConvertedAlias = Converted; "
        "void Observe(const Converted v){} void Keep(const borrow ConvertedAlias v){} void KeepBase(const borrow IBacking v){} "
        "void KeepStable(const Backing owner, const ConvertedAlias view){ Observe(owner); Keep(view); KeepBase(owner); }\n"
        "class OutputProbe : IGpuTaskGraphOutputLayerContributor{ "
        "public b8 prepareTaskGraphOutputLayer(const AcquiredPresentationFrame frame)override{ ProbeOpaque(); return frame.valid(); } "
        "public void acceptTaskGraphOutputLayer(const u64 generation, const QueueSubmissionToken token)override; }\n"
        "void OutputProbe::acceptTaskGraphOutputLayer(const u64 generation, const QueueSubmissionToken token){}\n"
        "class Guard : NoCopy{ public Guard(){ ProbeOpaque(); } public ~Guard(){ ProbeOpaque(); } }\n"
        "class CounterRef{ private mut u32 count; public CounterRef(mut u32 count){ this.count = count; } }\n"
        "class Owner{ private u8 first = 0u; private u32 count = 0u; private CounterRef last; "
        "public Owner(){ this.last = CounterRef(this.count); } }\n"
        "[align(4)] class WireHeader{ public u8 tag = 0u; public u32 value = 0u; }\n"
        "[align(4), serialize] class WireField{ public u32 value = 0u; }\n"
        "static_assert(offset_of<WireHeader>(value) == 4u);\n"
        "static_assert(align_of<WireField>() == 4u);\n"
        "[align(8)] class WirePair<T, U>{ public T tag; public U value; }\n"
        "static_assert(offset_of<WirePair<u8, u32>>(value) == 4u);\n"
        "static_assert(align_of<WirePair<u8, u32>>() == 8u);\n"
        "static_assert(offset_of<Entry<u32, f32>>(key) == 0u);\n"
        'static_assert(size_of<Entry<u32, f32>>() == 8u, "entry size");\n'
        "static_assert(align_of<u32>() == 4u);\n"
        "static_assert(is_standard_layout<Entry<u32, f32>>());\n"
        "static_assert(is_trivially_copyable<Entry<u32, f32>>());\n",
        encoding="utf-8",
    )
    consumer.write_text('#include "layout.adhd"\n', encoding="utf-8")

    def generate(path: pathlib.Path) -> subprocess.CompletedProcess[str]:
        return run_adhd_compiler(compiler, ['--input', str(path), '--output', str(output), '--namespace', 'NWB::Example::Layout'], cwd=root)

    for path in (source, consumer):
        result = generate(path)
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)
    header = (output / "layout.adhd.h").read_text(encoding="utf-8")
    if "#define EXAMPLE_LAYOUT_BEGIN NWB_BEGIN namespace Example::Layout{" not in header or "#define EXAMPLE_LAYOUT_END }; NWB_END" not in header:
        raise AssertionError(f"namespace wrapper lost its configured namespace:\n{header}")
    if "const ::NWB::Core::QueueSubmissionToken& token)noexcept override" not in header or "prepareTaskGraphOutputLayer(const ::NWB::Core::AcquiredPresentationFrame& frame) override" not in header:
        raise AssertionError("SDK overrides must preserve the virtual signature")
    if header.count("static_assert(") < 5 or 'offsetof(AdhdLayoutType, key)' not in header or '"entry size"' not in header:
        raise AssertionError(f"layout checks missing from their defining header:\n{header}")
    generated = (output / "layout.adhd.cpp").read_text(encoding="utf-8")
    if "snapshot()const" not in header or "__adhd_caller_arena = (*this->__adhd_arena)" not in header + generated:
        raise AssertionError("owner_result did not use the declaring object's arena")
    if "    Guard();" not in header or "~Guard()noexcept(false);" not in header:
        raise AssertionError("ordinary constructors and destructors did not retain their exception contracts")
    if "explicit Item(::ArenaBase&" not in header or "read()const" not in header:
        raise AssertionError("owner_result did not retain an arena on the fieldless owner")
    owner_fields = ("u8 first", "u32 count", "CounterRef last")
    owner = header[header.index("class Owner final{"):].split("};", 1)[0]
    positions = [owner.index(field) for field in owner_fields]
    if positions != sorted(positions):
        raise AssertionError("sibling-borrow class changed the declared field order")
    if "last(this->count)" not in header + generated:
        raise AssertionError("sibling-borrow field lost its constructor borrow of an earlier sibling")
    wire = header[header.index("class alignas(4) WireHeader final{"):].split("};", 1)[0]
    if wire.index("u8 tag") > wire.index("u32 value") or "class alignas(4) WireField" not in header:
        raise AssertionError("alignment must preserve field order and disable serialized packing")
    if "class alignas(8) WirePair" not in header:
        raise AssertionError(f"missing record alignment:\n{header}")
    imported = (output / "consumer_layout.adhd.h").read_text(encoding="utf-8")
    if "#define EXAMPLE_LAYOUT" in imported or '"entry size"' in imported:
        raise AssertionError(f"import redefined a namespace wrapper or assertion:\n{imported}")

    for invalid, diagnostic in (
        ("[owner_result] Vector<u8> Read(){ return Vector<u8>(); }", "instance method"),
        ("class Item{ [owner_result] public u32 read()const{ return 1u; } }", "arena-backed result"),
        ("class Item{ private Vector<u8> bytes; [owner_result] private Vector<u8> read()const{ return this.bytes; } }", "prohibited"),
        ("class Item{ [cpp_explicit_bool] public b8 value()const{ return true; } }", "unsupported attribute on callable"),
        ("class Item{ [cpp_take_assignment] public void take(mut u32 input){} }", "unsupported attribute on callable"),
        ("class Item{ [cpp_rvalue_overload] public b8 read(mut u32 value){ return true; } }", "unsupported attribute on callable"),
        ("[cpp_type_alias(Value, u32)] class Item{}", "unsupported attribute on class"),
        ("[cpp_unwind] void BadUnwind(){}", "unsupported attribute on callable"),
        ("class X : IGpuTaskGraphOutputLayerContributor{ public void acceptTaskGraphOutputLayer(const u64 generation, const QueueSubmissionToken token)override{} } [cpp_unwind] void Y(){}", "unsupported attribute on callable"),
        ("void Read(const cpp_ref u32 value){}", "expected"),
        ("[cpp_flags(nothrow)] extern void BadNothrow();", "unsupported attribute on callable"),
        ("[cpp_flags(no_copy)] extern class BadNoCopy;", "unsupported attribute on class"),
        ("[cpp_flags(small_value)] extern class BadSmallValue;", "unsupported attribute on class"),
        ("[cpp_flags(scratch_arena)] extern void BadScratchArena();", "unsupported attribute on callable"),
        ("[arena] extern class BadExternArena;", "unsupported attribute on class"),
        ("class A{} class B{ public B(const A a){} } class Retains{ private const B b; public Retains(const B value){ this.b = value; } } "
         "void Bad(const A a){ Retains dangling(a); }", "a retained reference cannot bind to a temporary created by an implicit class conversion"),
        ("[align(4)] class Item{ public u32 value; }", "natural alignment and field order already match"),
        ("[align(3)] class Item{}", "power-of-two"),
        ("[align(0)] class Item{}", "power-of-two"),
        ("[layout(8)] class Item{}", "unsupported attribute on class"),
        ("[ordered] class Item{}", "unsupported attribute on class"),
        ("[move_only] class Item{}", "unsupported attribute on class"),
        ("[modular] class Item{}", "unsupported attribute on class"),
        ('[arena, asset("a")] class Item{}', "prohibited"),
        ("[reflect] enum<u8> E{ A = 0 }", "prohibited"),
        ("[reflect] interface I{ void f(); }", "prohibited"),
        ("[serialize, reflect] class Item{ public u32 v = 0u; }", "prohibited"),
        ("namespace_wrapper NWB;", "reserved"),
        ("namespace_wrapper A; namespace_wrapper B;", "one namespace_wrapper"),
        ("class Item{ private i32 hidden; } static_assert(offset_of<Item>(hidden) == 0u);", "accessible instance field"),
        ('static_assert(true, "bad" + "message");', "message must be a string literal"),
    ):
        source.write_text(invalid, encoding="utf-8")
        result = generate(source)
        if result.returncode == 0 or diagnostic not in result.stdout + result.stderr:
            raise AssertionError(f"expected '{diagnostic}' for {invalid}:\n{result.stdout}\n{result.stderr}")


def check_conditional_exception_spec(compiler: pathlib.Path, root: pathlib.Path) -> None:
    source = root / "visitor.adhd"
    output = root / "visitor_output"
    command = [str(compiler), "--input", str(source), "--output", str(output)]
    visitor = "b8 Apply<F>(mut forward F visitor){ return cast<b8>(visitor()); }"
    multi_stmt = "u32 ApplyLocal<F>(mut forward F visitor){ const u32 v = cast<u32>(visitor()); return v; }"
    cases = (
        (visitor + "\nb8 Check(){ return Apply(lambda[]() -> b8{ return true; }); }", True, "F&& visitor)noexcept(noexcept(::DeclVal<void(*)(b8)noexcept>()("),
        (multi_stmt + "\nu32 CheckLocal(){ return ApplyLocal(lambda[]() -> u32{ return 1u; }); }", True, "noexcept(::DeclVal<void(*)(u32)noexcept>()(static_cast<u32>(visitor())))"),
        (visitor.replace("forward F", "copy F"), True, "::IsNothrowDestructible_V<F> && noexcept(::DeclVal<void(*)(b8)noexcept>()("),
        ("b8 BadManual<F>(mut forward F visitor)noexcept_like(){ return cast<b8>(visitor()); }", False, "expected '{' or ';'"),
    )
    platform_text = 'const PlatformStringView s_Reason = PlatformTextLiteral("invalid");'
    cases += (
        (platform_text, True, '::PlatformTextLiteral(FOUNDATION_TEXT("invalid"))'),
        ("PlatformStringView Convert(const StringView input){ return PlatformTextLiteral(input); }", False, "platform text requires a string literal"),
    )
    for text, success, expected in cases:
        source.write_text(text, encoding="utf-8")
        result = run_subprocess_captured(command, cwd=root)
        actual = (output / "visitor.adhd.h").read_text(encoding="utf-8") if result.returncode == 0 else result.stdout + result.stderr
        if (result.returncode == 0) != success or expected not in actual:
            raise AssertionError(f"unexpected generic visitor result: {actual}")


def check_asset_cook_roles(compiler: pathlib.Path, root: pathlib.Path) -> None:
    source = root / "cook_roles.adhd"
    output = root / "cook_role_output"
    command = [
        str(compiler),
        "--input", str(source),
        "--output", str(output),
    ]

    def check(text: str, expected: str, success: bool) -> None:
        source.write_text(text, encoding="utf-8")
        result = run_subprocess_captured(command, cwd=root)
        actual = ((output / "cook_roles.adhd.h").read_text(encoding="utf-8") + "\n" + (output / "cook_roles.adhd.cpp").read_text(encoding="utf-8")) if result.returncode == 0 else result.stdout + result.stderr
        if (result.returncode == 0) != success or expected not in actual:
            raise AssertionError(f"unexpected asset role result: {actual}")

    asset = '[asset("sample")] class Sample{ public b8 loadBinary(const Span<u8> bytes); }\n'
    subsystem = '[subsystem("group")] class Group : ISubsystem{ public AssetRef<Sample> owner; }\n'
    check(asset + subsystem, "SubsystemAutoRegistrar", True)
    check(asset + subsystem, '"group"', True)
    check(asset + '[subsystem("no_base")] class NoBase{}\n', "must inherit from 'ISubsystem'", False)
    check(asset + '[subsystem] class BareGroup : ISubsystem{}\n', "single non-empty string literal nickname", False)
    check(asset + subsystem + "register_asset Group using TypedAssetRegistration<IAsset, Group, Entry>; ", "register_asset requires an asset", False)
    check(asset + "register_asset Sample;", "expected 'using'", False)
    check(asset + "register_asset Entry using AssetCodecRegistration<Entry>;", "register_asset requires an asset", False)
    check(asset + "register_asset Sample using NonStandaloneAssetRegistration<Sample>; " * 2, "duplicate asset registration", False)
    check(asset + "register_asset Sample using NonStandaloneAssetRegistration<Sample>;", "NonStandaloneAssetRegistration<Sample>", True)

    retired_attrs = [
        "[asset_writer] b8 Write(){ return true; }",
        '[cook_entry("sample", s_Label, Read, document_and_value, quiet)] b8 Build(){ return true; }',
        "[cook_sidecar(s_Ext)] b8 Read(){ return true; }",
        "[gather_merge] b8 Merge(){ return true; }",
        "[cook_registrar] b8 Reg(){ return true; }",
        "[cook_document] b8 Parse(){ return true; }",
        "[volume_prepare] b8 Prepare(){ return true; }",
        "[cook_setup] void Setup(){}",
    ]
    for snippet in retired_attrs:
        check(snippet, "unsupported attribute on callable", False)


def run_serialization_reflection_and_operators_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    serialization_root = root / "wave1a_e2e"
    src_dir = serialization_root / "impl" / "w1a"
    out_dir = serialization_root / "gen"
    src_dir.mkdir(parents=True)
    out_dir.mkdir(parents=True)

    adhd_path = src_dir / "serialize_ops.adhd"
    adhd_path.write_text(
        "[serialize]\r\n"
        "class GpuVec2{\r\n"
        "    public f32 x = 0.0f;\r\n"
        "    [transient]\r\n"
        "    public f32 y = 0.0f;\r\n"
        "    public u32 pad0 = 0u;\r\n"
        "    public u32 pad1 = 0u;\r\n"
        "    public GpuVec2 operator+(const GpuVec2 rhs)const{\r\n"
        "        GpuVec2 r;\r\n"
        "        r.x = this.x + rhs.x;\r\n"
        "        r.y = this.y + rhs.y;\r\n"
        "        return r;\r\n"
        "    }\r\n"
        "    public GpuVec2 operator-()const{\r\n"
        "        GpuVec2 r;\r\n"
        "        r.x = -this.x;\r\n"
        "        r.y = -this.y;\r\n"
        "        return r;\r\n"
        "    }\r\n"
        "    public void operator+=(const GpuVec2 rhs){\r\n"
        "        this.x += rhs.x;\r\n"
        "        this.y += rhs.y;\r\n"
        "    }\r\n"
        "    public b8 operator==(const GpuVec2 rhs)const{\r\n"
        "        return this.x == rhs.x && this.y == rhs.y;\r\n"
        "    }\r\n"
        "    public f32 operator[](const u32 idx)const{\r\n"
        "        if(idx == 0u)\r\n"
        "            return this.x;\r\n"
        "        return this.y;\r\n"
        "    }\r\n"
        "}\r\n"
        "[reflect]\r\n"
        "class GpuReflScale{\r\n"
        "    public f32 s = 2.0f;\r\n"
        "    [transient]\r\n"
        "    public u32 pad = 0u;\r\n"
        "    public f32 operator*(const f32 v)const{\r\n"
        "        return this.s * v;\r\n"
        "    }\r\n"
        "}\r\n"
        "[gpu_kernel(32)]\r\n"
        "void EvalVecOps(const GpuBuffer<GpuVec2> src, mut GpuSpan<f32> dst){\r\n"
        "    const u32 i = GpuIndex();\r\n"
        "    if(i >= dst.size())\r\n"
        "        return;\r\n"
        "    GpuVec2 acc = src[i] + (-src[i]);\r\n"
        "    acc += src[i];\r\n"
        "    f32 bonus = 0.0f;\r\n"
        "    if(acc == src[i])\r\n"
        "        bonus = 10.0f;\r\n"
        "    GpuReflScale scale;\r\n"
        "    dst[i] = scale * (acc[0u] + acc[1u] + bonus);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    comp = run_adhd_compiler(compiler, ['--input', str(adhd_path), '--output', str(out_dir), '--namespace', 'NWB::Impl::Wave1A', '-I', str(serialization_root)], cwd=serialization_root)
    if comp.returncode != 0:
        raise AssertionError(f"wave1a serialize/operators compile failed:\n{comp.stdout}\n{comp.stderr}")

    slangi = out_dir / "serialize_ops.adhd.slangi"
    spv_out = out_dir / "eval_vec_ops.spv"
    compile_slang_spirv(compiler, slangi, 'compute', 'EvalVecOps', out_path=spv_out, emit_directly=True, profile='spirv_1_5', extra_args=['-warnings-as-errors', 'all'], cwd=out_dir, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w1a_driver.cpp"
        driver_exe = out_dir / "w1a_driver"
        driver_cpp.write_text(
            '#include "serialize_ops.adhd.h"\n'
            "#include <cassert>\n"
            "#include <cmath>\n"
            "#include <vector>\n\n"
            "int main(){\n"
            "    NWB::Impl::Wave1A::GpuVec2 v;\n"
            "    v.x = 3.0f;\n"
            "    v.y = 4.0f;\n"
            "    std::vector<NWB::Impl::Wave1A::GpuVec2> src(4u, v);\n"
            "    std::vector<float> dst(4u, 0.0f);\n"
            "    NWB::Impl::Wave1A::EvalVecOpsGpuKernel::RunCpu(\n"
            "        4u,\n"
            "        ::Span<const NWB::Impl::Wave1A::GpuVec2>(src.data(), src.size()),\n"
            "        ::Span<float>(dst.data(), dst.size())\n"
            "    );\n"
            "    for(float val : dst)\n"
            "        assert(std::fabs(val - 34.0f) < 1e-4f);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, out_dir / 'serialize_ops.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')


def run_colocation_and_boundary_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    work = root / "colocation_boundary"
    work.mkdir(parents=True, exist_ok=True)

    bad_var_src = work / "bad_variant.adhd"
    bad_var_out = work / "bad_variant_out"
    bad_var_out.mkdir(parents=True, exist_ok=True)
    bad_var_src.write_text(
        '[gpu_kernel(32), shader_define("USE_BAD", "0", "1")]\n'
        'void BadVarKernel(mut GpuSpan<u32> outWords){\n'
        '#if USE_BAD\n'
        '    Vector<u32> hostVec;\n'
        '    hostVec.push_back(1u);\n'
        '    outWords[GpuIndex()] = hostVec[0u];\n'
        '#else\n'
        '    outWords[GpuIndex()] = 1u;\n'
        '#endif\n'
        '}\n',
        encoding="utf-8",
    )
    bad_var_res = run_adhd_compiler(
        compiler,
        ['--input', str(bad_var_src), '--output', str(bad_var_out), '--no-emit-slang'],
        cwd=work,
    )
    bad_var_diag = bad_var_res.stdout + bad_var_res.stderr
    if bad_var_res.returncode == 0 or "[variant USE_BAD=1]" not in bad_var_diag:
        raise AssertionError(f"Expected [variant USE_BAD=1] failure under --no-emit-slang, got rc={bad_var_res.returncode}:\n{bad_var_diag}")

    bad_mesh_src = work / "bad_mesh_shadow.adhd"
    bad_mesh_out = work / "bad_mesh_shadow_out"
    bad_mesh_out.mkdir(parents=True, exist_ok=True)
    bad_mesh_src.write_text(
        'class BadMeshVert{ [semantic("SV_Position")] public f32x4 svPos = f32x4(0.0f); }\n'
        'class BadMeshShadowPipe{\n'
        '#if NWB_MESH_SHADER_EMULATION_COMPUTE\n'
        '    [numthreads(32, 1, 1)]\n'
        '    public void compute(mut GpuSpan<u32> outWords){\n'
        '        Vector<u32> illegal;\n'
        '        outWords[GpuIndex()] = cast<u32>(illegal.size());\n'
        '    }\n'
        '#else\n'
        '    [numthreads(1, 1, 1)]\n'
        '    public void mesh(out OutputVertices<BadMeshVert, 3> verts, out OutputIndices<u32x3u, 1> tris){\n'
        '        SetMeshOutputCounts(3u, 1u);\n'
        '    }\n'
        '#endif\n'
        '}\n',
        encoding="utf-8",
    )
    bad_mesh_res = run_adhd_compiler(
        compiler,
        [
            '--input', str(bad_mesh_src),
            '--output', str(bad_mesh_out),
            '--no-emit-slang',
            '--reserved-shader-define', 'NWB_MESH_SHADER_EMULATION_COMPUTE',
            '--mesh-emulation-define', 'NWB_MESH_SHADER_EMULATION_COMPUTE',
        ],
        cwd=work,
    )
    bad_mesh_diag = bad_mesh_res.stdout + bad_mesh_res.stderr
    if bad_mesh_res.returncode == 0 or "[variant NWB_MESH_SHADER_EMULATION_COMPUTE=1]" not in bad_mesh_diag:
        raise AssertionError(f"Expected mesh compute shadow variant failure, got rc={bad_mesh_res.returncode}:\n{bad_mesh_diag}")

    alt_inc_dir = work / "var_inc"
    alt_inc_dir.mkdir(parents=True, exist_ok=True)
    alt_only = alt_inc_dir / "alt_only.adhd"
    alt_only.write_text("u32 AltOnlyHelper(const u32 x){ return x + 9u; }\n", encoding="utf-8")
    cond_var_src = alt_inc_dir / "cond_var_shader.adhd"
    cond_var_src.write_text(
        '#if ALT_INC\n'
        '#include "alt_only.adhd"\n'
        '#endif\n'
        '[gpu_kernel(32), shader_define("ALT_INC", "0", "1")]\n'
        'void CondDepKernel(mut GpuSpan<u32> outWords){\n'
        '#if ALT_INC\n'
        '    outWords[GpuIndex()] = AltOnlyHelper(GpuIndex());\n'
        '#else\n'
        '    outWords[GpuIndex()] = GpuIndex();\n'
        '#endif\n'
        '}\n',
        encoding="utf-8",
    )
    cond_var_out = work / "cond_var_out"
    cond_var_out.mkdir(parents=True, exist_ok=True)
    cond_depfile = work / "cond_var_shader.d"
    cond_var_res = run_adhd_compiler(
        compiler,
        [
            '--input', str(cond_var_src),
            '--output', str(cond_var_out),
            '--depfile', str(cond_depfile),
            '--no-emit-slang',
            '-I', str(alt_inc_dir),
        ],
        cwd=work,
    )
    if cond_var_res.returncode != 0:
        raise AssertionError(f"Expected conditional variant depfile compile to succeed:\n{cond_var_res.stdout}\n{cond_var_res.stderr}")
    depfile_text = cond_depfile.read_text(encoding="utf-8")
    if "alt_only.adhd" not in depfile_text:
        raise AssertionError(f"Expected alt_only.adhd in depfile:\n{depfile_text}")

    helper_dir = work / "helper_discover"
    helper_dir.mkdir(parents=True, exist_ok=True)
    gpu_helper = helper_dir / "gpu_helper.adhd"
    gpu_helper.write_text("f32 ReadHelperBuf(const GpuBuffer<f32> b, const u32 idx){ return b[idx]; }\n", encoding="utf-8")
    real_shader = helper_dir / "real_shader.adhd"
    real_shader.write_text(
        '#include "gpu_helper.adhd"\n'
        '[gpu_kernel(32)]\n'
        'void DiscoverKernel(const GpuBuffer<f32> b, mut GpuSpan<f32> outB){ outB[GpuIndex()] = ReadHelperBuf(b, GpuIndex()); }\n',
        encoding="utf-8",
    )
    helper_out = work / "helper_out"
    helper_out.mkdir(parents=True, exist_ok=True)
    helper_res = run_adhd_compiler(
        compiler,
        ['--input', str(gpu_helper), '--input', str(real_shader), '--output', str(helper_out), '--no-emit-slang', '-I', str(helper_dir)],
        cwd=work,
    )
    if helper_res.returncode != 0:
        raise AssertionError(f"Standalone GPU helper batch failed:\n{helper_res.stdout}\n{helper_res.stderr}")

    shader_list_out = work / "discovered_shaders.list"
    emit_list_res = run_adhd_compiler(
        compiler,
        ['--input', str(gpu_helper), '--input', str(real_shader), '--emit-shader-list', str(shader_list_out), '-I', str(helper_dir)],
        cwd=work,
    )
    if emit_list_res.returncode != 0:
        raise AssertionError(f"--emit-shader-list failed:\n{emit_list_res.stdout}\n{emit_list_res.stderr}")
    shader_list_lines = [line.strip() for line in shader_list_out.read_text(encoding="utf-8").splitlines() if line.strip()]
    if not any(line.endswith("real_shader.adhd") for line in shader_list_lines) or any(line.endswith("gpu_helper.adhd") for line in shader_list_lines):
        raise AssertionError(f"Unexpected shader list contents: {shader_list_lines}")

    print("PASS: colocation and boundary CLI tests")


def run_const_fields_and_auto_attributes_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    work = root / "const_auto_attrs"
    src_root = work / "src" / "impl" / "auto_attrs"
    out_dir = work / "out"
    shaders_out = out_dir / "impl" / "auto_attrs"
    src_root.mkdir(parents=True)
    shaders_out.mkdir(parents=True)

    (out_dir / "auto_pod.h").write_text(
        "#pragma once\n"
        "struct alignas(16) AutoPod{\n"
        "    float pos[4];\n"
        "    float color[4];\n"
        "};\n",
        encoding="utf-8",
    )

    ok_adhd = src_root / "const_and_auto.adhd"
    ok_adhd.write_text(
        "[cpp_header(\"auto_pod.h\"), cpp_name(\"::AutoPod\")]\r\n"
        "extern class AutoPod{\r\n"
        "    f32x4 pos;\r\n"
        "    f32x4 color;\r\n"
        "};\r\n"
        "class RoParams{\r\n"
        "    public const GpuBuffer<AutoPod> items;\r\n"
        "}\r\n"
        "[gpu_kernel(1)]\r\n"
        "void ReadAutoPodCs(const RoParams p, mut GpuSpan<f32x4> outColors){\r\n"
        "    outColors[0u] = p.items[0u].color;\r\n"
        "}\r\n"
        "class CpuStageNames{\r\n"
        "    public u32 count = 0u;\r\n"
        "    public void compute(){ ++this.count; }\r\n"
        "    public u32 fragment()const{ return this.count; }\r\n"
        "}\r\n"
        "class AutoCompute{ [numthreads(4)] public void compute(){} }\r\n"
        "[gpu_pipeline]\r\n"
        "class AutoTarget0Pipe{\r\n"
        "    public f32x4 fragment(){\r\n"
        "        return f32x4(0.25f, 0.5f, 0.75f, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    comp_res = run_adhd_compiler(compiler, ['--input', str(ok_adhd), '--output', str(shaders_out), '--namespace', 'NWB::Impl::AutoAttrs', '-I', str(work / 'src'), '--cpp-include-dir', str(out_dir), '--cpp-include-dir', str(REPO_ROOT)], cwd=work)
    if comp_res.returncode != 0:
        raise AssertionError(f"const_and_auto compile failed:\n{comp_res.stdout}\n{comp_res.stderr}")

    slangi = shaders_out / "const_and_auto.adhd.slangi"
    slangi_text = slangi.read_text(encoding="utf-8")
    if "struct AutoPod{" not in slangi_text or ("__AdhdGpuBufferRO<NWB::Impl::AutoAttrs::AutoPod> items;" not in slangi_text and "__AdhdGpuBufferRO<AutoPod> items;" not in slangi_text):
        raise AssertionError(f"Expected auto AutoPod Slang struct and const GpuBuffer RO type in:\n{slangi_text}")
    if "SV_Target0" not in slangi_text:
        raise AssertionError(f"Expected automatic SV_Target0 on pipeline f32x4 fragment in:\n{slangi_text}")

    if "CpuStageNames" in slangi_text or "CpuStageNames" not in (shaders_out / "const_and_auto.adhd.h").read_text(encoding="utf-8"):
        raise AssertionError("ordinary CPU methods with stage names must remain CPU methods")

    for stage, entry in (("compute", "ReadAutoPodCs"), ("compute", "AutoCompute_compute"), ("fragment", "AutoTarget0Pipe_fragment")):
        spv_out = shaders_out / f"{entry}.spv"
        spvasm_out = shaders_out / f"{entry}.spvasm"
        for target, out_file in (("spirv", spv_out), ("spirv-asm", spvasm_out)):
            compile_slang_spirv(compiler, slangi, stage, entry, out_path=out_file, target=target, emit_directly=True, profile='spirv_1_5', cwd=shaders_out, validate=False)
        validate_spirv(spv_out, compiler=compiler, label=f"{entry} ({stage})", extra_context=spvasm_out.read_text(encoding="utf-8", errors="replace"))

    prohibited_cases = (
        ("pipeline_method", "[gpu_pipeline] class P{ [numthreads(8)] public void compute(){} }\n", "shader attributes already identify a pipeline"),
        ("pipeline_state", '[gpu_pipeline, rt_formats("RGBA8_UNORM")] class P{ public f32x4 fragment(){ return f32x4(1.0f); } }\n', "shader attributes already identify a pipeline"),
        ("pipeline_param", '[gpu_pipeline] class P{ public void vertex([semantic("SV_VertexID")] const u32 id){} }\n', "shader attributes already identify a pipeline"),
        ("ray_stage_name", 'class Rt{ [ray_stage("miss")] public void miss(){} }\n', "method name already identifies the ray stage"),
        ("sole_stage", '[gpu_pipeline] class Source{ public f32x4 fragment(){ return f32x4(1.0f); } }\n[use_stage(Source, "fragment")] class Dest{}\n', "target has only one stage"),
        ("private_transient", "class S{ [transient] private u32 value; }\n", "redundant on a non-public field"),
        ("member_reflection", "[reflect] class S{ [reflect] private u32 value; }\n", "class with a reflected member"),
        ("ro_attr", "class S{ [readonly] public GpuBuffer<u32> ro; }\r\n", "'[readonly]' attribute is prohibited in adhd"),
        ("slang_struct_attr", "[cpp_header(\"auto_pod.h\"), cpp_name(\"::AutoPod\"), slang_struct]\r\nextern class Bad{ f32x4 x; };\r\n", "'[slang_struct]' attribute is prohibited in adhd"),
        ("domain_attr", "class PC{ [semantic(\"SV_TessFactor\")] public Array<f32, 3u> e; [semantic(\"SV_InsideTessFactor\")] public f32 i = 1.0f; }\r\nclass V{ [semantic(\"SV_Position\")] public f32x4 p = f32x4(0.0f); }\r\nclass BadDomPipe{ public V vertex(){ V v; return v; } [domain(\"tri\")] public V domain(const PC pc, [semantic(\"SV_DomainLocation\")] const f32x3u b, const OutputPatch<V, 3u> p){ return p[0u]; } }\r\n", "'[domain(...)]' attribute is prohibited in adhd"),
        ("geom_prim_attr", "class V{ [semantic(\"SV_Position\")] public f32x4 p = f32x4(0.0f); }\r\nclass BadGeomPipe{ public V vertex(){ V v; return v; } [maxvertexcount(3u)] public void geometry([triangle] const Array<V, 3u> v, mut TriangleStream<V> s){} }\r\n", "are prohibited in adhd"),
        ("mesh_topo_attr", "class V{ [semantic(\"SV_Position\")] public f32x4 p = f32x4(0.0f); }\r\nclass BadMeshPipe{ [outputtopology(\"triangle\"), numthreads(1, 1, 1)] public void mesh(out OutputVertices<V, 3u> v, out OutputIndices<u32x3u, 1u> t){ SetMeshOutputCounts(3u, 1u); } }\r\n", "'[outputtopology(...)]' attribute is prohibited on 'mesh' stage in adhd"),
        ("rt_payload_attr", "[ray_tracing(max_payload_size = 16u)] class RtBad{ public void raygeneration(){} }\r\n", "'ray_tracing(max_payload_size = ...)' is prohibited in adhd"),
        ("rt_proc_attr", "[ray_hit_group(name = \"hg\", intersection = true, procedural = true)] class RtBad{ public void raygeneration(){} public void intersection(){} }\r\n", "'ray_hit_group(procedural = ...)' is prohibited in adhd"),
        ("frag_target0_attr", "class BadFragPipe{ [return_semantic(\"SV_Target0\")] public f32x4 fragment(){ return f32x4(1.0f); } }\r\n", "'[return_semantic(\"SV_Target0\")]' is prohibited"),
        ("natural_vert_fmt", "class BadV{ [semantic(\"POSITION\"), vertex_format(\"RGBA32_FLOAT\")] public f32x4u pos; }\r\n", "'[vertex_format(...)]' is prohibited when it matches the field's natural format"),
    )
    for case_name, src_text, expected_err in prohibited_cases:
        neg_file = src_root / f"neg_{case_name}.adhd"
        neg_out = out_dir / f"neg_{case_name}"
        neg_out.mkdir(parents=True, exist_ok=True)
        neg_file.write_text(src_text, encoding="utf-8")
        neg_res = run_adhd_compiler(compiler, ['--input', str(neg_file), '--output', str(neg_out), '--namespace', 'NWB::Impl::Neg', '-I', str(work / 'src'), '--cpp-include-dir', str(out_dir)], cwd=work)
        combined = neg_res.stdout + "\n" + neg_res.stderr
        if neg_res.returncode == 0 or expected_err not in combined:
            raise AssertionError(f"Expected failure {expected_err!r} for {case_name}, got rc={neg_res.returncode}:\n{combined}")

    print("PASS: const fields and auto-decidable attributes CLI tests")

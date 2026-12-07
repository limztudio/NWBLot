#!/usr/bin/env python3

import os
import pathlib
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import time


def ninja_escape(path: pathlib.Path) -> str:
    return path.as_posix().replace("$", "$$").replace(" ", "$ ").replace(":", "$:")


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
        "class Converted{ public Converted(in Backing input){} } type ConvertedAlias = Converted; "
        "void Observe(in Converted v){} void Keep(in borrow ConvertedAlias v){} void KeepBase(in borrow IBacking v){} "
        "void KeepStable(in Backing owner, in ConvertedAlias view){ Observe(owner); Keep(view); KeepBase(owner); }\n"
        "class OutputProbe : IGpuTaskGraphOutputLayerContributor{ "
        "public b8 prepareTaskGraphOutputLayer(in AcquiredPresentationFrame frame)override{ ProbeOpaque(); return frame.valid(); } "
        "public void acceptTaskGraphOutputLayer(in u64 generation, in QueueSubmissionToken token)override; }\n"
        "void OutputProbe::acceptTaskGraphOutputLayer(in u64 generation, in QueueSubmissionToken token){}\n"
        "class Guard : NoCopy{ public Guard(){ ProbeOpaque(); } public ~Guard(){ ProbeOpaque(); } }\n"
        "class CounterRef{ private mut u32 count; public CounterRef(mut u32 count){ this.count = count; } }\n"
        "class Owner{ private u8 first = 0u; private u32 count = 0u; private CounterRef last; "
        "public Owner(){ this.last = CounterRef(this.count); } }\n"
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
        return subprocess.run(
            [str(compiler), "--input", str(path), "--output", str(output), "--namespace", "NWB::Example::Layout"],
            cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False,
        )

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
        raise AssertionError("ordered class changed the declared field order")
    if "last(this->count)" not in header + generated:
        raise AssertionError("ordered field lost its constructor borrow of an earlier sibling")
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
        ("class X : IGpuTaskGraphOutputLayerContributor{ public void acceptTaskGraphOutputLayer(in u64 generation, in QueueSubmissionToken token)override{} } [cpp_unwind] void Y(){}", "unsupported attribute on callable"),
        ("void Read(in cpp_ref u32 value){}", "expected"),
        ("[cpp_flags(nothrow)] extern void BadNothrow();", "unsupported attribute on callable"),
        ("[cpp_flags(no_copy)] extern class BadNoCopy;", "unsupported attribute on class"),
        ("[cpp_flags(small_value)] extern class BadSmallValue;", "unsupported attribute on class"),
        ("[cpp_flags(scratch_arena)] extern void BadScratchArena();", "unsupported attribute on callable"),
        ("[arena] extern class BadExternArena;", "unsupported attribute on class"),
        ("class A{} class B{ public B(in A a){} } class Retains{ private in B b; public Retains(in B value){ this.b = value; } } "
         "void Bad(in A a){ Retains dangling(a); }", "a retained reference cannot bind to a temporary created by an implicit class conversion"),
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


def run_shared_specialization_cli_test(compiler: pathlib.Path, root: pathlib.Path) -> None:
    folder = root / "shared_specialization"
    folder.mkdir()
    owner = folder / "cell.adhd"
    left = folder / "left.adhd"
    right = folder / "right.adhd"
    output = folder / "generated"
    owner.write_text(
        "class Slot{ public u32 count = 0u; }\n"
        "class Cell<T>{ public T value; public Slot slot; "
        "public void reset(){ mut Slot entry = this.slot; entry.count = 0u; } }\n",
        encoding="utf-8",
    )
    left.write_text(
        '#include "cell.adhd"\n'
        '[cpp_header("<sdk/width.h>"), cpp_name("SDK_WIDTH")] extern const u32 extWidth;\n'
        'type Word = u32;\nclass Left{ public Cell<Array<Word, 2u>> cell; public Array<u32, extWidth> values; }\n',
        encoding="utf-8",
    )
    right.write_text(
        '#include "cell.adhd"\n'
        'class Right{ public Cell<Array<u32, 2>> cell; public Cell<Array<u32, 3u>> wider; }\n',
        encoding="utf-8",
    )
    names = {owner: "Cells", left: "LeftClient", right: "RightClient"}
    namespace_map = folder / "namespaces.txt"
    namespace_map.write_text("".join(f"{path.resolve()}\t{namespace}\n" for path, namespace in names.items()), encoding="utf-8")
    guards = {}
    for path, namespace in names.items():
        result = subprocess.run(
            [str(compiler), "--input", str(path), "--output", str(output), "--namespace", namespace,
             "--namespace-map", str(namespace_map), "-I", str(folder)],
            cwd=folder, capture_output=True, text=True, errors="replace", timeout=30, check=False,
        )
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)
        header = (output / (path.name + ".h")).read_text(encoding="utf-8")
        guards[path] = {line for line in header.splitlines() if line.startswith("#ifndef NWB_ADHD_CLASS_SPECIALIZATION_Cell_")}
        if path != owner and ("namespace Cells{" not in header or f"namespace {namespace}{{" not in header):
            raise AssertionError(f"specialization in the wrong namespace:\n{header}")
        if path == left and "#include <sdk/width.h>" not in header:
            raise AssertionError(f"array capacity omitted its external constant header:\n{header}")
        if path != owner and "entry->count" not in header:
            raise AssertionError(f"imported specialization did not lower its borrowed local:\n{header}")
    if len(guards[left]) != 1 or len(guards[right]) != 2 or not guards[left] < guards[right]:
        raise AssertionError(f"independent imports disagree on the specialization guards: {guards}")


def run_cpp_import_cli_tests(compiler: pathlib.Path, root: pathlib.Path, ninja: str | None) -> None:
    cpp_root = root / "cpp_import_cli"
    cpp_inc = cpp_root / "inc"
    sdk_dir = cpp_inc / "sdk"
    cpp_src = cpp_root / "src"
    cpp_out = cpp_root / "out"
    sdk_dir.mkdir(parents=True)
    cpp_src.mkdir(parents=True)

    detail_header = sdk_dir / "widget_detail.h"
    detail_header.write_text(
        "#pragma once\n"
        "namespace CliDemo{\n"
        "enum class Mode : unsigned int{\n"
        "    Off = 0u,\n"
        "    On = 1u\n"
        "};\n"
        "}\n",
        encoding="utf-8",
    )
    widget_header = sdk_dir / "widget.h"
    widget_header.write_text(
        "#pragma once\n"
        '#include "widget_detail.h"\n'
        "#if defined(NWB_CLI_ENABLE_WIDGET) && defined(NWB_CLI_EXTRA_FLAG) && (NWB_CLI_SCALE == 3)\n"
        "namespace CliDemo{\n"
        "class Widget{\n"
        "public:\n"
        "    unsigned int count() const;\n"
        "    Mode mode() const;\n"
        "};\n"
        "inline unsigned int ComputeValue(const unsigned int x){ return x * NWB_CLI_SCALE; }\n"
        "}\n"
        "#endif\n",
        encoding="utf-8",
    )

    consumer = cpp_src / "consumer.adhd"
    consumer.write_text(
        "u32 ExerciseCliImport(in Widget widget){\n"
        "    const Mode m = widget.mode();\n"
        "    const u32 c = widget.count();\n"
        "    if(m == Mode::On)\n"
        "        return ComputeValue(c);\n"
        "    return 0u;\n"
        "}\n",
        encoding="utf-8",
    )
    cpp_depfile = cpp_root / "consumer.d"
    emitted_externs = cpp_root / "emitted.extern.adhd"

    command = [
        str(compiler),
        "--input",
        str(consumer),
        "--output",
        str(cpp_out),
        "--depfile",
        str(cpp_depfile),
        "--cpp-header",
        "sdk/widget.h",
        "--cpp-include-dir",
        str(cpp_inc),
        "--cpp-define",
        "NWB_CLI_ENABLE_WIDGET=1",
        "--cpp-arg",
        "-DNWB_CLI_EXTRA_FLAG",
        "--cpp-arg",
        "-DNWB_CLI_SCALE=3",
        "--emit-cpp-externs",
        str(emitted_externs),
    ]
    result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
    if result.returncode != 0:
        raise AssertionError(f"--cpp-header compilation failed: {result.stdout}\n{result.stderr}")

    gen_header = (cpp_out / "consumer.adhd.h").read_text(encoding="utf-8")
    gen_source = (cpp_out / "consumer.adhd.cpp").read_text(encoding="utf-8")
    if "#include <sdk/widget.h>" not in gen_header or "::CliDemo::Widget" not in gen_header:
        raise AssertionError(f"generated header missing imported C++ includes/types:\n{gen_header}")
    if "::CliDemo::Mode::On" not in gen_source or "::CliDemo::ComputeValue" not in gen_source:
        raise AssertionError(f"generated source missing imported C++ symbols:\n{gen_source}")

    externs_text = emitted_externs.read_text(encoding="utf-8")
    if 'cpp_header("sdk/widget.h")' not in externs_text or 'extern "' in externs_text:
        raise AssertionError(f"unexpected emitted externs content:\n{externs_text}")
    if "ComputeValue" not in externs_text or "Widget" not in externs_text:
        raise AssertionError(f"emitted externs missing imported declarations:\n{externs_text}")

    dep_text = cpp_depfile.read_text(encoding="utf-8").replace("\\", "/").replace("/:/", ":/")
    if widget_header.as_posix().lower() not in dep_text.lower() or detail_header.as_posix().lower() not in dep_text.lower():
        raise AssertionError(f"depfile missing imported C++ headers:\n{dep_text}")

    if ninja:
        generated = (cpp_out / "consumer.adhd.h", cpp_out / "consumer.adhd.cpp")
        for path in generated:
            path.unlink()
        touch = "; ".join(f"open(r'{path.as_posix()}', 'a').close()" for path in generated)
        command_text = f'"{sys.executable}" -c "{touch}"'.replace("$", "$$")
        manifest = cpp_root / "build_cpp_dep.ninja"
        manifest.write_text(
            f"rule generate\n  command = {command_text}\n  depfile = {ninja_escape(cpp_depfile)}\n  deps = gcc\n"
            f"build {' '.join(ninja_escape(path) for path in generated)}: generate\n",
            encoding="utf-8",
        )
        result = subprocess.run([ninja, "-f", str(manifest)], cwd=cpp_root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
        if result.returncode != 0:
            raise AssertionError(f"Ninja failed on C++ depfile manifest: {result.stdout}\n{result.stderr}")
        result = subprocess.run([ninja, "-f", str(manifest), "-t", "deps", str(generated[0])], cwd=cpp_root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
        deps_out = result.stdout.replace("\\", "/").lower() if os.name == "nt" else result.stdout
        expected = (consumer, widget_header, detail_header)
        if result.returncode != 0 or any((p.as_posix().lower() if os.name == "nt" else p.as_posix()) not in deps_out for p in expected):
            raise AssertionError(f"Ninja -t deps missing imported C++ header deps:\n{result.stdout}\n{result.stderr}")
        timestamp = generated[0].stat().st_mtime_ns + 2_000_000_000
        os.utime(detail_header, ns=(timestamp, timestamp))
        result = subprocess.run([ninja, "-f", str(manifest)], cwd=cpp_root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
        if result.returncode != 0 or "[1/1]" not in result.stdout:
            raise AssertionError(f"Ninja did not rebuild after transitive C++ header changed: {result.stdout}\n{result.stderr}")

    standalone = cpp_src / "standalone.adhd"
    standalone.write_text(
        '#include "emitted.extern.adhd"\n'
        "u32 UseEmitted(in Widget w){\n"
        "    if(w.mode() == Mode::Off)\n"
        "        return 0u;\n"
        "    return ComputeValue(w.count());\n"
        "}\n",
        encoding="utf-8",
    )
    standalone_out = cpp_root / "standalone_out"
    result = subprocess.run(
        [str(compiler), "--input", str(standalone), "--output", str(standalone_out), "--include-dir", str(cpp_root)],
        cwd=root,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if result.returncode != 0:
        raise AssertionError(f"standalone compile with emitted externs failed: {result.stdout}\n{result.stderr}")
    standalone_hdr = (standalone_out / "standalone.adhd.h").read_text(encoding="utf-8")
    standalone_cpp = (standalone_out / "standalone.adhd.cpp").read_text(encoding="utf-8")
    if "#include <sdk/widget.h>" not in standalone_hdr or "::CliDemo::ComputeValue" not in (standalone_hdr + standalone_cpp):
        raise AssertionError("standalone compile did not emit C++ include/call from emitted externs")

    cache_hdr = sdk_dir / "cache_box.h"
    cache_hdr.write_text(
        "#pragma once\n"
        "namespace CliDemo{\n"
        "class CacheBox{\n"
        "public:\n"
        "    CacheBox() noexcept = default;\n"
        "    CacheBox(unsigned int v) noexcept : m_v(v){}\n"
        "    unsigned int get() const noexcept { return m_v; }\n"
        "private:\n"
        "    unsigned int m_v = 0u;\n"
        "};\n"
        "}\n",
        encoding="utf-8",
    )
    cache_src = cpp_src / "cache_roundtrip.adhd"
    cache_src.write_text(
        '[cpp_header("<sdk/cache_box.h>"), cpp_name("::CliDemo::CacheBox")]\n'
        "extern class CacheBox{\n"
        "    CacheBox();\n"
        "    CacheBox(in u32 v);\n"
        "    u32 get()const;\n"
        "}\n"
        "u32 ReadCacheBox(in CacheBox b){ return b.get(); }\n"
        "u32 MakeCacheBox(){ const CacheBox b(7u); return ReadCacheBox(b); }\n",
        encoding="utf-8",
    )
    cache_tmp = cpp_root / "exttrait_tmp"
    cache_tmp.mkdir()
    cache_env = dict(os.environ)
    cache_env["TMPDIR"] = str(cache_tmp)
    cache_env["TEMP"] = str(cache_tmp)
    cache_env["TMP"] = str(cache_tmp)
    cache_out1 = cpp_root / "cache_out1"
    cache_out2 = cpp_root / "cache_out2"
    cache_cmd1 = [
        str(compiler), "--input", str(cache_src), "--output", str(cache_out1), "--cpp-include-dir", str(cpp_inc),
    ]
    cache_cmd2 = [
        str(compiler), "--input", str(cache_src), "--output", str(cache_out2), "--cpp-include-dir", str(cpp_inc),
    ]
    res_c1 = subprocess.run(cache_cmd1, cwd=root, env=cache_env, capture_output=True, text=True, errors="replace", timeout=30, check=False)
    if res_c1.returncode != 0:
        raise AssertionError(f"extern trait cache run 1 failed: {res_c1.stdout}\n{res_c1.stderr}")
    resolver_src = (
        pathlib.Path(__file__).resolve().parents[2]
        / "core/metascript/adhd/clang/cpp_extern_trait_resolver.cpp"
    ).read_text(encoding="utf-8")
    ver_match = re.search(r"s_ExternTraitCacheVersion\s*=\s*(\d+)u;", resolver_src)
    if not ver_match:
        raise AssertionError("failed to extract s_ExternTraitCacheVersion from cpp_extern_trait_resolver.cpp")
    cache_ver = ver_match.group(1)
    cache_glob = f"nwb_adhd_exttraits_*_v{cache_ver}.bin"
    cache_files = list(cache_tmp.glob(cache_glob))
    if len(cache_files) != 1:
        raise AssertionError(f"expected 1 v{cache_ver} extern trait cache file after run 1, found: {cache_files}")
    mtime_after_first = cache_files[0].stat().st_mtime_ns
    res_c2 = subprocess.run(cache_cmd2, cwd=root, env=cache_env, capture_output=True, text=True, errors="replace", timeout=30, check=False)
    if res_c2.returncode != 0:
        raise AssertionError(f"extern trait cache run 2 failed: {res_c2.stdout}\n{res_c2.stderr}")
    cache_files_after = list(cache_tmp.glob(cache_glob))
    if len(cache_files_after) != 1 or cache_files_after[0].stat().st_mtime_ns != mtime_after_first:
        raise AssertionError(f"extern trait v{cache_ver} disk cache was not hit/reused on second invocation")
    if (cache_out1 / "cache_roundtrip.adhd.h").read_text(encoding="utf-8") != (cache_out2 / "cache_roundtrip.adhd.h").read_text(encoding="utf-8"):
        raise AssertionError("extern trait cache run 1 and run 2 produced differing headers")
    if (cache_out1 / "cache_roundtrip.adhd.cpp").read_text(encoding="utf-8") != (cache_out2 / "cache_roundtrip.adhd.cpp").read_text(encoding="utf-8"):
        raise AssertionError("extern trait cache run 1 and run 2 produced differing sources")

    err_other = cpp_src / "other.adhd"
    err_other.write_text("", encoding="utf-8")
    err_out = cpp_root / "err_out"
    err_out.mkdir()
    sentinel_hdr = err_out / "consumer.adhd.h"
    sentinel_cpp = err_out / "consumer.adhd.cpp"
    sentinel_ext = cpp_root / "sentinel.extern.adhd"
    sentinel_hdr.write_text("hdr sentinel", encoding="utf-8")
    sentinel_cpp.write_text("cpp sentinel", encoding="utf-8")
    sentinel_ext.write_text("ext sentinel", encoding="utf-8")

    multi_emit = subprocess.run(
        [str(compiler), "--input", str(consumer), "--input", str(err_other), "--output", str(err_out), "--emit-cpp-externs", str(sentinel_ext)],
        cwd=root,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if multi_emit.returncode == 0 or "single input file" not in multi_emit.stdout + multi_emit.stderr:
        raise AssertionError(f"--emit-cpp-externs with multiple inputs did not fail cleanly: {multi_emit.stdout}\n{multi_emit.stderr}")
    if sentinel_hdr.read_text(encoding="utf-8") != "hdr sentinel" or sentinel_cpp.read_text(encoding="utf-8") != "cpp sentinel" or sentinel_ext.read_text(encoding="utf-8") != "ext sentinel":
        raise AssertionError("--emit-cpp-externs error mutated sentinel files")

    missing_hdr = subprocess.run(
        [str(compiler), "--input", str(err_other), "--output", str(err_out), "--cpp-header", "nonexistent/missing.h"],
        cwd=root,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if missing_hdr.returncode == 0 or sentinel_hdr.read_text(encoding="utf-8") != "hdr sentinel" or sentinel_cpp.read_text(encoding="utf-8") != "cpp sentinel":
        raise AssertionError(f"missing --cpp-header did not fail without touching sentinels: {missing_hdr.stdout}\n{missing_hdr.stderr}")


def run_slang_extern_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    slang_root = root / "slang_import_cli"
    slang_inc = slang_root / "inc"
    sdk_dir = slang_inc / "shader_sdk"
    slang_src = slang_root / "src"
    slang_out = slang_root / "out"
    sdk_dir.mkdir(parents=True)
    slang_src.mkdir(parents=True)

    detail_header = sdk_dir / "native_detail.slangi"
    detail_header.write_text(
        "#pragma once\n"
        "enum NativeMode : uint32_t{\n"
        "    Off = 0u,\n"
        "    On = 1u\n"
        "};\n",
        encoding="utf-8",
    )
    ops_header = sdk_dir / "native_ops.slang"
    ops_header.write_text(
        "#pragma once\n"
        '#include "native_detail.slangi"\n'
        "#if defined(NWB_SLANG_CLI_ENABLED) && (NWB_SLANG_CLI_SCALE == 2)\n"
        "static const uint32_t kNativeScale = 2u;\n"
        "struct NativePacket{\n"
        "    uint count;\n"
        "    uint doubled() { return count * NWB_SLANG_CLI_SCALE; }\n"
        "};\n"
        "float NativeCompute(float x, NativeMode mode){\n"
        "    return mode == NativeMode::On ? x * kNativeScale : 0.0f;\n"
        "}\n"
        "#endif\n",
        encoding="utf-8",
    )

    consumer = slang_src / "consumer.adhd"
    consumer.write_text(
        '[shader("compute"), numthreads(1, 1, 1)]\n'
        "void main(){\n"
        "    NativePacket pkt;\n"
        "    pkt.count = kNativeScale;\n"
        "    const u32 d = pkt.doubled();\n"
        "    const f32 v = NativeCompute(cast<f32>(d), NativeMode::On);\n"
        "    if(v < 0.0f)\n"
        "        return;\n"
        "}\n",
        encoding="utf-8",
    )
    slang_depfile = slang_root / "consumer.d"
    emitted_externs = slang_root / "emitted.slang.extern.adhd"

    command = [
        str(compiler),
        "--input",
        str(consumer),
        "--output",
        str(slang_out),
        "--depfile",
        str(slang_depfile),
        "--slang-header",
        "shader_sdk/native_ops.slang",
        "--slang-include-dir",
        str(slang_inc),
        "--slang-define",
        "NWB_SLANG_CLI_ENABLED=1",
        "--slang-define",
        "NWB_SLANG_CLI_SCALE=2",
        "--emit-slang-externs",
        str(emitted_externs),
    ]
    result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
    if result.returncode != 0:
        raise AssertionError(f"--slang-header compilation failed: {result.stdout}\n{result.stderr}")

    gen_slang = (slang_out / "consumer.adhd.slangi").read_text(encoding="utf-8")
    if '#include "shader_sdk/native_ops.slang"' not in gen_slang:
        raise AssertionError(f"generated slang missing native header include:\n{gen_slang}")
    if "NativePacket" not in gen_slang or "NativeMode::On" not in gen_slang or "NativeCompute" not in gen_slang:
        raise AssertionError(f"generated slang missing imported native Slang symbols:\n{gen_slang}")

    externs_text = emitted_externs.read_text(encoding="utf-8")
    if 'slang_header("shader_sdk/native_ops.slang")' not in externs_text:
        raise AssertionError(f"emitted slang externs missing slang_header:\n{externs_text}")
    if "NativePacket" not in externs_text or "NativeCompute" not in externs_text:
        raise AssertionError(f"emitted slang externs missing imported decls:\n{externs_text}")

    dep_text = slang_depfile.read_text(encoding="utf-8").replace("\\", "/").replace("/:/", ":/").lower()
    if ops_header.as_posix().lower() not in dep_text or detail_header.as_posix().lower() not in dep_text:
        raise AssertionError(f"depfile missing imported Slang headers:\n{dep_text}")

    standalone = slang_src / "standalone.adhd"
    standalone.write_text(
        '#include "emitted.slang.extern.adhd"\n'
        '[shader("compute"), numthreads(1, 1, 1)]\n'
        "void main(){\n"
        "    const f32 v = NativeCompute(1.0f, NativeMode::On);\n"
        "    if(v < 0.0f)\n"
        "        return;\n"
        "}\n",
        encoding="utf-8",
    )
    standalone_out = slang_root / "standalone_out"
    result = subprocess.run(
        [
            str(compiler),
            "--input",
            str(standalone),
            "--output",
            str(standalone_out),
            "--include-dir",
            str(slang_root),
            "--slang-include-dir",
            str(slang_inc),
            "--slang-define",
            "NWB_SLANG_CLI_ENABLED=1",
            "--slang-define",
            "NWB_SLANG_CLI_SCALE=2",
        ],
        cwd=root,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if result.returncode != 0:
        raise AssertionError(f"standalone compile with emitted slang externs failed: {result.stdout}\n{result.stderr}")
    standalone_slang = (standalone_out / "standalone.adhd.slangi").read_text(encoding="utf-8")
    if '#include "shader_sdk/native_ops.slang"' not in standalone_slang or "NativeCompute(" not in standalone_slang:
        raise AssertionError(f"standalone slang output missing include or call:\n{standalone_slang}")


def run_shader_list_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    shader_root = root / "shader_list_cli"
    src_root = shader_root / "src"
    shader_dir = src_root / "impl" / "ecs_render" / "deferred" / "gpu"
    shader_dir.mkdir(parents=True)

    cs_file = shader_dir / "lighting_cs.adhd"
    cs_file.write_text(
        "[gpu_pipeline, shader_name(\"impl/ecs_render/deferred/lighting_cs\")]\r\n"
        "class DeferredLightingPipeline{\r\n"
        "    [numthreads(8, 8, 1), shader_opt(\"maximal\"), shader_define(\"FOO\", \"0\", \"1\")]\r\n"
        "    public void compute(){}\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    ps_file = shader_dir / "overlay_ps.adhd"
    ps_file.write_text(
        "[shader(\"fragment\"), shader_name(\"custom/ui/overlay_ps\")]\r\n"
        "f32x4 main(){ return f32x4(1.0f); }\r\n",
        encoding="utf-8",
    )

    gen_root = shader_root / "gen"
    list_out = gen_root / "impl" / "ecs_render" / "adhd_shaders.list"
    dep_out = gen_root / "impl" / "ecs_render" / "adhd_shaders.list.d"
    cmd = [
        str(compiler),
        "--input",
        str(cs_file),
        "--input",
        str(ps_file),
        "--emit-shader-list",
        str(list_out),
        "--depfile",
        str(dep_out),
        "-I",
        str(src_root),
    ]
    res1 = subprocess.run(cmd, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
    if res1.returncode != 0:
        raise AssertionError(f"standalone --emit-shader-list failed: {res1.stdout}\n{res1.stderr}")
    list_lines = [line.strip() for line in list_out.read_text(encoding="utf-8").splitlines() if line.strip()]
    expected_list_lines = sorted([cs_file.resolve().as_posix(), ps_file.resolve().as_posix()])
    if list_lines != expected_list_lines:
        raise AssertionError(f"unexpected --emit-shader-list output: {list_lines!r} != {expected_list_lines!r}")
    dep_text = dep_out.read_text(encoding="utf-8")
    if "lighting_cs.adhd" not in dep_text or "overlay_ps.adhd" not in dep_text:
        raise AssertionError(f"shader_list depfile missing shader inputs:\n{dep_text}")

    # Verify unchanged mtime preservation on repeated --emit-shader-list run
    old_ns = list_out.stat().st_mtime_ns - 5_000_000_000
    os.utime(list_out, ns=(old_ns, old_ns))
    recorded_mtime = list_out.stat().st_mtime_ns
    res2 = subprocess.run(cmd, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
    if res2.returncode != 0:
        raise AssertionError(f"repeated --emit-shader-list failed: {res2.stdout}\n{res2.stderr}")
    if list_out.stat().st_mtime_ns != recorded_mtime:
        raise AssertionError("identical --emit-shader-list output modified existing file mtime")

    # Verify retired --emit-shader-ids flag is rejected
    retired_res = subprocess.run(
        [str(compiler), "--input", str(cs_file), "--emit-shader-ids", str(gen_root / "retired.adhd"), "-I", str(src_root)],
        cwd=root,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if retired_res.returncode == 0:
        raise AssertionError("retired --emit-shader-ids flag was unexpectedly accepted")

    # Verify mixed pure-CPU + [gpu_pipeline] + [gpu_kernel] inputs auto-filter cleanly via --emit-shader-list
    non_shader = src_root / "helper.adhd"
    non_shader.write_text("const u32 kHelper = 1u;\r\n", encoding="utf-8")
    mixed_list_out = gen_root / "impl" / "ecs_render" / "mixed_shaders.list"
    kernel_src = src_root / "simple_kernel.adhd"
    kernel_src.write_text("[gpu_kernel(1)]\r\nvoid SimpleKernel(mut GpuSpan<u32> dst){ dst[GpuIndex()] = 1u; }\r\n", encoding="utf-8")
    res_mixed = subprocess.run(
        [
            str(compiler),
            "--input", str(non_shader),
            "--input", str(cs_file),
            "--input", str(kernel_src),
            "--emit-shader-list", str(mixed_list_out),
            "-I", str(src_root),
        ],
        cwd=root,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if res_mixed.returncode != 0:
        raise AssertionError(f"mixed --emit-shader-list failed: {res_mixed.stdout}\n{res_mixed.stderr}")
    mixed_list_lines = [line.strip() for line in mixed_list_out.read_text(encoding="utf-8").splitlines() if line.strip()]
    expected_mixed_paths = sorted([cs_file.resolve().as_posix(), kernel_src.resolve().as_posix()])
    if mixed_list_lines != expected_mixed_paths:
        raise AssertionError(f"unexpected --emit-shader-list output: {mixed_list_lines!r} != {expected_mixed_paths!r}")

    # Verify --emit-shader-list --depfile tracks transitive #include dependencies and --no-emit-slang skips .adhd.slangi
    leaf_inc = src_root / "leaf_inc.adhd"
    leaf_inc.write_text("const u32 s_LeafBias = 3u;\r\n", encoding="utf-8")
    mid_inc = src_root / "mid_inc.adhd"
    mid_inc.write_text('#include "leaf_inc.adhd"\r\nu32 MidBias(){ return s_LeafBias + 1u; }\r\n', encoding="utf-8")
    top_shader = src_root / "top_transitive_cs.adhd"
    top_shader.write_text('#include "mid_inc.adhd"\r\n[gpu_kernel(1)]\r\nvoid TopTransitive(mut GpuSpan<u32> dst){ dst[GpuIndex()] = MidBias(); }\r\n', encoding="utf-8")
    trans_list_out = gen_root / "impl" / "ecs_render" / "trans_shaders.list"
    trans_dep_out = gen_root / "impl" / "ecs_render" / "trans_shaders.list.d"
    res_trans = subprocess.run(
        [
            str(compiler),
            "--input", str(top_shader),
            "--emit-shader-list", str(trans_list_out),
            "--depfile", str(trans_dep_out),
            "-I", str(src_root),
        ],
        cwd=root,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if res_trans.returncode != 0:
        raise AssertionError(f"transitive --emit-shader-list failed: {res_trans.stdout}\n{res_trans.stderr}")
    trans_dep_text = trans_dep_out.read_text(encoding="utf-8")
    if "mid_inc.adhd" not in trans_dep_text or "leaf_inc.adhd" not in trans_dep_text:
        raise AssertionError(f"shader_list depfile missing transitive includes:\n{trans_dep_text}")

    no_slang_out = gen_root / "no_slang_out"
    no_slang_dep = gen_root / "no_slang_out" / "top_transitive_cs.d"
    res_no_slang = subprocess.run(
        [
            str(compiler),
            "--input", str(top_shader),
            "--output", str(no_slang_out),
            "--depfile", str(no_slang_dep),
            "--no-emit-slang",
            "-I", str(src_root),
        ],
        cwd=root,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if res_no_slang.returncode != 0:
        raise AssertionError(f"--no-emit-slang compile failed: {res_no_slang.stdout}\n{res_no_slang.stderr}")
    if not (no_slang_out / "top_transitive_cs.adhd.h").is_file() or not (no_slang_out / "top_transitive_cs.adhd.cpp").is_file():
        raise AssertionError("--no-emit-slang missing expected .adhd.h/.adhd.cpp outputs")
    if (no_slang_out / "top_transitive_cs.adhd.slangi").exists():
        raise AssertionError("--no-emit-slang unexpectedly wrote .adhd.slangi")
    no_slang_dep_text = no_slang_dep.read_text(encoding="utf-8")
    if ".adhd.slangi" in no_slang_dep_text or "leaf_inc.adhd" not in no_slang_dep_text:
        raise AssertionError(f"unexpected --no-emit-slang depfile:\n{no_slang_dep_text}")

    # Verify standalone cook-time #include_generated shader auto-defers with [shader_define] defaults, while missing regular #include (even under generated/) fails
    cook_deferred = src_root / "cook_deferred_cs.adhd"
    cook_deferred.write_text(
        "#if !defined(MODE)\r\n"
        "#error \"MODE must be defined\"\r\n"
        "#endif\r\n"
        "#include_generated \"foo/generated/bar.adhd\"\r\n"
        "[shader(\"compute\"), numthreads(1, 1, 1), shader_define(\"MODE\", \"0\", \"1\")]\r\n"
        "void main(){}\r\n",
        encoding="utf-8",
    )
    cook_deferred_pipe = src_root / "cook_deferred_pipe.adhd"
    cook_deferred_pipe.write_text(
        "#include_generated \"foo/generated/bar.adhd\"\r\n"
        "void DeferredHelper(){ CookOnlyHelperCall(); }\r\n"
        "[gpu_pipeline, shader_name(\"custom/cook_deferred_pipe\")]\r\n"
        "class CookDeferredPipePipeline{\r\n"
        "    [numthreads(8, 8, 1)]\r\n"
        "    public void compute(in u32 param){ DeferredHelper(); }\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    cook_host_consumer = src_root / "cook_host_consumer.adhd"
    cook_host_consumer.write_text(
        "#include <cook_deferred_pipe.adhd>\r\n"
        "u32 CheckHostConsumer(){\r\n"
        "    const u32 sz = GpuParamsByteSize(CookDeferredPipePipeline);\r\n"
        "    const auto id = GpuShaderId(CookDeferredPipePipeline, \"compute\");\r\n"
        "    if(id != id)\r\n"
        "        return 0u;\r\n"
        "    return sz;\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    deferred_out = root / "cook_deferred_out"
    res_deferred = subprocess.run(
        [
            str(compiler),
            "--input", str(cook_deferred),
            "--input", str(cook_deferred_pipe),
            "--input", str(cook_host_consumer),
            "--output", str(deferred_out),
            "-I", str(src_root),
        ],
        cwd=root,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if res_deferred.returncode != 0:
        raise AssertionError(f"cook-time generated-include shader + host consumer failed: {res_deferred.stdout}\n{res_deferred.stderr}")
    if not (deferred_out / "cook_deferred_cs.adhd.h").is_file() or not (deferred_out / "cook_deferred_cs.adhd.cpp").is_file():
        raise AssertionError("standalone cook-time deferred shader missing stub .adhd.h/.adhd.cpp")
    pipe_hdr = (deferred_out / "cook_deferred_pipe.adhd.h").read_text(encoding="utf-8")
    if "s_ComputeShaderAssetId" not in pipe_hdr or "struct Params final" not in pipe_hdr:
        raise AssertionError(f"cook-time deferred [gpu_pipeline] header missing host contract:\n{pipe_hdr}")
    host_hdr = (deferred_out / "cook_host_consumer.adhd.h").read_text(encoding="utf-8")
    if '#include "cook_deferred_pipe.adhd.h"' not in host_hdr:
        raise AssertionError(f"host consumer header missing pipeline include:\n{host_hdr}")

    # Verify transitive #include_generated does not falsely defer an independent local [gpu_pipeline] / GpuRunCpu
    cook_host_independent_gpu = src_root / "cook_host_independent_gpu.adhd"
    cook_host_independent_gpu.write_text(
        "#include <cook_deferred_pipe.adhd>\r\n"
        "[gpu_pipeline, shader_name(\"custom/local_cpu_comp\")]\r\n"
        "class LocalCpuComputePipe{\r\n"
        "    [numthreads(4, 1, 1)]\r\n"
        "    public void compute([semantic(\"SV_DispatchThreadID\")] in u32x3u tid, mut GpuSpan<u32> outBuf){\r\n"
        "        outBuf[tid.x] = tid.x + 1u;\r\n"
        "    }\r\n"
        "}\r\n"
        "void RunIndependentCpu(){\r\n"
        "    Vector<u32> outBuf(4u, 0u);\r\n"
        "    GpuRunCpu(LocalCpuComputePipe, 1u, 1u, 1u, outBuf);\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    # Verify a [gpu_pipeline] that transitively calls a helper in a file with skipped #include_generated still defers
    cook_helper_with_gen = src_root / "cook_helper_with_gen.adhd"
    cook_helper_with_gen.write_text(
        "#include_generated \"foo/generated/bar.adhd\"\r\n"
        "u32 TransitiveCookHelper(){ return MissingCookGenFn(); }\r\n",
        encoding="utf-8",
    )
    cook_transitive_gpu_consumer = src_root / "cook_transitive_gpu_consumer.adhd"
    cook_transitive_gpu_consumer.write_text(
        "#include <cook_helper_with_gen.adhd>\r\n"
        "[gpu_pipeline, shader_name(\"custom/transitive_cook_pipe\")]\r\n"
        "class TransitiveCookPipePipeline{\r\n"
        "    [numthreads(8, 8, 1)]\r\n"
        "    public void compute(in u32 param){ TransitiveCookHelper(); }\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    res_transitive_split = subprocess.run(
        [
            str(compiler),
            "--input", str(cook_host_independent_gpu),
            "--input", str(cook_transitive_gpu_consumer),
            "--output", str(deferred_out),
            "-I", str(src_root),
        ],
        cwd=root,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if res_transitive_split.returncode != 0:
        raise AssertionError(f"transitive #include_generated split test failed: {res_transitive_split.stdout}\n{res_transitive_split.stderr}")
    indep_slang = deferred_out / "cook_host_independent_gpu.adhd.slangi"
    if not indep_slang.is_file() or not indep_slang.read_text(encoding="utf-8").strip():
        raise AssertionError("independent local [gpu_pipeline] falsely deferred by transitive #include_generated")
    trans_hdr = (deferred_out / "cook_transitive_gpu_consumer.adhd.h").read_text(encoding="utf-8")
    if "s_ComputeShaderAssetId" not in trans_hdr or "struct Params final" not in trans_hdr:
        raise AssertionError(f"transitively deferred [gpu_pipeline] header missing host contract:\n{trans_hdr}")
    if (deferred_out / "cook_transitive_gpu_consumer.adhd.slangi").exists():
        raise AssertionError("transitively dependent [gpu_pipeline] unexpectedly emitted .adhd.slangi")

    bad_missing_inc = src_root / "bad_missing_inc_cs.adhd"
    bad_missing_inc.write_text(
        "#include \"does_not_exist.adhd\"\r\n"
        "[shader(\"compute\"), numthreads(1, 1, 1)]\r\n"
        "void main(){}\r\n",
        encoding="utf-8",
    )
    res_bad_inc = subprocess.run(
        [str(compiler), "--input", str(bad_missing_inc), "--output", str(deferred_out), "-I", str(src_root)],
        cwd=root,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if res_bad_inc.returncode == 0:
        raise AssertionError("standalone shader with missing non-generated include was unexpectedly accepted")

    bad_regular_gen_inc = src_root / "bad_regular_gen_inc_cs.adhd"
    bad_regular_gen_inc.write_text(
        "#include \"foo/generated/missing.adhd\"\r\n"
        "[shader(\"compute\"), numthreads(1, 1, 1)]\r\n"
        "void main(){}\r\n",
        encoding="utf-8",
    )
    res_bad_gen_inc = subprocess.run(
        [str(compiler), "--input", str(bad_regular_gen_inc), "--output", str(deferred_out), "-I", str(src_root)],
        cwd=root,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if res_bad_gen_inc.returncode == 0:
        raise AssertionError("regular #include referencing missing generated/ path was unexpectedly skipped")

    # Verify failure on prohibited shader cook attributes
    bad_shader = src_root / "bad_cook.adhd"
    for bad_text, expected_diag in (
        ("[shader(\"compute\"), shader_mesh_compute_shadow(true)]\r\nvoid main(){}\r\n", "'shader_mesh_compute_shadow' attribute is prohibited"),
        ("[shader(\"compute\"), shader_ray_query]\r\nvoid main(){}\r\n", "'shader_ray_query' attribute is prohibited"),
        ("[shader(\"compute\"), require(spvGroupNonUniform)]\r\nvoid main(){}\r\n", "'require' attribute is prohibited"),
    ):
        bad_shader.write_text(bad_text, encoding="utf-8")
        res_bad = subprocess.run(
            [str(compiler), "--input", str(bad_shader), "--emit-shader-list", str(list_out), "-I", str(src_root)],
            cwd=root,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=30,
            check=False,
        )
        if res_bad.returncode == 0 or expected_diag not in res_bad.stdout + res_bad.stderr:
            raise AssertionError(f"retired shader attr was unexpectedly accepted by --emit-shader-list: {res_bad.stdout}\n{res_bad.stderr}")

    # Verify same-TU [reflect] propagation & automatic private [owner_result] deduction
    auto_src = root / "auto_deduce.adhd"
    auto_out = root / "auto_deduce_out"
    auto_src.write_text(
        "class EmbeddedValue{ public u32 value = 1u; }\n"
        "[reflect] class ReflectedOwner{\n"
        "    public EmbeddedValue item;\n"
        "    private Vector<u8> bytes;\n"
        "    private Vector<u8> cloneBytes()const{ return this.bytes; }\n"
        "    public usize run()const{ return this.cloneBytes().size(); }\n"
        "}\n",
        encoding="utf-8",
    )
    auto_res = subprocess.run(
        [str(compiler), "--input", str(auto_src), "--output", str(auto_out)],
        cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False,
    )
    if auto_res.returncode != 0:
        raise AssertionError(f"auto_deduce compile failed: {auto_res.stdout}\n{auto_res.stderr}")
    auto_hdr = (auto_out / "auto_deduce.adhd.h").read_text(encoding="utf-8")
    auto_cpp = (auto_out / "auto_deduce.adhd.cpp").read_text(encoding="utf-8")
    if "class EmbeddedValue" not in auto_hdr or "EmbeddedValue::reflectedFieldName" not in auto_cpp:
        raise AssertionError("same-TU [reflect] propagation did not emit reflection for EmbeddedValue")
    if "__adhd_caller_arena = (*this->__adhd_arena)" not in (auto_hdr + auto_cpp):
        raise AssertionError("private method on arena-bearing class did not auto-deduce owner-arena return")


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
        ("PlatformStringView Convert(in StringView input){ return PlatformTextLiteral(input); }", False, "platform text requires a string literal"),
    )
    for text, success, expected in cases:
        source.write_text(text, encoding="utf-8")
        result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
        actual = (output / "visitor.adhd.h").read_text(encoding="utf-8") if result.returncode == 0 else result.stdout + result.stderr
        if (result.returncode == 0) != success or expected not in actual:
            raise AssertionError(f"unexpected generic visitor result: {actual}")


def check_unchanged_output_mtime_preserved(compiler: pathlib.Path, root: pathlib.Path) -> None:
    stable_dir = root / "stable_mtime"
    stable_dir.mkdir()
    source = stable_dir / "stable.adhd"
    output = stable_dir / "out"
    command = [str(compiler), "--input", str(source), "--output", str(output)]

    source.write_text("const u32 s_Stable = 1u;\n", encoding="utf-8")
    first = subprocess.run(command, cwd=stable_dir, capture_output=True, text=True, errors="replace", timeout=30, check=False)
    if first.returncode != 0:
        raise AssertionError(f"initial compile failed: {first.stdout}\n{first.stderr}")

    header = output / "stable.adhd.h"
    generated = output / "stable.adhd.cpp"
    old_ns = header.stat().st_mtime_ns - 5_000_000_000
    os.utime(header, ns=(old_ns, old_ns))
    os.utime(generated, ns=(old_ns, old_ns))
    recorded_hdr_mtime = header.stat().st_mtime_ns
    recorded_cpp_mtime = generated.stat().st_mtime_ns

    second = subprocess.run(command, cwd=stable_dir, capture_output=True, text=True, errors="replace", timeout=30, check=False)
    if second.returncode != 0:
        raise AssertionError(f"unchanged recompile failed: {second.stdout}\n{second.stderr}")
    if header.stat().st_mtime_ns != recorded_hdr_mtime or generated.stat().st_mtime_ns != recorded_cpp_mtime:
        raise AssertionError("identical compiler output modified existing file mtime")

    source.write_text("const u32 s_Stable = 2u;\n", encoding="utf-8")
    third = subprocess.run(command, cwd=stable_dir, capture_output=True, text=True, errors="replace", timeout=30, check=False)
    if third.returncode != 0:
        raise AssertionError(f"changed recompile failed: {third.stdout}\n{third.stderr}")
    if "2u" not in header.read_text(encoding="utf-8") or header.stat().st_mtime_ns <= recorded_hdr_mtime:
        raise AssertionError("changed compiler output did not update file content and mtime")


def check_asset_cook_roles(compiler: pathlib.Path, root: pathlib.Path) -> None:
    source = root / "cook_roles.adhd"
    output = root / "cook_role_output"
    command = [
        str(compiler),
        "--input", str(source),
        "--output", str(output),
        "--subsystem-header", "<impl/assets_subsystem/asset.adhd.h>",
        "--subsystem-family", "::NWB::Impl::ISubsystem",
        "--subsystem-descriptor", "::NWB::Impl::SubsystemFieldValueDescriptor",
        "--subsystem-load-fn", "::NWB::Impl::LoadSubsystemBinary",
        "--subsystem-validate-fn", "::NWB::Impl::ValidateSubsystemPayload",
    ]

    def check(text: str, expected: str, success: bool) -> None:
        source.write_text(text, encoding="utf-8")
        result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
        actual = (output / "cook_roles.adhd.cpp").read_text(encoding="utf-8") if result.returncode == 0 else result.stdout + result.stderr
        if (result.returncode == 0) != success or expected not in actual:
            raise AssertionError(f"unexpected asset role result: {actual}")

    asset = '[asset("sample")] class Sample{ public b8 loadBinary(in Span<u8> bytes); }\n'
    entry = 'class Entry{ public Name path = s_NameNone; }\n'
    subsystem = '[subsystem("group")] class Group{ public AssetRef<Sample> owner; }\n'
    source.write_text(asset + subsystem, encoding="utf-8")
    no_sub_cfg = subprocess.run([str(compiler), "--input", str(source), "--output", str(output)], cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
    if no_sub_cfg.returncode == 0 or "subsystem codegen configuration" not in (no_sub_cfg.stdout + no_sub_cfg.stderr):
        raise AssertionError(f"expected subsystem without CLI config to fail: {no_sub_cfg.stdout}\n{no_sub_cfg.stderr}")
    registration = "register_asset Group using TypedAssetRegistration<IAsset, Group, Entry>; "
    check(asset + subsystem + registration, "Group, Entry> s_GroupAssetRegistrar", True)
    check(asset + subsystem + "register_asset Group using u32;", "requires a codec registrar", False)
    check(asset + "register_asset Sample;", "expected 'using'", False)
    check(asset + "register_asset Entry using AssetCodecRegistration<Entry>;", "requires an asset or a subsystem", False)
    check(asset + subsystem + registration * 2, "duplicate asset registration", False)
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


def clang_isa_flags(clang_exe: str) -> list[str]:
    res = subprocess.run([clang_exe, "-dumpmachine"], capture_output=True, text=True, errors="replace", timeout=10, check=False)
    triple = res.stdout.strip().lower() if res.returncode == 0 else platform.machine().lower()
    if triple.startswith(("x86_64", "amd64", "i686", "i386")):
        return ["-mavx2", "-mfma", "-mf16c", "-msse4.2"]
    return []


def clang_cpp_common_flags(clang_exe: str, repo_root: pathlib.Path, gen_include_dir: pathlib.Path) -> list[str]:
    return [
        "-std=c++2c",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-fno-rtti",
        *clang_isa_flags(clang_exe),
        "-DFOUNDATION_DEBUG",
        "-D__TBB_NO_IMPLICIT_LINKAGE=1",
        "-D__TBBMALLOC_NO_IMPLICIT_LINKAGE=1",
        "-I", str(repo_root),
        "-I", str(gen_include_dir),
        "-isystem", str(repo_root / "3rd_parties" / "tsl"),
        "-isystem", str(repo_root / "3rd_parties" / "oneTBB" / "include"),
    ]


def find_slangc(compiler: pathlib.Path) -> pathlib.Path | None:
    exe_name = "slangc.exe" if sys.platform == "win32" else "slangc"
    same_dir = compiler.resolve().parent / exe_name
    if same_dir.is_file():
        return same_dir
    found = shutil.which("slangc")
    return pathlib.Path(found) if found else None


def strip_msvc_debug_leak_report(text: str) -> str:
    leak_header = "Detected memory leaks!"
    leak_dumping = "Dumping objects ->"
    leak_complete = "Object dump complete."
    leak_pos = text.find(leak_header)
    if leak_pos < 0:
        return text
    if leak_pos > 0 and text[leak_pos - 1] not in ("\n", "\r"):
        return text
    dump_pos = text.find(leak_dumping, leak_pos + len(leak_header))
    if dump_pos < 0:
        return text
    complete_pos = text.find(leak_complete, dump_pos + len(leak_dumping))
    if complete_pos < 0:
        return text
    if text[complete_pos + len(leak_complete):].strip():
        return text
    return text[:leak_pos].strip()


def run_slang_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    import re

    slang_src = root / "slang_src"
    slang_out = root / "slang_out"
    slang_src.mkdir()
    slang_out.mkdir()

    common_adhd = slang_src / "shared_types.adhd"
    common_adhd.write_text(
        "enum<u32> KernelMode{\n"
        "    Fast = 0u,\n"
        "    Accurate = 1u,\n"
        "}\n"
        "flag<u32> KernelFlags{\n"
        "    None = 0u,\n"
        "    NormalizeInput,\n"
        "    ClampOutput,\n"
        "}\n"
        "interface IScaler{\n"
        "    f32 evaluate(in f32 x)const;\n"
        "    void setBias(in f32 b);\n"
        "}\n"
        "class LinearScaler : IScaler{\n"
        "    public u8 tag = 7u;\n"
        "    public f32 scale;\n"
        "    public f32 bias = 0.25f;\n"
        "    public LinearScaler(in f32 s){\n"
        "        this.scale = s;\n"
        "    }\n"
        "    public f32 evaluate(in f32 x)const override{\n"
        "        return Clamp(x * this.scale + this.bias, 0.0f, f32.max);\n"
        "    }\n"
        "    public void setBias(in f32 b)override{\n"
        "        this.bias = b;\n"
        "    }\n"
        "}\n"
        "class BodyState{\n"
        "    public f32x3u position = f32x3u(0.0f, 0.0f, 0.0f);\n"
        "    public f32x3u velocity = f32x3u(0.0f, 0.0f, 0.0f);\n"
        "    public f32 mass = 1.0f;\n"
        "}\n",
        encoding="utf-8",
    )

    kernel_adhd = slang_src / "shared_kernel.adhd"
    kernel_adhd.write_text(
        '#include "shared_types.adhd"\n'
        "const f32 kMix = 0.5f;\n"
        "class CpuOnlyStats{\n"
        "    public u32 iterations = 0u;\n"
        "}\n"
        "class MockCmdList{\n"
        "    public u32 pushCalls = 0u;\n"
        "    public u32 dispatchCalls = 0u;\n"
        "    public u32 lastGroupX = 0u;\n"
        "    public u32 lastCountX = 0u;\n"
        "    public void bindKernel(in Name shaderAssetId, in StringView variantName){\n"
        "    }\n"
        "    public void declareKernelResources<BindingsT>(in BindingsT bindings){\n"
        "    }\n"
        "    public void setPushConstants<ParamsT>(in ParamsT p){\n"
        "        this.pushCalls = this.pushCalls + 1u;\n"
        "    }\n"
        "    public void dispatch(in u32 gx, in u32 gy, in u32 gz){\n"
        "        this.dispatchCalls = this.dispatchCalls + 1u;\n"
        "        this.lastGroupX = gx;\n"
        "        this.lastCountX = gy * gz;\n"
        "    }\n"
        "}\n"
        "f32 RunSharedStep<T : IScaler>(mut T scaler, in f32x3u v, in KernelMode mode, in KernelFlags flags){\n"
        "    scaler.setBias(0.5f);\n"
        "    const VectorSingle vec = VectorSingle(v, 1.0f);\n"
        "    const f32 lenSq = LengthSq(vec.xyz);\n"
        "    Array<f32, 2> weights = Array<f32, 2>(0.25f, 0.75f);\n"
        "    f32 wSum = 0.0f;\n"
        "    for(in f32 w : weights){\n"
        "        wSum = wSum + w;\n"
        "    }\n"
        "    Optional<f32> maybe;\n"
        "    if((flags & KernelFlags::ClampOutput) != KernelFlags::None){\n"
        "        maybe = Optional<f32>(scaler.evaluate(lenSq + wSum));\n"
        "    }\n"
        "    f32 outVal = Lerp(kMix, scaler.evaluate(wSum), 0.5f);\n"
        "    if(maybe.has_value()){\n"
        "        outVal = maybe.value();\n"
        "    }\n"
        "    const u32 bits = bit_cast<u32>(outVal);\n"
        "    outVal = bit_cast<f32>(bits);\n"
        "    switch(mode){\n"
        "    case KernelMode::Fast:{\n"
        "        return outVal;\n"
        "    }\n"
        "    default:{\n"
        "        return Sqrt(Max(outVal, 0.0f));\n"
        "    }\n"
        "    }\n"
        "}\n"
        "[gpu_kernel(64)]\n"
        "void StepBodies(mut GpuSpan<BodyState> bodies, in VectorSingle gravity, in f32 dt, in b8 active){\n"
        "    const u32 i = GpuIndex();\n"
        "    if(!active){\n"
        "        return;\n"
        "    }\n"
        "    LinearScaler scaler = LinearScaler(2.0f);\n"
        "    const f32 scale = RunSharedStep(scaler, bodies[i].position, KernelMode::Accurate, KernelFlags::ClampOutput);\n"
        "    const VectorSingle vel = VectorSingle(bodies[i].velocity, 0.0f) + gravity * (dt * scale);\n"
        "    const VectorSingle pos = VectorSingle(bodies[i].position, 0.0f) + vel * dt;\n"
        "    bodies[i].velocity = vel.xyz;\n"
        "    bodies[i].position = pos.xyz;\n"
        "}\n"
        "class PipeVertIn{\n"
        "    public f32x3u pos;\n"
        "}\n"
        "class PipeVertOut{\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\n"
        "    public f32x3u color = f32x3u(0.0f);\n"
        "}\n"
        "[gpu_pipeline]\n"
        "class SimpleShader{\n"
        "    private f32x4 tintColor(in f32x3u c, in VectorSingle tint)const{\n"
        "        return f32x4(VectorSingle(c, 1.0f) * tint);\n"
        "    }\n"
        "    public PipeVertOut vertex(in PipeVertIn v, in MatrixSingle mvp){\n"
        "        PipeVertOut o;\n"
        "        o.svPos = Mul(mvp, VectorSingle(v.pos, 1.0f));\n"
        "        o.color = v.pos;\n"
        "        return o;\n"
        "    }\n"
        "    public f32x4 fragment(in PipeVertOut v, in VectorSingle tint){\n"
        "        return this.tintColor(v.color, tint);\n"
        "    }\n"
        "}\n"
        "void LaunchSimulation(mut MockCmdList cmd, mut GpuSpan<BodyState> bodies, in VectorSingle gravity, in f32 dt){\n"
        "    CpuOnlyStats stats;\n"
        "    stats.iterations = 1u;\n"
        "    GpuDispatch(cmd, StepBodies, bodies.size(), bodies, gravity, dt, true);\n"
        "    gpu_for(cmd, u32 i = 0u; i < bodies.size(); ++i){\n"
        "        bodies[i].mass = bodies[i].mass * dt;\n"
        "    }\n"
        "}\n",
        encoding="utf-8",
    )

    rejected_target_cmd = [
        str(compiler),
        "--input",
        str(common_adhd),
        "--output",
        str(slang_out),
        "--target",
        "slang",
    ]
    rejected_target_res = subprocess.run(rejected_target_cmd, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
    if rejected_target_res.returncode == 0:
        raise AssertionError("removed '--target' option unexpectedly succeeded")

    ns_map = root / "slang_namespaces.txt"
    ns_map.write_text(
        f"{common_adhd.resolve()}\tNWB::ShaderShared\n"
        f"{kernel_adhd.resolve()}\tNWB::ShaderShared\n",
        encoding="utf-8",
    )

    pure_cpu_dep = root / "pure_cpu.d"
    pure_cpu_res = subprocess.run(
        [
            str(compiler),
            "--input", str(common_adhd),
            "--output", str(slang_out),
            "--include-dir", str(slang_src),
            "--namespace", "NWB::ShaderShared",
            "--namespace-map", str(ns_map),
            "--depfile", str(pure_cpu_dep),
        ],
        cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False,
    )
    if pure_cpu_res.returncode != 0:
        raise AssertionError(f"pure CPU compile of shared_types.adhd failed:\n{pure_cpu_res.stdout}\n{pure_cpu_res.stderr}")
    if not (slang_out / "shared_types.adhd.h").is_file() or not (slang_out / "shared_types.adhd.cpp").is_file():
        raise AssertionError("shared_types.adhd missing C++ outputs")
    if (slang_out / "shared_types.adhd.slangi").exists():
        raise AssertionError("pure CPU shared_types.adhd unexpectedly emitted .adhd.slangi")
    if ".adhd.slangi" in pure_cpu_dep.read_text(encoding="utf-8"):
        raise AssertionError("pure CPU depfile unexpectedly tracked .adhd.slangi")

    mixed_dep = root / "mixed_gpu.d"
    mixed_res = subprocess.run(
        [
            str(compiler),
            "--input", str(kernel_adhd),
            "--output", str(slang_out),
            "--include-dir", str(slang_src),
            "--namespace", "NWB::ShaderShared",
            "--namespace-map", str(ns_map),
            "--depfile", str(mixed_dep),
        ],
        cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False,
    )
    if mixed_res.returncode != 0:
        raise AssertionError(f"unified compile of shared_kernel.adhd failed:\n{mixed_res.stdout}\n{mixed_res.stderr}")

    for suffix in (".adhd.h", ".adhd.cpp", ".adhd.slangi"):
        if not (slang_out / f"shared_kernel{suffix}").is_file():
            raise AssertionError(f"missing expected output shared_kernel{suffix}")

    dep_text = mixed_dep.read_text(encoding="utf-8")
    if "shared_kernel.adhd.slangi" not in dep_text or "shared_types.adhd" not in dep_text:
        raise AssertionError(f"depfile did not list .adhd.slangi or included .adhd:\n{dep_text}")

    kernel_slangi = slang_out / "shared_kernel.adhd.slangi"
    kernel_slangi_text = kernel_slangi.read_text(encoding="utf-8")
    if any(line.lstrip().startswith("#include") and '.adhd.slangi"' in line for line in kernel_slangi_text.splitlines()):
        raise AssertionError(f"self-contained .adhd.slangi still contains nested #include:\n{kernel_slangi_text}")
    if "CpuOnlyStats" in kernel_slangi_text or "void LaunchSimulation" in kernel_slangi_text:
        raise AssertionError(f"CPU-only declarations leaked into .adhd.slangi:\n{kernel_slangi_text}")
    if "struct BodyState" not in kernel_slangi_text or "struct LinearScaler" not in kernel_slangi_text:
        raise AssertionError(f"imported GPU-reachable types missing from self-contained .adhd.slangi:\n{kernel_slangi_text}")

    slangc = find_slangc(compiler)
    if slangc is None:
        raise AssertionError("slangc executable was not found in repository build tree or PATH")

    gpu_for_match = re.search(r"void\s+(GpuFor_\w+)\(", kernel_slangi_text)
    if not gpu_for_match:
        raise AssertionError(f"synthesized gpu_for kernel missing from .adhd.slangi:\n{kernel_slangi_text}")
    gpu_for_entry = gpu_for_match.group(1)

    for stage_name, entry_name in (
        ("compute", "StepBodies"),
        ("compute", gpu_for_entry),
        ("vertex", "SimpleShader_vertex"),
        ("fragment", "SimpleShader_fragment"),
    ):
        spv_out = slang_out / f"{entry_name}.spv"
        slangc_res = subprocess.run(
            [str(slangc), "-lang", "slang", str(kernel_slangi), "-target", "spirv", "-capability", "spirv_1_5", "-stage", stage_name, "-entry", entry_name, "-o", str(spv_out)],
            cwd=slang_out,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=30,
            check=False,
        )
        if slangc_res.returncode != 0 or not spv_out.is_file() or spv_out.stat().st_size == 0:
            raise AssertionError(f"slangc SPIR-V compilation of {entry_name} ({stage_name}) failed:\n{slangc_res.stdout}\n{slangc_res.stderr}\n{kernel_slangi_text}")

    clang_exe = shutil.which("clang++")
    if clang_exe is not None:
        repo_root = pathlib.Path(__file__).resolve().parents[2]
        driver_cpp = slang_out / "host_dispatch_driver.cpp"
        driver_exe = slang_out / "host_dispatch_driver"
        driver_cpp.write_text(
            '#include "shared_kernel.adhd.h"\n'
            "#include <cassert>\n"
            "#include <cstring>\n\n"
            "struct CaptureCmd final{\n"
            "    NWB::ShaderShared::StepBodiesGpuKernel::Params stepParams{};\n"
            "    NWB::ShaderShared::SimpleShader::Params pipeParams{};\n"
            "    u32 pushCount = 0u;\n"
            "    u32 dispatchCount = 0u;\n"
            "    u32 lastGroupX = 0u;\n"
            "    u32 lastGroupY = 0u;\n"
            "    u32 lastGroupZ = 0u;\n"
            "    void bindKernel(const ::Name&, ::AStringView){\n"
            "    }\n"
            "    template<usize N>\n"
            "    void declareKernelResources(const ::GpuResourceBindings<N>&){\n"
            "    }\n"
            "    void setPushConstants(const NWB::ShaderShared::StepBodiesGpuKernel::Params& p){\n"
            "        this->stepParams = p;\n"
            "        this->pushCount += 1u;\n"
            "    }\n"
            "    void setPushConstants(const NWB::ShaderShared::SimpleShader::Params& p){\n"
            "        this->pipeParams = p;\n"
            "        this->pushCount += 1u;\n"
            "    }\n"
            "    template<typename ParamsT>\n"
            "    void setPushConstants(const ParamsT&){\n"
            "        this->pushCount += 1u;\n"
            "    }\n"
            "    void dispatch(u32 gx, u32 gy, u32 gz){\n"
            "        this->dispatchCount += 1u;\n"
            "        this->lastGroupX = gx;\n"
            "        this->lastGroupY = gy;\n"
            "        this->lastGroupZ = gz;\n"
            "    }\n"
            "};\n\n"
            "int main(){\n"
            "    ::GpuSpan<NWB::ShaderShared::BodyState> bodies{};\n"
            "    bodies.slot = 7u;\n"
            "    bodies.count = 130u;\n"
            "    bodies.byteOffset = 64u;\n"
            "    CaptureCmd cap;\n"
            "    NWB::ShaderShared::StepBodiesGpuKernel::Dispatch(\n"
            "        cap, bodies.size(), bodies, ::VectorSet(0.0f, -9.8f, 0.0f, 0.0f), 0.25f, true\n"
            "    );\n"
            "    assert(cap.pushCount == 1u);\n"
            "    assert(cap.dispatchCount == 1u);\n"
            "    assert(cap.lastGroupX == 3u && cap.lastGroupY == 1u && cap.lastGroupZ == 1u);\n"
            "    assert(cap.stepParams.__adhd_count_x == 130u);\n"
            "    assert(cap.stepParams.bodies_slot == 7u && cap.stepParams.bodies_count == 130u && cap.stepParams.bodies_byteOffset == 64u);\n"
            "    assert(cap.stepParams.active == 1u);\n"
            "    assert(cap.stepParams.dt == 0.25f);\n"
            "    assert(std::strcmp(NWB::ShaderShared::SimpleShader::s_VertexEntryName, \"SimpleShader_vertex\") == 0);\n"
            "    assert(std::strcmp(NWB::ShaderShared::SimpleShader::s_FragmentEntryName, \"SimpleShader_fragment\") == 0);\n"
            "    NWB::ShaderShared::SimpleShader::BindParams(cap, ::MatrixIdentity(), ::VectorSet(1.0f, 2.0f, 3.0f, 4.0f));\n"
            "    assert(cap.pushCount == 2u);\n"
            "    assert(cap.pipeParams.tint.x == 1.0f && cap.pipeParams.tint.w == 4.0f);\n"
            "    NWB::ShaderShared::MockCmdList mockCmd;\n"
            "    NWB::ShaderShared::LaunchSimulation(mockCmd, bodies, ::VectorSet(0.0f, -9.8f, 0.0f, 0.0f), 0.5f);\n"
            "    assert(mockCmd.pushCalls == 2u && mockCmd.dispatchCalls == 2u && mockCmd.lastGroupX == 3u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        cpp_build = subprocess.run(
            [
                clang_exe,
                *clang_cpp_common_flags(clang_exe, repo_root, slang_out),
                str(driver_cpp),
                str(slang_out / "shared_types.adhd.cpp"),
                str(slang_out / "shared_kernel.adhd.cpp"),
                "-o", str(driver_exe),
            ],
            cwd=repo_root,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=60,
            check=False,
        )
        if cpp_build.returncode != 0:
            raise AssertionError(
                f"clang++ build of mixed CPU+GPU harness failed:\n{cpp_build.stdout}\n{cpp_build.stderr}\n"
                f"Header:\n{(slang_out / 'shared_kernel.adhd.h').read_text(encoding='utf-8')}\n"
                f"Source:\n{(slang_out / 'shared_kernel.adhd.cpp').read_text(encoding='utf-8')}"
            )
        run_res = subprocess.run([str(driver_exe)], cwd=slang_out, capture_output=True, text=True, timeout=15, check=False)
        if run_res.returncode != 0:
            raise AssertionError(f"host dispatch runtime check failed ({run_res.returncode}):\n{run_res.stdout}\n{run_res.stderr}")

    shader_cases = (
        (
            "compute_stage.adhd",
            "class PushData{ public f16 scale = 0.0h; public u32 count = 0u; }\n"
            "[push_constant] ConstantBuffer<PushData> g_Push;\n"
            "[vk_binding(0, 0)] RWStructuredBuffer<u32> g_Out;\n"
            "[groupshared] Array<u32, 8> s_Cache;\n"
            "[shader(\"compute\"), numthreads(8, 1, 1)]\n"
            "void ComputeMain([semantic(\"SV_DispatchThreadID\")] in u32x3u tid, [semantic(\"SV_GroupIndex\")] in u32 gidx){\n"
            "    f16 acc = 1.0h;\n"
            "    [unroll(2)]\n"
            "    for(u32 i = 0u; i < 2u; ++i){\n"
            "        acc = acc + g_Push.scale;\n"
            "    }\n"
            "    s_Cache[gidx] = cast<u32>(acc);\n"
            "    GroupMemoryBarrierWithGroupSync();\n"
            "    if(gidx < g_Push.count){\n"
            "        g_Out[tid.x] = s_Cache[gidx];\n"
            "    }\n"
            "}\n",
            (("compute", "ComputeMain", []),),
        ),
        (
            "graphics_stages.adhd",
            "class PushData{ public u32 texIdx = 0u; public f32 alphaCutoff = 0.5f; }\n"
            "class VsIn{ [vk_location(0)] public f32x3u pos; [vk_location(1)] public f32x2u uv; }\n"
            "class VsOut{ [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f); [vk_location(0)] public f32x2u uv; }\n"
            "[push_constant] ConstantBuffer<PushData> g_Push;\n"
            "[vk_binding(0, 0)] UnboundedArray<Texture2D<f32x4>> g_Textures;\n"
            "[vk_binding(1, 0)] SamplerState g_Sampler;\n"
            "[shader(\"vertex\")]\n"
            "VsOut VertexMain(in VsIn input){\n"
            "    VsOut vout;\n"
            "    vout.svPos = f32x4(input.pos.x, input.pos.y, input.pos.z, 1.0f);\n"
            "    vout.uv = input.uv;\n"
            "    return vout;\n"
            "}\n"
            "[shader(\"fragment\"), earlydepthstencil, return_semantic(\"SV_Target0\")]\n"
            "f32x4 FragmentMain(in VsOut fin){\n"
            "    const f32x4 color = g_Textures[NonUniformResourceIndex(g_Push.texIdx)].Sample(g_Sampler, fin.uv);\n"
            "    [branch]\n"
            "    if(color.a < g_Push.alphaCutoff){\n"
            "        discard;\n"
            "    }\n"
            "    return color;\n"
            "}\n",
            (("vertex", "VertexMain", []), ("fragment", "FragmentMain", [])),
        ),
        (
            "mesh_stage.adhd",
            "class MeshPayload{ public u32 baseVertex = 0u; }\n"
            "class MeshVertex{ [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f); [vk_location(0)] public f16x4 color = f16x4(0.0h); }\n"
            "[shader(\"mesh\"), outputtopology(\"triangle\"), numthreads(1, 1, 1)]\n"
            "void MeshMain(out OutputVertices<MeshVertex, 3> verts, out OutputIndices<u32x3u, 1> tris, in MeshPayload p){\n"
            "    SetMeshOutputCounts(3u, 1u);\n"
            "    MeshVertex v;\n"
            "    v.svPos = f32x4(0.0f, 0.0f, 0.0f, 1.0f);\n"
            "    v.color = f16x4(1.0h, 0.5h, 0.25h, 1.0h);\n"
            "    [loop]\n"
            "    for(u32 i = 0u; i < 3u; ++i){\n"
            "        verts[i] = v;\n"
            "    }\n"
            "    tris[0] = u32x3u(p.baseVertex, p.baseVertex + 1u, p.baseVertex + 2u);\n"
            "}\n",
            (("mesh", "MeshMain", ["-capability", "spirv_1_5"]),),
        ),
        (
            "rayquery_stage.adhd",
            "[vk_binding(0, 0)] RaytracingAccelerationStructure g_Tlas;\n"
            "[vk_binding(1, 0)] RWByteAddressBuffer g_Out;\n"
            "[shader(\"compute\"), numthreads(1, 1, 1)]\n"
            "void RayQueryMain([semantic(\"SV_DispatchThreadID\")] in u32x3u tid){\n"
            "    RayDesc ray;\n"
            "    ray.Origin = f32x3u(0.0f, 0.0f, 0.0f);\n"
            "    ray.TMin = 0.001f;\n"
            "    ray.Direction = f32x3u(0.0f, 0.0f, 1.0f);\n"
            "    ray.TMax = 100.0f;\n"
            "    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;\n"
            "    q.TraceRayInline(g_Tlas, RAY_FLAG_NONE, 255u, ray);\n"
            "    while(q.Proceed()){\n"
            "    }\n"
            "    if(q.CommittedStatus() == COMMITTED_TRIANGLE_HIT){\n"
            "        g_Out.Store(tid.x * 4u, 1u);\n"
            "    }\n"
            "}\n",
            (("compute", "RayQueryMain", ["-capability", "spirv_1_5+spvRayQueryKHR"]),),
        ),
    )

    stage_out = root / "shader_stage_out"
    stage_out.mkdir()
    for filename, source_text, invocations in shader_cases:
        adhd_file = slang_src / filename
        adhd_file.write_text(source_text, encoding="utf-8")

        compile_res = subprocess.run(
            [str(compiler), "--input", str(adhd_file), "--output", str(stage_out), "--namespace", "NWB::ShaderStage"],
            cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False,
        )
        if compile_res.returncode != 0:
            raise AssertionError(f"unified compile failed for {filename}:\n{compile_res.stdout}\n{compile_res.stderr}")

        emitted_slang = stage_out / f"{adhd_file.stem}.adhd.slangi"
        if not emitted_slang.is_file():
            raise AssertionError(f"missing emitted slang file for {filename}")

        for stage_name, entry_name, extra_args in invocations:
            spv_stage = stage_out / f"{adhd_file.stem}_{entry_name}.spv"
            slangc_cmd = [
                str(slangc),
                "-lang", "slang",
                str(emitted_slang),
                "-I", str(stage_out),
                "-target", "spirv",
                *extra_args,
                "-stage", stage_name,
                "-entry", entry_name,
                "-o", str(spv_stage),
            ]
            spv_res = subprocess.run(slangc_cmd, cwd=stage_out, capture_output=True, text=True, errors="replace", timeout=30, check=False)
            if spv_res.returncode != 0 or not spv_stage.is_file() or spv_stage.stat().st_size == 0:
                raise AssertionError(
                    f"slangc SPIR-V compilation failed for {filename} ({stage_name}:{entry_name}):\n"
                    f"{spv_res.stdout}\n{spv_res.stderr}\nEmitted Slang:\n{emitted_slang.read_text(encoding='utf-8')}"
                )

    shared_simd_src = slang_src / "shared_math_simd.adhd"
    shared_simd_src.write_text(
        "class SharedMaterial{\r\n"
        "    public f32x4 tint = f32x4(1.0f, 0.5f, 0.25f, 1.0f);\r\n"
        "    public f32x3u normal = f32x3u(0.0f, 1.0f, 0.0f);\r\n"
        "}\r\n"
        "f32 EvaluateSharedSimd(in SharedMaterial mat, in f32x3u pos3, in f32x2u uvA, in f32x2u uvB, in f32x3x4u xform, in MatrixSingle viewProj, mut f32x4u outVec, mut u32x4u outBits){\r\n"
        "    const VectorSingle regPos = VectorSingle(pos3, 1.0f);\r\n"
        "    const VectorSingle regPad = VectorSingle(pos3);\r\n"
        "    const VectorSingle regNormal = VectorSingle(mat.normal);\r\n"
        "    const MatrixSingle regXform = MatrixSingle(xform);\r\n"
        "    const MatrixDouble regDoubleId = MatrixIdentity<MatrixDouble>();\r\n"
        "    const VectorSingle regCross = Cross(regPos, VectorSingle(0.0f, 1.0f, 0.0f, 0.0f));\r\n"
        "    const VectorSingle regNorm = Normalize(regPos.xyz);\r\n"
        "    const VectorSingle regRefl = Reflect(regNorm.xyz, regNormal.xyz);\r\n"
        "    const VectorSingle regRefr = Refract(regNorm.xyz, regNormal.xyz, 0.75f);\r\n"
        "    const VectorSingle regMul = Mul(regPos, Inverse(viewProj));\r\n"
        "    const VectorSingle regMulXf = Mul(regXform, VectorSingle(regRefl.xyz, 1.0f));\r\n"
        "    const f32 detVal = Determinant(regXform) + Determinant(viewProj) + MatrixDeterminant(viewProj).x + cast<f32>(Determinant(regDoubleId));\r\n"
        "    const VectorSingle c1 = VectorSingle(uvA, uvB);\r\n"
        "    const VectorSingle c2 = VectorSingle(mat.tint);\r\n"
        "    const VectorSingle comb = c1 + c2 * 0.5f;\r\n"
        "    const VectorSingle swiz = comb.yxwz;\r\n"
        "    VectorSingle sVec = VectorSingle(0.0f);\r\n"
        "    VectorSingle cVec = VectorSingle(0.0f);\r\n"
        "    SinCos(Radians(Degrees(regNorm)), sVec, cVec);\r\n"
        "    const VectorSingle curve = Fma(Frac(sVec), Rcp(Max(Abs(cVec), VectorSingle(0.25f))), Mad(Sign(regMulXf), SmoothStep(VectorSingle(0.0f), VectorSingle(1.0f), Step(VectorSingle(0.1f), regRefr)), LdExp(VectorSingle(1.0f), VectorSingle(2.0f))));\r\n"
        "    const VectorSingle finalVec = regMul + regCross + regRefl + regRefr + regPad + swiz;\r\n"
        "    outVec = f32x4u(finalVec);\r\n"
        "    const u32x4 uBits = AsUInt(comb);\r\n"
        "    const u32 halfBits = F32ToF16(curve.x);\r\n"
        "    const f32 roundTrip = F16ToF32(halfBits);\r\n"
        "    outBits = u32x4u(uBits.x + ReverseBits(halfBits), uBits.y + cast<u32>(CountSetBits(halfBits)), cast<u32>(IsNaN(comb) || IsInf(comb)), cast<u32>(Select(IsFinite(curve), 1u, 0u)));\r\n"
        "    return Dot(finalVec.xyz, curve.xyz) + Dot(regNorm.xyz, regPos.xyz) + detVal + roundTrip;\r\n"
        "}\r\n"
        "[gpu_kernel(64)]\r\n"
        "void RunSharedSimdKernel(in SharedMaterial mat, in MatrixSingle viewProj, mut GpuSpan<f32> outF, mut GpuSpan<u32x4> outU){\r\n"
        "    const u32 tid = GpuIndex();\r\n"
        "    f32x4u outVec = f32x4u(0.0f);\r\n"
        "    u32x4u outBits = u32x4u(0u);\r\n"
        "    const f32x3x4u xform = f32x3x4u(1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f);\r\n"
        "    outF[tid] = EvaluateSharedSimd(mat, f32x3u(1.0f, 2.0f, 3.0f), f32x2u(0.1f, 0.2f), f32x2u(0.3f, 0.4f), xform, viewProj, outVec, outBits);\r\n"
        "    outU[tid] = u32x4(outBits);\r\n"
        "}\r\n\r\n",
        encoding="utf-8",
    )
    shared_simd_out = root / "shared_simd_out"
    shared_simd_out.mkdir()
    shared_simd_res = subprocess.run(
        [str(compiler), "--input", str(shared_simd_src), "--output", str(shared_simd_out), "--namespace", "NWB::ShaderSharedMath"],
        cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False,
    )
    if shared_simd_res.returncode != 0:
        raise AssertionError(f"unified compile failed for shared_math_simd.adhd:\n{shared_simd_res.stdout}\n{shared_simd_res.stderr}")

    shared_slang = shared_simd_out / "shared_math_simd.adhd.slangi"
    shared_cpp = shared_simd_out / "shared_math_simd.adhd.cpp"
    shared_spv = shared_simd_out / "shared_math_simd.spv"
    shared_spv_res = subprocess.run(
        [str(slangc), "-lang", "slang", str(shared_slang), "-target", "spirv", "-capability", "spirv_1_5", "-stage", "compute", "-entry", "RunSharedSimdKernel", "-o", str(shared_spv)],
        cwd=shared_simd_out, capture_output=True, text=True, errors="replace", timeout=30, check=False,
    )
    if shared_spv_res.returncode != 0 or not shared_spv.is_file() or shared_spv.stat().st_size == 0:
        raise AssertionError(
            f"slangc SPIR-V compilation of shared_math_simd failed:\n{shared_spv_res.stdout}\n{shared_spv_res.stderr}\nEmitted Slang:\n{shared_slang.read_text(encoding='utf-8')}"
        )

    if clang_exe is not None:
        repo_root = pathlib.Path(__file__).resolve().parents[2]
        cpp_check = subprocess.run(
            [
                clang_exe,
                "-fsyntax-only",
                *clang_cpp_common_flags(clang_exe, repo_root, shared_simd_out),
                str(shared_cpp),
            ],
            cwd=repo_root,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=60,
            check=False,
        )
        if cpp_check.returncode != 0:
            raise AssertionError(
                f"clang++ syntax-check of generated shared_math_simd.adhd.cpp failed:\n"
                f"{cpp_check.stdout}\n{cpp_check.stderr}\nEmitted C++:\n{shared_cpp.read_text(encoding='utf-8')}"
            )

    phase1_shader = slang_src / "phase1_shader_features.adhd"
    phase1_shader.write_text(
        "class PushLayout{\r\n"
        "    [row_major] public f32x4x4 model = f32x4x4(0.0f);\r\n"
        "    public f32 gain = 1.0f;\r\n"
        "}\r\n"
        "class Phase1VsOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "    [nointerpolation, vk_location(0)] public u32 flatId = 0u;\r\n"
        "    [noperspective, vk_location(1)] public f32x2u linUv = f32x2u(0.0f);\r\n"
        "    [sample, vk_location(2)] public f32 sampleWeight = 1.0f;\r\n"
        "    [centroid, vk_location(3)] public f32x2u centroidUv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "[push_constant] ConstantBuffer<PushLayout, Std140DataLayout> g_Push;\r\n"
        "[vk_binding(0, 0)] StructuredBuffer<f32x4, Std430DataLayout> g_In;\r\n"
        "[globallycoherent, vk_binding(1, 0)] RWStructuredBuffer<u32, ScalarDataLayout> g_Out;\r\n"
        "[vk_binding(2, 0)] RaytracingAccelerationStructure g_Tlas;\r\n"
        "VectorSingle TransformWithRowMajor([row_major] in MatrixSingle mat, in VectorSingle v){\r\n"
        "    return Mul(mat, v);\r\n"
        "}\r\n"
        "[shader(\"compute\"), numthreads(4, 1, 1)]\r\n"
        "void main([semantic(\"SV_DispatchThreadID\")] in u32x3u tid){\r\n"
        "    const VectorSingle v = TransformWithRowMajor(MatrixSingle(g_Push.model), VectorSingle(g_In[tid.x]));\r\n"
        "    const b8x4 cmp = v < VectorSingle(1.0f);\r\n"
        "    const VectorHalf hv = Normalize(VectorHalf(f16x3(1.0h, 2.0h, 3.0h)).xyz) + VectorHalf(0.5h);\r\n"
        "    const f16x4 hStore = f16x4(hv);\r\n"
        "    RayDesc ray;\r\n"
        "    ray.Origin = f32x3u(0.0f, 0.0f, 0.0f);\r\n"
        "    ray.TMin = 0.001f;\r\n"
        "    ray.Direction = f32x3u(0.0f, 0.0f, 1.0f);\r\n"
        "    ray.TMax = 100.0f;\r\n"
        "    RayQuery<RAY_FLAG_NONE> q;\r\n"
        "    q.TraceRayInline(g_Tlas, RAY_FLAG_NONE, 255u, ray);\r\n"
        "    while(q.Proceed()){\r\n"
        "        if(q.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE){\r\n"
        "            const f32 candT = q.CandidateTriangleRayT();\r\n"
        "            const f32x3x4u candW2O = q.CandidateWorldToObject3x4();\r\n"
        "            if(candT > 0.0f && candW2O[0].x >= -1000.0f){\r\n"
        "                q.CommitNonOpaqueTriangleHit();\r\n"
        "            }\r\n"
        "        }\r\n"
        "    }\r\n"
        "    if(All(cmp) && hStore.x >= 0.0h && q.CommittedStatus() == COMMITTED_TRIANGLE_HIT){\r\n"
        "        const f32x3x4u o2w = q.CommittedObjectToWorld3x4();\r\n"
        "        g_Out[tid.x] = cast<u32>(o2w[0].x >= -1000.0f);\r\n"
        "    }\r\n"
        "}\r\n"
        "[shader(\"vertex\")]\r\n"
        "Phase1VsOut VsMain(){\r\n"
        "    Phase1VsOut o;\r\n"
        "    return o;\r\n"
        "}\r\n\r\n",
        encoding="utf-8",
    )
    phase1_res = subprocess.run(
        [str(compiler), "--input", str(phase1_shader), "--output", str(stage_out), "--namespace", "NWB::Phase1Shader"],
        cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False,
    )
    if phase1_res.returncode != 0:
        raise AssertionError(f"unified compile failed for phase1_shader_features.adhd:\n{phase1_res.stdout}\n{phase1_res.stderr}")
    phase1_slangi = stage_out / "phase1_shader_features.adhd.slangi"
    for p1_stage, p1_entry, p1_cap in (
        ("compute", "main", "spirv_1_5+spvRayQueryKHR"),
        ("vertex", "VsMain", "spirv_1_5"),
    ):
        phase1_spv = stage_out / f"phase1_shader_features_{p1_entry}.spv"
        phase1_spv_res = subprocess.run(
            [str(slangc), "-lang", "slang", str(phase1_slangi), "-I", str(stage_out), "-target", "spirv", "-capability", p1_cap, "-stage", p1_stage, "-entry", p1_entry, "-o", str(phase1_spv)],
            cwd=stage_out, capture_output=True, text=True, errors="replace", timeout=30, check=False,
        )
        if phase1_spv_res.returncode != 0 or not phase1_spv.is_file() or phase1_spv.stat().st_size == 0:
            raise AssertionError(
                f"slangc SPIR-V compilation failed for phase1_shader_features ({p1_stage}:{p1_entry}):\n{phase1_spv_res.stdout}\n{phase1_spv_res.stderr}\nEmitted Slang:\n{phase1_slangi.read_text(encoding='utf-8')}"
            )

    phase1_cook_shader = slang_src / "phase1_cook_foundation.adhd"
    phase1_cook_shader.write_text(
        "const u32 s_RoBind = 0u;\r\n"
        "const u32 s_Set = 0u;\r\n"
        "const u32 s_OutBind = 1u;\r\n"
        "const u32 s_GroupSize = 32u;\r\n"
        "[vk_binding(s_RoBind, s_Set)] ByteAddressBuffer g_Ro;\r\n"
        "[vk_binding(s_RoBind, s_Set)] RWByteAddressBuffer g_AliasRw;\r\n"
        "[vk_binding(s_OutBind, s_Set)] RWByteAddressBuffer g_Out;\r\n"
        "[shader(\"compute\"), numthreads(s_GroupSize, 1, 1)]\r\n"
        "void CookFoundationMain([semantic(\"SV_DispatchThreadID\")] in u32x3u tid){\r\n"
        "    const f32x4u rawF = AsFloat(g_Ro.Load4(tid.x * 16u));\r\n"
        "    const u32x4u rawU = AsUInt(rawF);\r\n"
        "    const i32x4u rawI = AsInt(rawF);\r\n"
        "    const f32 sum = WaveActiveSum(rawF.x + cast<f32>(rawU.y) + cast<f32>(rawI.z));\r\n"
        "    if(WaveIsFirstLane()){\r\n"
        "        g_Out.Store(tid.x * 4u, AsUInt(sum));\r\n"
        "        g_AliasRw.Store(0u, rawU.x);\r\n"
        "    }\r\n"
        "}\r\n\r\n",
        encoding="utf-8",
    )
    phase1_cook_res = subprocess.run(
        [str(compiler), "--input", str(phase1_cook_shader), "--output", str(stage_out), "--namespace", "NWB::Phase1Cook"],
        cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False,
    )
    if phase1_cook_res.returncode != 0:
        raise AssertionError(f"unified compile failed for phase1_cook_foundation.adhd:\n{phase1_cook_res.stdout}\n{phase1_cook_res.stderr}")
    phase1_cook_slangi = stage_out / "phase1_cook_foundation.adhd.slangi"
    phase1_cook_spv = stage_out / "phase1_cook_foundation_CookFoundationMain.spv"
    phase1_cook_spv_res = subprocess.run(
        [
            str(slangc),
            "-lang", "slang",
            str(phase1_cook_slangi),
            "-target", "spirv",
            "-emit-spirv-directly",
            "-fvk-use-entrypoint-name",
            "-warnings-as-errors", "all",
            "-profile", "spirv_1_5",
            "-stage", "compute",
            "-entry", "CookFoundationMain",
            "-o", str(phase1_cook_spv),
        ],
        cwd=stage_out, capture_output=True, text=True, errors="replace", timeout=30, check=False,
    )
    if (
        phase1_cook_spv_res.returncode != 0
        or phase1_cook_spv_res.stdout.strip()
        or strip_msvc_debug_leak_report(phase1_cook_spv_res.stderr).strip()
        or not phase1_cook_spv.is_file()
        or phase1_cook_spv.stat().st_size == 0
    ):
        raise AssertionError(
            f"slangc SPIR-V compilation failed for phase1_cook_foundation:\n{phase1_cook_spv_res.stdout}\n{phase1_cook_spv_res.stderr}\nEmitted Slang:\n{phase1_cook_slangi.read_text(encoding='utf-8')}"
        )

    bad_cases = (
        ("bad_storage_add.adhd", "f32 Bad(in f32x4 a){ const f32x4 b = a + a; return b.x; }\r\n\r\n"),
        ("bad_unaligned_add.adhd", "f32 Bad(in f32x3u a){ const f32x3u b = a + a; return b.x; }\r\n\r\n"),
        ("bad_storage_norm.adhd", "f32 Bad(in f32x3u a){ return Normalize(a).x; }\r\n\r\n"),
        ("bad_storage_swiz.adhd", "f32 Bad(in f32x4 a){ const f32x2u s = a.xy; return s.x; }\r\n\r\n"),
        ("bad_half_storage.adhd", "[gpu_kernel] void Bad(mut GpuSpan<f16x4> s){ const f16x4 b = s[0] + s[0]; }\r\n\r\n"),
        ("bad_gpu_vec.adhd", "[gpu_kernel] void BadGpu(){ Vector<u32> v; v.push_back(1u); }\r\n\r\n"),
        ("bad_cpu_vector_half.adhd", "void BadCpu(in VectorHalf h){}\r\n\r\n"),
        ("bad_old_pixel.adhd", "[shader(\"pixel\")] f32x4 OldPixel(){ return f32x4(1.0f); }\r\n\r\n"),
        ("bad_old_f16x3u.adhd", "[shader(\"compute\"), numthreads(1,1,1)] void OldVec(){ const f16x3u v = f16x3u(1.0h); }\r\n\r\n"),
    )
    for bad_name, bad_code in bad_cases:
        bad_path = slang_src / bad_name
        bad_path.write_text(bad_code, encoding="utf-8")
        bad_res = subprocess.run(
            [str(compiler), "--input", str(bad_path), "--output", str(stage_out), "--namespace", "NWB::BadUnified"],
            cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False,
        )
        if bad_res.returncode == 0:
            raise AssertionError(f"invalid module {bad_name} unexpectedly succeeded")


def run_seamless_gpu_end_to_end_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    slangc = find_slangc(compiler)
    if slangc is None:
        raise AssertionError("slangc executable was not found in repository build tree or PATH")

    work = root / "seamless_gpu_e2e"
    src_root = work / "src"
    sub_dir = src_root / "impl" / "demo"
    gen_root = work / "gen"
    out_dir = work / "out"
    sub_dir.mkdir(parents=True)
    gen_root.mkdir()
    out_dir.mkdir()

    (out_dir / "stub_asset.h").write_text(
        "#pragma once\n"
        "#include <global/name.h>\n"
        "struct ComputeShader{};\n"
        "struct VertexShader{};\n"
        "struct PixelShader{};\n"
        "template<typename T>\n"
        "struct AssetRef{\n"
        "    ::Name name = s_NameNone;\n"
        "    constexpr AssetRef()noexcept = default;\n"
        "    constexpr explicit AssetRef(const ::Name n)noexcept : name(n){}\n"
        "};\n",
        encoding="utf-8",
    )
    asset_stub = src_root / "impl" / "assets_shader" / "asset.adhd"
    asset_stub.parent.mkdir(parents=True)
    asset_stub.write_text(
        "[cpp_header(\"stub_asset.h\"), cpp_name(\"::ComputeShader\")]\r\n"
        "extern class ComputeShader{};\r\n"
        "[cpp_header(\"stub_asset.h\"), cpp_name(\"::VertexShader\")]\r\n"
        "extern class VertexShader{};\r\n"
        "[cpp_header(\"stub_asset.h\"), cpp_name(\"::PixelShader\")]\r\n"
        "extern class PixelShader{};\r\n"
        "[cpp_header(\"stub_asset.h\"), cpp_name(\"::AssetRef\")]\r\n"
        "extern class AssetRef<T>{\r\n"
        "    Name name;\r\n"
        "};\r\n\r\n",
        encoding="utf-8",
    )

    unified_adhd = sub_dir / "seamless_fx.adhd"
    unified_adhd.write_text(
        "class FrameConst{\r\n"
        "    public f32x4u tint = f32x4u(1.0f);\r\n"
        "    public f32 gain = 1.0f;\r\n"
        "}\r\n"
        "class MaterialHandles{\r\n"
        "    public GpuTexture2DArray<f32x4> arrayTex;\r\n"
        "    public GpuTextureCube<f32x4> cubeTex;\r\n"
        "    public GpuSamplerComparison cmpSmp;\r\n"
        "    public GpuSampler linearSmp;\r\n"
        "    public GpuRWRawBuffer rwRaw;\r\n"
        "    public GpuSpan<u32> counters;\r\n"
        "}\r\n"
        "class PipeIn{\r\n"
        "    public f32x3u pos = f32x3u(0.0f);\r\n"
        "}\r\n"
        "class PipeVertOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "}\r\n"
        "[gpu_kernel(8, 8)]\r\n"
        "void TypedResourcesCs(in GpuBuffer<f32> inBuf, in GpuConstant<FrameConst> ubo, in GpuTexture2D<f32x4> tex2d, in GpuSampler smp, mut GpuRWTexture2D<f32x4> outTex, in f32x2u uv){\r\n"
        "    const u32x2u tid = GpuIndex2();\r\n"
        "    const FrameConst c = ubo.load();\r\n"
        "    const f32x4 sampleVal = tex2d.sample(smp, uv);\r\n"
        "    const f32 val = inBuf[tid.x] * c.gain + sampleVal.x;\r\n"
        "    outTex.store(tid, f32x4(val, val, val, 1.0f));\r\n"
        "}\r\n"
        "[gpu_kernel(8, 8), shader_opt(\"maximal\"), shader_define(\"QUALITY\", \"low\", \"high\"), shader_name(\"impl/demo/custom_nextgen\")]\r\n"
        "void NextGenCs(mut MaterialHandles mat, in GpuRawBuffer rawIn, in GpuAccelStruct tlas, in f32x3u uvz){\r\n"
        "    const u32x3u lid = GpuLocalIndex3();\r\n"
        "    const u32x3u gid = GpuGroupId3();\r\n"
        "    const u32 gidx = GpuGroupIndex();\r\n"
        "    const f32 cmpVal = mat.arrayTex.sampleCmpLevelZero(mat.cmpSmp, uvz, 0.5f);\r\n"
        "    const f32x4 env = mat.cubeTex.sampleLevel(mat.linearSmp, uvz, 0.0f);\r\n"
        "    const u32 word = rawIn.loadU32(0u);\r\n"
        "    const u32 oldRaw = mat.rwRaw.atomicAdd(0u, word + gidx + lid.x + gid.y);\r\n"
        "    const u32 prev = mat.counters.atomicAdd(0u, 1u);\r\n"
        "    const u32 cas = mat.counters.atomicCompareExchange(0u, prev, prev + 2u);\r\n"
        "    RayQuery<1u> rq;\r\n"
        "    RayDesc ray;\r\n"
        "    ray.Origin = f32x3u(0.0f);\r\n"
        "    ray.TMin = 0.01f;\r\n"
        "    ray.Direction = f32x3u(0.0f, 0.0f, 1.0f);\r\n"
        "    ray.TMax = 100.0f;\r\n"
        "    rq.TraceRayInline(tlas.get(), 0u, 0xffu, ray);\r\n"
        "    if(cmpVal > 0.0f && env.x > -1.0f && cas == prev){\r\n"
        "        mat.counters[1u] = oldRaw;\r\n"
        "    }\r\n"
        "}\r\n"
        "[gpu_kernel(64)]\r\n"
        "void CpuAtomicKernel(mut GpuBuffer<u32> words, mut GpuSpan<i32> signedWords, in u32 addend){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    const u32 prev = words.atomicAdd(idx, addend);\r\n"
        "    signedWords.atomicMax(idx, cast<i32>(prev + 10u));\r\n"
        "}\r\n"
        "void RunCpuAtomicTest(mut Span<u32> words, mut Span<i32> signedWords, in u32 addend){\r\n"
        "    GpuRunCpu(CpuAtomicKernel, words.size(), words, signedWords, addend);\r\n"
        "}\r\n"
        "[gpu_pipeline, shader_opt(\"maximal\"), shader_define(\"PASS\", \"opaque\", \"alpha\"), shader_name(\"impl/demo/custom_pipe\")]\r\n"
        "class DrawPipe{\r\n"
        "    public PipeVertOut vertex([semantic(\"SV_VertexID\")] in u32 vertexId, in f32 scale){\r\n"
        "        PipeVertOut o;\r\n"
        "        o.svPos = f32x4(cast<f32>(vertexId) * scale, 0.0f, 0.0f, 1.0f);\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(in PipeVertOut v, in f32 gain){\r\n"
        "        return f32x4(VectorSingle(v.svPos) * gain);\r\n"
        "    }\r\n"
        "}\r\n"
        "[gpu_kernel(64)]\r\n"
        "void SpilledCompute(mut GpuBuffer<f32> outBuf, in MatrixSingle m0, in MatrixSingle m1, in f32 scale){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    outBuf[idx] = Mul(m0, VectorSingle(1.0f, 0.0f, 0.0f, 1.0f)).x + m1[0].x + scale;\r\n"
        "}\r\n"
        "[gpu_pipeline]\r\n"
        "class SpilledGraphics{\r\n"
        "    public PipeVertOut vertex(in PipeIn v, in MatrixSingle m0, in MatrixSingle m1, in f32 gain){\r\n"
        "        PipeVertOut o;\r\n"
        "        o.svPos = f32x4(Mul(m0, VectorSingle(v.pos, 1.0f)) + m1[0] * gain);\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(in PipeVertOut v){\r\n"
        "        return f32x4(1.0f);\r\n"
        "    }\r\n"
        "}\r\n"
        "[gpu_kernel(8, 8)]\r\n"
        "void GridScaleCpuKernel(mut GpuBuffer<f32> grid, in u32 width, in f32 bias){\r\n"
        "    const u32x2u p = GpuIndex2();\r\n"
        "    if(p.x == 0u && p.y == 0u){\r\n"
        "        grid[0u] = -1.0f;\r\n"
        "        return;\r\n"
        "    }\r\n"
        "    grid[p.y * width + p.x] = cast<f32>(p.x + p.y * 10u) + bias;\r\n"
        "}\r\n"
        "void RunHostAndDispatch(mut Span<f32> grid, in u32 width, in u32 height, in f32 bias){\r\n"
        "    GpuRunCpu(GridScaleCpuKernel, width, height, grid, width, bias);\r\n"
        "}\r\n"
        "[gpu_pipeline, shader_define(\"MODE\", \"0\", \"1\"), shader_define(\"QUALITY\", \"low\", \"high\")]\r\n"
        "class VariantPipe{\r\n"
        "    [numthreads(8, 1, 1)]\r\n"
        "    public void compute(){}\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    asset_out_dir = out_dir / "impl" / "assets_shader"
    asset_out_dir.mkdir(parents=True)
    (out_dir / "impl" / "global.adhd.h").write_text("#pragma once\n", encoding="utf-8")
    (asset_out_dir / "asset.adhd.h").write_text('#pragma once\n#include "stub_asset.h"\n', encoding="utf-8")

    compile_res = subprocess.run(
        [
            str(compiler),
            "--input", str(unified_adhd),
            "-o", str(out_dir),
            "-I", str(src_root),
            "--cpp-include-dir", str(out_dir),
            "--cpp-include-dir", str(pathlib.Path(__file__).resolve().parents[2]),
        ],
        cwd=work,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if compile_res.returncode != 0:
        raise AssertionError(f"compiling unified seamless_fx.adhd failed:\n{compile_res.stdout}\n{compile_res.stderr}")

    slangi_path = out_dir / "seamless_fx.adhd.slangi"
    if not slangi_path.is_file():
        raise AssertionError(f"missing {slangi_path}")

    for stage, entry in (
        ("compute", "TypedResourcesCs"),
        ("compute", "NextGenCs"),
        ("compute", "CpuAtomicKernel"),
        ("compute", "SpilledCompute"),
        ("vertex", "DrawPipe_vertex"),
        ("fragment", "DrawPipe_fragment"),
        ("vertex", "SpilledGraphics_vertex"),
        ("fragment", "SpilledGraphics_fragment"),
        ("compute", "GridScaleCpuKernel"),
        ("compute", "VariantPipe_compute"),
    ):
        spv_out = out_dir / f"{entry}.spv"
        spv_res = subprocess.run(
            [str(slangc), "-lang", "slang", str(slangi_path), "-target", "spirv", "-capability", "spirv_1_5", "-stage", stage, "-entry", entry, "-o", str(spv_out)],
            cwd=out_dir,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=30,
            check=False,
        )
        if spv_res.returncode != 0 or not spv_out.is_file() or spv_out.stat().st_size == 0:
            raise AssertionError(
                f"slangc SPIR-V compilation of {entry} ({stage}) failed:\n{spv_res.stdout}\n{spv_res.stderr}\n"
                f"Emitted Slang:\n{slangi_path.read_text(encoding='utf-8')}"
            )

    clang_exe = shutil.which("clang++")
    if clang_exe is not None:
        repo_root = pathlib.Path(__file__).resolve().parents[2]
        driver_cpp = out_dir / "seamless_e2e_driver.cpp"
        driver_exe = out_dir / "seamless_e2e_driver"
        driver_cpp.write_text(
            '#include "seamless_fx.adhd.h"\n'
            "#include <cassert>\n"
            "#include <cstring>\n"
            "#include <string>\n"
            "#include <vector>\n\n"
            "struct MockDispatcher final{\n"
            "    ::Name boundShaderId;\n"
            "    ::Name boundVertexShaderId;\n"
            "    ::Name boundFragmentShaderId;\n"
            "    std::string boundVariant;\n"
            "    std::vector<GpuResourceBinding> resources;\n"
            "    bool spilled = false;\n"
            "    bool indirectCalled = false;\n"
            "    u32 indirectBuf = 0u;\n"
            "    u32 indirectOffset = 0u;\n"
            "    u32 drawCount = 0u;\n"
            "    u32 indexedDrawCount = 0u;\n"
            "    u32 spillSlot = 0u;\n"
            "    u32 spillOffset = 0u;\n"
            "    u32 gx = 0u, gy = 0u, gz = 0u;\n"
            "    struct SpillRef final{ u32 slot = 0u; u32 byteOffset = 0u; };\n"
            "    void bindKernel(const ::Name id, ::AStringView variant){ boundShaderId = id; boundVariant = std::string(variant); }\n"
            "    void bindGraphicsPipeline(const ::Name vsId, const ::Name fsId, ::AStringView variant){\n"
            "        boundVertexShaderId = vsId;\n"
            "        boundFragmentShaderId = fsId;\n"
            "        boundVariant = std::string(variant);\n"
            "    }\n"
            "    template<usize N>\n"
            "    void declareKernelResources(const ::GpuResourceBindings<N>& b){\n"
            "        resources.assign(b.begin(), b.end());\n"
            "    }\n"
            "    template<typename P>\n"
            "    SpillRef uploadKernelParams(const P&){\n"
            "        static_assert(sizeof(P) > 128u);\n"
            "        spilled = true;\n"
            "        return SpillRef{ 42u, 256u };\n"
            "    }\n"
            "    void setPushConstants(const SpillRef& s){\n"
            "        spillSlot = s.slot;\n"
            "        spillOffset = s.byteOffset;\n"
            "    }\n"
            "    template<typename P>\n"
            "    void setPushConstants(const P&){\n"
            "    }\n"
            "    void dispatch(u32 x, u32 y, u32 z){ gx = x; gy = y; gz = z; }\n"
            "    void dispatchIndirect(u32 buf, u32 offset){ indirectCalled = true; indirectBuf = buf; indirectOffset = offset; }\n"
            "    void draw(u32, u32, u32, u32){ drawCount += 1u; }\n"
            "    void drawIndexed(u32, u32, u32, i32, u32){ indexedDrawCount += 1u; }\n"
            "};\n\n"
            "int main(){\n"
            "    // 1. Verify RunCpu / GpuRunCpu execution & early return + atomics\n"
            "    std::vector<f32> grid(12u, 0.0f);\n"
            "    NWB::Impl::Demo::RunHostAndDispatch(::Span<f32>(grid.data(), grid.size()), 4u, 3u, 0.5f);\n"
            "    assert(grid[0] == -1.0f);\n"
            "    assert(grid[1] == 1.5f);\n"
            "    assert(grid[4 + 2] == 12.5f);\n"
            "    assert(grid[2 * 4 + 3] == 23.5f);\n\n"
            "    std::vector<u32> words = { 10u, 20u, 30u };\n"
            "    std::vector<i32> signedWords = { 5, 25, 100 };\n"
            "    NWB::Impl::Demo::RunCpuAtomicTest(::Span<u32>(words.data(), words.size()), ::Span<i32>(signedWords.data(), signedWords.size()), 7u);\n"
            "    assert(words[0] == 17u && words[1] == 27u && words[2] == 37u);\n"
            "    assert(signedWords[0] == 20 && signedWords[1] == 30 && signedWords[2] == 100);\n\n"
            "    // 2. Verify Dispatch -> bindKernel(::Name, variant) + CollectResources + spill\n"
            "    MockDispatcher ctx1;\n"
            "    ::GpuRWTexture2D<Float4> rwTex(7u);\n"
            "    NWB::Impl::Demo::TypedResourcesCsGpuKernel::Dispatch(\n"
            "        ctx1, 8u, 8u,\n"
            "        ::GpuBuffer<f32>(3u),\n"
            "        ::GpuConstant<NWB::Impl::Demo::FrameConst>(4u),\n"
            "        ::GpuTexture2D<Float4>(5u),\n"
            "        ::GpuSampler(6u),\n"
            "        rwTex,\n"
            "        ::Float2U(0.5f, 0.5f)\n"
            "    );\n"
            "    assert(ctx1.boundShaderId == NWB::Impl::Demo::TypedResourcesCsGpuKernel::s_ShaderAssetId);\n"
            "    assert(ctx1.boundVariant == \"default\");\n"
            "    assert(NWB::Impl::Demo::TypedResourcesCsGpuKernel::s_ShaderAssetId == ::Name(\"impl/demo/seamless_fx/TypedResourcesCs\"));\n"
            "    assert(NWB::Impl::Demo::DrawPipe::s_VertexShaderAssetId == ::Name(\"impl/demo/custom_pipe/vertex\"));\n"
            "    assert(ctx1.resources.size() == 5u);\n"
            "    assert(ctx1.resources[0].slot == 3u && ctx1.resources[0].kind == ::GpuResourceKind::Buffer && ctx1.resources[0].access == ::GpuResourceAccess::Read);\n"
            "    assert(ctx1.resources[1].slot == 4u && ctx1.resources[1].kind == ::GpuResourceKind::ConstantBuffer && ctx1.resources[1].access == ::GpuResourceAccess::Read);\n"
            "    assert(ctx1.resources[4].slot == 7u && ctx1.resources[4].kind == ::GpuResourceKind::RWTexture2D && ctx1.resources[4].access == ::GpuResourceAccess::ReadWrite);\n"
            "    assert(!ctx1.spilled && ctx1.gx == 1u);\n\n"
            "    // 3. Verify nested handle struct + new handles + typed variant + DispatchIndirect + [gpu_pipeline] Draw/DrawIndexed\n"
            "    NWB::Impl::Demo::MaterialHandles mat;\n"
            "    mat.arrayTex = ::GpuTexture2DArray<Float4>(10u);\n"
            "    mat.cubeTex = ::GpuTextureCube<Float4>(11u);\n"
            "    mat.cmpSmp = ::GpuSamplerComparison(12u);\n"
            "    mat.linearSmp = ::GpuSampler(17u);\n"
            "    mat.rwRaw = ::GpuRWRawBuffer(13u);\n"
            "    mat.counters = ::GpuSpan<u32>(14u, 4u);\n"
            "    MockDispatcher ctxNext;\n"
            "    NWB::Impl::Demo::NextGenCsGpuKernel::Dispatch(\n"
            "        ctxNext,\n"
            "        NWB::Impl::Demo::NextGenCsGpuKernel::Quality::High,\n"
            "        8u, 8u,\n"
            "        mat, ::GpuRawBuffer(15u), ::GpuAccelStruct(16u), ::Float3U(0.25f, 0.25f, 0.0f)\n"
            "    );\n"
            "    assert(ctxNext.boundShaderId == ::Name(\"impl/demo/custom_nextgen\"));\n"
            "    assert(ctxNext.boundVariant == \"QUALITY=high\");\n"
            "    assert(ctxNext.resources.size() == 8u);\n"
            "    assert(ctxNext.resources[0].slot == 10u && ctxNext.resources[0].kind == ::GpuResourceKind::Texture2DArray);\n"
            "    assert(ctxNext.resources[1].slot == 11u && ctxNext.resources[1].kind == ::GpuResourceKind::TextureCube);\n"
            "    assert(ctxNext.resources[2].slot == 12u && ctxNext.resources[2].kind == ::GpuResourceKind::SamplerComparison);\n"
            "    assert(ctxNext.resources[3].slot == 17u && ctxNext.resources[3].kind == ::GpuResourceKind::Sampler);\n"
            "    assert(ctxNext.resources[4].slot == 13u && ctxNext.resources[4].kind == ::GpuResourceKind::RWRawBuffer && ctxNext.resources[4].access == ::GpuResourceAccess::ReadWrite);\n"
            "    assert(ctxNext.resources[6].slot == 15u && ctxNext.resources[6].kind == ::GpuResourceKind::RawBuffer);\n"
            "    assert(ctxNext.resources[7].slot == 16u && ctxNext.resources[7].kind == ::GpuResourceKind::AccelStruct);\n"
            "    NWB::Impl::Demo::NextGenCsGpuKernel::DispatchIndirect(\n"
            "        ctxNext, 777u, 64u, mat, ::GpuRawBuffer(15u), ::GpuAccelStruct(16u), ::Float3U(0.0f, 0.0f, 0.0f)\n"
            "    );\n"
            "    assert(ctxNext.indirectCalled && ctxNext.indirectBuf == 777u && ctxNext.indirectOffset == 64u);\n\n"
            "    NWB::Impl::Demo::DrawPipe::DrawVariant(ctxNext, NWB::Impl::Demo::DrawPipe::VariantName(NWB::Impl::Demo::DrawPipe::Pass::Alpha), 3u, 1u, 1.0f, 2.0f);\n"
            "    NWB::Impl::Demo::DrawPipe::DrawIndexed(ctxNext, 6u, 1u, 0u, 0, 1.0f, 2.0f);\n"
            "    assert(ctxNext.boundVertexShaderId == ::Name(\"impl/demo/custom_pipe/vertex\"));\n"
            "    assert(ctxNext.boundFragmentShaderId == ::Name(\"impl/demo/custom_pipe/fragment\"));\n"
            "    assert(ctxNext.drawCount == 1u && ctxNext.indexedDrawCount == 1u);\n\n"
            "    MockDispatcher ctx2;\n"
            "    ::GpuBuffer<f32> spilledOut(9u);\n"
            "    NWB::Impl::Demo::SpilledComputeGpuKernel::Dispatch(\n"
            "        ctx2, 65u, spilledOut, ::MatrixIdentity(), ::MatrixIdentity(), 3.0f\n"
            "    );\n"
            "    assert(ctx2.spilled && ctx2.spillSlot == 42u && ctx2.spillOffset == 256u && ctx2.gx == 2u);\n\n"
            "    // 4. Verify typed shader variant selector on [gpu_pipeline]\n"
            "    const ::AStringView variantSig = NWB::Impl::Demo::VariantPipe::VariantName(\n"
            "        NWB::Impl::Demo::VariantPipe::Mode::V1,\n"
            "        NWB::Impl::Demo::VariantPipe::Quality::High\n"
            "    );\n"
            "    assert(variantSig == \"MODE=1;QUALITY=high\");\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        cpp_build = subprocess.run(
            [
                clang_exe,
                *clang_cpp_common_flags(clang_exe, repo_root, out_dir),
                str(driver_cpp),
                str(out_dir / "seamless_fx.adhd.cpp"),
                "-o", str(driver_exe),
            ],
            cwd=repo_root,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=60,
            check=False,
        )
        if cpp_build.returncode != 0:
            raise AssertionError(f"clang++ build of seamless_e2e_driver failed:\n{cpp_build.stdout}\n{cpp_build.stderr}")
        run_res = subprocess.run([str(driver_exe)], cwd=out_dir, capture_output=True, text=True, timeout=15, check=False)
        if run_res.returncode != 0:
            raise AssertionError(f"seamless_e2e_driver failed ({run_res.returncode}):\n{run_res.stdout}\n{run_res.stderr}")


def run_seamless_wave4_end_to_end_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    slangc = find_slangc(compiler)
    if slangc is None:
        raise AssertionError("slangc executable was not found in repository build tree or PATH")

    work = root / "seamless_wave4_e2e"
    src_root = work / "src"
    sub_dir = src_root / "impl" / "wave4"
    out_dir = work / "out"
    sub_dir.mkdir(parents=True)
    out_dir.mkdir()

    unified_adhd = sub_dir / "wave4_fx.adhd"
    unified_adhd.write_text(
        "const u32 s_TileX = 4u;\r\n"
        "const u32 s_TileY = 2u;\r\n"
        "class Wave4Ubo{\r\n"
        "    public u32 offset = 0u;\r\n"
        "    public u32 mul = 1u;\r\n"
        "}\r\n"
        "class Wave4VertIn{\r\n"
        "    [semantic(\"POSITION\")] public f32x3u pos = f32x3u(0.0f);\r\n"
        "    [semantic(\"TEXCOORD0\")] public f32x2u uv = f32x2u(0.0f);\r\n"
        "    [semantic(\"COLOR0\")] public f32x4u color = f32x4u(1.0f);\r\n"
        "}\r\n"
        "class Wave4VertOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "    [vk_location(0u), semantic(\"TEXCOORD0\")] public f32x2u uv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "class Wave4PrimOut{\r\n"
        "    [semantic(\"SV_PrimitiveID\")] public u32 primId = 0u;\r\n"
        "}\r\n"
        "[gpu_kernel(s_TileX, s_TileY), shader_define(\"PASS\", \"fast\", \"hq\"), shader_name(\"impl/wave4/tiled\")]\r\n"
        "void TiledGsCs(\r\n"
        "    in GpuTexture2D<f32x4> tex,\r\n"
        "    in GpuSampler smp,\r\n"
        "    mut GpuRWTexture2DArray<f32x4> rwSlices,\r\n"
        "    in GpuRawBuffer rawIn,\r\n"
        "    mut GpuRWRawBuffer rawOut\r\n"
        "){\r\n"
        "    [groupshared] Array<u32, 8u> s_Cache;\r\n"
        "    const u32 g = GpuGroupIndex();\r\n"
        "    s_Cache[g] = rawIn.loadUniform<u32>(0u);\r\n"
        "    GroupMemoryBarrierWithGroupSync();\r\n"
        "    const f32x4 c = tex.sampleLevelUniform(smp, f32x2u(0.5f, 0.5f), 0.0f);\r\n"
        "    rawOut.store<u32>(0u, s_Cache[g]);\r\n"
        "    rwSlices[u32x3u(GpuIndex(), GpuIndex2().y, 0u)] = c;\r\n"
        "}\r\n"
        "[gpu_kernel(64)]\r\n"
        "void CpuConstRawCs(in GpuConstant<Wave4Ubo> cfg, in GpuRawBuffer inBytes, mut GpuRWRawBuffer outBytes, mut GpuSpan<u32> words){\r\n"
        "    const u32 i = GpuIndex();\r\n"
        "    const Wave4Ubo u = cfg.load();\r\n"
        "    const u32 v = inBytes.load<u32>(i * 4u) * u.mul + u.offset;\r\n"
        "    outBytes.store<u32>(i * 4u, v);\r\n"
        "    words[i] = v;\r\n"
        "}\r\n"
        "[gpu_pipeline, shader_define(\"MODE\", \"opaque\", \"wire\"), shader_name(\"impl/wave4/gfx\")]\r\n"
        "class Wave4GfxPipe{\r\n"
        "    public Wave4VertOut vertex(in Wave4VertIn v, in f32 scale){\r\n"
        "        Wave4VertOut o;\r\n"
        "        o.svPos = f32x4(VectorSingle(v.pos, 1.0f) * scale);\r\n"
        "        o.uv = v.uv;\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(in Wave4VertOut v, in GpuTexture2D<f32x4> tex, in GpuSampler smp, in f32 gain){\r\n"
        "        const f32x4 c = tex.sampleLevelUniform(smp, v.uv, 0.0f);\r\n"
        "        return f32x4(VectorSingle(c) * gain);\r\n"
        "    }\r\n"
        "}\r\n"
        "[gpu_pipeline, shader_define(\"LOD\", \"l0\", \"l1\"), shader_name(\"impl/wave4/mesh\")]\r\n"
        "class Wave4MeshPipe{\r\n"
        "    [outputtopology(\"triangle\"), numthreads(1, 1, 1)]\r\n"
        "    public void mesh(in f32 scale, out OutputVertices<Wave4VertOut, 3u> verts, out OutputIndices<u32x3u, 1u> tris, out OutputPrimitives<Wave4PrimOut, 1u> prims){\r\n"
        "        SetMeshOutputCounts(3u, 1u);\r\n"
        "        verts[0u].svPos = f32x4(0.0f, 0.0f, 0.0f, 1.0f);\r\n"
        "        verts[1u].svPos = f32x4(scale, 0.0f, 0.0f, 1.0f);\r\n"
        "        verts[2u].svPos = f32x4(0.0f, scale, 0.0f, 1.0f);\r\n"
        "        tris[0u] = u32x3u(0u, 1u, 2u);\r\n"
        "        prims[0u].primId = 0u;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(in Wave4VertOut v){\r\n"
        "        return v.svPos;\r\n"
        "    }\r\n"
        "}\r\n"
        "[gpu_pipeline, shader_name(\"impl/wave4/comp\")]\r\n"
        "class Wave4CompPipe{\r\n"
        "    [numthreads(8, 1, 1)]\r\n"
        "    public void compute([semantic(\"SV_DispatchThreadID\")] in u32x3u tid, [semantic(\"SV_GroupIndex\")] in u32 gidx, mut GpuSpan<u32> outVals){\r\n"
        "        [groupshared] u32 s_Seed;\r\n"
        "        if(gidx == 0u){ s_Seed = 42u; }\r\n"
        "        GroupMemoryBarrierWithGroupSync();\r\n"
        "        outVals[tid.x] = s_Seed;\r\n"
        "    }\r\n"
        "}\r\n"
        "void HostRunCpu(\r\n"
        "    in Wave4Ubo cfg,\r\n"
        "    in Array<u8, 16u> inBytes,\r\n"
        "    mut Span<u8> outBytes,\r\n"
        "    mut Span<u32> words\r\n"
        "){\r\n"
        "    GpuRunCpu(CpuConstRawCs, words.size(), cfg, inBytes, outBytes, words);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    (out_dir / "impl").mkdir(parents=True, exist_ok=True)
    (out_dir / "impl" / "global.adhd.h").write_text("#pragma once\n", encoding="utf-8")

    compile_res = subprocess.run(
        [
            str(compiler),
            "--input", str(unified_adhd),
            "--output", str(out_dir),
            "--namespace", "NWB::Impl::Wave4",
            "--include-dir", str(src_root),
            "--cpp-include-dir", str(out_dir),
        ],
        cwd=work,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if compile_res.returncode != 0:
        raise AssertionError(f"compiling wave4_fx.adhd failed:\n{compile_res.stdout}\n{compile_res.stderr}")

    slangi_path = out_dir / "wave4_fx.adhd.slangi"
    for stage, entry in (
        ("compute", "TiledGsCs"),
        ("compute", "CpuConstRawCs"),
        ("vertex", "Wave4GfxPipe_vertex"),
        ("fragment", "Wave4GfxPipe_fragment"),
        ("mesh", "Wave4MeshPipe_mesh"),
        ("fragment", "Wave4MeshPipe_fragment"),
        ("compute", "Wave4CompPipe_compute"),
    ):
        spv_out = out_dir / f"{entry}.spv"
        spv_res = subprocess.run(
            [str(slangc), "-lang", "slang", str(slangi_path), "-target", "spirv", "-capability", "spirv_1_5", "-stage", stage, "-entry", entry, "-o", str(spv_out)],
            cwd=out_dir,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=30,
            check=False,
        )
        if spv_res.returncode != 0 or not spv_out.is_file() or spv_out.stat().st_size == 0:
            raise AssertionError(
                f"slangc SPIR-V compilation of {entry} ({stage}) failed:\n{spv_res.stdout}\n{spv_res.stderr}\n"
                f"Emitted Slang:\n{slangi_path.read_text(encoding='utf-8')}"
            )

    clang_exe = shutil.which("clang++")
    if clang_exe is not None:
        repo_root = pathlib.Path(__file__).resolve().parents[2]
        driver_cpp = out_dir / "wave4_e2e_driver.cpp"
        driver_exe = out_dir / "wave4_e2e_driver"
        driver_cpp.write_text(
            '#include "wave4_fx.adhd.h"\n'
            "#include <cassert>\n"
            "#include <cstdint>\n"
            "#include <cstring>\n"
            "#include <string>\n"
            "#include <vector>\n\n"
            "struct MockFmt final{ enum Enum : u32{ RG32_FLOAT = 1u, RGB32_FLOAT = 2u, RGBA32_FLOAT = 3u }; };\n"
            "struct MockVertAttr final{\n"
            "    MockFmt::Enum fmt = MockFmt::RG32_FLOAT;\n"
            "    u32 offset = 0u;\n"
            "    u32 stride = 0u;\n"
            "    u32 bufIdx = 0u;\n"
            "    ::AStringView name;\n"
            "    MockVertAttr& setFormat(MockFmt::Enum f){ fmt = f; return *this; }\n"
            "    MockVertAttr& setOffset(u32 o){ offset = o; return *this; }\n"
            "    MockVertAttr& setElementStride(u32 s){ stride = s; return *this; }\n"
            "    MockVertAttr& setBufferIndex(u32 b){ bufIdx = b; return *this; }\n"
            "    MockVertAttr& setName(::AStringView n){ name = n; return *this; }\n"
            "};\n\n"
            "struct MockCmd final{\n"
            "    ::Name csId;\n"
            "    ::Name vsId;\n"
            "    ::Name asId;\n"
            "    ::Name msId;\n"
            "    ::Name fsId;\n"
            "    std::string variant;\n"
            "    std::vector<::GpuResourceBinding> resources;\n"
            "    u32 gx = 0u, gy = 0u, gz = 0u;\n"
            "    u32 indirectBuf = 0u, indirectOff = 0u;\n"
            "    u32 drawCount = 0u, indexedCount = 0u, meshCount = 0u;\n"
            "    void bindKernel(const ::Name id, ::AStringView v){ csId = id; variant = std::string(v); }\n"
            "    void bindGraphicsPipeline(const ::Name vs, const ::Name fs, ::AStringView v){ vsId = vs; fsId = fs; variant = std::string(v); }\n"
            "    void bindMeshletPipeline(const ::Name a, const ::Name ms, const ::Name fs, ::AStringView v){ asId = a; msId = ms; fsId = fs; variant = std::string(v); }\n"
            "    template<usize N>\n"
            "    void declareKernelResources(const ::GpuResourceBindings<N>& b){ resources.assign(b.begin(), b.end()); }\n"
            "    template<typename P>\n"
            "    void setPushConstants(const P&){}\n"
            "    void dispatch(u32 x, u32 y, u32 z){ gx = x; gy = y; gz = z; }\n"
            "    void dispatchIndirect(u32 b, u32 o){ indirectBuf = b; indirectOff = o; }\n"
            "    void draw(u32, u32, u32, u32){ ++drawCount; }\n"
            "    void drawIndexed(u32, u32, u32, i32, u32){ ++indexedCount; }\n"
            "    void dispatchMesh(u32 x, u32 y, u32 z){ ++meshCount; gx = x; gy = y; gz = z; }\n"
            "};\n\n"
            "int main(){\n"
            "    // 1. Verify named const workgroup size + DispatchGroups + typed Variant + DispatchIndirect + RWTexture2DArray\n"
            "    static_assert(NWB::Impl::Wave4::TiledGsCsGpuKernel::s_ThreadGroupSizeX == 4u);\n"
            "    static_assert(NWB::Impl::Wave4::TiledGsCsGpuKernel::s_ThreadGroupSizeY == 2u);\n"
            "    MockCmd cmd;\n"
            "    ::GpuTexture2D<Float4> tex(1u);\n"
            "    ::GpuSampler smp(2u);\n"
            "    ::GpuRWTexture2DArray<Float4> rwArr(3u);\n"
            "    ::GpuRawBuffer rawIn(4u);\n"
            "    ::GpuRWRawBuffer rawOut(5u);\n"
            "    NWB::Impl::Wave4::TiledGsCsGpuKernel::DispatchGroups(\n"
            "        cmd, NWB::Impl::Wave4::TiledGsCsGpuKernel::Pass::Hq,\n"
            "        7u, 5u, tex, smp, rwArr, rawIn, rawOut\n"
            "    );\n"
            "    assert(cmd.csId == NWB::Impl::Wave4::TiledGsCsGpuKernel::s_ShaderAssetId);\n"
            "    assert(cmd.variant == \"PASS=hq\");\n"
            "    assert(cmd.gx == 7u && cmd.gy == 5u && cmd.gz == 1u);\n"
            "    assert(cmd.resources.size() == 5u);\n"
            "    assert(cmd.resources[2].kind == ::GpuResourceKind::RWTexture2DArray && cmd.resources[2].access == ::GpuResourceAccess::ReadWrite);\n"
            "    NWB::Impl::Wave4::TiledGsCsGpuKernel::DispatchIndirect(\n"
            "        cmd, NWB::Impl::Wave4::TiledGsCsGpuKernel::Pass::Fast,\n"
            "        88u, 12u, tex, smp, rwArr, rawIn, rawOut\n"
            "    );\n"
            "    assert(cmd.variant == \"PASS=fast\" && cmd.indirectBuf == 88u && cmd.indirectOff == 12u);\n\n"
            "    // 2. Verify typed pipeline Draw, DrawIndexed, DispatchMesh + vertex attribute metadata\n"
            "    NWB::Impl::Wave4::Wave4GfxPipe::Draw(cmd, NWB::Impl::Wave4::Wave4GfxPipe::Mode::Wire, 3u, 1u, 1.0f, tex, smp, 0.5f);\n"
            "    NWB::Impl::Wave4::Wave4GfxPipe::DrawIndexed(cmd, NWB::Impl::Wave4::Wave4GfxPipe::Mode::Opaque, 6u, 1u, 0u, 0, 1.0f, tex, smp, 0.5f);\n"
            "    assert(cmd.vsId == ::Name(\"impl/wave4/gfx/vertex\") && cmd.fsId == ::Name(\"impl/wave4/gfx/fragment\"));\n"
            "    assert(cmd.drawCount == 1u && cmd.indexedCount == 1u);\n"
            "    NWB::Impl::Wave4::Wave4MeshPipe::DispatchMesh(cmd, NWB::Impl::Wave4::Wave4MeshPipe::Lod::L1, 3u, 2u, 1u, 1.0f);\n"
            "    assert(cmd.msId == ::Name(\"impl/wave4/mesh/mesh\") && cmd.meshCount == 1u && cmd.variant == \"LOD=l1\");\n"
            "    static_assert(NWB::Impl::Wave4::Wave4GfxPipe::s_VertexAttributeCount == 3u);\n"
            "    static_assert(NWB::Impl::Wave4::Wave4GfxPipe::s_VertexStride == 36u);\n"
            "    const auto attrs = NWB::Impl::Wave4::Wave4GfxPipe::BuildVertexAttributes<MockVertAttr, MockFmt::Enum>(2u);\n"
            "    assert(attrs[0].fmt == MockFmt::RGB32_FLOAT && attrs[0].offset == 0u && attrs[0].stride == 36u && attrs[0].bufIdx == 2u);\n"
            "    assert(attrs[1].fmt == MockFmt::RG32_FLOAT && attrs[1].offset == 12u);\n"
            "    assert(attrs[2].fmt == MockFmt::RGBA32_FLOAT && attrs[2].offset == 20u);\n\n"
            "    // 3. Verify richer GpuRunCpu (GpuConstant<T> + GpuRawBuffer/GpuRWRawBuffer)\n"
            "    NWB::Impl::Wave4::Wave4Ubo ubo;\n"
            "    ubo.offset = 10u;\n"
            "    ubo.mul = 3u;\n"
            "    ::Array<u8, 16u> inBytes{};\n"
            "    std::vector<u8> outBytes(16u, static_cast<u8>(0u));\n"
            "    for(u32 i = 0u; i < 4u; ++i){\n"
            "        const u32 v = i + 1u;\n"
            "        std::memcpy(inBytes.data() + i * 4u, &v, 4u);\n"
            "    }\n"
            "    std::vector<u32> words(4u, 0u);\n"
            "    NWB::Impl::Wave4::HostRunCpu(ubo, inBytes, ::Span<u8>(outBytes.data(), outBytes.size()), ::Span<u32>(words.data(), words.size()));\n"
            "    for(u32 i = 0u; i < 4u; ++i){\n"
            "        u32 outVal = 0u;\n"
            "        std::memcpy(&outVal, outBytes.data() + i * 4u, 4u);\n"
            "        assert(outVal == (i + 1u) * 3u + 10u);\n"
            "        assert(words[i] == (i + 1u) * 3u + 10u);\n"
            "    }\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        cpp_build = subprocess.run(
            [
                clang_exe,
                *clang_cpp_common_flags(clang_exe, repo_root, out_dir),
                str(driver_cpp),
                str(out_dir / "wave4_fx.adhd.cpp"),
                "-o", str(driver_exe),
            ],
            cwd=repo_root,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=60,
            check=False,
        )
        if cpp_build.returncode != 0:
            raise AssertionError(f"clang++ build of wave4_e2e_driver failed:\n{cpp_build.stdout}\n{cpp_build.stderr}")
        run_res = subprocess.run([str(driver_exe)], cwd=out_dir, capture_output=True, text=True, timeout=15, check=False)
        if run_res.returncode != 0:
            raise AssertionError(f"wave4_e2e_driver failed ({run_res.returncode}):\n{run_res.stdout}\n{run_res.stderr}")


def run_seamless_wave5_end_to_end_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    slangc = find_slangc(compiler)
    if slangc is None:
        raise AssertionError("slangc executable was not found in repository build tree or PATH")

    work = root / "seamless_wave5_e2e"
    src_root = work / "src"
    common_dir = src_root / "impl" / "wave5" / "common"
    gpu_dir = src_root / "impl" / "wave5" / "gpu"
    out_dir = work / "out"
    common_dir.mkdir(parents=True)
    gpu_dir.mkdir(parents=True)
    (out_dir / "impl" / "wave5" / "common").mkdir(parents=True)
    (out_dir / "impl" / "wave5" / "gpu").mkdir(parents=True)
    (out_dir / "impl" / "global.adhd.h").write_text("#pragma once\n", encoding="utf-8")

    slots_adhd = common_dir / "slots.adhd"
    slots_adhd.write_text(
        "const u32 s_Wave5BindIdx = 1u;\r\n"
        "const u32 s_Wave5BindSet = 0u;\r\n",
        encoding="utf-8",
    )
    unns_adhd = gpu_dir / "unns_math.adhd"
    unns_adhd.write_text(
        "const u32 s_Wave5Unused = 7u;\r\n"
        "u32 OffsetSlot(in u32 x){ return x + s_Wave5BindIdx; }\r\n",
        encoding="utf-8",
    )
    sg_child_adhd = gpu_dir / "sg_child.adhd"
    sg_child_adhd.write_text(
        "#include \"impl/wave5/common/slots.adhd\"\r\n"
        "[vk_binding(s_Wave5BindIdx, s_Wave5BindSet)] RWStructuredBuffer<u32> g_Wave5RawOut;\r\n",
        encoding="utf-8",
    )

    types_adhd = common_dir / "wave5_types.adhd"
    types_adhd.write_text(
        "class Wave5VertIn{\r\n"
        "    [semantic(\"POSITION\")] public f32x3u pos = f32x3u(0.0f);\r\n"
        "}\r\n"
        "class Wave5VertOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "}\r\n"
        "class Wave5AmpPayload{\r\n"
        "    public u32 scaleBits = 1u;\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    wave5_pipe_adhd = gpu_dir / "wave5_pipe.adhd"
    wave5_pipe_adhd.write_text(
        "#include \"impl/wave5/common/slots.adhd\"\r\n"
        "#include \"impl/wave5/common/wave5_types.adhd\"\r\n"
        "#include \"impl/wave5/gpu/unns_math.adhd\"\r\n"
        "#include \"impl/wave5/gpu/sg_child.adhd\"\r\n"
        "[gpu_pipeline, shader_name(\"impl/wave5/depth_only\")]\r\n"
        "class Wave5DepthPipe{\r\n"
        "    public Wave5VertOut vertex(in Wave5VertIn v, [row_major] in MatrixSingle mvp){\r\n"
        "        Wave5VertOut o;\r\n"
        "        o.svPos = f32x4(Mul(VectorSingle(v.pos, 1.0f), mvp));\r\n"
        "        g_Wave5RawOut[OffsetSlot(0u)] = 1u;\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "}\r\n"
        "[gpu_pipeline, shader_name(\"impl/wave5/amp_mesh\")]\r\n"
        "class Wave5AmpMeshPipe{\r\n"
        "    [numthreads(1, 1, 1)]\r\n"
        "    public void amplification(in f32 scale){\r\n"
        "        Wave5AmpPayload payload;\r\n"
        "        payload.scaleBits = cast<u32>(scale);\r\n"
        "        DispatchMesh(1u, 1u, 1u, payload);\r\n"
        "    }\r\n"
        "    [outputtopology(\"triangle\"), numthreads(1, 1, 1)]\r\n"
        "    public void mesh(in Wave5AmpPayload payload, out OutputVertices<Wave5VertOut, 3u> verts, out OutputIndices<u32x3u, 1u> tris){\r\n"
        "        SetMeshOutputCounts(3u, 1u);\r\n"
        "        verts[0u].svPos = f32x4(cast<f32>(payload.scaleBits), 0.0f, 0.0f, 1.0f);\r\n"
        "        tris[0u] = u32x3u(0u, 1u, 2u);\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    wave5_host_adhd = src_root / "impl" / "wave5" / "wave5_host.adhd"
    wave5_host_adhd.write_text(
        "#include \"impl/wave5/gpu/wave5_pipe.adhd\"\r\n"
        "class Wave5StepCfg{\r\n"
        "    public u32 add = 5u;\r\n"
        "}\r\n"
        "[gpu_kernel(64)]\r\n"
        "void Wave5LoopCs(in Wave5StepCfg cfg, mut GpuSpan<u32> outVals){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    u32 acc = cfg.add;\r\n"
        "    [unroll]\r\n"
        "    for(u32 k = 0u; k < 2u; ++k){\r\n"
        "        acc = acc + 3u;\r\n"
        "    }\r\n"
        "    outVals[idx] = acc + idx;\r\n"
        "}\r\n"
        "void HostWave5RunCpu(in Wave5StepCfg cfg, mut Span<u32> words){\r\n"
        "    GpuRunCpu(Wave5LoopCs, words.size(), cfg, words);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    ns_map = work / "namespaces.txt"
    ns_map.write_text(
        f"{slots_adhd}\tNWB::Impl::Wave5Common\n"
        f"{types_adhd}\tNWB::Impl::Wave5Common\n"
        f"{wave5_pipe_adhd}\tNWB::Impl::Wave5\n"
        f"{wave5_host_adhd}\tNWB::Impl::Wave5\n",
        encoding="utf-8",
    )

    for inp, rel_out, ns in (
        (wave5_pipe_adhd, out_dir / "impl" / "wave5" / "gpu", "NWB::Impl::Wave5"),
        (wave5_host_adhd, out_dir / "impl" / "wave5", "NWB::Impl::Wave5"),
    ):
        comp_res = subprocess.run(
            [
                str(compiler),
                "--input", str(inp),
                "--output", str(rel_out),
                "--namespace", ns,
                "--namespace-map", str(ns_map),
                "--include-dir", str(src_root),
                "--cpp-include-dir", str(out_dir),
            ],
            cwd=work,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=30,
            check=False,
        )
        if comp_res.returncode != 0:
            raise AssertionError(f"compiling {inp.name} failed:\n{comp_res.stdout}\n{comp_res.stderr}")

    pipe_hdr = (out_dir / "impl" / "wave5" / "gpu" / "wave5_pipe.adhd.h").read_text(encoding="utf-8")
    host_hdr = (out_dir / "impl" / "wave5" / "wave5_host.adhd.h").read_text(encoding="utf-8")
    if "sg_child.adhd.h" in pipe_hdr or "unns_math.adhd.h" in pipe_hdr or "slots.adhd.h" in pipe_hdr or "wave5_types.adhd.h" in pipe_hdr:
        raise AssertionError(f"wave5_pipe.adhd.h did not prune Slang-only/unreferenced headers:\n{pipe_hdr}")
    if "impl/wave5/gpu/wave5_pipe.adhd.h" not in host_hdr:
        raise AssertionError(f"wave5_host.adhd.h wrongly pruned wave5_pipe.adhd.h:\n{host_hdr}")

    pipe_slangi = out_dir / "impl" / "wave5" / "gpu" / "wave5_pipe.adhd.slangi"
    for stage, entry in (
        ("vertex", "Wave5DepthPipe_vertex"),
        ("amplification", "Wave5AmpMeshPipe_amplification"),
        ("mesh", "Wave5AmpMeshPipe_mesh"),
    ):
        spv_out = out_dir / f"{entry}.spv"
        spv_res = subprocess.run(
            [str(slangc), "-lang", "slang", "-emit-spirv-directly", "-fvk-use-entrypoint-name", "-target", "spirv", "-profile", "spirv_1_5", str(pipe_slangi), "-stage", stage, "-entry", entry, "-o", str(spv_out)],
            cwd=out_dir,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=30,
            check=False,
        )
        if spv_res.returncode != 0 or not spv_out.is_file() or spv_out.stat().st_size == 0:
            raise AssertionError(
                f"slangc SPIR-V compilation of {entry} ({stage}) failed:\n{spv_res.stdout}\n{spv_res.stderr}\n"
                f"Emitted Slang:\n{pipe_slangi.read_text(encoding='utf-8')}"
            )

    clang_exe = shutil.which("clang++")
    if clang_exe is not None:
        repo_root = pathlib.Path(__file__).resolve().parents[2]
        driver_cpp = out_dir / "wave5_e2e_driver.cpp"
        driver_exe = out_dir / "wave5_e2e_driver"
        driver_cpp.write_text(
            '#include "impl/wave5/wave5_host.adhd.h"\n'
            "#include <cassert>\n"
            "#include <string>\n"
            "#include <vector>\n\n"
            "struct MockCmd5 final{\n"
            "    ::Name vsId;\n"
            "    ::Name asId;\n"
            "    ::Name msId;\n"
            "    ::Name fsId;\n"
            "    u32 indCount = 0u;\n"
            "    u32 idxIndCount = 0u;\n"
            "    u32 meshCount = 0u;\n"
            "    void bindKernel(const ::Name, ::AStringView){}\n"
            "    void bindGraphicsPipeline(const ::Name vs, const ::Name fs, ::AStringView){ vsId = vs; fsId = fs; }\n"
            "    void bindMeshletPipeline(const ::Name a, const ::Name ms, const ::Name fs, ::AStringView){ asId = a; msId = ms; fsId = fs; }\n"
            "    template<usize N>\n"
            "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
            "    template<typename P>\n"
            "    void setPushConstants(const P&){}\n"
            "    void drawIndirect(u32, u32, u32 dc){ indCount += dc; }\n"
            "    void drawIndexedIndirect(u32, u32, u32 dc){ idxIndCount += dc; }\n"
            "    void dispatchMesh(u32, u32, u32){ ++meshCount; }\n"
            "};\n\n"
            "int main(){\n"
            "    static_assert(NWB::Impl::Wave5::Wave5DepthPipe::s_HasVertexStage);\n"
            "    static_assert(!NWB::Impl::Wave5::Wave5DepthPipe::s_HasFragmentStage);\n"
            "    static_assert(NWB::Impl::Wave5::Wave5AmpMeshPipe::s_HasAmplificationStage);\n"
            "    static_assert(NWB::Impl::Wave5::Wave5AmpMeshPipe::s_HasMeshStage);\n"
            "    static_assert(!NWB::Impl::Wave5::Wave5AmpMeshPipe::s_HasFragmentStage);\n"
            "    MockCmd5 cmd;\n"
            "    ::SIMDMatrix idMat = ::MatrixIdentity();\n"
            "    NWB::Impl::Wave5::Wave5DepthPipe::DrawIndirect(cmd, 1u, 0u, 2u, idMat);\n"
            "    NWB::Impl::Wave5::Wave5DepthPipe::DrawIndexedIndirect(cmd, 2u, 4u, 3u, idMat);\n"
            "    assert(cmd.vsId == ::Name(\"impl/wave5/depth_only/vertex\") && cmd.fsId == ::Name());\n"
            "    assert(cmd.indCount == 2u && cmd.idxIndCount == 3u);\n"
            "    NWB::Impl::Wave5::Wave5AmpMeshPipe::DispatchMesh(cmd, 1u, 1u, 1u, 4.0f);\n"
            "    assert(cmd.asId == ::Name(\"impl/wave5/amp_mesh/amplification\") && cmd.msId == ::Name(\"impl/wave5/amp_mesh/mesh\") && cmd.fsId == ::Name());\n"
            "    assert(cmd.meshCount == 1u);\n"
            "    NWB::Impl::Wave5::Wave5StepCfg cfg;\n"
            "    cfg.add = 7u;\n"
            "    std::vector<u32> words(4u, 0u);\n"
            "    NWB::Impl::Wave5::HostWave5RunCpu(cfg, ::Span<u32>(words.data(), words.size()));\n"
            "    for(u32 i = 0u; i < 4u; ++i){\n"
            "        assert(words[i] == 13u + i);\n"
            "    }\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        cpp_build = subprocess.run(
            [
                clang_exe,
                "-std=c++2c",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-fno-rtti",
                "-mavx2",
                "-mfma",
                "-mf16c",
                "-msse4.2",
                "-DFOUNDATION_DEBUG",
                "-I", str(repo_root),
                "-I", str(out_dir),
                "-isystem", str(repo_root / "3rd_parties" / "tsl"),
                "-isystem", str(repo_root / "3rd_parties" / "oneTBB" / "include"),
                str(driver_cpp),
                str(out_dir / "impl" / "wave5" / "gpu" / "wave5_pipe.adhd.cpp"),
                str(out_dir / "impl" / "wave5" / "wave5_host.adhd.cpp"),
                "-o", str(driver_exe),
            ],
            cwd=repo_root,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=60,
            check=False,
        )
        if cpp_build.returncode != 0:
            raise AssertionError(f"clang++ build of wave5_e2e_driver failed:\n{cpp_build.stdout}\n{cpp_build.stderr}")
        run_res = subprocess.run([str(driver_exe)], cwd=out_dir, capture_output=True, text=True, timeout=15, check=False)
        if run_res.returncode != 0:
            raise AssertionError(f"wave5_e2e_driver failed ({run_res.returncode}):\n{run_res.stdout}\n{run_res.stderr}")


def run_seamless_high_leverage_end_to_end_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    slangc = find_slangc(compiler)
    if slangc is None:
        raise AssertionError("slangc executable was not found in repository build tree or PATH")

    work = root / "seamless_hl_e2e"
    src_root = work / "src"
    out_dir = work / "out"
    src_root.mkdir(parents=True)
    out_dir.mkdir(parents=True)

    hl_adhd = src_root / "hl_fx.adhd"
    hl_adhd.write_text(
        "class HlPipeState{\r\n"
        "    public GpuSpan<u32> dst;\r\n"
        "    public u32 bias = 0u;\r\n"
        "}\r\n"
        "class HlCpuState{\r\n"
        "    public Array<u32, 8u> dst;\r\n"
        "    public u32 bias = 0u;\r\n"
        "}\r\n"
        "class HlVertOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "}\r\n"
        "class HlMeshPrim{\r\n"
        "    [semantic(\"SV_PrimitiveID\")] public u32 primId = 0u;\r\n"
        "}\r\n"
        "class HlRayPayload{\r\n"
        "    public f32x4 color = f32x4(0.0f);\r\n"
        "}\r\n"
        "class MockCmdHl{\r\n"
        "    public u32 dispatchCount = 0u;\r\n"
        "    public u32 gx = 0u;\r\n"
        "    public void bindKernel(in Name id, in StringView v){}\r\n"
        "    public void bindMeshletPipeline(in Name asId, in Name ms, in Name fs, in StringView v){}\r\n"
        "    public void bindRayTracingPipeline(in Name rgen, in Name miss, in Name chit, in Name ahit, in Name isect, in Name callId, in StringView v){}\r\n"
        "    public void declareKernelResources<B>(in B b){}\r\n"
        "    public void setPushConstants<P>(in P p){}\r\n"
        "    public void dispatch(in u32 x, in u32 y, in u32 z){ ++this.dispatchCount; this.gx = x; }\r\n"
        "    public void dispatchMeshIndirect(in u32 buf, in u32 off, in u32 dc){}\r\n"
        "    public void dispatchRays(in u32 w, in u32 h, in u32 d){}\r\n"
        "}\r\n"
        "void FreeSpanHelper(in u32 idx, mut GpuSpan<u32> outSpan, in u32 extra){\r\n"
        "    outSpan[idx] = outSpan[idx] + extra + idx;\r\n"
        "}\r\n"
        "[gpu_pipeline, shader_name(\"impl/hl/comp\")]\r\n"
        "class HlCompPipe{\r\n"
        "    private void applyStep(in u32 idx, mut HlPipeState st, in u32 factor){\r\n"
        "        st.dst[idx] = idx * factor + st.bias;\r\n"
        "        FreeSpanHelper(idx, st.dst, 2u);\r\n"
        "    }\r\n"
        "    [numthreads(8, 1, 1)]\r\n"
        "    public void compute([semantic(\"SV_DispatchThreadID\")] in u32x3u tid, mut HlPipeState st, in u32 factor){\r\n"
        "        if(tid.x >= st.dst.size()){ return; }\r\n"
        "        this.applyStep(tid.x, st, factor);\r\n"
        "    }\r\n"
        "}\r\n"
        "[gpu_pipeline, shader_name(\"impl/hl/mesh_ind\")]\r\n"
        "class HlMeshIndPipe{\r\n"
        "    [outputtopology(\"triangle\"), numthreads(1, 1, 1)]\r\n"
        "    public void mesh(in f32 scale, out OutputVertices<HlVertOut, 3u> verts, out OutputIndices<u32x3u, 1u> tris, out OutputPrimitives<HlMeshPrim, 1u> prims){\r\n"
        "        SetMeshOutputCounts(3u, 1u);\r\n"
        "        verts[0u].svPos = f32x4(scale, 0.0f, 0.0f, 1.0f);\r\n"
        "        tris[0u] = u32x3u(0u, 1u, 2u);\r\n"
        "        prims[0u].primId = 0u;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(in HlVertOut v){ return v.svPos; }\r\n"
        "}\r\n"
        "[gpu_pipeline, shader_define(\"RT\", \"fast\", \"hq\"), shader_name(\"impl/hl/rt\")]\r\n"
        "class HlRtPipe{\r\n"
        "    public void raygeneration(in GpuAccelStruct tlas, mut GpuRWTexture2D<f32x4> outImg){\r\n"
        "        HlRayPayload payload;\r\n"
        "        outImg[u32x2u(0u, 0u)] = payload.color;\r\n"
        "    }\r\n"
        "    public void miss(mut HlRayPayload payload){\r\n"
        "        payload.color = f32x4(0.1f, 0.2f, 0.3f, 1.0f);\r\n"
        "    }\r\n"
        "    public void closesthit(mut HlRayPayload payload, in BuiltInTriangleIntersectionAttributes attr){\r\n"
        "        payload.color = f32x4(attr.barycentrics.x, attr.barycentrics.y, 0.0f, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n"
        "class HlHostWorker{\r\n"
        "    private u32 m_gain = 3u;\r\n"
        "    private GpuDualSpan<u32> m_outDual;\r\n"
        "    public void setDual(in GpuDualSpan<u32> d){\r\n"
        "        this.m_outDual = d;\r\n"
        "    }\r\n"
        "    public void runStrided(mut MockCmdHl cmd, in u32 startIdx, in u32 endIdx, in u32 stride){\r\n"
        "        [cpu_threshold(8u)]\r\n"
        "        gpu_for(cmd, u32 i = startIdx; i < endIdx; i += stride){\r\n"
        "            this.m_outDual[i] = i * this.m_gain + 1u;\r\n"
        "        }\r\n"
        "    }\r\n"
        "}\r\n"
        "void HostCompRunCpu(mut HlCpuState st, in u32 factor){\r\n"
        "    GpuRunCpu(HlCompPipe, 1u, 1u, 1u, st, factor);\r\n"
        "}\r\n"
        "u32 TestHostHlCompRunCpu(in u32 idx, in u32 bias, in u32 factor){\r\n"
        "    HlCpuState st;\r\n"
        "    st.bias = bias;\r\n"
        "    HostCompRunCpu(st, factor);\r\n"
        "    return st.dst[idx];\r\n"
        "}\r\n"
        "void HostLaunchMeshAndRays(mut MockCmdHl cmd, in GpuAccelStruct tlas, mut GpuRWTexture2D<f32x4> rtOut){\r\n"
        "    GpuDispatchMeshIndirect(cmd, HlMeshIndPipe, 77u, 16u, 3u, 2.0f);\r\n"
        "    GpuDispatchRaysVariant(cmd, HlRtPipe, \"RT=hq\", 64u, 32u, 1u, tlas, rtOut);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    (out_dir / "impl").mkdir(parents=True, exist_ok=True)
    (out_dir / "impl" / "global.adhd.h").write_text("#pragma once\n", encoding="utf-8")

    compile_res = subprocess.run(
        [
            str(compiler),
            "--input", str(hl_adhd),
            "--output", str(out_dir),
            "--namespace", "NWB::Impl::HighLeverage",
            "--include-dir", str(src_root),
            "--cpp-include-dir", str(out_dir),
        ],
        cwd=work,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if compile_res.returncode != 0:
        raise AssertionError(f"compiling hl_fx.adhd failed:\n{compile_res.stdout}\n{compile_res.stderr}")

    slangi_path = out_dir / "hl_fx.adhd.slangi"
    for stage, entry in (
        ("compute", "HlCompPipe_compute"),
        ("mesh", "HlMeshIndPipe_mesh"),
        ("fragment", "HlMeshIndPipe_fragment"),
        ("raygeneration", "HlRtPipe_raygeneration"),
        ("miss", "HlRtPipe_miss"),
        ("closesthit", "HlRtPipe_closesthit"),
    ):
        spv_out = out_dir / f"{entry}.spv"
        spv_res = subprocess.run(
            [str(slangc), "-lang", "slang", str(slangi_path), "-target", "spirv", "-capability", "spirv_1_5", "-stage", stage, "-entry", entry, "-o", str(spv_out)],
            cwd=out_dir,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=30,
            check=False,
        )
        if spv_res.returncode != 0 or not spv_out.is_file() or spv_out.stat().st_size == 0:
            raise AssertionError(
                f"slangc SPIR-V compilation of {entry} ({stage}) failed:\n{spv_res.stdout}\n{spv_res.stderr}\n"
                f"Emitted Slang:\n{slangi_path.read_text(encoding='utf-8')}"
            )

    clang_exe = shutil.which("clang++")
    if clang_exe is not None:
        repo_root = pathlib.Path(__file__).resolve().parents[2]
        driver_cpp = out_dir / "hl_e2e_driver.cpp"
        driver_exe = out_dir / "hl_e2e_driver"
        driver_cpp.write_text(
            '#include "hl_fx.adhd.h"\n'
            "#include <cassert>\n"
            "#include <string>\n"
            "#include <vector>\n\n"
            "struct LocalCpuState final{\n"
            "    ::Span<u32> dst;\n"
            "    u32 bias = 0u;\n"
            "};\n\n"
            "struct SpyCmdHl final{\n"
            "    ::Name msId, fsId, rgenId, missId, chitId;\n"
            "    std::string variant;\n"
            "    std::vector<::GpuResourceBinding> resources;\n"
            "    u32 dispatchCount = 0u, gx = 0u, gy = 0u, gz = 0u;\n"
            "    u32 meshIndCount = 0u, meshIndBuf = 0u, meshIndOff = 0u, meshIndDrawCount = 0u;\n"
            "    u32 rtCount = 0u, rw = 0u, rh = 0u, rd = 0u;\n"
            "    void bindKernel(const ::Name, ::AStringView v){ variant = std::string(v); }\n"
            "    void bindMeshletPipeline(const ::Name, const ::Name ms, const ::Name fs, ::AStringView v){ msId = ms; fsId = fs; variant = std::string(v); }\n"
            "    void bindRayTracingPipeline(const ::Name rg, const ::Name mi, const ::Name ch, const ::Name, const ::Name, const ::Name, ::AStringView v){\n"
            "        rgenId = rg; missId = mi; chitId = ch; variant = std::string(v);\n"
            "    }\n"
            "    template<usize N>\n"
            "    void declareKernelResources(const ::GpuResourceBindings<N>& b){ resources.assign(b.begin(), b.end()); }\n"
            "    template<typename P>\n"
            "    void setPushConstants(const P&){}\n"
            "    void dispatch(u32 x, u32 y, u32 z){ ++dispatchCount; gx = x; gy = y; gz = z; }\n"
            "    void dispatchMeshIndirect(u32 b, u32 o, u32 dc){ ++meshIndCount; meshIndBuf = b; meshIndOff = o; meshIndDrawCount = dc; }\n"
            "    void dispatchRays(u32 w, u32 h, u32 d){ ++rtCount; rw = w; rh = h; rd = d; }\n"
            "};\n\n"
            "int main(){\n"
            "    std::vector<u32> compWords(8u, 0u);\n"
            "    LocalCpuState cpuState;\n"
            "    cpuState.dst = ::Span<u32>(compWords.data(), compWords.size());\n"
            "    cpuState.bias = 10u;\n"
            "    static_assert(NWB::Impl::HighLeverage::HlCompPipe::s_SupportsCpuRun);\n"
            "    NWB::Impl::HighLeverage::HlCompPipe::RunCpu(1u, 1u, 1u, cpuState, 4u);\n"
            "    for(u32 i = 0u; i < 8u; ++i){\n"
            "        assert(compWords[i] == (i * 4u + 10u) + 2u + i);\n"
            "    }\n"
            "    assert(NWB::Impl::HighLeverage::TestHostHlCompRunCpu(5u, 10u, 4u) == (5u * 4u + 10u) + 2u + 5u);\n\n"
            "    std::vector<u32> dualWords(32u, 0u);\n"
            "    ::GpuDualSpan<u32> dual(::GpuSpan<u32>(55u, 32u, 0u), dualWords);\n"
            "    NWB::Impl::HighLeverage::HlHostWorker worker;\n"
            "    worker.setDual(dual);\n"
            "    NWB::Impl::HighLeverage::MockCmdHl adhdCmd;\n"
            "    worker.runStrided(adhdCmd, 1u, 10u, 3u);\n"
            "    assert(adhdCmd.dispatchCount == 0u);\n"
            "    assert(dualWords[1] == 4u && dualWords[4] == 13u && dualWords[7] == 22u);\n"
            "    assert(dualWords[0] == 0u && dualWords[2] == 0u && dualWords[10] == 0u);\n"
            "    worker.runStrided(adhdCmd, 2u, 29u, 3u);\n"
            "    assert(adhdCmd.dispatchCount == 1u && adhdCmd.gx == 1u);\n"
            "    assert(dualWords[2] == 0u && dualWords[5] == 0u);\n\n"
            "    SpyCmdHl spy;\n"
            "    NWB::Impl::HighLeverage::HlMeshIndPipe::DispatchMeshIndirect(spy, 77u, 16u, 3u, 2.0f);\n"
            "    assert(spy.msId == ::Name(\"impl/hl/mesh_ind/mesh\") && spy.fsId == ::Name(\"impl/hl/mesh_ind/fragment\"));\n"
            "    assert(spy.meshIndCount == 1u && spy.meshIndBuf == 77u && spy.meshIndOff == 16u && spy.meshIndDrawCount == 3u);\n\n"
            "    ::GpuRWTexture2D<Float4> rtOut(10u);\n"
            "    NWB::Impl::HighLeverage::HlRtPipe::DispatchRays(\n"
            "        spy,\n"
            "        NWB::Impl::HighLeverage::HlRtPipe::Rt::Hq,\n"
            "        64u, 32u, 1u,\n"
            "        ::GpuAccelStruct(9u),\n"
            "        rtOut\n"
            "    );\n"
            "    assert(spy.rgenId == ::Name(\"impl/hl/rt/raygeneration\"));\n"
            "    assert(spy.missId == ::Name(\"impl/hl/rt/miss\"));\n"
            "    assert(spy.chitId == ::Name(\"impl/hl/rt/closesthit\"));\n"
            "    assert(spy.variant == \"RT=hq\");\n"
            "    assert(spy.rtCount == 1u && spy.rw == 64u && spy.rh == 32u && spy.rd == 1u);\n"
            "    assert(spy.resources.size() == 2u);\n"
            "    assert(spy.resources[0].kind == ::GpuResourceKind::AccelStruct);\n"
            "    assert(spy.resources[1].kind == ::GpuResourceKind::RWTexture2D);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        cpp_build = subprocess.run(
            [
                clang_exe,
                *clang_cpp_common_flags(clang_exe, repo_root, out_dir),
                str(driver_cpp),
                str(out_dir / "hl_fx.adhd.cpp"),
                "-o", str(driver_exe),
            ],
            cwd=repo_root,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=60,
            check=False,
        )
        if cpp_build.returncode != 0:
            raise AssertionError(f"clang++ build of hl_e2e_driver failed:\n{cpp_build.stdout}\n{cpp_build.stderr}")
        run_res = subprocess.run([str(driver_exe)], cwd=out_dir, capture_output=True, text=True, timeout=15, check=False)
        if run_res.returncode != 0:
            raise AssertionError(f"hl_e2e_driver failed ({run_res.returncode}):\n{run_res.stdout}\n{run_res.stderr}")

    bad_stride_adhd = src_root / "bad_stride.adhd"
    bad_stride_adhd.write_text(
        "class BadStrideCmd{\r\n"
        "    public void bindKernel(in Name id, in StringView v){}\r\n"
        "    public void declareKernelResources<B>(in B b){}\r\n"
        "    public void setPushConstants<P>(in P p){}\r\n"
        "    public void dispatch(in u32 x, in u32 y, in u32 z){}\r\n"
        "}\r\n"
        "void RunZeroStride(mut BadStrideCmd cmd, mut GpuSpan<u32> dst){\r\n"
        "    gpu_for(cmd, u32 i = 0u; i < 8u; i += 0u){\r\n"
        "        dst[i] = i;\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    bad_stride_res = subprocess.run(
        [
            str(compiler),
            "--input", str(bad_stride_adhd),
            "--output", str(out_dir / "bad_stride_out"),
            "--namespace", "NWB::Impl::HighLeverage",
            "--include-dir", str(src_root),
        ],
        cwd=work,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    bad_stride_diag = bad_stride_res.stdout + bad_stride_res.stderr
    if bad_stride_res.returncode == 0 or "'gpu_for' stride must be a positive integer" not in bad_stride_diag:
        raise AssertionError(f"expected non-positive constant stride diagnostic, got:\n{bad_stride_diag}")


def run_seamless_wave1_extensions_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    slangc = find_slangc(compiler)
    if slangc is None:
        raise AssertionError("slangc executable was not found in repository build tree or PATH")

    work = root / "seamless_wave1_e2e"
    src_root = work / "src"
    out_dir = work / "out"
    src_root.mkdir(parents=True)
    out_dir.mkdir(parents=True)

    w1_adhd = src_root / "wave1_fx.adhd"
    w1_adhd.write_text(
        "[gpu_kernel(8)]\r\n"
        "void ReduceGroupSum(in GpuSpan<u32> input, mut GpuSpan<u32> groupSums){\r\n"
        "    [groupshared] Array<u32, 8u> sharedMem;\r\n"
        "    const u32 tid = GpuIndex();\r\n"
        "    const u32 lane = tid & 7u;\r\n"
        "    if(tid < input.size()){\r\n"
        "        sharedMem[lane] = input[tid];\r\n"
        "    }\r\n"
        "    else{\r\n"
        "        sharedMem[lane] = 0u;\r\n"
        "    }\r\n"
        "    GroupMemoryBarrierWithGroupSync();\r\n"
        "    if(lane < 4u){ sharedMem[lane] = sharedMem[lane] + sharedMem[lane + 4u]; }\r\n"
        "    GroupMemoryBarrierWithGroupSync();\r\n"
        "    if(lane < 2u){ sharedMem[lane] = sharedMem[lane] + sharedMem[lane + 2u]; }\r\n"
        "    GroupMemoryBarrierWithGroupSync();\r\n"
        "    if(lane == 0u){\r\n"
        "        groupSums[tid >> 3u] = sharedMem[0u] + sharedMem[1u];\r\n"
        "    }\r\n"
        "}\r\n"
        "[gpu_kernel(2, 2)]\r\n"
        "void SampleScaleTex(in GpuTexture2D<f32x4> srcTex, in GpuSampler smp, mut GpuRWTexture2D<f32x4> dstTex, mut GpuRWTexture2D<u32> hitTex){\r\n"
        "    const u32x2u px = u32x2u(GpuIndex2().x, GpuIndex2().y);\r\n"
        "    const u32x2u dims = srcTex.getDimensions();\r\n"
        "    if(px.x >= dims.x || px.y >= dims.y){ return; }\r\n"
        "    const f32x2u uv = f32x2u((cast<f32>(px.x) + 0.5f) / cast<f32>(dims.x), (cast<f32>(px.y) + 0.5f) / cast<f32>(dims.y));\r\n"
        "    const VectorSingle c = VectorSingle(srcTex.sampleLevel(smp, uv, 0.0f));\r\n"
        "    dstTex.store(px, f32x4(c * 2.0f));\r\n"
        "    hitTex.atomicAdd(u32x2u(0u, 0u), 1u);\r\n"
        "}\r\n"
        "class MockCmdW1{\r\n"
        "    public u32 dispatchCount = 0u;\r\n"
        "    public u32 uploadCount = 0u;\r\n"
        "    public u32 lastUploadBytes = 0u;\r\n"
        "    public u32 gx = 0u;\r\n"
        "    public void bindKernel(in Name id, in StringView v){}\r\n"
        "    public void declareKernelResources<B>(in B b){}\r\n"
        "    public void setPushConstants<P>(in P p){}\r\n"
        "    public void dispatch(in u32 x, in u32 y, in u32 z){ ++this.dispatchCount; this.gx = x; }\r\n"
        "    public GpuSpan<T> uploadReadOnlySpan<T>(in Span<T> data){\r\n"
        "        ++this.uploadCount;\r\n"
        "        this.lastUploadBytes = cast<u32>(data.size() * size_of<T>());\r\n"
        "        return GpuSpan<T>(900u + this.uploadCount, cast<u32>(data.size()), 0u);\r\n"
        "    }\r\n"
        "}\r\n"
        "void DispatchStagedSpanReduce(mut MockCmdW1 cmd, in Span<u32> hostInput, mut GpuSpan<u32> gpuGroupSums){\r\n"
        "    GpuDispatch(cmd, ReduceGroupSum, cast<u32>(hostInput.size()), hostInput, gpuGroupSums);\r\n"
        "}\r\n"
        "u32 TestAutoStageArrayDispatch(){\r\n"
        "    Array<u32, 16u> hostArr;\r\n"
        "    for(u32 i = 0u; i < 16u; ++i){ hostArr[i] = i + 1u; }\r\n"
        "    MockCmdW1 cmd;\r\n"
        "    GpuSpan<u32> gpuOut(12u, 2u, 0u);\r\n"
        "    GpuDispatch(cmd, ReduceGroupSum, 16u, hostArr, gpuOut);\r\n"
        "    if(cmd.uploadCount != 1u || cmd.lastUploadBytes != 64u || cmd.dispatchCount != 1u){ return 0u; }\r\n"
        "    return cmd.gx;\r\n"
        "}\r\n"
        "class Wave1Worker{\r\n"
        "    private u32 m_bias = 5u;\r\n"
        "    private GpuDualSpan<u32> m_outDual;\r\n"
        "    private GpuDualRawBuffer m_rawDual;\r\n"
        "    public void configure(in GpuDualSpan<u32> outDual, in GpuDualRawBuffer rawDual){\r\n"
        "        this.m_outDual = outDual;\r\n"
        "        this.m_rawDual = rawDual;\r\n"
        "    }\r\n"
        "    private u32 computeWeighted(in u32 weight){\r\n"
        "        return weight * 3u + this.m_bias;\r\n"
        "    }\r\n"
        "    private void writeWeighted(in u32 idx, in u32 weight){\r\n"
        "        const u32 val = this.computeWeighted(weight);\r\n"
        "        this.m_outDual[idx] = val;\r\n"
        "        this.m_rawDual.storeU32(idx * 4u, val + 1u);\r\n"
        "    }\r\n"
        "    public void runMethodThreshold(mut MockCmdW1 cmd, in Span<u32> weights, in u32 count, in u64 threshold){\r\n"
        "        [numthreads(4, 1, 1), cpu_threshold(threshold)]\r\n"
        "        gpu_for(cmd, u32 i = 0u; i < count; ++i){\r\n"
        "            this.writeWeighted(i, weights[i]);\r\n"
        "        }\r\n"
        "    }\r\n"
        "}\r\n"
        "u32 RunWave1WorkerE2E(in Span<u32> weights, mut Span<u32> outWords, mut Span<u8> outRawBytes){\r\n"
        "    const GpuDualSpan<u32> outDual(GpuSpan<u32>(33u, cast<u32>(outWords.size()), 0u), outWords);\r\n"
        "    const GpuDualRawBuffer rawDual(GpuRWRawBuffer(44u), outRawBytes);\r\n"
        "    Wave1Worker worker;\r\n"
        "    worker.configure(outDual, rawDual);\r\n"
        "    MockCmdW1 cmd;\r\n"
        "    worker.runMethodThreshold(cmd, weights, cast<u32>(outWords.size()), 8u);\r\n"
        "    if(cmd.dispatchCount != 0u || cmd.uploadCount != 0u){ return 0u; }\r\n"
        "    worker.runMethodThreshold(cmd, weights, cast<u32>(outWords.size()), 4u);\r\n"
        "    if(cmd.dispatchCount != 1u || cmd.uploadCount != 1u || cmd.lastUploadBytes != 16u){ return 0u; }\r\n"
        "    return 1u;\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    (out_dir / "impl").mkdir(parents=True, exist_ok=True)
    (out_dir / "impl" / "global.adhd.h").write_text("#pragma once\n", encoding="utf-8")

    compile_res = subprocess.run(
        [
            str(compiler),
            "--input", str(w1_adhd),
            "--output", str(out_dir),
            "--namespace", "NWB::Impl::Wave1E2E",
            "--include-dir", str(src_root),
            "--cpp-include-dir", str(out_dir),
        ],
        cwd=work,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if compile_res.returncode != 0:
        raise AssertionError(f"compiling wave1_fx.adhd failed:\n{compile_res.stdout}\n{compile_res.stderr}")

    slangi_path = out_dir / "wave1_fx.adhd.slangi"
    slangi_text = slangi_path.read_text(encoding="utf-8")
    for entry in ("ReduceGroupSum", "SampleScaleTex"):
        spv_out = out_dir / f"{entry}.spv"
        spv_res = subprocess.run(
            [str(slangc), "-lang", "slang", str(slangi_path), "-target", "spirv", "-capability", "spirv_1_5", "-stage", "compute", "-entry", entry, "-o", str(spv_out)],
            cwd=out_dir,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=30,
            check=False,
        )
        if spv_res.returncode != 0 or not spv_out.is_file() or spv_out.stat().st_size == 0:
            raise AssertionError(
                f"slangc SPIR-V compilation of {entry} failed:\n{spv_res.stdout}\n{spv_res.stderr}\n"
                f"Emitted Slang:\n{slangi_text}"
            )
    if "__adhd_gf_m_" not in slangi_text:
        raise AssertionError(f"Expected synthesized gpu_for helper method in emitted Slang:\n{slangi_text}")

    clang_exe = shutil.which("clang++")
    if clang_exe is not None:
        repo_root = pathlib.Path(__file__).resolve().parents[2]
        driver_cpp = out_dir / "wave1_e2e_driver.cpp"
        driver_exe = out_dir / "wave1_e2e_driver"
        driver_cpp.write_text(
            '#include "wave1_fx.adhd.h"\n'
            "#include <cassert>\n"
            "#include <cmath>\n"
            "#include <vector>\n\n"
            "int main(){\n"
            "    // 1. [groupshared] + GroupMemoryBarrierWithGroupSync tree reduction (RunCpu & RunCpuWith)\n"
            "    static_assert(NWB::Impl::Wave1E2E::ReduceGroupSumGpuKernel::s_SupportsCpuRun);\n"
            "    std::vector<u32> redIn(16u);\n"
            "    for(u32 i = 0u; i < 16u; ++i){ redIn[i] = i + 1u; }\n"
            "    std::vector<u32> redOutSerial(2u, 0u);\n"
            "    NWB::Impl::Wave1E2E::ReduceGroupSumGpuKernel::RunCpu(16u, ::Span<const u32>(redIn.data(), redIn.size()), ::Span<u32>(redOutSerial.data(), redOutSerial.size()));\n"
            "    assert(redOutSerial[0] == 36u && redOutSerial[1] == 100u);\n\n"
            "    std::vector<u32> redOutPar(2u, 0u);\n"
            "    NWB::Impl::Wave1E2E::ReduceGroupSumGpuKernel::RunCpuWith([](const u32 count, auto&& fn){ for(u32 i = 0u; i < count; ++i){ fn(i); } }, 16u, ::Span<const u32>(redIn.data(), redIn.size()), ::Span<u32>(redOutPar.data(), redOutPar.size()));\n"
            "    assert(redOutPar[0] == 36u && redOutPar[1] == 100u);\n\n"
            "    // 2. GpuCpuTexture2D + GpuSampler + atomicAdd via GpuRunCpu\n"
            "    static_assert(NWB::Impl::Wave1E2E::SampleScaleTexGpuKernel::s_SupportsCpuRun);\n"
            "    std::vector<Float4> srcPixels(4u, Float4(0.5f, 1.5f, 2.5f, 1.0f));\n"
            "    std::vector<Float4> dstPixels(4u, Float4(0.0f, 0.0f, 0.0f, 0.0f));\n"
            "    std::vector<u32> hitPixels(4u, 0u);\n"
            "    ::GpuCpuTexture2D<Float4> srcTex(::Span<Float4>(srcPixels.data(), srcPixels.size()), 2u, 2u);\n"
            "    ::GpuCpuTexture2D<Float4> dstTex(::Span<Float4>(dstPixels.data(), dstPixels.size()), 2u, 2u);\n"
            "    ::GpuCpuTexture2D<u32> hitTex(::Span<u32>(hitPixels.data(), hitPixels.size()), 2u, 2u);\n"
            "    NWB::Impl::Wave1E2E::SampleScaleTexGpuKernel::RunCpu(2u, 2u, srcTex, ::GpuSampler(1u), dstTex, hitTex);\n"
            "    for(u32 i = 0u; i < 4u; ++i){\n"
            "        assert(std::fabs(dstPixels[i].x - 1.0f) < 0.001f);\n"
            "        assert(std::fabs(dstPixels[i].y - 3.0f) < 0.001f);\n"
            "        assert(std::fabs(dstPixels[i].z - 5.0f) < 0.001f);\n"
            "    }\n"
            "    assert(hitPixels[0] == 4u);\n\n"
            "    // 3. Auto-staged Span<u32> and Vector<u32> in GpuDispatch\n"
            "    NWB::Impl::Wave1E2E::MockCmdW1 cmd;\n"
            "    ::GpuSpan<u32> dummyOut(12u, 2u, 0u);\n"
            "    NWB::Impl::Wave1E2E::DispatchStagedSpanReduce(cmd, ::Span<const u32>(redIn.data(), redIn.size()), dummyOut);\n"
            "    assert(cmd.uploadCount == 1u && cmd.lastUploadBytes == 64u && cmd.dispatchCount == 1u && cmd.gx == 2u);\n"
            "    assert(NWB::Impl::Wave1E2E::TestAutoStageArrayDispatch() == 2u);\n\n"
            "    // 4. gpu_for [cpu_threshold] with this.<method>(), this.<field>, auto-staged Vector<u32>, GpuDualSpan, and GpuDualRawBuffer\n"
            "    std::vector<u32> weights = { 2u, 4u, 6u, 8u };\n"
            "    std::vector<u32> dualWords(4u, 0u);\n"
            "    std::vector<u8> rawBytes(16u, 0u);\n"
            "    assert(NWB::Impl::Wave1E2E::RunWave1WorkerE2E(::Span<const u32>(weights.data(), weights.size()), ::Span<u32>(dualWords.data(), dualWords.size()), ::Span<u8>(rawBytes.data(), rawBytes.size())) == 1u);\n"
            "    for(u32 i = 0u; i < 4u; ++i){\n"
            "        const u32 expected = weights[i] * 3u + 5u;\n"
            "        assert(dualWords[i] == expected);\n"
            "        const u32 storedRaw = static_cast<u32>(rawBytes[i * 4u]) | (static_cast<u32>(rawBytes[i * 4u + 1u]) << 8u) | (static_cast<u32>(rawBytes[i * 4u + 2u]) << 16u) | (static_cast<u32>(rawBytes[i * 4u + 3u]) << 24u);\n"
            "        assert(storedRaw == expected + 1u);\n"
            "    }\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        cpp_build = subprocess.run(
            [
                clang_exe,
                *clang_cpp_common_flags(clang_exe, repo_root, out_dir),
                str(driver_cpp),
                str(out_dir / "wave1_fx.adhd.cpp"),
                "-o", str(driver_exe),
            ],
            cwd=repo_root,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=60,
            check=False,
        )
        if cpp_build.returncode != 0:
            raise AssertionError(f"clang++ build of wave1_e2e_driver failed:\n{cpp_build.stdout}\n{cpp_build.stderr}")
        run_res = subprocess.run([str(driver_exe)], cwd=out_dir, capture_output=True, text=True, timeout=15, check=False)
        if run_res.returncode != 0:
            raise AssertionError(f"wave1_e2e_driver failed ({run_res.returncode}):\n{run_res.stdout}\n{run_res.stderr}")


def run_seamless_coherence_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    slangc = find_slangc(compiler)
    if slangc is None:
        raise AssertionError("slangc tool must be available for coherent ownership SPIR-V verification")

    work = root / "coherence_e2e"
    src_root = work / "src"
    out_dir = work / "out"
    src_root.mkdir(parents=True)
    out_dir.mkdir(parents=True)

    coh_adhd = src_root / "coherent_fx.adhd"
    coh_adhd.write_text(
        "class MockCmdCoh{\r\n"
        "    public u32 syncCount = 0u;\r\n"
        "    public u32 dispatchCount = 0u;\r\n"
        "    public u32 uploadSpanCount = 0u;\r\n"
        "    public u32 uploadBufCount = 0u;\r\n"
        "    public u32 uploadRawCount = 0u;\r\n"
        "    public u32 uploadConstCount = 0u;\r\n"
        "    public void bindKernel(in Name id, in StringView v){}\r\n"
        "    public void declareKernelResources<B>(in B b){}\r\n"
        "    public void setPushConstants<P>(in P p){}\r\n"
        "    public void dispatch(in u32 x, in u32 y, in u32 z){ ++this.dispatchCount; }\r\n"
        "    public GpuSpan<T> uploadReadOnlySpan<T>(in Span<T> d){ ++this.uploadSpanCount; return GpuSpan<T>(101u, cast<u32>(d.size()), 0u); }\r\n"
        "    public GpuBuffer<T> uploadReadOnlyBuffer<T>(in Span<T> d){ ++this.uploadBufCount; return GpuBuffer<T>(102u); }\r\n"
        "    public GpuRawBuffer uploadReadOnlyRaw(in Span<u8> b){ ++this.uploadRawCount; return GpuRawBuffer(103u); }\r\n"
        "    public GpuConstant<T> uploadConstant<T>(in T c){ ++this.uploadConstCount; return GpuConstant<T>(104u); }\r\n"
        "}\r\n"
        "class GpuOwnedDualBuffer<T>{\r\n"
        "    public Array<T, 4u> cpuData;\r\n"
        "    private GpuSpan<T> m_gpu;\r\n"
        "    private b8 m_cpuDirty = false;\r\n"
        "    private b8 m_gpuDirty = false;\r\n"
        "    public void init(in u32 slot){\r\n"
        "        this.m_gpu = GpuSpan<T>(slot, 4u, 0u);\r\n"
        "    }\r\n"
        "    public b8 isCpuDirty()const{ return this.m_cpuDirty; }\r\n"
        "    public b8 isGpuDirty()const{ return this.m_gpuDirty; }\r\n"
        "    public mut Array<T, 4u> writeCpu(){ this.m_cpuDirty = true; return this.cpuData; }\r\n"
        "    public in Array<T, 4u> readCpu()const{ return this.cpuData; }\r\n"
        "    public in GpuSpan<T> gpuSpan()const{ return this.m_gpu; }\r\n"
        "    public in GpuSpan<T> acquireGpuRead(mut MockCmdCoh cmd){\r\n"
        "        if(this.m_cpuDirty){ cmd.syncCount = cmd.syncCount + 1u; this.m_cpuDirty = false; }\r\n"
        "        return this.m_gpu;\r\n"
        "    }\r\n"
        "    public in GpuSpan<T> acquireGpuRead(mut MockCmdCoh cmd)const{\r\n"
        "        return this.m_gpu;\r\n"
        "    }\r\n"
        "    public mut GpuSpan<T> acquireGpuWrite(mut MockCmdCoh cmd, in b8 overwriteAll){\r\n"
        "        if(!overwriteAll && this.m_cpuDirty){ cmd.syncCount = cmd.syncCount + 1u; }\r\n"
        "        this.m_cpuDirty = false;\r\n"
        "        this.m_gpuDirty = true;\r\n"
        "        return this.m_gpu;\r\n"
        "    }\r\n"
        "    public in Array<T, 4u> acquireCpuRead()const{ return this.cpuData; }\r\n"
        "    public mut Array<T, 4u> acquireCpuWrite(in b8 overwriteAll){\r\n"
        "        if(overwriteAll){ this.m_gpuDirty = false; }\r\n"
        "        this.m_cpuDirty = true;\r\n"
        "        return this.cpuData;\r\n"
        "    }\r\n"
        "}\r\n"
        "class GpuOwnedDualRawBuffer{\r\n"
        "    public Array<u8, 16u> cpuData;\r\n"
        "    private GpuRWRawBuffer m_rw;\r\n"
        "    private b8 m_cpuDirty = false;\r\n"
        "    private b8 m_gpuDirty = false;\r\n"
        "    public void init(in u32 slot){\r\n"
        "        this.m_rw = GpuRWRawBuffer(slot);\r\n"
        "        for(u32 i = 0u; i < 16u; ++i){ this.cpuData[i] = 0u; }\r\n"
        "    }\r\n"
        "    public b8 isCpuDirty()const{ return this.m_cpuDirty; }\r\n"
        "    public b8 isGpuDirty()const{ return this.m_gpuDirty; }\r\n"
        "    public mut Array<u8, 16u> writeCpu(){ this.m_cpuDirty = true; return this.cpuData; }\r\n"
        "    public GpuRWRawBuffer gpuRaw()const{ return this.m_rw; }\r\n"
        "    public GpuRawBuffer readOnlyGpuRaw()const{ return GpuRawBuffer(this.m_rw.slot); }\r\n"
        "    public GpuRawBuffer acquireGpuRead(mut MockCmdCoh cmd){\r\n"
        "        if(this.m_cpuDirty){ cmd.syncCount = cmd.syncCount + 1u; this.m_cpuDirty = false; }\r\n"
        "        return GpuRawBuffer(this.m_rw.slot);\r\n"
        "    }\r\n"
        "    public GpuRawBuffer acquireGpuRead(mut MockCmdCoh cmd)const{\r\n"
        "        return GpuRawBuffer(this.m_rw.slot);\r\n"
        "    }\r\n"
        "    public mut GpuRWRawBuffer acquireGpuWrite(mut MockCmdCoh cmd, in b8 overwriteAll){\r\n"
        "        if(!overwriteAll && this.m_cpuDirty){ cmd.syncCount = cmd.syncCount + 1u; }\r\n"
        "        this.m_cpuDirty = false;\r\n"
        "        this.m_gpuDirty = true;\r\n"
        "        return this.m_rw;\r\n"
        "    }\r\n"
        "    public in Array<u8, 16u> acquireCpuRead()const{ return this.cpuData; }\r\n"
        "    public mut Array<u8, 16u> acquireCpuWrite(in b8 overwriteAll){\r\n"
        "        if(overwriteAll){ this.m_gpuDirty = false; }\r\n"
        "        this.m_cpuDirty = true;\r\n"
        "        return this.cpuData;\r\n"
        "    }\r\n"
        "}\r\n"
        "class CoherentCfg{ public u32 gain = 2u; public u32 offset = 10u; }\r\n"
        "[gpu_pipeline, shader_name(\"impl/coh/pipe\")]\r\n"
        "class CoherentComputePipe{\r\n"
        "    [numthreads(4, 1, 1)]\r\n"
        "    public void compute(\r\n"
        "        [semantic(\"SV_DispatchThreadID\")] in u32x3u tid,\r\n"
        "        in GpuSpan<u32> inVals,\r\n"
        "        in GpuBuffer<u32> roBuf,\r\n"
        "        in GpuRawBuffer roRaw,\r\n"
        "        in GpuConstant<CoherentCfg> cfg,\r\n"
        "        out GpuSpan<u32> outVals,\r\n"
        "        mut GpuRWRawBuffer rwRaw\r\n"
        "    ){\r\n"
        "        if(tid.x >= outVals.size()){ return; }\r\n"
        "        const CoherentCfg c = cfg.load();\r\n"
        "        const u32 v = inVals[tid.x] * c.gain + roBuf[tid.x] + roRaw.loadU32(tid.x * 4u) + c.offset;\r\n"
        "        outVals[tid.x] = v;\r\n"
        "        rwRaw.storeU32(tid.x * 4u, v + rwRaw.loadU32(tid.x * 4u));\r\n"
        "    }\r\n"
        "}\r\n"
        "u32 RunCoherenceFlowE2E(){\r\n"
        "    GpuOwnedDualBuffer<u32> ownedIn;\r\n"
        "    ownedIn.init(11u);\r\n"
        "    mut Array<u32, 4u> ownedInW = ownedIn.writeCpu();\r\n"
        "    for(u32 i = 0u; i < 4u; ++i){ ownedInW[i] = i + 1u; }\r\n"
        "    if(!ownedIn.isCpuDirty() || ownedIn.isGpuDirty()){ return 1u; }\r\n"
        "    GpuOwnedDualBuffer<u32> ownedOut;\r\n"
        "    ownedOut.init(12u);\r\n"
        "    mut Array<u32, 4u> ownedOutW = ownedOut.writeCpu();\r\n"
        "    for(u32 i = 0u; i < 4u; ++i){ ownedOutW[i] = 0u; }\r\n"
        "    ownedOutW[0u] = 777u;\r\n"
        "    GpuOwnedDualRawBuffer ownedRaw;\r\n"
        "    ownedRaw.init(13u);\r\n"
        "    mut Array<u8, 16u> ownedRawW = ownedRaw.writeCpu();\r\n"
        "    ownedRawW[0u] = 5u;\r\n"
        "    Array<u32, 4u> hostRoBuf;\r\n"
        "    for(u32 i = 0u; i < 4u; ++i){ hostRoBuf[i] = 3u; }\r\n"
        "    Array<u8, 16u> hostRoRaw;\r\n"
        "    for(u32 i = 0u; i < 16u; ++i){ hostRoRaw[i] = 0u; }\r\n"
        "    hostRoRaw[0u] = 4u;\r\n"
        "    CoherentCfg cfg;\r\n"
        "    MockCmdCoh cmd;\r\n"
        "    // Dispatch: in->syncs(1), out->skips sync(clears cpuDirty, sets gpuDirty), mut->syncs(2, sets gpuDirty)\r\n"
        "    GpuDispatchGroups(cmd, CoherentComputePipe, 1u, 1u, 1u, ownedIn, hostRoBuf, hostRoRaw, cfg, ownedOut, ownedRaw);\r\n"
        "    if(cmd.dispatchCount != 1u || cmd.syncCount != 2u){ return 2u; }\r\n"
        "    if(cmd.uploadBufCount != 1u || cmd.uploadRawCount != 1u || cmd.uploadConstCount != 1u){ return 3u; }\r\n"
        "    if(ownedIn.isCpuDirty() || ownedIn.isGpuDirty()){ return 4u; }\r\n"
        "    if(ownedOut.isCpuDirty() || !ownedOut.isGpuDirty()){ return 5u; }\r\n"
        "    if(ownedRaw.isCpuDirty() || !ownedRaw.isGpuDirty()){ return 6u; }\r\n"
        "    // RunCpu: out->clears gpuDirty & sets cpuDirty; mut->sets cpuDirty\r\n"
        "    GpuRunCpu(CoherentComputePipe, 1u, 1u, 1u, ownedIn, hostRoBuf, hostRoRaw, cfg, ownedOut, ownedRaw);\r\n"
        "    if(!ownedOut.isCpuDirty() || ownedOut.isGpuDirty()){ return 7u; }\r\n"
        "    if(!ownedRaw.isCpuDirty() || !ownedRaw.isGpuDirty()){ return 8u; }\r\n"
        "    if(ownedOut.readCpu()[0u] != 19u || ownedOut.readCpu()[1u] != 17u){ return 9u; }\r\n"
        "    const auto res = GpuCollectResources(CoherentComputePipe, ownedIn, GpuBuffer<u32>(1u), GpuRawBuffer(2u), GpuConstant<CoherentCfg>(3u), ownedOut, ownedRaw);\r\n"
        "    if(res.size() != 6u){ return 10u; }\r\n"
        "    // gpu_for [cpu_threshold] with Array<u32, 4u> & GpuOwnedDualBuffer<u32>\r\n"
        "    Array<u32, 4u> addArr;\r\n"
        "    for(u32 i = 0u; i < 4u; ++i){ addArr[i] = 100u + i; }\r\n"
        "    [numthreads(4, 1, 1), cpu_threshold(8u)]\r\n"
        "    gpu_for(cmd, u32 i = 0u; i < 4u; ++i){\r\n"
        "        ownedOut[i] = ownedIn[i] + addArr[i];\r\n"
        "    }\r\n"
        "    if(cmd.dispatchCount != 1u || ownedOut.readCpu()[2u] != 105u){ return 11u; }\r\n"
        "    // Above threshold triggers GPU branch: auto-stages Array<u32, 4u> and syncs dirty ownedOut\r\n"
        "    [numthreads(4, 1, 1), cpu_threshold(4u)]\r\n"
        "    gpu_for(cmd, u32 i = 0u; i < 4u; ++i){\r\n"
        "        ownedOut[i] = ownedIn[i] + addArr[i];\r\n"
        "    }\r\n"
        "    if(cmd.dispatchCount != 2u || cmd.uploadSpanCount != 1u || cmd.syncCount != 3u){ return 12u; }\r\n"
        "    if(ownedOut.isCpuDirty() || !ownedOut.isGpuDirty()){ return 13u; }\r\n"
        "    return 0u;\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    (out_dir / "impl").mkdir(parents=True, exist_ok=True)
    (out_dir / "impl" / "global.adhd.h").write_text("#pragma once\n", encoding="utf-8")

    compile_res = subprocess.run(
        [
            str(compiler),
            "--input", str(coh_adhd),
            "--output", str(out_dir),
            "--namespace", "NWB::Impl::CohE2E",
            "--include-dir", str(src_root),
            "--cpp-include-dir", str(out_dir),
        ],
        cwd=work,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if compile_res.returncode != 0:
        raise AssertionError(f"compiling coherent_fx.adhd failed:\n{compile_res.stdout}\n{compile_res.stderr}")

    slangi_path = out_dir / "coherent_fx.adhd.slangi"
    spv_out = out_dir / "compute.spv"
    spv_res = subprocess.run(
        [str(slangc), "-lang", "slang", str(slangi_path), "-target", "spirv", "-capability", "spirv_1_5", "-stage", "compute", "-entry", "CoherentComputePipe_compute", "-o", str(spv_out)],
        cwd=out_dir,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if spv_res.returncode != 0 or not spv_out.is_file() or spv_out.stat().st_size == 0:
        raise AssertionError(f"slangc SPIR-V compilation failed:\n{spv_res.stdout}\n{spv_res.stderr}")

    clang_exe = shutil.which("clang++")
    if clang_exe is not None:
        repo_root = pathlib.Path(__file__).resolve().parents[2]
        driver_cpp = out_dir / "coh_e2e_driver.cpp"
        driver_exe = out_dir / "coh_e2e_driver"
        driver_cpp.write_text(
            '#include "coherent_fx.adhd.h"\n'
            "#include <cassert>\n\n"
            "int main(){\n"
            "    assert(NWB::Impl::CohE2E::RunCoherenceFlowE2E() == 0u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        cpp_build = subprocess.run(
            [
                clang_exe,
                *clang_cpp_common_flags(clang_exe, repo_root, out_dir),
                str(driver_cpp),
                str(out_dir / "coherent_fx.adhd.cpp"),
                "-o", str(driver_exe),
            ],
            cwd=repo_root,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=60,
            check=False,
        )
        if cpp_build.returncode != 0:
            raise AssertionError(f"clang++ build of coh_e2e_driver failed:\n{cpp_build.stdout}\n{cpp_build.stderr}")
        run_res = subprocess.run([str(driver_exe)], cwd=out_dir, capture_output=True, text=True, timeout=15, check=False)
        if run_res.returncode != 0:
            raise AssertionError(f"coh_e2e_driver failed ({run_res.returncode}):\n{run_res.stdout}\n{run_res.stderr}")


def run_language_cpu_ergonomics_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    slangc = find_slangc(compiler)
    if slangc is None:
        raise AssertionError("slangc executable was not found in repository build tree or PATH")

    work = root / "lang_cpu_ergonomics_e2e"
    src_root = work / "src"
    sub_dir = src_root / "impl" / "erg"
    out_dir = work / "out"
    sub_dir.mkdir(parents=True)
    out_dir.mkdir()

    erg_adhd = sub_dir / "erg_fx.adhd"
    erg_adhd.write_text(
        "class ErgCmdMock{\r\n"
        "    public void bindKernel(in Name id, in StringView v){}\r\n"
        "    public void declareKernelResources<B>(in B b){}\r\n"
        "    public void setPushConstants<P>(in P p){}\r\n"
        "    public void dispatch(in u32 x, in u32 y, in u32 z){}\r\n"
        "    public u32 dispatchCount = 0u;\r\n"
        "}\r\n"
        "[gpu_pipeline]\r\n"
        "class MultiWaveErgPipe{\r\n"
        "    [numthreads(40)]\r\n"
        "    public void compute(\r\n"
        "        [semantic(\"SV_DispatchThreadID\")] in u32x3u tid,\r\n"
        "        mut GpuSpan<u32> outScalar,\r\n"
        "        mut GpuSpan<f32x4> outVec,\r\n"
        "        mut GpuSpan<u32> outSharedTotal\r\n"
        "    ){\r\n"
        "        [groupshared] u32 shAccum;\r\n"
        "        if(GpuLocalIndex() == 0u){ shAccum = 0u; }\r\n"
        "        DeviceMemoryBarrierWithGroupSync();\r\n"
        "        const u32 lane = WaveGetLaneIndex();\r\n"
        "        const u32 wcount = WaveGetLaneCount();\r\n"
        "        const u32 fullSum = WaveActiveSum(lane + 1u);\r\n"
        "        const u32 fullMin = WaveActiveMin(lane + 10u);\r\n"
        "        const u32 fullMax = WaveActiveMax(lane + 10u);\r\n"
        "        const u32 bitOr = WaveActiveBitOr(1u << (lane & 7u));\r\n"
        "        const u32 bitAnd = WaveActiveBitAnd(lane | 256u);\r\n"
        "        const b8 allPos = WaveActiveAllTrue((lane + 1u) > 0u);\r\n"
        "        const b8 anyEq5 = WaveActiveAnyTrue(lane == 5u);\r\n"
        "        const u32 activeCnt = WaveActiveCountBits((lane & 1u) == 0u);\r\n"
        "        const u32 prefixCnt = WavePrefixCountBits((lane & 1u) == 0u);\r\n"
        "        const u32 readFirst = WaveReadLaneFirst(lane + 100u);\r\n"
        "        const u32 readAt2 = WaveReadLaneAt(lane * 3u, 2u);\r\n"
        "        u32 divSum = 0u;\r\n"
        "        if(lane < 4u){\r\n"
        "            divSum = WaveActiveSum(lane + 1u);\r\n"
        "        }\r\n"
        "        else{\r\n"
        "            divSum = WaveActiveSum(100u);\r\n"
        "        }\r\n"
        "        if(WaveIsFirstLane()){\r\n"
        "            InterlockedAdd(shAccum, fullSum);\r\n"
        "        }\r\n"
        "        GroupMemoryBarrier();\r\n"
        "        DeviceMemoryBarrierWithGroupSync();\r\n"
        "        const VectorSingle vsum = WaveActiveSum(VectorSingle(1.0f, 2.0f, 3.0f, 4.0f));\r\n"
        "        outVec[tid.x] = f32x4(vsum);\r\n"
        "        u32 packed = fullSum;\r\n"
        "        if(wcount == 32u && allPos && Any(VectorSingle(0.0f, 1.0f, 0.0f, 0.0f)) && All(VectorSingle(1.0f, 2.0f, 3.0f, 4.0f)) && !All(VectorSingle(0.0f, 1.0f, 2.0f, 3.0f))){\r\n"
        "            packed = packed + (fullMin * 1000u);\r\n"
        "        }\r\n"
        "        if(anyEq5){\r\n"
        "            packed = packed + (fullMax * 100000u);\r\n"
        "        }\r\n"
        "        if(readFirst == 100u && readAt2 == 6u && bitOr == 255u && bitAnd == 256u){\r\n"
        "            outScalar[tid.x] = divSum + (activeCnt * 1000u) + (prefixCnt * 100000u);\r\n"
        "        }\r\n"
        "        if(tid.x == 0u){\r\n"
        "            outScalar[39u] = shAccum + packed;\r\n"
        "        }\r\n"
        "        outSharedTotal[tid.x] = shAccum;\r\n"
        "    }\r\n"
        "}\r\n"
        "[gpu_pipeline]\r\n"
        "class WaveDoubleAndLoopEpochPipe{\r\n"
        "    [numthreads(32)]\r\n"
        "    public void compute([semantic(\"SV_DispatchThreadID\")] in u32x3u tid, mut GpuSpan<f64> outD, mut GpuSpan<u32> outI){\r\n"
        "        f64 acc = 0.0;\r\n"
        "        for(u32 it = 0u; it < 3u; ++it){\r\n"
        "            acc = acc + WaveActiveSum(cast<f64>(it + 1u));\r\n"
        "        }\r\n"
        "        const VectorDouble vd = WaveActiveSum(VectorDouble(1.0, 2.0, 3.0, 4.0));\r\n"
        "        const f64x4 dv = f64x4(vd);\r\n"
        "        outD[tid.x] = acc + dv.x;\r\n"
        "        u32 intSimdOk = 0u;\r\n"
        "        if(All(i32x4(1, 2, 3, 4)) && !All(i32x4(1, 0, 3, 4)) && Any(i32x4(0, 0, 5, 0)) && !Any(i32x4(0, 0, 0, 0))){\r\n"
        "            intSimdOk = 1u;\r\n"
        "        }\r\n"
        "        outI[tid.x] = intSimdOk;\r\n"
        "    }\r\n"
        "}\r\n"
        "[gpu_kernel(2, 2)]\r\n"
        "void TextureFallbacksKernel(\r\n"
        "    in GpuTexture3D<f32x4> tex3d,\r\n"
        "    in GpuTexture2DArray<f32x4> texArr,\r\n"
        "    in GpuTexture2D<f32x4> tex2d,\r\n"
        "    in GpuSampler smp,\r\n"
        "    in GpuSamplerComparison cmpSmp,\r\n"
        "    mut GpuRWTexture3D<u32> rw3d,\r\n"
        "    mut GpuRWTexture2DArray<u32> rwArr,\r\n"
        "    mut GpuSpan<f32x4> outVec,\r\n"
        "    mut GpuSpan<f32> outCmp,\r\n"
        "    mut GpuSpan<u32> outDims\r\n"
        "){\r\n"
        "    const u32x2u i2 = GpuIndex2();\r\n"
        "    const f32x4 smpArr = texArr.sample(smp, f32x3u(0.5f, 0.5f, 1.0f));\r\n"
        "    if(i2.x == 0u && i2.y == 0u){\r\n"
        "        const u32x3u d3 = tex3d.getDimensions();\r\n"
        "        const u32x3u dA = texArr.getDimensions();\r\n"
        "        outDims[0u] = d3.x + d3.y * 10u + d3.z * 100u;\r\n"
        "        outDims[1u] = dA.x + dA.y * 10u + dA.z * 100u;\r\n"
        "        outVec[0u] = tex3d.sampleLevel(smp, f32x3u(0.5f, 0.5f, 0.5f), 0.0f);\r\n"
        "        outVec[1u] = smpArr;\r\n"
        "        outVec[2u] = tex2d.gatherRed(smp, f32x2u(0.5f, 0.5f));\r\n"
        "        outVec[3u] = texArr.gatherGreen(smp, f32x3u(0.5f, 0.5f, 1.0f));\r\n"
        "        outCmp[0u] = tex2d.sampleCmpLevelZero(cmpSmp, f32x2u(0.5f, 0.5f), 2.5f);\r\n"
        "        outCmp[1u] = texArr.sampleCmpLevelZero(cmpSmp, f32x3u(0.5f, 0.5f, 1.0f), 1.5f);\r\n"
        "    }\r\n"
        "    rw3d.atomicAdd(u32x3u(0u, 0u, 0u), 3u);\r\n"
        "    rwArr.atomicAdd(u32x3u(0u, 0u, 1u), 5u);\r\n"
        "}\r\n"
        "u32 RunLanguageCpuErgonomicsE2E(){\r\n"
        "    Array<u32, 40u> outScalar;\r\n"
        "    Array<f32x4, 40u> outVec;\r\n"
        "    Array<u32, 40u> outSharedTotal;\r\n"
        "    for(u32 i = 0u; i < 40u; ++i){\r\n"
        "        outScalar[i] = 0u;\r\n"
        "        outVec[i] = f32x4(0.0f);\r\n"
        "        outSharedTotal[i] = 0u;\r\n"
        "    }\r\n"
        "    GpuRunCpu(MultiWaveErgPipe, 1u, 1u, 1u, outScalar, outVec, outSharedTotal);\r\n"
        "    // Wave 0 has 32 lanes: sum(1..32) = 528. Wave 1 has 8 lanes (0..7): sum(1..8) = 36. Total shAccum = 564.\r\n"
        "    if(outSharedTotal[0u] != 564u || outSharedTotal[39u] != 564u){ return 1u; }\r\n"
        "    // Wave 0 lane 2 (divSum=10, activeCnt=16, prefixCnt=1) -> 10 + 16000 + 100000 = 116010\r\n"
        "    if(outScalar[2u] != 116010u){ return 2u; }\r\n"
        "    // Wave 0 lane 5 (else divSum=100*28=2800, activeCnt=16, prefixCnt=3) -> 2800 + 16000 + 300000 = 318800\r\n"
        "    if(outScalar[5u] != 318800u){ return 3u; }\r\n"
        "    // Wave 1 lane 1 (widx=1, local=1 < 4u: if divSum=1+2+3+4=10, activeCnt=4, prefixCnt=1) -> 104010\r\n"
        "    // Wave 1 lane 5 (widx=1, local=5 >= 4u: else divSum=100*4=400, activeCnt=4, prefixCnt=3) -> 304400\r\n"
        "    if(outScalar[33u] != 104010u || outScalar[37u] != 304400u){ return 4u; }\r\n"
        "    if(outVec[0u].x < 31.9f || outVec[0u].x > 32.1f || outVec[39u].x < 7.9f || outVec[39u].x > 8.1f){ return 5u; }\r\n"
        "    // Test 3D, 2DArray, 2D gather + comparison sampling on CPU\r\n"
        "    Array<f32x4, 8u> tex3dData;\r\n"
        "    for(u32 z = 0u; z < 2u; ++z){\r\n"
        "        for(u32 y = 0u; y < 2u; ++y){\r\n"
        "            for(u32 x = 0u; x < 2u; ++x){\r\n"
        "                const f32 base = cast<f32>(x + y * 2u + z * 4u + 1u);\r\n"
        "                tex3dData[z * 4u + y * 2u + x] = f32x4(base, base * 2.0f, 0.0f, 1.0f);\r\n"
        "            }\r\n"
        "        }\r\n"
        "    }\r\n"
        "    const GpuCpuTexture3D<f32x4> t3(tex3dData, 2u, 2u, 2u);\r\n"
        "    Array<f32x4, 8u> arrData;\r\n"
        "    arrData[0u] = f32x4(1.0f, 10.0f, 0.0f, 1.0f); arrData[1u] = f32x4(2.0f, 20.0f, 0.0f, 1.0f);\r\n"
        "    arrData[2u] = f32x4(3.0f, 30.0f, 0.0f, 1.0f); arrData[3u] = f32x4(4.0f, 40.0f, 0.0f, 1.0f);\r\n"
        "    arrData[4u] = f32x4(1.0f, 100.0f, 0.0f, 1.0f); arrData[5u] = f32x4(2.0f, 200.0f, 0.0f, 1.0f);\r\n"
        "    arrData[6u] = f32x4(3.0f, 300.0f, 0.0f, 1.0f); arrData[7u] = f32x4(4.0f, 400.0f, 0.0f, 1.0f);\r\n"
        "    const GpuCpuTexture2DArray<f32x4> ta(arrData, 2u, 2u, 2u);\r\n"
        "    Array<f32x4, 4u> tex2dData;\r\n"
        "    tex2dData[0u] = f32x4(1.0f, 0.0f, 0.0f, 1.0f); tex2dData[1u] = f32x4(2.0f, 0.0f, 0.0f, 1.0f);\r\n"
        "    tex2dData[2u] = f32x4(3.0f, 0.0f, 0.0f, 1.0f); tex2dData[3u] = f32x4(4.0f, 0.0f, 0.0f, 1.0f);\r\n"
        "    const GpuCpuTexture2D<f32x4> t2(tex2dData, 2u, 2u);\r\n"
        "    Array<u32, 8u> rw3dData;\r\n"
        "    Array<u32, 8u> rwArrData;\r\n"
        "    for(u32 i = 0u; i < 8u; ++i){ rw3dData[i] = 0u; rwArrData[i] = 0u; }\r\n"
        "    GpuCpuTexture3D<u32> rw3d(rw3dData, 2u, 2u, 2u);\r\n"
        "    GpuCpuTexture2DArray<u32> rwArr(rwArrData, 2u, 2u, 2u);\r\n"
        "    Array<f32x4, 4u> texOutVec;\r\n"
        "    Array<f32, 2u> texOutCmp;\r\n"
        "    Array<u32, 2u> texOutDims;\r\n"
        "    const GpuSampler smp = GpuSampler();\r\n"
        "    const GpuSamplerComparison cmpSmp = GpuSamplerComparison();\r\n"
        "    GpuRunCpu(TextureFallbacksKernel, 2u, 2u, t3, ta, t2, smp, cmpSmp, rw3d, rwArr, texOutVec, texOutCmp, texOutDims);\r\n"
        "    if(texOutDims[0u] != 222u || texOutDims[1u] != 222u){ return 6u; }\r\n"
        "    // Trilinear center of 1..8 is 4.5\r\n"
        "    if(texOutVec[0u].x < 4.49f || texOutVec[0u].x > 4.51f){ return 7u; }\r\n"
        "    // Slice 1 bilinear center of (1,2,3,4) is 2.5\r\n"
        "    if(texOutVec[1u].x < 2.49f || texOutVec[1u].x > 2.51f){ return 8u; }\r\n"
        "    // gatherRed at (0.5, 0.5) on 2x2 is (c01, c11, c10, c00) = (3, 4, 2, 1)\r\n"
        "    if(texOutVec[2u].x != 3.0f || texOutVec[2u].y != 4.0f || texOutVec[2u].z != 2.0f || texOutVec[2u].w != 1.0f){ return 9u; }\r\n"
        "    // gatherGreen on slice 1 is (300, 400, 200, 100)\r\n"
        "    if(texOutVec[3u].x != 300.0f || texOutVec[3u].y != 400.0f || texOutVec[3u].z != 200.0f || texOutVec[3u].w != 100.0f){ return 10u; }\r\n"
        "    // sampleCmpLevelZero(2.5 <= sample) hits 2/4 taps (3,4 pass; 1,2 fail) -> 0.5\r\n"
        "    if(texOutCmp[0u] < 0.49f || texOutCmp[0u] > 0.51f){ return 11u; }\r\n"
        "    // sampleCmpLevelZero(1.5 <= sample) hits 3/4 taps (2,3,4 pass; 1 fails) -> 0.75\r\n"
        "    if(texOutCmp[1u] < 0.74f || texOutCmp[1u] > 0.76f){ return 12u; }\r\n"
        "    if(rw3dData[0u] != 12u || rwArrData[4u] != 20u){ return 13u; }\r\n"
        "    // gpu_for [numthreads(4)] + <= + step + outer continue + inner loop continue\r\n"
        "    Array<u32, 8u> gfArr;\r\n"
        "    for(u32 i = 0u; i < 8u; ++i){ gfArr[i] = 99u; }\r\n"
        "    GpuDualSpan<u32> gfDual(GpuSpan<u32>(0u, 8u), gfArr);\r\n"
        "    ErgCmdMock cmd;\r\n"
        "    [numthreads(4), cpu_threshold(1024u)]\r\n"
        "    gpu_for(cmd, u32 i = 1u; i <= 7u; i += 2u){\r\n"
        "        if(i == 3u){ continue; }\r\n"
        "        u32 innerAcc = 0u;\r\n"
        "        for(u32 k = 0u; k < 4u; ++k){\r\n"
        "            if(k == 1u){ continue; }\r\n"
        "            innerAcc = innerAcc + k;\r\n"
        "        }\r\n"
        "        gfDual[i] = i * 10u + innerAcc;\r\n"
        "    }\r\n"
        "    if(gfArr[1u] != 15u || gfArr[3u] != 99u || gfArr[5u] != 55u || gfArr[7u] != 75u){ return 14u; }\r\n"
        "    Array<f64, 32u> outD;\r\n"
        "    Array<u32, 32u> outI;\r\n"
        "    for(u32 i = 0u; i < 32u; ++i){ outD[i] = 0.0; outI[i] = 0u; }\r\n"
        "    GpuRunCpu(WaveDoubleAndLoopEpochPipe, 1u, 1u, 1u, outD, outI);\r\n"
        "    if(outD[0u] < 223.9 || outD[0u] > 224.1){ return 15u; }\r\n"
        "    if(outI[0u] != 1u){ return 16u; }\r\n"
        "    [numthreads(4), cpu_threshold(1024u)]\r\n"
        "    gpu_for(cmd, i32 negIdx = 2; negIdx < -1; ++negIdx){\r\n"
        "        gfDual[0u] = 777u;\r\n"
        "    }\r\n"
        "    if(gfArr[0u] != 99u){ return 17u; }\r\n"
        "    return 0u;\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    (out_dir / "impl").mkdir(parents=True, exist_ok=True)
    (out_dir / "impl" / "global.adhd.h").write_text("#pragma once\n", encoding="utf-8")

    compile_res = subprocess.run(
        [
            str(compiler),
            "--input", str(erg_adhd),
            "--output", str(out_dir),
            "--namespace", "NWB::Impl::ErgE2E",
            "--include-dir", str(src_root),
            "--cpp-include-dir", str(out_dir),
        ],
        cwd=work,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if compile_res.returncode != 0:
        raise AssertionError(f"compiling erg_fx.adhd failed:\n{compile_res.stdout}\n{compile_res.stderr}")

    slangi_path = out_dir / "erg_fx.adhd.slangi"
    for entry in ("MultiWaveErgPipe_compute", "TextureFallbacksKernel"):
        spv_out = out_dir / f"{entry}.spv"
        spv_res = subprocess.run(
            [str(slangc), "-lang", "slang", str(slangi_path), "-target", "spirv", "-capability", "spirv_1_5", "-stage", "compute", "-entry", entry, "-o", str(spv_out)],
            cwd=out_dir,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=30,
            check=False,
        )
        if spv_res.returncode != 0 or not spv_out.is_file() or spv_out.stat().st_size == 0:
            raise AssertionError(f"slangc SPIR-V compilation of {entry} failed:\n{spv_res.stdout}\n{spv_res.stderr}")

    clang_exe = shutil.which("clang++")
    if clang_exe is not None:
        repo_root = pathlib.Path(__file__).resolve().parents[2]
        driver_cpp = out_dir / "erg_e2e_driver.cpp"
        driver_exe = out_dir / "erg_e2e_driver"
        driver_cpp.write_text(
            '#include "erg_fx.adhd.h"\n'
            "#include <cassert>\n\n"
            "int main(){\n"
            "    assert(NWB::Impl::ErgE2E::RunLanguageCpuErgonomicsE2E() == 0u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        cpp_build = subprocess.run(
            [
                clang_exe,
                *clang_cpp_common_flags(clang_exe, repo_root, out_dir),
                str(driver_cpp),
                str(out_dir / "erg_fx.adhd.cpp"),
                "-o", str(driver_exe),
            ],
            cwd=repo_root,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=60,
            check=False,
        )
        if cpp_build.returncode != 0:
            raise AssertionError(f"clang++ build of erg_e2e_driver failed:\n{cpp_build.stdout}\n{cpp_build.stderr}")
        run_res = subprocess.run([str(driver_exe)], cwd=out_dir, capture_output=True, text=True, timeout=15, check=False)
        if run_res.returncode != 0:
            raise AssertionError(f"erg_e2e_driver failed ({run_res.returncode}):\n{run_res.stdout}\n{run_res.stderr}")


def run_canonical_include_regression_test(compiler: pathlib.Path, root: pathlib.Path) -> None:
    src_root = root / "canon_inc_src"
    sub_a_gpu = src_root / "sub_a" / "gpu"
    sub_b_gpu = src_root / "sub_b" / "gpu"
    sub_a_gpu.mkdir(parents=True)
    sub_b_gpu.mkdir(parents=True)

    (sub_a_gpu / "push_constants.adhd").write_text(
        "const u32 s_GroupSize = 16u;\n"
        "class SubAPush{\n"
        "    public u32 other = 0u;\n"
        "}\n",
        encoding="utf-8",
    )
    (sub_b_gpu / "push_constants.adhd").write_text(
        "const u32 s_GroupSizeB = 8u;\n"
        "class SubBPush{\n"
        "    public u32 value = 1u;\n"
        "}\n",
        encoding="utf-8",
    )
    (sub_b_gpu / "helper.adhd").write_text(
        '#include "push_constants.adhd"\n'
        "u32 HelperBias(in SubBPush push){ GroupMemoryBarrierWithGroupSync(); return push.value + 1u; }\n",
        encoding="utf-8",
    )
    pipe_adhd = sub_b_gpu / "pipe.adhd"
    pipe_adhd.write_text(
        '#include "helper.adhd"\n'
        "[gpu_pipeline, shader_name(\"impl/canon/pipe\")]\n"
        "class CanonTestPipeline{\n"
        "    [numthreads(s_GroupSizeB, 1, 1)]\n"
        "    public void compute(in SubBPush push){\n"
        "        const u32 bias = HelperBias(push);\n"
        "    }\n"
        "}\n",
        encoding="utf-8",
    )

    out_dir = root / "canon_inc_out"
    out_dir.mkdir()
    result = subprocess.run(
        [
            str(compiler),
            "--input", str(pipe_adhd),
            "--output", str(out_dir),
            "-I", str(src_root / "sub_b"),
            "-I", str(src_root),
        ],
        cwd=root,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if result.returncode != 0:
        raise AssertionError(f"canonical include regression compile failed:\n{result.stdout}\n{result.stderr}")

    pipe_hdr = (out_dir / "pipe.adhd.h").read_text(encoding="utf-8")
    if '#include "sub_b/gpu/push_constants.adhd.h"' not in pipe_hdr:
        raise AssertionError(f"pipe.adhd.h missing canonical push_constants include:\n{pipe_hdr}")
    if "helper.adhd.h" in pipe_hdr:
        raise AssertionError(f"pipe.adhd.h unexpectedly included GPU helper header:\n{pipe_hdr}")

    gen_pipe_demo = src_root / "gen_pipe" / "impl" / "demo"
    gen_pipe_demo.mkdir(parents=True)
    (gen_pipe_demo / "pipe_stub.adhd").write_text("const u32 s_DemoPipeCount = 1u;\n", encoding="utf-8")
    host_dir = src_root / "impl" / "demo"
    host_dir.mkdir(parents=True)
    host_adhd = host_dir / "host.adhd"
    host_adhd.write_text(
        "#include <impl/demo/pipe_stub.adhd>\n"
        "u32 GetDemoCount(){ return s_DemoPipeCount; }\n",
        encoding="utf-8",
    )
    host_out = root / "canon_inc_host_out"
    host_out.mkdir()
    host_result = subprocess.run(
        [
            str(compiler),
            "--input", str(host_adhd),
            "--output", str(host_out),
            "-I", str(src_root),
            "-I", str(src_root / "gen_pipe"),
        ],
        cwd=root,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if host_result.returncode != 0:
        raise AssertionError(f"canonical nested include compile failed:\n{host_result.stdout}\n{host_result.stderr}")
    host_hdr = (host_out / "host.adhd.h").read_text(encoding="utf-8")
    if '#include "impl/demo/pipe_stub.adhd.h"' not in host_hdr or "gen_pipe/" in host_hdr:
        raise AssertionError(f"host.adhd.h used wrong include path for nested -I root:\n{host_hdr}")

    ns_consts = src_root / "impl" / "demo" / "consts.adhd"
    ns_consts.write_text("const u32 s_CrossNsGroupSize = 16u;\n", encoding="utf-8")
    ns_smoke_dir = src_root / "tests" / "smoke"
    ns_smoke_dir.mkdir(parents=True)
    ns_pipe = ns_smoke_dir / "cross_ns_pipe.adhd"
    ns_pipe.write_text(
        "#include <impl/demo/consts.adhd>\n"
        "[gpu_pipeline, shader_name(\"tests/smoke/cross_ns_pipe\")]\n"
        "class CrossNsPipePipeline{\n"
        "    [numthreads(s_CrossNsGroupSize, 1, 1)]\n"
        "    public void compute(in u32 value){}\n"
        "}\n",
        encoding="utf-8",
    )
    ns_map = root / "canon_inc_namespaces.txt"
    ns_map.write_text(
        f"{ns_consts.resolve()}\tNWB::Impl\n{ns_pipe.resolve()}\tNWB::Tests::Smoke\n",
        encoding="utf-8",
    )
    ns_out = root / "canon_inc_ns_out"
    ns_out.mkdir()
    ns_res = subprocess.run(
        [
            str(compiler),
            "--input", str(ns_pipe),
            "--output", str(ns_out),
            "--namespace", "NWB::Tests::Smoke",
            "--namespace-map", str(ns_map),
            "-I", str(src_root),
        ],
        cwd=root,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if ns_res.returncode != 0:
        raise AssertionError(f"cross-ns numthreads compile failed:\n{ns_res.stdout}\n{ns_res.stderr}")
    ns_hdr = (ns_out / "cross_ns_pipe.adhd.h").read_text(encoding="utf-8")
    if "static_cast<::u32>(::NWB::Impl::s_CrossNsGroupSize)" not in ns_hdr:
        raise AssertionError(f"cross_ns_pipe.adhd.h missing qualified cross-namespace numthreads constant:\n{ns_hdr}")


def run_gpu_diagnostics_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    diag_root = root / "gpu_diagnostics_e2e"
    diag_root.mkdir(parents=True)
    src = diag_root / "diag_kernel.adhd"
    src.write_text(
        "[gpu_kernel(64)]\r\n"
        "void DiagCompute(mut GpuSpan<u32> outBuf, in f32x3u pos){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    assert(idx < outBuf.size(), \"oob idx={}\", idx);\r\n"
        "    info(\"pos={}\", pos);\r\n"
        "    if(idx == 9999u)\r\n"
        "        warning(\"warn idx={}\", idx);\r\n"
        "    outBuf[idx] = idx;\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    out_dir = diag_root / "gen"
    res = subprocess.run(
        [str(compiler), "--input", str(src), "--output", str(out_dir), "-I", str(diag_root)],
        cwd=root,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if res.returncode != 0:
        raise AssertionError(f"gpu_diagnostics compile failed:\n{res.stdout}\n{res.stderr}")
    slangi = out_dir / "diag_kernel.adhd.slangi"
    slang_text = slangi.read_text(encoding="utf-8")
    if "#ifndef NWB_FINAL" not in slang_text or "printf(" not in slang_text or '#line 2 "diag_kernel.adhd"' not in slang_text or "#line 4" not in slang_text:
        raise AssertionError(f"unexpected gpu diagnostics slang output:\n{slang_text}")

    slangc = find_slangc(compiler)
    if slangc is None:
        raise AssertionError("slangc executable was not found in repository build tree or PATH")

    spv_g2 = out_dir / "diag_kernel_g2.spv"
    g2_res = subprocess.run(
        [
            str(slangc), "-lang", "slang", str(slangi),
            "-target", "spirv", "-profile", "spirv_1_6",
            "-capability", "SPV_KHR_non_semantic_info",
            "-warnings-as-errors", "all",
            "-stage", "compute", "-entry", "DiagCompute",
            "-g2", "-o", str(spv_g2),
        ],
        cwd=out_dir,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if g2_res.returncode != 0 or not spv_g2.is_file():
        raise AssertionError(f"slangc -g2 failed for gpu diagnostics:\n{g2_res.stdout}\n{g2_res.stderr}\n{slang_text}")
    g2_bytes = spv_g2.read_bytes()
    if b"NonSemantic.DebugPrintf" not in g2_bytes or b"diag_kernel.adhd" not in g2_bytes:
        raise AssertionError("expected NonSemantic.DebugPrintf and source filename in -g2 SPIR-V output")

    spv_fin = out_dir / "diag_kernel_fin.spv"
    fin_res = subprocess.run(
        [
            str(slangc), "-lang", "slang", str(slangi),
            "-target", "spirv", "-profile", "spirv_1_6",
            "-capability", "SPV_KHR_non_semantic_info",
            "-warnings-as-errors", "all",
            "-stage", "compute", "-entry", "DiagCompute",
            "-D", "NWB_FINAL=1", "-o", str(spv_fin),
        ],
        cwd=out_dir,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
    )
    if fin_res.returncode != 0 or not spv_fin.is_file():
        raise AssertionError(f"slangc -D NWB_FINAL=1 failed for gpu diagnostics:\n{fin_res.stdout}\n{fin_res.stderr}")
    fin_bytes = spv_fin.read_bytes()
    if b"NonSemantic.DebugPrintf" in fin_bytes:
        raise AssertionError("NonSemantic.DebugPrintf was not stripped under -D NWB_FINAL=1")


def main() -> None:
    compiler = pathlib.Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="nwb_adhd_include_") as name:
        root = pathlib.Path(name)
        run_layout_cli_tests(compiler, root)
        source_dir = root / "source"
        include_dir = root / "include"
        output_dir = root / "output"
        source_dir.mkdir()
        include_dir.mkdir()
        source = source_dir / "input.adhd"
        source.write_text('#include "shared.adhd"\n', encoding="utf-8")
        (include_dir / "shared.adhd").write_text("", encoding="utf-8")
        command = [str(compiler), "--input", str(source), "--output", str(output_dir), "--include-dir", str(include_dir)]

        result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
        if result.returncode != 0:
            raise AssertionError(f"missing include did not fall back: {result.stdout}\n{result.stderr}")

        header = output_dir / "input.adhd.h"
        generated = output_dir / "input.adhd.cpp"
        header.write_text("header sentinel", encoding="utf-8")
        generated.write_text("source sentinel", encoding="utf-8")
        (source_dir / "shared.adhd").mkdir()
        result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
        if result.returncode == 0 or "failed to read include" not in result.stdout + result.stderr:
            raise AssertionError(f"unreadable include did not fail: {result.stdout}\n{result.stderr}")
        if header.read_text(encoding="utf-8") != "header sentinel" or generated.read_text(encoding="utf-8") != "source sentinel":
            raise AssertionError("failed include changed existing generated output")

        first_dir = root / "first"
        second_dir = root / "second"
        first_dir.mkdir()
        second_dir.mkdir()
        first = first_dir / "duplicate.adhd"
        first.write_text("", encoding="utf-8")
        output_header = output_dir / "duplicate.adhd.h"
        output_source = output_dir / "duplicate.adhd.cpp"
        output_header.write_text("header sentinel", encoding="utf-8")
        output_source.write_text("source sentinel", encoding="utf-8")
        variants = ("duplicate.adhd", "DUPLICATE.adhd") if sys.platform == "win32" else ("duplicate.adhd",)
        for variant in variants:
            second = second_dir / variant
            second.write_text("", encoding="utf-8")
            command = [str(compiler), "--input", str(first), "--input", str(second), "--output", str(output_dir)]
            result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
            if result.returncode == 0 or "same output name" not in result.stdout + result.stderr:
                raise AssertionError(f"colliding outputs did not fail: {result.stdout}\n{result.stderr}")
            if output_header.read_text(encoding="utf-8") != "header sentinel" or output_source.read_text(encoding="utf-8") != "source sentinel":
                raise AssertionError("colliding inputs changed existing generated output")

        absent_output = root / "not_created"
        command = [str(compiler), "--input", str(first), "--input", str(second), "--output", str(absent_output)]
        result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
        if result.returncode == 0 or absent_output.exists():
            raise AssertionError("colliding inputs created an output directory")

        for depfile in (first, output_header):
            command = [str(compiler), "--input", str(first), "--output", str(output_dir), "--depfile", str(depfile)]
            result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
            if result.returncode == 0 or first.read_text(encoding="utf-8") != "" or output_header.read_text(encoding="utf-8") != "header sentinel":
                raise AssertionError(f"depfile collision damaged input or output: {result.stdout}\n{result.stderr}")

        if sys.platform == "win32":
            drive_relative = first.drive + os.path.relpath(first, root)
            drive_rooted = str(first)[len(first.drive):]
            for depfile in (drive_relative, drive_rooted):
                command = [str(compiler), "--input", str(first), "--output", str(output_dir), "--depfile", depfile]
                result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
                if result.returncode == 0 or first.read_text(encoding="utf-8") != "" or output_header.read_text(encoding="utf-8") != "header sentinel":
                    raise AssertionError(f"Windows path collision damaged input or output: {result.stdout}\n{result.stderr}")

        command = [str(compiler), "--input", str(first), "--input", str(output_header), "--output", str(output_dir)]
        result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
        if result.returncode == 0 or output_header.read_text(encoding="utf-8") != "header sentinel":
            raise AssertionError(f"output collision damaged a later input: {result.stdout}\n{result.stderr}")

        include_source = root / "include_source"
        include_source.mkdir()
        main_source = include_source / "with_include.adhd"
        included = include_source / "shared.adhd"
        main_source.write_text('#include "shared.adhd"\n', encoding="utf-8")
        included.write_text("", encoding="utf-8")
        command = [str(compiler), "--input", str(main_source), "--output", str(output_dir), "--depfile", str(included)]
        result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
        if result.returncode == 0 or included.read_text(encoding="utf-8") != "":
            raise AssertionError(f"depfile collision damaged an included source: {result.stdout}\n{result.stderr}")

        if sys.platform == "win32":
            source_forms = (main_source.drive + os.path.relpath(main_source, root), str(main_source)[len(main_source.drive):])
            for source_form in source_forms:
                command = [str(compiler), "--input", source_form, "--output", str(output_dir)]
                result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
                if result.returncode != 0:
                    raise AssertionError(f"Windows source path failed to resolve its include: {result.stdout}\n{result.stderr}")

        invalid = second_dir / "invalid.adhd"
        invalid.write_text("class {", encoding="utf-8")
        command = [str(compiler), "--input", str(first), "--input", str(invalid), "--output", str(output_dir)]
        result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
        if result.returncode == 0 or output_header.read_text(encoding="utf-8") != "header sentinel" or output_source.read_text(encoding="utf-8") != "source sentinel":
            raise AssertionError(f"later compile failure changed earlier output: {result.stdout}\n{result.stderr}")

        distinct = second_dir / "distinct.adhd"
        distinct.write_text("", encoding="utf-8")
        output_header.write_text("header sentinel", encoding="utf-8")
        output_source.write_text("source sentinel", encoding="utf-8")
        blocked_source_output = output_dir / "distinct.adhd.cpp"
        blocked_source_output.mkdir()
        command = [str(compiler), "--input", str(first), "--input", str(distinct), "--output", str(output_dir)]
        result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
        if result.returncode == 0 or output_header.read_text(encoding="utf-8") != "header sentinel" or output_source.read_text(encoding="utf-8") != "source sentinel" or (output_dir / "distinct.adhd.h").exists():
            raise AssertionError(f"batch output write failure mutated earlier outputs: {result.stdout}\n{result.stderr}")
        blocked_source_output.rmdir()

        command = [str(compiler), "--input", str(first), "--input", str(distinct), "--output", str(output_dir)]
        result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
        if result.returncode != 0 or not (output_dir / "distinct.adhd.h").is_file():
            raise AssertionError(f"distinct outputs did not succeed: {result.stdout}\n{result.stderr}")

        hardlink_dep = root / "hardlink_dep.d"
        try:
            os.link(first, hardlink_dep)
        except OSError:
            hardlink_dep = None
        if hardlink_dep is not None:
            command = [str(compiler), "--input", str(first), "--output", str(output_dir), "--depfile", str(hardlink_dep)]
            result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
            if result.returncode == 0:
                raise AssertionError("hardlinked depfile collision with input did not fail")
            hardlink_dep.unlink()

        ns_root = root / "ns_root"
        ns_sub = ns_root / "sub_pkg"
        ns_out = root / "ns_out"
        ns_sub.mkdir(parents=True)
        ns_input = ns_sub / "widget.adhd"
        ns_input.write_text("const u32 s_Value = 1u;\n", encoding="utf-8")
        rel_include_dir = os.path.relpath(ns_root, root)
        if sys.platform == "win32":
            rel_include_dir = rel_include_dir.upper()
        command = [str(compiler), "--input", str(ns_input), "--output", str(ns_out), "--include-dir", rel_include_dir]
        result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
        if result.returncode != 0 or "namespace NWB::SubPkg" not in (ns_out / "widget.adhd.h").read_text(encoding="utf-8"):
            raise AssertionError(f"relative/case-variant include-dir did not derive namespace: {result.stdout}\n{result.stderr}")

        ninja = shutil.which("ninja")
        if ninja:
            special_name = "source #$ space" if os.name == "nt" else "source #$ " + "\\ " + "\\" * 2 + " " + "\\" * 3 + " back\\slash:colon"
            special = root / special_name
            special.mkdir()
            dep_input = special / "input.adhd"
            dep_include = special / "shared #$.adhd"
            dep_input.write_text('#include "shared #$.adhd"\n', encoding="utf-8")
            dep_include.write_text("", encoding="utf-8")

            def make_escape(path: pathlib.Path) -> str:
                text = path.as_posix()
                out = []
                index = 0
                while index < len(text):
                    if text[index] == "\\":
                        start = index
                        while index < len(text) and text[index] == "\\":
                            index += 1
                        count = index - start
                        out.append("\\" * (count * 2 if index < len(text) and text[index] == " " else count))
                        continue
                    char = text[index]
                    if char in " #:":
                        out.append("\\")
                    elif char == "$":
                        out.append("$")
                    out.append(char)
                    index += 1
                return "".join(out)

            dep_second = special / "second.adhd"
            dep_second.write_text("", encoding="utf-8")
            for index, inputs in enumerate(((dep_input,), (dep_input, dep_second))):
                dep_output = root / f"dep_output_{index}"
                depfile = root / f"input_{index}.d"
                command = [str(compiler)]
                for item in inputs:
                    command.extend(["--input", str(item)])
                command.extend(["--output", str(dep_output), "--depfile", str(depfile)])
                result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
                if result.returncode != 0:
                    raise AssertionError(f"depfile compilation failed: {result.stdout}\n{result.stderr}")
                dep_content = depfile.read_text(encoding="utf-8")
                generated = tuple(dep_output / f"{item.stem}.adhd.{suffix}" for item in inputs for suffix in ("h", "cpp"))
                for path in generated:
                    path.unlink()
                touch = "; ".join(f"open(r'{path.as_posix()}', 'a').close()" for path in generated)
                command_text = f'"{sys.executable}" -c "{touch}"'.replace("$", "$$")
                manifest = root / f"build_{index}.ninja"
                manifest.write_text(f"rule generate\n  command = {command_text}\n  depfile = {ninja_escape(depfile)}\n  deps = gcc\nbuild {' '.join(ninja_escape(path) for path in generated)}: generate\n", encoding="utf-8")
                result = subprocess.run([ninja, "-f", str(manifest)], cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
                if result.returncode != 0:
                    raise AssertionError(f"Ninja could not consume depfile: {result.stdout}\n{result.stderr}")
                result = subprocess.run([ninja, "-f", str(manifest), "-t", "deps", str(generated[0])], cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
                expected = (*inputs, dep_include)
                dependency_output = result.stdout.replace("\\", "/") if os.name == "nt" else result.stdout
                if result.returncode != 0 or any(path.as_posix() not in dependency_output for path in expected):
                    raise AssertionError(f"Ninja lost depfile dependencies: {result.stdout}\n{result.stderr}")
                timestamp = generated[0].stat().st_mtime_ns + 2_000_000_000
                os.utime(dep_input, ns=(timestamp, timestamp))
                result = subprocess.run([ninja, "-f", str(manifest)], cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
                if result.returncode != 0 or "[1/1]" not in result.stdout:
                    raise AssertionError(f"Ninja did not rebuild after a dependency changed: {result.stdout}\n{result.stderr}")
                make = shutil.which("make") if os.name != "nt" else None
                if make:
                    make_depfile = root / f"make_input_{index}.d"
                    make_depfile.write_text(dep_content, encoding="utf-8")
                    makefile = root / f"build_{index}.mk"
                    makefile.write_text(f"include {make_depfile.name}\n{make_escape(generated[0])}:\n\t@:\n", encoding="utf-8")
                    timestamp = time.time_ns() - 1_000_000_000
                    os.utime(dep_input, ns=(timestamp, timestamp))
                    os.utime(generated[0], ns=(timestamp - 1_000_000_000, timestamp - 1_000_000_000))
                    result = subprocess.run([make, "-q", "-f", str(makefile), str(generated[0])], cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
                    if result.returncode != 1:
                        raise AssertionError(f"Make did not detect the changed dependency: {result.stdout}\n{result.stderr}")

            if os.name != "nt":
                bad_cases = (("source\tbad", False), ("source;bad", False), ("source\\#bad", False), ("source\\:bad", False), ("source\\$bad", False), ("source?bad", False), ("source%bad", False), ("source=bad", False), ("source[bad]", False), ("~", True))
                for index, (directory, relative_input) in enumerate(bad_cases):
                    bad_dir = root / directory
                    bad_dir.mkdir()
                    bad_input = bad_dir / "input.adhd"
                    bad_input.write_text("", encoding="utf-8")
                    bad_output = root / f"bad_dep_output_{index}"
                    bad_output.mkdir()
                    bad_header = bad_output / "input.adhd.h"
                    bad_source = bad_output / "input.adhd.cpp"
                    bad_depfile = root / f"bad_input_{index}.d"
                    for path in (bad_header, bad_source, bad_depfile):
                        path.write_text("sentinel", encoding="utf-8")
                    input_arg = bad_input.relative_to(root) if relative_input else bad_input
                    command = [str(compiler), "--input", str(input_arg), "--output", str(bad_output), "--depfile", str(bad_depfile)]
                    result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
                    if result.returncode == 0 or "cannot be represented safely" not in result.stdout + result.stderr:
                        raise AssertionError(f"unsafe depfile path {directory!r} was accepted: {result.stdout}\n{result.stderr}")
                    if any(path.read_text(encoding="utf-8") != "sentinel" for path in (bad_header, bad_source, bad_depfile)):
                        raise AssertionError("unsafe depfile path changed existing outputs")

                tail_include = root / "tail;bad.adhd"
                tail_include.write_text("", encoding="utf-8")
                tail_input = root / "tail_input.adhd"
                tail_input.write_text('#include "tail;bad.adhd"\n', encoding="utf-8")
                tail_output = root / "tail_output"
                tail_output.mkdir()
                tail_header = tail_output / "tail_input.adhd.h"
                tail_source = tail_output / "tail_input.adhd.cpp"
                tail_depfile = root / "tail_input.d"
                for path in (tail_header, tail_source, tail_depfile):
                    path.write_text("sentinel", encoding="utf-8")
                command = [str(compiler), "--input", str(tail_input), "--output", str(tail_output), "--depfile", str(tail_depfile)]
                result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
                if result.returncode == 0 or "cannot be represented safely" not in result.stdout + result.stderr:
                    raise AssertionError(f"unsafe included depfile path was accepted: {result.stdout}\n{result.stderr}")
                if any(path.read_text(encoding="utf-8") != "sentinel" for path in (tail_header, tail_source, tail_depfile)):
                    raise AssertionError("unsafe included depfile path changed existing outputs")

                for index, name in enumerate(("terminal:", "terminal\\")):
                    terminal_input = root / name
                    terminal_input.write_text("", encoding="utf-8")
                    terminal_output = root / f"terminal_output_{index}"
                    terminal_output.mkdir()
                    terminal_header = terminal_output / f"{name}.adhd.h"
                    terminal_source = terminal_output / f"{name}.adhd.cpp"
                    terminal_depfile = root / f"terminal_{index}.d"
                    for path in (terminal_header, terminal_source, terminal_depfile):
                        path.write_text("sentinel", encoding="utf-8")
                    command = [str(compiler), "--input", str(terminal_input), "--output", str(terminal_output), "--depfile", str(terminal_depfile)]
                    result = subprocess.run(command, cwd=root, capture_output=True, text=True, errors="replace", timeout=30, check=False)
                    if result.returncode == 0 or "cannot be represented safely" not in result.stdout + result.stderr:
                        raise AssertionError(f"unsafe terminal depfile path {name!r} was accepted: {result.stdout}\n{result.stderr}")
                    if any(path.read_text(encoding="utf-8") != "sentinel" for path in (terminal_header, terminal_source, terminal_depfile)):
                        raise AssertionError("unsafe terminal depfile path changed existing outputs")
        else:
            print("SKIP: Ninja depfile consumption check (Ninja not available)")

        check_unchanged_output_mtime_preserved(compiler, root)
        check_asset_cook_roles(compiler, root)
        check_conditional_exception_spec(compiler, root)
        run_slang_cli_tests(compiler, root)
        run_shared_specialization_cli_test(compiler, root)
        run_cpp_import_cli_tests(compiler, root, ninja)
        run_slang_extern_cli_tests(compiler, root)
        run_shader_list_cli_tests(compiler, root)
        run_seamless_gpu_end_to_end_cli_tests(compiler, root)
        run_seamless_wave4_end_to_end_cli_tests(compiler, root)
        run_seamless_wave5_end_to_end_cli_tests(compiler, root)
        run_seamless_high_leverage_end_to_end_cli_tests(compiler, root)
        run_seamless_wave1_extensions_e2e_cli_tests(compiler, root)
        run_seamless_coherence_e2e_cli_tests(compiler, root)
        run_language_cpu_ergonomics_e2e_cli_tests(compiler, root)
        run_canonical_include_regression_test(compiler, root)
        run_gpu_diagnostics_e2e_cli_tests(compiler, root)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3

import argparse
import concurrent.futures
import os
import pathlib
import platform
import re
import shutil
import subprocess
import sys
from collections.abc import Sequence
import tempfile
import time


REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]


def resolve_tool_arg(
    arg_value: str | None,
    missing_msg: str,
    *,
    required: bool,
    default_in_path: str | None = None,
    missing_default_msg: str = "",
) -> str | None:
    if arg_value:
        candidate = pathlib.Path(arg_value)
        if candidate.is_file():
            return os.path.abspath(arg_value)
        found = shutil.which(arg_value)
        if found:
            return found
        if required:
            raise AssertionError(missing_msg)
        return None
    if required and default_in_path and shutil.which(default_in_path) is None:
        raise AssertionError(missing_default_msg)
    return None


def run_subprocess_captured(
    command: Sequence[str | pathlib.Path],
    *,
    cwd: pathlib.Path,
    timeout: int = 30,
) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [str(part) for part in command],
        cwd=cwd,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=timeout,
        check=False,
    )


def run_adhd_compiler(
    compiler: pathlib.Path,
    args: Sequence[str | pathlib.Path],
    *,
    cwd: pathlib.Path,
    timeout: int = 30,
    expect_ok: bool | None = None,
    context: str = "",
) -> subprocess.CompletedProcess[str]:
    result = run_subprocess_captured([compiler, *args], cwd=cwd, timeout=timeout)
    if expect_ok is True and result.returncode != 0:
        label = context or "adhd_compiler"
        raise AssertionError(f"{label} failed:\n{result.stdout}\n{result.stderr}")
    if expect_ok is False and result.returncode == 0:
        label = context or "adhd_compiler"
        raise AssertionError(f"{label} unexpectedly succeeded:\n{result.stdout}\n{result.stderr}")
    return result


_CONFIGURED_CXX_COMPILER: str | None = None
_REQUIRE_CXX_COMPILER = False
_CONFIGURED_SPIRV_VAL: str | None = None
_REQUIRE_SPIRV_VAL = False
_LOGGED_CXX_SKIP = False
_LOGGED_SPIRV_VAL_SKIP = False
_CACHED_CLANG_ISA_FLAGS: dict[str, list[str]] = {}


def resolve_cxx_compiler() -> str | None:
    global _LOGGED_CXX_SKIP
    if _CONFIGURED_CXX_COMPILER is not None:
        return _CONFIGURED_CXX_COMPILER
    found = shutil.which("clang++")
    if found is None:
        if _REQUIRE_CXX_COMPILER:
            raise AssertionError("Required C++ compiler was not configured or found")
        if not _LOGGED_CXX_SKIP:
            print("SKIP: clang++ not found; skipping native C++ compile/run checks")
            _LOGGED_CXX_SKIP = True
    return found


def resolve_spirv_val(compiler: pathlib.Path | None = None) -> pathlib.Path | None:
    global _LOGGED_SPIRV_VAL_SKIP
    if _CONFIGURED_SPIRV_VAL is not None:
        return pathlib.Path(_CONFIGURED_SPIRV_VAL)
    exe_name = "spirv-val.exe" if sys.platform == "win32" else "spirv-val"
    if compiler is not None:
        same_dir = compiler.resolve().parent / exe_name
        if same_dir.is_file():
            return same_dir
    found = shutil.which("spirv-val")
    if found:
        return pathlib.Path(found)
    vulkan_sdk = os.environ.get("VULKAN_SDK")
    if vulkan_sdk:
        sdk_exe = pathlib.Path(vulkan_sdk) / "bin" / exe_name
        if sdk_exe.is_file():
            return sdk_exe
    if _REQUIRE_SPIRV_VAL:
        raise AssertionError("Required spirv-val tool was not configured or found")
    if not _LOGGED_SPIRV_VAL_SKIP:
        print("SKIP: spirv-val not found; skipping SPIR-V binary validation")
        _LOGGED_SPIRV_VAL_SKIP = True
    return None


def validate_spirv(
    spv_path: pathlib.Path,
    *,
    compiler: pathlib.Path,
    target_env: str = "vulkan1.2",
    label: str | None = None,
    extra_context: str = "",
) -> None:
    spirv_val = resolve_spirv_val(compiler)
    if spirv_val is None:
        return
    val_res = run_subprocess_captured([str(spirv_val), '--target-env', target_env, '--scalar-block-layout', str(spv_path)], cwd=spv_path.parent)
    if val_res.returncode != 0:
        desc = label or spv_path.name
        suffix = f"\n{extra_context}" if extra_context else ""
        raise AssertionError(f"spirv-val failed for {desc}:\n{val_res.stdout}\n{val_res.stderr}{suffix}")


def unescape_gcc_depfile_text(text: str) -> str:
    return re.sub(r"\\([ #:\\])", r"\1", text).replace("$$", "$").replace("\\", "/")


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
        ("class X : IGpuTaskGraphOutputLayerContributor{ public void acceptTaskGraphOutputLayer(in u64 generation, in QueueSubmissionToken token)override{} } [cpp_unwind] void Y(){}", "unsupported attribute on callable"),
        ("void Read(in cpp_ref u32 value){}", "expected"),
        ("[cpp_flags(nothrow)] extern void BadNothrow();", "unsupported attribute on callable"),
        ("[cpp_flags(no_copy)] extern class BadNoCopy;", "unsupported attribute on class"),
        ("[cpp_flags(small_value)] extern class BadSmallValue;", "unsupported attribute on class"),
        ("[cpp_flags(scratch_arena)] extern void BadScratchArena();", "unsupported attribute on callable"),
        ("[arena] extern class BadExternArena;", "unsupported attribute on class"),
        ("class A{} class B{ public B(in A a){} } class Retains{ private in B b; public Retains(in B value){ this.b = value; } } "
         "void Bad(in A a){ Retains dangling(a); }", "a retained reference cannot bind to a temporary created by an implicit class conversion"),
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
        result = run_adhd_compiler(compiler, ['--input', str(path), '--output', str(output), '--namespace', namespace, '--namespace-map', str(namespace_map), '-I', str(folder)], cwd=folder)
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


def run_cpp_sibling_cli_test(compiler: pathlib.Path, root: pathlib.Path) -> None:
    folder = root / "cpp_sibling"
    sdk = folder / "sdk"
    nested = sdk / "nested"
    clients = folder / "clients"
    output = folder / "generated"
    depfile = folder / "consumer.d"
    nested.mkdir(parents=True)
    clients.mkdir()
    (nested / "widget.h").write_text(
        "#pragma once\n"
        "enum class WidgetMode : unsigned int { On = 1u };\n"
        "struct Widget { unsigned int value() const; };\n"
        "inline constexpr unsigned int WidgetWidth = 4u;\n"
        "unsigned int InspectWidget(Widget, WidgetMode);\n",
        encoding="utf-8",
    )
    (nested / "widget.adhd").write_text(
        '[cpp_name("WIDGET_REGISTER")] extern registration BindWidget(label);\n'
        "extern enum WidgetMode : u32 { On = 1u, }\n"
        "extern class Widget{ public u32 value() const; }\n"
        "extern const u32 WidgetWidth;\n"
        "extern u32 InspectWidget(in Widget widget, in WidgetMode mode);\n",
        encoding="utf-8",
    )
    (sdk / "module.adhd").write_text(
        '#include "nested/widget.adhd"\n'
        '[cpp_header("<sdk/alternate.h>"), cpp_name("::Custom::Read")] extern u32 ReadAlias();\n',
        encoding="utf-8",
    )
    (sdk / "module.h").write_text("#error explicit header should win\n", encoding="utf-8")
    (sdk / "alternate.h").write_text("namespace Custom { unsigned int Read(); }\n", encoding="utf-8")
    (sdk / "wrapper.adhd").write_text(
        "namespace_wrapper WRAPPED;\nextern u32 WrappedValue();\n", encoding="utf-8"
    )
    (sdk / "slang.adhd").write_text('[slang_name("OnlySlang")] extern u32 OnlySlang();\n', encoding="utf-8")
    (sdk / "bare.adhd").write_text("extern u32 PlainValue();\n", encoding="utf-8")
    for decoy in (sdk / "wrapper.h", sdk / "slang.h", root / "bare.h"):
        decoy.write_text("#error unrelated C++ header\n", encoding="utf-8")
    (clients / "consumer.h").write_text(
        "unsigned int LocalValue();\nnamespace Native { unsigned int Different(); }\n", encoding="utf-8"
    )
    (clients / "consumer.adhd").write_text(
        '#include <sdk/module.adhd>\n'
        '#include <sdk/wrapper.adhd>\n#include <sdk/slang.adhd>\n#include <sdk/bare.adhd>\n'
        "registration BindWidget(WidgetLabel);\n"
        "extern u32 LocalValue();\n"
        '[cpp_name("::Native::Different")] extern u32 LocalAlias();\n'
        "u32 Consume(in Widget widget){\n"
        "    return InspectWidget(widget, WidgetMode::On) + widget.value() + WidgetWidth + ReadAlias() + LocalValue()\n"
        "        + LocalAlias() + WrappedValue() + PlainValue();\n"
        "}\n",
        encoding="utf-8",
    )
    run_adhd_compiler(
        compiler,
        [
            "--input", clients / "consumer.adhd", "--output", output, "--depfile", depfile,
            "--namespace", "CliSibling", "-I", folder, "--cpp-include-dir", folder,
        ],
        cwd=root,
        expect_ok=True,
        context="C++ sibling header inference",
    )
    header = (output / "consumer.adhd.h").read_text(encoding="utf-8")
    source = (output / "consumer.adhd.cpp").read_text(encoding="utf-8")
    deps = unescape_gcc_depfile_text(depfile.read_text(encoding="utf-8"))
    for path in ("clients/consumer.h", "sdk/nested/widget.h"):
        if f"#include <{path}>" not in header or path not in deps:
            raise AssertionError(f"missing C++ dependency {path}:\n{header}\n{deps}")
    excluded = ("module.h", "wrapper.h", "slang.h", "bare.h", "::WrappedValue", "::PlainValue")
    if any(name in header + source + deps for name in excluded) or "::Widget" not in header or "#include <sdk/alternate.h>" not in header:
        raise AssertionError(f"incorrect C++ mirror or explicit override:\n{header}\n{deps}")
    for symbol in ("WIDGET_REGISTER(WidgetLabel)", "::InspectWidget", "::WidgetMode::On", "::WidgetWidth", "::Custom::Read", "::LocalValue", "::Native::Different"):
        if symbol not in source + header:
            raise AssertionError(f"missing C++ name {symbol}:\n{header}\n{source}")

    mirror = sdk / "generated.adhd"
    mirror.with_suffix(".h").write_text(
        "unsigned int Native();\nnamespace Custom { unsigned int Aliased(); }\n"
        "enum class SmallSigned : signed char { Low = -128 };\n"
        "enum class TinyUnsigned : unsigned char { Top = 128 };\n"
        "enum class WideSigned : long long { MinSigned = -9223372036854775807LL - 1 };\n"
        "enum class WideUnsigned : unsigned long long { MaxUnsigned = 18446744073709551615ULL };\n",
        encoding="utf-8",
    )
    caller = clients / "caller.adhd"
    use_native = "u32 Call(){ return Native() + Aliased(); }\n"
    caller.write_text(use_native, encoding="utf-8")
    common = ["--input", caller, "--output", output, "-I", folder, "--cpp-include-dir", folder]
    run_adhd_compiler(
        compiler,
        [*common, "--cpp-header", "sdk/generated.h", "--emit-cpp-externs", mirror],
        cwd=root,
        expect_ok=True,
        context="emitting colocated C++ externs",
    )
    generated = mirror.read_text(encoding="utf-8")
    if "cpp_header" in generated or 'cpp_name("::Native")' in generated or 'cpp_name("::Custom::Aliased")' not in generated:
        raise AssertionError(f"incorrect generated C++ extern defaults:\n{generated}")
    for value in ("Low = -128", "Top = 128u", "MinSigned = -9223372036854775807ll - 1ll", "MaxUnsigned = 18446744073709551615ull"):
        if value not in generated:
            raise AssertionError(f"incorrect C++ enum value {value}\n{generated}")
    other = sdk / "other.adhd"
    other.with_suffix(".h").write_text("#error different C++ target\n", encoding="utf-8")
    run_adhd_compiler(
        compiler,
        [*common, "--cpp-header", "sdk/generated.h", "--emit-cpp-externs", other],
        cwd=root,
        expect_ok=True,
        context="emitting C++ externs at a different location",
    )
    standalone = other.read_text(encoding="utf-8")
    if 'cpp_header("sdk/generated.h")' not in standalone or 'cpp_name("::Native")' not in standalone:
        raise AssertionError(f"missing explicit C++ extern overrides:\n{standalone}")
    caller.write_text('#include <sdk/generated.adhd>\n' + use_native, encoding="utf-8")
    run_adhd_compiler(compiler, common, cwd=root, expect_ok=True, context="reusing colocated C++ externs")
    roundtrip = "".join((output / f"caller.adhd.{ext}").read_text(encoding="utf-8") for ext in ("h", "cpp"))
    if any(item not in roundtrip for item in ("#include <sdk/generated.h>", "::Native()", "::Custom::Aliased()")):
        raise AssertionError(f"failed to preserve C++ extern bindings:\n{roundtrip}")

    redundant = clients / "redundant.adhd"
    redundant.with_suffix(".h").write_text("unsigned int Redundant();\n", encoding="utf-8")
    for attribute in ('cpp_header("<clients/redundant.h>")', 'cpp_name("::Redundant")'):
        redundant.write_text(f"[{attribute}] extern u32 Redundant();\n", encoding="utf-8")
        result = run_adhd_compiler(
            compiler,
            ["--input", redundant, "--output", output, "--cpp-include-dir", folder.relative_to(root)],
            cwd=root,
            expect_ok=False,
            context=f"redundant {attribute}",
        )
        expected = f"redundant '[{attribute.split('(')[0]}"
        if expected not in result.stdout + result.stderr:
            raise AssertionError(f"missing {expected} diagnostic:\n{result.stdout}\n{result.stderr}")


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
    result = run_subprocess_captured(command, cwd=root)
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

    dep_text = unescape_gcc_depfile_text(cpp_depfile.read_text(encoding="utf-8"))
    if widget_header.as_posix().lower() not in dep_text.lower() or detail_header.as_posix().lower() not in dep_text.lower():
        raise AssertionError(f"depfile missing imported C++ headers:\n{dep_text}")

    if not ninja:
        print("SKIP: ninja not found; skipping C++ depfile Ninja rebuild verification")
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
        result = run_subprocess_captured([ninja, '-f', str(manifest)], cwd=cpp_root)
        if result.returncode != 0:
            raise AssertionError(f"Ninja failed on C++ depfile manifest: {result.stdout}\n{result.stderr}")
        result = run_subprocess_captured([ninja, '-f', str(manifest), '-t', 'deps', str(generated[0])], cwd=cpp_root)
        deps_out = result.stdout.replace("\\", "/").lower() if os.name == "nt" else result.stdout
        expected = (consumer, widget_header, detail_header)
        if result.returncode != 0 or any((p.as_posix().lower() if os.name == "nt" else p.as_posix()) not in deps_out for p in expected):
            raise AssertionError(f"Ninja -t deps missing imported C++ header deps:\n{result.stdout}\n{result.stderr}")
        timestamp = generated[0].stat().st_mtime_ns + 2_000_000_000
        os.utime(detail_header, ns=(timestamp, timestamp))
        result = run_subprocess_captured([ninja, '-f', str(manifest)], cwd=cpp_root)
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
    result = run_adhd_compiler(compiler, ['--input', str(standalone), '--output', str(standalone_out), '--include-dir', str(cpp_root)], cwd=root)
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
        REPO_ROOT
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

    multi_emit = run_adhd_compiler(compiler, ['--input', str(consumer), '--input', str(err_other), '--output', str(err_out), '--emit-cpp-externs', str(sentinel_ext)], cwd=root)
    if multi_emit.returncode == 0 or "single input file" not in multi_emit.stdout + multi_emit.stderr:
        raise AssertionError(f"--emit-cpp-externs with multiple inputs did not fail cleanly: {multi_emit.stdout}\n{multi_emit.stderr}")
    if sentinel_hdr.read_text(encoding="utf-8") != "hdr sentinel" or sentinel_cpp.read_text(encoding="utf-8") != "cpp sentinel" or sentinel_ext.read_text(encoding="utf-8") != "ext sentinel":
        raise AssertionError("--emit-cpp-externs error mutated sentinel files")

    missing_hdr = run_adhd_compiler(compiler, ['--input', str(err_other), '--output', str(err_out), '--cpp-header', 'nonexistent/missing.h'], cwd=root)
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
        '[gpu_kernel(1, 1, 1)]\n'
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
    result = run_subprocess_captured(command, cwd=root)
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

    dep_text = unescape_gcc_depfile_text(slang_depfile.read_text(encoding="utf-8")).lower()
    if ops_header.as_posix().lower() not in dep_text or detail_header.as_posix().lower() not in dep_text:
        raise AssertionError(f"depfile missing imported Slang headers:\n{dep_text}")

    standalone = slang_src / "standalone.adhd"
    standalone.write_text(
        '#include "emitted.slang.extern.adhd"\n'
        '[gpu_kernel(1, 1, 1)]\n'
        "void main(){\n"
        "    const f32 v = NativeCompute(1.0f, NativeMode::On);\n"
        "    if(v < 0.0f)\n"
        "        return;\n"
        "}\n",
        encoding="utf-8",
    )
    standalone_out = slang_root / "standalone_out"
    result = run_adhd_compiler(compiler, ['--input', str(standalone), '--output', str(standalone_out), '--include-dir', str(slang_root), '--slang-include-dir', str(slang_inc), '--slang-define', 'NWB_SLANG_CLI_ENABLED=1', '--slang-define', 'NWB_SLANG_CLI_SCALE=2'], cwd=root)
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
        "class DeferredLightingPipeline{\r\n"
        "    [numthreads(8, 8, 1), shader_opt(\"maximal\"), shader_define(\"FOO\", \"0\", \"1\")]\r\n"
        "    public void compute(){}\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    ps_file = shader_dir / "overlay_ps.adhd"
    ps_file.write_text(
        "[gpu_pipeline]\r\n"
        "class OverlayPipe{\r\n"
        "    public f32x4 fragment(){ return f32x4(1.0f); }\r\n"
        "}\r\n",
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
    res1 = run_subprocess_captured(cmd, cwd=root)
    if res1.returncode != 0:
        raise AssertionError(f"standalone --emit-shader-list failed: {res1.stdout}\n{res1.stderr}")
    list_lines = [line.strip() for line in list_out.read_text(encoding="utf-8").splitlines() if line.strip()]
    expected_list_lines = sorted([cs_file.resolve().as_posix(), ps_file.resolve().as_posix()])
    if list_lines != expected_list_lines:
        raise AssertionError(f"unexpected --emit-shader-list output: {list_lines!r} != {expected_list_lines!r}")
    dep_text = dep_out.read_text(encoding="utf-8")
    if "lighting_cs.adhd" not in dep_text or "overlay_ps.adhd" not in dep_text:
        raise AssertionError(f"shader_list depfile missing shader inputs:\n{dep_text}")

    macro = shader_dir / "threads.adhd"
    macro.write_text('#define ENTRY [numthreads(8), shader_define("BROKEN", "0", "1")]\n', encoding="utf-8")
    consumer = shader_dir / "macro.adhd"
    consumer.write_text(
        '#include "threads.adhd"\nclass MacroPipe{\n    ENTRY public void compute(){\n'
        '#if BROKEN\n        Vector<u32> host;\n#endif\n    }\n}\n',
        encoding="utf-8",
    )
    macro_list = gen_root / "macro.list"
    macro_flags = ["--input", consumer, "-I", shader_dir]
    run_adhd_compiler(compiler, [*macro_flags, "--emit-shader-list", macro_list], cwd=root, expect_ok=True)
    if macro_list.read_text(encoding="utf-8").strip() != consumer.resolve().as_posix():
        raise AssertionError("included stage macro was missing from shader discovery")
    for extra in ([], ["--no-emit-slang"]):
        result = run_adhd_compiler(compiler, [*macro_flags, "-o", gen_root, *extra], cwd=root)
        if result.returncode == 0 or "[variant BROKEN=1]" not in result.stdout + result.stderr:
            raise AssertionError("included stage macro bypassed variant validation")

    # Verify unchanged mtime preservation on repeated --emit-shader-list run
    old_ns = list_out.stat().st_mtime_ns - 5_000_000_000
    os.utime(list_out, ns=(old_ns, old_ns))
    recorded_mtime = list_out.stat().st_mtime_ns
    res2 = run_subprocess_captured(cmd, cwd=root)
    if res2.returncode != 0:
        raise AssertionError(f"repeated --emit-shader-list failed: {res2.stdout}\n{res2.stderr}")
    if list_out.stat().st_mtime_ns != recorded_mtime:
        raise AssertionError("identical --emit-shader-list output modified existing file mtime")

    # Verify retired --emit-shader-ids flag is rejected
    retired_res = run_adhd_compiler(compiler, ['--input', str(cs_file), '--emit-shader-ids', str(gen_root / 'retired.adhd'), '-I', str(src_root)], cwd=root)
    if retired_res.returncode == 0:
        raise AssertionError("retired --emit-shader-ids flag was unexpectedly accepted")

    # Verify mixed pure-CPU + [gpu_pipeline] + [gpu_kernel] inputs auto-filter cleanly via --emit-shader-list
    non_shader = src_root / "helper.adhd"
    non_shader.write_text("const u32 kHelper = 1u;\r\n", encoding="utf-8")
    mixed_list_out = gen_root / "impl" / "ecs_render" / "mixed_shaders.list"
    kernel_src = src_root / "simple_kernel.adhd"
    kernel_src.write_text("[gpu_kernel(1)]\r\nvoid SimpleKernel(mut GpuSpan<u32> dst){ dst[GpuIndex()] = 1u; }\r\n", encoding="utf-8")
    res_mixed = run_adhd_compiler(compiler, ['--input', str(non_shader), '--input', str(cs_file), '--input', str(kernel_src), '--emit-shader-list', str(mixed_list_out), '-I', str(src_root)], cwd=root)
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
    res_trans = run_adhd_compiler(compiler, ['--input', str(top_shader), '--emit-shader-list', str(trans_list_out), '--depfile', str(trans_dep_out), '-I', str(src_root)], cwd=root)
    if res_trans.returncode != 0:
        raise AssertionError(f"transitive --emit-shader-list failed: {res_trans.stdout}\n{res_trans.stderr}")
    trans_dep_text = trans_dep_out.read_text(encoding="utf-8")
    if "mid_inc.adhd" not in trans_dep_text or "leaf_inc.adhd" not in trans_dep_text:
        raise AssertionError(f"shader_list depfile missing transitive includes:\n{trans_dep_text}")

    no_slang_out = gen_root / "no_slang_out"
    no_slang_dep = gen_root / "no_slang_out" / "top_transitive_cs.d"
    res_no_slang = run_adhd_compiler(compiler, ['--input', str(top_shader), '--output', str(no_slang_out), '--depfile', str(no_slang_dep), '--no-emit-slang', '-I', str(src_root)], cwd=root)
    if res_no_slang.returncode != 0:
        raise AssertionError(f"--no-emit-slang compile failed: {res_no_slang.stdout}\n{res_no_slang.stderr}")
    if not (no_slang_out / "top_transitive_cs.adhd.h").is_file() or not (no_slang_out / "top_transitive_cs.adhd.cpp").is_file():
        raise AssertionError("--no-emit-slang missing expected .adhd.h/.adhd.cpp outputs")
    if (no_slang_out / "top_transitive_cs.adhd.slangi").exists():
        raise AssertionError("--no-emit-slang unexpectedly wrote .adhd.slangi")
    no_slang_dep_text = no_slang_dep.read_text(encoding="utf-8")
    if ".adhd.slangi" in no_slang_dep_text or "leaf_inc.adhd" not in no_slang_dep_text:
        raise AssertionError(f"unexpected --no-emit-slang depfile:\n{no_slang_dep_text}")

    bad_generated_inc = src_root / "bad_generated_inc_cs.adhd"
    bad_generated_inc.write_text(
        "#include_generated \"foo/generated/bar.adhd\"\r\n"
        "[gpu_kernel(1, 1, 1)]\r\n"
        "void main(){}\r\n",
        encoding="utf-8",
    )
    deferred_out = root / "bad_generated_inc_out"
    res_generated_inc = run_adhd_compiler(compiler, ['--input', str(bad_generated_inc), '--output', str(deferred_out), '-I', str(src_root)], cwd=root)
    if res_generated_inc.returncode == 0:
        raise AssertionError("standalone shader with retired #include_generated directive was unexpectedly accepted")

    bad_missing_inc = src_root / "bad_missing_inc_cs.adhd"
    bad_missing_inc.write_text(
        "#include \"does_not_exist.adhd\"\r\n"
        "[gpu_kernel(1, 1, 1)]\r\n"
        "void main(){}\r\n",
        encoding="utf-8",
    )
    res_bad_inc = run_adhd_compiler(compiler, ['--input', str(bad_missing_inc), '--output', str(deferred_out), '-I', str(src_root)], cwd=root)
    if res_bad_inc.returncode == 0:
        raise AssertionError("standalone shader with missing non-generated include was unexpectedly accepted")

    bad_regular_gen_inc = src_root / "bad_regular_gen_inc_cs.adhd"
    bad_regular_gen_inc.write_text(
        "#include \"foo/generated/missing.adhd\"\r\n"
        "[gpu_kernel(1, 1, 1)]\r\n"
        "void main(){}\r\n",
        encoding="utf-8",
    )
    res_bad_gen_inc = run_adhd_compiler(compiler, ['--input', str(bad_regular_gen_inc), '--output', str(deferred_out), '-I', str(src_root)], cwd=root)
    if res_bad_gen_inc.returncode == 0:
        raise AssertionError("regular #include referencing missing generated/ path was unexpectedly skipped")

    # Verify failure on prohibited shader cook attributes
    bad_shader = src_root / "bad_cook.adhd"
    for bad_text, expected_diag in (
        ("[shader(\"compute\"), numthreads(1, 1, 1)]\r\nvoid main(){}\r\n", "'[shader(...)]' is retired"),
        ("[gpu_kernel(1, 1, 1), shader_mesh_compute_shadow(true)]\r\nvoid main(){}\r\n", "'shader_mesh_compute_shadow' attribute is prohibited"),
        ("[gpu_kernel(1, 1, 1), shader_ray_query]\r\nvoid main(){}\r\n", "'shader_ray_query' attribute is prohibited"),
        ("[gpu_kernel(1, 1, 1), require(spvGroupNonUniform)]\r\nvoid main(){}\r\n", "'require' attribute is prohibited"),
        ("[gpu_kernel(1, 1, 1), shader_name(\"impl/bad/cs\")]\r\nvoid main(){}\r\n", "'[shader_name]' attribute is prohibited in adhd"),
    ):
        bad_shader.write_text(bad_text, encoding="utf-8")
        res_bad = run_adhd_compiler(compiler, ['--input', str(bad_shader), '--emit-shader-list', str(list_out), '-I', str(src_root)], cwd=root)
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
    auto_res = run_adhd_compiler(compiler, ['--input', str(auto_src), '--output', str(auto_out)], cwd=root)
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
        result = run_subprocess_captured(command, cwd=root)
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
    first = run_subprocess_captured(command, cwd=stable_dir)
    if first.returncode != 0:
        raise AssertionError(f"initial compile failed: {first.stdout}\n{first.stderr}")

    header = output / "stable.adhd.h"
    generated = output / "stable.adhd.cpp"
    old_ns = header.stat().st_mtime_ns - 5_000_000_000
    os.utime(header, ns=(old_ns, old_ns))
    os.utime(generated, ns=(old_ns, old_ns))
    recorded_hdr_mtime = header.stat().st_mtime_ns
    recorded_cpp_mtime = generated.stat().st_mtime_ns

    second = run_subprocess_captured(command, cwd=stable_dir)
    if second.returncode != 0:
        raise AssertionError(f"unchanged recompile failed: {second.stdout}\n{second.stderr}")
    if header.stat().st_mtime_ns != recorded_hdr_mtime or generated.stat().st_mtime_ns != recorded_cpp_mtime:
        raise AssertionError("identical compiler output modified existing file mtime")

    source.write_text("const u32 s_Stable = 2u;\n", encoding="utf-8")
    third = run_subprocess_captured(command, cwd=stable_dir)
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
        result = run_subprocess_captured(command, cwd=root)
        actual = (output / "cook_roles.adhd.cpp").read_text(encoding="utf-8") if result.returncode == 0 else result.stdout + result.stderr
        if (result.returncode == 0) != success or expected not in actual:
            raise AssertionError(f"unexpected asset role result: {actual}")

    asset = '[asset("sample")] class Sample{ public b8 loadBinary(in Span<u8> bytes); }\n'
    entry = 'class Entry{ public Name path = s_NameNone; }\n'
    subsystem = '[subsystem("group")] class Group{ public AssetRef<Sample> owner; }\n'
    source.write_text(asset + subsystem, encoding="utf-8")
    no_sub_cfg = run_adhd_compiler(compiler, ['--input', str(source), '--output', str(output)], cwd=root)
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
    cached = _CACHED_CLANG_ISA_FLAGS.get(clang_exe)
    if cached is not None:
        return list(cached)
    stem = pathlib.Path(clang_exe).stem.lower()
    if stem in ("cl", "clang-cl"):
        _CACHED_CLANG_ISA_FLAGS[clang_exe] = []
        return []
    res = subprocess.run([clang_exe, "-dumpmachine"], capture_output=True, text=True, errors="replace", timeout=10, check=False)
    triple = res.stdout.strip().lower() if res.returncode == 0 else platform.machine().lower()
    flags = ["-mavx2", "-mfma", "-mf16c", "-msse4.2"] if triple.startswith(("x86_64", "amd64", "i686", "i386")) else []
    _CACHED_CLANG_ISA_FLAGS[clang_exe] = flags
    return list(flags)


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


def require_slangc(compiler: pathlib.Path, context: str = "") -> pathlib.Path:
    slangc = find_slangc(compiler)
    if slangc is None:
        prefix = f"{context}: " if context else ""
        raise AssertionError(f"{prefix}slangc executable was not found in repository build tree or PATH")
    return slangc


def compile_slang_spirv(
    compiler: pathlib.Path,
    slangi_path: pathlib.Path,
    stage: str,
    entry: str,
    *,
    out_path: pathlib.Path | None = None,
    target: str = "spirv",
    profile: str | None = None,
    capability: str | None = "spirv_1_5",
    emit_directly: bool = False,
    extra_args: Sequence[str | pathlib.Path] = (),
    cwd: pathlib.Path | None = None,
    validate: bool = True,
    target_env: str = "vulkan1.2",
    label: str | None = None,
    extra_context: str = "",
) -> tuple[pathlib.Path, subprocess.CompletedProcess[str]]:
    slangc = require_slangc(compiler, label or entry)
    work_dir = cwd or slangi_path.parent
    dest = out_path or (work_dir / f"{entry}.spv")
    cmd: list[str | pathlib.Path] = [slangc, "-lang", "slang", slangi_path, "-target", target]
    if target in ("spirv", "spirv-asm"):
        for flag in ("-matrix-layout-row-major", "-fvk-use-scalar-layout"):
            if flag not in extra_args:
                cmd.append(flag)
    if emit_directly:
        cmd.extend(["-emit-spirv-directly", "-fvk-use-entrypoint-name"])
    if profile is not None:
        cmd.extend(["-profile", profile])
    elif capability is not None:
        cmd.extend(["-capability", capability])
    cmd.extend([*extra_args, "-stage", stage, "-entry", entry, "-o", dest])
    res = run_subprocess_captured(cmd, cwd=work_dir, timeout=30)
    if res.returncode != 0 or not dest.is_file() or dest.stat().st_size == 0:
        desc = label or f"{entry} ({stage})"
        suffix = f"\n{extra_context}" if extra_context else ""
        raise AssertionError(f"slangc {target} compilation of {desc} failed:\n{res.stdout}\n{res.stderr}{suffix}")
    if validate and target == "spirv":
        validate_spirv(dest, compiler=compiler, target_env=target_env, label=label or f"{entry} ({stage})", extra_context=extra_context)
    return dest, res


def make_mock_spec_guard_cpp() -> str:
    return (
        "struct MockSpecGuard final{\n"
        "    ::u32* popCounter = nullptr;\n"
        "    explicit MockSpecGuard(::u32* p = nullptr)noexcept : popCounter(p){}\n"
        "    MockSpecGuard(const MockSpecGuard&) = delete;\n"
        "    MockSpecGuard& operator=(const MockSpecGuard&) = delete;\n"
        "    MockSpecGuard(MockSpecGuard&& o)noexcept : popCounter(o.popCounter){ o.popCounter = nullptr; }\n"
        "    MockSpecGuard& operator=(MockSpecGuard&& o)noexcept{\n"
        "        if(this != &o){\n"
        "            if(popCounter) ++(*popCounter);\n"
        "            popCounter = o.popCounter;\n"
        "            o.popCounter = nullptr;\n"
        "        }\n"
        "        return *this;\n"
        "    }\n"
        "    ~MockSpecGuard(){ if(popCounter) ++(*popCounter); }\n"
        "};\n\n"
    )


def make_mock_wb_handles_cpp(prefix: str, *, include_bool: bool = True) -> str:
    parts = [
        "template<typename T>\n",
        f"struct {prefix}WbHandle final{{\n",
        "    ::GpuSpan<T> span{};\n",
        "    ::u32 entryIndex = 0u;\n",
        "    ::b8 reused = false;\n",
        "    ::b8 valid = false;\n",
        "    ::b8 uploadInitial = true;\n",
        "};\n\n",
    ]
    if include_bool:
        parts.extend([
            f"struct {prefix}BoolWbHandle final{{\n",
            "    ::GpuSpan<::u32> span{};\n",
            "    ::u32 entryIndex = 0u;\n",
            "    ::b8 reused = false;\n",
            "    ::b8 valid = false;\n",
            "    ::b8 uploadInitial = true;\n",
            "};\n\n",
        ])
    return "".join(parts)


def make_mock_resident_methods_cpp(forward_to: str = "") -> str:
    if forward_to:
        return (
            f"    template<typename T>\n"
            f"    ::GpuSpan<T> findResidentSpan(const ::Span<const T> s)const noexcept{{ return {forward_to}findResidentSpan<T>(s); }}\n"
            f"    template<typename T>\n"
            f"    ::GpuBuffer<T> findResidentBuffer(const ::Span<const T> s)const noexcept{{ return {forward_to}findResidentBuffer<T>(s); }}\n"
            f"    ::GpuRawBuffer findResidentRaw(const ::Span<const ::u8> s)const noexcept{{ return {forward_to}findResidentRaw(s); }}\n"
            f"    template<typename T>\n"
            f"    ::b8 hasPendingWriteBack(const ::Span<const T> s)const noexcept{{ return {forward_to}hasPendingWriteBack<T>(s); }}\n"
            f"    ::b8 hasPendingWriteBackRaw(const ::Span<const ::u8> s)const noexcept{{ return {forward_to}hasPendingWriteBackRaw(s); }}\n"
        )
    return (
        "    template<typename T>\n"
        "    ::GpuSpan<T> findResidentSpan(const ::Span<const T>)const noexcept{ return {}; }\n"
        "    template<typename T>\n"
        "    ::GpuBuffer<T> findResidentBuffer(const ::Span<const T>)const noexcept{ return {}; }\n"
        "    ::GpuRawBuffer findResidentRaw(const ::Span<const ::u8>)const noexcept{ return {}; }\n"
        "    template<typename T>\n"
        "    ::b8 hasPendingWriteBack(const ::Span<const T>)const noexcept{ return false; }\n"
        "    ::b8 hasPendingWriteBackRaw(const ::Span<const ::u8>)const noexcept{ return false; }\n"
    )


def make_mock_resident_methods_adhd() -> str:
    return (
        "    public GpuSpan<T> findResidentSpan<T>(in Span<T> s)const{ return GpuSpan<T>(0xffffffffu, 0u); }\r\n"
        "    public GpuBuffer<T> findResidentBuffer<T>(in Span<T> s)const{ return GpuBuffer<T>(0xffffffffu); }\r\n"
        "    public GpuRawBuffer findResidentRaw(in Span<u8> s)const{ return GpuRawBuffer(0xffffffffu); }\r\n"
        "    public b8 hasPendingWriteBack<T>(in Span<T> s)const{ return false; }\r\n"
        "    public b8 hasPendingWriteBackRaw(in Span<u8> s)const{ return false; }\r\n"
    )


def make_mock_resident_adhd() -> str:
    return (
        "    GpuSpan<T> findResidentSpan<T>(in Span<T> s)const;\r\n"
        "    GpuBuffer<T> findResidentBuffer<T>(in Span<T> s)const;\r\n"
        "    GpuRawBuffer findResidentRaw(in Span<u8> s)const;\r\n"
        "    b8 hasPendingWriteBack<T>(in Span<T> s)const;\r\n"
        "    b8 hasPendingWriteBackRaw(in Span<u8> s)const;\r\n"
    )


def make_mock_wb_handles_adhd(header: str, prefix: str, *, include_bool: bool = True) -> str:
    parts = [
        f'[cpp_header("{header}"), cpp_name("::{prefix}WbHandle")]\r\n',
        f"extern class {prefix}WbHandle<T>{{ GpuSpan<T> span; b8 valid; b8 uploadInitial; }}\r\n",
    ]
    if include_bool:
        parts.extend([
            f'[cpp_header("{header}"), cpp_name("::{prefix}BoolWbHandle")]\r\n',
            f"extern class {prefix}BoolWbHandle{{ GpuSpan<u32> span; b8 valid; b8 uploadInitial; }}\r\n",
        ])
    return "".join(parts)


def compile_and_run_cxx(
    sources: Sequence[str | pathlib.Path],
    gen_include_dir: pathlib.Path,
    exe_path: pathlib.Path | None = None,
    *,
    extra_flags: Sequence[str] = (),
    cwd: pathlib.Path = REPO_ROOT,
    run_cwd: pathlib.Path | None = None,
    build_timeout: int = 60,
    run_timeout: int = 15,
    label: str = "C++ harness",
) -> subprocess.CompletedProcess[str] | None:
    clang_exe = resolve_cxx_compiler()
    if clang_exe is None:
        return None
    cmd: list[str] = [
        clang_exe,
        *extra_flags,
        *clang_cpp_common_flags(clang_exe, REPO_ROOT, gen_include_dir),
        *[str(src) for src in sources],
    ]
    if exe_path is not None:
        cmd.extend(["-o", str(exe_path)])
    build_res = run_subprocess_captured(cmd, cwd=cwd, timeout=build_timeout)
    if build_res.returncode != 0:
        raise AssertionError(f"clang++ build of {label} failed:\n{build_res.stdout}\n{build_res.stderr}")
    if exe_path is None:
        return build_res
    run_res = run_subprocess_captured([exe_path], cwd=run_cwd or exe_path.parent, timeout=run_timeout)
    if run_res.returncode != 0:
        raise AssertionError(f"{label} runtime check failed ({run_res.returncode}):\n{run_res.stdout}\n{run_res.stderr}")
    return run_res


def run_simd_lane_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    out_dir = root / "simd_lanes"
    out_dir.mkdir()
    src = root / "lanes.adhd"

    def kernel(precision: str, row: str, suffix: str) -> str:
        vector = f"Vector{precision}"
        scalar = "f32" if precision == "Single" else "f64"
        return f"""[gpu_kernel(1)]
void Check{precision}(in {vector} a, in {vector} b, mut GpuSpan<{row}> outputs){{
    outputs[0u] = {row}(Dot(a.xy, b.xy), Dot(a.xyz, b.xyz), Dot(a, b), Dot(a.zx, b.zx));
    outputs[1u] = {row}(Length(a.xy), Length(a.xyz), Length(a), Length(a.zx));
    outputs[2u] = {row}(LengthSq(a.xy), LengthSq(a.xyz), LengthSq(a), LengthSq(a.zx));
    outputs[3u] = {row}(Normalize(a.xy));
    outputs[4u] = {row}(Normalize(a.xyz));
    outputs[5u] = {row}(Normalize(a));
    outputs[6u] = {row}(Cross(a.xyz, b.xyz));
    outputs[7u] = {row}(Cross(a.yzx, b.yzx));
    outputs[8u] = {row}(Cross({vector}(1.0{suffix}, 0.0{suffix}, 0.0{suffix}, 0.0{suffix}), {vector}(0.0{suffix}, 1.0{suffix}, 0.0{suffix}, 0.0{suffix})));
    outputs[9u] = {row}(Cross(a.xy, b.xy), Cross(a.zx, b.zx), Dot(a.xyz, Cross(a.xyz, b.xyz)), Dot(a.xy, b));
    const {vector} ray = {vector}(0.0{suffix}, -1.0{suffix}, 0.0{suffix}, a.w);
    const {vector} normal = {vector}(0.0{suffix}, 1.0{suffix}, 0.0{suffix}, b.w);
    outputs[10u] = {row}(Refract(ray.xyz, normal.xyz, 0.5{suffix}));
    outputs[11u] = {row}(Normalize((a - a).xy));
    outputs[12u] = {row}(cast<{scalar}>(IsFinite(a.xyz)), cast<{scalar}>(IsInf(a.xyz)), cast<{scalar}>(IsNaN((a - a).xyz)), cast<{scalar}>(IsInf(a)));
    outputs[13u] = {row}(Normalize(-a.xyz));
    outputs[14u] = {row}(Normalize(a.xy - b.xy));
    outputs[15u] = {row}(Cross(a.xy - b.xy, b.xy), Dot(-a.xyz, b), Length(a.xy - b.xy), LengthSq(-a.xyz));
}}

"""

    src.write_text(kernel("Single", "f32x4u", "f") + kernel("Double", "f64x4u", ""), encoding="utf-8")
    args = ["--input", src, "--output", out_dir, "--namespace", "NWB::SimdLanes", "-I", REPO_ROOT]
    run_adhd_compiler(compiler, args, cwd=root, expect_ok=True, context="SIMD lane selection")
    for entry in ("CheckSingle", "CheckDouble"):
        compile_slang_spirv(compiler, out_dir / "lanes.adhd.slangi", "compute", entry, emit_directly=True)

    driver = out_dir / "lanes_driver.cpp"
    driver.write_text(
        """#include "lanes.adhd.h"
#include <cassert>
#include <cmath>
#include <limits>

template<typename Row, typename Run, typename Vector>
void check(Run run, Vector a, Vector b, Vector infiniteW, double tolerance){
    Row rows[16]{};
    run(1u, a, b, ::Span<Row>(rows, 16u));
    const auto expect = [&](unsigned index, double x, double y, double z, double w){
        assert(std::fabs(rows[index].x - x) < tolerance);
        assert(std::fabs(rows[index].y - y) < tolerance);
        assert(std::fabs(rows[index].z - z) < tolerance);
        assert(std::fabs(rows[index].w - w) < tolerance);
    };
    expect(0, 2, 62, -190, 66);
    expect(1, 5, 13, 85, std::sqrt(153.0));
    expect(2, 25, 169, 7225, 153);
    expect(3, 3.0/5, 4.0/5, 0, 0);
    expect(4, 3.0/13, 4.0/13, 12.0/13, 0);
    expect(5, 3.0/85, 4.0/85, 12.0/85, 84.0/85);
    expect(6, 32, 9, -11, 0);
    expect(7, 9, -11, 32, 0);
    expect(8, 0, 0, 1, 0);
    expect(9, -11, 9, 0, 2);
    expect(10, 0, -1, 0, 0);
    expect(11, 0, 0, 0, 0);
    expect(12, 1, 0, 0, 0);
    expect(13, -3.0/13, -4.0/13, -12.0/13, 0);
    expect(14, 1.0/std::sqrt(26.0), 5.0/std::sqrt(26.0), 0, 0);
    expect(15, -11, -62, std::sqrt(26.0), 169);
    run(1u, infiniteW, b, ::Span<Row>(rows, 16u));
    assert(rows[0].y == 62 && std::isinf(rows[0].z));
    assert(rows[1].y == 13 && std::isinf(rows[1].z));
    expect(4, 3.0/13, 4.0/13, 12.0/13, 0);
    expect(6, 32, 9, -11, 0);
    expect(9, -11, 9, 0, 2);
    expect(10, 0, -1, 0, 0);
    expect(11, 0, 0, 0, 0);
    expect(12, 1, 0, 0, 1);
}
int main(){
    using namespace NWB::SimdLanes;
    check<::Float4U>(CheckSingleGpuKernel::RunCpu, ::VectorSet(3, 4, 12, 84), ::VectorSet(2, -1, 5, -3),
        ::VectorSet(3, 4, 12, std::numeric_limits<float>::infinity()), 1e-5);
    check<::Double4U>(CheckDoubleGpuKernel::RunCpu, ::VectorDoubleSet(3, 4, 12, 84), ::VectorDoubleSet(2, -1, 5, -3),
        ::VectorDoubleSet(3, 4, 12, std::numeric_limits<double>::infinity()), 1e-12);
}
""",
        encoding="utf-8",
    )
    compile_and_run_cxx([driver, out_dir / "lanes.adhd.cpp"], out_dir, out_dir / "lanes_driver", label="SIMD lane selection")

    for invalid, expected in (
        ("f32 Bad(in f32 a){ return Dot(a, a); }", "requires a vector register"),
        ("f32 Bad(in f32 a){ return Length(a); }", "requires a vector register"),
        ("VectorSingle Bad(in VectorSingle a, in VectorDouble b){ return Cross(a.xyz, b.xyz); }", "requires matching vector precisions"),
    ):
        src.write_text(invalid + "\n", encoding="utf-8")
        rejected = run_adhd_compiler(compiler, args, cwd=root, expect_ok=False, context=invalid)
        if expected not in rejected.stdout + rejected.stderr:
            raise AssertionError(f"missing diagnostic for {invalid}\n{rejected.stdout}\n{rejected.stderr}")

    for dim in (2, 3, 4):
        for vector, prefix in (("VectorSingle", "Vector"), ("VectorDouble", "VectorDouble")):
            operations = ["Dot", "Length", "LengthSq", "Normalize", "Cross"]
            if dim == 3:
                operations.append("IsFinite")
            if dim >= 3:
                operations.extend(("IsInfinite", "IsNaN"))
            if dim == 3 or vector == "VectorSingle":
                operations.append("Refract")
            for op in operations:
                name = f"{prefix}{dim}{op}"
                result = "b8" if op.startswith("Is") else vector
                params = "a, a" if op in ("Dot", "Cross") else "a"
                if op == "Refract":
                    params = "a, a, 0.5f" if vector == "VectorSingle" else "a, a, 0.5"
                src.write_text(
                    f"#include <global/simd/vector{dim}.adhd>\n"
                    f"{result} Bad(in {vector} a){{ return {name}({params}); }}\n",
                    encoding="utf-8",
                )
                rejected = run_adhd_compiler(compiler, args, cwd=root, expect_ok=False, context=name)
                diagnostic = rejected.stdout + rejected.stderr
                replacement = "IsInf" if op == "IsInfinite" else op
                if name not in diagnostic or f"{replacement}(" not in diagnostic:
                    raise AssertionError(f"missing diagnostic for {name}\n{rejected.stdout}\n{rejected.stderr}")


def run_slang_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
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
        "    public void bindKernel(in Name shaderAssetId, in StringView variantName, in u32 requiredWaveSize){\n"
        "    }\n"
        "    public b8 lastBindSucceeded()const{ return true; }\n"
        "    public b8 hasCommandRecordingFailed()const{ return false; }\n"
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
    rejected_target_res = run_subprocess_captured(rejected_target_cmd, cwd=root)
    if rejected_target_res.returncode == 0:
        raise AssertionError("removed '--target' option unexpectedly succeeded")

    ns_map = root / "slang_namespaces.txt"
    ns_map.write_text(
        f"{common_adhd.resolve()}\tNWB::ShaderShared\n"
        f"{kernel_adhd.resolve()}\tNWB::ShaderShared\n",
        encoding="utf-8",
    )

    pure_cpu_dep = root / "pure_cpu.d"
    pure_cpu_res = run_adhd_compiler(compiler, ['--input', str(common_adhd), '--output', str(slang_out), '--include-dir', str(slang_src), '--namespace', 'NWB::ShaderShared', '--namespace-map', str(ns_map), '--depfile', str(pure_cpu_dep)], cwd=root)
    if pure_cpu_res.returncode != 0:
        raise AssertionError(f"pure CPU compile of shared_types.adhd failed:\n{pure_cpu_res.stdout}\n{pure_cpu_res.stderr}")
    if not (slang_out / "shared_types.adhd.h").is_file() or not (slang_out / "shared_types.adhd.cpp").is_file():
        raise AssertionError("shared_types.adhd missing C++ outputs")
    if (slang_out / "shared_types.adhd.slangi").exists():
        raise AssertionError("pure CPU shared_types.adhd unexpectedly emitted .adhd.slangi")
    if ".adhd.slangi" in pure_cpu_dep.read_text(encoding="utf-8"):
        raise AssertionError("pure CPU depfile unexpectedly tracked .adhd.slangi")

    mixed_dep = root / "mixed_gpu.d"
    mixed_res = run_adhd_compiler(compiler, ['--input', str(kernel_adhd), '--output', str(slang_out), '--include-dir', str(slang_src), '--namespace', 'NWB::ShaderShared', '--namespace-map', str(ns_map), '--depfile', str(mixed_dep)], cwd=root)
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

    slangc = require_slangc(compiler)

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
        compile_slang_spirv(compiler, kernel_slangi, stage_name, entry_name, out_path=spv_out, cwd=slang_out, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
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
            "    void bindKernel(const ::Name&, ::AStringView, const ::u32){\n"
            "    }\n"
            "    ::b8 lastBindSucceeded()const{ return true; }\n"
            "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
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
            "    NWB::ShaderShared::SimpleShader::BindPushConstants(cap, ::MatrixIdentity(), ::VectorSet(1.0f, 2.0f, 3.0f, 4.0f));\n"
            "    assert(cap.pushCount == 2u);\n"
            "    assert(cap.pipeParams.tint.x == 1.0f && cap.pipeParams.tint.w == 4.0f);\n"
            "    NWB::ShaderShared::MockCmdList mockCmd;\n"
            "    NWB::ShaderShared::LaunchSimulation(mockCmd, bodies, ::VectorSet(0.0f, -9.8f, 0.0f, 0.0f), 0.5f);\n"
            "    assert(mockCmd.pushCalls == 2u && mockCmd.dispatchCalls == 2u && mockCmd.lastGroupX == 3u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, slang_out / 'shared_types.adhd.cpp', slang_out / 'shared_kernel.adhd.cpp'], slang_out, driver_exe, run_cwd=slang_out, label='C++ harness')

    shader_cases = (
        (
            "compute_stage.adhd",
            "class PushData{ public f16 scale = 0.0h; public u32 count = 0u; }\n"
            "[groupshared] Array<u32, 8> s_Cache;\n"
            "[gpu_kernel(8, 1, 1)]\n"
            "void ComputeMain(in PushData g_Push, mut GpuSpan<u32> g_Out){\n"
            "    const u32x3u tid = GpuIndex3();\n"
            "    const u32 gidx = GpuGroupIndex();\n"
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
            "class VsIn{ public f32x3u pos; public f32x2u uv; }\n"
            "class VsOut{ [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f); public f32x2u uv; }\n"
            "class GraphicsStagesPipe{\n"
            "    public VsOut vertex(in VsIn input){\n"
            "        VsOut vout;\n"
            "        vout.svPos = f32x4(input.pos.x, input.pos.y, input.pos.z, 1.0f);\n"
            "        vout.uv = input.uv;\n"
            "        return vout;\n"
            "    }\n"
            "    [earlydepthstencil]\n"
            "    public f32x4 fragment(in VsOut fin, in PushData g_Push, in Array<GpuTexture2D<f32x4>, 4> g_Textures, in GpuSampler g_Sampler){\n"
            "        const f32x4 color = g_Textures[NonUniformResourceIndex(g_Push.texIdx)].sample(g_Sampler, fin.uv);\n"
            "        [branch]\n"
            "        if(color.a < g_Push.alphaCutoff){\n"
            "            discard;\n"
            "        }\n"
            "        return color;\n"
            "    }\n"
            "}\n",
            (("vertex", "GraphicsStagesPipe_vertex", []), ("fragment", "GraphicsStagesPipe_fragment", [])),
        ),
        (
            "mesh_stage.adhd",
            "class MeshPayload{ public u32 baseVertex = 0u; }\n"
            "class MeshVertex{ [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f); public f16x4 color = f16x4(0.0h); }\n"
            "class MeshStagePipe{\n"
            "    [numthreads(1, 1, 1)]\n"
            "    public void mesh(out OutputVertices<MeshVertex, 3> verts, out OutputIndices<u32x3u, 1> tris, in MeshPayload p){\n"
            "        SetMeshOutputCounts(3u, 1u);\n"
            "        MeshVertex v;\n"
            "        v.svPos = f32x4(0.0f, 0.0f, 0.0f, 1.0f);\n"
            "        v.color = f16x4(1.0h, 0.5h, 0.25h, 1.0h);\n"
            "        [loop]\n"
            "        for(u32 i = 0u; i < 3u; ++i){\n"
            "            verts[i] = v;\n"
            "        }\n"
            "        tris[0] = u32x3u(p.baseVertex, p.baseVertex + 1u, p.baseVertex + 2u);\n"
            "    }\n"
            "}\n",
            (("mesh", "MeshStagePipe_mesh", ["-capability", "spirv_1_5"]),),
        ),
        (
            "rayquery_stage.adhd",
            "[gpu_kernel(1, 1, 1)]\n"
            "void RayQueryMain(in GpuAccelStruct g_Tlas, mut GpuRWRawBuffer g_Out){\n"
            "    const u32x3u tid = GpuIndex3();\n"
            "    RayDesc ray;\n"
            "    ray.Origin = f32x3u(0.0f, 0.0f, 0.0f);\n"
            "    ray.TMin = 0.001f;\n"
            "    ray.Direction = f32x3u(0.0f, 0.0f, 1.0f);\n"
            "    ray.TMax = 100.0f;\n"
            "    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;\n"
            "    q.TraceRayInline(g_Tlas.get(), RAY_FLAG_NONE, 255u, ray);\n"
            "    while(q.Proceed()){\n"
            "    }\n"
            "    if(q.CommittedStatus() == COMMITTED_TRIANGLE_HIT){\n"
            "        g_Out.storeU32(tid.x * 4u, 1u);\n"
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

        compile_res = run_adhd_compiler(compiler, ['--input', str(adhd_file), '--output', str(stage_out), '--namespace', 'NWB::ShaderStage'], cwd=root)
        if compile_res.returncode != 0:
            raise AssertionError(f"unified compile failed for {filename}:\n{compile_res.stdout}\n{compile_res.stderr}")

        emitted_slang = stage_out / f"{adhd_file.stem}.adhd.slangi"
        if not emitted_slang.is_file():
            raise AssertionError(f"missing emitted slang file for {filename}")

        for stage_name, entry_name, extra_args in invocations:
            spv_stage = stage_out / f"{adhd_file.stem}_{entry_name}.spv"
            has_explicit_cap = "-capability" in extra_args
            compile_slang_spirv(
                compiler,
                emitted_slang,
                stage_name,
                entry_name,
                out_path=spv_stage,
                profile=None,
                capability=None if has_explicit_cap else "spirv_1_5",
                extra_args=["-I", str(stage_out), *extra_args],
                cwd=stage_out,
                validate=False,
                label=f"{filename} ({stage_name}:{entry_name})",
                extra_context=f"Emitted Slang:\n{emitted_slang.read_text(encoding='utf-8')}",
            )

    shared_simd_src = slang_src / "shared_math_simd.adhd"
    shared_simd_src.write_text(
        "class SharedMaterial{\r\n"
        "    public f32x4u tint = f32x4u(1.0f, 0.5f, 0.25f, 1.0f);\r\n"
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
    shared_simd_res = run_adhd_compiler(compiler, ['--input', str(shared_simd_src), '--output', str(shared_simd_out), '--namespace', 'NWB::ShaderSharedMath'], cwd=root)
    if shared_simd_res.returncode != 0:
        raise AssertionError(f"unified compile failed for shared_math_simd.adhd:\n{shared_simd_res.stdout}\n{shared_simd_res.stderr}")

    shared_slang = shared_simd_out / "shared_math_simd.adhd.slangi"
    shared_cpp = shared_simd_out / "shared_math_simd.adhd.cpp"
    shared_spv = shared_simd_out / "shared_math_simd.spv"
    compile_slang_spirv(compiler, shared_slang, 'compute', 'RunSharedSimdKernel', out_path=shared_spv, cwd=shared_simd_out, validate=False)

    if clang_exe is not None:
        compile_and_run_cxx([shared_cpp], shared_simd_out, extra_flags=('-fsyntax-only',), label='generated shared_math_simd.adhd.cpp failed')

    phase1_shader = slang_src / "phase1_shader_features.adhd"
    phase1_shader.write_text(
        "class PushLayout{\r\n"
        "    public f32x4x4 model = f32x4x4(0.0f);\r\n"
        "    public f32 gain = 1.0f;\r\n"
        "    public u32x3u pad = u32x3u(0u);\r\n"
        "}\r\n"
        "class Phase1VsOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "    public u32 flatId = 0u;\r\n"
        "    [noperspective] public f32x2u linUv = f32x2u(0.0f);\r\n"
        "    [sample] public f32 sampleWeight = 1.0f;\r\n"
        "    [centroid] public f32x2u centroidUv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "VectorSingle TransformWithRowMajor(in MatrixSingle mat, in VectorSingle v){\r\n"
        "    return Mul(mat, v);\r\n"
        "}\r\n"
        "[gpu_kernel(4, 1, 1)]\r\n"
        "void main(in PushLayout g_Push, in GpuBuffer<f32x4> g_In, [globallycoherent] mut GpuSpan<u32> g_Out, in GpuAccelStruct g_Tlas){\r\n"
        "    const u32x3u tid = GpuIndex3();\r\n"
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
        "    q.TraceRayInline(g_Tlas.get(), RAY_FLAG_NONE, 255u, ray);\r\n"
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
        "[gpu_pipeline]\r\n"
        "class Phase1Pipe{\r\n"
        "    public Phase1VsOut vertex(){\r\n"
        "        Phase1VsOut o;\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "}\r\n\r\n",
        encoding="utf-8",
    )
    phase1_res = run_adhd_compiler(compiler, ['--input', str(phase1_shader), '--output', str(stage_out), '--namespace', 'NWB::Phase1Shader'], cwd=root)
    if phase1_res.returncode != 0:
        raise AssertionError(f"unified compile failed for phase1_shader_features.adhd:\n{phase1_res.stdout}\n{phase1_res.stderr}")
    phase1_slangi = stage_out / "phase1_shader_features.adhd.slangi"
    for p1_stage, p1_entry, p1_cap in (
        ("compute", "main", "spirv_1_5+spvRayQueryKHR"),
        ("vertex", "Phase1Pipe_vertex", "spirv_1_5"),
    ):
        phase1_spv = stage_out / f"phase1_shader_features_{p1_entry}.spv"
        compile_slang_spirv(compiler, phase1_slangi, p1_stage, p1_entry, out_path=phase1_spv, capability=p1_cap, extra_args=['-I', str(stage_out)], cwd=stage_out, validate=False)

    phase1_cook_shader = slang_src / "phase1_cook_foundation.adhd"
    phase1_cook_shader.write_text(
        "const u32 s_GroupSize = 32u;\r\n"
        "[gpu_kernel(s_GroupSize, 1, 1)]\r\n"
        "void CookFoundationMain(in GpuRawBuffer g_Ro, mut GpuRWRawBuffer g_AliasRw, out GpuRWRawBuffer g_Out){\r\n"
        "    const u32x3u tid = GpuIndex3();\r\n"
        "    const f32x4u rawF = AsFloat(g_Ro.loadU32x4(tid.x * 16u));\r\n"
        "    const u32x4u rawU = AsUInt(rawF);\r\n"
        "    const i32x4u rawI = AsInt(rawF);\r\n"
        "    const f32 sum = WaveActiveSum(rawF.x + cast<f32>(rawU.y) + cast<f32>(rawI.z));\r\n"
        "    if(WaveIsFirstLane()){\r\n"
        "        g_Out.storeU32(tid.x * 4u, AsUInt(sum));\r\n"
        "        g_AliasRw.storeU32(0u, rawU.x);\r\n"
        "    }\r\n"
        "}\r\n\r\n",
        encoding="utf-8",
    )
    phase1_cook_res = run_adhd_compiler(compiler, ['--input', str(phase1_cook_shader), '--output', str(stage_out), '--namespace', 'NWB::Phase1Cook'], cwd=root)
    if phase1_cook_res.returncode != 0:
        raise AssertionError(f"unified compile failed for phase1_cook_foundation.adhd:\n{phase1_cook_res.stdout}\n{phase1_cook_res.stderr}")
    phase1_cook_slangi = stage_out / "phase1_cook_foundation.adhd.slangi"
    phase1_cook_spv = stage_out / "phase1_cook_foundation_CookFoundationMain.spv"
    compile_slang_spirv(compiler, phase1_cook_slangi, 'compute', 'CookFoundationMain', out_path=phase1_cook_spv, emit_directly=True, profile='spirv_1_5', extra_args=['-warnings-as-errors', 'all'], cwd=stage_out, validate=False)

    bad_cases = (
        ("bad_storage_add.adhd", "f32 Bad(in f32x4 a){ const f32x4 b = a + a; return b.x; }\r\n\r\n"),
        ("bad_unaligned_add.adhd", "f32 Bad(in f32x3u a){ const f32x3u b = a + a; return b.x; }\r\n\r\n"),
        ("bad_storage_norm.adhd", "f32 Bad(in f32x3u a){ return Normalize(a).x; }\r\n\r\n"),
        ("bad_storage_swiz.adhd", "f32 Bad(in f32x4 a){ const f32x2u s = a.xy; return s.x; }\r\n\r\n"),
        ("bad_half_storage.adhd", "[gpu_kernel] void Bad(mut GpuSpan<f16x4> s){ const f16x4 b = s[0] + s[0]; }\r\n\r\n"),
        ("bad_gpu_vec.adhd", "[gpu_kernel] void BadGpu(){ Vector<u32> v; v.push_back(1u); }\r\n\r\n"),
        ("bad_old_pixel.adhd", "[shader(\"pixel\")] f32x4 OldPixel(){ return f32x4(1.0f); }\r\n\r\n"),
        ("bad_old_shader.adhd", "[shader(\"compute\"), numthreads(1, 1, 1)] void OldCompute(){}\r\n\r\n"),
        ("bad_old_vk_binding.adhd", "[vk_binding(0, 0)] RWStructuredBuffer<u32> g_Bad;\r\n\r\n"),
        ("bad_old_push_constant.adhd", "class BadPc{ public u32 x = 0u; }\r\n[push_constant] ConstantBuffer<BadPc> g_BadPc;\r\n\r\n"),
        ("bad_old_unbounded.adhd", "UnboundedArray<Texture2D<f32x4>> g_BadTex;\r\n\r\n"),
        ("bad_old_f16x3u.adhd", "[gpu_kernel(1, 1, 1)] void OldVec(){ const f16x3u v = f16x3u(1.0h); }\r\n\r\n"),
    )
    for bad_name, bad_code in bad_cases:
        bad_path = slang_src / bad_name
        bad_path.write_text(bad_code, encoding="utf-8")
        bad_res = run_adhd_compiler(compiler, ['--input', str(bad_path), '--output', str(stage_out), '--namespace', 'NWB::BadUnified'], cwd=root)
        if bad_res.returncode == 0:
            raise AssertionError(f"invalid module {bad_name} unexpectedly succeeded")


def run_seamless_gpu_end_to_end_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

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
        "[gpu_kernel(8, 8), shader_opt(\"maximal\"), shader_define(\"QUALITY\", \"low\", \"high\")]\r\n"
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
        "[shader_opt(\"maximal\"), shader_define(\"PASS\", \"opaque\", \"alpha\")]\r\n"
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
        "[shader_define(\"MODE\", \"0\", \"1\"), shader_define(\"QUALITY\", \"low\", \"high\")]\r\n"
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

    compile_res = run_adhd_compiler(compiler, ['--input', str(unified_adhd), '-o', str(out_dir), '-I', str(src_root), '--cpp-include-dir', str(out_dir), '--cpp-include-dir', str(REPO_ROOT)], cwd=work)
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
        compile_slang_spirv(compiler, slangi_path, stage, entry, out_path=spv_out, cwd=out_dir, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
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
            "    void bindKernel(const ::Name id, ::AStringView variant, const ::u32){ boundShaderId = id; boundVariant = std::string(variant); }\n"
            "    void bindGraphicsPipeline(const ::Name vsId, const ::Name fsId, ::AStringView variant, const ::u64){\n"
            "        boundVertexShaderId = vsId;\n"
            "        boundFragmentShaderId = fsId;\n"
            "        boundVariant = std::string(variant);\n"
            "    }\n"
            "    template<typename PipelineT>\n"
            "    void bindDeclaredGraphicsPipeline(const ::AStringView variant){\n"
            "        bindGraphicsPipeline(PipelineT::s_VertexShaderAssetId, PipelineT::s_FragmentShaderAssetId, variant, PipelineT::s_StateKey);\n"
            "    }\n"
            "    ::b8 lastBindSucceeded()const{ return true; }\n"
            "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
            "    template<usize N>\n"
            "    void declareKernelResources(const ::GpuResourceBindings<N>& b){\n"
            "        resources.assign(b.begin(), b.end());\n"
            "    }\n"
            "    template<usize N, typename I>\n"
            "    I declareKernelResourcesWithIndirect(const ::GpuResourceBindings<N>& b, const I& ib){\n"
            "        resources.assign(b.begin(), b.end());\n"
            "        return ib;\n"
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
            "    void dispatchIndirect(const ::GpuRawBuffer& buf, u32 offset){ indirectCalled = true; indirectBuf = buf.slot; indirectOffset = offset; }\n"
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
            "    assert(NWB::Impl::Demo::DrawPipe::s_VertexShaderAssetId == ::Name(\"impl/demo/seamless_fx/DrawPipe_vertex\"));\n"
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
            "    assert(ctxNext.boundShaderId == ::Name(\"impl/demo/seamless_fx/NextGenCs\"));\n"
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
            "        ctxNext, ::GpuRawBuffer(777u), 64u, mat, ::GpuRawBuffer(15u), ::GpuAccelStruct(16u), ::Float3U(0.0f, 0.0f, 0.0f)\n"
            "    );\n"
            "    assert(ctxNext.indirectCalled && ctxNext.indirectBuf == 777u && ctxNext.indirectOffset == 64u);\n\n"
            "    NWB::Impl::Demo::DrawPipe::Draw(ctxNext, NWB::Impl::Demo::DrawPipe::Pass::Alpha, 3u, 1u, 0u, 0u, 1.0f, 2.0f);\n"
            "    NWB::Impl::Demo::DrawPipe::DrawIndexed(ctxNext, 6u, 1u, 0u, 0, 0u, 1.0f, 2.0f);\n"
            "    assert(ctxNext.boundVertexShaderId == ::Name(\"impl/demo/seamless_fx/DrawPipe_vertex\"));\n"
            "    assert(ctxNext.boundFragmentShaderId == ::Name(\"impl/demo/seamless_fx/DrawPipe_fragment\"));\n"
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
        compile_and_run_cxx([driver_cpp, out_dir / 'seamless_fx.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')


def run_seamless_wave4_end_to_end_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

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
        "    [semantic(\"TEXCOORD0\")] public f32x2u uv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "class Wave4PrimOut{\r\n"
        "    [semantic(\"SV_PrimitiveID\")] public u32 primId = 0u;\r\n"
        "}\r\n"
        "[gpu_kernel(s_TileX, s_TileY), shader_define(\"PASS\", \"fast\", \"hq\")]\r\n"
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
        "[shader_define(\"MODE\", \"opaque\", \"wire\")]\r\n"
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
        "[shader_define(\"LOD\", \"l0\", \"l1\")]\r\n"
        "class Wave4MeshPipe{\r\n"
        "    [numthreads(1, 1, 1)]\r\n"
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
        "class Wave4CompPipe{\r\n"
        "    [numthreads(8, 1, 1)]\r\n"
        "    public void compute(mut GpuSpan<u32> outVals){\r\n"
        "        const u32x3u tid = GpuIndex3();\r\n"
        "        const u32 gidx = GpuGroupIndex();\r\n"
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

    compile_res = run_adhd_compiler(compiler, ['--input', str(unified_adhd), '--output', str(out_dir), '--namespace', 'NWB::Impl::Wave4', '--include-dir', str(src_root), '--cpp-include-dir', str(out_dir)], cwd=work)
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
        compile_slang_spirv(compiler, slangi_path, stage, entry, out_path=spv_out, cwd=out_dir, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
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
            "    bool isInstanced = true;\n"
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
            "    void bindKernel(const ::Name id, ::AStringView v, const ::u32){ csId = id; variant = std::string(v); }\n"
            "    void bindGraphicsPipeline(const ::Name vs, const ::Name fs, ::AStringView v, const ::u64){ vsId = vs; fsId = fs; variant = std::string(v); }\n"
            "    void bindMeshletPipeline(const ::Name a, const ::Name ms, const ::Name fs, ::AStringView v, const ::u64){ asId = a; msId = ms; fsId = fs; variant = std::string(v); }\n"
            "    template<typename P>\n"
            "    void bindDeclaredGraphicsPipeline(const ::AStringView v){\n"
            "        bindGraphicsPipeline(P::s_VertexShaderAssetId, P::s_FragmentShaderAssetId, v, P::s_StateKey);\n"
            "    }\n"
            "    template<typename P>\n"
            "    void bindDeclaredMeshletPipeline(const ::AStringView v){\n"
            "        ::Name a;\n"
            "        if constexpr (P::s_HasAmplificationStage) a = P::s_AmplificationShaderAssetId;\n"
            "        ::Name f;\n"
            "        if constexpr (P::s_HasFragmentStage) f = P::s_FragmentShaderAssetId;\n"
            "        bindMeshletPipeline(a, P::s_MeshShaderAssetId, f, v, P::s_StateKey);\n"
            "    }\n"
            "    ::b8 lastBindSucceeded()const{ return true; }\n"
            "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
            "    template<usize N>\n"
            "    void declareKernelResources(const ::GpuResourceBindings<N>& b){ resources.assign(b.begin(), b.end()); }\n"
            "    template<usize N, typename I>\n"
            "    I declareKernelResourcesWithIndirect(const ::GpuResourceBindings<N>& b, const I& ib){ resources.assign(b.begin(), b.end()); return ib; }\n"
            "    template<typename P>\n"
            "    void setPushConstants(const P&){}\n"
            "    void dispatch(u32 x, u32 y, u32 z){ gx = x; gy = y; gz = z; }\n"
            "    void dispatchIndirect(const ::GpuRawBuffer& b, u32 o){ indirectBuf = b.slot; indirectOff = o; }\n"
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
            "        ::GpuRawBuffer(88u), 12u, tex, smp, rwArr, rawIn, rawOut\n"
            "    );\n"
            "    assert(cmd.variant == \"PASS=fast\" && cmd.indirectBuf == 88u && cmd.indirectOff == 12u);\n\n"
            "    // 2. Verify typed pipeline Draw, DrawIndexed, DispatchMesh + vertex attribute metadata\n"
            "    NWB::Impl::Wave4::Wave4GfxPipe::Draw(cmd, NWB::Impl::Wave4::Wave4GfxPipe::Mode::Wire, 3u, 1u, 0u, 0u, 1.0f, tex, smp, 0.5f);\n"
            "    NWB::Impl::Wave4::Wave4GfxPipe::DrawIndexed(cmd, NWB::Impl::Wave4::Wave4GfxPipe::Mode::Opaque, 6u, 1u, 0u, 0, 0u, 1.0f, tex, smp, 0.5f);\n"
            "    assert(cmd.vsId == ::Name(\"impl/wave4/wave4_fx/Wave4GfxPipe_vertex\") && cmd.fsId == ::Name(\"impl/wave4/wave4_fx/Wave4GfxPipe_fragment\"));\n"
            "    assert(cmd.drawCount == 1u && cmd.indexedCount == 1u);\n"
            "    NWB::Impl::Wave4::Wave4MeshPipe::DispatchMesh(cmd, NWB::Impl::Wave4::Wave4MeshPipe::Lod::L1, 3u, 2u, 1u, 1.0f);\n"
            "    assert(cmd.msId == ::Name(\"impl/wave4/wave4_fx/Wave4MeshPipe_mesh\") && cmd.meshCount == 1u && cmd.variant == \"LOD=l1\");\n"
            "    static_assert(NWB::Impl::Wave4::Wave4GfxPipe::s_VertexAttributeCount == 3u);\n"
            "    static_assert(NWB::Impl::Wave4::Wave4GfxPipe::s_VertexStride == 36u);\n"
            "    const auto attrs = NWB::Impl::Wave4::Wave4GfxPipe::BuildVertexAttributes<MockVertAttr, MockFmt::Enum>(2u);\n"
            "    assert(attrs[0].fmt == MockFmt::RGB32_FLOAT && attrs[0].offset == 0u && attrs[0].stride == 36u && attrs[0].bufIdx == 2u && !attrs[0].isInstanced);\n"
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
        compile_and_run_cxx([driver_cpp, out_dir / 'wave4_fx.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')


def run_seamless_wave5_end_to_end_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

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
        "u32 Wave5SlotVal(){ return OffsetSlot(1u); }\r\n",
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
        "[gpu_pipeline]\r\n"
        "class Wave5DepthPipe{\r\n"
        "    public Wave5VertOut vertex(in Wave5VertIn v, in MatrixSingle mvp){\r\n"
        "        Wave5VertOut o;\r\n"
        "        o.svPos = f32x4(Mul(VectorSingle(v.pos, cast<f32>(Wave5SlotVal())), mvp));\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "}\r\n"
        "class Wave5AmpMeshPipe{\r\n"
        "    [numthreads(1, 1, 1)]\r\n"
        "    public void amplification(in f32 scale){\r\n"
        "        Wave5AmpPayload payload;\r\n"
        "        payload.scaleBits = cast<u32>(scale);\r\n"
        "        DispatchMesh(1u, 1u, 1u, payload);\r\n"
        "    }\r\n"
        "    [numthreads(1, 1, 1)]\r\n"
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
        comp_res = run_adhd_compiler(compiler, ['--input', str(inp), '--output', str(rel_out), '--namespace', ns, '--namespace-map', str(ns_map), '--include-dir', str(src_root), '--cpp-include-dir', str(out_dir)], cwd=work)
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
        compile_slang_spirv(compiler, pipe_slangi, stage, entry, out_path=spv_out, emit_directly=True, profile='spirv_1_5', cwd=out_dir, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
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
            "    void bindKernel(const ::Name, ::AStringView, const ::u32){}\n"
            "    void bindGraphicsPipeline(const ::Name vs, const ::Name fs, ::AStringView, const ::u64){ vsId = vs; fsId = fs; }\n"
            "    void bindMeshletPipeline(const ::Name a, const ::Name ms, const ::Name fs, ::AStringView, const ::u64){ asId = a; msId = ms; fsId = fs; }\n"
            "    template<typename P>\n"
            "    void bindDeclaredGraphicsPipeline(const ::AStringView v){\n"
            "        ::Name f;\n"
            "        if constexpr (P::s_HasFragmentStage) f = P::s_FragmentShaderAssetId;\n"
            "        bindGraphicsPipeline(P::s_VertexShaderAssetId, f, v, P::s_StateKey);\n"
            "    }\n"
            "    template<typename P>\n"
            "    void bindDeclaredMeshletPipeline(const ::AStringView v){\n"
            "        ::Name a;\n"
            "        if constexpr (P::s_HasAmplificationStage) a = P::s_AmplificationShaderAssetId;\n"
            "        ::Name f;\n"
            "        if constexpr (P::s_HasFragmentStage) f = P::s_FragmentShaderAssetId;\n"
            "        bindMeshletPipeline(a, P::s_MeshShaderAssetId, f, v, P::s_StateKey);\n"
            "    }\n"
            "    ::b8 lastBindSucceeded()const{ return true; }\n"
            "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
            "    template<usize N>\n"
            "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
            "    template<usize N, typename I>\n"
            "    I declareKernelResourcesWithIndirect(const ::GpuResourceBindings<N>&, const I& ib){ return ib; }\n"
            "    template<typename P>\n"
            "    void setPushConstants(const P&){}\n"
            "    void drawIndirect(const ::GpuRawBuffer&, u32, u32 dc){ indCount += dc; }\n"
            "    void drawIndexedIndirect(const ::GpuRawBuffer&, u32, u32 dc){ idxIndCount += dc; }\n"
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
            "    NWB::Impl::Wave5::Wave5DepthPipe::DrawIndirect(cmd, ::GpuRawBuffer(1u), 0u, 2u, idMat);\n"
            "    NWB::Impl::Wave5::Wave5DepthPipe::DrawIndexedIndirect(cmd, ::GpuRawBuffer(2u), 4u, 3u, idMat);\n"
            "    assert(cmd.vsId == ::Name(\"impl/wave5/gpu/wave5_pipe/Wave5DepthPipe_vertex\") && cmd.fsId == ::Name());\n"
            "    assert(cmd.indCount == 2u && cmd.idxIndCount == 3u);\n"
            "    NWB::Impl::Wave5::Wave5AmpMeshPipe::DispatchMesh(cmd, 1u, 1u, 1u, 4.0f);\n"
            "    assert(cmd.asId == ::Name(\"impl/wave5/gpu/wave5_pipe/Wave5AmpMeshPipe_amplification\") && cmd.msId == ::Name(\"impl/wave5/gpu/wave5_pipe/Wave5AmpMeshPipe_mesh\") && cmd.fsId == ::Name());\n"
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
        compile_and_run_cxx([driver_cpp, out_dir / 'impl' / 'wave5' / 'gpu' / 'wave5_pipe.adhd.cpp', out_dir / 'impl' / 'wave5' / 'wave5_host.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')


def run_seamless_high_leverage_end_to_end_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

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
        "    public void bindKernel(in Name id, in StringView v, in u32 requiredWaveSize){}\r\n"
        "    public void bindDeclaredMeshletPipeline<PipelineT>(in StringView v){}\r\n"
        "    public void bindDeclaredRayTracingPipeline<PipelineT>(in StringView v){}\r\n"
        "    public b8 lastBindSucceeded()const{ return true; }\r\n"
        "    public b8 hasCommandRecordingFailed()const{ return false; }\r\n"
        "    public void declareKernelResources<B>(in B b){}\r\n"
        "    public I declareKernelResourcesWithIndirect<B, I>(in B b, in I ib){ return ib; }\r\n"
        "    public void setPushConstants<P>(in P p){}\r\n"
        "    public void dispatch(in u32 x, in u32 y, in u32 z){ ++this.dispatchCount; this.gx = x; }\r\n"
        "    public void dispatchMeshIndirect(in GpuRawBuffer buf, in u32 off, in u32 dc){}\r\n"
        "    public void dispatchRays(in u32 w, in u32 h, in u32 d){}\r\n"
        "}\r\n"
        "void FreeSpanHelper(in u32 idx, mut GpuSpan<u32> outSpan, in u32 extra){\r\n"
        "    outSpan[idx] = outSpan[idx] + extra + idx;\r\n"
        "}\r\n"
        "class HlCompPipe{\r\n"
        "    private void applyStep(in u32 idx, mut HlPipeState st, in u32 factor){\r\n"
        "        st.dst[idx] = idx * factor + st.bias;\r\n"
        "        FreeSpanHelper(idx, st.dst, 2u);\r\n"
        "    }\r\n"
        "    [numthreads(8, 1, 1)]\r\n"
        "    public void compute(mut HlPipeState st, in u32 factor){\r\n"
        "        const u32x3u tid = GpuIndex3();\r\n"
        "        if(tid.x >= st.dst.size()){ return; }\r\n"
        "        this.applyStep(tid.x, st, factor);\r\n"
        "    }\r\n"
        "}\r\n"
        "class HlMeshIndPipe{\r\n"
        "    [numthreads(1, 1, 1)]\r\n"
        "    public void mesh(in f32 scale, out OutputVertices<HlVertOut, 3u> verts, out OutputIndices<u32x3u, 1u> tris, out OutputPrimitives<HlMeshPrim, 1u> prims){\r\n"
        "        SetMeshOutputCounts(3u, 1u);\r\n"
        "        verts[0u].svPos = f32x4(scale, 0.0f, 0.0f, 1.0f);\r\n"
        "        tris[0u] = u32x3u(0u, 1u, 2u);\r\n"
        "        prims[0u].primId = 0u;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(in HlVertOut v){ return v.svPos; }\r\n"
        "}\r\n"
        "[shader_define(\"RT\", \"fast\", \"hq\")]\r\n"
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
        "void HostLaunchMeshAndRays(mut MockCmdHl cmd, in GpuRawBuffer indBuf, in GpuAccelStruct tlas, mut GpuRWTexture2D<f32x4> rtOut){\r\n"
        "    GpuDispatchMeshIndirect(cmd, HlMeshIndPipe, indBuf, 16u, 3u, 2.0f);\r\n"
        "    GpuDispatchRaysVariant(cmd, HlRtPipe, HlRtPipe::Rt::Hq, 64u, 32u, 1u, tlas, rtOut);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    (out_dir / "impl").mkdir(parents=True, exist_ok=True)
    (out_dir / "impl" / "global.adhd.h").write_text("#pragma once\n", encoding="utf-8")

    compile_res = run_adhd_compiler(compiler, ['--input', str(hl_adhd), '--output', str(out_dir), '--namespace', 'NWB::Impl::HighLeverage', '--include-dir', str(src_root), '--cpp-include-dir', str(out_dir)], cwd=work)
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
        compile_slang_spirv(compiler, slangi_path, stage, entry, out_path=spv_out, cwd=out_dir, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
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
            "    void bindKernel(const ::Name, ::AStringView v, const ::u32){ variant = std::string(v); }\n"
            "    void bindMeshletPipeline(const ::Name, const ::Name ms, const ::Name fs, ::AStringView v, const ::u64){ msId = ms; fsId = fs; variant = std::string(v); }\n"
            "    void bindRayTracingPipeline(const ::Name rg, const ::Name mi, const ::Name ch, const ::Name, const ::Name, const ::Name, ::AStringView v, const ::u64){\n"
            "        rgenId = rg; missId = mi; chitId = ch; variant = std::string(v);\n"
            "    }\n"
            "    template<typename P>\n"
            "    void bindDeclaredMeshletPipeline(const ::AStringView v){\n"
            "        ::Name f;\n"
            "        if constexpr (P::s_HasFragmentStage) f = P::s_FragmentShaderAssetId;\n"
            "        bindMeshletPipeline(::Name(), P::s_MeshShaderAssetId, f, v, P::s_StateKey);\n"
            "    }\n"
            "    template<typename P>\n"
            "    void bindDeclaredRayTracingPipeline(const ::AStringView v){\n"
            "        ::Name mi, ch, ah, isect, cb;\n"
            "        if constexpr (P::s_HasMissStage) mi = P::s_MissShaderAssetId;\n"
            "        if constexpr (P::s_HasClosestHitStage) ch = P::s_ClosesthitShaderAssetId;\n"
            "        if constexpr (P::s_HasAnyHitStage) ah = P::s_AnyhitShaderAssetId;\n"
            "        if constexpr (P::s_HasIntersectionStage) isect = P::s_IntersectionShaderAssetId;\n"
            "        if constexpr (P::s_HasCallableStage) cb = P::s_CallableShaderAssetId;\n"
            "        bindRayTracingPipeline(P::s_RaygenerationShaderAssetId, mi, ch, ah, isect, cb, v, P::s_StateKey);\n"
            "    }\n"
            "    ::b8 lastBindSucceeded()const{ return true; }\n"
            "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
            "    template<usize N>\n"
            "    void declareKernelResources(const ::GpuResourceBindings<N>& b){ resources.assign(b.begin(), b.end()); }\n"
            "    template<usize N, typename I>\n"
            "    I declareKernelResourcesWithIndirect(const ::GpuResourceBindings<N>& b, const I& ib){ resources.assign(b.begin(), b.end()); return ib; }\n"
            "    template<typename P>\n"
            "    void setPushConstants(const P&){}\n"
            "    void dispatch(u32 x, u32 y, u32 z){ ++dispatchCount; gx = x; gy = y; gz = z; }\n"
            "    void dispatchMeshIndirect(const ::GpuRawBuffer& b, u32 o, u32 dc){ ++meshIndCount; meshIndBuf = b.slot; meshIndOff = o; meshIndDrawCount = dc; }\n"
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
            "    NWB::Impl::HighLeverage::HlMeshIndPipe::DispatchMeshIndirect(spy, ::GpuRawBuffer(77u), 16u, 3u, 2.0f);\n"
            "    assert(spy.msId == ::Name(\"hl_fx/HlMeshIndPipe_mesh\") && spy.fsId == ::Name(\"hl_fx/HlMeshIndPipe_fragment\"));\n"
            "    assert(spy.meshIndCount == 1u && spy.meshIndBuf == 77u && spy.meshIndOff == 16u && spy.meshIndDrawCount == 3u);\n\n"
            "    ::GpuRWTexture2D<Float4> rtOut(10u);\n"
            "    NWB::Impl::HighLeverage::HlRtPipe::DispatchRays(\n"
            "        spy,\n"
            "        NWB::Impl::HighLeverage::HlRtPipe::Rt::Hq,\n"
            "        64u, 32u, 1u,\n"
            "        ::GpuAccelStruct(9u),\n"
            "        rtOut\n"
            "    );\n"
            "    assert(spy.rgenId == ::Name(\"hl_fx/HlRtPipe_raygeneration\"));\n"
            "    assert(spy.missId == ::Name(\"hl_fx/HlRtPipe_miss\"));\n"
            "    assert(spy.chitId == ::Name(\"hl_fx/HlRtPipe_closesthit\"));\n"
            "    assert(spy.variant == \"RT=hq\");\n"
            "    assert(spy.rtCount == 1u && spy.rw == 64u && spy.rh == 32u && spy.rd == 1u);\n"
            "    assert(spy.resources.size() == 2u);\n"
            "    assert(spy.resources[0].kind == ::GpuResourceKind::AccelStruct);\n"
            "    assert(spy.resources[1].kind == ::GpuResourceKind::RWTexture2D);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, out_dir / 'hl_fx.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')

    bad_stride_adhd = src_root / "bad_stride.adhd"
    bad_stride_adhd.write_text(
        "class BadStrideCmd{\r\n"
        "    public void bindKernel(in Name id, in StringView v, in u32 requiredWaveSize){}\r\n"
        "    public b8 lastBindSucceeded()const{ return true; }\r\n"
        "    public b8 hasCommandRecordingFailed()const{ return false; }\r\n"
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
    bad_stride_res = run_adhd_compiler(compiler, ['--input', str(bad_stride_adhd), '--output', str(out_dir / 'bad_stride_out'), '--namespace', 'NWB::Impl::HighLeverage', '--include-dir', str(src_root)], cwd=work)
    bad_stride_diag = bad_stride_res.stdout + bad_stride_res.stderr
    if bad_stride_res.returncode == 0 or "'gpu_for' stride must be a positive integer" not in bad_stride_diag:
        raise AssertionError(f"expected non-positive constant stride diagnostic, got:\n{bad_stride_diag}")


def run_seamless_wave1_extensions_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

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
        "    public void bindKernel(in Name id, in StringView v, in u32 requiredWaveSize){}\r\n"
        "    public b8 lastBindSucceeded()const{ return true; }\r\n"
        "    public b8 hasCommandRecordingFailed()const{ return false; }\r\n"
        "    public void declareKernelResources<B>(in B b){}\r\n"
        "    public void setPushConstants<P>(in P p){}\r\n"
        "    public void dispatch(in u32 x, in u32 y, in u32 z){ ++this.dispatchCount; this.gx = x; }\r\n"
        + make_mock_resident_methods_adhd()
        + "    public GpuSpan<T> uploadReadOnlySpan<T>(in Span<T> data){\r\n"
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

    compile_res = run_adhd_compiler(compiler, ['--input', str(w1_adhd), '--output', str(out_dir), '--namespace', 'NWB::Impl::Wave1E2E', '--include-dir', str(src_root), '--cpp-include-dir', str(out_dir)], cwd=work)
    if compile_res.returncode != 0:
        raise AssertionError(f"compiling wave1_fx.adhd failed:\n{compile_res.stdout}\n{compile_res.stderr}")

    slangi_path = out_dir / "wave1_fx.adhd.slangi"
    slangi_text = slangi_path.read_text(encoding="utf-8")
    for entry in ("ReduceGroupSum", "SampleScaleTex"):
        spv_out = out_dir / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi_path, 'compute', entry, out_path=spv_out, cwd=out_dir, validate=False)
    if "__adhd_gf_m_" not in slangi_text:
        raise AssertionError(f"Expected synthesized gpu_for helper method in emitted Slang:\n{slangi_text}")

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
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
        compile_and_run_cxx([driver_cpp, out_dir / 'wave1_fx.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')


def run_seamless_coherence_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    work = root / "coherence_e2e"
    src_root = work / "src"
    out_dir = work / "out"
    src_root.mkdir(parents=True)
    out_dir.mkdir(parents=True)

    coh_adhd = src_root / "coherent_fx.adhd"
    coh_adhd.write_text(
        '[cpp_header("<impl/assets_shader/gpu_dual_view.h>"), cpp_name("::NWB::Impl::ShaderAssetLoader::BorrowGpuDualSpan")]\r\n'
        "extern GpuDualSpan<T> BorrowGpuDualSpan<T>(mut GpuOwnedDualBuffer<T> owner);\r\n"
        '[cpp_header("<impl/assets_shader/gpu_dual_view.h>"), cpp_name("::NWB::Impl::ShaderAssetLoader::BorrowGpuDualBuffer")]\r\n'
        "extern GpuDualBuffer<T> BorrowGpuDualBuffer<T>(mut GpuOwnedDualBuffer<T> owner);\r\n"
        '[cpp_header("<impl/assets_shader/gpu_dual_view.h>"), cpp_name("::NWB::Impl::ShaderAssetLoader::BorrowGpuDualRawBuffer")]\r\n'
        "extern GpuDualRawBuffer BorrowGpuDualRawBuffer(mut GpuOwnedDualRawBuffer owner);\r\n"
        "interface IGpuCommandListProvider{ b8 lastBindSucceeded()const; }\r\n"
        "class MockCmdCoh : IGpuCommandListProvider{\r\n"
        "    public u32 syncCount = 0u;\r\n"
        "    public u32 dispatchCount = 0u;\r\n"
        "    public u32 uploadSpanCount = 0u;\r\n"
        "    public u32 uploadBufCount = 0u;\r\n"
        "    public u32 uploadRawCount = 0u;\r\n"
        "    public u32 uploadConstCount = 0u;\r\n"
        "    public void bindKernel(in Name id, in StringView v, in u32 requiredWaveSize){}\r\n"
        "    public b8 lastBindSucceeded()const override{ return true; }\r\n"
        "    public b8 hasCommandRecordingFailed()const{ return false; }\r\n"
        "    public void declareKernelResources<B>(in B b){}\r\n"
        "    public void setPushConstants<P>(in P p){}\r\n"
        "    public void dispatch(in u32 x, in u32 y, in u32 z){ ++this.dispatchCount; }\r\n"
        + make_mock_resident_methods_adhd()
        + "    public GpuSpan<T> uploadReadOnlySpan<T>(in Span<T> d){ ++this.uploadSpanCount; return GpuSpan<T>(101u, cast<u32>(d.size()), 0u); }\r\n"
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
        "    public b8 isGraphPending()const{ return false; }\r\n"
        "    public b8 canRunCpu()const{ return !this.isGraphPending() && !this.isGpuDirty(); }\r\n"
        "    public u64 pendingUploadBytes()const{ if(!this.m_cpuDirty) return 0ull; return cast<u64>(this.cpuData.size() * size_of<T>()); }\r\n"
        "    public mut Array<T, 4u> writeCpu(){ this.m_cpuDirty = true; return this.cpuData; }\r\n"
        "    public in Array<T, 4u> readCpu()const{ return this.cpuData; }\r\n"
        "    public in GpuSpan<T> gpuSpan()const{ return this.m_gpu; }\r\n"
        "    public GpuBuffer<T> gpuBufferHandle()const{ return GpuBuffer<T>(this.m_gpu.slot); }\r\n"
        "    public u32 readbacks = 0u;\r\n"
        "    public in Array<T, 4u> acquireCpuRead(){\r\n"
        "        if(this.m_gpuDirty){ ++this.readbacks; this.m_gpuDirty = false; }\r\n"
        "        return this.cpuData;\r\n"
        "    }\r\n"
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
        "    public b8 isGraphPending()const{ return false; }\r\n"
        "    public b8 canRunCpu()const{ return !this.isGraphPending() && !this.isGpuDirty(); }\r\n"
        "    public u64 pendingUploadBytes()const{ if(!this.m_cpuDirty) return 0ull; return cast<u64>(this.cpuData.size()); }\r\n"
        "    public in Array<u8, 16u> readCpu()const{ return this.cpuData; }\r\n"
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
        "    public in Array<u8, 16u> acquireCpuRead(){\r\n"
        "        if(this.m_gpuDirty){ this.cpuData[0u] = 9u; this.m_gpuDirty = false; }\r\n"
        "        return this.cpuData;\r\n"
        "    }\r\n"
        "    public mut Array<u8, 16u> acquireCpuWrite(in b8 overwriteAll){\r\n"
        "        if(overwriteAll){ this.m_gpuDirty = false; }\r\n"
        "        this.m_cpuDirty = true;\r\n"
        "        return this.cpuData;\r\n"
        "    }\r\n"
        "}\r\n"
        "class CoherentCfg{ public u32 gain = 2u; public u32 offset = 10u; }\r\n"
        "class CoherentComputePipe{\r\n"
        "    [numthreads(4, 1, 1)]\r\n"
        "    public void compute(\r\n"
        "        in GpuSpan<u32> inVals,\r\n"
        "        in GpuBuffer<u32> roBuf,\r\n"
        "        in GpuRawBuffer roRaw,\r\n"
        "        in GpuConstant<CoherentCfg> cfg,\r\n"
        "        out GpuSpan<u32> outVals,\r\n"
        "        mut GpuRWRawBuffer rwRaw\r\n"
        "    ){\r\n"
        "        const u32x3u tid = GpuIndex3();\r\n"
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
        "    // Above threshold triggers GPU branch: auto-stages Array<u32, 4u>; unconditional full write infers overwriteAll = true and skips upload sync of dirty ownedOut\r\n"
        "    [numthreads(4, 1, 1), cpu_threshold(4u)]\r\n"
        "    gpu_for(cmd, u32 i = 0u; i < 4u; ++i){\r\n"
        "        ownedOut[i] = ownedIn[i] + addArr[i];\r\n"
        "    }\r\n"
        "    if(cmd.dispatchCount != 2u || cmd.uploadSpanCount != 1u || cmd.syncCount != 2u){ return 12u; }\r\n"
        "    if(ownedOut.isCpuDirty() || !ownedOut.isGpuDirty()){ return 13u; }\r\n"
        "    GpuDualSpan<u32> borrowed = BorrowGpuDualSpan<u32>(ownedOut);\r\n"
        "    GpuDualSpan<u32> copied = borrowed;\r\n"
        "    GpuDualBuffer<u32> buf = BorrowGpuDualBuffer<u32>(ownedIn);\r\n"
        "    GpuDualRawBuffer raw = BorrowGpuDualRawBuffer(ownedRaw);\r\n"
        "    if(!copied.isGpuDirty() || !raw.isGpuDirty() || buf.isGpuDirty()){ return 14u; }\r\n"
        "    [numthreads(4, 1, 1), cpu_threshold(8u)]\r\n"
        "    gpu_for(cmd, u32 i = 0u; i < 4u; ++i){ copied[i] = buf[i]; }\r\n"
        "    if(cmd.dispatchCount != 3u || ownedOut.readbacks != 0u){ return 15u; }\r\n"
        "    GpuOwnedDualBuffer<u32> dst;\r\n"
        "    dst.init(14u);\r\n"
        "    GpuDualSpan<u32> dstView = BorrowGpuDualSpan<u32>(dst);\r\n"
        "    GpuOwnedDualRawBuffer rawDst;\r\n"
        "    rawDst.init(15u);\r\n"
        "    GpuDualRawBuffer dstRawView = BorrowGpuDualRawBuffer(rawDst);\r\n"
        "    GpuRunCpu(CoherentComputePipe, 1u, 1u, 1u, copied, buf, raw, cfg, dstView, dstRawView);\r\n"
        "    if(borrowed.isGpuDirty() || raw.isGpuDirty() || ownedOut.readbacks != 1u){ return 16u; }\r\n"
        "    if(!dst.isCpuDirty() || !rawDst.isCpuDirty() || dst.cpuData[0u] != 222u || rawDst.cpuData[0u] != 222u){ return 17u; }\r\n"
        "    GpuDispatchGroups(cmd, CoherentComputePipe, 1u, 1u, 1u, dstView, buf, raw, cfg, borrowed, dstRawView);\r\n"
        "    if(cmd.dispatchCount != 4u || cmd.syncCount != 5u || dst.isCpuDirty()){ return 18u; }\r\n"
        "    if(!copied.isGpuDirty() || !dstRawView.isGpuDirty()){ return 19u; }\r\n"
        "    const GpuDualSpan<u32> hostRead = copied;\r\n"
        "    buf[0u] = hostRead[0u] + 1u;\r\n"
        "    if(ownedOut.readbacks != 2u || copied.isGpuDirty() || !ownedIn.isCpuDirty() || ownedIn.cpuData[0u] != 102u){ return 20u; }\r\n"
        "    return 0u;\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    (out_dir / "impl").mkdir(parents=True, exist_ok=True)
    (out_dir / "impl" / "global.adhd.h").write_text("#pragma once\n", encoding="utf-8")

    compile_res = run_adhd_compiler(compiler, ['--input', str(coh_adhd), '--output', str(out_dir), '--namespace', 'NWB::Impl::ShaderAssetLoader', '--include-dir', str(src_root), '--cpp-include-dir', str(out_dir)], cwd=work)
    if compile_res.returncode != 0:
        raise AssertionError(f"compiling coherent_fx.adhd failed:\n{compile_res.stdout}\n{compile_res.stderr}")

    slangi_path = out_dir / "coherent_fx.adhd.slangi"
    spv_out = out_dir / "compute.spv"
    compile_slang_spirv(compiler, slangi_path, 'compute', 'CoherentComputePipe_compute', out_path=spv_out, cwd=out_dir, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "coh_e2e_driver.cpp"
        driver_exe = out_dir / "coh_e2e_driver"
        driver_cpp.write_text(
            '#include "coherent_fx.adhd.h"\n'
            "#include <cassert>\n\n"
            "int main(){\n"
            "    assert(NWB::Impl::ShaderAssetLoader::RunCoherenceFlowE2E() == 0u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, out_dir / 'coherent_fx.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')


def run_language_cpu_ergonomics_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    work = root / "lang_cpu_ergonomics_e2e"
    src_root = work / "src"
    sub_dir = src_root / "impl" / "erg"
    out_dir = work / "out"
    sub_dir.mkdir(parents=True)
    out_dir.mkdir()

    erg_adhd = sub_dir / "erg_fx.adhd"
    erg_adhd.write_text(
        "class ErgCmdMock{\r\n"
        "    public void bindKernel(in Name id, in StringView v, in u32 requiredWaveSize){}\r\n"
        "    public b8 lastBindSucceeded()const{ return true; }\r\n"
        "    public b8 hasCommandRecordingFailed()const{ return false; }\r\n"
        "    public void declareKernelResources<B>(in B b){}\r\n"
        "    public void setPushConstants<P>(in P p){}\r\n"
        "    public void dispatch(in u32 x, in u32 y, in u32 z){}\r\n"
        "    public u32 dispatchCount = 0u;\r\n"
        "}\r\n"
        "class MultiWaveErgPipe{\r\n"
        "    [numthreads(40)]\r\n"
        "    public void compute(\r\n"
        "        mut GpuSpan<u32> outScalar,\r\n"
        "        mut GpuSpan<f32x4> outVec,\r\n"
        "        mut GpuSpan<u32> outSharedTotal\r\n"
        "    ){\r\n"
        "        const u32x3u tid = GpuIndex3();\r\n"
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
        "class WaveDoubleAndLoopEpochPipe{\r\n"
        "    [numthreads(32)]\r\n"
        "    public void compute(mut GpuSpan<f64> outD, mut GpuSpan<u32> outI){\r\n"
        "        const u32x3u tid = GpuIndex3();\r\n"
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

    compile_res = run_adhd_compiler(compiler, ['--input', str(erg_adhd), '--output', str(out_dir), '--namespace', 'NWB::Impl::ErgE2E', '--include-dir', str(src_root), '--cpp-include-dir', str(out_dir)], cwd=work)
    if compile_res.returncode != 0:
        raise AssertionError(f"compiling erg_fx.adhd failed:\n{compile_res.stdout}\n{compile_res.stderr}")

    slangi_path = out_dir / "erg_fx.adhd.slangi"
    for entry in ("MultiWaveErgPipe_compute", "TextureFallbacksKernel"):
        spv_out = out_dir / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi_path, 'compute', entry, out_path=spv_out, cwd=out_dir, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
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
        compile_and_run_cxx([driver_cpp, out_dir / 'erg_fx.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')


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
    result = run_adhd_compiler(compiler, ['--input', str(pipe_adhd), '--output', str(out_dir), '-I', str(src_root / 'sub_b'), '-I', str(src_root)], cwd=root)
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
    host_result = run_adhd_compiler(compiler, ['--input', str(host_adhd), '--output', str(host_out), '-I', str(src_root), '-I', str(src_root / 'gen_pipe')], cwd=root)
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
    ns_res = run_adhd_compiler(compiler, ['--input', str(ns_pipe), '--output', str(ns_out), '--namespace', 'NWB::Tests::Smoke', '--namespace-map', str(ns_map), '-I', str(src_root)], cwd=root)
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
    res = run_adhd_compiler(compiler, ['--input', str(src), '--output', str(out_dir), '-I', str(diag_root)], cwd=root)
    if res.returncode != 0:
        raise AssertionError(f"gpu_diagnostics compile failed:\n{res.stdout}\n{res.stderr}")
    slangi = out_dir / "diag_kernel.adhd.slangi"
    slang_text = slangi.read_text(encoding="utf-8")
    if "#ifndef NWB_FINAL" not in slang_text or "printf(" not in slang_text or '#line 2 "diag_kernel.adhd"' not in slang_text or "#line 4" not in slang_text:
        raise AssertionError(f"unexpected gpu diagnostics slang output:\n{slang_text}")


    spv_g2 = out_dir / "diag_kernel_g2.spv"
    compile_slang_spirv(compiler, slangi, 'compute', 'DiagCompute', out_path=spv_g2, profile='spirv_1_6', extra_args=['-warnings-as-errors', 'all', '-g2'], cwd=out_dir, validate=False)
    g2_bytes = spv_g2.read_bytes()
    if b"NonSemantic.DebugPrintf" not in g2_bytes or b"diag_kernel.adhd" not in g2_bytes:
        raise AssertionError("expected NonSemantic.DebugPrintf and source filename in -g2 SPIR-V output")

    spv_fin = out_dir / "diag_kernel_fin.spv"
    compile_slang_spirv(compiler, slangi, 'compute', 'DiagCompute', out_path=spv_fin, profile='spirv_1_6', extra_args=['-warnings-as-errors', 'all', '-D', 'NWB_FINAL=1'], cwd=out_dir, validate=False)
    fin_bytes = spv_fin.read_bytes()
    if b"NonSemantic.DebugPrintf" in fin_bytes:
        raise AssertionError("NonSemantic.DebugPrintf was not stripped under -D NWB_FINAL=1")

    late_barrier = diag_root / "late_barrier.adhd"
    late_barrier.write_text(
        "class Cmd{\n"
        "    public void bindKernel(in Name id, in StringView variant, in u32 waveSize){}\n"
        "    public void declareKernelResources<B>(in B bindings){}\n"
        "    public void setPushConstants<P>(in P params){}\n"
        "    public void dispatch(in u32 x, in u32 y, in u32 z){}\n"
        "}\n"
        "void Launch(mut Cmd cmd, mut GpuSpan<u32> dst){\n"
        "    gpu_for(cmd, u32 i = 0u; i < 3u; ++i){ LateBarrier(); dst[i] = i; }\n"
        "}\n"
        "void LateBarrier(){ GroupMemoryBarrierWithGroupSync(); }\n",
        encoding="utf-8",
    )
    result = run_adhd_compiler(compiler, [late_barrier, "-o", out_dir], cwd=root, expect_ok=False)
    if "'gpu_for' cannot call group-synchronizing barriers" not in result.stdout + result.stderr:
        raise AssertionError(f"missing forward barrier diagnostic:\n{result.stdout}\n{result.stderr}")


def run_wave1a_serialize_reflect_operators_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    w1a_root = root / "wave1a_e2e"
    src_dir = w1a_root / "impl" / "w1a"
    out_dir = w1a_root / "gen"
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
        "    public GpuVec2 operator+(in GpuVec2 rhs)const{\r\n"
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
        "    public void operator+=(in GpuVec2 rhs){\r\n"
        "        this.x += rhs.x;\r\n"
        "        this.y += rhs.y;\r\n"
        "    }\r\n"
        "    public b8 operator==(in GpuVec2 rhs)const{\r\n"
        "        return this.x == rhs.x && this.y == rhs.y;\r\n"
        "    }\r\n"
        "    public f32 operator[](in u32 idx)const{\r\n"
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
        "    public f32 operator*(in f32 v)const{\r\n"
        "        return this.s * v;\r\n"
        "    }\r\n"
        "}\r\n"
        "[gpu_kernel(32)]\r\n"
        "void EvalVecOps(in GpuBuffer<GpuVec2> src, mut GpuSpan<f32> dst){\r\n"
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

    comp = run_adhd_compiler(compiler, ['--input', str(adhd_path), '--output', str(out_dir), '--namespace', 'NWB::Impl::Wave1A', '-I', str(w1a_root)], cwd=w1a_root)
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


def run_wave1b_per_stage_and_typed_variants_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    w1b_root = root / "wave1b_e2e"
    src_root = w1b_root / "src"
    w1b_dir = src_root / "impl" / "w1b"
    out_dir = w1b_root / "gen"
    shaders_out = out_dir / "impl" / "w1b"
    consumer_out = out_dir / "impl" / "w1b_consumer"
    w1b_dir.mkdir(parents=True)
    shaders_out.mkdir(parents=True)
    consumer_out.mkdir(parents=True)

    (out_dir / "impl" / "global.adhd.h").write_text("#pragma once\n", encoding="utf-8")

    (out_dir / "mock_w1b_cmd.h").write_text(
        "#pragma once\n"
        "#include <global/name.h>\n"
        "#include <global/gpu_span.h>\n"
        "#include <string>\n\n"
        "struct MockW1BCmd final{\n"
        "    ::Name boundId;\n"
        "    ::Name boundVsId;\n"
        "    ::Name boundFsId;\n"
        "    std::string boundVariant;\n"
        "    u32 dispatchX = 0u;\n"
        "    u32 drawCount = 0u;\n\n"
        "    void bindKernel(const ::Name id, const ::StringView variant, const ::u32){\n"
        "        boundId = id;\n"
        "        boundVariant = std::string(variant);\n"
        "    }\n"
        "    void bindGraphicsPipeline(const ::Name vsId, const ::Name fsId, const ::StringView variant, const ::u64){\n"
        "        boundVsId = vsId;\n"
        "        boundFsId = fsId;\n"
        "        boundVariant = std::string(variant);\n"
        "    }\n"
        "    template<typename PipelineT>\n"
        "    void bindDeclaredGraphicsPipeline(const ::AStringView variant){\n"
        "        bindGraphicsPipeline(PipelineT::s_VertexShaderAssetId, PipelineT::s_FragmentShaderAssetId, variant, PipelineT::s_StateKey);\n"
        "    }\n"
        "    ::b8 lastBindSucceeded()const{ return true; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){}\n"
        "    void dispatch(const u32 gx, const u32, const u32){ dispatchX = gx; }\n"
        "    void draw(const u32, const u32, const u32, const u32){ drawCount += 1u; }\n"
        "};\n",
        encoding="utf-8",
    )

    shaders_adhd = w1b_dir / "shaders.adhd"
    shaders_adhd.write_text(
        "class W1BVertOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "}\r\n"
        "[gpu_kernel(32), shader_opt(\"maximal\"), shader_define(\"MODE\", \"0\", \"1\")]\r\n"
        "void ModeKernel(mut GpuSpan<u32> outWords, in u32 val){\r\n"
        "    outWords[GpuIndex()] = val;\r\n"
        "}\r\n"
        "[shader_opt(\"high\"), shader_define(\"SHARED\", \"0\", \"1\")]\r\n"
        "class AsymGfxPipe{\r\n"
        "    [shader_define(\"VS_SKIN\", \"0\", \"1\"), shader_opt(\"maximal\")]\r\n"
        "    public W1BVertOut vertex(in f32 scale){\r\n"
        "        W1BVertOut o;\r\n"
        "        o.svPos = f32x4(scale, 0.0f, 0.0f, 1.0f);\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    [shader_define(\"FS_ALPHA\", \"0\", \"1\")]\r\n"
        "    public f32x4 fragment(in W1BVertOut v, in f32 gain){\r\n"
        "        return f32x4(gain, gain, gain, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    consumer_adhd = w1b_dir / "consumer.adhd"
    consumer_adhd.write_text(
        "#include \"impl/w1b/shaders.adhd\"\r\n"
        "[cpp_header(\"mock_w1b_cmd.h\"), cpp_name(\"::MockW1BCmd\")]\r\n"
        "extern class MockW1BCmd{\r\n"
        "    void bindKernel(in Name id, in StringView v, in u32 requiredWaveSize);\r\n"
        "    void bindGraphicsPipeline(in Name vsId, in Name fsId, in StringView v, in u64 sk);\r\n"
        "};\r\n"
        "ModeKernel::Mode FlipMode(in ModeKernel::Mode m){\r\n"
        "    switch(m){\r\n"
        "    case ModeKernel::Mode::V0: return ModeKernel::Mode::V1;\r\n"
        "    default: return ModeKernel::Mode::V0;\r\n"
        "    }\r\n"
        "}\r\n"
        "StringView HostCompositeVariant(in AsymGfxPipe::FsAlpha f, in AsymGfxPipe::Shared s, in AsymGfxPipe::VsSkin v){\r\n"
        "    return GpuVariantName(AsymGfxPipe, f, s, v);\r\n"
        "}\r\n"
        "StringView HostVertexVariant(in AsymGfxPipe::Shared s, in AsymGfxPipe::VsSkin v){\r\n"
        "    return GpuVariantName(AsymGfxPipe, \"vertex\", s, v);\r\n"
        "}\r\n"
        "StringView HostFragmentVariant(in AsymGfxPipe::FsAlpha f, in AsymGfxPipe::Shared s){\r\n"
        "    return GpuVariantName(AsymGfxPipe, \"fragment\", f, s);\r\n"
        "}\r\n"
        "void DispatchBothTyped(mut MockW1BCmd cmd, mut GpuSpan<u32> outWords){\r\n"
        "    const ModeKernel::Mode nextMode = FlipMode(ModeKernel::Mode::V0);\r\n"
        "    GpuDispatchVariant(cmd, ModeKernel, nextMode, 64u, outWords, 9u);\r\n"
        "}\r\n"
        "void DrawAsymTyped(mut MockW1BCmd cmd){\r\n"
        "    GpuDrawVariant(cmd, AsymGfxPipe, AsymGfxPipe::FsAlpha::V1, AsymGfxPipe::Shared::V0, AsymGfxPipe::VsSkin::V1, 3u, 1u, 0u, 0u, 1.0f, 2.0f);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    list_out = out_dir / "w1b_shaders.list"
    list_res = run_adhd_compiler(compiler, ['--input', str(shaders_adhd), '--emit-shader-list', str(list_out), '-I', str(src_root)], cwd=w1b_root)
    if list_res.returncode != 0:
        raise AssertionError(f"wave1b --emit-shader-list failed:\n{list_res.stdout}\n{list_res.stderr}")
    list_text = list_out.read_text(encoding="utf-8")
    if shaders_adhd.resolve().as_posix() not in list_text:
        raise AssertionError(f"wave1b shader list missing shaders.adhd:\n{list_text}")

    ns_map = w1b_root / "namespaces.txt"
    ns_map.write_text(
        f"{shaders_adhd.resolve()}\tNWB::Impl::Wave1B\n"
        f"{consumer_adhd.resolve()}\tNWB::Impl::Wave1BConsumer\n",
        encoding="utf-8",
    )

    for inp, outp, ns in (
        (shaders_adhd, shaders_out, "NWB::Impl::Wave1B"),
        (consumer_adhd, consumer_out, "NWB::Impl::Wave1BConsumer"),
    ):
        res = run_adhd_compiler(compiler, ['--input', str(inp), '--output', str(outp), '--namespace', ns, '--namespace-map', str(ns_map), '-I', str(src_root), '--cpp-include-dir', str(out_dir), '--cpp-include-dir', str(REPO_ROOT)], cwd=w1b_root)
        if res.returncode != 0:
            raise AssertionError(f"wave1b compile failed for {inp.name}:\n{res.stdout}\n{res.stderr}")

    slangi = shaders_out / "shaders.adhd.slangi"
    for stage, entry, defs in (
        ("compute", "ModeKernel", ["-DMODE=1"]),
        ("vertex", "AsymGfxPipe_vertex", ["-DSHARED=1", "-DVS_SKIN=1"]),
        ("fragment", "AsymGfxPipe_fragment", ["-DSHARED=1", "-DFS_ALPHA=1"]),
    ):
        spv_out = shaders_out / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi, stage, entry, out_path=spv_out, emit_directly=True, profile='spirv_1_5', extra_args=['-warnings-as-errors', 'all', *defs], cwd=shaders_out, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w1b_driver.cpp"
        driver_exe = out_dir / "w1b_driver"
        driver_cpp.write_text(
            '#include "impl/w1b/shaders.adhd.h"\n'
            '#include "impl/w1b_consumer/consumer.adhd.h"\n'
            '#include "mock_w1b_cmd.h"\n'
            "#include <cassert>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::Wave1B;\n"
            "    using namespace NWB::Impl::Wave1BConsumer;\n\n"
            "    assert(AsymGfxPipe::s_VertexShaderAssetId == ::Name(\"impl/w1b/shaders/AsymGfxPipe_vertex\"));\n"
            "    assert(AsymGfxPipe::s_FragmentShaderAssetId == ::Name(\"impl/w1b/shaders/AsymGfxPipe_fragment\"));\n"
            "    assert(AsymGfxPipe::VariantName(AsymGfxPipe::FsAlpha::V1, AsymGfxPipe::Shared::V0, AsymGfxPipe::VsSkin::V1) == \"SHARED=0;VS_SKIN=1|FS_ALPHA=1;SHARED=0\");\n"
            "    assert(AsymGfxPipe::VertexVariantName(AsymGfxPipe::Shared::V1, AsymGfxPipe::VsSkin::V0) == \"SHARED=1;VS_SKIN=0\");\n"
            "    assert(AsymGfxPipe::FragmentVariantName(AsymGfxPipe::FsAlpha::V1, AsymGfxPipe::Shared::V1) == \"FS_ALPHA=1;SHARED=1\");\n\n"
            "    assert(HostCompositeVariant(AsymGfxPipe::FsAlpha::V1, AsymGfxPipe::Shared::V0, AsymGfxPipe::VsSkin::V1) == \"SHARED=0;VS_SKIN=1|FS_ALPHA=1;SHARED=0\");\n"
            "    assert(HostVertexVariant(AsymGfxPipe::Shared::V1, AsymGfxPipe::VsSkin::V0) == \"SHARED=1;VS_SKIN=0\");\n"
            "    assert(HostFragmentVariant(AsymGfxPipe::FsAlpha::V1, AsymGfxPipe::Shared::V1) == \"FS_ALPHA=1;SHARED=1\");\n\n"
            "    MockW1BCmd cmd;\n"
            "    ::GpuSpan<u32> words(7u, 64u);\n"
            "    DispatchBothTyped(cmd, words);\n"
            "    assert(cmd.boundId == ::Name(\"impl/w1b/shaders/ModeKernel\"));\n"
            "    assert(cmd.boundVariant == \"MODE=1\");\n"
            "    assert(cmd.dispatchX == 2u);\n\n"
            "    DrawAsymTyped(cmd);\n"
            "    assert(cmd.boundVsId == ::Name(\"impl/w1b/shaders/AsymGfxPipe_vertex\"));\n"
            "    assert(cmd.boundFsId == ::Name(\"impl/w1b/shaders/AsymGfxPipe_fragment\"));\n"
            "    assert(cmd.boundVariant == \"SHARED=0;VS_SKIN=1|FS_ALPHA=1;SHARED=0\");\n"
            "    assert(cmd.drawCount == 1u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, shaders_out / 'shaders.adhd.cpp', consumer_out / 'consumer.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')


def run_wave1c_templated_gpu_kernels_and_pipelines_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    w1c_root = root / "w1c_e2e"
    src_root = w1c_root / "src"
    w1c_dir = src_root / "impl" / "w1c"
    consumer_dir = src_root / "impl" / "w1c_consumer"
    out_dir = w1c_root / "out"
    shaders_out = out_dir / "impl" / "w1c"
    consumer_out = out_dir / "impl" / "w1c_consumer"
    for p in (w1c_dir, consumer_dir, shaders_out, consumer_out):
        p.mkdir(parents=True)

    (out_dir / "mock_w1c_cmd.h").write_text(
        "#pragma once\n"
        "#include <global/name.h>\n"
        "#include <global/gpu_span.h>\n"
        "#include <string>\n\n"
        "enum class MockW1CRhiFormat : u32{\n"
        "    RG32_FLOAT = 2u,\n"
        "    RGBA32_FLOAT = 4u,\n"
        "};\n\n"
        "struct MockW1CVertexAttributeDesc final{\n"
        "    bool isInstanced = true;\n"
        "    MockW1CRhiFormat fmt = MockW1CRhiFormat::RG32_FLOAT;\n"
        "    u32 bufIdx = 0u;\n"
        "    u32 off = 0u;\n"
        "    u32 stride = 0u;\n"
        "    StringView attrName;\n"
        "    MockW1CVertexAttributeDesc& setFormat(const MockW1CRhiFormat f){ fmt = f; return *this; }\n"
        "    MockW1CVertexAttributeDesc& setBufferIndex(const u32 b){ bufIdx = b; return *this; }\n"
        "    MockW1CVertexAttributeDesc& setOffset(const u32 o){ off = o; return *this; }\n"
        "    MockW1CVertexAttributeDesc& setElementStride(const u32 s){ stride = s; return *this; }\n"
        "    MockW1CVertexAttributeDesc& setName(const StringView n){ attrName = n; return *this; }\n"
        "};\n\n"
        "struct MockW1CCmd final{\n"
        "    ::Name boundId;\n"
        "    ::Name boundVsId;\n"
        "    ::Name boundFsId;\n"
        "    std::string boundVariant;\n"
        "    u32 dispatchX = 0u;\n"
        "    u32 drawCount = 0u;\n\n"
        "    void bindKernel(const ::Name id, const ::StringView variant, const ::u32){\n"
        "        boundId = id;\n"
        "        boundVariant = std::string(variant);\n"
        "    }\n"
        "    void bindGraphicsPipeline(const ::Name vsId, const ::Name fsId, const ::StringView variant, const ::u64){\n"
        "        boundVsId = vsId;\n"
        "        boundFsId = fsId;\n"
        "        boundVariant = std::string(variant);\n"
        "    }\n"
        "    template<typename PipelineT>\n"
        "    void bindDeclaredGraphicsPipeline(const ::AStringView variant){\n"
        "        bindGraphicsPipeline(PipelineT::s_VertexShaderAssetId, PipelineT::s_FragmentShaderAssetId, variant, PipelineT::s_StateKey);\n"
        "    }\n"
        "    ::b8 lastBindSucceeded()const{ return true; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){}\n"
        "    void dispatch(const u32 gx, const u32, const u32){ dispatchX = gx; }\n"
        "    void draw(const u32, const u32, const u32, const u32){ drawCount += 1u; }\n"
        "};\n",
        encoding="utf-8",
    )

    shaders_adhd = w1c_dir / "shaders.adhd"
    shaders_adhd.write_text(
        "class VertIn<V>{\r\n"
        "    [semantic(\"POSITION\")] public V pos;\r\n"
        "    [semantic(\"TEXCOORD0\")] public f32x2u uv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "class VertOut<V>{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "    [semantic(\"COLOR0\")] public V color;\r\n"
        "}\r\n"
        "[gpu_kernel(BLOCK), shader_define(\"MODE\", \"0\", \"1\")]\r\n"
        "void ScaleKernel<T, const u32 BLOCK>(mut GpuSpan<T> outBuf, in T scale){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    Array<T, 2> scratch;\r\n"
        "    scratch[0u] = T(0);\r\n"
        "    scratch[1u] = T.max;\r\n"
        "    if(idx == 0u && scratch[0u] > scratch[1u])\r\n"
        "        return;\r\n"
        "    outBuf[idx] = outBuf[idx] * scale;\r\n"
        "}\r\n"
        "gpu_instantiate ScaleKernel<f32, 32>;\r\n"
        "[shader_opt(\"maximal\")]\r\n"
        "gpu_instantiate ScaleKernel<u32, 64>;\r\n"
        "[shader_define(\"QUALITY\", \"low\", \"high\")]\r\n"
        "class GfxPipe<V>{\r\n"
        "    public VertOut<V> vertex(in VertIn<V> v, in VectorSingle tint){\r\n"
        "        VertOut<V> o;\r\n"
        "        o.svPos = f32x4(f32(v.uv.x), f32(v.uv.y), 0.0f, 1.0f);\r\n"
        "        o.color = V(VectorSingle(v.pos) + tint);\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(in VertOut<V> v, in VectorSingle tint){\r\n"
        "        return f32x4(f32(v.color.x), f32(tint.x), 0.0f, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n"
        "gpu_instantiate GfxPipe<f32x4>;\r\n"
        "class CompPipe<T, const u32 WG>{\r\n"
        "    [numthreads(WG, 1, 1)]\r\n"
        "    public void compute(mut GpuSpan<T> outBuf, in T bias){\r\n"
        "        const u32 idx = GpuIndex();\r\n"
        "        outBuf[idx] = outBuf[idx] + bias;\r\n"
        "    }\r\n"
        "}\r\n"
        "gpu_instantiate CompPipe<i32, 16>;\r\n"
        "const u32 s_BaseOffset = 13u;\r\n"
        "u32 AddOffset<const u32 N>(in u32 x){ return x + N; }\r\n"
        "u32 PairOffsets<const u32 Width>(in u32 x){ return AddOffset<Width>(x) + AddOffset<(Width + 1u)>(x); }\r\n"
        "[gpu_kernel(4)] void NestedOffsets(mut GpuSpan<u32> dst){\r\n"
        "    dst[GpuIndex()] = PairOffsets<(s_BaseOffset + 1u)>(GpuIndex());\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    consumer_adhd = consumer_dir / "consumer.adhd"
    consumer_adhd.write_text(
        "#include \"impl/w1c/shaders.adhd\"\r\n"
        "[cpp_header(\"mock_w1c_cmd.h\"), cpp_name(\"::MockW1CCmd\")]\r\n"
        "extern class MockW1CCmd{\r\n"
        "    void bindKernel(in Name id, in StringView v, in u32 requiredWaveSize);\r\n"
        "    void bindGraphicsPipeline(in Name vsId, in Name fsId, in StringView v, in u64 sk);\r\n"
        "};\r\n"
        "StringView KernelVariantNoTmpl(in ScaleKernel::Mode m){\r\n"
        "    return GpuVariantName(ScaleKernel, m);\r\n"
        "}\r\n"
        "StringView KernelVariantWithTmpl(in ScaleKernel::Mode m){\r\n"
        "    return GpuVariantName(ScaleKernel<u32, 64>, m);\r\n"
        "}\r\n"
        "StringView PipeVariantNoTmpl(in GfxPipe::Quality q){\r\n"
        "    return GpuVariantName(GfxPipe, q);\r\n"
        "}\r\n"
        "void DispatchScaleF32(mut MockW1CCmd cmd, mut GpuSpan<f32> buf){\r\n"
        "    GpuDispatchVariant(cmd, ScaleKernel<f32, 32>, ScaleKernel::Mode::V1, 64u, buf, 3.0f);\r\n"
        "}\r\n"
        "void DrawGfxF32x4(mut MockW1CCmd cmd){\r\n"
        "    GpuDrawVariant(cmd, GfxPipe<f32x4>, GfxPipe::Quality::High, 3u, 1u, 0u, 0u, VectorSingle(1.0f, 1.0f, 1.0f, 1.0f));\r\n"
        "}\r\n"
        "void RunScaleCpuF32(in u32 n, mut Span<f32> buf, in f32 s){\r\n"
        "    GpuRunCpu(ScaleKernel<f32, 32>, n, buf, s);\r\n"
        "}\r\n"
        "void RunScaleCpuU32(in u32 n, mut Span<u32> buf, in u32 s){\r\n"
        "    GpuRunCpu(ScaleKernel<u32, 64>, n, buf, s);\r\n"
        "}\r\n"
        "void RunCompCpuI32(in u32 gx, mut Span<i32> buf, in i32 b){\r\n"
        "    GpuRunCpu(CompPipe<i32, 16>, gx, 1u, 1u, buf, b);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    list_out = out_dir / "w1c_shaders.list"
    list_res = run_adhd_compiler(compiler, ['--input', str(shaders_adhd), '--emit-shader-list', str(list_out), '-I', str(src_root)], cwd=w1c_root)
    if list_res.returncode != 0:
        raise AssertionError(f"wave1c --emit-shader-list failed:\n{list_res.stdout}\n{list_res.stderr}")
    list_text = list_out.read_text(encoding="utf-8")
    if shaders_adhd.resolve().as_posix() not in list_text:
        raise AssertionError(f"wave1c shader list missing shaders.adhd:\n{list_text}")

    ns_map = w1c_root / "namespaces.txt"
    ns_map.write_text(
        f"{shaders_adhd.resolve()}\tNWB::Impl::Wave1C\n"
        f"{consumer_adhd.resolve()}\tNWB::Impl::Wave1CConsumer\n",
        encoding="utf-8",
    )

    for inp, outp, ns in (
        (shaders_adhd, shaders_out, "NWB::Impl::Wave1C"),
        (consumer_adhd, consumer_out, "NWB::Impl::Wave1CConsumer"),
    ):
        res = run_adhd_compiler(compiler, ['--input', str(inp), '--output', str(outp), '--namespace', ns, '--namespace-map', str(ns_map), '-I', str(src_root), '--cpp-include-dir', str(out_dir), '--cpp-include-dir', str(REPO_ROOT)], cwd=w1c_root)
        if res.returncode != 0:
            raise AssertionError(f"wave1c compile failed for {inp.name}:\n{res.stdout}\n{res.stderr}")

    hdr_text = (shaders_out / "shaders.adhd.h").read_text(encoding="utf-8")
    slangi = shaders_out / "shaders.adhd.slangi"
    cs_entries = re.findall(r's_EntryName = "([^"]+)";', hdr_text)
    vs_entries = re.findall(r's_VertexEntryName = "([^"]+)";', hdr_text)
    fs_entries = re.findall(r's_FragmentEntryName = "([^"]+)";', hdr_text)
    comp_entries = re.findall(r's_ComputeEntryName = "([^"]+)";', hdr_text)
    if len(cs_entries) != 3 or len(vs_entries) != 1 or len(fs_entries) != 1 or len(comp_entries) != 1:
        raise AssertionError(f"unexpected wave1c entrypoints: cs={cs_entries}, vs={vs_entries}, fs={fs_entries}, comp={comp_entries}")
    compile_targets = [
        *(("compute", entry, ["-DMODE=1"]) for entry in cs_entries),
        ("vertex", vs_entries[0], ["-DQUALITY=high"]),
        ("fragment", fs_entries[0], ["-DQUALITY=high"]),
        ("compute", comp_entries[0], []),
    ]
    for stage, entry, defs in compile_targets:
        spv_out = shaders_out / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi, stage, entry, out_path=spv_out, emit_directly=True, profile='spirv_1_5', extra_args=['-warnings-as-errors', 'all', *defs], cwd=shaders_out, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w1c_driver.cpp"
        driver_exe = out_dir / "w1c_driver"
        driver_cpp.write_text(
            '#include "impl/w1c/shaders.adhd.h"\n'
            '#include "impl/w1c_consumer/consumer.adhd.h"\n'
            '#include "mock_w1c_cmd.h"\n'
            "#include <cassert>\n"
            "#include <cstring>\n"
            "#include <string>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::Wave1C;\n"
            "    using namespace NWB::Impl::Wave1CConsumer;\n\n"
            "    assert((ScaleKernelGpuKernel<f32, 32>::s_ThreadGroupSizeX == 32u));\n"
            "    assert((ScaleKernelGpuKernel<u32, 64>::s_ThreadGroupSizeX == 64u));\n"
            "    assert((ScaleKernelGpuKernel<u32, 64>::s_ShaderAssetId == ::Name((std::string(\"impl/w1c/shaders/\") + ScaleKernelGpuKernel<u32, 64>::s_EntryName).c_str())));\n"
            "    assert((CompPipe<i32, 16>::s_ComputeThreadGroupSizeX == 16u));\n"
            "    assert(std::strcmp(ScaleKernelGpuKernel<f32, 32>::s_EntryName, ScaleKernelGpuKernel<u32, 64>::s_EntryName) != 0);\n\n"
            "    assert(KernelVariantNoTmpl(ScaleKernelGpuKernelVariants::Mode::V1) == \"MODE=1\");\n"
            "    assert(KernelVariantWithTmpl(ScaleKernelGpuKernelVariants::Mode::V0) == \"MODE=0\");\n"
            "    assert(PipeVariantNoTmpl(GfxPipeVariants::Quality::High) == \"QUALITY=high\");\n\n"
            "    MockW1CCmd cmd;\n"
            "    ::GpuSpan<f32> fGpu(1u, 64u);\n"
            "    DispatchScaleF32(cmd, fGpu);\n"
            "    assert(cmd.boundId == (ScaleKernelGpuKernel<f32, 32>::s_ShaderAssetId));\n"
            "    assert(cmd.boundVariant == \"MODE=1\");\n"
            "    assert(cmd.dispatchX == 2u);\n\n"
            "    DrawGfxF32x4(cmd);\n"
            "    assert(cmd.boundVsId == (GfxPipe<Float4>::s_VertexShaderAssetId));\n"
            "    assert(cmd.boundFsId == (GfxPipe<Float4>::s_FragmentShaderAssetId));\n"
            "    assert(cmd.boundVariant == \"QUALITY=high\");\n"
            "    assert(cmd.drawCount == 1u);\n\n"
            "    const auto attrs = GfxPipe<Float4>::BuildVertexAttributes<MockW1CVertexAttributeDesc, MockW1CRhiFormat>(1u);\n"
            "    assert(attrs.size() == 2u);\n"
            "    assert((GfxPipe<Float4>::s_VertexStride == 32u));\n"
            "    assert(attrs[0].off == 0u && attrs[0].fmt == MockW1CRhiFormat::RGBA32_FLOAT);\n"
            "    assert(attrs[1].off == 16u && attrs[1].fmt == MockW1CRhiFormat::RG32_FLOAT);\n"
            "    assert(attrs[0].stride == 32u && attrs[1].bufIdx == 1u && !attrs[1].isInstanced);\n\n"
            "    f32 fArr[4] = { 1.0f, 2.0f, 3.0f, 4.0f };\n"
            "    RunScaleCpuF32(4u, ::Span<f32>(fArr, 4u), 2.5f);\n"
            "    assert(fArr[0] == 2.5f && fArr[1] == 5.0f && fArr[2] == 7.5f && fArr[3] == 10.0f);\n\n"
            "    u32 uArr[4] = { 2u, 4u, 6u, 8u };\n"
            "    RunScaleCpuU32(4u, ::Span<u32>(uArr, 4u), 3u);\n"
            "    assert(uArr[0] == 6u && uArr[1] == 12u && uArr[2] == 18u && uArr[3] == 24u);\n\n"
            "    i32 iArr[16] = {};\n"
            "    for(u32 i = 0u; i < 16u; ++i) iArr[i] = static_cast<i32>(i);\n"
            "    RunCompCpuI32(1u, ::Span<i32>(iArr, 16u), 10);\n"
            "    assert(iArr[0] == 10 && iArr[15] == 25);\n"
            "    NestedOffsetsGpuKernel::RunCpu(3u, ::Span<u32>(uArr, 4u));\n"
            "    assert(uArr[0] == 29u && uArr[1] == 31u && uArr[2] == 33u && uArr[3] == 24u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, shaders_out / 'shaders.adhd.cpp', consumer_out / 'consumer.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')


MOCK_RENDER_STATE_CPP = (
    "enum class MockRasterFillMode : u32{ Solid = 1u, Wireframe = 2u };\n"
    "enum class MockRasterCullMode : u32{ None = 0u, Front = 1u, Back = 2u };\n"
    "enum class MockComparisonFunc : u32{ LessOrEqual = 1u, GreaterOrEqual = 2u, Equal = 3u, NotEqual = 4u, Less = 5u, Always = 6u };\n"
    "enum class MockStencilOp : u32{ Keep = 1u, Zero = 2u, Replace = 3u, IncrementAndClamp = 4u, Invert = 5u, DecrementAndWrap = 6u };\n"
    "enum class MockBlendFactor : u32{ Zero = 0u, One = 1u, SrcAlpha = 2u, InvSrcAlpha = 3u };\n"
    "enum class MockBlendOp : u32{ Add = 1u };\n"
    "enum class MockColorMask : u8{ None = 0u, Red = 1u, Green = 2u, Blue = 4u, Alpha = 8u, All = 15u };\n"
    "struct MockStencilOpDesc final{\n"
    "    MockStencilOp failOp = MockStencilOp::Keep;\n"
    "    MockStencilOp depthFailOp = MockStencilOp::Keep;\n"
    "    MockStencilOp passOp = MockStencilOp::Keep;\n"
    "    MockComparisonFunc stencilFunc = MockComparisonFunc::Equal;\n"
    "};\n"
    "struct MockRasterState final{\n"
    "    MockRasterFillMode fillMode = MockRasterFillMode::Solid;\n"
    "    MockRasterCullMode cullMode = MockRasterCullMode::Back;\n"
    "    bool frontCounterClockwise = false;\n"
    "    bool depthClipEnable = true;\n"
    "    i32 depthBias = 0;\n"
    "    f32 depthBiasClamp = 0.0f;\n"
    "    f32 slopeScaledDepthBias = 0.0f;\n"
    "};\n"
    "struct MockDepthStencilState final{\n"
    "    bool depthTestEnable = true;\n"
    "    bool depthWriteEnable = true;\n"
    "    MockComparisonFunc depthFunc = MockComparisonFunc::LessOrEqual;\n"
    "    bool stencilEnable = false;\n"
    "    u8 stencilReadMask = 0xffu;\n"
    "    u8 stencilWriteMask = 0xffu;\n"
    "    u8 stencilRefValue = 0u;\n"
    "    bool dynamicStencilRef = false;\n"
    "    MockStencilOpDesc frontFaceStencil{};\n"
    "    MockStencilOpDesc backFaceStencil{};\n"
    "};\n"
    "struct MockBlendTarget final{\n"
    "    bool blendEnable = false;\n"
    "    MockBlendFactor srcBlend = MockBlendFactor::One;\n"
    "    MockBlendFactor destBlend = MockBlendFactor::Zero;\n"
    "    MockBlendOp blendOp = MockBlendOp::Add;\n"
    "    MockBlendFactor srcBlendAlpha = MockBlendFactor::One;\n"
    "    MockBlendFactor destBlendAlpha = MockBlendFactor::Zero;\n"
    "    MockBlendOp blendOpAlpha = MockBlendOp::Add;\n"
    "    MockColorMask colorWriteMask = MockColorMask::All;\n"
    "};\n"
    "struct MockBlendState final{\n"
    "    bool alphaToCoverageEnable = false;\n"
    "    std::array<MockBlendTarget, 8u> targets{};\n"
    "};\n"
    "struct MockRenderState final{\n"
    "    MockRasterState rasterState{};\n"
    "    MockDepthStencilState depthStencilState{};\n"
    "    MockBlendState blendState{};\n"
    "};\n"
)


def run_wave2_declarative_pipeline_state_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    w2_root = root / "w2_e2e"
    src_root = w2_root / "src"
    w2_dir = src_root / "impl" / "w2"
    out_dir = w2_root / "out"
    shaders_out = out_dir / "impl" / "w2"
    for p in (w2_dir, shaders_out):
        p.mkdir(parents=True)

    (out_dir / "mock_w2_rhi.h").write_text(
        "#pragma once\n"
        "#include <global/name.h>\n"
        "#include <global/gpu_span.h>\n"
        "#include <string>\n"
        "#include <vector>\n"
        "#include <array>\n\n"
        "enum class MockW2PrimitiveType : u32{ TriangleList = 1u, TriangleStrip = 2u };\n"
        "enum class MockW2Format : u32{ UNKNOWN = 0u, RGBA8_UNORM = 1u, RG16_FLOAT = 2u, RGBA16_FLOAT = 3u, RGBA32_FLOAT = 4u, D32 = 5u };\n\n"
        + MOCK_RENDER_STATE_CPP +
        "struct MockW2PipelineDesc final{\n"
        "    MockW2PrimitiveType primType = MockW2PrimitiveType::TriangleList;\n"
        "    u32 patchControlPoints = 0u;\n"
        "    MockRenderState renderState{};\n"
        "};\n"
        "struct MockW2MeshPipelineDesc final{\n"
        "    MockW2PrimitiveType primType = MockW2PrimitiveType::TriangleStrip;\n"
        "    MockRenderState renderState{};\n"
        "};\n"
        "struct MockW2FramebufferInfo final{\n"
        "    std::vector<MockW2Format> colorFormats;\n"
        "    MockW2Format depthFormat = MockW2Format::UNKNOWN;\n"
        "    u32 sampleCount = 1u;\n"
        "    void addColorFormat(const MockW2Format fmt){ colorFormats.push_back(fmt); }\n"
        "};\n"
        "struct MockW2VertexAttributeDesc final{\n"
        "    MockW2Format format = MockW2Format::UNKNOWN;\n"
        "    u32 bufferIndex = 0u;\n"
        "    u32 offset = 0u;\n"
        "    u32 elementStride = 0u;\n"
        "    bool isInstanced = false;\n"
        "    StringView attrName;\n"
        "    MockW2VertexAttributeDesc& setFormat(const MockW2Format f){ format = f; return *this; }\n"
        "    MockW2VertexAttributeDesc& setBufferIndex(const u32 b){ bufferIndex = b; return *this; }\n"
        "    MockW2VertexAttributeDesc& setOffset(const u32 o){ offset = o; return *this; }\n"
        "    MockW2VertexAttributeDesc& setElementStride(const u32 s){ elementStride = s; return *this; }\n"
        "    MockW2VertexAttributeDesc& setName(const StringView n){ attrName = n; return *this; }\n"
        "};\n"
        "struct MockW2HitGroup final{\n"
        "    StringView exportName;\n"
        "    bool hasClosestHit = false;\n"
        "    bool hasAnyHit = false;\n"
        "    bool hasIntersection = false;\n"
        "    bool isProcedural = false;\n"
        "};\n"
        "struct MockW2RtStateConfig final{\n"
        "    u32 maxPayloadSize = 0u;\n"
        "    u32 maxAttributeSize = 8u;\n"
        "    u32 maxRecursionDepth = 1u;\n"
        "    bool allowOpacityMicromaps = false;\n"
        "    bool allowClusterAccelerationStructures = false;\n"
        "    bool allowSpheres = false;\n"
        "    bool allowLinearSweptSpheres = false;\n"
        "    std::vector<MockW2HitGroup> hitGroups;\n"
        "    void addHitGroup(const StringView n, const bool c, const bool a, const bool i, const bool p){\n"
        "        hitGroups.push_back(MockW2HitGroup{ n, c, a, i, p });\n"
        "    }\n"
        "};\n"
        "struct MockW2Cmd final{\n"
        "    ::Name boundVsId, boundFsId, boundAsId, boundMsId, boundRgenId, boundMissId, boundChitId;\n"
        "    u64 boundGfxKey = 0u, boundMeshKey = 0u, boundRtKey = 0u;\n"
        "    u32 drawCount = 0u, meshCount = 0u, rtCount = 0u;\n"
        "    void bindGraphicsPipeline(const ::Name vs, const ::Name fs, const ::StringView, const ::u64 sk){\n"
        "        boundVsId = vs; boundFsId = fs; boundGfxKey = sk;\n"
        "    }\n"
        "    void bindMeshletPipeline(const ::Name asId, const ::Name ms, const ::Name fs, const ::StringView, const ::u64 sk){\n"
        "        boundAsId = asId; boundMsId = ms; boundFsId = fs; boundMeshKey = sk;\n"
        "    }\n"
        "    void bindRayTracingPipeline(const ::Name rg, const ::Name mi, const ::Name ch, const ::Name, const ::Name, const ::Name, const ::StringView, const ::u64 sk){\n"
        "        boundRgenId = rg; boundMissId = mi; boundChitId = ch; boundRtKey = sk;\n"
        "    }\n"
        "    template<typename P>\n"
        "    void bindDeclaredGraphicsPipeline(const ::StringView v){\n"
        "        ::Name f;\n"
        "        if constexpr (P::s_HasFragmentStage) f = P::s_FragmentShaderAssetId;\n"
        "        bindGraphicsPipeline(P::s_VertexShaderAssetId, f, v, P::s_StateKey);\n"
        "    }\n"
        "    template<typename P>\n"
        "    void bindDeclaredMeshletPipeline(const ::StringView v){\n"
        "        ::Name a;\n"
        "        if constexpr (P::s_HasAmplificationStage) a = P::s_AmplificationShaderAssetId;\n"
        "        ::Name f;\n"
        "        if constexpr (P::s_HasFragmentStage) f = P::s_FragmentShaderAssetId;\n"
        "        bindMeshletPipeline(a, P::s_MeshShaderAssetId, f, v, P::s_StateKey);\n"
        "    }\n"
        "    template<typename P>\n"
        "    void bindDeclaredRayTracingPipeline(const ::StringView v){\n"
        "        ::Name mi, ch, ah, isect, cb;\n"
        "        if constexpr (P::s_HasMissStage) mi = P::s_MissShaderAssetId;\n"
        "        if constexpr (P::s_HasClosestHitStage) ch = P::s_ClosesthitShaderAssetId;\n"
        "        if constexpr (P::s_HasAnyHitStage) ah = P::s_AnyhitShaderAssetId;\n"
        "        if constexpr (P::s_HasIntersectionStage) isect = P::s_IntersectionShaderAssetId;\n"
        "        if constexpr (P::s_HasCallableStage) cb = P::s_CallableShaderAssetId;\n"
        "        bindRayTracingPipeline(P::s_RaygenerationShaderAssetId, mi, ch, ah, isect, cb, v, P::s_StateKey);\n"
        "    }\n"
        "    ::b8 lastBindSucceeded()const{ return true; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){}\n"
        "    void draw(u32, u32, u32, u32){ ++drawCount; }\n"
        "    void dispatchMesh(u32, u32, u32){ ++meshCount; }\n"
        "    void dispatchRays(u32, u32, u32){ ++rtCount; }\n"
        "};\n",
        encoding="utf-8",
    )

    pipes_adhd = w2_dir / "pipes.adhd"
    pipes_adhd.write_text(
        "class W2VertIn{\r\n"
        "    [semantic(\"POSITION\")] public f32x4u pos;\r\n"
        "    [semantic(\"NORMAL\"), vertex_format(\"RGBA16_FLOAT\")] public f32x4u normal;\r\n"
        "    [semantic(\"COLOR0\"), vertex_format(\"RGBA16_FLOAT\")] public f32x4u color;\r\n"
        "    [semantic(\"INST_TRANSFORM\"), vertex_stream(1u), vertex_instanced] public f32x4u inst;\r\n"
        "}\r\n"
        "class W2VertOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "    [semantic(\"COLOR0\")] public f32x4u color = f32x4u(0.0f);\r\n"
        "}\r\n"
        "class W2MeshPrim{\r\n"
        "    [semantic(\"SV_PrimitiveID\")] public u32 primId = 0u;\r\n"
        "}\r\n"
        "class W2ProcAttr{\r\n"
        "    public f32x4 data = f32x4(0.0f);\r\n"
        "}\r\n"
        "class W2RayPayload{\r\n"
        "    public f32x4 color = f32x4(0.0f);\r\n"
        "    public u32 hitKind = 0u;\r\n"
        "    public u32 p0 = 0u;\r\n"
        "    public u32 p1 = 0u;\r\n"
        "    public u32 p2 = 0u;\r\n"
        "}\r\n"
        "[\r\n"
        "    topology(\"TriangleStrip\"),\r\n"
        "    raster(fill = \"Wireframe\", cull = \"Front\", front_ccw = true, depth_clip = false, depth_bias = -3, slope_scaled_depth_bias = 0.5f, depth_bias_clamp = 0.125f),\r\n"
        "    depth_stencil(test = true, write = false, func = \"GreaterOrEqual\", stencil = true, stencil_read_mask = 0xAAu, stencil_write_mask = 0x55u, stencil_ref = 3u, dynamic_stencil_ref = true, front_fail = \"Keep\", front_depth_fail = \"IncrementAndClamp\", front_pass = \"Replace\", front_func = \"Equal\", back_fail = \"Zero\", back_depth_fail = \"DecrementAndWrap\", back_pass = \"Invert\", back_func = \"NotEqual\"),\r\n"
        "    blend(target = 0u, enable = true, src = \"SrcAlpha\", dst = \"InvSrcAlpha\", op = \"Add\", src_alpha = \"One\", dst_alpha = \"Zero\", op_alpha = \"Add\", mask = \"Red|Blue\", alpha_to_coverage = true),\r\n"
        "    blend(target = 1u, enable = false, mask = \"All\"),\r\n"
        "    rt_formats(\"RGBA16_FLOAT\", \"RG16_FLOAT\"),\r\n"
        "    depth_format(\"D32\"),\r\n"
        "    sample_count(4u)\r\n"
        "]\r\n"
        "class W2GfxPipe{\r\n"
        "    public W2VertOut vertex(in W2VertIn v, in f32 gain){\r\n"
        "        W2VertOut o;\r\n"
        "        o.svPos = f32x4(v.pos.x * gain, v.pos.y, v.pos.z, 1.0f);\r\n"
        "        o.color = f32x4u(VectorSingle(v.color) + VectorSingle(v.inst));\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(in W2VertOut v){\r\n"
        "        return f32x4(v.color.x, v.color.y, v.color.z, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n"
        "[\r\n"
        "    raster(cull = \"None\"),\r\n"
        "    depth_stencil(test = true, write = true, func = \"LessOrEqual\"),\r\n"
        "    blend(enable = true, src = \"One\", dst = \"One\", op = \"Add\"),\r\n"
        "    rt_formats(\"RGBA8_UNORM\")\r\n"
        "]\r\n"
        "class W2MeshPipe{\r\n"
        "    [numthreads(1, 1, 1)]\r\n"
        "    public void mesh(in f32 s, out OutputVertices<W2VertOut, 3u> verts, out OutputIndices<u32x3u, 1u> tris, out OutputPrimitives<W2MeshPrim, 1u> prims){\r\n"
        "        SetMeshOutputCounts(3u, 1u);\r\n"
        "        verts[0u].svPos = f32x4(s, 0.0f, 0.0f, 1.0f);\r\n"
        "        tris[0u] = u32x3u(0u, 1u, 2u);\r\n"
        "        prims[0u].primId = 0u;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(in W2VertOut v){\r\n"
        "        return v.svPos;\r\n"
        "    }\r\n"
        "}\r\n"
        "[\r\n"
        "    ray_tracing(max_recursion_depth = 3u, allow_opacity_micromaps = true),\r\n"
        "    ray_hit_group(name = \"Primary\", closest_hit = true, any_hit = true),\r\n"
        "    ray_hit_group(name = \"Proc\", closest_hit = true, intersection = true)\r\n"
        "]\r\n"
        "class W2RtPipe{\r\n"
        "    public void raygeneration(in GpuAccelStruct tlas, mut GpuRWTexture2D<f32x4> outImg){\r\n"
        "        outImg[u32x2u(0u, 0u)] = f32x4(1.0f);\r\n"
        "    }\r\n"
        "    public void miss(mut W2RayPayload payload){\r\n"
        "        payload.color = f32x4(0.0f);\r\n"
        "    }\r\n"
        "    public void closesthit(mut W2RayPayload payload, in BuiltInTriangleIntersectionAttributes attr){\r\n"
        "        payload.color = f32x4(attr.barycentrics.x, attr.barycentrics.y, 0.0f, 1.0f);\r\n"
        "    }\r\n"
        "    public void anyhit(mut W2RayPayload payload, in BuiltInTriangleIntersectionAttributes attr){}\r\n"
        "    public void intersection(){\r\n"
        "        W2ProcAttr attr;\r\n"
        "        if(InstanceIndex() > 0u){\r\n"
        "            ReportHit(RayTMin() + 0.5f, 0u, attr);\r\n"
        "        }\r\n"
        "    }\r\n"
        "}\r\n"
        "[cpp_header(\"mock_w2_rhi.h\"), cpp_name(\"::MockW2Cmd\")]\r\n"
        "extern class MockW2Cmd{\r\n"
        "    void bindGraphicsPipeline(in Name vs, in Name fs, in StringView v, in u64 sk);\r\n"
        "    void bindMeshletPipeline(in Name asId, in Name ms, in Name fs, in StringView v, in u64 sk);\r\n"
        "    void bindRayTracingPipeline(in Name rg, in Name mi, in Name ch, in Name ah, in Name isect, in Name cb, in StringView v, in u64 sk);\r\n"
        "    void declareKernelResources<B>(in B b);\r\n"
        "    void setPushConstants<P>(in P p);\r\n"
        "    void draw(in u32 vc, in u32 ic, in u32 fv, in u32 fi);\r\n"
        "    void dispatchMesh(in u32 x, in u32 y, in u32 z);\r\n"
        "    void dispatchRays(in u32 w, in u32 h, in u32 d);\r\n"
        "}\r\n"
        "void DispatchAll(mut MockW2Cmd cmd, in GpuAccelStruct tlas, mut GpuRWTexture2D<f32x4> rtOut){\r\n"
        "    GpuDraw(cmd, W2GfxPipe, 4u, 2u, 0u, 0u, 1.5f);\r\n"
        "    GpuDispatchMesh(cmd, W2MeshPipe, 2u, 1u, 1u, 2.0f);\r\n"
        "    GpuDispatchRays(cmd, W2RtPipe, 16u, 8u, 1u, tlas, rtOut);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    list_out = out_dir / "w2_shaders.list"
    list_res = run_adhd_compiler(compiler, ['--input', str(pipes_adhd), '--emit-shader-list', str(list_out), '-I', str(src_root)], cwd=w2_root)
    if list_res.returncode != 0 or pipes_adhd.resolve().as_posix() not in list_out.read_text(encoding="utf-8"):
        raise AssertionError(f"wave2 --emit-shader-list failed:\n{list_res.stdout}\n{list_res.stderr}")

    comp_res = run_adhd_compiler(compiler, ['--input', str(pipes_adhd), '--output', str(shaders_out), '--namespace', 'NWB::Impl::Wave2', '-I', str(src_root), '--cpp-include-dir', str(out_dir), '--cpp-include-dir', str(REPO_ROOT)], cwd=w2_root)
    if comp_res.returncode != 0:
        raise AssertionError(f"wave2 compile failed:\n{comp_res.stdout}\n{comp_res.stderr}")

    slangi = shaders_out / "pipes.adhd.slangi"
    for stage, entry in (
        ("vertex", "W2GfxPipe_vertex"),
        ("fragment", "W2GfxPipe_fragment"),
        ("mesh", "W2MeshPipe_mesh"),
        ("fragment", "W2MeshPipe_fragment"),
        ("raygeneration", "W2RtPipe_raygeneration"),
        ("miss", "W2RtPipe_miss"),
        ("closesthit", "W2RtPipe_closesthit"),
        ("anyhit", "W2RtPipe_anyhit"),
        ("intersection", "W2RtPipe_intersection"),
    ):
        spv_out = shaders_out / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi, stage, entry, out_path=spv_out, emit_directly=True, profile='spirv_1_5', cwd=shaders_out, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w2_driver.cpp"
        driver_exe = out_dir / "w2_driver"
        driver_cpp.write_text(
            '#include "impl/w2/pipes.adhd.h"\n'
            '#include "mock_w2_rhi.h"\n'
            "#include <cassert>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::Wave2;\n"
            "    static_assert(W2GfxPipe::s_HasDeclaredPipelineState);\n"
            "    static_assert(W2GfxPipe::s_HasDeclaredFramebufferInfo);\n"
            "    static_assert(W2GfxPipe::s_StateKey != 0ull);\n"
            "    static_assert(W2MeshPipe::s_HasDeclaredPipelineState);\n"
            "    static_assert(W2MeshPipe::s_StateKey != 0ull);\n"
            "    static_assert(W2RtPipe::s_HasDeclaredPipelineState);\n"
            "    static_assert(W2RtPipe::s_StateKey != 0ull);\n"
            "    static_assert(W2GfxPipe::s_StateKey != W2MeshPipe::s_StateKey);\n"
            "    static_assert(W2GfxPipe::s_StateKey != W2RtPipe::s_StateKey);\n\n"
            "    const auto rs = W2GfxPipe::BuildRenderState<MockRenderState>();\n"
            "    assert(rs.rasterState.fillMode == MockRasterFillMode::Wireframe);\n"
            "    assert(rs.rasterState.cullMode == MockRasterCullMode::Front);\n"
            "    assert(rs.rasterState.frontCounterClockwise);\n"
            "    assert(!rs.rasterState.depthClipEnable);\n"
            "    assert(rs.rasterState.depthBias == -3);\n"
            "    assert(rs.depthStencilState.depthTestEnable && !rs.depthStencilState.depthWriteEnable);\n"
            "    assert(rs.depthStencilState.depthFunc == MockComparisonFunc::GreaterOrEqual);\n"
            "    assert(rs.depthStencilState.stencilEnable && rs.depthStencilState.dynamicStencilRef);\n"
            "    assert(rs.depthStencilState.stencilReadMask == 0xAAu && rs.depthStencilState.stencilWriteMask == 0x55u && rs.depthStencilState.stencilRefValue == 3u);\n"
            "    assert(rs.depthStencilState.frontFaceStencil.depthFailOp == MockStencilOp::IncrementAndClamp);\n"
            "    assert(rs.depthStencilState.frontFaceStencil.passOp == MockStencilOp::Replace);\n"
            "    assert(rs.depthStencilState.backFaceStencil.failOp == MockStencilOp::Zero);\n"
            "    assert(rs.depthStencilState.backFaceStencil.passOp == MockStencilOp::Invert);\n"
            "    assert(rs.blendState.alphaToCoverageEnable);\n"
            "    assert(rs.blendState.targets[0].blendEnable);\n"
            "    assert(rs.blendState.targets[0].srcBlend == MockBlendFactor::SrcAlpha);\n"
            "    assert(rs.blendState.targets[0].destBlend == MockBlendFactor::InvSrcAlpha);\n"
            "    assert(static_cast<u8>(rs.blendState.targets[0].colorWriteMask) == 5u);\n"
            "    assert(!rs.blendState.targets[1].blendEnable);\n\n"
            "    const auto desc = W2GfxPipe::BuildPipelineDesc<MockW2PipelineDesc>();\n"
            "    assert(desc.primType == MockW2PrimitiveType::TriangleStrip);\n"
            "    assert(desc.patchControlPoints == 0u);\n\n"
            "    const auto mesh = W2MeshPipe::BuildPipelineDesc<MockW2MeshPipelineDesc>();\n"
            "    assert(mesh.primType == MockW2PrimitiveType::TriangleList);\n"
            "    assert(mesh.renderState.blendState.targets[0].blendEnable);\n\n"
            "    const auto fb = W2GfxPipe::BuildFramebufferInfo<MockW2FramebufferInfo>();\n"
            "    assert(fb.colorFormats.size() == 2u);\n"
            "    assert(fb.colorFormats[0] == MockW2Format::RGBA16_FLOAT);\n"
            "    assert(fb.colorFormats[1] == MockW2Format::RG16_FLOAT);\n"
            "    assert(fb.depthFormat == MockW2Format::D32);\n"
            "    assert(fb.sampleCount == 4u);\n\n"
            "    const auto attrs = W2GfxPipe::BuildVertexAttributes<MockW2VertexAttributeDesc, MockW2Format>(0u);\n"
            "    assert(attrs.size() == 4u);\n"
            "    assert(attrs[0].offset == 0u && attrs[0].elementStride == 32u && attrs[0].bufferIndex == 0u && !attrs[0].isInstanced);\n"
            "    assert(attrs[1].format == MockW2Format::RGBA16_FLOAT && attrs[1].offset == 16u && attrs[1].elementStride == 32u && attrs[1].bufferIndex == 0u);\n"
            "    assert(attrs[2].format == MockW2Format::RGBA16_FLOAT && attrs[2].offset == 24u && attrs[2].elementStride == 32u && attrs[2].bufferIndex == 0u);\n"
            "    assert(attrs[3].format == MockW2Format::RGBA32_FLOAT && attrs[3].offset == 0u && attrs[3].elementStride == 16u && attrs[3].bufferIndex == 1u && attrs[3].isInstanced);\n\n"
            "    const auto rtCfg = W2RtPipe::BuildRayTracingStateConfig<MockW2RtStateConfig>();\n"
            "    assert(rtCfg.maxPayloadSize == 32u);\n"
            "    assert(rtCfg.maxAttributeSize == 16u);\n"
            "    assert(rtCfg.maxRecursionDepth == 3u);\n"
            "    assert(rtCfg.allowOpacityMicromaps);\n"
            "    assert(rtCfg.hitGroups.size() == 2u);\n"
            "    assert(rtCfg.hitGroups[0].exportName == \"Primary\" && rtCfg.hitGroups[0].hasClosestHit && rtCfg.hitGroups[0].hasAnyHit && !rtCfg.hitGroups[0].isProcedural);\n"
            "    assert(rtCfg.hitGroups[1].exportName == \"Proc\" && rtCfg.hitGroups[1].hasClosestHit && rtCfg.hitGroups[1].hasIntersection && rtCfg.hitGroups[1].isProcedural);\n\n"
            "    MockW2Cmd cmd;\n"
            "    ::GpuAccelStruct tlas(9u);\n"
            "    ::GpuRWTexture2D<Float4> rtOut(10u);\n"
            "    DispatchAll(cmd, tlas, rtOut);\n"
            "    assert(cmd.drawCount == 1u && cmd.boundGfxKey == W2GfxPipe::s_StateKey);\n"
            "    assert(cmd.meshCount == 1u && cmd.boundMeshKey == W2MeshPipe::s_StateKey);\n"
            "    assert(cmd.rtCount == 1u && cmd.boundRtKey == W2RtPipe::s_StateKey);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, shaders_out / 'pipes.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')

        incomplete_cpp = out_dir / "incomplete_graphics_descriptor.cpp"
        incomplete_cpp.write_text(
            '#include "impl/w2/pipes.adhd.h"\n'
            '#include "mock_w2_rhi.h"\n'
            "auto desc = NWB::Impl::Wave2::W2GfxPipe::BuildPipelineDesc<MockW2MeshPipelineDesc>();\n",
            encoding="utf-8",
        )
        result = run_subprocess_captured(
            [clang_exe, *clang_cpp_common_flags(clang_exe, REPO_ROOT, out_dir), "-fsyntax-only", str(incomplete_cpp)],
            cwd=out_dir,
        )
        if result.returncode == 0 or "patchControlPoints" not in result.stderr:
            raise AssertionError(f"expected the graphics descriptor to require patchControlPoints:\n{result.stderr}")


def run_wave3a_raytracing_intrinsics_and_indirect_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    w3a_root = root / "wave3a_rt"
    src_root = w3a_root / "src" / "impl" / "w3a"
    out_dir = w3a_root / "out"
    shaders_out = out_dir / "impl" / "w3a"
    src_root.mkdir(parents=True)
    shaders_out.mkdir(parents=True)

    mock_h = out_dir / "mock_w3a_rhi.h"
    mock_h.write_text(
        "#pragma once\n"
        "#include <global/name.h>\n"
        "#include <global/gpu_span.h>\n"
        "struct MockW3ACmd final{\n"
        "    ::Name boundRgen, boundMiss, boundChit, boundAhit, boundIsect, boundCall;\n"
        "    ::u64 boundKey = 0u;\n"
        "    ::u32 rtCount = 0u;\n"
        "    ::u32 rtIndirectCount = 0u;\n"
        "    ::u32 lastIndirectBufId = 0u;\n"
        "    ::u32 lastIndirectOffset = 0u;\n"
        "    void bindRayTracingPipeline(const ::Name rg, const ::Name mi, const ::Name ch, const ::Name ah, const ::Name is, const ::Name cb, const ::StringView, const ::u64 sk){\n"
        "        boundRgen = rg; boundMiss = mi; boundChit = ch; boundAhit = ah; boundIsect = is; boundCall = cb; boundKey = sk;\n"
        "    }\n"
        "    template<typename P>\n"
        "    void bindDeclaredRayTracingPipeline(const ::StringView v){\n"
        "        ::Name mi, ch, ah, is, cb;\n"
        "        if constexpr (P::s_HasMissStage) mi = P::s_MissShaderAssetId;\n"
        "        if constexpr (P::s_HasClosestHitStage) ch = P::s_ClosesthitShaderAssetId;\n"
        "        if constexpr (P::s_HasAnyHitStage) ah = P::s_AnyhitShaderAssetId;\n"
        "        if constexpr (P::s_HasIntersectionStage) is = P::s_IntersectionShaderAssetId;\n"
        "        if constexpr (P::s_HasCallableStage) cb = P::s_CallableShaderAssetId;\n"
        "        bindRayTracingPipeline(P::s_RaygenerationShaderAssetId, mi, ch, ah, is, cb, v, P::s_StateKey);\n"
        "    }\n"
        "    ::b8 lastBindSucceeded()const{ return true; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
        "    template<usize N, typename I>\n"
        "    I declareKernelResourcesWithIndirect(const ::GpuResourceBindings<N>&, const I& ib){ return ib; }\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){}\n"
        "    void dispatchRays(::u32, ::u32, ::u32){ ++rtCount; }\n"
        "    void dispatchRaysIndirect(const ::GpuRawBuffer& buf, const ::u32 offsetBytes){\n"
        "        ++rtIndirectCount; lastIndirectBufId = buf.slot; lastIndirectOffset = offsetBytes;\n"
        "    }\n"
        "};\n",
        encoding="utf-8",
    )

    rt_adhd = src_root / "rt_wave3a.adhd"
    rt_adhd.write_text(
        "class W3APayload{\r\n"
        "    public f32x4 color = f32x4(0.0f);\r\n"
        "}\r\n"
        "class W3ACallData{\r\n"
        "    public f32x4 tint = f32x4(1.0f);\r\n"
        "}\r\n"
        "class W3AProcAttr{\r\n"
        "    public f32x2u uv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "[\r\n"
        "    ray_tracing(max_recursion_depth = 2u)\r\n"
        "]\r\n"
        "class W3ARtPipe{\r\n"
        "    public void raygeneration(in GpuAccelStruct tlas, mut GpuRWTexture2D<f32x4> outImg, in f32 gain){\r\n"
        "        const u32x3u idx = DispatchRaysIndex();\r\n"
        "        const u32x3u dims = DispatchRaysDimensions();\r\n"
        "        RayDesc ray;\r\n"
        "        ray.Origin = f32x3u(0.0f, 0.0f, 0.0f);\r\n"
        "        ray.Direction = f32x3u(0.0f, 0.0f, 1.0f);\r\n"
        "        ray.TMin = 0.001f;\r\n"
        "        ray.TMax = 100.0f;\r\n"
        "        W3APayload p;\r\n"
        "        TraceRay(tlas.get(), RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES, 0xFFu, 0u, 1u, 0u, ray, p);\r\n"
        "        HitObject h = HitObject::MakeNop();\r\n"
        "        h = HitObject::TraceRay(tlas.get(), RAY_FLAG_NONE, 0xFFu, 0u, 1u, 0u, ray, p);\r\n"
        "        ReorderThread(h, 1u, 1u);\r\n"
        "        if(h.IsHit()){\r\n"
        "            const BuiltInTriangleIntersectionAttributes tri = h.GetAttributes<BuiltInTriangleIntersectionAttributes>();\r\n"
        "            const f32x3x4u m = h.GetObjectToWorld3x4();\r\n"
        "            const f32 tMin = h.GetRayTMin();\r\n"
        "            const f32 tCur = h.GetRayTCurrent();\r\n"
        "            HitObject::Invoke(tlas.get(), h, p);\r\n"
        "            p.color = f32x4(VectorSingle(p.color) + VectorSingle(tri.barycentrics.x, m[0].x + tCur, tMin, gain));\r\n"
        "        }\r\n"
        "        else{\r\n"
        "            p.color = f32x4(cast<f32>(idx.x), cast<f32>(dims.y), 0.0f, 1.0f);\r\n"
        "        }\r\n"
        "        outImg[u32x2u(idx.x, idx.y)] = p.color;\r\n"
        "    }\r\n"
        "    public void miss(mut W3APayload payload){\r\n"
        "        const f32x3u dir = WorldRayDirection();\r\n"
        "        payload.color = f32x4(dir.x, dir.y, dir.z, 1.0f);\r\n"
        "    }\r\n"
        "    public void closesthit(mut W3APayload payload, in BuiltInTriangleIntersectionAttributes attr){\r\n"
        "        const f32x3x4u o2w = ObjectToWorld3x4();\r\n"
        "        W3ACallData cd;\r\n"
        "        CallShader(0u, cd);\r\n"
        "        const u32 hk = HitKind();\r\n"
        "        payload.color = f32x4(o2w[0].x, attr.barycentrics.x, cd.tint.x, cast<f32>(hk));\r\n"
        "    }\r\n"
        "    public void anyhit(mut W3APayload payload, in BuiltInTriangleIntersectionAttributes attr){\r\n"
        "        if(HitKind() == HIT_KIND_TRIANGLE_BACK_FACE && PrimitiveIndex() == 0u){\r\n"
        "            IgnoreHit();\r\n"
        "        }\r\n"
        "        if(WorldRayOrigin().x > 100.0f){\r\n"
        "            AcceptHitAndEndSearch();\r\n"
        "        }\r\n"
        "    }\r\n"
        "    public void intersection(){\r\n"
        "        W3AProcAttr attr;\r\n"
        "        attr.uv = f32x2u(ObjectRayOrigin().x, WorldRayOrigin().y);\r\n"
        "        if(InstanceIndex() > 0u){\r\n"
        "            ReportHit(RayTMin() + 0.5f, 0u, attr);\r\n"
        "        }\r\n"
        "    }\r\n"
        "    public void callable(mut W3ACallData data){\r\n"
        "        const u32x3u idx = DispatchRaysIndex();\r\n"
        "        data.tint = f32x4(cast<f32>(idx.x), 0.5f, 0.25f, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n"
        "[cpp_header(\"mock_w3a_rhi.h\"), cpp_name(\"::MockW3ACmd\")]\r\n"
        "extern class MockW3ACmd{\r\n"
        "    void bindRayTracingPipeline(in Name rg, in Name mi, in Name ch, in Name ah, in Name isect, in Name cb, in StringView v, in u64 sk);\r\n"
        "    void declareKernelResources<B>(in B b);\r\n"
        "    I declareKernelResourcesWithIndirect<B, I>(in B b, in I ib);\r\n"
        "    void setPushConstants<P>(in P p);\r\n"
        "    void dispatchRays(in u32 w, in u32 h, in u32 d);\r\n"
        "    void dispatchRaysIndirect(in GpuRawBuffer buf, in u32 off);\r\n"
        "}\r\n"
        "void DispatchW3A(mut MockW3ACmd cmd, in GpuRawBuffer ibuf, in GpuAccelStruct tlas, mut GpuRWTexture2D<f32x4> rtOut){\r\n"
        "    GpuDispatchRays(cmd, W3ARtPipe, 8u, 4u, 1u, tlas, rtOut, 1.0f);\r\n"
        "    GpuDispatchRaysIndirect(cmd, W3ARtPipe, ibuf, 64u, tlas, rtOut, 2.0f);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    comp_res = run_adhd_compiler(compiler, ['--input', str(rt_adhd), '--output', str(shaders_out), '--namespace', 'NWB::Impl::Wave3A', '-I', str(w3a_root / 'src'), '--cpp-include-dir', str(out_dir), '--cpp-include-dir', str(REPO_ROOT)], cwd=w3a_root)
    if comp_res.returncode != 0:
        raise AssertionError(f"wave3a compile failed:\n{comp_res.stdout}\n{comp_res.stderr}")

    slangi = shaders_out / "rt_wave3a.adhd.slangi"
    slangc_caps = [
        "-capability", "spvRayQueryKHR",
        "-capability", "SPV_KHR_non_semantic_info",
        "-capability", "SPV_GOOGLE_user_type",
        "-capability", "spvDerivativeControl",
        "-capability", "spvImageQuery",
        "-capability", "spvImageGatherExtended",
        "-capability", "spvSparseResidency",
        "-capability", "spvMinLod",
        "-capability", "spvFragmentFullyCoveredEXT",
    ]
    for stage, entry in (
        ("raygeneration", "W3ARtPipe_raygeneration"),
        ("miss", "W3ARtPipe_miss"),
        ("closesthit", "W3ARtPipe_closesthit"),
        ("anyhit", "W3ARtPipe_anyhit"),
        ("intersection", "W3ARtPipe_intersection"),
        ("callable", "W3ARtPipe_callable"),
    ):
        spv_out = shaders_out / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi, stage, entry, out_path=spv_out, emit_directly=True, profile='spirv_1_5', extra_args=['-warnings-as-errors', 'all', *slangc_caps], cwd=shaders_out, validate=False)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w3a_driver.cpp"
        driver_exe = out_dir / "w3a_driver"
        driver_cpp.write_text(
            '#include "impl/w3a/rt_wave3a.adhd.h"\n'
            '#include "mock_w3a_rhi.h"\n'
            "#include <cassert>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::Wave3A;\n"
            "    MockW3ACmd cmd;\n"
            "    ::GpuRawBuffer ibuf(99u);\n"
            "    ::GpuAccelStruct tlas(9u);\n"
            "    ::GpuRWTexture2D<Float4> rtOut(10u);\n"
            "    DispatchW3A(cmd, ibuf, tlas, rtOut);\n"
            "    assert(cmd.rtCount == 1u);\n"
            "    assert(cmd.rtIndirectCount == 1u);\n"
            "    assert(cmd.lastIndirectBufId == 99u);\n"
            "    assert(cmd.lastIndirectOffset == 64u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, shaders_out / 'rt_wave3a.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')


def run_wave3b_mesh_amp_perprimitive_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    w3b_root = root / "wave3b_mesh_amp"
    src_root = w3b_root / "src" / "impl" / "w3b"
    out_dir = w3b_root / "out"
    shaders_out = out_dir / "impl" / "w3b"
    src_root.mkdir(parents=True)
    shaders_out.mkdir(parents=True)

    mock_h = out_dir / "mock_w3b_rhi.h"
    mock_h.write_text(
        "#pragma once\n"
        "#include <global/name.h>\n"
        "#include <global/gpu_span.h>\n"
        "struct MockW3BCmd final{\n"
        "    ::Name boundAmp, boundMesh, boundFrag;\n"
        "    ::u64 boundKey = 0u;\n"
        "    ::u32 meshCount = 0u;\n"
        "    ::u32 lastGx = 0u, lastGy = 0u, lastGz = 0u;\n"
        "    ::u32 lastPushSize = 0u;\n"
        "    void bindMeshletPipeline(const ::Name asId, const ::Name msId, const ::Name fsId, const ::StringView, const ::u64 sk){\n"
        "        boundAmp = asId; boundMesh = msId; boundFrag = fsId; boundKey = sk;\n"
        "    }\n"
        "    template<typename P>\n"
        "    void bindDeclaredMeshletPipeline(const ::StringView v){\n"
        "        ::Name a, f;\n"
        "        if constexpr (P::s_HasAmplificationStage) a = P::s_AmplificationShaderAssetId;\n"
        "        if constexpr (P::s_HasFragmentStage) f = P::s_FragmentShaderAssetId;\n"
        "        bindMeshletPipeline(a, P::s_MeshShaderAssetId, f, v, P::s_StateKey);\n"
        "    }\n"
        "    ::b8 lastBindSucceeded()const{ return true; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){ lastPushSize = static_cast<::u32>(sizeof(P)); }\n"
        "    void dispatchMesh(const ::u32 gx, const ::u32 gy, const ::u32 gz){\n"
        "        ++meshCount; lastGx = gx; lastGy = gy; lastGz = gz;\n"
        "    }\n"
        "};\n",
        encoding="utf-8",
    )

    mesh_adhd = src_root / "mesh_wave3b.adhd"
    mesh_adhd.write_text(
        "class Wave3BMeshUniforms{\r\n"
        "    public f32 scale = 2.0f;\r\n"
        "}\r\n"
        "class Wave3BMeshPayload{\r\n"
        "    public u32 meshletBase = 0u;\r\n"
        "    public f32 ampWeight = 1.0f;\r\n"
        "}\r\n"
        "class Wave3BVertOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 pos = f32x4(0.0f);\r\n"
        "    public f32x2u uv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "class Wave3BPrimOut{\r\n"
        "    [semantic(\"SV_PrimitiveID\")] public u32 primId = 0u;\r\n"
        "    public u32 matId = 0u;\r\n"
        "    public f32x4 tint = f32x4(1.0f);\r\n"
        "}\r\n"
        "class Wave3BMeshPrimPipe{\r\n"
        "    [numthreads(4, 1, 1)]\r\n"
        "    public void amplification(in Wave3BMeshUniforms u){\r\n"
        "        const u32 gid = GpuGroupId();\r\n"
        "        const u32 lidx = GpuLocalIndex();\r\n"
        "        Wave3BMeshPayload pay;\r\n"
        "        pay.meshletBase = gid * 4u + lidx;\r\n"
        "        pay.ampWeight = u.scale;\r\n"
        "        DispatchMesh(1u, 1u, 1u, pay);\r\n"
        "    }\r\n"
        "    [numthreads(4, 1, 1)]\r\n"
        "    public void mesh(\r\n"
        "        in Wave3BMeshPayload pay,\r\n"
        "        out OutputPrimitives<Wave3BPrimOut, 1> prims,\r\n"
        "        out OutputVertices<Wave3BVertOut, 3> verts,\r\n"
        "        out OutputIndices<u32x3u, 1> tris,\r\n"
        "        in Wave3BMeshUniforms u\r\n"
        "    ){\r\n"
        "        const u32 lidx = GpuLocalIndex();\r\n"
        "        const u32 gid = GpuGroupId();\r\n"
        "        const u32 gidx = GpuGroupIndex();\r\n"
        "        SetMeshOutputCounts(3u, 1u);\r\n"
        "        if(lidx < 3u){\r\n"
        "            verts[lidx].pos = f32x4(cast<f32>(lidx), cast<f32>(gid + gidx) * 0.0f, 0.0f, 1.0f);\r\n"
        "            verts[lidx].uv = f32x2u(cast<f32>(lidx), pay.ampWeight * u.scale);\r\n"
        "        }\r\n"
        "        if(lidx == 0u){\r\n"
        "            tris[0u] = u32x3u(0u, 1u, 2u);\r\n"
        "            prims[0u].primId = pay.meshletBase;\r\n"
        "            prims[0u].matId = pay.meshletBase + 7u;\r\n"
        "            prims[0u].tint = f32x4(1.0f, 0.5f, 0.25f, 1.0f);\r\n"
        "        }\r\n"
        "    }\r\n"
        "    public f32x4 fragment(in Wave3BVertOut v, in Wave3BPrimOut p, in Wave3BMeshUniforms u){\r\n"
        "        return f32x4(VectorSingle(p.tint) * VectorSingle(v.uv.x + cast<f32>(p.primId + p.matId) * u.scale));\r\n"
        "    }\r\n"
        "}\r\n"
        "class Wave3BImplicitPrimPipe{\r\n"
        "    [numthreads(1, 1, 1)]\r\n"
        "    public void mesh(out OutputPrimitives<Wave3BPrimOut, 1> prims, out OutputVertices<Wave3BVertOut, 3> verts, out OutputIndices<u32x3u, 1> tris){\r\n"
        "        SetMeshOutputCounts(3u, 1u);\r\n"
        "        verts[0u].pos = f32x4(0.0f, 0.0f, 0.0f, 1.0f); verts[0u].uv = f32x2u(0.0f, 0.0f);\r\n"
        "        verts[1u].pos = f32x4(1.0f, 0.0f, 0.0f, 1.0f); verts[1u].uv = f32x2u(1.0f, 0.0f);\r\n"
        "        verts[2u].pos = f32x4(0.0f, 1.0f, 0.0f, 1.0f); verts[2u].uv = f32x2u(0.0f, 1.0f);\r\n"
        "        tris[0u] = u32x3u(0u, 1u, 2u);\r\n"
        "        prims[0u].primId = 1u;\r\n"
        "        prims[0u].matId = 2u;\r\n"
        "        prims[0u].tint = f32x4(1.0f);\r\n"
        "    }\r\n"
        "    public f32x4 fragment(in Wave3BVertOut v, in Wave3BPrimOut p){\r\n"
        "        return f32x4(VectorSingle(p.tint) * VectorSingle(v.uv.x + cast<f32>(p.primId + p.matId)));\r\n"
        "    }\r\n"
        "}\r\n"
        "[cpp_header(\"mock_w3b_rhi.h\"), cpp_name(\"::MockW3BCmd\")]\r\n"
        "extern class MockW3BCmd{\r\n"
        "    void bindMeshletPipeline(in Name asId, in Name msId, in Name fsId, in StringView v, in u64 sk);\r\n"
        "    void declareKernelResources<B>(in B b);\r\n"
        "    void setPushConstants<P>(in P p);\r\n"
        "    void dispatchMesh(in u32 gx, in u32 gy, in u32 gz);\r\n"
        "}\r\n"
        "void DispatchW3B(mut MockW3BCmd cmd, in Wave3BMeshUniforms u){\r\n"
        "    GpuDispatchMesh(cmd, Wave3BMeshPrimPipe, 4u, 2u, 1u, u);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    comp_res = run_adhd_compiler(compiler, ['--input', str(mesh_adhd), '--output', str(shaders_out), '--namespace', 'NWB::Impl::Wave3B', '-I', str(w3b_root / 'src'), '--cpp-include-dir', str(out_dir), '--cpp-include-dir', str(REPO_ROOT)], cwd=w3b_root)
    if comp_res.returncode != 0:
        raise AssertionError(f"wave3b compile failed:\n{comp_res.stdout}\n{comp_res.stderr}")

    slangi = shaders_out / "mesh_wave3b.adhd.slangi"
    slangc_caps = [
        "-capability", "SPV_KHR_non_semantic_info",
        "-capability", "SPV_GOOGLE_user_type",
        "-capability", "spvDerivativeControl",
        "-capability", "spvImageQuery",
        "-capability", "spvImageGatherExtended",
        "-capability", "spvSparseResidency",
        "-capability", "spvMinLod",
        "-capability", "spvFragmentFullyCoveredEXT",
    ]
    spvasm_by_entry = {}
    for stage, entry in (
        ("amplification", "Wave3BMeshPrimPipe_amplification"),
        ("mesh", "Wave3BMeshPrimPipe_mesh"),
        ("fragment", "Wave3BMeshPrimPipe_fragment"),
        ("mesh", "Wave3BImplicitPrimPipe_mesh"),
        ("fragment", "Wave3BImplicitPrimPipe_fragment"),
    ):
        spv_out = shaders_out / f"{entry}.spv"
        spvasm_out = shaders_out / f"{entry}.spvasm"
        for target, out_file in (("spirv", spv_out), ("spirv-asm", spvasm_out)):
            compile_slang_spirv(compiler, slangi, stage, entry, out_path=out_file, target=target, emit_directly=True, profile='spirv_1_5', extra_args=['-warnings-as-errors', 'all', *slangc_caps], cwd=shaders_out, validate=False)
        spvasm_by_entry[entry] = spvasm_out.read_text(encoding="utf-8", errors="replace")
        validate_spirv(spv_out, compiler=compiler, label=f"{entry} ({stage})", extra_context=spvasm_by_entry[entry])

    def assert_spv_contains(entry_name: str, snippets: tuple[str, ...]) -> None:
        asm = spvasm_by_entry[entry_name]
        for s in snippets:
            if s not in asm:
                raise AssertionError(f"Expected {s!r} in SPIR-V asm for {entry_name}:\n{asm}")

    def extract_spv_id(asm: str, op_name_quoted: str) -> str:
        prefix = f'OpName %'
        for line in asm.splitlines():
            if prefix in line and op_name_quoted in line:
                parts = line.strip().split()
                if len(parts) >= 3 and parts[2] == op_name_quoted:
                    return parts[1]
        raise AssertionError(f"Could not find OpName {op_name_quoted} in SPIR-V asm:\n{asm}")

    for mesh_entry, frag_entry in (
        ("Wave3BMeshPrimPipe_mesh", "Wave3BMeshPrimPipe_fragment"),
        ("Wave3BImplicitPrimPipe_mesh", "Wave3BImplicitPrimPipe_fragment"),
    ):
        assert_spv_contains(mesh_entry, ('OpCapability MeshShadingEXT', 'OpExtension "SPV_EXT_mesh_shader"'))
        assert_spv_contains(frag_entry, ('OpCapability MeshShadingEXT', 'OpExtension "SPV_EXT_mesh_shader"'))

        mesh_asm = spvasm_by_entry[mesh_entry]
        m_uv = extract_spv_id(mesh_asm, '"verts.uv"')
        m_mat = extract_spv_id(mesh_asm, '"prims.matId"')
        m_tint = extract_spv_id(mesh_asm, '"prims.tint"')
        assert_spv_contains(mesh_entry, (
            f"OpDecorate {m_uv} Location 0",
            f"OpDecorate {m_mat} Location 1",
            f"OpDecorate {m_mat} PerPrimitiveEXT",
            f"OpDecorate {m_tint} Location 2",
            f"OpDecorate {m_tint} PerPrimitiveEXT",
        ))

        frag_asm = spvasm_by_entry[frag_entry]
        f_uv = extract_spv_id(frag_asm, '"v.uv"')
        f_mat = extract_spv_id(frag_asm, '"p.matId"')
        f_tint = extract_spv_id(frag_asm, '"p.tint"')
        assert_spv_contains(frag_entry, (
            f"OpDecorate {f_uv} Location 0",
            f"OpDecorate {f_mat} Location 1",
            f"OpDecorate {f_mat} Flat",
            f"OpDecorate {f_mat} PerPrimitiveEXT",
            f"OpDecorate {f_tint} Location 2",
            f"OpDecorate {f_tint} PerPrimitiveEXT",
            "OpDecorate %gl_PrimitiveID BuiltIn PrimitiveId",
        ))
        if "OpDecorate %gl_PrimitiveID PerPrimitiveEXT" in frag_asm:
            raise AssertionError(f"Unexpected PerPrimitiveEXT on fragment BuiltIn %gl_PrimitiveID in {frag_entry}:\n{frag_asm}")

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w3b_driver.cpp"
        driver_exe = out_dir / "w3b_driver"
        driver_cpp.write_text(
            '#include "impl/w3b/mesh_wave3b.adhd.h"\n'
            '#include "mock_w3b_rhi.h"\n'
            "#include <cassert>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::Wave3B;\n"
            "    MockW3BCmd cmd;\n"
            "    Wave3BMeshUniforms u{};\n"
            "    u.scale = 3.0f;\n"
            "    DispatchW3B(cmd, u);\n"
            "    assert(cmd.meshCount == 1u);\n"
            "    assert(cmd.lastGx == 4u && cmd.lastGy == 2u && cmd.lastGz == 1u);\n"
            '    assert(cmd.boundAmp == ::Name("impl/w3b/mesh_wave3b/Wave3BMeshPrimPipe_amplification"));\n'
            '    assert(cmd.boundMesh == ::Name("impl/w3b/mesh_wave3b/Wave3BMeshPrimPipe_mesh"));\n'
            '    assert(cmd.boundFrag == ::Name("impl/w3b/mesh_wave3b/Wave3BMeshPrimPipe_fragment"));\n'
            "    assert(cmd.lastPushSize == static_cast<::u32>(sizeof(Wave3BMeshUniforms)));\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, shaders_out / 'mesh_wave3b.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')


def run_wave3c_tess_geometry_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    w3c_root = root / "wave3c_tess_geom"
    src_root = w3c_root / "src" / "impl" / "w3c"
    out_dir = w3c_root / "out"
    shaders_out = out_dir / "impl" / "w3c"
    src_root.mkdir(parents=True)
    shaders_out.mkdir(parents=True)

    mock_h = out_dir / "mock_w3c_rhi.h"
    mock_h.write_text(
        "#pragma once\n"
        "#include <global/name.h>\n"
        "#include <global/gpu_span.h>\n"
        "#include <cstdint>\n"
        "#include <array>\n"
        + MOCK_RENDER_STATE_CPP +
        "struct MockW3CPipelineDesc{\n"
        "    enum class PrimType : ::u32 { TriangleList, PatchList };\n"
        "    PrimType primType = PrimType::TriangleList;\n"
        "    ::u32 patchControlPoints = 0u;\n"
        "    MockRenderState renderState{};\n"
        "};\n"
        "struct MockW3CCmd final{\n"
        "    ::Name boundVs, boundHs, boundDs, boundGs, boundFs;\n"
        "    ::u64 boundKey = 0u;\n"
        "    ::u32 drawCount = 0u;\n"
        "    ::u32 lastVc = 0u, lastIc = 0u;\n"
        "    ::u32 lastPushSize = 0u;\n"
        "    void bindGraphicsPipeline(const ::Name vs, const ::Name hs, const ::Name ds, const ::Name gs, const ::Name fs, const ::StringView, const ::u64 sk){\n"
        "        boundVs = vs; boundHs = hs; boundDs = ds; boundGs = gs; boundFs = fs; boundKey = sk;\n"
        "    }\n"
        "    template<typename P>\n"
        "    void bindDeclaredGraphicsPipeline(const ::StringView v){\n"
        "        ::Name hs, ds, gs, fs;\n"
        "        if constexpr (P::s_HasHullStage) hs = P::s_HullShaderAssetId;\n"
        "        if constexpr (P::s_HasDomainStage) ds = P::s_DomainShaderAssetId;\n"
        "        if constexpr (P::s_HasGeometryStage) gs = P::s_GeometryShaderAssetId;\n"
        "        if constexpr (P::s_HasFragmentStage) fs = P::s_FragmentShaderAssetId;\n"
        "        bindGraphicsPipeline(P::s_VertexShaderAssetId, hs, ds, gs, fs, v, P::s_StateKey);\n"
        "    }\n"
        "    ::b8 lastBindSucceeded()const{ return true; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){ lastPushSize = static_cast<::u32>(sizeof(P)); }\n"
        "    void draw(const ::u32 vc, const ::u32 ic, const ::u32, const ::u32){\n"
        "        ++drawCount; lastVc = vc; lastIc = ic;\n"
        "    }\n"
        "};\n",
        encoding="utf-8",
    )

    tess_adhd = src_root / "tess_geom_wave3c.adhd"
    tess_adhd.write_text(
        "class W3CVertIn{\r\n"
        "    [semantic(\"POSITION\")] public f32x4 pos = f32x4(0.0f);\r\n"
        "    [semantic(\"TEXCOORD0\")] public f32x2u uv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "class W3CVSOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 pos = f32x4(0.0f);\r\n"
        "    public f32x2u uv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "class W3CHSOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 pos = f32x4(0.0f);\r\n"
        "    public f32x2u uv = f32x2u(0.0f);\r\n"
        "}\r\n"
        "class W3CPatchConstTri{\r\n"
        "    [semantic(\"SV_TessFactor\")] public Array<f32, 3> edges;\r\n"
        "    [semantic(\"SV_InsideTessFactor\")] public f32 inside = 1.0f;\r\n"
        "    public f32 weight = 1.0f;\r\n"
        "}\r\n"
        "class W3CPatchConstQuad{\r\n"
        "    [semantic(\"SV_TessFactor\")] public Array<f32, 4> edges;\r\n"
        "    [semantic(\"SV_InsideTessFactor\")] public Array<f32, 2> inside;\r\n"
        "}\r\n"
        "class W3CDSOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 pos = f32x4(0.0f);\r\n"
        "    public f32x2u uv = f32x2u(0.0f);\r\n"
        "    public f32 weight = 1.0f;\r\n"
        "}\r\n"
        "class W3CGSOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 pos = f32x4(0.0f);\r\n"
        "    public f32x2u uv = f32x2u(0.0f);\r\n"
        "    public f32 weight = 1.0f;\r\n"
        "}\r\n"
        "class W3CTriTessGeomPipe{\r\n"
        "    public W3CVSOut vertex(in W3CVertIn vin, in f32 tessLevel){\r\n"
        "        W3CVSOut o;\r\n"
        "        o.pos = vin.pos;\r\n"
        "        o.uv = f32x2u(vin.uv.x * tessLevel, vin.uv.y * tessLevel);\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    private W3CPatchConstTri patchConst(in InputPatch<W3CVSOut, 3> patch, [semantic(\"SV_PrimitiveID\")] in u32 primId, in f32 tessLevel){\r\n"
        "        W3CPatchConstTri pc;\r\n"
        "        const f32 lv = Max(1.0f, tessLevel + cast<f32>(primId & 1u) * 0.01f);\r\n"
        "        pc.edges[0u] = lv; pc.edges[1u] = lv; pc.edges[2u] = lv;\r\n"
        "        pc.inside = lv;\r\n"
        "        pc.weight = patch[0u].uv.x;\r\n"
        "        return pc;\r\n"
        "    }\r\n"
        "    [partitioning(\"fractional_odd\"), outputtopology(\"triangle_cw\"), maxtessfactor(16.0f)]\r\n"
        "    public W3CHSOut hull(in InputPatch<W3CVSOut, 3> patch, [semantic(\"SV_OutputControlPointID\")] in u32 cpId){\r\n"
        "        W3CHSOut o;\r\n"
        "        o.pos = patch[cpId].pos;\r\n"
        "        o.uv = patch[cpId].uv;\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    public W3CDSOut domain(in W3CPatchConstTri pc, [semantic(\"SV_DomainLocation\")] in f32x3u bary, in OutputPatch<W3CHSOut, 3> patch){\r\n"
        "        W3CDSOut o;\r\n"
        "        o.pos = f32x4(VectorSingle(patch[0u].pos) * bary.x + VectorSingle(patch[1u].pos) * bary.y + VectorSingle(patch[2u].pos) * bary.z);\r\n"
        "        o.uv = f32x2u(patch[0u].uv.x * bary.x + patch[1u].uv.x * bary.y + patch[2u].uv.x * bary.z, patch[0u].uv.y * bary.x + patch[1u].uv.y * bary.y + patch[2u].uv.y * bary.z);\r\n"
        "        o.weight = pc.weight;\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    [maxvertexcount(3), instance(2)]\r\n"
        "    public void geometry(in Array<W3CDSOut, 3> verts, mut TriangleStream<W3CGSOut> stream, [semantic(\"SV_GSInstanceID\")] in u32 instId, in f32 tessLevel){\r\n"
        "        for(u32 i = 0u; i < 3u; ++i){\r\n"
        "            W3CGSOut o;\r\n"
        "            o.pos = f32x4(VectorSingle(verts[i].pos) + VectorSingle(0.0f, cast<f32>(instId) * tessLevel * 0.01f, 0.0f, 0.0f));\r\n"
        "            o.uv = verts[i].uv;\r\n"
        "            o.weight = verts[i].weight;\r\n"
        "            stream.Append(o);\r\n"
        "        }\r\n"
        "        stream.RestartStrip();\r\n"
        "    }\r\n"
        "    public f32x4 fragment(in W3CGSOut fin){\r\n"
        "        return f32x4(fin.uv.x, fin.uv.y, fin.weight, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n"
        "class W3CQuadTessPipe{\r\n"
        "    public W3CVSOut vertex(in W3CVertIn vin){ W3CVSOut o; o.pos = vin.pos; o.uv = vin.uv; return o; }\r\n"
        "    private W3CPatchConstQuad quadPc(in InputPatch<W3CVSOut, 4> patch){\r\n"
        "        W3CPatchConstQuad pc;\r\n"
        "        pc.edges[0u] = 2.0f; pc.edges[1u] = 2.0f; pc.edges[2u] = 2.0f; pc.edges[3u] = 2.0f;\r\n"
        "        pc.inside[0u] = 2.0f; pc.inside[1u] = 2.0f;\r\n"
        "        return pc;\r\n"
        "    }\r\n"
        "    [partitioning(\"fractional_even\"), outputtopology(\"triangle_ccw\")]\r\n"
        "    public W3CHSOut hull(in InputPatch<W3CVSOut, 4> patch, [semantic(\"SV_OutputControlPointID\")] in u32 cpId){\r\n"
        "        W3CHSOut o; o.pos = patch[cpId].pos; o.uv = patch[cpId].uv; return o;\r\n"
        "    }\r\n"
        "    public W3CDSOut domain(in W3CPatchConstQuad pc, [semantic(\"SV_DomainLocation\")] in f32x2u uv, in OutputPatch<W3CHSOut, 4> patch){\r\n"
        "        const VectorSingle top = Lerp(VectorSingle(patch[0u].pos), VectorSingle(patch[1u].pos), uv.x);\r\n"
        "        const VectorSingle bot = Lerp(VectorSingle(patch[3u].pos), VectorSingle(patch[2u].pos), uv.x);\r\n"
        "        W3CDSOut o; o.pos = f32x4(Lerp(top, bot, uv.y)); o.uv = f32x2u(uv.x, uv.y); o.weight = pc.edges[0u] + pc.inside[0u]; return o;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(in W3CDSOut fin){ return f32x4(fin.uv.x, fin.uv.y, fin.weight, 1.0f); }\r\n"
        "}\r\n"
        "class W3CLineGeomPipe{\r\n"
        "    public W3CDSOut vertex(in W3CVertIn vin){ W3CDSOut o; o.pos = vin.pos; o.uv = vin.uv; o.weight = 1.0f; return o; }\r\n"
        "    [maxvertexcount(2)]\r\n"
        "    public void geometry(in Array<W3CDSOut, 2> seg, mut LineStream<W3CGSOut> stream){\r\n"
        "        for(u32 i = 0u; i < 2u; ++i){\r\n"
        "            W3CGSOut o; o.pos = seg[i].pos; o.uv = seg[i].uv; o.weight = seg[i].weight; stream.Append(o);\r\n"
        "        }\r\n"
        "        stream.RestartStrip();\r\n"
        "    }\r\n"
        "}\r\n"
        "[cpp_header(\"mock_w3c_rhi.h\"), cpp_name(\"::MockW3CCmd\")]\r\n"
        "extern class MockW3CCmd{\r\n"
        "    void bindGraphicsPipeline(in Name vs, in Name hs, in Name ds, in Name gs, in Name fs, in StringView v, in u64 sk);\r\n"
        "    void declareKernelResources<B>(in B b);\r\n"
        "    void setPushConstants<P>(in P p);\r\n"
        "    void draw(in u32 vc, in u32 ic, in u32 fv, in u32 fi);\r\n"
        "}\r\n"
        "void DrawW3C(mut MockW3CCmd cmd, in f32 tessLevel){\r\n"
        "    GpuDraw(cmd, W3CTriTessGeomPipe, 3u, 1u, 0u, 0u, tessLevel);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    comp_res = run_adhd_compiler(compiler, ['--input', str(tess_adhd), '--output', str(shaders_out), '--namespace', 'NWB::Impl::Wave3C', '-I', str(w3c_root / 'src'), '--cpp-include-dir', str(out_dir), '--cpp-include-dir', str(REPO_ROOT)], cwd=w3c_root)
    if comp_res.returncode != 0:
        raise AssertionError(f"wave3c compile failed:\n{comp_res.stdout}\n{comp_res.stderr}")

    slangi = shaders_out / "tess_geom_wave3c.adhd.slangi"
    slangc_caps = [
        "-capability", "SPV_KHR_non_semantic_info",
        "-capability", "SPV_GOOGLE_user_type",
        "-capability", "spvDerivativeControl",
        "-capability", "spvImageQuery",
        "-capability", "spvImageGatherExtended",
        "-capability", "spvSparseResidency",
        "-capability", "spvMinLod",
        "-capability", "spvFragmentFullyCoveredEXT",
    ]
    spvasm_by_entry = {}
    for stage, entry in (
        ("vertex", "W3CTriTessGeomPipe_vertex"),
        ("hull", "W3CTriTessGeomPipe_hull"),
        ("domain", "W3CTriTessGeomPipe_domain"),
        ("geometry", "W3CTriTessGeomPipe_geometry"),
        ("fragment", "W3CTriTessGeomPipe_fragment"),
        ("vertex", "W3CQuadTessPipe_vertex"),
        ("hull", "W3CQuadTessPipe_hull"),
        ("domain", "W3CQuadTessPipe_domain"),
        ("fragment", "W3CQuadTessPipe_fragment"),
        ("vertex", "W3CLineGeomPipe_vertex"),
        ("geometry", "W3CLineGeomPipe_geometry"),
    ):
        spv_out = shaders_out / f"{entry}.spv"
        spvasm_out = shaders_out / f"{entry}.spvasm"
        for target, out_file in (("spirv", spv_out), ("spirv-asm", spvasm_out)):
            compile_slang_spirv(compiler, slangi, stage, entry, out_path=out_file, target=target, emit_directly=True, profile='spirv_1_5', extra_args=['-warnings-as-errors', 'all', *slangc_caps], cwd=shaders_out, validate=False)
        spvasm_by_entry[entry] = spvasm_out.read_text(encoding="utf-8", errors="replace")
        validate_spirv(spv_out, compiler=compiler, label=f"{entry} ({stage})", extra_context=spvasm_by_entry[entry])

    for hull_entry in ("W3CTriTessGeomPipe_hull", "W3CQuadTessPipe_hull"):
        asm = spvasm_by_entry[hull_entry]
        if "OpCapability Tessellation" not in asm or "BuiltIn TessLevelOuter" not in asm or "BuiltIn TessLevelInner" not in asm:
            raise AssertionError(f"Missing tessellation capabilities/builtins in {hull_entry}:\n{asm}")
    for dom_entry in ("W3CTriTessGeomPipe_domain", "W3CQuadTessPipe_domain"):
        asm = spvasm_by_entry[dom_entry]
        if "OpCapability Tessellation" not in asm:
            raise AssertionError(f"Missing Tessellation capability in {dom_entry}:\n{asm}")
    tri_hull_asm = spvasm_by_entry["W3CTriTessGeomPipe_hull"]
    if "BuiltIn PrimitiveId" not in tri_hull_asm:
        raise AssertionError(f"Expected PrimitiveId builtin in W3CTriTessGeomPipe_hull:\n{tri_hull_asm}")
    tri_geom_asm = spvasm_by_entry["W3CTriTessGeomPipe_geometry"]
    for snippet in ("OpCapability Geometry", "OutputVertices 3", "Invocations 2"):
        if snippet not in tri_geom_asm:
            raise AssertionError(f"Expected {snippet!r} in W3CTriTessGeomPipe_geometry:\n{tri_geom_asm}")
    line_geom_asm = spvasm_by_entry["W3CLineGeomPipe_geometry"]
    for snippet in ("OpCapability Geometry", "InputLines", "OutputLineStrip", "OutputVertices 2"):
        if snippet not in line_geom_asm:
            raise AssertionError(f"Expected {snippet!r} in W3CLineGeomPipe_geometry:\n{line_geom_asm}")

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w3c_driver.cpp"
        driver_exe = out_dir / "w3c_driver"
        driver_cpp.write_text(
            '#include "impl/w3c/tess_geom_wave3c.adhd.h"\n'
            '#include "mock_w3c_rhi.h"\n'
            "#include <cassert>\n"
            "#include <string_view>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::Wave3C;\n"
            "    static_assert(W3CTriTessGeomPipe::s_HasHullStage);\n"
            "    static_assert(W3CTriTessGeomPipe::s_HasDomainStage);\n"
            "    static_assert(W3CTriTessGeomPipe::s_HasGeometryStage);\n"
            "    static_assert(W3CTriTessGeomPipe::s_PatchControlPoints == 3u);\n"
            '    assert(::std::string_view(W3CTriTessGeomPipe::s_PrimitiveTypeName) == "PatchList");\n'
            "    static_assert(W3CQuadTessPipe::s_HasHullStage);\n"
            "    static_assert(W3CQuadTessPipe::s_HasDomainStage);\n"
            "    static_assert(!W3CQuadTessPipe::s_HasGeometryStage);\n"
            "    static_assert(W3CQuadTessPipe::s_PatchControlPoints == 4u);\n"
            "    auto pipeDesc = W3CTriTessGeomPipe::BuildPipelineDesc<MockW3CPipelineDesc>();\n"
            "    assert(pipeDesc.primType == MockW3CPipelineDesc::PrimType::PatchList);\n"
            "    assert(pipeDesc.patchControlPoints == 3u);\n"
            "    MockW3CCmd cmd;\n"
            "    DrawW3C(cmd, 4.0f);\n"
            "    assert(cmd.drawCount == 1u);\n"
            "    assert(cmd.lastVc == 3u && cmd.lastIc == 1u);\n"
            '    assert(cmd.boundVs == ::Name("impl/w3c/tess_geom_wave3c/W3CTriTessGeomPipe_vertex"));\n'
            '    assert(cmd.boundHs == ::Name("impl/w3c/tess_geom_wave3c/W3CTriTessGeomPipe_hull"));\n'
            '    assert(cmd.boundDs == ::Name("impl/w3c/tess_geom_wave3c/W3CTriTessGeomPipe_domain"));\n'
            '    assert(cmd.boundGs == ::Name("impl/w3c/tess_geom_wave3c/W3CTriTessGeomPipe_geometry"));\n'
            '    assert(cmd.boundFs == ::Name("impl/w3c/tess_geom_wave3c/W3CTriTessGeomPipe_fragment"));\n'
            "    assert(cmd.lastPushSize == 4u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, shaders_out / 'tess_geom_wave3c.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')


def run_wave4_gpu_for_enhancements_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    work = root / "wave4_gpu_for_e2e"
    src_root = work / "src"
    w4_dir = src_root / "impl" / "w4"
    out_dir = work / "out"
    shaders_out = out_dir / "impl" / "w4"
    w4_dir.mkdir(parents=True)
    shaders_out.mkdir(parents=True)

    (out_dir / "mock_w4_rhi.h").write_text(
        "#pragma once\n"
        "#include <global/gpu_span.h>\n"
        "#include <global/name.h>\n"
        "#include <vector>\n"
        "#include <set>\n"
        "#include <string>\n\n"
        "struct MockW4WriteBackRecord final{\n"
        "    std::vector<u8> bytes;\n"
        "};\n\n"
        "template<typename T>\n"
        "struct MockW4WriteBackHandle final{\n"
        "    ::GpuSpan<T> span{};\n"
        "    ::u32 entryIndex = 0u;\n"
        "    ::b8 reused = false;\n"
        "    bool valid = false;\n"
        "    void* dstPtr = nullptr;\n"
        "    usize count = 0u;\n"
        "};\n\n"
        "struct MockW4Cmd final{\n"
        "    struct Options{ ::u32 requiredWaveSize = 32u; };\n"
        "    Options shaderLoadOptions()const{ return {}; }\n"
        "    MockW4Cmd& writeBackBatch(){ return *this; }\n"
        "    void discardLastUnrecorded(::u32){ ++discardCount; }\n"
        "    ::u32 discardCount = 0u;\n"
        "    ::Name boundShaderId = s_NameNone;\n"
        "    std::string boundVariant;\n"
        "    u32 dispatchCount = 0u;\n"
        "    u32 lastGx = 0u, lastGy = 0u, lastGz = 0u;\n"
        "    u32 stagedWriteBacks = 0u;\n"
        "    std::set<void*> committedDestinations;\n"
        "    u32 uploadedSpans = 0u;\n"
        "    std::vector<u8> uploadBacking;\n"
        "    struct SpillRef final{ u32 slot = 0u; u32 byteOffset = 0u; };\n"
        "    void bindKernel(const ::Name id, ::AStringView variant, const ::u32){ boundShaderId = id; boundVariant = std::string(variant); }\n"
        "    ::b8 lastBindSucceeded()const{ return true; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
        "    template<typename P>\n"
        "    SpillRef uploadKernelParams(const P&){ return SpillRef{ 99u, 0u }; }\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){}\n"
        "    void dispatch(const u32 gx, const u32 gy, const u32 gz){\n"
        "        ++dispatchCount;\n"
        "        lastGx = gx; lastGy = gy; lastGz = gz;\n"
        "    }\n"
        "    template<typename T>\n"
        "    ::GpuSpan<T> uploadReadOnlySpan(const ::Span<const T> values){\n"
        "        ++uploadedSpans;\n"
        "        return ::GpuSpan<T>(401u, static_cast<u32>(values.size()), 0u);\n"
        "    }\n"
        "    template<typename T>\n"
        "    MockW4WriteBackHandle<T> stageWriteBackSpan(const ::Span<T> dst, const ::b8 /*uploadInitial*/){\n"
        "        ++stagedWriteBacks;\n"
        "        MockW4WriteBackHandle<T> h;\n"
        "        h.span = ::GpuSpan<T>(501u + stagedWriteBacks, static_cast<u32>(dst.size()), 0u);\n"
        "        h.valid = !dst.empty();\n"
        "        h.dstPtr = dst.data();\n"
        "        h.count = dst.size();\n"
        "        return h;\n"
        "    }\n"
        "    template<typename T>\n"
        "    void commitWriteBackSpan(const MockW4WriteBackHandle<T>& h){\n"
        "        if(h.valid) committedDestinations.insert(h.dstPtr);\n"
        "    }\n"
        + make_mock_resident_methods_cpp()
        + "};\n\n"
        "struct MockW4GraphPass final{\n"
        "    template<typename Bindings> bool hasUpstreamGraphDependencies(const Bindings&)const{ return false; }\n"
        "    bool submitCpuCompletedBarrier(){ return true; }\n"
        "    MockW4Cmd cmd;\n"
        "    u32 submitCount = 0u;\n"
        "    std::string lastVariant;\n"
        "    template<typename T>\n"
        "    ::GpuSpan<T> uploadReadOnlySpan(const ::Span<const T> values){\n"
        "        return cmd.uploadReadOnlySpan<T>(values);\n"
        "    }\n"
        "    template<typename T>\n"
        "    MockW4WriteBackHandle<T> stageWriteBackSpan(const ::Span<T> dst, const ::b8 uploadInitial){\n"
        "        return cmd.stageWriteBackSpan<T>(dst, uploadInitial);\n"
        "    }\n"
        "    template<typename T>\n"
        "    void commitWriteBackSpan(const MockW4WriteBackHandle<T>& h){\n"
        "        if(submitCount != 0u) throw 1;\n"
        "        cmd.commitWriteBackSpan<T>(h);\n"
        "    }\n"
        + make_mock_resident_methods_cpp("cmd.")
        + "    template<usize N, typename LaunchFnT>\n"
        "    bool submit(const ::GpuResourceBindings<N>&, const ::StringView variantName, LaunchFnT&& launchFn){\n"
        "        ++submitCount;\n"
        "        lastVariant = std::string(variantName);\n"
        "        launchFn(cmd, variantName);\n"
        "        return true;\n"
        "    }\n"
        "};\n",
        encoding="utf-8",
    )

    mock_adhd = w4_dir / "mock_rhi.adhd"
    mock_adhd.write_text(
        "[cpp_header(\"mock_w4_rhi.h\"), cpp_name(\"::MockW4WriteBackHandle\")]\r\n"
        "extern class MockW4WriteBackHandle<T>{\r\n"
        "    GpuSpan<T> span;\r\n"
        "    b8 valid;\r\n"
        "}\r\n"
        "[cpp_header(\"mock_w4_rhi.h\"), cpp_name(\"::MockW4Cmd\")]\r\n"
        "extern class MockW4Cmd{\r\n"
        "    void bindKernel(in Name id, in StringView v, in u32 requiredWaveSize);\r\n"
        "    void declareKernelResources<B>(in B b);\r\n"
        "    void setPushConstants<P>(in P p);\r\n"
        "    void dispatch(in u32 gx, in u32 gy, in u32 gz);\r\n"
        "    GpuSpan<T> uploadReadOnlySpan<T>(in Span<T> values);\r\n"
        "    MockW4WriteBackHandle<T> stageWriteBackSpan<T>(mut Span<T> dst, in b8 uploadInitial);\r\n"
        "    void commitWriteBackSpan<T>(in MockW4WriteBackHandle<T> handle);\r\n"
        + make_mock_resident_adhd()
        + "}\r\n"
        "[cpp_header(\"mock_w4_rhi.h\"), cpp_name(\"::MockW4GraphPass\")]\r\n"
        "extern class MockW4GraphPass{\r\n"
        "    GpuSpan<T> uploadReadOnlySpan<T>(in Span<T> values);\r\n"
        "    MockW4WriteBackHandle<T> stageWriteBackSpan<T>(mut Span<T> dst, in b8 uploadInitial);\r\n"
        "    void commitWriteBackSpan<T>(in MockW4WriteBackHandle<T> handle);\r\n"
        + make_mock_resident_adhd()
        + "    b8 submit<const usize N, LaunchFnT>(in GpuResourceBindings<N> b, in StringView v, in LaunchFnT fn);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    w4_adhd = w4_dir / "wave4_gpu_for.adhd"
    w4_adhd.write_text(
        "#include \"impl/w4/mock_rhi.adhd\"\r\n\r\n"
        "interface IW4RunnerOp{\r\n"
        "    f32 compute(in u32 i)const;\r\n"
        "}\r\n\r\n"
        "const f32 s_ConstBias = 1.5f;\r\n"
        "f32 W4HalfOf(in f32 v){\r\n"
        "    return v * 0.5f;\r\n"
        "}\r\n\r\n"
        "enum<u32> W4StepMode{\r\n"
        "    Unit = 1u,\r\n"
        "}\r\n\r\n"
        "class W4Runner : IW4RunnerOp{\r\n"
        "    public f32 m_gain = 2.0f;\r\n"
        "    public f32 m_unused = 50.0f;\r\n"
        "    public f32 compute(in u32 i)const override{\r\n"
        "        return cast<f32>(i) * this.m_gain;\r\n"
        "    }\r\n\r\n"
        "    public T mulT<T>(in T a, in T b)const{\r\n"
        "        return a;\r\n"
        "    }\r\n\r\n"
        "    public void runGraphAndVariant(\r\n"
        "        mut MockW4GraphPass pass,\r\n"
        "        in Vector<f32> roVec,\r\n"
        "        mut Vector<f32> wbVec,\r\n"
        "        mut u32 uSum,\r\n"
        "        mut f32 fMin,\r\n"
        "        mut f32 fMax,\r\n"
        "        in StringView variantName\r\n"
        "    ){\r\n"
        "        [numthreads(8, 1, 1), shader_opt(\"high\"), shader_define(\"FAST\", \"0\", \"1\"), shader_variant(variantName)]\r\n"
        "        gpu_for(pass, u32 i = 0u; i < 4u; ++i){\r\n"
        "            const f32 v = roVec[i] + this.compute(i) + this.mulT<f32>(s_ConstBias, 2.0f) + W4HalfOf(2.0f) + cast<f32>(W4StepMode::Unit);\r\n"
        "            wbVec[i] = v;\r\n"
        "            uSum += i + 1u;\r\n"
        "            fMin = Min(fMin, v);\r\n"
        "            fMax = Max(fMax, v);\r\n"
        "        }\r\n"
        "    }\r\n\r\n"
        "    public void runCpuDualAndNested(\r\n"
        "        mut MockW4Cmd cmd,\r\n"
        "        in GpuDualBuffer<f32> dualBuf,\r\n"
        "        in GpuDualTextureCube<f32x4> dualCube,\r\n"
        "        in GpuDualAccelStruct dualAccel,\r\n"
        "        in GpuSampler smp,\r\n"
        "        mut Vector<f32> wbOut,\r\n"
        "        mut f32 redSum,\r\n"
        "        mut f32 redMin,\r\n"
        "        mut f32 redMax,\r\n"
        "        mut u32 redOr,\r\n"
        "        mut u32 redAnd,\r\n"
        "        mut u32 redXor,\r\n"
        "        mut Vector<u32> gridOut,\r\n"
        "        in u64 threshold\r\n"
        "    ){\r\n"
        "        [numthreads(4, 1, 1), cpu_threshold(threshold)]\r\n"
        "        gpu_for(cmd, u32 i = 0u; i < 4u; ++i){\r\n"
        "            const f32 b = dualBuf[i];\r\n"
        "            const f32x4 c = dualCube.sampleLevel(smp, f32x3u(0.0f, 0.0f, 1.0f), 0.0f);\r\n"
        "            RayDesc ray;\r\n"
        "            ray.Origin = f32x3u(0.25f, 0.25f, -1.0f);\r\n"
        "            ray.TMin = 0.001f;\r\n"
        "            ray.Direction = f32x3u(0.0f, 0.0f, 1.0f);\r\n"
        "            ray.TMax = 10.0f;\r\n"
        "            RayQuery<RAY_FLAG_NONE> rq;\r\n"
        "            rq.TraceRayInline(dualAccel.get(), RAY_FLAG_NONE, 0xffu, ray);\r\n"
        "            while(rq.Proceed()){}\r\n"
        "            f32 hitBias = 0.0f;\r\n"
        "            if(rq.CommittedStatus() == COMMITTED_TRIANGLE_HIT){ hitBias = 10.0f; }\r\n"
        "            const f32 val = b + c.x + hitBias + this.compute(i);\r\n"
        "            wbOut[i] = val;\r\n"
        "            redSum += val;\r\n"
        "            redMin = Min(redMin, val);\r\n"
        "            redMax = Max(redMax, val);\r\n"
        "            redOr |= (1u << i);\r\n"
        "            redAnd &= (1u | (i + 1u));\r\n"
        "            redXor ^= (i + 2u);\r\n"
        "        }\r\n\r\n"
        "        [shader_opt(\"high\"), shader_define(\"MODE\", \"nested\"), cpu_threshold(threshold)]\r\n"
        "        gpu_for(cmd, u32 y = 0u; y < 2u; ++y){\r\n"
        "            gpu_for(cmd, u32 x = 0u; x < 3u; ++x){\r\n"
        "                gridOut[y * 3u + x] = y * 10u + x;\r\n"
        "            }\r\n"
        "        }\r\n\r\n"
        "        [cpu_threshold(threshold)]\r\n"
        "        gpu_for(cmd, u32 row = 0u; row < 3u; ++row){\r\n"
        "            gpu_for(cmd, u32 col = 0u; col < row + 1u; ++col){\r\n"
        "                redOr |= (1u << (16u + row * 4u + col));\r\n"
        "            }\r\n"
        "        }\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "class W4WholeHolder{\r\n"
        "    public f32 m_gain = 2.0f;\r\n"
        "    public f32 m_unused = 50.0f;\r\n"
        "    public void runWhole(mut MockW4Cmd cmd, mut Vector<f32> wbOut, in u64 threshold){\r\n"
        "        [cpu_threshold(threshold)]\r\n"
        "        gpu_for(cmd, u32 k = 0u; k < 2u; ++k){\r\n"
        "            wbOut[k] = wbOut[k] + ReadW4RunnerWhole(this) + cast<f32>(k);\r\n"
        "        }\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "f32 ReadW4RunnerWhole(in W4WholeHolder r){\r\n"
        "    return r.m_gain + r.m_unused;\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    comp_res = run_adhd_compiler(compiler, ['--input', str(mock_adhd), '--input', str(w4_adhd), '--output', str(shaders_out), '--namespace', 'NWB::Impl::Wave4', '-I', str(src_root), '--cpp-include-dir', str(out_dir), '--cpp-include-dir', str(REPO_ROOT)], cwd=work)
    if comp_res.returncode != 0:
        raise AssertionError(f"wave4 compile failed:\n{comp_res.stdout}\n{comp_res.stderr}")

    slangi = shaders_out / "wave4_gpu_for.adhd.slangi"
    slang_text = slangi.read_text(encoding="utf-8", errors="replace")
    entries = re.findall(r"\[shader\(\"compute\"\)\]\s*(?:\[[^\]]+\]\s*)*void\s+([A-Za-z0-9_]+)\s*\(", slang_text)
    if len(entries) != 5:
        raise AssertionError(f"Expected 5 compute entry points (no phantom nested gpu_for entries), got {entries!r}")

    slangc_caps = [
        "-capability", "SPV_KHR_non_semantic_info",
        "-capability", "SPV_GOOGLE_user_type",
        "-capability", "spvGroupNonUniformVote",
        "-capability", "spvGroupNonUniformArithmetic",
        "-capability", "spvRayQueryKHR",
        "-capability", "spvAtomicFloat32AddEXT",
        "-capability", "spvAtomicFloat32MinMaxEXT",
        "-capability", "spvImageQuery",
    ]
    for entry in entries:
        spv_out = shaders_out / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi, 'compute', entry, out_path=spv_out, emit_directly=True, profile='spirv_1_5', extra_args=[*slangc_caps], cwd=shaders_out, label=entry)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w4_driver.cpp"
        driver_exe = out_dir / "w4_driver"
        driver_cpp.write_text(
            '#include "impl/w4/wave4_gpu_for.adhd.h"\n'
            '#include "mock_w4_rhi.h"\n'
            "#include <cassert>\n"
            "#include <cmath>\n"
            "#include <new>\n"
            "#include <vector>\n\n"
            "struct TestArena final{\n"
            "    void* allocate(usize alignment, usize bytes){ return ::operator new(bytes, std::align_val_t(alignment)); }\n"
            "    void deallocate(void* ptr, usize alignment, usize){ ::operator delete(ptr, std::align_val_t(alignment)); }\n"
            "};\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::Wave4;\n"
            "    TestArena testArena;\n"
            "    W4Runner runner;\n"
            "    ::Vector<::f32, TestArena> roVec(testArena);\n"
            "    roVec.push_back(1.0f); roVec.push_back(2.0f); roVec.push_back(3.0f); roVec.push_back(4.0f);\n"
            "    ::Vector<::f32, TestArena> wbVec(4u, 0.0f, testArena);\n"
            "    ::u32 uSum = 0u;\n"
            "    ::f32 fMin = 1000.0f;\n"
            "    ::f32 fMax = -1000.0f;\n"
            "    MockW4GraphPass pass;\n"
            '    runner.runGraphAndVariant(pass, roVec, wbVec, uSum, fMin, fMax, ::StringView("FAST=1"));\n'
            "    assert(pass.submitCount == 1u);\n"
            '    assert(pass.lastVariant == "FAST=1");\n'
            "    assert(pass.cmd.uploadedSpans == 1u);\n"
            "    assert(pass.cmd.stagedWriteBacks == 4u);\n"
            "    assert(pass.cmd.committedDestinations.size() == 4u);\n"
            "    assert(pass.cmd.committedDestinations.contains(wbVec.data()));\n"
            "    assert(pass.cmd.committedDestinations.contains(&uSum));\n"
            "    assert(pass.cmd.committedDestinations.contains(&fMin));\n"
            "    assert(pass.cmd.committedDestinations.contains(&fMax));\n\n"
            "    ::Vector<::f32, TestArena> dualBacking(testArena);\n"
            "    dualBacking.push_back(1.0f); dualBacking.push_back(2.0f); dualBacking.push_back(3.0f); dualBacking.push_back(4.0f);\n"
            "    ::GpuDualBuffer<::f32> dualBuf(::GpuBuffer<::f32>(11u), ::Span<::f32>(dualBacking.data(), dualBacking.size()));\n"
            "    ::Vector<::Float4, TestArena> cubeTexels(6u, ::Float4(5.0f, 0.0f, 0.0f, 1.0f), testArena);\n"
            "    ::GpuCpuTextureCube<::Float4> cpuCube(::Span<::Float4>(cubeTexels.data(), cubeTexels.size()), 1u);\n"
            "    ::GpuDualTextureCube<::Float4> dualCube(::GpuTextureCube<::Float4>(12u), cpuCube);\n"
            "    ::GpuCpuAccelTriangle tri;\n"
            "    tri.v0 = ::Float3U(0.0f, 0.0f, 0.0f); tri.v1 = ::Float3U(1.0f, 0.0f, 0.0f); tri.v2 = ::Float3U(0.0f, 1.0f, 0.0f);\n"
            "    ::GpuCpuAccelStruct cpuAccel(::Span<const ::GpuCpuAccelTriangle>(&tri, 1u));\n"
            "    ::GpuDualAccelStruct dualAccel(::GpuAccelStruct(13u), cpuAccel);\n"
            "    MockW4Cmd cmd;\n"
            "    ::Vector<::f32, TestArena> wbOut(4u, 0.0f, testArena);\n"
            "    ::Vector<::u32, TestArena> gridOut(6u, 0u, testArena);\n"
            "    ::f32 redSum = 0.0f; ::f32 redMin = 1000.0f; ::f32 redMax = -1000.0f;\n"
            "    ::u32 redOr = 0u; ::u32 redAnd = 0xffffffffu; ::u32 redXor = 0u;\n"
            "    runner.runCpuDualAndNested(cmd, dualBuf, dualCube, dualAccel, ::GpuSampler(), wbOut, redSum, redMin, redMax, redOr, redAnd, redXor, gridOut, 1024u);\n"
            "    W4WholeHolder whole;\n"
            "    whole.runWhole(cmd, wbOut, 1024u);\n"
            "    assert(cmd.dispatchCount == 0u);\n"
            "    assert(std::fabs(wbOut[0] - (1.0f + 5.0f + 10.0f + 0.0f + 52.0f + 0.0f)) < 1e-4f);\n"
            "    assert(std::fabs(wbOut[1] - (2.0f + 5.0f + 10.0f + 2.0f + 52.0f + 1.0f)) < 1e-4f);\n"
            "    assert(std::fabs(wbOut[2] - (3.0f + 5.0f + 10.0f + 4.0f)) < 1e-4f);\n"
            "    assert(std::fabs(wbOut[3] - (4.0f + 5.0f + 10.0f + 6.0f)) < 1e-4f);\n"
            "    assert(std::fabs(redSum - (16.0f + 19.0f + 22.0f + 25.0f)) < 1e-4f);\n"
            "    assert(std::fabs(redMin - 16.0f) < 1e-4f);\n"
            "    assert(std::fabs(redMax - 25.0f) < 1e-4f);\n"
            "    assert((redOr & 0xffffu) == 15u);\n"
            "    assert((redOr >> 16u) == ((1u << 0u) | (1u << 4u) | (1u << 5u) | (1u << 8u) | (1u << 9u) | (1u << 10u)));\n"
            "    assert(redAnd == 1u);\n"
            "    assert(redXor == (2u ^ 3u ^ 4u ^ 5u));\n"
            "    assert(gridOut[0] == 0u && gridOut[2] == 2u && gridOut[3] == 10u && gridOut[5] == 12u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, shaders_out / 'mock_rhi.adhd.cpp', shaders_out / 'wave4_gpu_for.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')


def run_wave5a_gpu_hardware_features_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    out_dir = root / "wave5a_e2e_out"
    shaders_out = out_dir / "impl" / "w5"
    out_dir.mkdir(parents=True, exist_ok=True)
    shaders_out.mkdir(parents=True, exist_ok=True)

    adhd_file = root / "wave5a_hw_features.adhd"
    adhd_file.write_text(
        "class W5E2ENode{\r\n"
        "    public Ptr<W5E2ENode> next;\r\n"
        "    public f32 val = 0.0f;\r\n"
        "}\r\n"
        "class W5E2ECoherentBundle{\r\n"
        "    [globallycoherent] public GpuBuffer<f32> rwBuf;\r\n"
        "    [globallycoherent] public GpuRWRawBuffer rwRaw;\r\n"
        "    public GpuBuffer<f32> roBuf;\r\n"
        "}\r\n"
        "[wavesize(32), gpu_kernel(32)]\r\n"
        "void W5E2EPtrWaveQuadKernel(in Ptr<W5E2ENode> nodes, mut Ptr<f32> rwPtr, mut GpuSpan<u32> outWords, mut GpuSpan<f32> outFloats){\r\n"
        "    const u32 tid = GpuIndex();\r\n"
        "    const W5E2ENode n0 = nodes[0u];\r\n"
        "    const Ptr<W5E2ENode> nNext = n0.next;\r\n"
        "    const Ptr<W5E2ENode> nOff = nodes.offset(1u);\r\n"
        "    const u32x4 ballot = WaveActiveBallot((tid & 1u) == 0u);\r\n"
        "    const u32 pSum = WavePrefixSum(tid + 1u);\r\n"
        "    const u32 aProd = WaveActiveProduct(tid + 1u);\r\n"
        "    const f32 pProd = WavePrefixProduct(1.5f);\r\n"
        "    const u32 aXor = WaveActiveBitXor(tid + 1u);\r\n"
        "    const f32 qx = QuadReadAcrossX(n0.val);\r\n"
        "    const f32 qy = QuadReadAcrossY(nNext.load().val);\r\n"
        "    const f32 qd = QuadReadAcrossDiagonal(pProd);\r\n"
        "    const f32 ql = QuadReadLaneAt(qd, 2u);\r\n"
        "    const f32 prevMin = rwPtr.atomicMin(tid, qx);\r\n"
        "    const f32 prevMax = rwPtr.atomicMax(tid, qy);\r\n"
        "    const f32 prevCas = rwPtr.atomicCompareExchange(tid, 1.5f, ql);\r\n"
        "    outWords[tid] = ballot.x + pSum + aProd + aXor + cast<u32>(nOff.address);\r\n"
        "    outFloats[tid] = prevMin + prevMax + prevCas + ql;\r\n"
        "}\r\n"
        "[gpu_kernel(32)]\r\n"
        "void W5E2ECoherentF32AtomicKernel([globallycoherent] mut GpuSpan<f32> rwSpan, [globallycoherent] mut GpuRWRawBuffer rwRaw, mut W5E2ECoherentBundle bundle, mut GpuSpan<f32> outVals){\r\n"
        "    const u32 tid = GpuIndex();\r\n"
        "    const f32 roLoaded = bundle.roBuf.asStructuredBuffer().Load(cast<i32>(tid));\r\n"
        "    const f32 sMin = rwSpan.atomicMin(tid, roLoaded);\r\n"
        "    const f32 sMax = rwSpan.atomicMax(tid, roLoaded + 1.0f);\r\n"
        "    const f32 sCas = rwSpan.atomicCompareExchange(tid, 0.0f, 2.0f);\r\n"
        "    const f32 rMin = rwRaw.atomicMinF32(tid * 4u, 1.0f);\r\n"
        "    const f32 rMax = rwRaw.atomicMaxF32(tid * 4u, 4.0f);\r\n"
        "    const f32 rCas = rwRaw.atomicCompareExchangeF32(tid * 4u, 1.0f, 5.0f);\r\n"
        "    bundle.rwBuf[tid] = sMin + sMax + sCas;\r\n"
        "    bundle.rwRaw.storeU32(tid * 4u, tid);\r\n"
        "    outVals[tid] = sCas + rMin + rMax + rCas;\r\n"
        "}\r\n"
        "[gpu_kernel(16)]\r\n"
        "void W5E2ECoopVecKernel(in GpuBuffer<u32> inVecBuf, in GpuBuffer<u32> matBuf, in GpuBuffer<u32> biasBuf, mut GpuBuffer<u32> rwOutMatBuf, mut GpuBuffer<u32> rwBiasBuf){\r\n"
        "    const CoopVec<f16, 16> cvIn = CoopVec<f16, 16>::load(inVecBuf.rawBuffer(), 0);\r\n"
        "    const CoopVec<f16, 16> cvRep = CoopVec<f16, 16>::replicate(cast<f16>(1.0f));\r\n"
        "    const CoopVec<f16, 16> cvSum = cvIn + cvRep;\r\n"
        "    const CoopVec<f16, 16> mm = coopVecMatMul<f16, 16>(cvSum, CoopVecComponentType::Float16, matBuf.rawBuffer(), 0, CoopVecComponentType::Float16, CoopVecMatrixLayout::InferencingOptimal, false, 32u);\r\n"
        "    const CoopVec<f16, 16> mma = coopVecMatMulAdd<f16, 16>(mm, CoopVecComponentType::Float16, matBuf.rawBuffer(), 0, CoopVecComponentType::Float16, biasBuf.rawBuffer(), 0, CoopVecComponentType::Float16, CoopVecMatrixLayout::InferencingOptimal, false, 32u);\r\n"
        "    coopVecOuterProductAccumulate(cvIn, mma, rwOutMatBuf.rawBuffer(), 0, 32u, CoopVecMatrixLayout::TrainingOptimal, CoopVecComponentType::Float16);\r\n"
        "    coopVecReduceSumAccumulate(mma, rwBiasBuf.rawBuffer(), 0);\r\n"
        "}\r\n"
        "[wavesize(16), gpu_kernel(16)]\r\n"
        "void W5E2ECpuWaveQuadCasKernel(\r\n"
        "    mut GpuSpan<u32> outBallotX,\r\n"
        "    mut GpuSpan<u32> outPrefixSum,\r\n"
        "    mut GpuSpan<u32> outPrefixProd,\r\n"
        "    mut GpuSpan<u32> outActiveProd,\r\n"
        "    mut GpuSpan<u32> outActiveXor,\r\n"
        "    mut GpuSpan<u32> outQuadX,\r\n"
        "    mut GpuSpan<u32> outQuadLane2,\r\n"
        "    mut GpuSpan<f32> casSpan,\r\n"
        "    mut GpuSpan<u32> outCasBits\r\n"
        "){\r\n"
        "    const u32 tid = GpuIndex();\r\n"
        "    const u32x4 ballot = WaveActiveBallot((tid & 1u) == 0u);\r\n"
        "    u32 pf = 1u;\r\n"
        "    if(tid == 1u){ pf = 2u; }\r\n"
        "    if(tid == 2u){ pf = 3u; }\r\n"
        "    outBallotX[tid] = ballot.x;\r\n"
        "    outPrefixSum[tid] = WavePrefixSum(tid + 1u);\r\n"
        "    outPrefixProd[tid] = WavePrefixProduct(pf);\r\n"
        "    outActiveProd[tid] = WaveActiveProduct(pf);\r\n"
        "    outActiveXor[tid] = WaveActiveBitXor(tid + 1u);\r\n"
        "    outQuadX[tid] = QuadReadAcrossX(tid + 10u);\r\n"
        "    outQuadLane2[tid] = QuadReadLaneAt(tid + 10u, 2u);\r\n"
        "    if(tid == 0u){\r\n"
        "        casSpan[0u] = -0.0f;\r\n"
        "        outCasBits[0u] = bit_cast<u32>(casSpan.atomicCompareExchange(0u, 0.0f, 1.0f));\r\n"
        "        outCasBits[1u] = bit_cast<u32>(casSpan.atomicCompareExchange(0u, -0.0f, 2.0f));\r\n"
        "        outCasBits[2u] = bit_cast<u32>(casSpan[0u]);\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    result = run_adhd_compiler(compiler, ['--input', str(adhd_file), '--output', str(shaders_out)], cwd=root)
    if result.returncode != 0:
        raise AssertionError(f"wave5a CLI compile failed:\n{result.stdout}\n{result.stderr}")

    slangi = shaders_out / "wave5a_hw_features.adhd.slangi"
    if not slangi.is_file():
        raise AssertionError(f"missing generated wave5a .slangi: {slangi}")
    slang_text = slangi.read_text(encoding="utf-8", errors="replace")

    v15_caps = [
        "-capability", "spvGroupNonUniform",
        "-capability", "spvGroupNonUniformBallot",
        "-capability", "spvGroupNonUniformVote",
        "-capability", "spvGroupNonUniformArithmetic",
        "-capability", "spvGroupNonUniformQuad",
        "-capability", "spvInt64Atomics",
        "-capability", "spvAtomicFloat32AddEXT",
        "-capability", "spvAtomicFloat32MinMaxEXT",
        "-capability", "spvShaderNonUniform",
    ]
    for entry in ("W5E2EPtrWaveQuadKernel", "W5E2ECoherentF32AtomicKernel", "W5E2ECpuWaveQuadCasKernel"):
        spv_out = shaders_out / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi, 'compute', entry, out_path=spv_out, emit_directly=True, profile='spirv_1_5', extra_args=[*v15_caps], cwd=shaders_out, label=entry)

    coop_spv = shaders_out / "W5E2ECoopVecKernel.spv"
    compile_slang_spirv(compiler, slangi, 'compute', 'W5E2ECoopVecKernel', out_path=coop_spv, emit_directly=True, profile='spirv_1_6', cwd=shaders_out, target_env='vulkan1.3', label='W5E2ECoopVecKernel')

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w5_driver.cpp"
        driver_exe = out_dir / "w5_driver"
        driver_cpp.write_text(
            '#include "impl/w5/wave5a_hw_features.adhd.h"\n'
            "#include <cassert>\n"
            "#include <new>\n"
            "#include <vector>\n\n"
            "int main(){\n"
            "    using namespace NWB;\n"
            "    assert(W5E2EPtrWaveQuadKernelGpuKernel::s_WaveSize == 32u);\n"
            "    assert(W5E2ECpuWaveQuadCasKernelGpuKernel::s_WaveSize == 16u);\n"
            "    assert(W5E2EPtrWaveQuadKernelGpuKernel::s_SupportsCpuRun);\n"
            "    assert(!W5E2ECoopVecKernelGpuKernel::s_SupportsCpuRun);\n"
            "    std::vector<::u32> outBallot(16u, 0u);\n"
            "    std::vector<::u32> outPSum(16u, 0u);\n"
            "    std::vector<::u32> outPProd(16u, 0u);\n"
            "    std::vector<::u32> outAProd(16u, 0u);\n"
            "    std::vector<::u32> outAXor(16u, 0u);\n"
            "    std::vector<::u32> outQX(16u, 0u);\n"
            "    std::vector<::u32> outQL2(16u, 0u);\n"
            "    std::vector<::f32> casVec(1u, 0.0f);\n"
            "    std::vector<::u32> casBits(3u, 0u);\n"
            "    W5E2ECpuWaveQuadCasKernelGpuKernel::RunCpu(\n"
            "        16u,\n"
            "        ::Span<::u32>(outBallot.data(), outBallot.size()),\n"
            "        ::Span<::u32>(outPSum.data(), outPSum.size()),\n"
            "        ::Span<::u32>(outPProd.data(), outPProd.size()),\n"
            "        ::Span<::u32>(outAProd.data(), outAProd.size()),\n"
            "        ::Span<::u32>(outAXor.data(), outAXor.size()),\n"
            "        ::Span<::u32>(outQX.data(), outQX.size()),\n"
            "        ::Span<::u32>(outQL2.data(), outQL2.size()),\n"
            "        ::Span<::f32>(casVec.data(), casVec.size()),\n"
            "        ::Span<::u32>(casBits.data(), casBits.size())\n"
            "    );\n"
            "    assert(outBallot[0] == 0x5555u);\n"
            "    assert(outPSum[3] == 6u);\n"
            "    assert(outPProd[3] == 6u);\n"
            "    assert(outAProd[0] == 6u);\n"
            "    assert(outAXor[0] == 16u);\n"
            "    assert(outQX[0] == 11u && outQX[1] == 10u);\n"
            "    assert(outQL2[0] == 12u && outQL2[5] == 16u);\n"
            "    assert(casBits[0] == 0x80000000u && casBits[1] == 0x80000000u && casBits[2] == 0x40000000u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, shaders_out / 'wave5a_hw_features.adhd.cpp'], out_dir, driver_exe, cwd=root, run_cwd=root, build_timeout=30, run_timeout=30, label='C++ harness')

    print("PASS: wave5a e2e CLI tests")


def run_wave5b_textures_and_multi_tlas_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    out_dir = root / "wave5b_e2e_out"
    shaders_out = out_dir / "impl" / "w5b"
    out_dir.mkdir(parents=True, exist_ok=True)
    shaders_out.mkdir(parents=True, exist_ok=True)

    adhd_file = root / "wave5b_textures_multi_tlas.adhd"
    adhd_file.write_text(
        "[gpu_kernel(32)]\r\n"
        "void W5BE2ETexturesKernel(\r\n"
        "    in GpuTexture1D<f32x4> tex1d,\r\n"
        "    [globallycoherent] mut GpuRWTexture1D<u32> rwTex1d,\r\n"
        "    in GpuTexture2DMS<f32x4> tex2dms,\r\n"
        "    in GpuTextureCubeArray<f32x4> texCubeArr,\r\n"
        "    in GpuSampler samp,\r\n"
        "    in GpuSamplerComparison cmpSamp,\r\n"
        "    mut GpuSpan<f32x4> outFloats,\r\n"
        "    mut GpuSpan<u32> outWords\r\n"
        "){\r\n"
        "    const u32 tid = GpuIndex();\r\n"
        "    const u32 d1 = tex1d.getDimensions();\r\n"
        "    const u32 rw1 = rwTex1d.getDimensions();\r\n"
        "    const u32x3u d2ms = tex2dms.getDimensions();\r\n"
        "    const u32x3u dcube = texCubeArr.getDimensions();\r\n"
        "    const f32x4 s1 = tex1d.sampleLevel(samp, 0.5f, 0.0f);\r\n"
        "    const f32 c1 = tex1d.sampleCmpLevelZero(cmpSamp, 0.5f, 0.25f);\r\n"
        "    const f32x4 l1 = tex1d.load(i32x2u(0, 0));\r\n"
        "    const f32x4 ms = tex2dms.load(i32x2u(0, 0), 0);\r\n"
        "    const f32x4 ca = texCubeArr.sampleLevel(samp, f32x4u(1.0f, 0.0f, 0.0f, 0.0f), 0.0f);\r\n"
        "    const f32x4 gr = texCubeArr.gatherRed(samp, f32x4u(0.0f, 1.0f, 0.0f, 0.0f));\r\n"
        "    const f32 cc = texCubeArr.sampleCmpLevelZero(cmpSamp, f32x4u(0.0f, 0.0f, 1.0f, 0.0f), 0.5f);\r\n"
        "    const u32 prev = rwTex1d.atomicAdd(tid, 1u);\r\n"
        "    rwTex1d.store(tid, prev + 2u);\r\n"
        "    outFloats[tid] = f32x4(VectorSingle(s1) + VectorSingle(l1) + VectorSingle(ms) + VectorSingle(ca) + VectorSingle(gr) + VectorSingle(c1, cc, 0.0f, 1.0f));\r\n"
        "    outWords[tid] = d1 + rw1 + d2ms.z + dcube.z + prev;\r\n"
        "}\r\n"
        "[gpu_kernel(16)]\r\n"
        "void W5BE2EMultiTlasKernel(in GpuAccelStruct tlasA, in GpuAccelStruct tlasB, mut GpuSpan<u32> outHits){\r\n"
        "    RayQuery<RAY_FLAG_NONE> rqA;\r\n"
        "    RayQuery<RAY_FLAG_NONE> rqB;\r\n"
        "    RayDesc ray;\r\n"
        "    ray.Origin = f32x3u(0.0f, 0.0f, 0.0f);\r\n"
        "    ray.TMin = 0.01f;\r\n"
        "    ray.Direction = f32x3u(0.0f, 0.0f, 1.0f);\r\n"
        "    ray.TMax = 100.0f;\r\n"
        "    rqA.TraceRayInline(tlasA.get(), 0u, 0xffu, ray);\r\n"
        "    rqB.TraceRayInline(tlasB.get(), 0u, 0xffu, ray);\r\n"
        "    u32 hits = 0u;\r\n"
        "    if(rqA.Proceed()){ hits += 1u; }\r\n"
        "    if(rqB.Proceed()){ hits += 2u; }\r\n"
        "    outHits[GpuIndex()] = hits;\r\n"
        "}\r\n"
        "[gpu_kernel(8, 1, 1)]\r\n"
        "void W5BE2ENativeTexGlobalsKernel(in GpuTexture1D<f32x4> g_NativeTex1D, mut GpuRWTexture1D<u32> g_NativeRwTex1D, in GpuTexture2DMS<f32x4> g_NativeTex2DMS, in GpuTextureCubeArray<f32x4> g_NativeTexCubeArr, in GpuSampler g_NativeSampler, mut GpuSpan<f32x4> g_NativeOut){\r\n"
        "    const u32x3u tid = GpuIndex3();\r\n"
        "    const f32x4 t1 = g_NativeTex1D.sampleLevel(g_NativeSampler, 0.5f, 0.0f);\r\n"
        "    const f32x4 ms = g_NativeTex2DMS.load(i32x2u(0, 0), 0);\r\n"
        "    const f32x4 ca = g_NativeTexCubeArr.sampleLevel(g_NativeSampler, f32x4u(1.0f, 0.0f, 0.0f, 0.0f), 0.0f);\r\n"
        "    const f32x4 gr = g_NativeTexCubeArr.gatherRed(g_NativeSampler, f32x4u(0.0f, 1.0f, 0.0f, 0.0f));\r\n"
        "    g_NativeRwTex1D.store(tid.x, g_NativeRwTex1D.load(tid.x) + 1u);\r\n"
        "    g_NativeOut[tid.x] = f32x4(VectorSingle(t1) + VectorSingle(ms) + VectorSingle(ca) + VectorSingle(gr));\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    result = run_adhd_compiler(compiler, ['--input', str(adhd_file), '--output', str(shaders_out)], cwd=root)
    if result.returncode != 0:
        raise AssertionError(f"wave5b CLI compile failed:\n{result.stdout}\n{result.stderr}")

    slangi = shaders_out / "wave5b_textures_multi_tlas.adhd.slangi"
    header = shaders_out / "wave5b_textures_multi_tlas.adhd.h"
    if not slangi.is_file() or not header.is_file():
        raise AssertionError(f"missing generated wave5b outputs under {shaders_out}")
    hdr_text = header.read_text(encoding="utf-8", errors="replace")
    if "GpuResourceKind::Texture1D" not in hdr_text or "GpuResourceKind::Texture2DMS" not in hdr_text or "GpuResourceKind::TextureCubeArray" not in hdr_text:
        raise AssertionError(f"wave5b header missing expected texture GpuResourceKind entries:\n{hdr_text}")
    if hdr_text.count("GpuResourceKind::AccelStruct") < 2:
        raise AssertionError(f"wave5b header missing 2 AccelStruct resource bindings:\n{hdr_text}")

    v15_caps = [
        "-capability", "spvRayQueryKHR",
        "-capability", "spvShaderNonUniform",
    ]
    for entry in ("W5BE2ETexturesKernel", "W5BE2EMultiTlasKernel", "W5BE2ENativeTexGlobalsKernel"):
        spv_out = shaders_out / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi, 'compute', entry, out_path=spv_out, emit_directly=True, profile='spirv_1_5', extra_args=[*v15_caps], cwd=shaders_out, label=entry)

    entry = "W5BE2EMultiTlasKernel"
    asm_path, _ = compile_slang_spirv(
        compiler, slangi, "compute", entry, target="spirv-asm",
        out_path=shaders_out / f"{entry}.spvasm", emit_directly=True,
        profile="spirv_1_5", extra_args=v15_caps, cwd=shaders_out,
    )
    asm = asm_path.read_text(encoding="utf-8", errors="replace")
    addresses = re.findall(r"OpConvertUToAccelerationStructureKHR\s+%\S+\s+(%\S+)", asm)
    if len(set(addresses)) != 2 or "OpCapability Int64" in asm:
        raise AssertionError(f"{entry} requires two independent two-word TLAS addresses without shaderInt64\n{asm}")

    print("PASS: wave5b e2e CLI tests")


def run_wave5c_spec_constants_and_wavesize_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    out_dir = root / "wave5c_e2e_out"
    shaders_out = out_dir / "impl" / "w5c"
    out_dir.mkdir(parents=True, exist_ok=True)
    shaders_out.mkdir(parents=True, exist_ok=True)

    adhd_file = shaders_out / "wave5c_spec_wavesize.adhd"
    adhd_file.write_text(
        "[cpp_header(\"<core/graphics/rhi/shader.h>\"), cpp_name(\"::NWB::Core::ShaderSpecialization\")]\r\n"
        "extern class ShaderSpecialization{\r\n"
        "    u32 constantID;\r\n"
        "    u32 rawBits()const;\r\n"
        "}\r\n"
        "[spec_const]\r\n"
        "const u32 c_Mode = 7u;\r\n"
        "[spec_const]\r\n"
        "const b8 c_Enable = true;\r\n"
        "[spec_const]\r\n"
        "const f32 c_Gain = 2.5f;\r\n"
        "[spec_const]\r\n"
        "const i32 c_Offset = -3;\r\n"
        "u32 HelperReadSpec(in u32 x){\r\n"
        "    if(c_Enable)\r\n"
        "        return x + c_Mode;\r\n"
        "    return x;\r\n"
        "}\r\n"
        "[gpu_kernel(32), wavesize(32)]\r\n"
        "void W5CE2ESpecKernel(mut GpuSpan<u32> outWords, mut GpuSpan<f32> outFloats){\r\n"
        "    const u32 tid = GpuIndex();\r\n"
        "    outWords[tid] = HelperReadSpec(tid);\r\n"
        "    outFloats[tid] = c_Gain + cast<f32>(c_Offset);\r\n"
        "}\r\n"
        "[gpu_kernel(16)]\r\n"
        "void W5CE2EDefaultWaveKernel(mut GpuSpan<u32> outWords){\r\n"
        "    outWords[GpuIndex()] = c_Mode;\r\n"
        "}\r\n"
        "class W5CE2EVOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "}\r\n"
        "[rt_formats(\"RGBA16_FLOAT\")]\r\n"
        "class W5CE2EPipe{\r\n"
        "    [wavesize(64)]\r\n"
        "    public W5CE2EVOut vertex(){\r\n"
        "        W5CE2EVOut o;\r\n"
        "        o.svPos = f32x4(0.0f);\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    [wavesize(32)]\r\n"
        "    public f32x4 fragment(in W5CE2EVOut v){\r\n"
        "        return f32x4(VectorSingle(v.svPos) + VectorSingle(c_Gain, 0.0f, 0.0f, 1.0f));\r\n"
        "    }\r\n"
        "    [numthreads(16, 1, 1), wavesize(16)]\r\n"
        "    public void compute(mut GpuSpan<u32> outWords){\r\n"
        "        outWords[GpuIndex()] = c_Mode;\r\n"
        "    }\r\n"
        "}\r\n"
        "class WaveAwareMockGuard{\r\n"
        "    private mut WaveAwareMockCmd m_owner;\r\n"
        "    public WaveAwareMockGuard(mut WaveAwareMockCmd owner){ this.m_owner = owner; }\r\n"
        "    public ~WaveAwareMockGuard(){ this.m_owner.restoredCount = this.m_owner.restoredCount + 1u; }\r\n"
        "}\r\n"
        "class WaveAwareMockCmd{\r\n"
        "    public u32 bindCalls = 0u;\r\n"
        "    public u32 lastWaveSize = 0u;\r\n"
        "    public u32 pushedCount = 0u;\r\n"
        "    public u32 restoredCount = 0u;\r\n"
        "    public WaveAwareMockGuard pushSpecializations(in Span<ShaderSpecialization> specs){\r\n"
        "        this.pushedCount = this.pushedCount + cast<u32>(specs.size());\r\n"
        "        return WaveAwareMockGuard(this);\r\n"
        "    }\r\n"
        "    public void bindKernel(in Name id, in StringView v, in u32 requiredWaveSize){\r\n"
        "        this.bindCalls = this.bindCalls + 1u;\r\n"
        "        this.lastWaveSize = requiredWaveSize;\r\n"
        "    }\r\n"
        "    public b8 lastBindSucceeded()const{ return true; }\r\n"
        "    public b8 hasCommandRecordingFailed()const{ return false; }\r\n"
        "    public void declareKernelResources<B>(in B b){}\r\n"
        "    public void setPushConstants<P>(in P p){}\r\n"
        "    public void dispatch(in u32 x, in u32 y, in u32 z){}\r\n"
        "}\r\n"
        "u32 Verify5CHostValues(\r\n"
        "    mut WaveAwareMockCmd waveCmd,\r\n"
        "    mut GpuSpan<u32> outWords,\r\n"
        "    mut GpuSpan<f32> outFloats\r\n"
        "){\r\n"
        "    const u32 kw = GpuWaveSize(W5CE2ESpecKernel);\r\n"
        "    const u32 dw = GpuWaveSize(W5CE2EDefaultWaveKernel);\r\n"
        "    const u32 vw = GpuWaveSize(W5CE2EPipe, \"vertex\");\r\n"
        "    const u32 fw = GpuWaveSize(W5CE2EPipe, \"fragment\");\r\n"
        "    const u32 cw = GpuWaveSize(W5CE2EPipe, \"compute\");\r\n"
        "    const u32 enableId = GpuSpecConstId(c_Enable);\r\n"
        "    const u32 gainId = GpuSpecConstId(c_Gain);\r\n"
        "    const u32 modeId = GpuSpecConstId(c_Mode);\r\n"
        "    const u32 offsetId = GpuSpecConstId(c_Offset);\r\n"
        "    const ShaderSpecialization singleDef = GpuSpecConst(c_Mode);\r\n"
        "    const ShaderSpecialization singleOv = GpuSpecConst(c_Mode, 11u);\r\n"
        "    const auto defSpecs = GpuBuildSpecializations(W5CE2ESpecKernel);\r\n"
        "    const auto ovSpecs = GpuBuildSpecializations(W5CE2ESpecKernel, false, 4.0f, 19u, -5);\r\n"
        "    W5CE2ESpecKernel::SpecConstants spec;\r\n"
        "    spec.c_Enable = false;\r\n"
        "    spec.c_Gain = 4.0f;\r\n"
        "    spec.c_Mode = 19u;\r\n"
        "    spec.c_Offset = -5;\r\n"
        "    GpuDispatch(waveCmd, W5CE2ESpecKernel, spec, 8u, outWords, outFloats);\r\n"
        "    GpuDispatch(waveCmd, W5CE2EDefaultWaveKernel, 8u, outWords);\r\n"
        "    GpuDispatchGroups(waveCmd, W5CE2EPipe, 1u, 1u, 1u, outWords);\r\n"
        "    if(kw != 32u || dw != 0u || vw != 64u || fw != 32u || cw != 16u)\r\n"
        "        return 1u;\r\n"
        "    if((modeId & 0x80000000u) != 0u || singleDef.constantID != modeId || singleDef.rawBits() != 7u || singleOv.rawBits() != 11u)\r\n"
        "        return 2u;\r\n"
        "    if(enableId == gainId || enableId == modeId || enableId == offsetId || modeId == gainId || modeId == offsetId || gainId == offsetId)\r\n"
        "        return 7u;\r\n"
        "    if(defSpecs.size() != 4u || defSpecs[0u].constantID != enableId || defSpecs[0u].rawBits() != 1u || defSpecs[1u].constantID != gainId || defSpecs[1u].rawBits() != bit_cast<u32>(2.5f) || defSpecs[2u].constantID != modeId || defSpecs[2u].rawBits() != 7u || defSpecs[3u].constantID != offsetId || defSpecs[3u].rawBits() != cast<u32>(-3))\r\n"
        "        return 3u;\r\n"
        "    if(ovSpecs[0u].rawBits() != 0u || ovSpecs[1u].rawBits() != bit_cast<u32>(4.0f) || ovSpecs[2u].rawBits() != 19u || ovSpecs[3u].rawBits() != cast<u32>(-5))\r\n"
        "        return 4u;\r\n"
        "    if(waveCmd.bindCalls != 3u || waveCmd.lastWaveSize != 16u || waveCmd.pushedCount != 4u || waveCmd.restoredCount != 1u)\r\n"
        "        return 5u;\r\n"
        "    return 0u;\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    result = run_adhd_compiler(compiler, ['--input', str(adhd_file), '--output', str(shaders_out)], cwd=root)
    if result.returncode != 0:
        raise AssertionError(f"wave5c CLI compile failed:\n{result.stdout}\n{result.stderr}")

    bad_retired = shaders_out / "bad_retired_spec.adhd"
    bad_retired.write_text("[vk_constant_id(0)]\r\nconst u32 c_Bad = 1u;\r\n", encoding="utf-8")
    if run_adhd_compiler(compiler, ['--input', str(bad_retired), '--output', str(shaders_out)], cwd=root).returncode == 0:
        raise AssertionError("expected retired [vk_constant_id] to fail CLI compilation")
    bad_arg = shaders_out / "bad_spec_arg.adhd"
    bad_arg.write_text("[spec_const(1)]\r\nconst u32 c_Bad = 1u;\r\n", encoding="utf-8")
    if run_adhd_compiler(compiler, ['--input', str(bad_arg), '--output', str(shaders_out)], cwd=root).returncode == 0:
        raise AssertionError("expected parameterized [spec_const(1)] to fail CLI compilation")

    slangi = shaders_out / "wave5c_spec_wavesize.adhd.slangi"
    header = shaders_out / "wave5c_spec_wavesize.adhd.h"
    cpp_file = shaders_out / "wave5c_spec_wavesize.adhd.cpp"
    if not slangi.is_file() or not header.is_file() or not cpp_file.is_file():
        raise AssertionError(f"missing generated wave5c outputs under {shaders_out}")

    for stage, entry in (
        ("compute", "W5CE2ESpecKernel"),
        ("compute", "W5CE2EDefaultWaveKernel"),
        ("vertex", "W5CE2EPipe_vertex"),
        ("fragment", "W5CE2EPipe_fragment"),
        ("compute", "W5CE2EPipe_compute"),
    ):
        spv_out = shaders_out / f"{entry}.spv"
        compile_slang_spirv(compiler, slangi, stage, entry, out_path=spv_out, emit_directly=True, profile='spirv_1_5', cwd=shaders_out, label=entry)

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "w5c_driver.cpp"
        driver_exe = out_dir / "w5c_driver"
        driver_cpp.write_text(
            '#include "impl/w5c/wave5c_spec_wavesize.adhd.h"\n'
            "#include <cassert>\n"
            "int main(){\n"
            "    using namespace NWB;\n"
            "    WaveAwareMockCmd waveCmd{};\n"
            "    ::GpuSpan<::u32> outWords{};\n"
            "    ::GpuSpan<::f32> outFloats{};\n"
            "    assert(W5CE2ESpecKernelGpuKernel::s_WaveSize == 32u);\n"
            "    assert(W5CE2ESpecKernelGpuKernel::s_SpecConstCount == 4u);\n"
            "    assert(W5CE2EDefaultWaveKernelGpuKernel::s_WaveSize == 0u);\n"
            "    assert(W5CE2EDefaultWaveKernelGpuKernel::s_SpecConstCount == 1u);\n"
            "    assert(W5CE2EPipe::s_VertexWaveSize == 64u);\n"
            "    assert(W5CE2EPipe::s_FragmentWaveSize == 32u);\n"
            "    assert(W5CE2EPipe::s_ComputeWaveSize == 16u);\n"
            "    assert(W5CE2EPipe::s_SpecConstCount == 2u);\n"
            "    const ::u32 rc = Verify5CHostValues(waveCmd, outWords, outFloats);\n"
            "    assert(rc == 0u);\n"
            "    ::u32 cpuWords[4] = {};\n"
            "    ::f32 cpuFloats[4] = {};\n"
            "    W5CE2ESpecKernelGpuKernel::RunCpu(4u, ::Span<::u32>(cpuWords, 4u), ::Span<::f32>(cpuFloats, 4u));\n"
            "    assert(cpuWords[2] == 9u && cpuFloats[2] == -0.5f);\n"
            "    W5CE2ESpecKernelGpuKernel::SpecConstants cpuSpec{};\n"
            "    cpuSpec.c_Enable = false;\n"
            "    cpuSpec.c_Gain = 4.0f;\n"
            "    cpuSpec.c_Mode = 19u;\n"
            "    cpuSpec.c_Offset = -5;\n"
            "    W5CE2ESpecKernelGpuKernel::RunCpu(cpuSpec, 4u, ::Span<::u32>(cpuWords, 4u), ::Span<::f32>(cpuFloats, 4u));\n"
            "    assert(cpuWords[2] == 2u && cpuFloats[2] == -1.0f);\n"
            "    return rc == 0u ? 0 : static_cast<int>(rc);\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, cpp_file], out_dir, driver_exe, cwd=root, run_cwd=root, build_timeout=30, run_timeout=30, label='C++ harness')

    print("PASS: wave5c e2e CLI tests")


def run_wave_a_material_host_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    slangc = require_slangc(compiler)

    out_dir = root / "wave_a_mat_e2e_out"
    shaders_out = out_dir / "impl" / "wa"
    out_dir.mkdir(parents=True, exist_ok=True)
    shaders_out.mkdir(parents=True, exist_ok=True)

    adhd_file = shaders_out / "wave_a_material_host.adhd"
    adhd_file.write_text(
        "[material_context]\r\n"
        "class WaMatCtx{\r\n"
        "    public GpuSpan<u32> constWords;\r\n"
        "    public GpuSpan<u32> mutWords;\r\n"
        "}\r\n"
        "class WaCpuMatCtx{\r\n"
        "    public Span<u32> constWords;\r\n"
        "    public Span<u32> mutWords;\r\n"
        "}\r\n"
        "[material_instance]\r\n"
        "class WaMatInst{\r\n"
        "    public u32 instanceWordBase = 0u;\r\n"
        "}\r\n"
        "WaMatInst LoadWaMatInst(in WaMatCtx material){\r\n"
        "    WaMatInst inst;\r\n"
        "    inst.instanceWordBase = 0u;\r\n"
        "    return inst;\r\n"
        "}\r\n"
        "f32x4 LoadWaConstFloat4(in WaMatCtx material, in u32 offset){\r\n"
        "    const u32 w = offset >> 2u;\r\n"
        "    return f32x4(AsFloat(material.constWords[w]), AsFloat(material.constWords[w + 1u]), AsFloat(material.constWords[w + 2u]), AsFloat(material.constWords[w + 3u]));\r\n"
        "}\r\n"
        "u32 LoadWaConstU32(in WaMatCtx material, in u32 offset){\r\n"
        "    return material.constWords[offset >> 2u];\r\n"
        "}\r\n"
        "b8 LoadWaConstBool(in WaMatCtx material, in u32 offset){\r\n"
        "    return ((material.constWords[offset >> 2u] >> ((offset & 3u) * 8u)) & 0xffu) != 0u;\r\n"
        "}\r\n"
        "i8x2 LoadWaConstChar2(in WaMatCtx material, in u32 offset){\r\n"
        "    const u32 b0 = (material.constWords[offset >> 2u] >> ((offset & 3u) * 8u)) & 0xffu;\r\n"
        "    const u32 off1 = offset + 1u;\r\n"
        "    const u32 b1 = (material.constWords[off1 >> 2u] >> ((off1 & 3u) * 8u)) & 0xffu;\r\n"
        "    const i32 s0 = cast<i32>(b0 & 0x7fu) - cast<i32>(b0 & 0x80u);\r\n"
        "    const i32 s1 = cast<i32>(b1 & 0x7fu) - cast<i32>(b1 & 0x80u);\r\n"
        "    return i8x2(cast<i8>(s0), cast<i8>(s1));\r\n"
        "}\r\n"
        "u16 LoadWaConstU16(in WaMatCtx material, in u32 offset){\r\n"
        "    return cast<u16>((material.constWords[offset >> 2u] >> ((offset & 2u) * 8u)) & 0xffffu);\r\n"
        "}\r\n"
        "f16x2 LoadWaConstHalf2(in WaMatCtx material, in u32 offset){\r\n"
        "    const u32 w0 = material.constWords[offset >> 2u];\r\n"
        "    u32 lo = 0u;\r\n"
        "    u32 hi = 0u;\r\n"
        "    if((offset & 2u) == 0u){\r\n"
        "        lo = w0 & 0xffffu;\r\n"
        "        hi = (w0 >> 16u) & 0xffffu;\r\n"
        "    }\r\n"
        "    else{\r\n"
        "        const u32 w1 = material.constWords[(offset >> 2u) + 1u];\r\n"
        "        lo = (w0 >> 16u) & 0xffffu;\r\n"
        "        hi = w1 & 0xffffu;\r\n"
        "    }\r\n"
        "    return f16x2(cast<f16>(F16ToF32(lo)), cast<f16>(F16ToF32(hi)));\r\n"
        "}\r\n"
        "f16 LoadWaMutHalf(in WaMatCtx material, in WaMatInst instance, in u32 offset){\r\n"
        "    const u32 w = instance.instanceWordBase + (offset >> 2u);\r\n"
        "    return cast<f16>(F16ToF32((material.mutWords[w] >> ((offset & 2u) * 8u)) & 0xffffu));\r\n"
        "}\r\n"
        "f16x3 LoadWaMutHalf3(in WaMatCtx material, in WaMatInst instance, in u32 offset){\r\n"
        "    const u32 w0 = material.mutWords[instance.instanceWordBase + (offset >> 2u)];\r\n"
        "    const u32 w1 = material.mutWords[instance.instanceWordBase + ((offset + 4u) >> 2u)];\r\n"
        "    u32 s0 = 0u;\r\n"
        "    u32 s1 = 0u;\r\n"
        "    u32 s2 = 0u;\r\n"
        "    if((offset & 2u) == 0u){\r\n"
        "        s0 = w0 & 0xffffu;\r\n"
        "        s1 = (w0 >> 16u) & 0xffffu;\r\n"
        "        s2 = w1 & 0xffffu;\r\n"
        "    }\r\n"
        "    else{\r\n"
        "        s0 = (w0 >> 16u) & 0xffffu;\r\n"
        "        s1 = w1 & 0xffffu;\r\n"
        "        s2 = (w1 >> 16u) & 0xffffu;\r\n"
        "    }\r\n"
        "    return f16x3(cast<f16>(F16ToF32(s0)), cast<f16>(F16ToF32(s1)), cast<f16>(F16ToF32(s2)));\r\n"
        "}\r\n"
        "f16x4 LoadWaMutHalf4(in WaMatCtx material, in WaMatInst instance, in u32 offset){\r\n"
        "    const u32 w0 = material.mutWords[instance.instanceWordBase + (offset >> 2u)];\r\n"
        "    const u32 w1 = material.mutWords[instance.instanceWordBase + (offset >> 2u) + 1u];\r\n"
        "    return f16x4(cast<f16>(F16ToF32(w0 & 0xffffu)), cast<f16>(F16ToF32((w0 >> 16u) & 0xffffu)), cast<f16>(F16ToF32(w1 & 0xffffu)), cast<f16>(F16ToF32((w1 >> 16u) & 0xffffu)));\r\n"
        "}\r\n"
        "f32 LoadWaMutFloat(in WaMatCtx material, in WaMatInst instance, in u32 offset){\r\n"
        "    return AsFloat(material.mutWords[instance.instanceWordBase + (offset >> 2u)]);\r\n"
        "}\r\n"
        "[material_constant]\r\n"
        "class WaPbrConst{\r\n"
        "    public b8 twoSided = true;\r\n"
        "    public i8x2 biasPair = i8x2(-2, 5);\r\n"
        "    public u16 flags = 0x1234u;\r\n"
        "    public f16x2 uvScale = f16x2(1.0h, 2.0h);\r\n"
        "    public f32x4 baseColor = f32x4(1.0f, 0.5f, 0.0f, 1.0f);\r\n"
        "    public GpuTexture2D<f32x4> albedoTex;\r\n"
        "    public GpuSampler albedoSampler;\r\n"
        "}\r\n"
        "[material_mutable]\r\n"
        "class WaPbrMutable{\r\n"
        "    public f16x4 tint = f16x4(1.0h, 0.5h, 0.25h, 1.0h);\r\n"
        "    public f16 roughness = 0.25h;\r\n"
        "    public f16x3 specularF0 = f16x3(0.04h, 0.08h, 0.12h);\r\n"
        "    public f32 emissiveScale = 3.0f;\r\n"
        "}\r\n"
        "class WaPbrMaterial{\r\n"
        "    public WaPbrConst constant;\r\n"
        "    public WaPbrMutable dynamic;\r\n"
        "}\r\n"
        "[gpu_kernel(1)]\r\n"
        "void WaMaterialLoadKernel(in WaMatCtx ctx, in WaMatInst inst, mut GpuSpan<f32> outFloats){\r\n"
        "    const WaPbrMaterial m = GpuLoadMaterial<WaPbrMaterial>(ctx, inst);\r\n"
        "    outFloats[0] = cast<f32>(m.dynamic.tint.y) + cast<f32>(m.dynamic.roughness) + cast<f32>(m.dynamic.specularF0.z) + m.dynamic.emissiveScale + m.constant.baseColor.x + cast<f32>(m.constant.uvScale.y);\r\n"
        "}\r\n"
        "u64 QueryHashGeneric<T>(){\r\n"
        "    return MaterialLayoutHash<T>();\r\n"
        "}\r\n"
        "u32 QueryMutSizeGeneric<T>(){\r\n"
        "    return MaterialMutableByteSize<T>();\r\n"
        "}\r\n"
        "b8 OverlayPatchGeneric<TPatch>(in TPatch patch, mut Span<u8> bytes, mut Span<u8> mask){\r\n"
        "    return MaterialPackMutablePatch(patch, bytes, mask);\r\n"
        "}\r\n"
        "b8 HostRunMaterialChecks(\r\n"
        "    mut Span<u32> constWords,\r\n"
        "    mut Span<u32> mutWords,\r\n"
        "    mut Span<u8> outConstBytes,\r\n"
        "    mut Span<u8> outMutBytes,\r\n"
        "    mut Span<u8> outPatchBytes,\r\n"
        "    mut Span<u8> outPatchMask,\r\n"
        "    mut Span<f32> outKernelResult\r\n"
        "){\r\n"
        "    if(QueryHashGeneric<WaPbrMaterial>() != MaterialLayoutHash<WaPbrMaterial>())\r\n"
        "        return false;\r\n"
        "    if(MaterialConstantByteSize<WaPbrMaterial>() != 36u || QueryMutSizeGeneric<WaPbrMaterial>() != 20u)\r\n"
        "        return false;\r\n"
        "    WaPbrMaterial mat;\r\n"
        "    mat.constant.albedoTex = GpuTexture2D<f32x4>(77u);\r\n"
        "    mat.constant.albedoSampler = GpuSampler(19u);\r\n"
        "    if(!MaterialPackConstant(mat, outConstBytes))\r\n"
        "        return false;\r\n"
        "    if(!MaterialPackMutable(mat, outMutBytes))\r\n"
        "        return false;\r\n"
        "    WaPbrMaterial unpacked;\r\n"
        "    unpacked.constant.twoSided = false;\r\n"
        "    unpacked.constant.flags = 0u;\r\n"
        "    unpacked.dynamic.emissiveScale = 0.0f;\r\n"
        "    if(!MaterialUnpackConstant(outConstBytes, unpacked))\r\n"
        "        return false;\r\n"
        "    if(!MaterialUnpackMutable(outMutBytes, unpacked))\r\n"
        "        return false;\r\n"
        "    if(!unpacked.constant.twoSided || unpacked.constant.flags != 0x1234u)\r\n"
        "        return false;\r\n"
        "    if(unpacked.constant.albedoTex.slot != 77u || unpacked.constant.albedoSampler.slot != 19u)\r\n"
        "        return false;\r\n"
        "    if(unpacked.dynamic.emissiveScale != 3.0f)\r\n"
        "        return false;\r\n"
        "    WaPbrMaterialPatch p1;\r\n"
        "    p1.dynamic.roughness = 0.75h;\r\n"
        "    WaPbrMaterialPatch p2;\r\n"
        "    p2.dynamic.emissiveScale = 7.5f;\r\n"
        "    if(!p1.hasAnyOverride() || !OverlayPatchGeneric<WaPbrMaterialPatch>(p1, outPatchBytes, outPatchMask))\r\n"
        "        return false;\r\n"
        "    if(!OverlayPatchGeneric<WaPbrMaterialPatch>(p2, outPatchBytes, outPatchMask))\r\n"
        "        return false;\r\n"
        "    WaCpuMatCtx ctx;\r\n"
        "    ctx.constWords = constWords;\r\n"
        "    WaMatInst inst;\r\n"
        "    inst.instanceWordBase = 0u;\r\n"
        "    ctx.mutWords = mutWords;\r\n"
        "    GpuRunCpu(WaMaterialLoadKernel, 1u, ctx, inst, outKernelResult);\r\n"
        "    return true;\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    result = run_adhd_compiler(compiler, ['--input', str(adhd_file), '--output', str(shaders_out), '--namespace', 'NWB'], cwd=out_dir)
    if result.returncode != 0:
        raise AssertionError(f"wave_a material CLI compile failed:\n{result.stdout}\n{result.stderr}")

    slangi = shaders_out / "wave_a_material_host.adhd.slangi"
    header = shaders_out / "wave_a_material_host.adhd.h"
    cpp_file = shaders_out / "wave_a_material_host.adhd.cpp"
    if not slangi.is_file() or not header.is_file() or not cpp_file.is_file():
        raise AssertionError(f"missing generated wave_a outputs under {shaders_out}")

    slang_text = slangi.read_text(encoding="utf-8", errors="replace")
    if "WaPbrMaterialPatch" in slang_text or "packMutablePatch" in slang_text:
        raise AssertionError("generated Slang leaked C++ host patch helpers")

    spv_out = shaders_out / "WaMaterialLoadKernel.spv"
    compile_slang_spirv(
        compiler,
        slangi,
        "compute",
        "WaMaterialLoadKernel",
        out_path=spv_out,
        emit_directly=True,
        profile="spirv_1_5",
        cwd=shaders_out,
        validate=True,
        label="wave_a",
        extra_context=slang_text,
    )

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "wa_driver.cpp"
        driver_exe = out_dir / "wa_driver"
        driver_cpp.write_text(
            '#include "impl/wa/wave_a_material_host.adhd.h"\n'
            "#include <cassert>\n"
            "#include <cmath>\n"
            "#include <cstring>\n"
            "#include <vector>\n"
            "#include <global/hash_utils.h>\n"
            "#include <global/name_hash.h>\n"
            "int main(){\n"
            "    using namespace NWB;\n"
            "    ::std::vector<::u8> constBytes(36u, 0xffu);\n"
            "    ::std::vector<::u8> mutBytes(20u, 0xffu);\n"
            "    ::std::vector<::u8> patchBytes(20u, 0u);\n"
            "    ::std::vector<::u8> patchMask(20u, 0u);\n"
            "    WaPbrMaterial initMat{};\n"
            "    initMat.constant.albedoTex = ::GpuTexture2D<::Float4>(77u);\n"
            "    initMat.constant.albedoSampler = ::GpuSampler(19u);\n"
            "    assert(initMat.packConstantBytes(constBytes));\n"
            "    assert(initMat.packMutableBytes(mutBytes));\n"
            "    // Verify deterministic zeroed padding byte at offset 3 (between biasPair@1+2 and flags@4)\n"
            "    assert(constBytes[0u] == 1u);\n"
            "    assert(constBytes[1u] == static_cast<::u8>(static_cast<::i8>(-2)));\n"
            "    assert(constBytes[2u] == 5u);\n"
            "    assert(constBytes[3u] == 0u);\n"
            "    assert(constBytes[10u] == 0u && constBytes[11u] == 0u);\n"
            "    ::std::vector<::u32> constWords(9u, 0u);\n"
            "    ::std::vector<::u32> mutWords(5u, 0u);\n"
            "    ::std::memcpy(constWords.data(), constBytes.data(), 36u);\n"
            "    ::std::memcpy(mutWords.data(), mutBytes.data(), 20u);\n"
            "    ::std::vector<::f32> outKernelResult(1u, 0.0f);\n"
            "    const ::b8 hostOk = HostRunMaterialChecks(\n"
            "        constWords,\n"
            "        mutWords,\n"
            "        constBytes,\n"
            "        mutBytes,\n"
            "        patchBytes,\n"
            "        patchMask,\n"
            "        outKernelResult\n"
            "    );\n"
            "    assert(hostOk);\n"
            "    // Verify patchMask: only roughness@8+2 and emissiveScale@16+4 set to 0xff; all other mask bytes stay 0\n"
            "    for(::usize i = 0u; i < patchMask.size(); ++i){\n"
            "        const ::b8 expectedSet = (i >= 8u && i < 10u) || (i >= 16u && i < 20u);\n"
            "        assert(patchMask[i] == (expectedSet ? 0xffu : 0x00u));\n"
            "    }\n"
            "    // Verify GpuRunCpu GpuLoadMaterial output: 0.5 + 0.25 + 0.12 + 3.0 + 1.0 + 2.0 = 6.87\n"
            "    assert(::std::fabs(outKernelResult[0u] - 6.87f) < 0.01f);\n"
            "    // Verify layout hash is non-zero, deterministic across Material vs MaterialPatch, and matches manual FNV-64 NWB_MATERIAL_TYPED_LAYOUT_V1\n"
            "    static_assert(WaPbrMaterial::s_MaterialTypedLayoutHash != 0ull);\n"
            "    static_assert(WaPbrMaterial::s_MaterialTypedLayoutHash == WaPbrMaterialPatch::s_MaterialTypedLayoutHash);\n"
            "    static_assert(WaPbrMaterial::s_MaterialConstantByteSize == 36u);\n"
            "    static_assert(WaPbrMaterial::s_MaterialMutableByteSize == 20u);\n"
            "    const ::BasicStringView<char> sHashHeader(\"NWB_MATERIAL_TYPED_LAYOUT_V1\");\n"
            "    ::u64 manualHash = ::s_Fnv64OffsetBasis;\n"
            "    for(const char ch : sHashHeader)\n"
            "        manualHash = ::UpdateFnv64Byte(manualHash, static_cast<::u8>(ch));\n"
            "    manualHash = ::UpdateFnv64U32LittleEndian(manualHash, 2u);\n"
            "    manualHash = ::UpdateFnv64U32LittleEndian(manualHash, 11u);\n"
            "    auto appendBlock = [&](const char* name, const ::u32 cls, const ::u32 fBegin, const ::u32 fCount, const ::u32 bSize){\n"
            "        const auto nh = ::ComputeNameHash(::BasicStringView<char>(name));\n"
            "        assert(nh.has_value());\n"
            "        manualHash = ::UpdateFnv64NameHash(manualHash, nh.value());\n"
            "        manualHash = ::UpdateFnv64U32LittleEndian(manualHash, cls);\n"
            "        manualHash = ::UpdateFnv64U32LittleEndian(manualHash, fBegin);\n"
            "        manualHash = ::UpdateFnv64U32LittleEndian(manualHash, fCount);\n"
            "        manualHash = ::UpdateFnv64U32LittleEndian(manualHash, bSize);\n"
            "    };\n"
            "    auto appendField = [&](const char* name, const ::u32 ft, const ::u32 off, const ::u32 w0, const ::u32 w1, const ::u32 w2, const ::u32 w3){\n"
            "        const auto nh = ::ComputeNameHash(::BasicStringView<char>(name));\n"
            "        assert(nh.has_value());\n"
            "        manualHash = ::UpdateFnv64NameHash(manualHash, nh.value());\n"
            "        manualHash = ::UpdateFnv64U32LittleEndian(manualHash, ft);\n"
            "        manualHash = ::UpdateFnv64U32LittleEndian(manualHash, off);\n"
            "        manualHash = ::UpdateFnv64U32LittleEndian(manualHash, w0);\n"
            "        manualHash = ::UpdateFnv64U32LittleEndian(manualHash, w1);\n"
            "        manualHash = ::UpdateFnv64U32LittleEndian(manualHash, w2);\n"
            "        manualHash = ::UpdateFnv64U32LittleEndian(manualHash, w3);\n"
            "    };\n"
            "    appendBlock(\"constant\", 1u, 0u, 7u, 36u);\n"
            "    appendBlock(\"dynamic\", 2u, 7u, 4u, 20u);\n"
            "    appendField(\"twoSided\", 1u, 0u, 1u, 0u, 0u, 0u);\n"
            "    appendField(\"biasPair\", 6u, 1u, (0x05u << 8u) | 0xfeu, 0u, 0u, 0u);\n"
            "    appendField(\"flags\", 17u, 4u, 0x1234u, 0u, 0u, 0u);\n"
            "    appendField(\"uvScale\", 30u, 6u, (0x4000u << 16u) | 0x3c00u, 0u, 0u, 0u);\n"
            "    appendField(\"baseColor\", 36u, 12u, 0x3f800000u, 0x3f000000u, 0u, 0x3f800000u);\n"
            "    appendField(\"albedoTex\", 37u, 28u, 0u, 0u, 0u, 0u);\n"
            "    appendField(\"albedoSampler\", 38u, 32u, 0u, 0u, 0u, 0u);\n"
            "    appendField(\"tint\", 32u, 0u, (0x3800u << 16u) | 0x3c00u, (0x3c00u << 16u) | 0x3400u, 0u, 0u);\n"
            "    appendField(\"roughness\", 29u, 8u, 0x3400u, 0u, 0u, 0u);\n"
            "    appendField(\"specularF0\", 31u, 10u, (::F32ToF16(0.08f) << 16u) | ::F32ToF16(0.04f), ::F32ToF16(0.12f), 0u, 0u);\n"
            "    appendField(\"emissiveScale\", 33u, 16u, 0x40400000u, 0u, 0u, 0u);\n"
            "    assert(manualHash == WaPbrMaterial::s_MaterialTypedLayoutHash);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, cpp_file], out_dir, driver_exe, cwd=root, run_cwd=root, build_timeout=30, run_timeout=30, label='C++ harness')

    probe_decls = (
        "type ProbeOffset = u32;\n"
        "[material_context] class ProbeContext{ public u32 base = 0u; }\n"
        "[material_instance] class ProbeInstance{ public u32 base = 0u; }\n"
        "[material_mutable] class ProbeBlock{ public f32 intensity = 1.0f; }\n"
        "class ProbeMaterial{ public ProbeBlock surface; }\n"
        "ProbeInstance Fetch(in ProbeContext c){ return ProbeInstance(); }\n"
        "f32 Unrelated(mut ProbeContext c, in ProbeInstance i, in u32 o){ return 0.0f; }\n"
        "f32 WrongOffset(in ProbeContext c, in ProbeInstance i, in i32 o){ return 0.0f; }\n"
    )
    fetch_instance = "ProbeInstance Another(in ProbeContext c){ return ProbeInstance(); }\n"
    read_field = "f32 ReadField(in ProbeContext c, in ProbeInstance i, in ProbeOffset offset){ return 1.0f; }\n"
    probe_cases = [
        ("explicit_instance", read_field + fetch_instance, "c, i", ""),
        ("implicit_instance", read_field + fetch_instance, "c", "ambiguous instance loaders"),
        ("duplicate_field", read_field + read_field.replace("ReadField", "SecondField"), "c", "ambiguous field loaders for 'surface.intensity'"),
        ("missing_field", "", "c", "requires a matching field loader for 'surface.intensity'"),
        ("retired_loader", "[material_loader]\n" + read_field, "c", "'[material_loader]' is retired"),
    ]
    for case, loaders, arguments, diagnostic in probe_cases:
        probe = shaders_out / f"loader_{case}.adhd"
        probe.write_text(
            probe_decls + loaders + "ProbeMaterial Check(in ProbeContext c, in ProbeInstance i){ "
            + f"return GpuLoadMaterial<ProbeMaterial>({arguments}); }}\n",
            encoding="utf-8",
        )
        checked = run_adhd_compiler(compiler, ["--input", probe, "--output", shaders_out, "--namespace", "NWB"],
                                    cwd=out_dir, expect_ok=not diagnostic, context=case)
        if diagnostic and diagnostic not in checked.stdout + checked.stderr:
            raise AssertionError(f"{case} expected {diagnostic!r}:\n{checked.stdout}\n{checked.stderr}")

    block_source = shaders_out / "imported_blocks.adhd"
    block_source.write_text(
        "[material_mutable] class ImportedSurface{ public f32 intensity = 1.0f; }\n"
        "type ImportedAlias = ImportedSurface;\n",
        encoding="utf-8",
    )
    aggregate = shaders_out / "inferred_interface.adhd"
    fields = "public SurfaceAlias surface;"
    preamble = (
        '#include "imported_blocks.adhd"\n'
        "type SurfaceAlias = ImportedAlias;\n"
        "[material_context] class ProbeContext{ public u32 base = 0u; }\n"
        "[material_instance] class ProbeInstance{ public u32 base = 0u; }\n"
        "f32 Load(in ProbeContext c, in ProbeInstance i, in u32 offset){ return 1.0f; }\n"
    )
    load = (
        "ProbeMaterial Check(in ProbeContext c, in ProbeInstance i){ "
        "return GpuLoadMaterial<ProbeMaterial>(c, i); }\n"
    )
    aggregate.write_text(
        preamble + f"class ProbeMaterial{{ {fields} }}\n" + load
        + "u32 PatchSize(in ProbeMaterialPatch patch){ return patch.materialMutableByteSize(); }\n",
        encoding="utf-8",
    )
    args = ["--input", aggregate, "--output", shaders_out, "--namespace", "NWB", "-I", shaders_out]
    run_adhd_compiler(compiler, args, cwd=out_dir, expect_ok=True, context="imported material block alias")
    rejected = "'GpuLoadMaterial<T>' type argument must name a material interface"
    for case, declaration, diagnostic in [
        ("retired", f"[material_interface] class ProbeMaterial{{ {fields} }}", "'[material_interface]' is retired"),
        ("mixed", f"class ProbeMaterial{{ {fields} public f32 gain = 0.0f; }}", rejected),
        ("private", "class ProbeMaterial{ private SurfaceAlias surface; }", rejected),
        ("method", f"class ProbeMaterial{{ {fields} public void touch(){{}} }}", rejected),
        ("default", "class ProbeMaterial{ public SurfaceAlias surface = ImportedSurface(); }", rejected),
        ("reflected", f"[reflect] class ProbeMaterial{{ {fields} }}", rejected),
        ("empty", "class ProbeMaterial{}", rejected),
        ("patch_conflict", f"class ProbeMaterial{{ {fields} }} class ProbeMaterialPatch{{}}", "duplicate type symbol name"),
    ]:
        aggregate.write_text(preamble + declaration + "\n" + load, encoding="utf-8")
        checked = run_adhd_compiler(compiler, args, cwd=out_dir, expect_ok=False, context=case)
        if diagnostic not in checked.stdout + checked.stderr:
            raise AssertionError(f"{case} expected {diagnostic!r}:\n{checked.stdout}\n{checked.stderr}")

    print("PASS: wave_a material host e2e CLI tests")


def run_wave_c1_interface_dispatch_and_instantiation_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    slangc = require_slangc(compiler)
    clang_exe = resolve_cxx_compiler()

    wc1_root = root / "wc1_e2e"
    src_root = wc1_root / "src"
    out_root = wc1_root / "out"
    wc1_src = src_root / "impl" / "wc1"
    owner_src = src_root / "impl" / "wc1_owner"
    consumer_src = src_root / "impl" / "wc1_consumer"
    for p in (wc1_src, owner_src, consumer_src, out_root):
        p.mkdir(parents=True, exist_ok=True)

    # 1. Multi-module --interface-dispatch -> slangc SPIR-V + depfile
    iface_hdr = wc1_src / "iface_shared.adhd"
    iface_hdr.write_text(
        "interface IWaveC1Op{\r\n"
        "    f32 eval(in f32 x)const;\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    mod_a = wc1_src / "mod_a.adhd"
    mod_a.write_text(
        "#include \"iface_shared.adhd\"\r\n"
        "const f32 k_Mul = 2.0f;\r\n"
        "f32 LocalScale(in f32 x){ return x * k_Mul; }\r\n"
        "class Impl : IWaveC1Op{\r\n"
        "    public f32 bias = 1.0f;\r\n"
        "    public f32 eval(in f32 x)const override{ return LocalScale(x) + this.bias; }\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    mod_b = wc1_src / "mod_b.adhd"
    mod_b.write_text(
        "#include \"iface_shared.adhd\"\r\n"
        "const f32 k_Mul = 5.0f;\r\n"
        "f32 LocalScale(in f32 x){ return x * k_Mul; }\r\n"
        "class Impl : IWaveC1Op{\r\n"
        "    public f32 eval(in f32 x)const override{ return LocalScale(x) + 3.0f; }\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    disp_shader = wc1_src / "disp_kernel.adhd"
    disp_shader.write_text(
        "#include \"iface_shared.adhd\"\r\n"
        "[gpu_kernel(4)]\r\n"
        "void DispatchOpKernel(in u32 opId, in f32 x, mut GpuSpan<f32> outVals){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    outVals[idx] = GpuDispatchInterface<IWaveC1Op>(opId, -1.0f).eval(x + cast<f32>(idx));\r\n"
        "}\r\n"
        "f32 HostDispatchEval(in u32 opId, in f32 x){\r\n"
        "    return GpuDispatchInterface<IWaveC1Op>(opId, -1.0f).eval(x);\r\n"
        "}\r\n"
        "f32 HostReadState(in Span<u8> bytes, in u32 offset){\r\n"
        "    return GpuDispatchInterface<IWaveC1Op>(1u, bytes, offset, -1.0f).eval(4.0f);\r\n"
        "}\r\n"
        "void RunDispatchCpu(in u32 opId, in f32 x, mut Span<f32> outVals){\r\n"
        "    GpuRunCpu(DispatchOpKernel, 4u, opId, x, outVals);\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    disp_out = out_root / "disp_out"
    disp_out.mkdir(parents=True, exist_ok=True)
    disp_depfile = wc1_root / "disp_kernel.d"
    disp_res = run_adhd_compiler(compiler, ['--input', str(disp_shader), '--output', str(disp_out), '--include-dir', str(src_root), '--depfile', str(disp_depfile), '--interface-dispatch', f'IWaveC1Op=1:Impl@{mod_a.as_posix()}', '--interface-dispatch', f'IWaveC1Op=2:Impl@{mod_b.as_posix()}'], cwd=wc1_root)
    if disp_res.returncode != 0:
        raise AssertionError(f"wave_c1 multi-module --interface-dispatch compile failed:\n{disp_res.stdout}\n{disp_res.stderr}")
    disp_dep_text = disp_depfile.read_text(encoding="utf-8", errors="replace")
    if mod_a.name not in disp_dep_text or mod_b.name not in disp_dep_text:
        raise AssertionError(f"depfile missing injected external modules:\n{disp_dep_text}")

    disp_slangi = disp_out / "disp_kernel.adhd.slangi"
    disp_spv = disp_out / "DispatchOpKernel.spv"
    compile_slang_spirv(
        compiler,
        disp_slangi,
        "compute",
        "DispatchOpKernel",
        out_path=disp_spv,
        emit_directly=True,
        profile="spirv_1_5",
        cwd=disp_out,
        validate=False,
        label="wave_c1 disp_kernel",
    )

    # 2. Programmatic --gpu-instantiate + --emit-only-programmatic-gpu -> slangc SPIR-V
    prog_iface = wc1_src / "prog_iface.adhd"
    prog_iface.write_text(
        "interface ICliColorProvider{\r\n"
        "    f32 colorScale()const;\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    prog_provider = wc1_src / "prog_provider.adhd"
    prog_provider.write_text(
        "#include \"prog_iface.adhd\"\r\n"
        "class CliProgProvider : ICliColorProvider{\r\n"
        "    public f32 colorScale()const override{ return 0.5f; }\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    prog_pipe = wc1_src / "prog_pipe.adhd"
    prog_pipe.write_text(
        "#include \"prog_iface.adhd\"\r\n"
        "class ProgVIn{\r\n"
        "    [semantic(\"POSITION\")] public f32x3u pos = f32x3u(0.0f);\r\n"
        "}\r\n"
        "class ProgVOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "}\r\n"
        "[gpu_kernel(8)]\r\n"
        "void SkippedNormalKernel(mut GpuSpan<u32> outWords){ outWords[GpuIndex()] = 99u; }\r\n"
        "[gpu_pipeline]\r\n"
        "class CliProgPipe<P : ICliColorProvider>{\r\n"
        "    public ProgVOut vertex(in ProgVIn v){\r\n"
        "        ProgVOut o;\r\n"
        "        o.svPos = f32x4(v.pos.x, v.pos.y, v.pos.z, 1.0f);\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(in ProgVOut v){\r\n"
        "        P p = P();\r\n"
        "        return f32x4(p.colorScale(), 0.25f, 0.75f, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    prog_out = out_root / "prog_out"
    prog_out.mkdir(parents=True, exist_ok=True)
    prog_res = run_adhd_compiler(compiler, ['--input', str(prog_pipe), '--output', str(prog_out), '--include-dir', str(src_root), '--gpu-instantiate', f'CliProgPipe<CliProgProvider>@{prog_provider.as_posix()}=impl/wc1/custom_cli_prog', '--emit-only-programmatic-gpu'], cwd=wc1_root)
    if prog_res.returncode != 0:
        raise AssertionError(f"wave_c1 programmatic --gpu-instantiate compile failed:\n{prog_res.stdout}\n{prog_res.stderr}")
    prog_hdr = (prog_out / "prog_pipe.adhd.h").read_text(encoding="utf-8")
    prog_slangi = prog_out / "prog_pipe.adhd.slangi"
    prog_slang_text = prog_slangi.read_text(encoding="utf-8")
    if "SkippedNormalKernel" in prog_slang_text:
        raise AssertionError("--emit-only-programmatic-gpu failed to suppress non-programmatic kernel in Slang")
    if "impl/wc1/custom_cli_prog" not in prog_hdr:
        raise AssertionError("custom programmatic shader name missing from generated header")
    vs_entries = re.findall(r's_VertexEntryName = "([^"]+)";', prog_hdr)
    fs_entries = re.findall(r's_FragmentEntryName = "([^"]+)";', prog_hdr)
    if len(vs_entries) != 1 or len(fs_entries) != 1:
        raise AssertionError(f"unexpected programmatic stage entries: vs={vs_entries}, fs={fs_entries}")
    for stage, entry in (("vertex", vs_entries[0]), ("fragment", fs_entries[0])):
        spv_path = prog_out / f"{entry}.spv"
        compile_slang_spirv(compiler, prog_slangi, stage, entry, out_path=spv_path, emit_directly=True, profile='spirv_1_5', cwd=prog_out, validate=False)

    # 3. Cross-file gpu_instantiate + CPU dynamic registry + GpuRunCpu -> clang++ execute
    owner_adhd = owner_src / "owner_kernel.adhd"
    owner_adhd.write_text(
        "interface ICpuGpuOp{\r\n"
        "    f32 apply(in f32 v)const;\r\n"
        "}\r\n"
        "[gpu_kernel(4)]\r\n"
        "void RunOpKernel<TOp : ICpuGpuOp>(mut GpuSpan<f32> outVals, in f32 base){\r\n"
        "    TOp op = TOp();\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    outVals[idx] = op.apply(base + cast<f32>(idx));\r\n"
        "}\r\n"
        "[gpu_kernel(4)]\r\n"
        "void RunDynDispatchKernel(in u32 id, in f32 base, mut GpuSpan<f32> outVals){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    outVals[idx] = GpuDispatchInterface<ICpuGpuOp>(id, -1.0f).apply(base + cast<f32>(idx));\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    consumer_adhd = consumer_src / "consumer_host.adhd"
    consumer_adhd.write_text(
        "#include \"impl/wc1_owner/owner_kernel.adhd\"\r\n"
        "class MulOp : ICpuGpuOp{\r\n"
        "    public f32 apply(in f32 v)const override{ return v * 3.0f; }\r\n"
        "}\r\n"
        "class SparseAddOp : ICpuGpuOp{\r\n"
        "    public f32 apply(in f32 v)const override{ return v + 100.0f; }\r\n"
        "}\r\n"
        "gpu_instantiate RunOpKernel<MulOp>;\r\n"
        "void HostExecuteCrossAndDispatch(mut Span<f32> outCross, mut Span<f32> outDispDense, mut Span<f32> outDispSparse, mut Span<f32> outDispRemoved, mut Span<f32> outDispCleared){\r\n"
        "    GpuRunCpu(RunOpKernel<MulOp>, 4u, outCross, 2.0f);\r\n"
        "    GpuRegisterCpuInterface<ICpuGpuOp, MulOp>(7u);\r\n"
        "    GpuRegisterCpuInterface<ICpuGpuOp, SparseAddOp>(0x12345678u);\r\n"
        "    GpuRunCpu(RunDynDispatchKernel, 4u, 7u, 1.0f, outDispDense);\r\n"
        "    GpuRunCpu(RunDynDispatchKernel, 4u, 0x12345678u, 1.0f, outDispSparse);\r\n"
        "    GpuUnregisterCpuInterface<ICpuGpuOp>(7u);\r\n"
        "    GpuRunCpu(RunDynDispatchKernel, 4u, 7u, 1.0f, outDispRemoved);\r\n"
        "    GpuClearCpuInterface<ICpuGpuOp>();\r\n"
        "    GpuRunCpu(RunDynDispatchKernel, 4u, 0x12345678u, 1.0f, outDispCleared);\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    ns_map = wc1_root / "namespaces.txt"
    ns_map.write_text(
        f"{iface_hdr.resolve()}\tNWB::Impl::Wc1\n"
        f"{disp_shader.resolve()}\tNWB::Impl::Wc1\n"
        f"{owner_adhd.resolve()}\tNWB::Impl::Wc1Owner\n"
        f"{consumer_adhd.resolve()}\tNWB::Impl::Wc1Consumer\n",
        encoding="utf-8",
    )

    cpp_out_root = out_root / "cpp_out"
    (cpp_out_root / "impl" / "wc1").mkdir(parents=True, exist_ok=True)
    (cpp_out_root / "impl" / "wc1_owner").mkdir(parents=True, exist_ok=True)
    (cpp_out_root / "impl" / "wc1_consumer").mkdir(parents=True, exist_ok=True)
    compile_pairs = [
        (iface_hdr, cpp_out_root / "impl" / "wc1", "NWB::Impl::Wc1", []),
        (disp_shader, cpp_out_root / "impl" / "wc1", "NWB::Impl::Wc1", [
            "--interface-dispatch", f"IWaveC1Op=1:Impl@{mod_a.as_posix()}",
            "--interface-dispatch", f"IWaveC1Op=2:Impl@{mod_b.as_posix()}",
        ]),
        (owner_adhd, cpp_out_root / "impl" / "wc1_owner", "NWB::Impl::Wc1Owner", []),
        (consumer_adhd, cpp_out_root / "impl" / "wc1_consumer", "NWB::Impl::Wc1Consumer", []),
    ]
    for src_item, dst_dir, ns_name, extra_args in compile_pairs:
        c_res = run_adhd_compiler(compiler, ['--input', str(src_item), '--output', str(dst_dir), '--namespace', ns_name, '--namespace-map', str(ns_map), '--include-dir', str(src_root), *extra_args], cwd=wc1_root)
        if c_res.returncode != 0:
            raise AssertionError(f"wave_c1 C++ compile step failed for {src_item.name}:\n{c_res.stdout}\n{c_res.stderr}")

    if clang_exe is not None:
        driver_cpp = cpp_out_root / "wc1_driver.cpp"
        driver_exe = cpp_out_root / "wc1_driver"
        driver_cpp.write_text(
            '#include "impl/wc1/disp_kernel.adhd.h"\n'
            '#include "impl/wc1_consumer/consumer_host.adhd.h"\n'
            "#include <cassert>\n"
            "#include <cmath>\n"
            "#include <vector>\n"
            "int main(){\n"
            "    // Static compile-time injected modules on CPU & GpuRunCpu\n"
            "    assert(std::fabs(::NWB::Impl::Wc1::HostDispatchEval(1u, 4.0f) - 9.0f) < 1e-4f);\n"
            "    assert(std::fabs(::NWB::Impl::Wc1::HostDispatchEval(2u, 4.0f) - 23.0f) < 1e-4f);\n"
            "    assert(std::fabs(::NWB::Impl::Wc1::HostDispatchEval(99u, 4.0f) - (-1.0f)) < 1e-4f);\n"
            "    const ::f32 storedBias[] = { 5.0f, 9.0f };\n"
            "    const ::Span<const ::u8> bytes(reinterpret_cast<const ::u8*>(storedBias), sizeof(storedBias));\n"
            "    assert(::NWB::Impl::Wc1::HostReadState(bytes, sizeof(::f32)) == 17.0f);\n"
            "    assert(::NWB::Impl::Wc1::HostReadState(bytes, sizeof(storedBias)) == -1.0f);\n"
            "    std::vector<f32> staticCpu(4u, 0.0f);\n"
            "    ::NWB::Impl::Wc1::RunDispatchCpu(2u, 1.0f, staticCpu);\n"
            "    assert(std::fabs(staticCpu[0u] - 8.0f) < 1e-4f);\n"
            "    assert(std::fabs(staticCpu[3u] - 23.0f) < 1e-4f);\n"
            "    // Cross-file gpu_instantiate + dense/sparse/unregister/clear dynamic dispatch via GpuRunCpu\n"
            "    std::vector<f32> outCross(4u, 0.0f);\n"
            "    std::vector<f32> outDense(4u, 0.0f);\n"
            "    std::vector<f32> outSparse(4u, 0.0f);\n"
            "    std::vector<f32> outRemoved(4u, 0.0f);\n"
            "    std::vector<f32> outCleared(4u, 0.0f);\n"
            "    ::NWB::Impl::Wc1Consumer::HostExecuteCrossAndDispatch(outCross, outDense, outSparse, outRemoved, outCleared);\n"
            "    assert(std::fabs(outCross[0u] - 6.0f) < 1e-4f && std::fabs(outCross[2u] - 12.0f) < 1e-4f);\n"
            "    assert(std::fabs(outDense[0u] - 3.0f) < 1e-4f && std::fabs(outDense[3u] - 12.0f) < 1e-4f);\n"
            "    assert(std::fabs(outSparse[0u] - 101.0f) < 1e-4f && std::fabs(outSparse[3u] - 104.0f) < 1e-4f);\n"
            "    assert(std::fabs(outRemoved[0u] - (-1.0f)) < 1e-4f && std::fabs(outRemoved[3u] - (-1.0f)) < 1e-4f);\n"
            "    assert(std::fabs(outCleared[0u] - (-1.0f)) < 1e-4f && std::fabs(outCleared[3u] - (-1.0f)) < 1e-4f);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, cpp_out_root / 'impl' / 'wc1' / 'iface_shared.adhd.cpp', cpp_out_root / 'impl' / 'wc1' / 'disp_kernel.adhd.cpp', cpp_out_root / 'impl' / 'wc1_owner' / 'owner_kernel.adhd.cpp', cpp_out_root / 'impl' / 'wc1_consumer' / 'consumer_host.adhd.cpp'], cpp_out_root, driver_exe, cwd=wc1_root, run_cwd=wc1_root, build_timeout=45, run_timeout=30, label='C++ harness')

    print("PASS: wave_c1 interface dispatch and instantiation e2e CLI tests")


def run_colocation_and_boundary_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    work = root / "colocation_boundary"
    work.mkdir(parents=True, exist_ok=True)

    # 1. Non-default [shader_define] variant failure caught at build time under --no-emit-slang.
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

    # 2. Mesh compute shadow validation failure caught when --mesh-emulation-define is supplied.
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

    # 3. --depfile includes conditional #include from non-default [shader_define] variant branch.
    alt_inc_dir = work / "var_inc"
    alt_inc_dir.mkdir(parents=True, exist_ok=True)
    alt_only = alt_inc_dir / "alt_only.adhd"
    alt_only.write_text("u32 AltOnlyHelper(in u32 x){ return x + 9u; }\n", encoding="utf-8")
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

    # 4. Standalone GPU helper auto-partitions cleanly and is excluded from --emit-shader-list.
    helper_dir = work / "helper_discover"
    helper_dir.mkdir(parents=True, exist_ok=True)
    gpu_helper = helper_dir / "gpu_helper.adhd"
    gpu_helper.write_text("f32 ReadHelperBuf(in GpuBuffer<f32> b, in u32 idx){ return b[idx]; }\n", encoding="utf-8")
    real_shader = helper_dir / "real_shader.adhd"
    real_shader.write_text(
        '#include "gpu_helper.adhd"\n'
        '[gpu_kernel(32)]\n'
        'void DiscoverKernel(in GpuBuffer<f32> b, mut GpuSpan<f32> outB){ outB[GpuIndex()] = ReadHelperBuf(b, GpuIndex()); }\n',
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
        "void ReadAutoPodCs(in RoParams p, mut GpuSpan<f32x4> outColors){\r\n"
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
        ("pipeline_state", "[gpu_pipeline, no_param_spill] class P{ public void compute(){} }\n", "shader attributes already identify a pipeline"),
        ("pipeline_param", '[gpu_pipeline] class P{ public void vertex([semantic("SV_VertexID")] in u32 id){} }\n', "shader attributes already identify a pipeline"),
        ("ray_stage_name", 'class Rt{ [ray_stage("miss")] public void miss(){} }\n', "method name already identifies the ray stage"),
        ("sole_stage", '[gpu_pipeline] class Source{ public f32x4 fragment(){ return f32x4(1.0f); } }\n[use_stage(Source, "fragment")] class Dest{}\n', "target has only one stage"),
        ("private_transient", "class S{ [transient] private u32 value; }\n", "redundant on a non-public field"),
        ("member_reflection", "[reflect] class S{ [reflect] private u32 value; }\n", "class with a reflected member"),
        ("ro_attr", "class S{ [readonly] public GpuBuffer<u32> ro; }\r\n", "'[readonly]' attribute is prohibited in adhd"),
        ("slang_struct_attr", "[cpp_header(\"auto_pod.h\"), cpp_name(\"::AutoPod\"), slang_struct]\r\nextern class Bad{ f32x4 x; };\r\n", "'[slang_struct]' attribute is prohibited in adhd"),
        ("domain_attr", "class PC{ [semantic(\"SV_TessFactor\")] public Array<f32, 3u> e; [semantic(\"SV_InsideTessFactor\")] public f32 i = 1.0f; }\r\nclass V{ [semantic(\"SV_Position\")] public f32x4 p = f32x4(0.0f); }\r\nclass BadDomPipe{ public V vertex(){ V v; return v; } [domain(\"tri\")] public V domain(in PC pc, [semantic(\"SV_DomainLocation\")] in f32x3u b, in OutputPatch<V, 3u> p){ return p[0u]; } }\r\n", "'[domain(...)]' attribute is prohibited in adhd"),
        ("geom_prim_attr", "class V{ [semantic(\"SV_Position\")] public f32x4 p = f32x4(0.0f); }\r\nclass BadGeomPipe{ public V vertex(){ V v; return v; } [maxvertexcount(3u)] public void geometry([triangle] in Array<V, 3u> v, mut TriangleStream<V> s){} }\r\n", "are prohibited in adhd"),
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


def run_group2_cpu_gpu_unification_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    work = root / "group2_unification_e2e"
    src_root = work / "src"
    g2_dir = src_root / "impl" / "g2"
    out_dir = work / "out"
    shaders_out = out_dir / "impl" / "g2"
    g2_dir.mkdir(parents=True)
    shaders_out.mkdir(parents=True)

    (out_dir / "mock_g2_rhi.h").write_text(
        "#pragma once\n"
        "#include <core/task/gpu/types.h>\n"
        "#include <global/expected.h>\n"
        "#include <global/gpu_span.h>\n"
        "#include <global/name.h>\n"
        "#include <string>\n"
        "#include <vector>\n\n"
        + make_mock_wb_handles_cpp("MockG2", include_bool=True)
        + "struct MockG2Cmd final{\n"
        "    MockG2Cmd& writeBackBatch(){ return *this; }\n"
        "    void discardLastUnrecorded(::u32){ ++discardCount; }\n"
        "    ::u32 discardCount = 0u;\n"
        "    ::u32 dispatchCount = 0u;\n"
        "    ::u32 indirectResourceCalls = 0u;\n"
        "    ::u32 indirectDispatches = 0u;\n"
        "    ::u32 uploadSpanCount = 0u;\n"
        "    std::vector<::b8> uploadInitialHistory;\n"
        "    ::u32 committedCount = 0u;\n"
        "    std::vector<::GpuResourceBinding> lastResources;\n"
        "    void bindKernel(const ::Name, ::AStringView, const ::u32){}\n"
        "    ::b8 lastBindSucceeded()const{ return true; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<::usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>& b){ lastResources.assign(b.begin(), b.end()); }\n"
        "    template<::usize N, typename I>\n"
        "    I declareKernelResourcesWithIndirect(const ::GpuResourceBindings<N>& b, const I& ib){\n"
        "        lastResources.assign(b.begin(), b.end());\n"
        "        ++indirectResourceCalls;\n"
        "        return ib;\n"
        "    }\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){}\n"
        "    template<typename P>\n"
        "    ::u32 uploadKernelParams(const P&){ return 400u; }\n"
        "    void dispatch(::u32, ::u32, ::u32){ ++dispatchCount; }\n"
        "    void dispatchIndirect(const ::GpuRawBuffer&, ::u32){ ++indirectDispatches; }\n"
        "    template<typename T>\n"
        "    ::GpuSpan<T> uploadReadOnlySpan(const ::Span<const T> s){\n"
        "        ++uploadSpanCount;\n"
        "        return ::GpuSpan<T>(201u, static_cast<::u32>(s.size()), 0u);\n"
        "    }\n"
        "    template<typename T>\n"
        "    MockG2WbHandle<T> stageWriteBackSpan(const ::Span<T> s, const ::b8 uploadInitial){\n"
        "        uploadInitialHistory.push_back(uploadInitial);\n"
        "        MockG2WbHandle<T> h;\n"
        "        h.span = ::GpuSpan<T>(301u, static_cast<::u32>(s.size()), 0u);\n"
        "        h.valid = !s.empty();\n"
        "        h.uploadInitial = uploadInitial;\n"
        "        return h;\n"
        "    }\n"
        "    template<typename T>\n"
        "    void commitWriteBackSpan(const MockG2WbHandle<T>& h){ if(h.valid) ++committedCount; }\n"
        "    MockG2WbHandle<::f32> stageWriteBackSimdFloat4(const ::SIMDVectorSingle&, const ::b8 uploadInitial){\n"
        "        uploadInitialHistory.push_back(uploadInitial);\n"
        "        MockG2WbHandle<::f32> h;\n"
        "        h.span = ::GpuSpan<::f32>(360u, 4u, 0u);\n"
        "        h.valid = true;\n"
        "        h.uploadInitial = uploadInitial;\n"
        "        return h;\n"
        "    }\n"
        "    MockG2WbHandle<::f64> stageWriteBackSimdDouble4(const ::SIMDVectorDouble&, const ::b8 uploadInitial){\n"
        "        uploadInitialHistory.push_back(uploadInitial);\n"
        "        MockG2WbHandle<::f64> h;\n"
        "        h.span = ::GpuSpan<::f64>(361u, 4u, 0u);\n"
        "        h.valid = true;\n"
        "        h.uploadInitial = uploadInitial;\n"
        "        return h;\n"
        "    }\n"
        "    ::b8 hasPendingWriteBackSimdFloat4(const ::SIMDVectorSingle&)const noexcept{ return false; }\n"
        "    ::b8 hasPendingWriteBackSimdDouble4(const ::SIMDVectorDouble&)const noexcept{ return false; }\n"
        "    MockG2BoolWbHandle stageWriteBackBool(const ::Span<::b8> s, const ::b8 uploadInitial){\n"
        "        uploadInitialHistory.push_back(uploadInitial);\n"
        "        MockG2BoolWbHandle h;\n"
        "        h.span = ::GpuSpan<::u32>(350u, static_cast<::u32>(s.size()), 0u);\n"
        "        h.valid = !s.empty();\n"
        "        h.uploadInitial = uploadInitial;\n"
        "        return h;\n"
        "    }\n"
        "    void commitWriteBackBool(const MockG2BoolWbHandle& h){ if(h.valid) ++committedCount; }\n"
        + make_mock_resident_methods_cpp()
        + "};\n\n"
        "struct MockG2GraphPass final{\n"
        "    struct Options{ ::u32 requiredWaveSize = 32u; };\n"
        "    Options shaderLoadOptions()const{ return {}; }\n"
        "    MockG2Cmd cmd;\n"
        "    ::b8 upstreamDeps = false;\n"
        "    mutable ::u32 hasUpstreamCalls = 0u;\n"
        "    ::u32 depCount = 0u;\n"
        "    ::u32 cpuBarriers = 0u;\n"
        "    ::u32 submits = 0u;\n"
        "    ::u32 indirectSubmits = 0u;\n"
        "    void addTaskDependency(const ::NWB::Core::GpuTaskId& dep){ if(dep.valid()) ++depCount; }\n"
        "    template<::usize N>\n"
        "    ::b8 hasUpstreamGraphDependencies(const ::GpuResourceBindings<N>&)const{\n"
        "        ++hasUpstreamCalls;\n"
        "        return upstreamDeps;\n"
        "    }\n"
        "    ::Expected<::NWB::Core::GpuTaskId> submitCpuCompletedBarrier(){ ++cpuBarriers; return ::NWB::Core::GpuTaskId{ 1ull, cpuBarriers }; }\n"
        "    template<::usize N, typename FnT>\n"
        "    ::Expected<::NWB::Core::GpuTaskId> submit(const ::GpuResourceBindings<N>&, const ::StringView var, FnT&& fn){\n"
        "        ++submits;\n"
        "        fn(cmd, var);\n"
        "        return ::NWB::Core::GpuTaskId{ 1ull, submits };\n"
        "    }\n"
        "    template<::usize N, typename IndT, typename FnT>\n"
        "    ::Expected<::NWB::Core::GpuTaskId> submitWithIndirect(const ::GpuResourceBindings<N>&, const IndT& ib, const ::StringView var, FnT&& fn){\n"
        "        ++indirectSubmits;\n"
        "        fn(cmd, var, ib);\n"
        "        return ::NWB::Core::GpuTaskId{ 1ull, indirectSubmits };\n"
        "    }\n"
        "    template<typename T>\n"
        "    ::GpuSpan<T> uploadReadOnlySpan(const ::Span<const T> s){ return cmd.uploadReadOnlySpan<T>(s); }\n"
        "    template<typename T>\n"
        "    MockG2WbHandle<T> stageWriteBackSpan(const ::Span<T> s, const ::b8 u){ return cmd.stageWriteBackSpan<T>(s, u); }\n"
        "    template<typename T>\n"
        "    void commitWriteBackSpan(const MockG2WbHandle<T>& h){ cmd.commitWriteBackSpan<T>(h); }\n"
        "    MockG2WbHandle<::f32> stageWriteBackSimdFloat4(const ::SIMDVectorSingle& v, const ::b8 u){ return cmd.stageWriteBackSimdFloat4(v, u); }\n"
        "    MockG2WbHandle<::f64> stageWriteBackSimdDouble4(const ::SIMDVectorDouble& v, const ::b8 u){ return cmd.stageWriteBackSimdDouble4(v, u); }\n"
        "    ::b8 hasPendingWriteBackSimdFloat4(const ::SIMDVectorSingle& v)const noexcept{ return cmd.hasPendingWriteBackSimdFloat4(v); }\n"
        "    ::b8 hasPendingWriteBackSimdDouble4(const ::SIMDVectorDouble& v)const noexcept{ return cmd.hasPendingWriteBackSimdDouble4(v); }\n"
        "    MockG2BoolWbHandle stageWriteBackBool(const ::Span<::b8> s, const ::b8 u){ return cmd.stageWriteBackBool(s, u); }\n"
        "    void commitWriteBackBool(const MockG2BoolWbHandle& h){ cmd.commitWriteBackBool(h); }\n"
        + make_mock_resident_methods_cpp("cmd.")
        + "};\n",
        encoding="utf-8",
    )

    mock_adhd = g2_dir / "mock_g2.adhd"
    mock_adhd.write_text(
        make_mock_wb_handles_adhd("mock_g2_rhi.h", "MockG2", include_bool=True)
        + "[cpp_header(\"mock_g2_rhi.h\"), cpp_name(\"::MockG2Cmd\")]\r\n"
        "extern class MockG2Cmd{\r\n"
        "    void bindKernel(in Name id, in StringView v, in u32 requiredWaveSize);\r\n"
        "    void declareKernelResources<B>(in B b);\r\n"
        "    I declareKernelResourcesWithIndirect<B, I>(in B b, in I ib);\r\n"
        "    void setPushConstants<P>(in P p);\r\n"
        "    void dispatch(in u32 x, in u32 y, in u32 z);\r\n"
        "    void dispatchIndirect(in GpuRawBuffer b, in u32 off);\r\n"
        "    GpuSpan<T> uploadReadOnlySpan<T>(in Span<T> s);\r\n"
        "    MockG2WbHandle<T> stageWriteBackSpan<T>(mut Span<T> d, in b8 uploadInitial);\r\n"
        "    void commitWriteBackSpan<T>(in MockG2WbHandle<T> h);\r\n"
        "    MockG2WbHandle<f32> stageWriteBackSimdFloat4(mut VectorSingle v, in b8 uploadInitial);\r\n"
        "    MockG2WbHandle<f64> stageWriteBackSimdDouble4(mut VectorDouble v, in b8 uploadInitial);\r\n"
        "    b8 hasPendingWriteBackSimdFloat4(in VectorSingle v)const;\r\n"
        "    b8 hasPendingWriteBackSimdDouble4(in VectorDouble v)const;\r\n"
        "    MockG2BoolWbHandle stageWriteBackBool(mut Span<b8> d, in b8 uploadInitial);\r\n"
        "    void commitWriteBackBool(in MockG2BoolWbHandle h);\r\n"
        + make_mock_resident_adhd()
        + "}\r\n"
        "[cpp_header(\"mock_g2_rhi.h\"), cpp_name(\"::MockG2GraphPass\")]\r\n"
        "extern class MockG2GraphPass{\r\n"
        "    void addTaskDependency(in GpuTaskId dep);\r\n"
        "    b8 hasUpstreamGraphDependencies<const usize N>(in GpuResourceBindings<N> b)const;\r\n"
        "    Expected<GpuTaskId> submitCpuCompletedBarrier();\r\n"
        "    Expected<GpuTaskId> submit<const usize N, FnT>(in GpuResourceBindings<N> b, in StringView v, in FnT f);\r\n"
        "    Expected<GpuTaskId> submitWithIndirect<const usize N, IndT, FnT>(in GpuResourceBindings<N> b, in IndT ib, in StringView v, in FnT f);\r\n"
        "    GpuSpan<T> uploadReadOnlySpan<T>(in Span<T> s);\r\n"
        "    MockG2WbHandle<T> stageWriteBackSpan<T>(mut Span<T> d, in b8 uploadInitial);\r\n"
        "    void commitWriteBackSpan<T>(in MockG2WbHandle<T> h);\r\n"
        "    MockG2WbHandle<f32> stageWriteBackSimdFloat4(mut VectorSingle v, in b8 uploadInitial);\r\n"
        "    MockG2WbHandle<f64> stageWriteBackSimdDouble4(mut VectorDouble v, in b8 uploadInitial);\r\n"
        "    b8 hasPendingWriteBackSimdFloat4(in VectorSingle v)const;\r\n"
        "    b8 hasPendingWriteBackSimdDouble4(in VectorDouble v)const;\r\n"
        "    MockG2BoolWbHandle stageWriteBackBool(mut Span<b8> d, in b8 uploadInitial);\r\n"
        "    void commitWriteBackBool(in MockG2BoolWbHandle h);\r\n"
        + make_mock_resident_adhd()
        + "}\r\n",
        encoding="utf-8",
    )

    g2_adhd = g2_dir / "group2_fx.adhd"
    g2_adhd.write_text(
        "#include \"impl/g2/mock_g2.adhd\"\r\n\r\n"
        "class GpuOwnedDualRawBuffer{\r\n"
        "    private GpuRawBuffer m_ro;\r\n"
        "    private Array<u8, 12u> m_host;\r\n"
        "    public in Array<u8, 12u> readCpu()const{ return this.m_host; }\r\n"
        "    public GpuRWRawBuffer gpuRaw()const{ return GpuRWRawBuffer(this.m_ro.slot); }\r\n"
        "    public void setSlot(in u32 slot){ this.m_ro = GpuRawBuffer(slot); }\r\n"
        "    public GpuRawBuffer acquireGpuRead(mut MockG2Cmd c)const{ return this.m_ro; }\r\n"
        "    public GpuRawBuffer prepareGraphRead(mut MockG2GraphPass p)const{ return this.m_ro; }\r\n"
        "}\r\n\r\n"
        "class G2RedStruct{\r\n"
        "    public u32 total = 0u;\r\n"
        "    public f32 weight = 1.0f;\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(4)]\r\n"
        "void G2Stage5Kernel(in Ptr<u32> roPtr, in GpuSpan<u32> inVals, mut GpuSpan<u32> mutVals, out GpuSpan<u32> outVals){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    const u32 v = roPtr[idx] + inVals[idx];\r\n"
        "    mutVals[idx] = mutVals[idx] + v;\r\n"
        "    outVals[idx] = v * 2u;\r\n"
        "}\r\n\r\n"
        "class G2Runner{\r\n"
        "    public void addToAcc(in u32 v, mut f32 acc){ acc += cast<f32>(v); }\r\n\r\n"
        "    public void runRangeIndirectAndReductions(\r\n"
        "        mut MockG2Cmd cmd,\r\n"
        "        mut MockG2GraphPass pass,\r\n"
        "        in Vector<u32> inVec,\r\n"
        "        mut Vector<u32> uncondVec,\r\n"
        "        mut Vector<u32> condVec,\r\n"
        "        mut Vector<u32> rangeMutVec,\r\n"
        "        in GpuOwnedDualRawBuffer indDualRaw,\r\n"
        "        mut u32 prodOut,\r\n"
        "        mut f64 sumF64,\r\n"
        "        mut f16 sumF16,\r\n"
        "        mut VectorSingle sumVecF,\r\n"
        "        mut VectorDouble sumVecD,\r\n"
        "        mut G2RedStruct redStruct,\r\n"
        "        mut b8 anyBig,\r\n"
        "        mut b8 allNonZero,\r\n"
        "        mut f32 methAcc,\r\n"
        "        in u64 thr\r\n"
        "    ){\r\n"
        "        // Range gpu_for on host Vector\r\n"
        "        [numthreads(4, 1, 1), cpu_threshold(thr)]\r\n"
        "        gpu_for(cmd, mut auto elem : rangeMutVec){\r\n"
        "            elem = elem + 10u;\r\n"
        "        }\r\n\r\n"
        "        // Write-only inference + expanded reductions + this.addToAcc via cpu_threshold on MockG2GraphPass\r\n"
        "        [numthreads(4, 1, 1), cpu_threshold(thr)]\r\n"
        "        gpu_for stepThr(pass, u32 i = 0u; i < 4u; ++i){\r\n"
        "            const u32 v = inVec[i];\r\n"
        "            uncondVec[i] = v * 3u;\r\n"
        "            if(i >= 1u){ condVec[i] = v + 1u; }\r\n"
        "            prodOut *= (v + 1u);\r\n"
        "            sumF64 += cast<f64>(v);\r\n"
        "            sumF16 += cast<f16>(1.0f);\r\n"
        "            sumVecF += VectorSingle(cast<f32>(v), 1.0f, 0.5f, 0.25f);\r\n"
        "            sumVecD += VectorDouble(cast<f64>(v), 2.0, 0.5, 0.25);\r\n"
        "            redStruct.total += v;\r\n"
        "            redStruct.weight *= 2.0f;\r\n"
        "            anyBig = anyBig || (v >= 3u);\r\n"
        "            allNonZero = allNonZero && (v > 0u);\r\n"
        "            this.addToAcc(v, methAcc);\r\n"
        "        }\r\n\r\n"
        "        // Indirect gpu_for with GpuOwnedDualRawBuffer adaptation\r\n"
        "        gpu_for(pass, indirect(indDualRaw, 0u), u32 i) : stepThr {\r\n"
        "            condVec[i] = condVec[i] + 5u;\r\n"
        "        }\r\n"
        "    }\r\n\r\n"
        "    public b8 runStage5GraphDispatch(in u32 count,\r\n"
        "        mut MockG2GraphPass pass,\r\n"
        "        in Ptr<u32> roPtr,\r\n"
        "        in Vector<u32> hostIn,\r\n"
        "        mut Vector<u32> hostMut,\r\n"
        "        mut Vector<u32> hostOut\r\n"
        "    ){\r\n"
        "        const Expected<GpuTaskId> tid = GpuGraphDispatch(pass, G2Stage5Kernel, count, roPtr, hostIn, hostMut, hostOut);\r\n"
        "        return tid.has_value() && tid.value().valid();\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    comp_res = run_adhd_compiler(
        compiler,
        [
            '--input', str(mock_adhd),
            '--input', str(g2_adhd),
            '--output', str(shaders_out),
            '--namespace', 'NWB::Impl::G2E2E',
            '-I', str(src_root),
            '--cpp-include-dir', str(out_dir),
            '--cpp-include-dir', str(REPO_ROOT),
        ],
        cwd=work,
    )
    if comp_res.returncode != 0:
        raise AssertionError(f"group2_fx compile failed:\n{comp_res.stdout}\n{comp_res.stderr}")

    slangi = shaders_out / "group2_fx.adhd.slangi"
    slang_text = slangi.read_text(encoding="utf-8", errors="replace")
    entries = re.findall(r"\[shader\(\"compute\"\)\]\s*(?:\[[^\]]+\]\s*)*void\s+([A-Za-z0-9_]+)\s*\(", slang_text)
    if len(entries) != 4:
        raise AssertionError(f"Expected 4 compute entry points in group2_fx, got {entries!r}")

    slangc_caps = [
        "-capability", "SPV_KHR_non_semantic_info",
        "-capability", "SPV_GOOGLE_user_type",
        "-capability", "spvGroupNonUniform",
        "-capability", "spvGroupNonUniformBallot",
        "-capability", "spvGroupNonUniformVote",
        "-capability", "spvGroupNonUniformArithmetic",
        "-capability", "spvGroupNonUniformQuad",
        "-capability", "spvAtomicFloat32AddEXT",
        "-capability", "spvAtomicFloat32MinMaxEXT",
        "-capability", "spvInt64Atomics",
        "-capability", "spvShaderNonUniform",
    ]
    for entry in entries:
        spv_out = shaders_out / f"{entry}.spv"
        compile_slang_spirv(
            compiler,
            slangi,
            'compute',
            entry,
            out_path=spv_out,
            emit_directly=True,
            profile='spirv_1_5',
            extra_args=[*slangc_caps],
            cwd=shaders_out,
            label=entry,
        )

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "g2_driver.cpp"
        driver_exe = out_dir / "g2_driver"
        driver_cpp.write_text(
            '#include "impl/g2/group2_fx.adhd.h"\n'
            '#include "mock_g2_rhi.h"\n'
            "#include <cassert>\n"
            "#include <cmath>\n"
            "#include <new>\n"
            "#include <vector>\n\n"
            "struct TestArenaG2 final{\n"
            "    void* allocate(usize alignment, usize bytes){ return ::operator new(bytes, std::align_val_t(alignment)); }\n"
            "    void deallocate(void* ptr, usize alignment, usize){ ::operator delete(ptr, std::align_val_t(alignment)); }\n"
            "};\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::G2E2E;\n"
            "    TestArenaG2 arena;\n"
            "    G2Runner runner;\n"
            "    MockG2Cmd cmd;\n"
            "    MockG2GraphPass pass;\n"
            "    GpuOwnedDualRawBuffer indDual;\n"
            "    indDual.setSlot(99u);\n\n"
            "    ::Vector<::u32, TestArenaG2> inVec(arena);\n"
            "    inVec.push_back(1u); inVec.push_back(2u); inVec.push_back(3u); inVec.push_back(4u);\n"
            "    ::Vector<::u32, TestArenaG2> uncondVec(4u, 0u, arena);\n"
            "    ::Vector<::u32, TestArenaG2> condVec(4u, 0u, arena);\n"
            "    ::Vector<::u32, TestArenaG2> rangeVec(4u, 5u, arena);\n"
            "    ::u32 prodOut = 1u;\n"
            "    ::f64 sumF64 = 0.0;\n"
            "    ::Float16 sumF16 = ::Float16(0.0f);\n"
            "    ::SIMDVectorSingle sumVecF = ::VectorZero();\n"
            "    ::SIMDVectorDouble sumVecD = ::VectorDoubleZero();\n"
            "    G2RedStruct redStruct;\n"
            "    ::b8 anyBig = false;\n"
            "    ::b8 allNonZero = true;\n"
            "    ::f32 methAcc = 0.0f;\n\n"
            "    // 1. High threshold with upstreamDeps == false -> runs CPU fallback + submitCpuCompletedBarrier(); indirect gpu_for depends on stepThr\n"
            "    runner.runRangeIndirectAndReductions(\n"
            "        cmd, pass, inVec, uncondVec, condVec, rangeVec, indDual,\n"
            "        prodOut, sumF64, sumF16, sumVecF, sumVecD, redStruct, anyBig, allNonZero, methAcc, 1024ull\n"
            "    );\n"
            "    assert(cmd.dispatchCount == 0u);\n"
            "    assert(pass.hasUpstreamCalls == 1u);\n"
            "    assert(pass.cpuBarriers == 1u);\n"
            "    assert(pass.depCount == 1u);\n"
            "    assert(pass.submits == 0u);\n"
            "    assert(pass.indirectSubmits == 1u);\n"
            "    assert(pass.cmd.indirectResourceCalls == 1u);\n"
            "    assert(pass.cmd.indirectDispatches == 1u);\n"
            "    for(u32 i = 0u; i < 4u; ++i){\n"
            "        assert(rangeVec[i] == 15u);\n"
            "        assert(uncondVec[i] == (i + 1u) * 3u);\n"
            "    }\n"
            "    assert(condVec[0] == 0u && condVec[1] == 3u && condVec[2] == 4u && condVec[3] == 5u);\n"
            "    assert(prodOut == 2u * 3u * 4u * 5u);\n"
            "    assert(std::fabs(sumF64 - 10.0) < 1e-9);\n"
            "    assert(std::fabs(static_cast<float>(sumF16) - 4.0f) < 1e-2f);\n"
            "    assert(std::fabs(::VectorGetX(sumVecF) - 10.0f) < 1e-4f && std::fabs(::VectorGetY(sumVecF) - 4.0f) < 1e-4f);\n"
            "    assert(std::fabs(::VectorDoubleGetX(sumVecD) - 10.0) < 1e-9 && std::fabs(::VectorDoubleGetY(sumVecD) - 8.0) < 1e-9);\n"
            "    assert(redStruct.total == 10u && std::fabs(redStruct.weight - 16.0f) < 1e-4f);\n"
            "    assert(anyBig && allNonZero);\n"
            "    assert(std::fabs(methAcc - 10.0f) < 1e-4f);\n\n"
            "    // 2. High threshold with upstreamDeps == true -> forces GPU graph submission instead of CPU barrier!\n"
            "    pass.upstreamDeps = true;\n"
            "    pass.cmd.uploadInitialHistory.clear();\n"
            "    runner.runRangeIndirectAndReductions(\n"
            "        cmd, pass, inVec, uncondVec, condVec, rangeVec, indDual,\n"
            "        prodOut, sumF64, sumF16, sumVecF, sumVecD, redStruct, anyBig, allNonZero, methAcc, 1024ull\n"
            "    );\n"
            "    assert(pass.hasUpstreamCalls == 2u);\n"
            "    assert(pass.cpuBarriers == 1u);\n"
            "    assert(pass.depCount == 2u);\n"
            "    assert(pass.submits == 1u);\n"
            "    assert(pass.indirectSubmits == 2u);\n"
            "    assert(!pass.cmd.uploadInitialHistory.empty() && pass.cmd.uploadInitialHistory[0] == false); // uncondVec write-only inference!\n\n"
            "    // 3. Stage 5 GpuGraphDispatch with Ptr<u32> DeviceAddress + mut/out host Vector auto-staging\n"
            "    ::GpuPtr<::u32> roPtr(0x12340000ull);\n"
            "    ::Vector<::u32, TestArenaG2> mutVec(4u, 7u, arena);\n"
            "    ::Vector<::u32, TestArenaG2> outVec(4u, 9u, arena);\n"
            "    pass.cmd.uploadInitialHistory.clear();\n"
            "    assert(runner.runStage5GraphDispatch(0u, pass, roPtr, inVec, mutVec, outVec));\n"
            "    assert(pass.cpuBarriers == 2u && pass.submits == 1u && pass.cmd.uploadInitialHistory.empty());\n"
            "    assert(runner.runStage5GraphDispatch(4u, pass, roPtr, inVec, mutVec, outVec));\n"
            "    assert(pass.submits == 2u);\n"
            "    assert(pass.cmd.uploadInitialHistory.size() == 2u);\n"
            "    assert(pass.cmd.uploadInitialHistory[0] == true && pass.cmd.uploadInitialHistory[1] == false);\n"
            "    assert(pass.cmd.lastResources.size() == 4u);\n"
            "    assert(pass.cmd.lastResources[0].kind == ::GpuResourceKind::DeviceAddress && pass.cmd.lastResources[0].deviceAddress == 0x12340000ull);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx([driver_cpp, shaders_out / 'mock_g2.adhd.cpp', shaders_out / 'group2_fx.adhd.cpp'], out_dir, driver_exe, run_cwd=out_dir, label='C++ harness')

    print("PASS: group2 cpu-gpu unification e2e CLI tests")


def run_group3_attributes_ergonomics_and_rt_sbt_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:

    work = root / "group3_e2e"
    src_root = work / "src"
    g3_dir = src_root / "impl" / "g3"
    shared_dir = src_root / "impl" / "g3_shared"
    out_dir = work / "out"
    shaders_out = out_dir / "impl" / "g3"
    shared_out = out_dir / "impl" / "g3_shared"
    g3_dir.mkdir(parents=True)
    shared_dir.mkdir(parents=True)
    shaders_out.mkdir(parents=True)
    shared_out.mkdir(parents=True)

    (out_dir / "mock_g3_rhi.h").write_text(
        "#pragma once\n"
        "#include <global/gpu_span.h>\n"
        "#include <global/name.h>\n"
        "#include <vector>\n\n"
        + make_mock_spec_guard_cpp()
        + "struct MockG3Cmd final{\n"
        "    ::b8 nextBindOk = true;\n"
        "    ::u32 dispatchCount = 0u;\n"
        "    ::u32 lastGroupX = 0u;\n"
        "    std::vector<::u32> dispatchedGroupsX;\n"
        "    ::u32 drawCount = 0u;\n"
        "    ::u32 rtCount = 0u;\n"
        "    ::u32 specPushCount = 0u;\n"
        "    ::u32 specPopCount = 0u;\n"
        "    std::vector<char> lastVariant;\n"
        "    void bindKernel(const ::Name, const ::StringView v, const ::u32){ lastVariant.assign(v.begin(), v.end()); }\n"
        "    void bindGraphicsPipeline(const ::Name, const ::Name, const ::StringView v, const ::u64){\n"
        "        lastVariant.assign(v.begin(), v.end());\n"
        "    }\n"
        "    void bindGraphicsPipeline(const ::Name, const ::Name, const ::Name, const ::Name, const ::Name, const ::StringView v, const ::u64){\n"
        "        lastVariant.assign(v.begin(), v.end());\n"
        "    }\n"
        "    void bindRayTracingPipeline(const ::Name, const ::Name, const ::Name, const ::Name, const ::Name, const ::Name, const ::StringView v, const ::u64){\n"
        "        lastVariant.assign(v.begin(), v.end());\n"
        "    }\n"
        "    template<typename P>\n"
        "    void bindDeclaredGraphicsPipeline(const ::StringView v){\n"
        "        if constexpr (P::s_HasHullStage || P::s_HasDomainStage || P::s_HasGeometryStage){\n"
        "            ::Name hs, ds, gs, fs;\n"
        "            if constexpr (P::s_HasHullStage) hs = P::s_HullShaderAssetId;\n"
        "            if constexpr (P::s_HasDomainStage) ds = P::s_DomainShaderAssetId;\n"
        "            if constexpr (P::s_HasGeometryStage) gs = P::s_GeometryShaderAssetId;\n"
        "            if constexpr (P::s_HasFragmentStage) fs = P::s_FragmentShaderAssetId;\n"
        "            bindGraphicsPipeline(P::s_VertexShaderAssetId, hs, ds, gs, fs, v, P::s_StateKey);\n"
        "        }\n"
        "        else{\n"
        "            ::Name fs;\n"
        "            if constexpr (P::s_HasFragmentStage) fs = P::s_FragmentShaderAssetId;\n"
        "            bindGraphicsPipeline(P::s_VertexShaderAssetId, fs, v, P::s_StateKey);\n"
        "        }\n"
        "    }\n"
        "    template<typename P>\n"
        "    void bindDeclaredRayTracingPipeline(const ::StringView v){\n"
        "        ::Name mi, ch, ah, is, cb;\n"
        "        if constexpr (P::s_HasMissStage) mi = P::s_MissShaderAssetId;\n"
        "        if constexpr (P::s_HasClosestHitStage) ch = P::s_ClosesthitShaderAssetId;\n"
        "        if constexpr (P::s_HasAnyHitStage) ah = P::s_AnyhitShaderAssetId;\n"
        "        if constexpr (P::s_HasIntersectionStage) is = P::s_IntersectionShaderAssetId;\n"
        "        if constexpr (P::s_HasCallableStage) cb = P::s_CallableShaderAssetId;\n"
        "        bindRayTracingPipeline(P::s_RaygenerationShaderAssetId, mi, ch, ah, is, cb, v, P::s_StateKey);\n"
        "    }\n"
        "    ::b8 lastBindSucceeded()const{ return nextBindOk; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<typename S>\n"
        "    MockSpecGuard pushSpecializations(const S&){ ++specPushCount; return MockSpecGuard(&specPopCount); }\n"
        "    template<::usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){}\n"
        "    void dispatch(const ::u32 x, const ::u32, const ::u32){ ++dispatchCount; lastGroupX = x; dispatchedGroupsX.push_back(x); }\n"
        "    void draw(const ::u32, const ::u32, const ::u32, const ::u32){ ++drawCount; }\n"
        "    void dispatchRays(const ::u32, const ::u32, const ::u32){ ++rtCount; }\n"
        "};\n",
        encoding="utf-8",
    )

    mock_adhd = g3_dir / "mock_g3.adhd"
    mock_adhd.write_text(
        "[cpp_header(\"mock_g3_rhi.h\"), cpp_name(\"::MockG3Cmd\")]\r\n"
        "extern class MockG3Cmd{\r\n"
        "    b8 nextBindOk;\r\n"
        "    void bindKernel(in Name id, in StringView v, in u32 requiredWaveSize);\r\n"
        "    void bindGraphicsPipeline(in Name vs, in Name hs, in Name ds, in Name gs, in Name fs, in StringView v, in u64 sk);\r\n"
        "    void bindRayTracingPipeline(in Name rg, in Name mi, in Name ch, in Name ah, in Name isect, in Name cb, in StringView v, in u64 sk);\r\n"
        "    b8 lastBindSucceeded()const;\r\n"
        "    void declareKernelResources<B>(in B b);\r\n"
        "    void setPushConstants<P>(in P p);\r\n"
        "    void dispatch(in u32 x, in u32 y, in u32 z);\r\n"
        "    void draw(in u32 vc, in u32 ic, in u32 fv, in u32 fi);\r\n"
        "    void dispatchRays(in u32 w, in u32 h, in u32 d);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    shared_adhd = shared_dir / "shared_stage.adhd"
    shared_adhd.write_text(
        "class G3VertIn{\r\n"
        "    [semantic(\"POSITION\")] public f32x3u pos = f32x3u(0.0f);\r\n"
        "}\r\n"
        "class G3VertOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "}\r\n"
        "[gpu_pipeline]\r\n"
        "class G3SharedVertPipe{\r\n"
        "    public G3VertOut vertex(in G3VertIn vi, in f32 scale){\r\n"
        "        G3VertOut o;\r\n"
        "        o.svPos = f32x4(vi.pos.x * scale, vi.pos.y, vi.pos.z, 1.0f);\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    g3_adhd = g3_dir / "group3_e2e.adhd"
    g3_adhd.write_text(
        "#include \"impl/g3/mock_g3.adhd\"\r\n"
        "#include \"impl/g3_shared/shared_stage.adhd\"\r\n\r\n"
        "[spec_const] const u32 kG3Mul = 2u;\r\n"
        "[spec_const] const u32 kG3Add = 3u;\r\n\r\n"
        "class G3MatrixBox{\r\n"
        "    public f32x4x4 xform = f32x4x4(1.0f);\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(16), no_param_spill]\r\n"
        "void G3SpecCpuMatKernel(mut GpuBuffer<u32> outBuf, in u32 baseVal){\r\n"
        "    const u32 i = GpuIndex();\r\n"
        "    if(outBuf.valid())\r\n"
        "        outBuf[i] = (outBuf[i] + baseVal) * kG3Mul + kG3Add;\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(32), no_param_spill]\r\n"
        "void G3RowMajorMatKernel(mut GpuSpan<f32> outVec, in G3MatrixBox box, in VectorSingle vec){\r\n"
        "    const u32 i = GpuIndex();\r\n"
        "    if(i < outVec.size()){\r\n"
        "        const f32x4 r = f32x4(Mul(MatrixSingle(box.xform), vec));\r\n"
        "        outVec[i] = r.x * cast<f32>(kG3Mul);\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "[\r\n"
        "    gpu_kernel(32),\r\n"
        "    shader_define(\"AXIS_00\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_01\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_02\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_03\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_04\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_05\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_06\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_07\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_08\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_09\", \"off\", \"on\"),\r\n"
        "    shader_define(\"AXIS_10\", \"off\", \"on\")\r\n"
        "]\r\n"
        "void G3OverflowKernel(mut GpuSpan<u32> outBuf){ outBuf[GpuIndex()] = 1u; }\r\n\r\n"
        "[no_param_spill]\r\n"
        "class G3DefaultCompPipe{\r\n"
        "    public void compute(mut GpuSpan<u32> buf, in u32 val){\r\n"
        "        const u32 i = GpuIndex();\r\n"
        "        if(i < buf.size())\r\n"
        "            buf[i] = buf[i] + val;\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "[\r\n"
        "    use_stage(G3SharedVertPipe),\r\n"
        "    topology(\"TriangleList\"),\r\n"
        "    rt_formats(\"RGBA8_UNORM\")\r\n"
        "]\r\n"
        "class G3BorrowedGfxPipe{\r\n"
        "    public f32x4 fragment(in G3VertOut vo, in f32 scale){\r\n"
        "        return f32x4(vo.svPos.x * scale, 0.5f, 0.25f, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "class G3MissRecord{\r\n"
        "    public f32x4 bg = f32x4(0.2f, 0.4f, 0.6f, 1.0f);\r\n"
        "}\r\n"
        "class G3HitRecord{\r\n"
        "    public f32x4 tint = f32x4(1.0f, 0.8f, 0.2f, 1.0f);\r\n"
        "    public f32 rough = 0.25f;\r\n"
        "    public u32 matId = 7u;\r\n"
        "    public u32 flags = 1u;\r\n"
        "    public f32 opacity = 1.0f;\r\n"
        "}\r\n"
        "class G3Payload{\r\n"
        "    public f32x4 color = f32x4(0.0f);\r\n"
        "}\r\n"
        "[\r\n"
        "    ray_tracing(max_recursion_depth = 2u),\r\n"
        "    ray_hit_group(name = \"HgMain\", closest_hit = \"hitMain\"),\r\n"
        "    ray_hit_group(name = \"HgAlt\", closest_hit = \"hitAlt\")\r\n"
        "]\r\n"
        "class G3MultiRtSbtPipe{\r\n"
        "    public void raygeneration(in GpuAccelStruct tlas, mut GpuRWTexture2D<f32x4> img){\r\n"
        "        RayDesc ray;\r\n"
        "        ray.Origin = f32x3u(0.0f);\r\n"
        "        ray.Direction = f32x3u(0.0f, 0.0f, 1.0f);\r\n"
        "        ray.TMin = 0.001f;\r\n"
        "        ray.TMax = 100.0f;\r\n"
        "        G3Payload p;\r\n"
        "        TraceRay(tlas.get(), RAY_FLAG_NONE, 0xFFu, 0u, 1u, 0u, ray, p);\r\n"
        "        img[u32x2u(0u, 0u)] = p.color;\r\n"
        "    }\r\n"
        "    [ray_stage(\"miss\")]\r\n"
        "    public void missSky(mut G3Payload p, [shader_record] in G3MissRecord rec){\r\n"
        "        p.color = rec.bg;\r\n"
        "    }\r\n"
        "    [ray_stage(\"miss\")]\r\n"
        "    public void missBlack(mut G3Payload p){\r\n"
        "        p.color = f32x4(WorldRayDirection().x, 0.0f, 0.0f, 1.0f);\r\n"
        "    }\r\n"
        "    [ray_stage(\"closesthit\")]\r\n"
        "    public void hitMain(mut G3Payload p, in BuiltInTriangleIntersectionAttributes a, [shader_record] in G3HitRecord rec){\r\n"
        "        p.color = f32x4(VectorSingle(rec.tint) * (RayTCurrent() + a.barycentrics.x));\r\n"
        "    }\r\n"
        "    [ray_stage(\"closesthit\")]\r\n"
        "    public void hitAlt(mut G3Payload p, in BuiltInTriangleIntersectionAttributes a){\r\n"
        "        p.color = f32x4(WorldRayOrigin().x, a.barycentrics.y, 0.0f, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "class G3HostDriver{\r\n"
        "    public b8 launchAll(mut MockG3Cmd cmd, in GpuSpan<u32> roSpan, in GpuSpan<f32> roFloat, in GpuAccelStruct tlas, in GpuRWTexture2D<f32x4> rtOut, mut Span<u32> cpuData){\r\n"
        "        G3SpecCpuMatKernel::SpecConstants specs;\r\n"
        "        specs.kG3Mul = 5u;\r\n"
        "        specs.kG3Add = 11u;\r\n"
        "        GpuRunCpu(G3SpecCpuMatKernel, specs, 4u, cpuData, 2u);\r\n"
        "        const GpuBuffer<u32> specBuf(14u);\r\n"
        "        const b8 okSpec = GpuDispatch(cmd, G3SpecCpuMatKernel, specs, 16u, specBuf, 2u);\r\n\r\n"
        "        G3MatrixBox box;\r\n"
        "        const b8 ok1 = GpuDispatch(cmd, G3RowMajorMatKernel, 64u, roFloat, box, VectorSingle(1.0f, 2.0f, 3.0f, 1.0f));\r\n"
        "        const b8 ok2 = GpuDispatch(cmd, G3DefaultCompPipe, 130u, roSpan, 9u);\r\n"
        "        const b8 ok3 = GpuDispatchVariant(cmd, G3OverflowKernel, G3OverflowKernel::Axis00::On, G3OverflowKernel::Axis01::Off, G3OverflowKernel::Axis02::On, G3OverflowKernel::Axis03::Off, G3OverflowKernel::Axis04::On, G3OverflowKernel::Axis05::Off, G3OverflowKernel::Axis06::On, G3OverflowKernel::Axis07::Off, G3OverflowKernel::Axis08::On, G3OverflowKernel::Axis09::Off, G3OverflowKernel::Axis10::On, 32u, roSpan);\r\n"
        "        const b8 ok4 = GpuDraw(cmd, G3BorrowedGfxPipe, 3u, 1u, 0u, 0u, 1.5f);\r\n"
        "        const b8 ok5 = GpuDispatchRays(cmd, G3MultiRtSbtPipe, 2u, 2u, 1u, tlas, rtOut);\r\n"
        "        const auto vAttrs = GpuBuildVertexAttributes(G3SharedVertPipe, 0u);\r\n"
        "        const auto fbInfo = GpuBuildFramebufferInfo(G3BorrowedGfxPipe);\r\n"
        "        return okSpec && ok1 && ok2 && ok3 && ok4 && ok5 && vAttrs.size() == 1u && !fbInfo.colorFormats.empty();\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    for inp_path, ns, o_dir in (
        (mock_adhd, 'NWB::Impl::G3E2E', shaders_out),
        (shared_adhd, 'NWB::Impl', shared_out),
        (g3_adhd, 'NWB::Impl::G3E2E', shaders_out),
    ):
        comp_res = run_adhd_compiler(
            compiler,
            [
                '--input', str(inp_path),
                '--output', str(o_dir),
                '--namespace', ns,
                '-I', str(src_root),
                '--cpp-include-dir', str(out_dir),
                '--cpp-include-dir', str(REPO_ROOT),
            ],
            cwd=work,
        )
        if comp_res.returncode != 0:
            raise AssertionError(f"group3 compile failed for {inp_path.name}:\n{comp_res.stdout}\n{comp_res.stderr}")

    shared_slangi = shared_out / "shared_stage.adhd.slangi"
    slangi = shaders_out / "group3_e2e.adhd.slangi"
    slangc_caps = [
        "-capability", "spvRayQueryKHR",
        "-capability", "SPV_KHR_non_semantic_info",
        "-capability", "SPV_GOOGLE_user_type",
        "-capability", "spvDerivativeControl",
        "-capability", "spvImageQuery",
        "-capability", "spvImageGatherExtended",
        "-capability", "spvSparseResidency",
        "-capability", "spvMinLod",
        "-capability", "spvFragmentFullyCoveredEXT",
        "-capability", "spvShaderNonUniform",
    ]
    for src_slangi, stage, entry, validate_spv in (
        (slangi, "compute", "G3SpecCpuMatKernel", True),
        (slangi, "compute", "G3RowMajorMatKernel", True),
        (slangi, "compute", "G3OverflowKernel", True),
        (slangi, "compute", "G3DefaultCompPipe_compute", True),
        (shared_slangi, "vertex", "G3SharedVertPipe_vertex", True),
        (slangi, "fragment", "G3BorrowedGfxPipe_fragment", True),
        (slangi, "raygeneration", "G3MultiRtSbtPipe_raygeneration", True),
        (slangi, "miss", "G3MultiRtSbtPipe_missSky", True),
        (slangi, "miss", "G3MultiRtSbtPipe_missBlack", True),
        (slangi, "closesthit", "G3MultiRtSbtPipe_hitMain", True),
        (slangi, "closesthit", "G3MultiRtSbtPipe_hitAlt", True),
    ):
        compile_slang_spirv(
            compiler,
            src_slangi,
            stage,
            entry,
            out_path=shaders_out / f"{entry}.spv",
            emit_directly=True,
            profile='spirv_1_5',
            extra_args=['-warnings-as-errors', 'all', *slangc_caps],
            cwd=shaders_out,
            validate=validate_spv,
            label=entry,
        )

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "g3_driver.cpp"
        driver_exe = out_dir / "g3_driver"
        driver_cpp.write_text(
            '#include "impl/g3/group3_e2e.adhd.h"\n'
            '#include "mock_g3_rhi.h"\n'
            "#include <cassert>\n"
            "#include <cstddef>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::G3E2E;\n"
            "    MockG3Cmd cmd;\n"
            "    ::GpuSpan<::u32> roSpan(10u, 256u, 0u);\n"
            "    ::GpuSpan<::f32> roFloat(11u, 64u, 0u);\n"
            "    ::GpuAccelStruct tlas(12u);\n"
            "    ::GpuRWTexture2D<Float4> rtOut(13u);\n"
            "    ::u32 arr[4] = { 1u, 2u, 3u, 4u };\n"
            "    ::Span<::u32> cpuData(arr, 4u);\n\n"
            "    G3HostDriver drv;\n"
            "    assert(drv.launchAll(cmd, roSpan, roFloat, tlas, rtOut, cpuData));\n"
            "    // SpecConstants custom launch on CPU & GPU pushSpecializations RAII guard\n"
            "    assert(arr[0] == 26u && arr[1] == 31u && arr[2] == 36u && arr[3] == 41u);\n"
            "    assert(cmd.specPushCount == 1u && cmd.specPopCount == 1u);\n"
            "    // Dispatches: SpecCpuMat(16->1), RowMajorMat(64->2), DefaultCompPipe(130->ceil(130/64)=3), OverflowKernel(32->1)\n"
            "    assert(cmd.dispatchCount == 4u && cmd.dispatchedGroupsX.size() == 4u);\n"
            "    assert(cmd.dispatchedGroupsX[0] == 1u && cmd.dispatchedGroupsX[1] == 2u && cmd.dispatchedGroupsX[2] == 3u && cmd.dispatchedGroupsX[3] == 1u);\n"
            "    assert(cmd.drawCount == 1u);\n"
            "    assert(cmd.rtCount == 1u);\n\n"
            "    // >1024 variant overflow GpuVariantString VariantName (case-preserving + constexpr)\n"
            "    constexpr ::GpuVariantString overVar = G3OverflowKernelGpuKernel::VariantName(\n"
            "        G3OverflowKernelGpuKernel::Axis00::On,\n"
            "        G3OverflowKernelGpuKernel::Axis01::Off,\n"
            "        G3OverflowKernelGpuKernel::Axis02::On,\n"
            "        G3OverflowKernelGpuKernel::Axis03::Off,\n"
            "        G3OverflowKernelGpuKernel::Axis04::On,\n"
            "        G3OverflowKernelGpuKernel::Axis05::Off,\n"
            "        G3OverflowKernelGpuKernel::Axis06::On,\n"
            "        G3OverflowKernelGpuKernel::Axis07::Off,\n"
            "        G3OverflowKernelGpuKernel::Axis08::On,\n"
            "        G3OverflowKernelGpuKernel::Axis09::Off,\n"
            "        G3OverflowKernelGpuKernel::Axis10::On\n"
            "    );\n"
            "    assert(overVar.view().find(\"AXIS_00=on\") != AStringView::npos);\n"
            "    assert(overVar.view().find(\"AXIS_10=on\") != AStringView::npos);\n"
            "    const ::AStringView overSv = overVar;\n"
            "    assert(overSv == overVar.view());\n\n"
            "    // Multi-shader RT + [shader_record] metadata\n"
            "    static_assert(G3MultiRtSbtPipe::s_MissShaderCount == 2u);\n"
            "    static_assert(G3MultiRtSbtPipe::s_HitGroupCount == 2u);\n"
            "    static_assert(sizeof(G3MultiRtSbtPipe::MissSkyRecord) == sizeof(::Float4));\n"
            "    static_assert(sizeof(G3MultiRtSbtPipe::HitMainRecord) == 32u);\n"
            "    assert(G3MultiRtSbtPipe::s_HitGroups[0].closestHitShaderId != G3MultiRtSbtPipe::s_HitGroups[1].closestHitShaderId);\n\n"
            "    // [use_stage] shares the borrowed vertex shader asset ID\n"
            "    static_assert(G3BorrowedGfxPipe::s_VertexShaderAssetId == ::NWB::Impl::G3SharedVertPipe::s_VertexShaderAssetId);\n\n"
            "    // b8 launch failure propagation when bindGraphicsPipeline fails\n"
            "    cmd.nextBindOk = false;\n"
            "    assert(!G3BorrowedGfxPipe::Draw(cmd, 3u, 1u, 0u, 0u, 1.0f));\n"
            "    assert(cmd.drawCount == 1u);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx(
            [driver_cpp, shared_out / 'shared_stage.adhd.cpp', shaders_out / 'mock_g3.adhd.cpp', shaders_out / 'group3_e2e.adhd.cpp'],
            out_dir,
            driver_exe,
            run_cwd=out_dir,
            label='C++ harness',
        )

    print("PASS: group3 attributes ergonomics and rt sbt e2e CLI tests")


def run_group4_parity_runcpu_and_dispatch_auto_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    work = root / "group4_e2e"
    src_root = work / "src"
    g4_dir = src_root / "impl" / "g4"
    out_dir = work / "out"
    shaders_out = out_dir / "impl" / "g4"
    g4_dir.mkdir(parents=True)
    shaders_out.mkdir(parents=True)

    (out_dir / "mock_g4_rhi.h").write_text(
        "#pragma once\n"
        "#include <core/task/gpu/types.h>\n"
        "#include <global/expected.h>\n"
        "#include <global/gpu_span.h>\n"
        "#include <global/name.h>\n"
        "#include <vector>\n\n"
        + make_mock_spec_guard_cpp()
        + make_mock_wb_handles_cpp("MockG4", include_bool=False)
        + "struct MockG4Cmd{\n"
        "    ::u32 dispatchCount = 0u;\n"
        "    ::u32 lastGroupX = 0u;\n"
        "    ::u32 specPushCount = 0u;\n"
        "    ::u32 specPopCount = 0u;\n"
        "    ::u32 resourceDeclCount = 0u;\n"
        "    ::u32 stageWriteBackCount = 0u;\n"
        "    ::u32 commitWriteBackCount = 0u;\n"
        "    ::u32 uploadRawCount = 0u;\n"
        "    ::u32 uploadConstantCount = 0u;\n"
        "    void bindKernel(const ::Name, const ::StringView, const ::u32){}\n"
        "    ::b8 bindOk = true;\n"
        "    ::u32 discarded = 0u;\n"
        "    MockG4Cmd& writeBackBatch(){ return *this; }\n"
        "    void discardLastUnrecorded(::u32){ ++discarded; }\n"
        "    ::b8 lastBindSucceeded()const{ return bindOk; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<typename S>\n"
        "    MockSpecGuard pushSpecializations(const S&){ ++specPushCount; return MockSpecGuard(&specPopCount); }\n"
        "    template<::usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){ ++resourceDeclCount; }\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){}\n"
        "    void dispatch(const ::u32 x, const ::u32, const ::u32){ ++dispatchCount; lastGroupX = x; }\n"
        + make_mock_resident_methods_cpp()
        + "    template<typename T>\n"
        "    MockG4WbHandle<T> stageWriteBackSpan(const ::Span<T>& dst, const ::b8 uploadInitial){\n"
        "        ++stageWriteBackCount;\n"
        "        MockG4WbHandle<T> h;\n"
        "        h.span = ::GpuSpan<T>(401u + stageWriteBackCount, static_cast<::u32>(dst.size()), 0u);\n"
        "        h.valid = !dst.empty();\n"
        "        h.uploadInitial = uploadInitial;\n"
        "        return h;\n"
        "    }\n"
        "    template<typename T>\n"
        "    void commitWriteBackSpan(const MockG4WbHandle<T>& h){ if(h.valid) ++commitWriteBackCount; }\n"
        "    ::GpuRawBuffer uploadReadOnlyRaw(const ::Span<const ::u8>&){\n"
        "        ++uploadRawCount;\n"
        "        return ::GpuRawBuffer(501u + uploadRawCount);\n"
        "    }\n"
        "    template<typename T>\n"
        "    ::GpuConstant<T> uploadConstant(const T&){\n"
        "        ++uploadConstantCount;\n"
        "        return ::GpuConstant<T>(601u + uploadConstantCount);\n"
        "    }\n"
        "};\n"
        "struct MockG4GraphPass final : MockG4Cmd{\n"
        "    struct RawWriteBack{ ::GpuRWRawBuffer buffer; ::u32 entryIndex = 0u; ::b8 valid = true; ::b8 reused = false; };\n"
        "    ::b8 upstream = false;\n"
        "    ::u32 barriers = 0u;\n"
        "    ::GpuResourceBinding queried{};\n"
        "    ::GpuRawBuffer findResidentRaw(::Span<const ::u8>)const{ return ::GpuRawBuffer(701u); }\n"
        "    ::b8 hasUpstreamGraphDependencies(const ::GpuResourceBindings<1u>& bindings){ queried = bindings[0u]; return upstream; }\n"
        "    RawWriteBack stageWriteBackRaw(::Span<::u8>, ::b8){ return { ::GpuRWRawBuffer(701u) }; }\n"
        "    void commitWriteBackRaw(const RawWriteBack&){ ++commitWriteBackCount; }\n"
        "    ::Expected<::NWB::Core::GpuTaskId> submitCpuCompletedBarrier(){ return ::NWB::Core::GpuTaskId{ 1ull, ++barriers }; }\n"
        "    template<::usize N, typename FnT>\n"
        "    ::Expected<::NWB::Core::GpuTaskId> submit(const ::GpuResourceBindings<N>&, ::StringView variant, FnT&& fn){\n"
        "        fn(*this, variant);\n"
        "        return ::NWB::Core::GpuTaskId{ 1ull, dispatchCount };\n"
        "    }\n"
        "};\n",
        encoding="utf-8",
    )

    mock_adhd = g4_dir / "mock_g4.adhd"
    mock_adhd.write_text(
        make_mock_wb_handles_adhd("mock_g4_rhi.h", "MockG4", include_bool=False)
        + "[cpp_header(\"mock_g4_rhi.h\"), cpp_name(\"::MockG4Cmd\")]\r\n"
        "extern class MockG4Cmd{\r\n"
        "    u32 dispatchCount;\r\n"
        "    u32 lastGroupX;\r\n"
        "    void bindKernel(in Name id, in StringView v, in u32 requiredWaveSize);\r\n"
        "    b8 lastBindSucceeded()const;\r\n"
        "    void declareKernelResources<B>(in B b);\r\n"
        "    void setPushConstants<P>(in P p);\r\n"
        "    void dispatch(in u32 x, in u32 y, in u32 z);\r\n"
        + make_mock_resident_adhd()
        + "    MockG4WbHandle<T> stageWriteBackSpan<T>(mut Span<T> s, in b8 upload);\r\n"
        "    void commitWriteBackSpan<T>(in MockG4WbHandle<T> h);\r\n"
        "    GpuRawBuffer uploadReadOnlyRaw(in Span<u8> s);\r\n"
        "    GpuConstant<T> uploadConstant<T>(in T c);\r\n"
        "}\r\n"
        "[cpp_header(\"mock_g4_rhi.h\"), cpp_name(\"::MockG4GraphPass\")]\r\n"
        "extern class MockG4GraphPass{\r\n"
        "    Expected<GpuTaskId> submit<const usize N, FnT>(in GpuResourceBindings<N> b, in StringView v, in FnT f);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    g4_adhd = g4_dir / "group4_e2e.adhd"
    g4_adhd.write_text(
        "#include \"impl/g4/mock_g4.adhd\"\r\n\r\n"
        "[spec_const] const u32 kG4Mul = 2u;\r\n\r\n"
        "interface IG4Op{\r\n"
        "    f32 apply(in f32 x);\r\n"
        "    f32 currentScale()const;\r\n"
        "}\r\n"
        "class G4FixedOp : IG4Op{\r\n"
        "    public const GpuSpan<f32> weights;\r\n"
        "    public f32 apply(in f32 x)override{ return x * this.currentScale(); }\r\n"
        "    public f32 currentScale()const override{ return 13.0f + cast<f32>(this.weights.size()); }\r\n"
        "}\r\n"
        "class G4OpState : IG4Op{\r\n"
        "    public f32 scale = 2.0f;\r\n"
        "    public f32 bias = 1.0f;\r\n"
        "    public f32 apply(in f32 x)override{\r\n"
        "        this.scale = this.scale + 1.0f;\r\n"
        "        return x * this.scale + this.bias;\r\n"
        "    }\r\n"
        "    public f32 currentScale()const override{ return this.scale; }\r\n"
        "}\r\n"
        "class G4MutArr{\r\n"
        "    public Array<u32, 4u> slots;\r\n"
        "    public mut u32 operator[](in u32 i){ return this.slots[i]; }\r\n"
        "    public in u32 operator[](in u32 i)const{ return this.slots[i]; }\r\n"
        "}\r\n"
        "class G4Box<T>{\r\n"
        "    public GpuBuffer<T> items;\r\n"
        "}\r\n"
        "class G4Table{\r\n"
        "    public GpuBuffer<u32> rwBuf;\r\n"
        "    public GpuRWRawBuffer rawOut;\r\n"
        "    public GpuRWTexture2D<f32x4> texOut;\r\n"
        "    public GpuTexture1D<f32> tex1d;\r\n"
        "}\r\n"
        "T G4LoadAtTmpl<T>(in GpuBuffer<T> b, in u32 idx){ return b[idx]; }\r\n"
        "u32x4u G4ReadVecU(in GpuRawBuffer raw, in u32 off){ return raw.loadU32x4(off); }\r\n"
        "G4Box<u32> G4LoadBox(in GpuRawBuffer raw){ return raw.load<G4Box<u32>>(0u); }\r\n\r\n"
        "[gpu_kernel(16)]\r\n"
        "void G4ParityKernel(mut GpuSpan<f32> outVals, mut GpuSpan<u32> outWords, mut GpuRWRawBuffer stateBuf){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    const f32x3_i32 mi(1.0f, 2.0f, 3.0f, 4);\r\n"
        "    const f32x3_u32 mu(1.0f, 2.0f, 3.0f, 5u);\r\n"
        "    const u32 al = cast<u32>(align_of<f32x3_u32>());\r\n"
        "    Array<u32, 4u> a;\r\n"
        "    a.fill(6u);\r\n"
        "    a[0u] = 10u;\r\n"
        "    G4MutArr ma;\r\n"
        "    ma[2u] = a.front() + a.back() + a.at(1u) + al;\r\n"
        "    const f32 factor = 2.0f;\r\n"
        "    const i32 miW = mi.w;\r\n"
        "    const Func<16, f32(in f32)> fn = lambda[in factor, in miW](in f32 x) -> f32{ return x * factor + cast<f32>(miW); };\r\n"
        "    const f32 arg = fn(cast<f32>(mu.w));\r\n"
        "    const u32 stride = GpuInterfaceStateByteSize<G4OpState>();\r\n"
        "    const f32 iv = GpuDispatchInterface<IG4Op>(0u, stateBuf, idx * stride, 0.0f).apply(arg);\r\n"
        "    outVals[idx] = iv;\r\n"
        "    for(mut u32 w : outWords){\r\n"
        "        if(idx == 0u)\r\n"
        "            w = ma[2u];\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(16), cpu_threshold(8u)]\r\n"
        "void G4AutoKernel<T>(mut GpuSpan<u32> outVals, in GpuConstant<G4Table> tbl, in GpuRawBuffer rawVec, in GpuRawBuffer rawBox, in T mulVal){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    if(idx >= outVals.size())\r\n"
        "        return;\r\n"
        "    G4Table t = tbl.loadUniform();\r\n"
        "    const u32x4u vu = G4ReadVecU(rawVec, 0u);\r\n"
        "    const G4Box<u32> box = G4LoadBox(rawBox);\r\n"
        "    const u32 p1d = cast<u32>(t.tex1d.load(i32x2u(0, 0)));\r\n"
        "    const u32 v = (vu.x + G4LoadAtTmpl<u32>(box.items, 0u) + kG4Mul + p1d) * cast<u32>(mulVal);\r\n"
        "    outVals[idx] = v + idx;\r\n"
        "    t.rwBuf[idx] = v;\r\n"
        "    t.rawOut.storeU32(idx * 4u, v + 1u);\r\n"
        "    t.texOut.store(u32x2u(idx, 0u), f32x4(cast<f32>(v), 1.0f, 2.0f, 3.0f));\r\n"
        "}\r\n"
        "gpu_instantiate G4AutoKernel<u32>;\r\n\r\n"
        "[cpu_threshold(8u)]\r\n"
        "class G4AutoPipe{\r\n"
        "    [numthreads(4, 1, 1)]\r\n"
        "    public void compute(mut GpuSpan<u32> outVals, in u32 addVal){\r\n"
        "        const u32x3u tid = GpuIndex3();\r\n"
        "        if(tid.x < outVals.size())\r\n"
        "            outVals[tid.x] = outVals[tid.x] + addVal;\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(4), cpu_threshold(8u)]\r\n"
        "void G4RawAutoKernel(mut GpuRWRawBuffer bytes){\r\n"
        "    bytes.storeU32(GpuIndex() * 4u, GpuGroupIndex() + 1u);\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(2, 2, 2), cpu_threshold(8u)]\r\n"
        "void G4GridKernel(mut GpuSpan<u32> output){\r\n"
        "    const u32x3u tid = GpuIndex3();\r\n"
        "    if(tid.x == 65535u && tid.y == 65535u && tid.z < output.size())\r\n"
        "        output[tid.z] = tid.z + 1u;\r\n"
        "}\r\n\r\n"
        "class G4HostDriver{\r\n"
        "    public b8 checkFixedOp(in Span<u8> stateBytes){\r\n"
        "        const G4FixedOp op = G4FixedOp();\r\n"
        "        GpuRegisterCpuInterface<IG4Op, G4FixedOp>(1u, op);\r\n"
        "        const f32 direct = GpuDispatchInterface<IG4Op>(1u, -1.0f).currentScale();\r\n"
        "        const f32 withState = GpuDispatchInterface<IG4Op>(1u, stateBytes, 0u, -1.0f).currentScale();\r\n"
        "        GpuUnregisterCpuInterface<IG4Op>(1u);\r\n"
        "        GpuRegisterCpuInterface<IG4Op, G4OpState>(1u);\r\n"
        "        const f32 restored = GpuDispatchInterface<IG4Op>(1u, stateBytes, 0u, -1.0f).currentScale();\r\n"
        "        GpuUnregisterCpuInterface<IG4Op>(1u);\r\n"
        "        return direct == 13.0f && withState == -1.0f && restored == 0.0f;\r\n"
        "    }\r\n"
        "    public b8 runGridDirect(mut MockG4Cmd cmd, in u32 height, mut Span<u32> result){\r\n"
        "        return GpuDispatch(cmd, G4GridKernel, 8u, height, 1u, result);\r\n"
        "    }\r\n"
        "    public b8 runGridOverflow(mut MockG4Cmd cmd, mut Span<u32> result){\r\n"
        "        return GpuDispatchAuto(cmd, G4GridKernel, 1u << 24u, 1u << 20u, 1u << 20u, result);\r\n"
        "    }\r\n"
        "    public b8 runRawAuto(mut MockG4GraphPass pass, mut Span<u8> bytes){\r\n"
        "        const auto task = GpuDispatchAuto(pass, G4RawAutoKernel, 3u, bytes);\r\n"
        "        return task.has_value();\r\n"
        "    }\r\n"
        "    public b8 runCpuParity(mut Span<f32> outVals, mut Span<u32> outWords, mut Span<u8> stateBytes, out f32 unpackedScale){\r\n"
        "        G4OpState op;\r\n"
        "        op.scale = 3.0f;\r\n"
        "        op.bias = 5.0f;\r\n"
        "        GpuRegisterCpuInterface<IG4Op, G4OpState>(0u);\r\n"
        "        const u32 stride = GpuInterfaceStateByteSize<G4OpState>();\r\n"
        "        if(stateBytes.size() < outVals.size() * stride)\r\n"
        "            return false;\r\n"
        "        for(u32 i = 0u; i < outVals.size(); ++i){\r\n"
        "            if(!GpuPackInterfaceState(op, stateBytes, i * stride))\r\n"
        "                return false;\r\n"
        "        }\r\n"
        "        GpuRunCpu(G4ParityKernel, outVals.size(), outVals, outWords, stateBytes);\r\n"
        "        G4OpState afterOp;\r\n"
        "        if(!GpuUnpackInterfaceState(stateBytes, 0u, afterOp))\r\n"
        "            return false;\r\n"
        "        unpackedScale = afterOp.scale;\r\n"
        "        return true;\r\n"
        "    }\r\n"
        "    public b8 runDispatchAuto(mut MockG4Cmd cmd, mut Span<u32> outCpu, in G4Table tbl, in Span<u8> rawVec, in Span<u8> rawBox){\r\n"
        "        G4AutoKernel<u32>::SpecConstants sp;\r\n"
        "        sp.kG4Mul = 4u;\r\n"
        "        const b8 okSmallK = GpuDispatchAuto(cmd, G4AutoKernel<u32>, sp, 4u, outCpu, tbl, rawVec, rawBox, 3u);\r\n"
        "        const b8 okSmallP = GpuDispatchAuto(cmd, G4AutoPipe, 4u, outCpu, 10u);\r\n"
        "        const b8 okLargeK = GpuDispatchAuto(cmd, G4AutoKernel<u32>, sp, 16u, outCpu, tbl, rawVec, rawBox, 3u);\r\n"
        "        const b8 okLargeP = GpuDispatchAuto(cmd, G4AutoPipe, 16u, outCpu, 10u);\r\n"
        "        return okSmallK && okSmallP && okLargeK && okLargeP;\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    for inp_path, ns, o_dir in (
        (mock_adhd, 'NWB::Impl::G4E2E', shaders_out),
        (g4_adhd, 'NWB::Impl::G4E2E', shaders_out),
    ):
        comp_res = run_adhd_compiler(
            compiler,
            [
                '--input', str(inp_path),
                '--output', str(o_dir),
                '--namespace', ns,
                '-I', str(src_root),
                '--cpp-include-dir', str(out_dir),
                '--cpp-include-dir', str(REPO_ROOT),
            ],
            cwd=work,
        )
        if comp_res.returncode != 0:
            raise AssertionError(f"group4 compile failed for {inp_path.name}:\n{comp_res.stdout}\n{comp_res.stderr}")

    slangi = shaders_out / "group4_e2e.adhd.slangi"
    slangi_text = slangi.read_text(encoding="utf-8")
    tmpl_match = re.search(r"void\s+(G4AutoKernel\w+)\(", slangi_text)
    if tmpl_match is None:
        raise AssertionError("group4_e2e.adhd.slangi missing instantiated G4AutoKernel entrypoint")
    auto_kernel_entry = tmpl_match.group(1)

    for entry in ("G4ParityKernel", auto_kernel_entry, "G4AutoPipe_compute", "G4RawAutoKernel", "G4GridKernel"):
        compile_slang_spirv(
            compiler,
            slangi,
            "compute",
            entry,
            out_path=shaders_out / f"{entry}.spv",
            emit_directly=True,
            profile='spirv_1_5',
            extra_args=['-capability', 'spvShaderNonUniform'],
            cwd=shaders_out,
            validate=True,
            label=entry,
        )

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "g4_driver.cpp"
        driver_exe = out_dir / "g4_driver"
        driver_cpp.write_text(
            '#include "impl/g4/group4_e2e.adhd.h"\n'
            '#include "mock_g4_rhi.h"\n'
            "#include <cassert>\n"
            "#include <cmath>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::G4E2E;\n\n"
            "    ::f32 pOutVals[1] = { 0.0f };\n"
            "    ::u32 pOutWords[2] = { 0u, 0u };\n"
            "    ::u8 pState[64] = {};\n"
            "    ::f32 unpackedScale = 0.0f;\n"
            "    G4HostDriver drv;\n"
            "    assert(drv.checkFixedOp(::Span<const ::u8>(pState, sizeof(pState))));\n"
            "    using Registry = ::GpuCpuInterfaceDispatchRegistry<IG4Op>;\n"
            "    G4OpState op;\n"
            "    op.scale = 7.0f;\n"
            "    assert(Registry::RegisterValue(7u, op));\n"
            "    const auto first = Registry::Acquire(7u);\n"
            "    op.scale = 8.0f;\n"
            "    assert(Registry::RegisterValue(263u, op));\n"
            "    assert(Registry::RegisterStatic<G4OpState>(7u));\n"
            "    assert(Registry::Acquire(7u).instance()->currentScale() == 2.0f);\n"
            "    Registry::Unregister(7u);\n"
            "    assert(Registry::Acquire(263u).instance()->currentScale() == 8.0f);\n"
            "    assert(!Registry::Acquire(7u).instance());\n"
            "    ::Atomic<::b8> ready{false};\n"
            "    ::Thread reader([&](){\n"
            "        const auto snapshot = Registry::Acquire(263u);\n"
            "        ready.store(true);\n"
            "        for(::u32 i = 0u; i < 8192u; ++i){\n"
            "            const auto slot = Registry::Acquire(263u);\n"
            "            if(slot.instance())\n"
            "                assert(slot.instance()->currentScale() == 8.0f);\n"
            "        }\n"
            "        assert(snapshot.instance()->currentScale() == 8.0f);\n"
            "    });\n"
            "    while(!ready.load()) ::YieldThread();\n"
            "    for(::u32 i = 0u; i < 4096u; ++i){\n"
            "        assert(Registry::RegisterValue(263u, op));\n"
            "        if((i & 1u) != 0u) Registry::Unregister(263u);\n"
            "    }\n"
            "    Registry::Clear();\n"
            "    reader.join();\n"
            "    assert(!Registry::Acquire(263u).instance());\n"
            "    assert(first.instance()->currentScale() == 7.0f);\n"
            "    assert(drv.runCpuParity(::Span<::f32>(pOutVals, 1u), ::Span<::u32>(pOutWords, 2u), ::Span<::u8>(pState, sizeof(pState)), unpackedScale));\n"
            "    // fn(5.0) = 5.0 * 2.0 + 4.0 = 14.0; op.apply(14.0): scale becomes 4.0, return 14.0 * 4.0 + 5.0 = 61.0\n"
            "    assert(std::fabs(unpackedScale - 4.0f) < 1e-4f);\n"
            "    assert(std::fabs(pOutVals[0] - 61.0f) < 1e-4f);\n"
            "    // ma[2] = 10 + 6 + 6 + 16 = 38\n"
            "    assert(pOutWords[0] == 38u && pOutWords[1] == 38u);\n\n"
            "    // Populate GpuCpuBindlessTable for GpuDispatchAuto CPU fast-path\n"
            "    ::u32 boxItemData[4] = { 5u, 0u, 0u, 0u };\n"
            "    ::u32 vecData[4] = { 7u, 8u, 9u, 10u };\n"
            "    ::u32 rwBufData[4] = {};\n"
            "    ::u8 rawOutData[32] = {};\n"
            "    ::Float4 texOutData[4] = {};\n"
            "    ::f32 tex1dData[2] = { 3.0f, 0.0f };\n"
            "    G4Box<::u32> boxSlot{};\n"
            "    boxSlot.items = ::GpuBuffer<::u32>(20u);\n"
            "    G4Table tblHost{};\n"
            "    tblHost.rwBuf = ::GpuBuffer<::u32>(21u);\n"
            "    tblHost.rawOut = ::GpuRWRawBuffer(22u);\n"
            "    tblHost.texOut = ::GpuRWTexture2D<::Float4>(23u);\n"
            "    tblHost.tex1d = ::GpuTexture1D<::f32>(24u);\n"
            "    ::GpuCpuBindlessTable bindless;\n"
            "    bindless.bindBuffer(20u, ::Span<::u32>(boxItemData, 4u));\n"
            "    bindless.bindBuffer<::u32>(21u, ::Span<::u32>(rwBufData, 4u));\n"
            "    bindless.bindRawBuffer(22u, ::Span<::u8>(rawOutData, sizeof(rawOutData)));\n"
            "    bindless.bindTexture2D(23u, ::GpuCpuTexture2D<::Float4>(::Span<::Float4>(texOutData, 4u), 4u, 1u, 4u));\n"
            "    bindless.bindTexture1D(24u, ::GpuCpuTexture1D<const ::f32>(::Span<const ::f32>(tex1dData, 2u), 2u));\n"
            "    ::u32 autoOut[16] = {};\n"
            "    MockG4Cmd cmd;\n"
            "    {\n"
            "        ::GpuCpuBindlessScope scope(bindless);\n"
            "        assert(drv.runDispatchAuto(cmd, ::Span<::u32>(autoOut, 16u), tblHost, ::Span<::u8>(reinterpret_cast<::u8*>(vecData), sizeof(vecData)), ::Span<::u8>(reinterpret_cast<::u8*>(&boxSlot), sizeof(boxSlot))));\n"
            "    }\n"
            "    // v = (7 + 5 + 4 + 3) * 3 = 57; outVals[i] = 57 + i + 10 (after G4AutoPipe)\n"
            "    assert(rwBufData[0] == 57u && rwBufData[3] == 57u);\n"
            "    assert(autoOut[0] == 67u && autoOut[1] == 68u && autoOut[2] == 69u && autoOut[3] == 70u);\n"
            "    assert(std::fabs(texOutData[2].x - 57.0f) < 1e-4f);\n"
            "    ::u32 rawWord0 = 0u;\n"
            "    std::memcpy(&rawWord0, rawOutData, sizeof(rawWord0));\n"
            "    assert(rawWord0 == 58u);\n"
            "    // Only the count == 16u calls fell back to GPU (2 dispatches total: G4AutoKernel + G4AutoPipe)\n"
            "    assert(cmd.dispatchCount == 2u);\n"
            "    assert(cmd.specPushCount == 1u && cmd.specPopCount == 1u);\n"
            "    assert(cmd.resourceDeclCount == 2u);\n"
            "    assert(cmd.stageWriteBackCount == 2u && cmd.commitWriteBackCount == 2u);\n"
            "    assert(cmd.uploadRawCount == 2u && cmd.uploadConstantCount == 1u);\n"
            "    MockG4GraphPass pass;\n"
            "    ::u32 words[4] = {};\n"
            "    const auto bytes = ::Span<::u8>(reinterpret_cast<::u8*>(words), sizeof(words));\n"
            "    assert(drv.runRawAuto(pass, bytes));\n"
            "    assert(pass.queried.slot == 701u && pass.queried.access == ::GpuResourceAccess::ReadWrite);\n"
            "    assert(pass.barriers == 1u && pass.dispatchCount == 0u && pass.commitWriteBackCount == 0u);\n"
            "    assert(words[0] == 1u && words[2] == 3u && words[3] == 0u);\n"
            "    pass.upstream = true;\n"
            "    assert(drv.runRawAuto(pass, bytes));\n"
            "    assert(pass.barriers == 1u && pass.dispatchCount == 1u && pass.commitWriteBackCount == 1u);\n"
            "    ::u32 cpuGroups = 0u;\n"
            "    G4RawAutoKernelGpuKernel::RunCpuWith([&](::u32 count, auto&&){ cpuGroups = count; }, ~0u, bytes);\n"
            "    assert(cpuGroups == (1u << 30u));\n"
            "    assert(G4RawAutoKernelGpuKernel::Dispatch(cmd, ~0u, ::GpuRWRawBuffer(701u)) && cmd.lastGroupX == cpuGroups);\n"
            "    assert(G4AutoPipe::Dispatch(cmd, ~0u, ::GpuSpan<::u32>(1u, 16u), 1u) && cmd.lastGroupX == cpuGroups);\n"
            "    ::u32 grid[2] = {};\n"
            "    const auto gridOutput = ::Span<::u32>(grid, 2u);\n"
            "    ::u64 scheduled = 0u;\n"
            "    const auto probe = [&](::u32 count, auto&& fn){ assert(count > 0u); scheduled += count; fn(count - 1u); };\n"
            "    G4GridKernelGpuKernel::RunCpuWith(probe, 65536u, 65536u, 0u, gridOutput);\n"
            "    assert(scheduled == 0u);\n"
            "    G4GridKernelGpuKernel::RunCpuWith(probe, 65536u, 65536u, 2u, gridOutput);\n"
            "    assert(scheduled == (1ull << 33u) && grid[1] == 2u);\n"
            "    scheduled = 0u;\n"
            "    G4AutoPipe::RunCpuWith(probe, 2048u, 2048u, 1024u, gridOutput, 1u);\n"
            "    assert(scheduled == (1ull << 32u));\n"
            "    MockG4Cmd noWork;\n"
            "    assert(drv.runGridDirect(noWork, 0u, gridOutput));\n"
            "    assert(noWork.stageWriteBackCount == 0u && noWork.dispatchCount == 0u);\n"
            "    noWork.bindOk = false;\n"
            "    assert(!drv.runGridDirect(noWork, 1u, gridOutput));\n"
            "    assert(!drv.runGridOverflow(noWork, gridOutput));\n"
            "    assert(noWork.stageWriteBackCount == 2u && noWork.commitWriteBackCount == 0u && noWork.discarded == 2u);\n"
            "    MockG4Cmd overflowCmd;\n"
            "    assert(drv.runGridOverflow(overflowCmd, gridOutput));\n"
            "    assert(overflowCmd.dispatchCount == 1u && overflowCmd.lastGroupX == (1u << 23u));\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx(
            [driver_cpp, shaders_out / 'mock_g4.adhd.cpp', shaders_out / 'group4_e2e.adhd.cpp'],
            out_dir,
            driver_exe,
            run_cwd=out_dir,
            label='C++ harness',
        )

    print("PASS: group4 parity, runcpu portability, and dispatch auto e2e CLI tests")


def run_buckets1_to_3_regressions_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    work = root / "buckets1_to_3_e2e"
    src_root = work / "src"
    reg_dir = src_root / "impl" / "reg"
    out_dir = work / "out"
    shaders_out = out_dir / "impl" / "reg"
    reg_dir.mkdir(parents=True)
    shaders_out.mkdir(parents=True)

    (out_dir / "mock_reg_rhi.h").write_text(
        "#pragma once\n"
        "#include <global/gpu_span.h>\n"
        "#include <global/name.h>\n\n"
        "struct MockRegCmd final{\n"
        "    ::u32 bindCount = 0u;\n"
        "    ::u32 pushConstCount = 0u;\n"
        "    ::u32 drawCount = 0u;\n"
        "    ::u32 drawIndexedCount = 0u;\n"
        "    ::u32 dispatchCount = 0u;\n"
        "    ::u32 lastStartVertex = 0u;\n"
        "    ::u32 lastDrawStartInstance = 0u;\n"
        "    ::u32 lastStartIndex = 0u;\n"
        "    ::i32 lastBaseVertex = 0;\n"
        "    ::u32 lastIndexedStartInstance = 0u;\n"
        "    void bindKernel(const ::Name, const ::StringView, const ::u32){ ++bindCount; }\n"
        "    void bindGraphicsPipeline(const ::Name, const ::Name, const ::StringView, const ::u64){ ++bindCount; }\n"
        "    template<typename P>\n"
        "    void bindDeclaredGraphicsPipeline(const ::StringView v){\n"
        "        bindGraphicsPipeline(P::s_VertexShaderAssetId, P::s_FragmentShaderAssetId, v, P::s_StateKey);\n"
        "    }\n"
        "    ::b8 lastBindSucceeded()const{ return true; }\n"
        "    ::b8 hasCommandRecordingFailed()const{ return false; }\n"
        "    template<::usize N>\n"
        "    void declareKernelResources(const ::GpuResourceBindings<N>&){}\n"
        "    template<typename P>\n"
        "    void setPushConstants(const P&){ ++pushConstCount; }\n"
        "    void draw(const ::u32, const ::u32, const ::u32 sv, const ::u32 si){\n"
        "        ++drawCount;\n"
        "        lastStartVertex = sv;\n"
        "        lastDrawStartInstance = si;\n"
        "    }\n"
        "    void drawIndexed(const ::u32, const ::u32, const ::u32 si, const ::i32 bv, const ::u32 sin){\n"
        "        ++drawIndexedCount;\n"
        "        lastStartIndex = si;\n"
        "        lastBaseVertex = bv;\n"
        "        lastIndexedStartInstance = sin;\n"
        "    }\n"
        "    void dispatch(const ::u32, const ::u32, const ::u32){ ++dispatchCount; }\n"
        "};\n",
        encoding="utf-8",
    )

    mock_adhd = reg_dir / "mock_reg.adhd"
    mock_adhd.write_text(
        "[cpp_header(\"mock_reg_rhi.h\"), cpp_name(\"::MockRegCmd\")]\r\n"
        "extern class MockRegCmd{\r\n"
        "    u32 bindCount;\r\n"
        "    u32 pushConstCount;\r\n"
        "    u32 drawCount;\r\n"
        "    u32 drawIndexedCount;\r\n"
        "    u32 dispatchCount;\r\n"
        "    u32 lastStartVertex;\r\n"
        "    u32 lastDrawStartInstance;\r\n"
        "    u32 lastStartIndex;\r\n"
        "    i32 lastBaseVertex;\r\n"
        "    u32 lastIndexedStartInstance;\r\n"
        "    void bindKernel(in Name id, in StringView v, in u32 requiredWaveSize);\r\n"
        "    void bindGraphicsPipeline(in Name vsId, in Name fsId, in StringView v, in u64 sk);\r\n"
        "    b8 lastBindSucceeded()const;\r\n"
        "    void declareKernelResources<B>(in B b);\r\n"
        "    void setPushConstants<P>(in P p);\r\n"
        "    void draw(in u32 vc, in u32 ic, in u32 sv, in u32 si);\r\n"
        "    void drawIndexed(in u32 ic, in u32 inc, in u32 si, in i32 bv, in u32 sin);\r\n"
        "    void dispatch(in u32 x, in u32 y, in u32 z);\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    reg_adhd = reg_dir / "buckets_reg_e2e.adhd"
    reg_adhd.write_text(
        "#include \"impl/reg/mock_reg.adhd\"\r\n\r\n"
        "class RegHandleBox{\r\n"
        "    public GpuBuffer<u32> buf;\r\n"
        "    public u32 bias = 0u;\r\n"
        "    public u32 addBias(in u32 idx)const{ return this.buf[idx] + this.bias; }\r\n"
        "}\r\n"
        "class RegCpuHandleBox{\r\n"
        "    public Span<u32> buf;\r\n"
        "    public u32 bias = 0u;\r\n"
        "}\r\n"
        "class RegVertIn{\r\n"
        "    [semantic(\"POSITION\")] public f32x3u pos = f32x3u(0.0f);\r\n"
        "}\r\n"
        "class RegVertOut{\r\n"
        "    [semantic(\"SV_Position\")] public f32x4 svPos = f32x4(0.0f);\r\n"
        "}\r\n\r\n"
        "class RegWavesGfxPipe{\r\n"
        "    public RegVertOut vertex(in RegVertIn v, in f32 tint){\r\n"
        "        RegVertOut o;\r\n"
        "        o.svPos = f32x4(v.pos.x + tint, v.pos.y, v.pos.z, 1.0f);\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    [wavesize(32)]\r\n"
        "    public f32x4 fragment(in RegVertOut v, in f32 tint){\r\n"
        "        return f32x4(v.svPos.x, tint, 0.0f, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "class RegZeroCompPipe{\r\n"
        "    [numthreads(4, 1, 1)]\r\n"
        "    public void compute(mut GpuSpan<u32> outVals, in u32 add){\r\n"
        "        const u32 idx = GpuIndex();\r\n"
        "        if(idx < outVals.size())\r\n"
        "            outVals[idx] = outVals[idx] + add;\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(4)]\r\n"
        "void RegHandleMethodE2E(mut GpuSpan<u32> outVals, in RegHandleBox box){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    if(idx < outVals.size())\r\n"
        "        outVals[idx] = box.addBias(idx);\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(8)]\r\n"
        "void RegBarrierParityE2E(mut GpuSpan<u32> vals){\r\n"
        "    [groupshared] Array<u32, 8u> gs;\r\n"
        "    const u32 lid = GpuLocalIndex();\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    u32 loaded = 0u;\r\n"
        "    if(idx < vals.size()){ loaded = vals[idx]; }\r\n"
        "    gs[lid] = loaded;\r\n"
        "    GroupMemoryBarrierWithGroupSync();\r\n"
        "    if(idx < vals.size()){\r\n"
        "        u32 peer = gs[0u];\r\n"
        "        if(lid + 1u < 5u){ peer = gs[lid + 1u]; }\r\n"
        "        vals[idx] = gs[lid] + peer;\r\n"
        "    }\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(8)]\r\n"
        "void RegBuiltinsE2E(mut GpuSpan<u32> outU, mut GpuSpan<f32> outF){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    if(idx >= outU.size())\r\n"
        "        return;\r\n"
        "    const u32 lsb = LowestSetBit(idx + 0x18u);\r\n"
        "    const i32 ctz = CountTrailingZeros(idx + 0x18u);\r\n"
        "    const u32 pop = CountSetBits(lsb);\r\n"
        "    f32x3x3u m = f32x3x3u();\r\n"
        "    m._11 = 2.0f; m._12 = 1.0f; m._13 = 0.0f;\r\n"
        "    m._21 = 1.0f; m._22 = 3.0f; m._23 = 1.0f;\r\n"
        "    m._31 = 0.0f; m._32 = 1.0f; m._33 = 2.0f;\r\n"
        "    const f32x3x3u inv3 = Inverse(m);\r\n"
        "    const f32x3x4 m34 = MatrixIdentity<f32x3x4>();\r\n"
        "    const f32 det4 = MatrixDeterminant(MatrixIdentity<MatrixSingle>()).x;\r\n"
        "    outU[idx] = lsb + cast<u32>(ctz) + pop;\r\n"
        "    outF[idx] = Round(cast<f32>(idx) + 1.5f) + inv3._11 + m34._11 + det4;\r\n"
        "}\r\n\r\n"
        "class RegNarrowPipe{\r\n"
        "    [numthreads(1, 1, 1)]\r\n"
        "    public void compute(in i16 bias){ if(bias < 0){ GroupMemoryBarrier(); } }\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(1)]\r\n"
        "void RegHalfOnly(in f16 bias, in f16x3 rgb, mut GpuSpan<f32> dst){ dst[0u] = cast<f32>(bias) + cast<f32>(rgb.y); }\r\n"
        "class RegNarrowRow{ public u32 key = 0u; public i8 delta = 0; }\r\n"
        "[gpu_kernel(1)]\r\n"
        "void RegNarrowKernel(in i8 adjustment, in u8 tag, in i16 bias, in f16 gain, in u8x3 rgb, in Array<RegNarrowRow, 2> rows, mut GpuSpan<i32> dst){\r\n"
        "    dst[0u] = cast<i32>(adjustment) + cast<i32>(tag) + cast<i32>(bias) + cast<i32>(gain) + cast<i32>(rgb.z) + cast<i32>(rows[1u].delta);\r\n"
        "}\r\n\r\n"
        "[gpu_kernel(1)]\r\n"
        "void RegNarrowSpill(in Array<RegNarrowRow, 15> rows, mut GpuSpan<i32> dst){ dst[0u] = cast<i32>(rows[14u].delta); }\r\n"
        "[gpu_kernel(1)]\r\n"
        "void RegWideSpill(in Array<u32, 32> values, mut GpuSpan<u32> dst){ dst[0u] = values[31u]; }\r\n\r\n"
        "[serialize]\r\n"
        "class RegPackedWord{ public u64 bits = 0u; }\r\n"
        "[gpu_kernel(1)]\r\n"
        "void RegIntegerEdgesE2E(in RegPackedWord word, mut GpuSpan<u64> dst){\r\n"
        "    const u64 bits = word.bits;\r\n"
        "    dst[0u] = ReverseBits(bits);\r\n"
        "    dst[1u] = cast<u64>(ReverseBits(cast<u8>(bits)));\r\n"
        "    dst[2u] = cast<u64>(CountSetBits(cast<i8>(bits)));\r\n"
        "    dst[3u] = cast<u64>(CountTrailingZeros(cast<i16>(bits)));\r\n"
        "    dst[4u] = FloorLog2(bits);\r\n"
        "    dst[5u] = cast<u64>(FloorLog2(cast<i64>(bits)));\r\n"
        "}\r\n\r\n"
        "class RegE2EDriver{\r\n"
        "    public void runCpuChecks(mut Span<u32> methodOut, in RegCpuHandleBox cpuBox, mut Span<u32> barrierVals){\r\n"
        "        GpuRunCpu(RegHandleMethodE2E, methodOut.size(), methodOut, cpuBox);\r\n"
        "        GpuRunCpu(RegBarrierParityE2E, barrierVals.size(), barrierVals);\r\n"
        "    }\r\n"
        "    public b8 checkZeroShortCircuits(mut MockRegCmd cmd, mut GpuSpan<u32> roSpan){\r\n"
        "        const b8 d0 = GpuDraw(cmd, RegWavesGfxPipe, 0u, 1u, 7u, 9u, 1.0f);\r\n"
        "        const b8 d1 = GpuDrawIndexed(cmd, RegWavesGfxPipe, 0u, 1u, 3u, 4, 5u, 1.0f);\r\n"
        "        const b8 c0 = GpuDispatchGroups(cmd, RegZeroCompPipe, 0u, 1u, 1u, roSpan, 1u);\r\n"
        "        return d0 && d1 && c0;\r\n"
        "    }\r\n"
        "    public b8 drawRange(mut MockRegCmd cmd, in i64 vertex, in u64 instance){\r\n"
        "        return GpuDraw(cmd, RegWavesGfxPipe, 3u, 1u, vertex, instance, 1.0f);\r\n"
        "    }\r\n"
        "    public b8 indexedRange(mut MockRegCmd cmd, in u64 start, in i64 base){\r\n"
        "        return GpuDrawIndexed(cmd, RegWavesGfxPipe, 3u, 1u, start, base, 0u, 1.0f);\r\n"
        "    }\r\n"
        "    public b8 launchOffsets(mut MockRegCmd cmd){\r\n"
        "        const b8 d0 = GpuDraw(cmd, RegWavesGfxPipe, 3u, 2u, 11u, 22u, 1.0f);\r\n"
        "        const b8 d1 = GpuDrawIndexed(cmd, RegWavesGfxPipe, 6u, 2u, 5u, -3, 17u, 1.0f);\r\n"
        "        return d0 && d1;\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )

    for inp_path, ns, o_dir in (
        (mock_adhd, 'NWB::Impl::RegE2E', shaders_out),
        (reg_adhd, 'NWB::Impl::RegE2E', shaders_out),
    ):
        comp_res = run_adhd_compiler(
            compiler,
            [
                '--input', str(inp_path),
                '--output', str(o_dir),
                '--namespace', ns,
                '-I', str(src_root),
                '--cpp-include-dir', str(out_dir),
                '--cpp-include-dir', str(REPO_ROOT),
            ],
            cwd=work,
        )
        if comp_res.returncode != 0:
            raise AssertionError(f"buckets1_to_3 compile failed for {inp_path.name}:\n{comp_res.stdout}\n{comp_res.stderr}")

    for invalid, expected in (
        ("-1, 1u", "draw start offset must fit"),
        ("0u, 2147483648ull", "indexed draw base vertex must fit"),
    ):
        bad_draw = reg_dir / "bad_draw.adhd"
        bad_draw.write_text(reg_adhd.read_text(encoding="utf-8").replace("start, base, 0u", invalid + ", 0u"), encoding="utf-8")
        result = run_adhd_compiler(
            compiler, ["--input", bad_draw, "--output", shaders_out, "-I", src_root, "--cpp-include-dir", out_dir,
                       "--cpp-include-dir", REPO_ROOT], cwd=work, expect_ok=False,
        )
        assert expected in result.stderr + result.stdout, result

    slangi = shaders_out / "buckets_reg_e2e.adhd.slangi"
    slangi_text = slangi.read_text(encoding="utf-8")
    barrier_idx = slangi_text.find("void RegBarrierParityE2E")
    if barrier_idx < 0:
        raise AssertionError("buckets_reg_e2e.adhd.slangi missing RegBarrierParityE2E")
    next_shader_idx = slangi_text.find("[shader(", barrier_idx + 1)
    barrier_body = slangi_text[barrier_idx:] if next_shader_idx < 0 else slangi_text[barrier_idx:next_shader_idx]
    if ".__adhd_count_x" in barrier_body:
        raise AssertionError("RegBarrierParityE2E unexpectedly contains automatic early return before GroupMemoryBarrierWithGroupSync")

    slangc_caps = [
        "-capability", "spvShaderNonUniform",
    ]
    for stage, entry in (
        ("compute", "RegHandleMethodE2E"),
        ("compute", "RegBarrierParityE2E"),
        ("compute", "RegBuiltinsE2E"),
        ("compute", "RegIntegerEdgesE2E"),
        ("compute", "RegNarrowPipe_compute"),
        ("compute", "RegNarrowKernel"),
        ("compute", "RegHalfOnly"),
        ("vertex", "RegWavesGfxPipe_vertex"),
        ("fragment", "RegWavesGfxPipe_fragment"),
        ("compute", "RegZeroCompPipe_compute"),
    ):
        compile_slang_spirv(
            compiler,
            slangi,
            stage,
            entry,
            out_path=shaders_out / f"{entry}.spv",
            emit_directly=True,
            profile='spirv_1_5',
            extra_args=['-warnings-as-errors', 'all', *slangc_caps],
            cwd=shaders_out,
            validate=True,
            label=entry,
        )

    for entry in ("RegNarrowSpill", "RegWideSpill"):
        compile_slang_spirv(compiler, slangi, "compute", entry, emit_directly=True, profile="spirv_1_5", extra_args=slangc_caps)
    for entry in ("RegNarrowPipe_compute", "RegNarrowKernel", "RegNarrowSpill", "RegHalfOnly"):
        asm_path, _ = compile_slang_spirv(
            compiler, slangi, "compute", entry, target="spirv-asm",
            out_path=shaders_out / f"{entry}.spvasm", emit_directly=True,
            profile="spirv_1_5", extra_args=slangc_caps, cwd=shaders_out,
        )
        asm = asm_path.read_text(encoding="utf-8", errors="replace")
        if entry == "RegHalfOnly" and "OpCapability Int16" in asm:
            raise AssertionError(f"{entry} should require only float16 arithmetic for half parameters\n{asm}")
        if "OpTypePointer PushConstant" not in asm or any(cap in asm for cap in (
            "OpCapability StoragePushConstant", "OpCapability UniformAndStorageBuffer8BitAccess",
            "OpCapability UniformAndStorageBuffer16BitAccess",
        )):
            raise AssertionError(f"{entry} must load narrow arguments from 32-bit storage\n{asm}")

    clang_exe = resolve_cxx_compiler()
    if clang_exe is not None:
        driver_cpp = out_dir / "reg_driver.cpp"
        driver_exe = out_dir / "reg_driver"
        driver_cpp.write_text(
            '#include "impl/reg/buckets_reg_e2e.adhd.h"\n'
            '#include "mock_reg_rhi.h"\n'
            "#include <cassert>\n\n"
            "int main(){\n"
            "    using namespace NWB::Impl::RegE2E;\n\n"
            "    static_assert(RegWavesGfxPipe::s_FragmentWaveSize == 32u);\n"
            "    static_assert(RegWavesGfxPipe::s_VertexWaveSize == 0u);\n\n"
            "    ::u32 boxData[4] = { 2u, 4u, 6u, 8u };\n"
            "    ::u32 methodOut[4] = {};\n"
            "    RegCpuHandleBox cpuBox{};\n"
            "    cpuBox.buf = ::Span<::u32>(boxData, 4u);\n"
            "    cpuBox.bias = 10u;\n\n"
            "    ::u32 barrierVals[5] = { 10u, 20u, 30u, 40u, 50u };\n"
            "    RegE2EDriver drv;\n"
            "    drv.runCpuChecks(::Span<::u32>(methodOut, 4u), cpuBox, ::Span<::u32>(barrierVals, 5u));\n"
            "    assert(methodOut[0] == 12u && methodOut[1] == 14u && methodOut[2] == 16u && methodOut[3] == 18u);\n"
            "    assert(barrierVals[0] == 30u && barrierVals[1] == 50u && barrierVals[2] == 70u && barrierVals[3] == 90u && barrierVals[4] == 60u);\n\n"
            "    ::u64 edges[6] = {};\n"
            "    const auto output = ::Span<::u64>(edges, 6u);\n"
            "    static_assert(sizeof(RegNarrowPipe::Params) == 4u);\n"
            "    assert(RegNarrowPipe::Pack(-15).bias == -15);\n"
            "    using Narrow = RegNarrowKernelGpuKernel;\n"
            "    static_assert(offsetof(Narrow::Params, bias) == 6u && offsetof(Narrow::Params, gain) == 8u);\n"
            "    static_assert(offsetof(Narrow::Params, rgb) == 10u && offsetof(Narrow::Params, rows) == 16u);\n"
            "    static_assert(sizeof(RegNarrowRow) == 8u && offsetof(Narrow::Params, dst_slot) == 32u);\n"
            "    ::Array<RegNarrowRow, 2> rows{};\n"
            "    rows[1].delta = -127;\n"
            "    ::i32 result = 0;\n"
            "    Narrow::RunCpu(1u, -128, 255u, -32768, ::Float16(-3.5f), ::UChar3(0u, 1u, 253u), rows, ::Span<::i32>(&result, 1u));\n"
            "    assert(result == -128 + 255 - 32768 - 3 + 253 - 127);\n"
            "    static_assert(RegNarrowSpillGpuKernel::s_UsesParamSpill && sizeof(RegNarrowSpillGpuKernel::Params) == 136u);\n"
            "    ::Array<RegNarrowRow, 15> spilled{};\n"
            "    spilled[14].delta = -96;\n"
            "    RegNarrowSpillGpuKernel::RunCpu(1u, spilled, ::Span<::i32>(&result, 1u));\n"
            "    assert(result == -96);\n"
            "    static_assert(offsetof(RegIntegerEdgesE2EGpuKernel::Params, word) == 8u);\n"
            "    RegPackedWord word{};\n"
            "    RegIntegerEdgesE2EGpuKernel::RunCpu(1u, word, output);\n"
            "    assert(edges[3] == 16u && edges[4] == ~0ull && edges[5] == ~0ull);\n"
            "    word.bits = ~2ull;\n"
            "    RegIntegerEdgesE2EGpuKernel::RunCpu(1u, word, output);\n"
            "    assert(edges[0] == ~(1ull << 62u) && edges[1] == 0xbfu);\n"
            "    assert(edges[2] == 7u && edges[3] == 0u && edges[4] == 63u && edges[5] == 1u);\n\n"
            "    MockRegCmd cmd;\n"
            "    ::GpuSpan<::u32> dummySpan(1u, 16u, 0u);\n"
            "    assert(drv.checkZeroShortCircuits(cmd, dummySpan));\n"
            "    assert(cmd.bindCount == 0u && cmd.pushConstCount == 0u);\n"
            "    assert(cmd.drawCount == 0u && cmd.drawIndexedCount == 0u && cmd.dispatchCount == 0u);\n\n"
            "    assert(!drv.drawRange(cmd, -1ll, 0u));\n"
            "    assert(!drv.drawRange(cmd, 0ll, 0x100000000ull));\n"
            "    assert(!drv.indexedRange(cmd, 0x100000000ull, 0ll));\n"
            "    assert(!drv.indexedRange(cmd, 0u, -2147483649ll));\n"
            "    assert(!drv.indexedRange(cmd, 0u, 2147483648ll));\n"
            "    assert(cmd.bindCount == 0u && cmd.pushConstCount == 0u);\n"
            "    assert(drv.launchOffsets(cmd));\n"
            "    assert(cmd.drawCount == 1u && cmd.drawIndexedCount == 1u);\n"
            "    assert(cmd.lastStartVertex == 11u && cmd.lastDrawStartInstance == 22u);\n"
            "    assert(cmd.lastStartIndex == 5u && cmd.lastBaseVertex == -3 && cmd.lastIndexedStartInstance == 17u);\n"
            "    assert(drv.drawRange(cmd, 0xffffffffll, 0xffffffffull));\n"
            "    assert(cmd.lastStartVertex == 0xffffffffu && cmd.lastDrawStartInstance == 0xffffffffu);\n"
            "    assert(drv.indexedRange(cmd, 0xffffffffull, -2147483648ll));\n"
            "    assert(cmd.lastStartIndex == 0xffffffffu && cmd.lastBaseVertex == -2147483648ll);\n"
            "    return 0;\n"
            "}\n",
            encoding="utf-8",
        )
        compile_and_run_cxx(
            [driver_cpp, shaders_out / 'mock_reg.adhd.cpp', shaders_out / 'buckets_reg_e2e.adhd.cpp'],
            out_dir,
            driver_exe,
            run_cwd=out_dir,
            label='C++ harness',
        )

    print("PASS: buckets 1-3 regressions e2e CLI tests")


def run_windows_output_publication_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    work = root / "publication"
    work.mkdir()
    source = work / "source.adhd"
    source.write_text("const u32 k = 1u;", encoding="utf-8")
    depfile = work / "source.d"
    depfile.write_text("sentinel", encoding="utf-8")
    command = [compiler, "--input", source, "--output", work / "out", "--depfile", depfile]
    with depfile.open("rb") as original, subprocess.Popen(
        command, cwd=work, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors="replace"
    ) as process:
        observed_backup = False
        deadline = time.monotonic() + 10
        while process.poll() is None and time.monotonic() < deadline:
            try:
                reservation = next(work.glob(".source.d.*.backup")).open("rb")
            except (StopIteration, FileNotFoundError, PermissionError):
                time.sleep(0.001)
                continue
            with reservation:
                observed_backup = True
                original.close()
                time.sleep(0.030)
            break
        stdout, stderr = process.communicate(timeout=15)
        if not observed_backup or process.returncode or depfile.read_text(encoding="utf-8") == "sentinel":
            raise AssertionError(f"temporary backup reader prevented publication: {stdout}\n{stderr}")

    depfile.write_text("sentinel", encoding="utf-8")
    with depfile.open("rb"):
        result = run_subprocess_captured(command, cwd=work, timeout=10)
    message = result.stdout + result.stderr
    if result.returncode == 0 or not all(part in message for part in ("source.d", "back up destination", "error 32")):
        raise AssertionError(f"locked depfile did not report the failed operation: {message}")
    if depfile.read_text(encoding="utf-8") != "sentinel" or any(work.glob(".source.d.*")):
        raise AssertionError("locked depfile changed or left unused staging files")


def main() -> None:
    sys.modules.setdefault("adhd_compiler_cli_tests", sys.modules[__name__])
    global _CONFIGURED_CXX_COMPILER, _REQUIRE_CXX_COMPILER, _CONFIGURED_SPIRV_VAL, _REQUIRE_SPIRV_VAL

    parser = argparse.ArgumentParser(description="ADHD compiler CLI integration test suite")
    parser.add_argument("compiler", type=pathlib.Path, help="Path to nwb_adhd_compiler executable")
    parser.add_argument("--cxx-compiler", default=None, help="Explicit C++ compiler executable path")
    parser.add_argument("--require-cxx-compiler", action="store_true", help="Fail instead of skipping if no C++ compiler is available")
    parser.add_argument("--spirv-val", default=None, help="Explicit spirv-val executable path")
    parser.add_argument("--require-spirv-val", action="store_true", help="Fail instead of skipping if no spirv-val executable is available")
    parsed = parser.parse_args()

    _REQUIRE_CXX_COMPILER = bool(parsed.require_cxx_compiler)
    _CONFIGURED_CXX_COMPILER = resolve_tool_arg(
        parsed.cxx_compiler,
        f"Configured C++ compiler does not exist: {parsed.cxx_compiler}",
        required=_REQUIRE_CXX_COMPILER,
        default_in_path="clang++",
        missing_default_msg="--require-cxx-compiler set without --cxx-compiler or clang++ in PATH",
    )

    _REQUIRE_SPIRV_VAL = bool(parsed.require_spirv_val)
    _CONFIGURED_SPIRV_VAL = resolve_tool_arg(
        parsed.spirv_val,
        f"Configured spirv-val executable does not exist: {parsed.spirv_val}",
        required=_REQUIRE_SPIRV_VAL,
    )

    compiler = parsed.compiler.resolve()
    resolve_spirv_val(compiler)
    with tempfile.TemporaryDirectory(prefix="nwb_adhd_include_") as name:
        root = pathlib.Path(name)
        run_layout_cli_tests(compiler, root)
        if sys.platform == "win32":
            run_windows_output_publication_tests(compiler, root)
        source_dir = root / "source"
        include_dir = root / "include"
        output_dir = root / "output"
        source_dir.mkdir()
        include_dir.mkdir()
        source = source_dir / "input.adhd"
        source.write_text('#include "shared.adhd"\n', encoding="utf-8")
        (include_dir / "shared.adhd").write_text("", encoding="utf-8")
        command = [str(compiler), "--input", str(source), "--output", str(output_dir), "--include-dir", str(include_dir)]

        result = run_subprocess_captured(command, cwd=root)
        if result.returncode != 0:
            raise AssertionError(f"missing include did not fall back: {result.stdout}\n{result.stderr}")

        header = output_dir / "input.adhd.h"
        generated = output_dir / "input.adhd.cpp"
        header.write_text("header sentinel", encoding="utf-8")
        generated.write_text("source sentinel", encoding="utf-8")
        (source_dir / "shared.adhd").mkdir()
        result = run_subprocess_captured(command, cwd=root)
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
            result = run_subprocess_captured(command, cwd=root)
            if result.returncode == 0 or "same output name" not in result.stdout + result.stderr:
                raise AssertionError(f"colliding outputs did not fail: {result.stdout}\n{result.stderr}")
            if output_header.read_text(encoding="utf-8") != "header sentinel" or output_source.read_text(encoding="utf-8") != "source sentinel":
                raise AssertionError("colliding inputs changed existing generated output")

        absent_output = root / "not_created"
        command = [str(compiler), "--input", str(first), "--input", str(second), "--output", str(absent_output)]
        result = run_subprocess_captured(command, cwd=root)
        if result.returncode == 0 or absent_output.exists():
            raise AssertionError("colliding inputs created an output directory")

        for depfile in (first, output_header):
            command = [str(compiler), "--input", str(first), "--output", str(output_dir), "--depfile", str(depfile)]
            result = run_subprocess_captured(command, cwd=root)
            if result.returncode == 0 or first.read_text(encoding="utf-8") != "" or output_header.read_text(encoding="utf-8") != "header sentinel":
                raise AssertionError(f"depfile collision damaged input or output: {result.stdout}\n{result.stderr}")

        if sys.platform == "win32":
            drive_relative = first.drive + os.path.relpath(first, root)
            drive_rooted = str(first)[len(first.drive):]
            for depfile in (drive_relative, drive_rooted):
                command = [str(compiler), "--input", str(first), "--output", str(output_dir), "--depfile", depfile]
                result = run_subprocess_captured(command, cwd=root)
                if result.returncode == 0 or first.read_text(encoding="utf-8") != "" or output_header.read_text(encoding="utf-8") != "header sentinel":
                    raise AssertionError(f"Windows path collision damaged input or output: {result.stdout}\n{result.stderr}")

        command = [str(compiler), "--input", str(first), "--input", str(output_header), "--output", str(output_dir)]
        result = run_subprocess_captured(command, cwd=root)
        if result.returncode == 0 or output_header.read_text(encoding="utf-8") != "header sentinel":
            raise AssertionError(f"output collision damaged a later input: {result.stdout}\n{result.stderr}")

        include_source = root / "include_source"
        include_source.mkdir()
        main_source = include_source / "with_include.adhd"
        included = include_source / "shared.adhd"
        main_source.write_text('#include "shared.adhd"\n', encoding="utf-8")
        included.write_text("", encoding="utf-8")
        command = [str(compiler), "--input", str(main_source), "--output", str(output_dir), "--depfile", str(included)]
        result = run_subprocess_captured(command, cwd=root)
        if result.returncode == 0 or included.read_text(encoding="utf-8") != "":
            raise AssertionError(f"depfile collision damaged an included source: {result.stdout}\n{result.stderr}")

        if sys.platform == "win32":
            source_forms = (main_source.drive + os.path.relpath(main_source, root), str(main_source)[len(main_source.drive):])
            for source_form in source_forms:
                command = [str(compiler), "--input", source_form, "--output", str(output_dir)]
                result = run_subprocess_captured(command, cwd=root)
                if result.returncode != 0:
                    raise AssertionError(f"Windows source path failed to resolve its include: {result.stdout}\n{result.stderr}")

        invalid = second_dir / "invalid.adhd"
        invalid.write_text("class {", encoding="utf-8")
        command = [str(compiler), "--input", str(first), "--input", str(invalid), "--output", str(output_dir)]
        result = run_subprocess_captured(command, cwd=root)
        if result.returncode == 0 or output_header.read_text(encoding="utf-8") != "header sentinel" or output_source.read_text(encoding="utf-8") != "source sentinel":
            raise AssertionError(f"later compile failure changed earlier output: {result.stdout}\n{result.stderr}")

        distinct = second_dir / "distinct.adhd"
        distinct.write_text("", encoding="utf-8")
        output_header.write_text("header sentinel", encoding="utf-8")
        output_source.write_text("source sentinel", encoding="utf-8")
        blocked_source_output = output_dir / "distinct.adhd.cpp"
        blocked_source_output.mkdir()
        command = [str(compiler), "--input", str(first), "--input", str(distinct), "--output", str(output_dir)]
        result = run_subprocess_captured(command, cwd=root)
        if result.returncode == 0 or output_header.read_text(encoding="utf-8") != "header sentinel" or output_source.read_text(encoding="utf-8") != "source sentinel" or (output_dir / "distinct.adhd.h").exists():
            raise AssertionError(f"batch output write failure mutated earlier outputs: {result.stdout}\n{result.stderr}")
        blocked_source_output.rmdir()

        command = [str(compiler), "--input", str(first), "--input", str(distinct), "--output", str(output_dir)]
        result = run_subprocess_captured(command, cwd=root)
        if result.returncode != 0 or not (output_dir / "distinct.adhd.h").is_file():
            raise AssertionError(f"distinct outputs did not succeed: {result.stdout}\n{result.stderr}")

        hardlink_dep = root / "hardlink_dep.d"
        try:
            os.link(first, hardlink_dep)
        except OSError:
            print("SKIP: os.link unsupported on filesystem; skipping hardlinked depfile collision check")
            hardlink_dep = None
        if hardlink_dep is not None:
            command = [str(compiler), "--input", str(first), "--output", str(output_dir), "--depfile", str(hardlink_dep)]
            result = run_subprocess_captured(command, cwd=root)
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
        result = run_subprocess_captured(command, cwd=root)
        if result.returncode != 0 or "namespace NWB::SubPkg" not in (ns_out / "widget.adhd.h").read_text(encoding="utf-8"):
            raise AssertionError(f"relative/case-variant include-dir did not derive namespace: {result.stdout}\n{result.stderr}")

        bridge = ns_sub / "shader_bridge.adhd"
        bridge.write_text('#include "widget.adhd"\nu32 CurrentLane(){ return GpuIndex(); }\n', encoding="utf-8")
        host = ns_root / "host.adhd"
        host.write_text('#include "sub_pkg/shader_bridge.adhd"\nu32 ReadValue(){ return s_Value; }\n', encoding="utf-8")
        run_adhd_compiler(compiler, ["--input", host, "--output", ns_out], cwd=root, expect_ok=True,
                          context="nested local header imported through shader fragment without include directory")
        host_header = (ns_out / "host.adhd.h").read_text(encoding="utf-8")
        if '#include "sub_pkg/widget.adhd.h"' not in host_header or "shader_bridge.adhd.h" in host_header:
            raise AssertionError("transitive dependency lost its path relative to the host")

        operand = ns_sub / "operand.adhd"
        operand.write_text(
            "class Operand{\n"
            "    public u32 data = 0u;\n"
            "    public u32 operator-()const{ return GpuIndex(); }\n"
            "    public u32 operator-(in Operand rhs)const{ return rhs.data + GpuIndex(); }\n"
            "    public u32 operator[](in u32 index)const{ return index + GpuIndex(); }\n"
            "}\n", encoding="utf-8",
        )
        for access in ("-p", "p - p", "p[0u]"):
            host.write_text('#include "sub_pkg/operand.adhd"\n'
                            f'u32 Read(in Operand p){{ Vector<u32> host; return {access}; }}\n', encoding="utf-8")
            result = run_adhd_compiler(compiler, ["--input", host, "--output", ns_out], cwd=root,
                                       expect_ok=False, context=f"GPU-only operator {access} in host function")
            if "GPU-only operator cannot be used in CPU code" not in result.stdout + result.stderr:
                raise AssertionError(f"missing operator diagnostic for {access}\n{result.stdout}\n{result.stderr}")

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
                result = run_subprocess_captured(command, cwd=root)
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
                result = run_subprocess_captured([ninja, '-f', str(manifest)], cwd=root)
                if result.returncode != 0:
                    raise AssertionError(f"Ninja could not consume depfile: {result.stdout}\n{result.stderr}")
                result = run_subprocess_captured([ninja, '-f', str(manifest), '-t', 'deps', str(generated[0])], cwd=root)
                expected = (*inputs, dep_include)
                dependency_output = result.stdout.replace("\\", "/") if os.name == "nt" else result.stdout
                if result.returncode != 0 or any(path.as_posix() not in dependency_output for path in expected):
                    raise AssertionError(f"Ninja lost depfile dependencies: {result.stdout}\n{result.stderr}")
                timestamp = generated[0].stat().st_mtime_ns + 2_000_000_000
                os.utime(dep_input, ns=(timestamp, timestamp))
                result = run_subprocess_captured([ninja, '-f', str(manifest)], cwd=root)
                if result.returncode != 0 or "[1/1]" not in result.stdout:
                    raise AssertionError(f"Ninja did not rebuild after a dependency changed: {result.stdout}\n{result.stderr}")
                make = shutil.which("make") if os.name != "nt" else None
                if os.name != "nt" and not make:
                    print("SKIP: make not found; skipping Make depfile rebuild check")
                if make:
                    make_depfile = root / f"make_input_{index}.d"
                    make_depfile.write_text(dep_content, encoding="utf-8")
                    makefile = root / f"build_{index}.mk"
                    makefile.write_text(f"include {make_depfile.name}\n{make_escape(generated[0])}:\n\t@:\n", encoding="utf-8")
                    timestamp = time.time_ns() - 1_000_000_000
                    os.utime(dep_input, ns=(timestamp, timestamp))
                    os.utime(generated[0], ns=(timestamp - 1_000_000_000, timestamp - 1_000_000_000))
                    result = run_subprocess_captured([make, '-q', '-f', str(makefile), str(generated[0])], cwd=root)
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
                    result = run_subprocess_captured(command, cwd=root)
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
                result = run_subprocess_captured(command, cwd=root)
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
                    result = run_subprocess_captured(command, cwd=root)
                    if result.returncode == 0 or "cannot be represented safely" not in result.stdout + result.stderr:
                        raise AssertionError(f"unsafe terminal depfile path {name!r} was accepted: {result.stdout}\n{result.stderr}")
                    if any(path.read_text(encoding="utf-8") != "sentinel" for path in (terminal_header, terminal_source, terminal_depfile)):
                        raise AssertionError("unsafe terminal depfile path changed existing outputs")
        else:
            print("SKIP: Ninja depfile consumption check (Ninja not available)")

        from adhd_wave_parity import run_wave_parity_cli_tests, run_mask_parity_cli_tests
        from adhd_numeric_parity import run_numeric_parity_cli_tests
        from adhd_dispatch_parity import run_dispatch_parity_cli_tests
        from adhd_execution_parity import run_execution_parity_cli_tests

        parallel_cases = [
            ("run_dispatch_parity_cli_tests", lambda case_root: run_dispatch_parity_cli_tests(compiler, case_root)),
            ("run_mask_parity_cli_tests", lambda case_root: run_mask_parity_cli_tests(compiler, case_root)),
            ("run_numeric_parity_cli_tests", lambda case_root: run_numeric_parity_cli_tests(compiler, case_root)),
            ("run_wave_parity_cli_tests", lambda case_root: run_wave_parity_cli_tests(compiler, case_root)),
            ("run_execution_parity_cli_tests", lambda case_root: run_execution_parity_cli_tests(compiler, case_root)),
            ("check_unchanged_output_mtime_preserved", lambda case_root: check_unchanged_output_mtime_preserved(compiler, case_root)),
            ("check_asset_cook_roles", lambda case_root: check_asset_cook_roles(compiler, case_root)),
            ("check_conditional_exception_spec", lambda case_root: check_conditional_exception_spec(compiler, case_root)),
            ("run_simd_lane_cli_tests", lambda case_root: run_simd_lane_cli_tests(compiler, case_root)),
            ("run_slang_cli_tests", lambda case_root: run_slang_cli_tests(compiler, case_root)),
            ("run_shared_specialization_cli_test", lambda case_root: run_shared_specialization_cli_test(compiler, case_root)),
            ("run_cpp_sibling_cli_test", lambda case_root: run_cpp_sibling_cli_test(compiler, case_root)),
            ("run_cpp_import_cli_tests", lambda case_root: run_cpp_import_cli_tests(compiler, case_root, ninja)),
            ("run_slang_extern_cli_tests", lambda case_root: run_slang_extern_cli_tests(compiler, case_root)),
            ("run_shader_list_cli_tests", lambda case_root: run_shader_list_cli_tests(compiler, case_root)),
            ("run_seamless_gpu_end_to_end_cli_tests", lambda case_root: run_seamless_gpu_end_to_end_cli_tests(compiler, case_root)),
            ("run_seamless_wave4_end_to_end_cli_tests", lambda case_root: run_seamless_wave4_end_to_end_cli_tests(compiler, case_root)),
            ("run_seamless_wave5_end_to_end_cli_tests", lambda case_root: run_seamless_wave5_end_to_end_cli_tests(compiler, case_root)),
            ("run_seamless_high_leverage_end_to_end_cli_tests", lambda case_root: run_seamless_high_leverage_end_to_end_cli_tests(compiler, case_root)),
            ("run_seamless_wave1_extensions_e2e_cli_tests", lambda case_root: run_seamless_wave1_extensions_e2e_cli_tests(compiler, case_root)),
            ("run_seamless_coherence_e2e_cli_tests", lambda case_root: run_seamless_coherence_e2e_cli_tests(compiler, case_root)),
            ("run_language_cpu_ergonomics_e2e_cli_tests", lambda case_root: run_language_cpu_ergonomics_e2e_cli_tests(compiler, case_root)),
            ("run_canonical_include_regression_test", lambda case_root: run_canonical_include_regression_test(compiler, case_root)),
            ("run_gpu_diagnostics_e2e_cli_tests", lambda case_root: run_gpu_diagnostics_e2e_cli_tests(compiler, case_root)),
            ("run_wave1a_serialize_reflect_operators_e2e_cli_tests", lambda case_root: run_wave1a_serialize_reflect_operators_e2e_cli_tests(compiler, case_root)),
            ("run_wave1b_per_stage_and_typed_variants_e2e_cli_tests", lambda case_root: run_wave1b_per_stage_and_typed_variants_e2e_cli_tests(compiler, case_root)),
            ("run_wave1c_templated_gpu_kernels_and_pipelines_e2e_cli_tests", lambda case_root: run_wave1c_templated_gpu_kernels_and_pipelines_e2e_cli_tests(compiler, case_root)),
            ("run_wave2_declarative_pipeline_state_e2e_cli_tests", lambda case_root: run_wave2_declarative_pipeline_state_e2e_cli_tests(compiler, case_root)),
            ("run_wave3a_raytracing_intrinsics_and_indirect_e2e_cli_tests", lambda case_root: run_wave3a_raytracing_intrinsics_and_indirect_e2e_cli_tests(compiler, case_root)),
            ("run_wave3b_mesh_amp_perprimitive_e2e_cli_tests", lambda case_root: run_wave3b_mesh_amp_perprimitive_e2e_cli_tests(compiler, case_root)),
            ("run_wave3c_tess_geometry_e2e_cli_tests", lambda case_root: run_wave3c_tess_geometry_e2e_cli_tests(compiler, case_root)),
            ("run_wave4_gpu_for_enhancements_e2e_cli_tests", lambda case_root: run_wave4_gpu_for_enhancements_e2e_cli_tests(compiler, case_root)),
            ("run_wave5a_gpu_hardware_features_e2e_cli_tests", lambda case_root: run_wave5a_gpu_hardware_features_e2e_cli_tests(compiler, case_root)),
            ("run_wave5b_textures_and_multi_tlas_e2e_cli_tests", lambda case_root: run_wave5b_textures_and_multi_tlas_e2e_cli_tests(compiler, case_root)),
            ("run_wave5c_spec_constants_and_wavesize_e2e_cli_tests", lambda case_root: run_wave5c_spec_constants_and_wavesize_e2e_cli_tests(compiler, case_root)),
            ("run_wave_a_material_host_e2e_cli_tests", lambda case_root: run_wave_a_material_host_e2e_cli_tests(compiler, case_root)),
            ("run_wave_c1_interface_dispatch_and_instantiation_e2e_cli_tests", lambda case_root: run_wave_c1_interface_dispatch_and_instantiation_e2e_cli_tests(compiler, case_root)),
            ("run_const_fields_and_auto_attributes_cli_tests", lambda case_root: run_const_fields_and_auto_attributes_cli_tests(compiler, case_root)),
            ("run_colocation_and_boundary_cli_tests", lambda case_root: run_colocation_and_boundary_cli_tests(compiler, case_root)),
            ("run_group2_cpu_gpu_unification_e2e_cli_tests", lambda case_root: run_group2_cpu_gpu_unification_e2e_cli_tests(compiler, case_root)),
            ("run_group3_attributes_ergonomics_and_rt_sbt_e2e_cli_tests", lambda case_root: run_group3_attributes_ergonomics_and_rt_sbt_e2e_cli_tests(compiler, case_root)),
            ("run_group4_parity_runcpu_and_dispatch_auto_e2e_cli_tests", lambda case_root: run_group4_parity_runcpu_and_dispatch_auto_e2e_cli_tests(compiler, case_root)),
            ("run_buckets1_to_3_regressions_e2e_cli_tests", lambda case_root: run_buckets1_to_3_regressions_e2e_cli_tests(compiler, case_root)),
        ]
        max_workers = min(8, os.cpu_count() or 4)
        with concurrent.futures.ThreadPoolExecutor(max_workers=max_workers) as executor:
            future_to_name = {}
            for idx, (case_name, case_fn) in enumerate(parallel_cases):
                case_root = root / f"case_{idx:02d}"
                case_root.mkdir(parents=True, exist_ok=True)
                future_to_name[executor.submit(case_fn, case_root)] = case_name
            for future in concurrent.futures.as_completed(future_to_name):
                case_name = future_to_name[future]
                try:
                    future.result()
                except Exception as exc:
                    raise AssertionError(f"CLI integration case {case_name} failed: {exc}") from exc


if __name__ == "__main__":
    main()

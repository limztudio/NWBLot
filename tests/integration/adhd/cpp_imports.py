import os
import pathlib
import re
import shutil
import subprocess
import sys

from .dependencies import ninja_escape, unescape_gcc_depfile_text
from .toolchain import REPO_ROOT, run_adhd_compiler, run_subprocess_captured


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
        "extern u32 InspectWidget(const Widget widget, const WidgetMode mode);\n",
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
        "u32 Consume(const Widget widget){\n"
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


def run_cpp_import_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    ninja = shutil.which("ninja")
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
        "u32 ExerciseCliImport(const Widget widget){\n"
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
    if "widget_detail.h" in gen_header or "widget_detail.h" in externs_text:
        raise AssertionError("transitive declarations must use the imported SDK header")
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
        "u32 UseEmitted(const Widget w){\n"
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
        "    CacheBox(const u32 v);\n"
        "    u32 get()const;\n"
        "}\n"
        "u32 ReadCacheBox(const CacheBox b){ return b.get(); }\n"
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

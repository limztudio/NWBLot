import pathlib
import re

from .toolchain import compile_and_run_cxx, compile_slang_spirv, run_adhd_compiler


def run_generated_swizzle_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    source = root / "swizzles.adhd"
    kernels = [
        "class Params{ public u32 bias = u32(); public f32 scale = f32(); }",
        "T ClearValue<T>(const T value){ return T(); }",
        'StringView PickMode(const b8 flag, const StringView mode){ return Select(flag, mode, "default"); }',
        'StringView PickDefault(const b8 flag, const StringView mode){ return Select(flag, "default", mode); }',
        'StringView PickLiteral(const b8 flag){ return Select(flag, "a", "b"); }',
    ]
    vectors = (("Half", "f16x4", "Half4", "h"), ("Single", "f32x4", "Float4", "f"), ("Double", "f64x4", "Double4", ""))
    lanes = (1, 2, 3, 4)
    checks = []
    for precision, storage, cpp_row, suffix in vectors:
        scalar = storage.removesuffix("x4")
        register = f"Vector{precision}"
        kernel = f"Swizzle{precision}"
        kernels.append(f"[gpu_kernel(1)] void {kernel}(const GpuSpan<Params> src, mut GpuSpan<{storage}> dst){{")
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
        kernels.append(f"    t.x = cast<{scalar}>(ClearValue(src[0u].bias));")
        store("t", [0, 2, 6, 8])
        kernels.append(f"    t.wz[0u] = 3.0{suffix};")
        kernels.append("    u32 lane = GpuIndex();")
        kernels.append(f"    t.yzx[lane++] += 2.0{suffix};")
        kernels.append(f"    t.x = cast<{scalar}>(lane);")
        store("t", [1, 4, 6, 3])
        kernels.append(f"    const {scalar} old = t.yzx[lane++]++;")
        kernels.append(f"    const {scalar} next = --t.y;")
        store(f"old, next, t.z, cast<{scalar}>(lane)", [6, 3, 7, 2])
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

        increment = f"cast<{scalar}>(lane++)"
        store(increment, [2] * 4)
        kernels.append(f"    const {storage}u unaligned({increment});")
        store(f"{register}(unaligned)", [3] * 4)
        if precision != "Half":
            kernels.append(f"    const {storage}x4 square = {storage}x4({increment});")
            kernels.append(f"    const Matrix{precision} filled({increment});")
            store(f"Mul(Matrix{precision}(square), v)", [40] * 4)
            store("Mul(filled, v)", [50] * 4)
        store(f"cast<{scalar}>(lane)", [4 if precision == "Half" else 6] * 4)

        def store_converted(values, expected):
            store(", ".join(f"cast<{scalar}>({value})" for value in values), expected)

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
        "[gpu_kernel(1)] void BindType<Params>(const Params p, mut GpuSpan<Params> dst){ dst[0u] = p + Params(1u); }\n"
        "gpu_instantiate BindType<u32>;\n"
        "[gpu_kernel(1)] void BindValue(const u32 Params, mut GpuSpan<u32> dst){ dst[0u] = Params; }\n"
        "[gpu_kernel(1)] void BindNames(const u32 countX, const u32 groupX, const u32 cmd, const u32 pass, const u32 variantName, "
        "const u32 byteOffset, const u32 IsParallel, const u32 WaveSize, const u32 forEachIndex, mut GpuSpan<u32> dst){\n"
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
    source.write_text("void Change(mut VectorHalf h){} void Wrong(mut VectorSingle v){ Change(v); }\n", encoding="utf-8")
    result = run_adhd_compiler(compiler, ["--input", source, "--output", root], cwd=root,
                               expect_ok=False, context="writable register conversion")
    if "writable SIMD argument must match" not in result.stdout + result.stderr:
        raise AssertionError(f"missing writable SIMD mismatch diagnostic\n{result.stdout}\n{result.stderr}")
    for body in (
        "VectorSingle Read(const GpuRawBuffer src){ return src.load<f32x4>(0u); }",
        "void Take(const VectorSingle v){} void Pass(const GpuSpan<f32x4> src){ Take(src[0u]); }",
        "class Record{ public f32x3u p; } VectorSingle Read(const Record r){ return r.p; }",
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

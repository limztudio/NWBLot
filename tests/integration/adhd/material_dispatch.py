import pathlib
import re

from .toolchain import compile_and_run_cxx, compile_slang_spirv, resolve_cxx_compiler, run_adhd_compiler


def run_material_host_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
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
        "WaMatInst LoadWaMatInst(const WaMatCtx material){\r\n"
        "    WaMatInst inst;\r\n"
        "    inst.instanceWordBase = 0u;\r\n"
        "    return inst;\r\n"
        "}\r\n"
        "f32x4 LoadWaConstFloat4(const WaMatCtx material, const u32 offset){\r\n"
        "    const u32 w = offset >> 2u;\r\n"
        "    return f32x4(bit_cast<f32>(material.constWords[w]), bit_cast<f32>(material.constWords[w + 1u]), bit_cast<f32>(material.constWords[w + 2u]), bit_cast<f32>(material.constWords[w + 3u]));\r\n"
        "}\r\n"
        "u32 LoadWaConstU32(const WaMatCtx material, const u32 offset){\r\n"
        "    return material.constWords[offset >> 2u];\r\n"
        "}\r\n"
        "b8 LoadWaConstBool(const WaMatCtx material, const u32 offset){\r\n"
        "    return ((material.constWords[offset >> 2u] >> ((offset & 3u) * 8u)) & 0xffu) != 0u;\r\n"
        "}\r\n"
        "i8x2 LoadWaConstChar2(const WaMatCtx material, const u32 offset){\r\n"
        "    const u32 b0 = (material.constWords[offset >> 2u] >> ((offset & 3u) * 8u)) & 0xffu;\r\n"
        "    const u32 off1 = offset + 1u;\r\n"
        "    const u32 b1 = (material.constWords[off1 >> 2u] >> ((off1 & 3u) * 8u)) & 0xffu;\r\n"
        "    const i32 s0 = cast<i32>(b0 & 0x7fu) - cast<i32>(b0 & 0x80u);\r\n"
        "    const i32 s1 = cast<i32>(b1 & 0x7fu) - cast<i32>(b1 & 0x80u);\r\n"
        "    return i8x2(cast<i8>(s0), cast<i8>(s1));\r\n"
        "}\r\n"
        "u16 LoadWaConstU16(const WaMatCtx material, const u32 offset){\r\n"
        "    return cast<u16>((material.constWords[offset >> 2u] >> ((offset & 2u) * 8u)) & 0xffffu);\r\n"
        "}\r\n"
        "f16x2 LoadWaConstHalf2(const WaMatCtx material, const u32 offset){\r\n"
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
        "f16 LoadWaMutHalf(const WaMatCtx material, const WaMatInst instance, const u32 offset){\r\n"
        "    const u32 w = instance.instanceWordBase + (offset >> 2u);\r\n"
        "    return cast<f16>(F16ToF32((material.mutWords[w] >> ((offset & 2u) * 8u)) & 0xffffu));\r\n"
        "}\r\n"
        "f16x3 LoadWaMutHalf3(const WaMatCtx material, const WaMatInst instance, const u32 offset){\r\n"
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
        "f16x4 LoadWaMutHalf4(const WaMatCtx material, const WaMatInst instance, const u32 offset){\r\n"
        "    const u32 w0 = material.mutWords[instance.instanceWordBase + (offset >> 2u)];\r\n"
        "    const u32 w1 = material.mutWords[instance.instanceWordBase + (offset >> 2u) + 1u];\r\n"
        "    return f16x4(cast<f16>(F16ToF32(w0 & 0xffffu)), cast<f16>(F16ToF32((w0 >> 16u) & 0xffffu)), cast<f16>(F16ToF32(w1 & 0xffffu)), cast<f16>(F16ToF32((w1 >> 16u) & 0xffffu)));\r\n"
        "}\r\n"
        "f32 LoadWaMutFloat(const WaMatCtx material, const WaMatInst instance, const u32 offset){\r\n"
        "    return bit_cast<f32>(material.mutWords[instance.instanceWordBase + (offset >> 2u)]);\r\n"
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
        "void WaMaterialLoadKernel(const WaMatCtx ctx, const WaMatInst inst, mut GpuSpan<f32> outFloats){\r\n"
        "    const WaPbrMaterial m = GpuLoadMaterial<WaPbrMaterial>(ctx, inst);\r\n"
        "    outFloats[0] = cast<f32>(m.dynamic.tint.y) + cast<f32>(m.dynamic.roughness) + cast<f32>(m.dynamic.specularF0.z) + m.dynamic.emissiveScale + m.constant.baseColor.x + cast<f32>(m.constant.uvScale.y);\r\n"
        "}\r\n"
        "u64 QueryHashGeneric<T>(){\r\n"
        "    return MaterialLayoutHash<T>();\r\n"
        "}\r\n"
        "u32 QueryMutSizeGeneric<T>(){\r\n"
        "    return MaterialMutableByteSize<T>();\r\n"
        "}\r\n"
        "b8 OverlayPatchGeneric<TPatch>(const TPatch patch, mut Span<u8> bytes, mut Span<u8> mask){\r\n"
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
            "    for(::usize i = 0u; i < patchMask.size(); ++i){\n"
            "        const ::b8 expectedSet = (i >= 8u && i < 10u) || (i >= 16u && i < 20u);\n"
            "        assert(patchMask[i] == (expectedSet ? 0xffu : 0x00u));\n"
            "    }\n"
            "    assert(::std::fabs(outKernelResult[0u] - 6.87f) < 0.01f);\n"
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
        "ProbeInstance Fetch(const ProbeContext c){ return ProbeInstance(); }\n"
        "f32 Unrelated(mut ProbeContext c, const ProbeInstance i, const u32 o){ return 0.0f; }\n"
        "f32 WrongOffset(const ProbeContext c, const ProbeInstance i, const i32 o){ return 0.0f; }\n"
    )
    fetch_instance = "ProbeInstance Another(const ProbeContext c){ return ProbeInstance(); }\n"
    read_field = "f32 ReadField(const ProbeContext c, const ProbeInstance i, const ProbeOffset offset){ return 1.0f; }\n"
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
            probe_decls + loaders + "ProbeMaterial Check(const ProbeContext c, const ProbeInstance i){ "
            + f"return GpuLoadMaterial<ProbeMaterial>({arguments}); }}\n",
            encoding="utf-8",
        )
        checked = run_adhd_compiler(compiler, ["--input", probe, "--output", shaders_out, "--namespace", "NWB"], cwd=out_dir, expect_ok=not diagnostic, context=case)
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
        "f32 Load(const ProbeContext c, const ProbeInstance i, const u32 offset){ return 1.0f; }\n"
    )
    load = (
        "ProbeMaterial Check(const ProbeContext c, const ProbeInstance i){ "
        "return GpuLoadMaterial<ProbeMaterial>(c, i); }\n"
    )
    aggregate.write_text(
        preamble + f"class ProbeMaterial{{ {fields} }}\n" + load
        + "u32 PatchSize(const ProbeMaterialPatch patch){ return patch.materialMutableByteSize(); }\n",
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


def run_interface_dispatch_and_instantiation_e2e_cli_tests(compiler: pathlib.Path, root: pathlib.Path) -> None:
    clang_exe = resolve_cxx_compiler()

    interface_root = root / "wc1_e2e"
    src_root = interface_root / "src"
    out_root = interface_root / "out"
    interface_source = src_root / "impl" / "wc1"
    owner_src = src_root / "impl" / "wc1_owner"
    consumer_src = src_root / "impl" / "wc1_consumer"
    for p in (interface_source, owner_src, consumer_src, out_root):
        p.mkdir(parents=True, exist_ok=True)

    iface_hdr = interface_source / "iface_shared.adhd"
    iface_hdr.write_text(
        "interface IWaveC1Op{\r\n"
        "    f32 eval(const f32 x)const;\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    mod_a = interface_source / "mod_a.adhd"
    mod_a.write_text(
        "#include \"iface_shared.adhd\"\r\n"
        "const f32 k_Mul = 2.0f;\r\n"
        "f32 LocalScale(const f32 x){ return x * k_Mul; }\r\n"
        "class Impl : IWaveC1Op{\r\n"
        "    public f32 bias = 1.0f;\r\n"
        "    public f32 eval(const f32 x)const override{ return LocalScale(x) + this.bias; }\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    mod_b = interface_source / "mod_b.adhd"
    mod_b.write_text(
        "#include \"iface_shared.adhd\"\r\n"
        "const f32 k_Mul = 5.0f;\r\n"
        "f32 LocalScale(const f32 x){ return x * k_Mul; }\r\n"
        "class Impl : IWaveC1Op{\r\n"
        "    public f32 eval(const f32 x)const override{ return LocalScale(x) + 3.0f; }\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    disp_shader = interface_source / "disp_kernel.adhd"
    disp_shader.write_text(
        "#include \"iface_shared.adhd\"\r\n"
        "[gpu_kernel(4)]\r\n"
        "void DispatchOpKernel(const u32 opId, const f32 x, mut GpuSpan<f32> outVals){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    outVals[idx] = GpuDispatchInterface<IWaveC1Op>(opId, -1.0f).eval(x + cast<f32>(idx));\r\n"
        "}\r\n"
        "f32 HostDispatchEval(const u32 opId, const f32 x){\r\n"
        "    return GpuDispatchInterface<IWaveC1Op>(opId, -1.0f).eval(x);\r\n"
        "}\r\n"
        "f32 HostReadState(const Span<u8> bytes, const u32 offset){\r\n"
        "    return GpuDispatchInterface<IWaveC1Op>(1u, bytes, offset, -1.0f).eval(4.0f);\r\n"
        "}\r\n"
        "void RunDispatchCpu(const u32 opId, const f32 x, mut Span<f32> outVals){\r\n"
        "    GpuRunCpu(DispatchOpKernel, 4u, opId, x, outVals);\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    disp_out = out_root / "disp_out"
    disp_out.mkdir(parents=True, exist_ok=True)
    disp_depfile = interface_root / "disp_kernel.d"
    disp_res = run_adhd_compiler(
        compiler,
        ['--input', str(disp_shader), '--output', str(disp_out), '--include-dir', str(src_root), '--depfile', str(disp_depfile), '--interface-dispatch', f'IWaveC1Op=1:Impl@{mod_a.as_posix()}', '--interface-dispatch', f'IWaveC1Op=2:Impl@{mod_b.as_posix()}'],
        cwd=interface_root
    )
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

    prog_iface = interface_source / "prog_iface.adhd"
    prog_iface.write_text(
        "interface ICliColorProvider{\r\n"
        "    f32 colorScale()const;\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    prog_provider = interface_source / "prog_provider.adhd"
    prog_provider.write_text(
        "#include \"prog_iface.adhd\"\r\n"
        "class CliProgProvider : ICliColorProvider{\r\n"
        "    public f32 colorScale()const override{ return 0.5f; }\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    prog_pipe = interface_source / "prog_pipe.adhd"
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
        "    public ProgVOut vertex(const ProgVIn v){\r\n"
        "        ProgVOut o;\r\n"
        "        o.svPos = f32x4(v.pos.x, v.pos.y, v.pos.z, 1.0f);\r\n"
        "        return o;\r\n"
        "    }\r\n"
        "    public f32x4 fragment(const ProgVOut v){\r\n"
        "        P p = P();\r\n"
        "        return f32x4(p.colorScale(), 0.25f, 0.75f, 1.0f);\r\n"
        "    }\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    prog_out = out_root / "prog_out"
    prog_out.mkdir(parents=True, exist_ok=True)
    prog_res = run_adhd_compiler(
        compiler,
        ['--input', str(prog_pipe), '--output', str(prog_out), '--include-dir', str(src_root), '--gpu-instantiate', f'CliProgPipe<CliProgProvider>@{prog_provider.as_posix()}=impl/wc1/custom_cli_prog', '--emit-only-programmatic-gpu'],
        cwd=interface_root
    )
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

    owner_adhd = owner_src / "owner_kernel.adhd"
    owner_adhd.write_text(
        "interface ICpuGpuOp{\r\n"
        "    f32 apply(const f32 v)const;\r\n"
        "}\r\n"
        "[gpu_kernel(4)]\r\n"
        "void RunOpKernel<TOp : ICpuGpuOp>(mut GpuSpan<f32> outVals, const f32 base){\r\n"
        "    TOp op = TOp();\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    outVals[idx] = op.apply(base + cast<f32>(idx));\r\n"
        "}\r\n"
        "[gpu_kernel(4)]\r\n"
        "void RunDynDispatchKernel(const u32 id, const f32 base, mut GpuSpan<f32> outVals){\r\n"
        "    const u32 idx = GpuIndex();\r\n"
        "    outVals[idx] = GpuDispatchInterface<ICpuGpuOp>(id, -1.0f).apply(base + cast<f32>(idx));\r\n"
        "}\r\n",
        encoding="utf-8",
    )
    consumer_adhd = consumer_src / "consumer_host.adhd"
    consumer_adhd.write_text(
        "#include \"impl/wc1_owner/owner_kernel.adhd\"\r\n"
        "class MulOp : ICpuGpuOp{\r\n"
        "    public f32 apply(const f32 v)const override{ return v * 3.0f; }\r\n"
        "}\r\n"
        "class SparseAddOp : ICpuGpuOp{\r\n"
        "    public f32 apply(const f32 v)const override{ return v + 100.0f; }\r\n"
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
    ns_map = interface_root / "namespaces.txt"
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
        c_res = run_adhd_compiler(compiler, ['--input', str(src_item), '--output', str(dst_dir), '--namespace', ns_name, '--namespace-map', str(ns_map), '--include-dir', str(src_root), *extra_args], cwd=interface_root)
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
        compile_and_run_cxx([driver_cpp, cpp_out_root / 'impl' / 'wc1' / 'iface_shared.adhd.cpp', cpp_out_root / 'impl' / 'wc1' / 'disp_kernel.adhd.cpp', cpp_out_root / 'impl' / 'wc1_owner' / 'owner_kernel.adhd.cpp', cpp_out_root / 'impl' / 'wc1_consumer' / 'consumer_host.adhd.cpp'], cpp_out_root, driver_exe, cwd=interface_root, run_cwd=interface_root, build_timeout=45, run_timeout=30, label='C++ harness')

    print("PASS: wave_c1 interface dispatch and instantiation e2e CLI tests")

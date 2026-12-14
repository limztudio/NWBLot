// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "compile.h"

#include <engine_namespace.h>

#include <logger/client/module.h>

#include <core/alloc/scratch.h>
#include <core/assets/global.h>
#include <core/assets/input_list.h>
#include <core/common/application_entry.h>
#include <core/common/log.h>

#include <global/command_line.h>
#include <global/terminal_entry.h>

#include <CLI.hpp>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Pipeline{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_compiler_module{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr int s_ExitSuccess = 0;
inline constexpr int s_ExitFailure = 1;
inline constexpr int s_ExitFatal = -1;
inline constexpr AStringView s_CliHelpRequestName = "CallForHelp";
inline constexpr Name s_AdhdCompilerArena("pipeline/adhd_compiler");

static b8 AssignText(const AStringView text, Core::Assets::AssetString& output){
    if(!text.empty() && !IsSingleLinePathText(text)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Pipeline: paths must not contain nulls or newlines"));
        return false;
    }
    output.assign(text);
    return true;
}

static b8 AssignInputs(const Span<const AInteropString> values, Core::Assets::AssetVector<Core::Assets::AssetString>& outputs){
    auto& arena = outputs.get_allocator().arena();
    outputs.reserve(values.size());
    for(const AInteropString& value : values){
        Core::Assets::AssetString text(arena);
        if(value.empty() || !AssignText(value, text)){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Pipeline: input path must not be empty"));
            return false;
        }
        outputs.push_back(Move(text));
    }
    return true;
}

static int RunAdhdCompilerTool(const int argc, char** argv){
    Core::Assets::AssetArena arena(s_AdhdCompilerArena);
    Core::Alloc::ScratchArena scratchArena(s_AdhdCompilerArena);

    InteropVector<AInteropString> rawInputs;
    InteropVector<AInteropString> rawIncludeDirs;
    InteropVector<AInteropString> rawCppHeaders;
    InteropVector<AInteropString> rawCppIncludeDirs;
    InteropVector<AInteropString> rawMacroDefs;
    InteropVector<AInteropString> rawCppDefines;
    InteropVector<AInteropString> rawCppArgs;
    InteropVector<AInteropString> rawSlangHeaders;
    InteropVector<AInteropString> rawSlangIncludeDirs;
    InteropVector<AInteropString> rawSlangDefines;
    InteropVector<AInteropString> rawReservedShaderDefines;
    InteropVector<AInteropString> rawNamespacePreambles;
    InteropVector<AInteropString> rawInterfaceDispatchSpecs;
    InteropVector<AInteropString> rawGpuInstantiateSpecs;
    AInteropString rawMeshEmulationDefine;
    AInteropString rawSubsystemHeader;
    AInteropString rawSubsystemFamily;
    AInteropString rawSubsystemDescriptor;
    AInteropString rawSubsystemLoadFn;
    AInteropString rawSubsystemValidateFn;
    AInteropString rawInputList;
    AInteropString rawOutputPath;
    AInteropString rawDepfilePath;
    AInteropString rawCustomNamespace;
    AInteropString rawNamespaceMapPath;
    AInteropString rawEmitCppExternsPath;
    AInteropString rawEmitSlangExternsPath;
    AInteropString rawEmitShaderListPath;
    b8 noEmitSlang = false;
    b8 emitOnlyProgrammaticGpu = false;

    CLI::App app("NWB asset pipeline");
    app.add_option("input,--input", rawInputs, "Input assets; accepts multiple paths and repeated options");
    app.add_option("--input-list", rawInputList, "UTF-8 newline-separated input paths");
    app.add_option("-o,--output", rawOutputPath, "Output directory");
    app.add_option("-I,--include-dir", rawIncludeDirs, "Include search directories");
    app.add_option("--depfile", rawDepfilePath, "Output Makefile-style dependency file");
    app.add_option("--namespace", rawCustomNamespace, "Generated C++ enclosing namespace");
    app.add_option("--namespace-map", rawNamespaceMapPath, "Optional tab-delimited map of source paths to C++ namespaces");
    app.add_option("--cpp-header", rawCppHeaders, "Pre-imported C++ header paths");
    app.add_option("--cpp-include-dir", rawCppIncludeDirs, "C++ header include search directories");
    app.add_option("-D,--define", rawMacroDefs, "ADHD preprocessor macro definitions");
    app.add_option("--cpp-define", rawCppDefines, "C++ preprocessor macro definitions for imported headers");
    app.add_option("--cpp-arg", rawCppArgs, "Additional Clang compiler arguments for imported headers");
    app.add_option("--emit-cpp-externs", rawEmitCppExternsPath, "Output file path for generated C++ extern ADHD declarations");
    app.add_option("--slang-header", rawSlangHeaders, "Pre-imported Slang header paths");
    app.add_option("--slang-include-dir", rawSlangIncludeDirs, "Slang header include search directories");
    app.add_option("--slang-define", rawSlangDefines, "Slang preprocessor macro definitions for imported headers");
    app.add_option("--emit-slang-externs", rawEmitSlangExternsPath, "Output file path for generated Slang extern ADHD declarations");
    app.add_option("--emit-shader-list", rawEmitShaderListPath, "Output file path for discovered newline-separated ADHD shader source paths");
    app.add_flag("--no-emit-slang", noEmitSlang, "Skip writing .adhd.slangi outputs when compiling C++ targets");
    app.add_option("--reserved-shader-define", rawReservedShaderDefines, "Reserved shader macro names disallowed in [shader_define]");
    app.add_option("--mesh-emulation-define", rawMeshEmulationDefine, "Preprocessor macro name used for mesh-shader compute shadow extraction");
    app.add_option("--namespace-preamble", rawNamespacePreambles, "Namespace preamble include mapping (ns=<header> or ns*=<header>)");
    app.add_option("--interface-dispatch", rawInterfaceDispatchSpecs, "Interface dispatch binding (<Iface>=<id>:<Class>[@<modulePath>])");
    app.add_option("--gpu-instantiate", rawGpuInstantiateSpecs, "Programmatic gpu_instantiate (<Target><Args>[@<mod>...][=<CustomShaderName>])");
    app.add_flag("--emit-only-programmatic-gpu", emitOnlyProgrammaticGpu, "Emit only programmatic GPU entrypoints in Slang output");
    app.add_option("--subsystem-header", rawSubsystemHeader, "Preamble header for [subsystem] classes");
    app.add_option("--subsystem-family", rawSubsystemFamily, "C++ family base type for [subsystem] classes");
    app.add_option("--subsystem-descriptor", rawSubsystemDescriptor, "C++ field descriptor type for [subsystem] classes");
    app.add_option("--subsystem-load-fn", rawSubsystemLoadFn, "C++ binary load helper for [subsystem] classes");
    app.add_option("--subsystem-validate-fn", rawSubsystemValidateFn, "C++ payload validate helper for [subsystem] classes");

    return ::InvokeTerminalEntry<CLI::ParseError>([&](){
        CommandLineParseApp(app, argc, argv);

        if(rawInputs.empty() && rawInputList.empty()){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Pipeline: provide --input or --input-list"));
            return s_ExitFailure;
        }

        Core::Assets::AssetVector<Core::Assets::AssetString> inputs(arena);
        Core::Assets::AssetVector<Core::Assets::AssetString> includeDirs(arena);
        Core::Assets::AssetVector<Core::Assets::AssetString> cppHeaders(arena);
        Core::Assets::AssetVector<Core::Assets::AssetString> cppIncludeDirs(arena);
        Core::Assets::AssetVector<Core::Assets::AssetString> macroDefs(arena);
        Core::Assets::AssetVector<Core::Assets::AssetString> cppDefines(arena);
        Core::Assets::AssetVector<Core::Assets::AssetString> cppArgs(arena);
        Core::Assets::AssetVector<Core::Assets::AssetString> slangHeaders(arena);
        Core::Assets::AssetVector<Core::Assets::AssetString> slangIncludeDirs(arena);
        Core::Assets::AssetVector<Core::Assets::AssetString> slangDefines(arena);
        Core::Assets::AssetVector<Core::Assets::AssetString> reservedShaderDefines(arena);
        Core::Assets::AssetVector<Core::Assets::AssetString> namespacePreambles(arena);
        Core::Assets::AssetVector<Core::Assets::AssetString> interfaceDispatchSpecs(arena);
        Core::Assets::AssetVector<Core::Assets::AssetString> gpuInstantiateSpecs(arena);
        Core::Assets::AssetString meshEmulationDefine(arena);
        Core::Assets::AssetString subsystemHeader(arena);
        Core::Assets::AssetString subsystemFamily(arena);
        Core::Assets::AssetString subsystemDescriptor(arena);
        Core::Assets::AssetString subsystemLoadFn(arena);
        Core::Assets::AssetString subsystemValidateFn(arena);
        Core::Assets::AssetString outputPath(arena);
        Core::Assets::AssetString depfilePath(arena);
        Core::Assets::AssetString customNamespace(arena);
        Core::Assets::AssetString namespaceMapPath(arena);
        Core::Assets::AssetString emitCppExternsPath(arena);
        Core::Assets::AssetString emitSlangExternsPath(arena);
        Core::Assets::AssetString emitShaderListPath(arena);

        if(
            !AssignInputs(rawInputs, inputs)
            || !AssignInputs(rawIncludeDirs, includeDirs)
            || !AssignInputs(rawCppHeaders, cppHeaders)
            || !AssignInputs(rawCppIncludeDirs, cppIncludeDirs)
            || !AssignInputs(rawMacroDefs, macroDefs)
            || !AssignInputs(rawCppDefines, cppDefines)
            || !AssignInputs(rawCppArgs, cppArgs)
            || !AssignInputs(rawSlangHeaders, slangHeaders)
            || !AssignInputs(rawSlangIncludeDirs, slangIncludeDirs)
            || !AssignInputs(rawSlangDefines, slangDefines)
            || !AssignInputs(rawReservedShaderDefines, reservedShaderDefines)
            || !AssignInputs(rawNamespacePreambles, namespacePreambles)
            || !AssignInputs(rawInterfaceDispatchSpecs, interfaceDispatchSpecs)
            || !AssignInputs(rawGpuInstantiateSpecs, gpuInstantiateSpecs)
            || !AssignText(rawMeshEmulationDefine, meshEmulationDefine)
            || !AssignText(rawSubsystemHeader, subsystemHeader)
            || !AssignText(rawSubsystemFamily, subsystemFamily)
            || !AssignText(rawSubsystemDescriptor, subsystemDescriptor)
            || !AssignText(rawSubsystemLoadFn, subsystemLoadFn)
            || !AssignText(rawSubsystemValidateFn, subsystemValidateFn)
            || !AssignText(rawOutputPath, outputPath)
            || !AssignText(rawDepfilePath, depfilePath)
            || !AssignText(rawCustomNamespace, customNamespace)
            || !AssignText(rawNamespaceMapPath, namespaceMapPath)
            || !AssignText(rawEmitCppExternsPath, emitCppExternsPath)
            || !AssignText(rawEmitSlangExternsPath, emitSlangExternsPath)
            || !AssignText(rawEmitShaderListPath, emitShaderListPath)
        )
            return s_ExitFailure;

        if(outputPath.empty() && emitShaderListPath.empty()){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Pipeline: provide --output or --emit-shader-list"));
            return s_ExitFailure;
        }
        if(!rawInputList.empty()){
            const AStringView listText(rawInputList.data(), rawInputList.size());
            if(!IsSingleLinePathText(listText)){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Pipeline: paths must not contain nulls or newlines"));
                return s_ExitFailure;
            }
            if(!Core::Assets::ReadAssetInputList(inputs, scratchArena, Path(arena, listText), false))
                return s_ExitFailure;
        }

        AdhdCompiler::AdhdCompileOptions compileOptions(arena);
        compileOptions.inputs = inputs;
        compileOptions.includeDirectories = includeDirs;
        compileOptions.cppHeaders = cppHeaders;
        compileOptions.cppIncludeDirectories = cppIncludeDirs;
        compileOptions.macroDefinitions = macroDefs;
        compileOptions.cppDefines = cppDefines;
        compileOptions.cppCompilerArgs = cppArgs;
        compileOptions.slangHeaders = slangHeaders;
        compileOptions.slangIncludeDirectories = slangIncludeDirs;
        compileOptions.slangDefines = slangDefines;
        compileOptions.reservedShaderDefines = reservedShaderDefines;
        compileOptions.namespacePreambles = namespacePreambles;
        compileOptions.interfaceDispatchSpecs = interfaceDispatchSpecs;
        compileOptions.gpuInstantiateSpecs = gpuInstantiateSpecs;
        compileOptions.meshEmulationDefine = meshEmulationDefine;
        compileOptions.subsystemHeader = subsystemHeader;
        compileOptions.subsystemFamily = subsystemFamily;
        compileOptions.subsystemDescriptor = subsystemDescriptor;
        compileOptions.subsystemLoadFn = subsystemLoadFn;
        compileOptions.subsystemValidateFn = subsystemValidateFn;
        compileOptions.outputDirectory = outputPath;
        compileOptions.customNamespace = customNamespace;
        compileOptions.namespaceMapPath = namespaceMapPath;
        compileOptions.depfilePath = depfilePath;
        compileOptions.emitCppExternsPath = emitCppExternsPath;
        compileOptions.emitSlangExternsPath = emitSlangExternsPath;
        compileOptions.emitShaderListPath = emitShaderListPath;
        compileOptions.noEmitSlang = noEmitSlang;
        compileOptions.emitOnlyProgrammaticGpu = emitOnlyProgrammaticGpu;
        return AdhdCompiler::CompileAdhd(compileOptions) ? s_ExitSuccess : s_ExitFailure;
    }, [&](const CLI::ParseError& error){
        if(AStringView(error.get_name()) == s_CliHelpRequestName){
            FOUNDATION_COUT << app.help();
            return s_ExitSuccess;
        }
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Pipeline: failed to parse command line: {}"), ConvertString(error.what()));
        FOUNDATION_CERR << app.help();
        return s_ExitFailure;
    }, []()noexcept{ return s_ExitFatal; });
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_DEFINE_CONSOLE_TOOL_ENTRY_POINT(NWB::Log::ClientStandalone, FOUNDATION_TEXT(NWB_PIPELINE_TOOL_NAME), NWB::Pipeline::__hidden_adhd_compiler_module::s_ExitFatal, NWB::Pipeline::__hidden_adhd_compiler_module::RunAdhdCompilerTool)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <engine_namespace.h>

#include <core/alloc/scratch.h>
#include <core/assets/global.h>
#include <core/common/application_entry.h>

#include <global/terminal_entry.h>

#include <CLI.hpp>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#ifndef NWB_PIPELINE_BEGIN
#define NWB_PIPELINE_BEGIN NWB_BEGIN namespace Pipeline{
#define NWB_PIPELINE_END }; NWB_END
#endif


NWB_PIPELINE_BEGIN

namespace CompilerBootstrap{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr int s_PipelineExitSuccess = 0;
inline constexpr int s_PipelineExitFailure = 1;
inline constexpr int s_PipelineExitFatal = -1;
inline constexpr AStringView s_PipelineAppDescription = "NWB asset pipeline";
inline constexpr AStringView s_PipelineInputOption = "input,--input";
inline constexpr AStringView s_PipelineInputListOption = "--input-list";
inline constexpr AStringView s_PipelineOutputOption = "-o,--output";
inline constexpr AStringView s_PipelineIncludeDirOption = "-I,--include-dir";
inline constexpr AStringView s_PipelineDepfileOption = "--depfile";
inline constexpr AStringView s_PipelineNamespaceOption = "--namespace";
inline constexpr AStringView s_PipelineNamespaceMapOption = "--namespace-map";
inline constexpr AStringView s_PipelineCppHeaderOption = "--cpp-header";
inline constexpr AStringView s_PipelineCppIncludeDirOption = "--cpp-include-dir";
inline constexpr AStringView s_PipelineDefineOption = "-D,--define";
inline constexpr AStringView s_PipelineCppDefineOption = "--cpp-define";
inline constexpr AStringView s_PipelineCppArgOption = "--cpp-arg";
inline constexpr AStringView s_PipelineEmitCppExternsOption = "--emit-cpp-externs";
inline constexpr AStringView s_PipelineSlangHeaderOption = "--slang-header";
inline constexpr AStringView s_PipelineSlangIncludeDirOption = "--slang-include-dir";
inline constexpr AStringView s_PipelineSlangDefineOption = "--slang-define";
inline constexpr AStringView s_PipelineEmitSlangExternsOption = "--emit-slang-externs";
inline constexpr AStringView s_PipelineEmitShaderListOption = "--emit-shader-list";
inline constexpr AStringView s_PipelineNoEmitSlangOption = "--no-emit-slang";
inline constexpr AStringView s_PipelineReservedShaderDefineOption = "--reserved-shader-define";
inline constexpr AStringView s_PipelineMeshEmulationDefineOption = "--mesh-emulation-define";
inline constexpr AStringView s_PipelineNamespacePreambleOption = "--namespace-preamble";
inline constexpr AStringView s_PipelineSubsystemHeaderOption = "--subsystem-header";
inline constexpr AStringView s_PipelineSubsystemFamilyOption = "--subsystem-family";
inline constexpr AStringView s_PipelineSubsystemDescriptorOption = "--subsystem-descriptor";
inline constexpr AStringView s_PipelineSubsystemLoadFnOption = "--subsystem-load-fn";
inline constexpr AStringView s_PipelineSubsystemValidateFnOption = "--subsystem-validate-fn";
inline constexpr AStringView s_PipelineCliHelpRequestName = "CallForHelp";

struct PipelineOptions{
    Core::Assets::AssetVector<Core::Assets::AssetString> inputs;
    Core::Assets::AssetVector<Core::Assets::AssetString> includeDirectories;
    Core::Assets::AssetVector<Core::Assets::AssetString> cppHeaders;
    Core::Assets::AssetVector<Core::Assets::AssetString> cppIncludeDirectories;
    Core::Assets::AssetVector<Core::Assets::AssetString> macroDefinitions;
    Core::Assets::AssetVector<Core::Assets::AssetString> cppDefines;
    Core::Assets::AssetVector<Core::Assets::AssetString> cppCompilerArgs;
    Core::Assets::AssetVector<Core::Assets::AssetString> slangHeaders;
    Core::Assets::AssetVector<Core::Assets::AssetString> slangIncludeDirectories;
    Core::Assets::AssetVector<Core::Assets::AssetString> slangDefines;
    Core::Assets::AssetVector<Core::Assets::AssetString> reservedShaderDefines;
    Core::Assets::AssetVector<Core::Assets::AssetString> namespacePreambles;
    Core::Assets::AssetString meshEmulationDefine;
    Core::Assets::AssetString subsystemHeader;
    Core::Assets::AssetString subsystemFamily;
    Core::Assets::AssetString subsystemDescriptor;
    Core::Assets::AssetString subsystemLoadFn;
    Core::Assets::AssetString subsystemValidateFn;
    Core::Assets::AssetString outputPath;
    Core::Assets::AssetString depfilePath;
    Core::Assets::AssetString customNamespace;
    Core::Assets::AssetString namespaceMapPath;
    Core::Assets::AssetString emitCppExternsPath;
    Core::Assets::AssetString emitSlangExternsPath;
    Core::Assets::AssetString emitShaderListPath;
    b8 noEmitSlang = false;


public:
    explicit PipelineOptions(Core::Assets::AssetArena& arena)noexcept
        : inputs(arena)
        , includeDirectories(arena)
        , cppHeaders(arena)
        , cppIncludeDirectories(arena)
        , macroDefinitions(arena)
        , cppDefines(arena)
        , cppCompilerArgs(arena)
        , slangHeaders(arena)
        , slangIncludeDirectories(arena)
        , slangDefines(arena)
        , reservedShaderDefines(arena)
        , namespacePreambles(arena)
        , meshEmulationDefine(arena)
        , subsystemHeader(arena)
        , subsystemFamily(arena)
        , subsystemDescriptor(arena)
        , subsystemLoadFn(arena)
        , subsystemValidateFn(arena)
        , outputPath(arena)
        , depfilePath(arena)
        , customNamespace(arena)
        , namespaceMapPath(arena)
        , emitCppExternsPath(arena)
        , emitSlangExternsPath(arena)
        , emitShaderListPath(arena)
    {}
};

class PipelineCommandLine final : NoCopy{
public:
    PipelineCommandLine();
    PipelineCommandLine(PipelineCommandLine&&) = delete;


public:
    [[nodiscard]] Expected<PipelineOptions> parse(int argc, char** argv, Core::Assets::AssetArena& arena, Core::Alloc::ScratchArena& scratchArena);
    [[nodiscard]] int exit(const CLI::ParseError& error)const;

    template<typename ToolBody>
    [[nodiscard]] int run(const int argc, char** argv, ToolBody&& body, Core::Assets::AssetArena& arena, Core::Alloc::ScratchArena& scratchArena){
        return ::InvokeTerminalEntry<CLI::ParseError>([&](){
            auto options = parse(argc, argv, arena, scratchArena);
            if(!options)
                return s_PipelineExitFailure;
            return body(*options);
        }, [&](const CLI::ParseError& error){ return exit(error); }, []()noexcept{ return s_PipelineExitFatal; });
    }


private:
    InteropVector<AInteropString> m_inputs;
    InteropVector<AInteropString> m_includeDirectories;
    InteropVector<AInteropString> m_cppHeaders;
    InteropVector<AInteropString> m_cppIncludeDirectories;
    InteropVector<AInteropString> m_macroDefinitions;
    InteropVector<AInteropString> m_cppDefines;
    InteropVector<AInteropString> m_cppCompilerArgs;
    InteropVector<AInteropString> m_slangHeaders;
    InteropVector<AInteropString> m_slangIncludeDirectories;
    InteropVector<AInteropString> m_slangDefines;
    InteropVector<AInteropString> m_reservedShaderDefines;
    InteropVector<AInteropString> m_namespacePreambles;
    AInteropString m_meshEmulationDefine;
    AInteropString m_subsystemHeader;
    AInteropString m_subsystemFamily;
    AInteropString m_subsystemDescriptor;
    AInteropString m_subsystemLoadFn;
    AInteropString m_subsystemValidateFn;
    AInteropString m_inputList;
    AInteropString m_outputPath;
    AInteropString m_depfilePath;
    AInteropString m_customNamespace;
    AInteropString m_namespaceMapPath;
    AInteropString m_emitCppExternsPath;
    AInteropString m_emitSlangExternsPath;
    AInteropString m_emitShaderListPath;
    b8 m_noEmitSlang = false;
    CLI::App m_app;
};

};

using namespace CompilerBootstrap;

int RunPipelineTool(int argc, char** argv);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_PIPELINE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


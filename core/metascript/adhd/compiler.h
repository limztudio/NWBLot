// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/metascript/preprocessor.h>

#include "sema/symbol_table.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct CompiledShaderEntrypointInfo{
    MString entryPoint;
    u32 capabilityMask = ShaderCapabilityBit::None;


public:
    explicit CompiledShaderEntrypointInfo(MetaArena& arena)noexcept
        : entryPoint(arena)
    {}
};

struct CompiledSlangMetadata{
    b8 hasExternalIncludes = false;
    MVector<CompiledShaderEntrypointInfo> entrypoints;
    MVector<MString> gpuDependencies;


public:
    explicit CompiledSlangMetadata(MetaArena& arena)noexcept
        : entrypoints(arena)
        , gpuDependencies(arena)
    {}
};

struct CompileResult{
    TranslationUnit unit;
    SymbolTable symbols;
    MString preprocessedSource;
    MString generatedHeader;
    MString generatedSource;
    MString generatedSlang;
    CompiledSlangMetadata slangMetadata;
    MVector<ParseError> errors;


public:
    explicit CompileResult(MetaArena& arena)noexcept
        : unit(arena)
        , symbols(arena, unit)
        , preprocessedSource(arena)
        , generatedHeader(arena)
        , generatedSource(arena)
        , generatedSlang(arena)
        , slangMetadata(arena)
        , errors(arena)
    {}
    CompileResult(const CompileResult&) = delete;
    CompileResult(CompileResult&&) = delete;
    CompileResult& operator=(const CompileResult&) = delete;
    CompileResult& operator=(CompileResult&&) = delete;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Compiler{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct InterfaceDispatchEntry{
    u32 dispatchId = 0u;
    MStringView className;
    MStringView sourceFilePath;
};

struct InterfaceDispatchTable{
    MStringView interfaceName;
    Span<const InterfaceDispatchEntry> entries;
};

struct ProgrammaticGpuInstantiation{
    MStringView targetName;
    Span<const MString> templateArgs;
    Span<const MString> extraModulePaths;
    MStringView shaderCustomName;
};

struct CompileOptions{
    MStringView source;
    MStringView virtualFilePath;
    MStringView shaderVirtualFilePath;
    MStringView logicVirtualPath;
    IIncludeResolver* includeResolver = nullptr;
    MStringView customNamespace;
    Span<const MString> macroDefinitions;
    Span<const MString> shaderVariantDefines;
    Span<const MString> cppHeaders;
    Span<const MString> cppIncludeDirectories;
    Span<const MString> cppDefines;
    Span<const MString> cppCompilerArgs;
    Span<const MString> slangHeaders;
    Span<const MString> slangIncludeDirectories;
    Span<const MString> slangDefines;
    Span<const MStringView> reservedShaderDefines;
    Span<const NamespacePreambleConfig> namespacePreambles;
    SubsystemCodegenConfig subsystemConfig;
    Span<const InterfaceDispatchTable> interfaceDispatchTables;
    Span<const ProgrammaticGpuInstantiation> programmaticGpuInstantiations;
    MStringView emittedCppSiblingHeader;
    MString* outEmittedCppExterns = nullptr;
    MString* outEmittedSlangExterns = nullptr;
    b8 enableAutoProjectCppIncludes = true;
    b8 emitCpp = true;
    b8 emitSlang = true;
    b8 emitOnlyProgrammaticGpuEntrypoints = false;
    b8 strictHalfRounding = true;
    b8 strictRawBufferBounds = true;
};

[[nodiscard]] b8 Compile(const CompileOptions& options, MetaArena& arena, CompileResult& outResult);
[[nodiscard]] inline b8 Compile(const MStringView source, const MStringView virtualFilePath, MetaArena& arena, CompileResult& outResult){
    CompileOptions options;
    options.source = source;
    options.virtualFilePath = virtualFilePath;
    return Compile(options, arena, outResult);
}

[[nodiscard]] MString DeriveOutputFilename(MStringView virtualFilePath, MStringView suffix, MetaArena& arena);
[[nodiscard]] MString DeriveNamespaceFromPath(MStringView virtualFilePath, MetaArena& arena);
[[nodiscard]] inline MString DeriveHeaderFilename(const MStringView virtualFilePath, MetaArena& arena){ return DeriveOutputFilename(virtualFilePath, ContractSemantics::s_GeneratedHeaderSuffix, arena); }
[[nodiscard]] inline MString DeriveSourceFilename(const MStringView virtualFilePath, MetaArena& arena){ return DeriveOutputFilename(virtualFilePath, ContractSemantics::s_GeneratedSourceSuffix, arena); }
[[nodiscard]] inline MString DeriveSlangFilename(const MStringView virtualFilePath, MetaArena& arena){ return DeriveOutputFilename(virtualFilePath, ContractSemantics::s_GeneratedSlangSuffix, arena); }


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


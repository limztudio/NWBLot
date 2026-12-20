// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "global.h"

#include <core/metascript/adhd/compiler.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_COMPILER_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AdhdCompileOptions{
    Core::Metascript::MetaArena& arena;
    Span<const Core::Metascript::MString> inputs;
    Span<const Core::Metascript::MString> includeDirectories;
    Span<const Core::Metascript::MString> cppHeaders;
    Span<const Core::Metascript::MString> cppIncludeDirectories;
    Span<const Core::Metascript::MString> macroDefinitions;
    Span<const Core::Metascript::MString> cppDefines;
    Span<const Core::Metascript::MString> cppCompilerArgs;
    Span<const Core::Metascript::MString> slangHeaders;
    Span<const Core::Metascript::MString> slangIncludeDirectories;
    Span<const Core::Metascript::MString> slangDefines;
    Span<const Core::Metascript::MString> reservedShaderDefines;
    Span<const Core::Metascript::MString> namespacePreambles;
    Span<const Core::Metascript::MString> logicRoots;
    Span<const Core::Metascript::MString> interfaceDispatchSpecs;
    Span<const Core::Metascript::MString> gpuInstantiateSpecs;
    Core::Metascript::MStringView meshEmulationDefine;
    Core::Metascript::MStringView subsystemHeader;
    Core::Metascript::MStringView subsystemFamily;
    Core::Metascript::MStringView subsystemDescriptor;
    Core::Metascript::MStringView subsystemLoadFn;
    Core::Metascript::MStringView subsystemValidateFn;
    Core::Metascript::MStringView outputDirectory;
    Core::Metascript::MStringView customNamespace;
    Core::Metascript::MStringView namespaceMapPath;
    Core::Metascript::MStringView depfilePath;
    Core::Metascript::MStringView emitCppExternsPath;
    Core::Metascript::MStringView emitSlangExternsPath;
    Core::Metascript::MStringView emitShaderListPath;
    b8 noEmitSlang = false;
    b8 emitOnlyProgrammaticGpu = false;


public:
    explicit AdhdCompileOptions(Core::Metascript::MetaArena& inArena)noexcept
        : arena(inArena)
    {}
};


[[nodiscard]] b8 CompileAdhd(const AdhdCompileOptions& options);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_COMPILER_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


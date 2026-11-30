// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/metascript/adhd/compiler.h>
#include <core/metascript/adhd/shader_metadata.h>
#include <core/metascript/adhd/clang/cpp_header_importer.h>
#include <core/metascript/preprocessor_macro_expander.h>
#include <core/graphics/backend_selection/backend.h>
#include <core/graphics/runtime/runtime.h>
#include <core/metascript/parser.h>
#include <core/task/gpu/task_graph.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests::Metascript{

namespace CompilerApi = Core::Metascript::Adhd;
namespace MetaApi = Core::Metascript;

template<typename T>
using AstPointerList = MetaApi::MVector<T*>;

template<typename T>
[[nodiscard]] Optional<NotNull<const T*>> BorrowAstNode(const AstPointerList<T>& list, usize index)noexcept{
    const T* node = list[index];
    if(!node)
        return {};
    return MakeNotNull(node);
}

inline void ConfigureNativeImport(CompilerApi::CppHeaderImportOptions& options, MetaApi::MVector<MetaApi::MString>& defines, MetaApi::MetaArena& arena){
#if defined(FOUNDATION_DEBUG)
    defines.push_back(MetaApi::MString("FOUNDATION_DEBUG", arena));
#elif defined(FOUNDATION_OPTIMIZE)
    defines.push_back(MetaApi::MString("FOUNDATION_OPTIMIZE", arena));
#elif defined(FOUNDATION_FINAL)
    defines.push_back(MetaApi::MString("FOUNDATION_FINAL", arena));
#endif
#if defined(NWB_DEBUG)
    defines.push_back(MetaApi::MString("NWB_DEBUG", arena));
#elif defined(NWB_OPTIMIZE)
    defines.push_back(MetaApi::MString("NWB_OPTIMIZE", arena));
#elif defined(NWB_FINAL)
    defines.push_back(MetaApi::MString("NWB_FINAL", arena));
#endif
#if defined(_MSC_VER) && defined(_DEBUG)
    defines.push_back(MetaApi::MString("_DEBUG", arena));
#endif
    options.defines = Span<const MetaApi::MString>(defines.data(), defines.size());
}

[[nodiscard]] constexpr usize NativeDocumentSize()noexcept{ return sizeof(MetaApi::Document); }
[[nodiscard]] constexpr usize NativeDescriptorHeapSize()noexcept{ return sizeof(Core::GpuDescriptorHeap); }
[[nodiscard]] constexpr usize NativeTaskGraphSize()noexcept{ return sizeof(Core::GpuTaskGraph); }
[[nodiscard]] constexpr usize NativeGraphicsRuntimeSize()noexcept{ return sizeof(Core::GraphicsRuntime); }

inline void SetCompilerResolver(CompilerApi::Compiler::CompileOptions& options, MetaApi::IIncludeResolver& resolver)noexcept{ options.includeResolver = &resolver; }
inline void SetExternOutput(CompilerApi::Compiler::CompileOptions& options, MetaApi::MString& output)noexcept{ options.outEmittedCppExterns = &output; }
inline void SetSlangImportDirsAndOutput(
    CompilerApi::Compiler::CompileOptions& options,
    const MetaApi::MVector<MetaApi::MString>& cppIncludeDirs,
    const MetaApi::MVector<MetaApi::MString>& slangIncludeDirs,
    MetaApi::MString& emittedSlangExterns
)noexcept{
    options.cppIncludeDirectories = Span<const MetaApi::MString>(cppIncludeDirs.data(), cppIncludeDirs.size());
    options.slangIncludeDirectories = Span<const MetaApi::MString>(slangIncludeDirs.data(), slangIncludeDirs.size());
    options.outEmittedSlangExterns = &emittedSlangExterns;
}

inline void SetConstantType(CompilerApi::TemplateParamDecl& parameter, CompilerApi::TypeRef& type)noexcept{ parameter.constValueType = &type; }

[[nodiscard]] inline Optional<NotNull<const CompilerApi::TypeRef*>> BorrowSubstitutedType(const CompilerApi::SymbolTable& symbols, const CompilerApi::TypeRef& type, const CompilerApi::TemplateParamDecl& parameter, const CompilerApi::TypeArg& argument){
    const auto* substituted = symbols.substituteTypeParams(type, { &parameter, 1u }, { &argument, 1u });
    if(!substituted)
        return {};
    return MakeNotNull(substituted);
}

class MacroMap : public MetaApi::Preprocessor::MacroMap{
public:
    explicit MacroMap(MetaApi::MetaArena& arena) : MetaApi::Preprocessor::MacroMap(0u, TransparentStringHash<MetaApi::MString>(), TransparentStringEqual<MetaApi::MString>(), arena){}
    void store(MetaApi::MString& key, MetaApi::PreprocessorMacro& macro){ insert_or_assign(Move(key), Move(macro)); }
    [[nodiscard]] Optional<NotNull<MetaApi::PreprocessorMacro*>> borrow(MetaApi::MStringView name){
        auto entry = find(name);
        if(entry == end())
            return {};
        return MakeNotNull(&entry.value());
    }
};

struct ShaderMetadataTestResult{
    MetaApi::MString formattedIds;
    MetaApi::MString summary;
    MetaApi::MString firstError;
    usize entryCount = 0u;
    b8 ok = false;


public:
    explicit ShaderMetadataTestResult(MetaApi::MetaArena& arena)noexcept
        : formattedIds(arena)
        , summary(arena)
        , firstError(arena)
    {}
};

inline void RunExtractShaderMetadata(
    const Span<const MetaApi::MString> sources,
    const Span<const MetaApi::MString> relPaths,
    MetaApi::MetaArena& arena,
    ShaderMetadataTestResult& out
){
    out.formattedIds.clear();
    out.summary.clear();
    out.firstError.clear();
    out.entryCount = 0u;
    out.ok = false;
    if(sources.size() != relPaths.size()){
        out.firstError.assign("mismatched source and path counts");
        return;
    }

    MetaApi::MVector<CompilerApi::ExtractedShaderEntry> allEntries(arena);
    for(usize i = 0u; i < sources.size(); ++i){
        MetaApi::MVector<CompilerApi::ExtractedShaderEntry> entries(arena);
        MetaApi::MVector<MetaApi::ParseError> errors(arena);
        if(!CompilerApi::ShaderMetadataExtractor::ExtractFromSource(
            MetaApi::MStringView(sources[i].data(), sources[i].size()),
            MetaApi::MStringView(relPaths[i].data(), relPaths[i].size()),
            arena,
            entries,
            errors
        )){
            if(!errors.empty())
                out.firstError.assign(errors[0].message.data(), errors[0].message.size());
            return;
        }
        for(CompilerApi::ExtractedShaderEntry& e : entries)
            allEntries.push_back(Move(e));
    }

    out.entryCount = allEntries.size();
    for(const CompilerApi::ExtractedShaderEntry& e : allEntries){
        out.summary.append(e.name.data(), e.name.size());
        out.summary.push_back('|');
        out.summary.append(e.stage.data(), e.stage.size());
        out.summary.push_back('|');
        out.summary.append(e.slangStage.data(), e.slangStage.size());
        out.summary.push_back('|');
        out.summary.append(e.shaderAssetType.data(), e.shaderAssetType.size());
        out.summary.push_back('|');
        out.summary.append(e.entryPoint.data(), e.entryPoint.size());
        out.summary.push_back('|');
        out.summary.append(e.sourcePath.data(), e.sourcePath.size());
        out.summary.push_back('|');
        out.summary.append(e.optimizationLevel.data(), e.optimizationLevel.size());
        out.summary.push_back('|');
        out.summary.append(e.rayQuery ? "1" : "0");
        out.summary.push_back('|');
        out.summary.append(e.emitMeshComputeShadow ? "1" : "0");
        out.summary.push_back('|');
        for(usize d = 0u; d < e.defines.size(); ++d){
            if(d > 0u)
                out.summary.push_back(';');
            out.summary.append(e.defines[d].name.data(), e.defines[d].name.size());
            out.summary.push_back('=');
            for(usize v = 0u; v < e.defines[d].values.size(); ++v){
                if(v > 0u)
                    out.summary.push_back(',');
                out.summary.append(e.defines[d].values[v].data(), e.defines[d].values[v].size());
            }
        }
        out.summary.push_back('\n');
    }

    MetaApi::MVector<MetaApi::ParseError> formatErrors(arena);
    out.formattedIds = CompilerApi::ShaderMetadataExtractor::FormatShaderIdsAdhd(allEntries, arena, &formatErrors);
    if(!formatErrors.empty()){
        out.firstError.assign(formatErrors[0].message.data(), formatErrors[0].message.size());
        return;
    }
    out.ok = true;
}

};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


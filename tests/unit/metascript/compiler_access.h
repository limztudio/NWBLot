// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/metascript/adhd/compiler.h>
#include <core/metascript/adhd/material_metadata.h>
#include <core/metascript/adhd/shader_metadata.h>
#include <core/metascript/adhd/clang/cpp_header_importer.h>
#include <core/metascript/adhd/parser/expr_parser.h>
#include <core/metascript/arena_names.h>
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
inline void SetImplSubsystemConfig(CompilerApi::Compiler::CompileOptions& options)noexcept{
    options.subsystemConfig.requiredPreambleHeader = "<impl/assets_subsystem/asset.adhd.h>";
    options.subsystemConfig.familyType = "::NWB::Impl::ISubsystem";
    options.subsystemConfig.descriptorType = "::NWB::Impl::SubsystemFieldValueDescriptor";
    options.subsystemConfig.loadFunction = "::NWB::Impl::LoadSubsystemBinary";
    options.subsystemConfig.validateFunction = "::NWB::Impl::ValidateSubsystemPayload";
}
inline void SetImplNamespacePreambles(CompilerApi::Compiler::CompileOptions& options)noexcept{
    static constexpr Array<CompilerApi::NamespacePreambleConfig, 2u> s_ImplPreambles = {{
        { .namespaceMatch = "NWB::Impl::Scene", .headerText = "<impl/ecs_scene/global.adhd.h>", .isPrefixMatch = false },
        { .namespaceMatch = "NWB::Impl",        .headerText = "<impl/global.adhd.h>",           .isPrefixMatch = true  },
    }};
    options.namespacePreambles = Span<const CompilerApi::NamespacePreambleConfig>(s_ImplPreambles.data(), s_ImplPreambles.size());
}
inline void SetImplReservedShaderDefines(CompilerApi::Compiler::CompileOptions& options)noexcept{
    static constexpr Array<MetaApi::MStringView, 3u> s_ImplReserved = {{
        "NWB_CAUSTIC_PHOTON_TRANSPORT",
        "NWB_CSG_ENABLED",
        "NWB_MESH_SHADER_EMULATION_COMPUTE",
    }};
    options.reservedShaderDefines = Span<const MetaApi::MStringView>(s_ImplReserved.data(), s_ImplReserved.size());
}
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

[[nodiscard]] inline CompilerApi::TypeArg MakeConstantExprTypeArg(const MetaApi::MStringView exprText, MetaApi::MetaArena& arena){
    CompilerApi::TypeArg arg;
    MetaApi::MVector<MetaApi::ParseError> errors(arena);
    Core::Alloc::ScratchArena scratchArena{ MetaApi::MetascriptArenaScope::s_ParserScratch };
    MetaApi::ParserCursor cursor(exprText, arena, scratchArena, errors, nullptr);
    CompilerApi::TypeParser typeParser(cursor);
    CompilerApi::ExprParser exprParser(cursor, typeParser);
    if(const CompilerApi::Expr* parsed = exprParser.parseTemplateConstantArg())
        arg.constantExpr = CompilerApi::CloneConstantExpr(arena, parsed, true);
    return arg;
}

[[nodiscard]] inline MetaApi::MString FormatTypeArgConstant(const CompilerApi::TypeArg& arg, MetaApi::MetaArena& arena){
    MetaApi::MString out(arena);
    if(arg.constantExpr)
        CompilerApi::FormatConstantExprAdhd(out, *arg.constantExpr);
    return out;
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
    MetaApi::MString summary;
    MetaApi::MString firstError;
    usize entryCount = 0u;
    b8 ok = false;


public:
    explicit ShaderMetadataTestResult(MetaApi::MetaArena& arena)noexcept
        : summary(arena)
        , firstError(arena)
    {}
};

inline void RunExtractShaderMetadata(
    const Span<const MetaApi::MString> sources,
    const Span<const MetaApi::MString> relPaths,
    MetaApi::MetaArena& arena,
    ShaderMetadataTestResult& out
){
    out.summary.clear();
    out.firstError.clear();
    out.entryCount = 0u;
    out.ok = false;
    if(sources.size() != relPaths.size()){
        out.firstError.assign("mismatched source and path counts");
        return;
    }

    static constexpr Array<MetaApi::MStringView, 3u> s_ImplReserved = {{
        "NWB_CAUSTIC_PHOTON_TRANSPORT",
        "NWB_CSG_ENABLED",
        "NWB_MESH_SHADER_EMULATION_COMPUTE",
    }};
    CompilerApi::ShaderMetadataOptions metaOpts;
    metaOpts.reservedDefines = Span<const MetaApi::MStringView>(s_ImplReserved.data(), s_ImplReserved.size());
    metaOpts.meshComputeEmulationDefine = "NWB_MESH_SHADER_EMULATION_COMPUTE";

    MetaApi::MVector<CompilerApi::ExtractedShaderEntry> allEntries(arena);
    for(usize i = 0u; i < sources.size(); ++i){
        MetaApi::MVector<CompilerApi::ExtractedShaderEntry> entries(arena);
        MetaApi::MVector<MetaApi::ParseError> errors(arena);
        if(!CompilerApi::ShaderMetadataExtractor::ExtractFromSource(
            MetaApi::MStringView(sources[i].data(), sources[i].size()),
            MetaApi::MStringView(relPaths[i].data(), relPaths[i].size()),
            arena,
            entries,
            errors,
            metaOpts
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
        out.summary.append(e.entryPoint.data(), e.entryPoint.size());
        out.summary.push_back('|');
        out.summary.append(e.optimizationLevel.data(), e.optimizationLevel.size());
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

    out.ok = true;
}

struct MaterialMetadataTestResult{
    MetaApi::MString summary;
    MetaApi::MString firstError;
    usize interfaceCount = 0u;
    usize errorCount = 0u;
    b8 ok = false;


public:
    explicit MaterialMetadataTestResult(MetaApi::MetaArena& arena)noexcept
        : summary(arena)
        , firstError(arena)
    {}
};

inline void RunExtractMaterialMetadata(
    const MetaApi::MStringView source,
    const MetaApi::MStringView virtualPath,
    MetaApi::MetaArena& arena,
    MaterialMetadataTestResult& out
){
    out.summary.clear();
    out.firstError.clear();
    out.interfaceCount = 0u;
    out.errorCount = 0u;
    out.ok = false;

    MetaApi::MVector<CompilerApi::ExtractedMaterialInterface> interfaces(arena);
    MetaApi::MVector<MetaApi::ParseError> errors(arena);
    const b8 extracted = CompilerApi::MaterialMetadataExtractor::ExtractFromSource(
        source,
        virtualPath,
        arena,
        interfaces,
        errors
    );
    out.errorCount = errors.size();
    if(!errors.empty())
        out.firstError.assign(errors[0].message.data(), errors[0].message.size());
    if(!extracted)
        return;

    out.interfaceCount = interfaces.size();
    for(const CompilerApi::ExtractedMaterialInterface& iface : interfaces){
        out.summary.append(iface.name.data(), iface.name.size());
        out.summary.append("|c=");
        ::AppendUnsignedDecimal(out.summary, iface.constantByteSize);
        out.summary.append("|m=");
        ::AppendUnsignedDecimal(out.summary, iface.mutableByteSize);
        out.summary.append(iface.hasMutableBlocks ? "|mut=1|" : "|mut=0|");
        for(usize bi = 0u; bi < iface.blocks.size(); ++bi){
            if(bi > 0u)
                out.summary.push_back(';');
            const CompilerApi::ExtractedMaterialBlock& blk = iface.blocks[bi];
            out.summary.append(blk.name.data(), blk.name.size());
            out.summary.push_back(':');
            out.summary.append(blk.className.data(), blk.className.size());
            out.summary.append(blk.blockClass == CompilerApi::MaterialBlockClassKind::MaterialConstant ? ":C@" : ":M@");
            ::AppendUnsignedDecimal(out.summary, blk.storageByteBegin);
            out.summary.push_back('+');
            ::AppendUnsignedDecimal(out.summary, blk.byteSize);
            out.summary.push_back('[');
            for(usize fi = 0u; fi < blk.fields.size(); ++fi){
                if(fi > 0u)
                    out.summary.push_back(',');
                const CompilerApi::ExtractedMaterialField& fld = blk.fields[fi];
                out.summary.append(fld.name.data(), fld.name.size());
                out.summary.push_back(':');
                ::AppendUnsignedDecimal(out.summary, static_cast<u32>(fld.fieldType));
                out.summary.push_back('@');
                ::AppendUnsignedDecimal(out.summary, fld.offset);
                out.summary.push_back('+');
                ::AppendUnsignedDecimal(out.summary, fld.byteSize);
                out.summary.append("=(");
                ::AppendUnsignedDecimal(out.summary, fld.defaultWords[0]);
                out.summary.push_back(',');
                ::AppendUnsignedDecimal(out.summary, fld.defaultWords[1]);
                out.summary.push_back(',');
                ::AppendUnsignedDecimal(out.summary, fld.defaultWords[2]);
                out.summary.push_back(',');
                ::AppendUnsignedDecimal(out.summary, fld.defaultWords[3]);
                out.summary.push_back(')');
            }
            out.summary.push_back(']');
        }
        out.summary.push_back('\n');
    }

    out.ok = true;
}

};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/metascript/adhd/compiler.h>
#include <core/metascript/adhd/class_metadata.h>
#include <core/metascript/adhd/logic_metadata.h>
#include <core/metascript/adhd/subsystem_metadata.h>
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
inline void SetEmitOnlyProgrammaticGpuEntrypoints(CompilerApi::Compiler::CompileOptions& options, const b8 enabled)noexcept{ options.emitOnlyProgrammaticGpuEntrypoints = enabled; }

struct CompilerDispatchEntrySpec final{
    u32 dispatchId = 0u;
    MetaApi::MString className;
    MetaApi::MString sourceFilePath;


public:
    explicit CompilerDispatchEntrySpec(MetaApi::MetaArena& arena)noexcept
        : className(arena)
        , sourceFilePath(arena)
    {}
};

struct CompilerDispatchTableSpec final{
    MetaApi::MString interfaceName;
    MetaApi::MVector<CompilerDispatchEntrySpec> entries;
    MetaApi::MVector<CompilerApi::Compiler::InterfaceDispatchEntry> finalEntries;


public:
    explicit CompilerDispatchTableSpec(MetaApi::MetaArena& arena)noexcept
        : interfaceName(arena)
        , entries(arena)
        , finalEntries(arena)
    {}
};

struct CompilerProgrammaticInstSpec final{
    MetaApi::MString targetName;
    MetaApi::MVector<MetaApi::MString> templateArgs;
    MetaApi::MVector<MetaApi::MString> extraModulePaths;
    MetaApi::MString shaderCustomName;


public:
    explicit CompilerProgrammaticInstSpec(MetaApi::MetaArena& arena)noexcept
        : targetName(arena)
        , templateArgs(arena)
        , extraModulePaths(arena)
        , shaderCustomName(arena)
    {}
};

struct CompilerDispatchConfig final{
    MetaApi::MetaArena& arena;
    MetaApi::MVector<CompilerDispatchTableSpec> tableStorage;
    MetaApi::MVector<CompilerApi::Compiler::InterfaceDispatchTable> finalTables;
    MetaApi::MVector<CompilerProgrammaticInstSpec> instStorage;
    MetaApi::MVector<CompilerApi::Compiler::ProgrammaticGpuInstantiation> finalInsts;


public:
    explicit CompilerDispatchConfig(MetaApi::MetaArena& inArena)noexcept
        : arena(inArena)
        , tableStorage(inArena)
        , finalTables(inArena)
        , instStorage(inArena)
        , finalInsts(inArena)
    {}

    void addInterfaceDispatchEntry(
        const MetaApi::MStringView interfaceName,
        const u32 dispatchId,
        const MetaApi::MStringView className,
        const MetaApi::MStringView sourceFilePath
    ){
        CompilerDispatchTableSpec* target = nullptr;
        for(CompilerDispatchTableSpec& tbl : tableStorage){
            if(MetaApi::MStringView(tbl.interfaceName.data(), tbl.interfaceName.size()) == interfaceName){
                target = &tbl;
                break;
            }
        }
        if(!target){
            tableStorage.emplace_back(arena);
            target = &tableStorage.back();
            target->interfaceName.assign(interfaceName.data(), interfaceName.size());
        }
        target->entries.emplace_back(arena);
        CompilerDispatchEntrySpec& e = target->entries.back();
        e.dispatchId = dispatchId;
        e.className.assign(className.data(), className.size());
        e.sourceFilePath.assign(sourceFilePath.data(), sourceFilePath.size());
    }

    void addProgrammaticGpuInstantiation(
        const MetaApi::MStringView targetName,
        const MetaApi::MVector<MetaApi::MString>& templateArgs,
        const MetaApi::MVector<MetaApi::MString>& extraModulePaths,
        const MetaApi::MStringView shaderCustomName
    ){
        instStorage.emplace_back(arena);
        CompilerProgrammaticInstSpec& spec = instStorage.back();
        spec.targetName.assign(targetName.data(), targetName.size());
        for(const MetaApi::MString& a : templateArgs)
            spec.templateArgs.emplace_back(a.data(), a.size(), arena);
        for(const MetaApi::MString& m : extraModulePaths)
            spec.extraModulePaths.emplace_back(m.data(), m.size(), arena);
        spec.shaderCustomName.assign(shaderCustomName.data(), shaderCustomName.size());
    }

    void attachToOptions(CompilerApi::Compiler::CompileOptions& options){
        finalTables.clear();
        finalTables.reserve(tableStorage.size());
        for(CompilerDispatchTableSpec& tbl : tableStorage){
            tbl.finalEntries.clear();
            tbl.finalEntries.reserve(tbl.entries.size());
            for(const CompilerDispatchEntrySpec& e : tbl.entries){
                tbl.finalEntries.push_back(CompilerApi::Compiler::InterfaceDispatchEntry{
                    e.dispatchId,
                    MetaApi::MStringView(e.className.data(), e.className.size()),
                    MetaApi::MStringView(e.sourceFilePath.data(), e.sourceFilePath.size())
                });
            }
            finalTables.push_back(CompilerApi::Compiler::InterfaceDispatchTable{
                MetaApi::MStringView(tbl.interfaceName.data(), tbl.interfaceName.size()),
                Span<const CompilerApi::Compiler::InterfaceDispatchEntry>(tbl.finalEntries.data(), tbl.finalEntries.size())
            });
        }
        finalInsts.clear();
        finalInsts.reserve(instStorage.size());
        for(const CompilerProgrammaticInstSpec& s : instStorage){
            finalInsts.push_back(CompilerApi::Compiler::ProgrammaticGpuInstantiation{
                MetaApi::MStringView(s.targetName.data(), s.targetName.size()),
                Span<const MetaApi::MString>(s.templateArgs.data(), s.templateArgs.size()),
                Span<const MetaApi::MString>(s.extraModulePaths.data(), s.extraModulePaths.size()),
                MetaApi::MStringView(s.shaderCustomName.data(), s.shaderCustomName.size())
            });
        }
        options.interfaceDispatchTables = Span<const CompilerApi::Compiler::InterfaceDispatchTable>(finalTables.data(), finalTables.size());
        options.programmaticGpuInstantiations = Span<const CompilerApi::Compiler::ProgrammaticGpuInstantiation>(finalInsts.data(), finalInsts.size());
    }
};
inline void SetExternOutput(CompilerApi::Compiler::CompileOptions& options, MetaApi::MString& output)noexcept{ options.outEmittedCppExterns = &output; }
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
    const MetaApi::MVector<MetaApi::MString>& cppIncludeDirs,
    const MetaApi::MVector<MetaApi::MString>& slangIncludeDirs,
    CompilerApi::Compiler::CompileOptions& options,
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
    MetaApi::ParserCursor cursor(arena, scratchArena, errors, exprText, nullptr);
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

inline void RunExtractShaderMetadataImpl(
    const Span<const MetaApi::MString> sources,
    const Span<const MetaApi::MString> relPaths,
    MetaApi::IIncludeResolver* const includeResolver,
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
    metaOpts.includeResolver = includeResolver;

    MetaApi::MVector<CompilerApi::ExtractedShaderEntry> allEntries(arena);
    for(usize i = 0u; i < sources.size(); ++i){
        MetaApi::MVector<CompilerApi::ExtractedShaderEntry> entries(arena);
        MetaApi::MVector<MetaApi::ParseError> errors(arena);
        if(!CompilerApi::ShaderMetadataExtractor::ExtractFromSource(
            arena,
            entries,
            errors,
            MetaApi::MStringView(sources[i].data(), sources[i].size()),
            MetaApi::MStringView(relPaths[i].data(), relPaths[i].size()),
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

inline void RunExtractShaderMetadata(
    const Span<const MetaApi::MString> sources,
    const Span<const MetaApi::MString> relPaths,
    MetaApi::MetaArena& arena,
    ShaderMetadataTestResult& out
){
    RunExtractShaderMetadataImpl(sources, relPaths, nullptr, arena, out);
}

inline void RunExtractShaderMetadataWithResolver(
    const Span<const MetaApi::MString> sources,
    const Span<const MetaApi::MString> relPaths,
    MetaApi::IIncludeResolver& resolver,
    MetaApi::MetaArena& arena,
    ShaderMetadataTestResult& out
){
    RunExtractShaderMetadataImpl(sources, relPaths, &resolver, arena, out);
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
        {},
        false,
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

inline void RunScanInterfaceDispatchUsages(
    const MetaApi::MStringView source,
    MetaApi::MetaArena& arena,
    MetaApi::MString& outJoined
){
    outJoined.clear();
    MetaApi::MVector<MetaApi::MString> names(arena);
    if(!CompilerApi::ShaderMetadataExtractor::ScanInterfaceDispatchUsages(source, arena, names))
        return;
    for(usize i = 0u; i < names.size(); ++i){
        if(i > 0u)
            outJoined.push_back('|');
        outJoined.append(names[i].data(), names[i].size());
    }
}

inline void RunExtractShaderMetadataShadows(
    const Span<const MetaApi::MString> sources,
    const Span<const MetaApi::MString> relPaths,
    MetaApi::MetaArena& arena,
    ShaderMetadataTestResult& out
){
    RunExtractShaderMetadataImpl(sources, relPaths, nullptr, arena, out);
    if(!out.ok)
        return;

    static constexpr Array<MetaApi::MStringView, 3u> s_ImplReserved = {{
        "NWB_CAUSTIC_PHOTON_TRANSPORT",
        "NWB_CSG_ENABLED",
        "NWB_MESH_SHADER_EMULATION_COMPUTE",
    }};
    CompilerApi::ShaderMetadataOptions metaOpts;
    metaOpts.reservedDefines = Span<const MetaApi::MStringView>(s_ImplReserved.data(), s_ImplReserved.size());
    metaOpts.meshComputeEmulationDefine = "NWB_MESH_SHADER_EMULATION_COMPUTE";

    out.summary.clear();
    const usize count = (sources.size() < relPaths.size()) ? sources.size() : relPaths.size();
    for(usize i = 0u; i < count; ++i){
        MetaApi::MVector<CompilerApi::ExtractedShaderEntry> entries(arena);
        MetaApi::MVector<MetaApi::ParseError> errors(arena);
        if(!CompilerApi::ShaderMetadataExtractor::ExtractFromSource(
            arena,
            entries,
            errors,
            MetaApi::MStringView(sources[i].data(), sources[i].size()),
            MetaApi::MStringView(relPaths[i].data(), relPaths[i].size()),
            metaOpts
        )){
            out.ok = false;
            return;
        }
        for(const CompilerApi::ExtractedShaderEntry& e : entries){
            out.summary.append(e.name.data(), e.name.size());
            out.summary.push_back('|');
            out.summary.append(e.stage.data(), e.stage.size());
            out.summary.push_back('|');
            out.summary.append(e.entryPoint.data(), e.entryPoint.size());
            out.summary.push_back('|');
            out.summary.append(e.meshComputeShadowEntryPoint.data(), e.meshComputeShadowEntryPoint.size());
            out.summary.push_back('\n');
        }
    }
}

struct LogicMetadataTestResult{
    MetaApi::MString className;
    MetaApi::MString summary;
    MetaApi::MString firstError;
    usize fieldCount = 0u;
    usize errorCount = 0u;
    b8 ok = false;


public:
    explicit LogicMetadataTestResult(MetaApi::MetaArena& arena)noexcept
        : className(arena)
        , summary(arena)
        , firstError(arena)
    {}
};

inline void RunExtractLogicMetadata(
    const MetaApi::MStringView source,
    const MetaApi::MStringView virtualPath,
    MetaApi::MetaArena& arena,
    LogicMetadataTestResult& out
){
    out.className.clear();
    out.summary.clear();
    out.firstError.clear();
    out.fieldCount = 0u;
    out.errorCount = 0u;
    out.ok = false;

    CompilerApi::ExtractedLogicClassMetadata meta(arena);
    MetaApi::MVector<MetaApi::ParseError> errors(arena);
    const b8 extracted = CompilerApi::LogicMetadataExtractor::ExtractFromSource(
        source,
        virtualPath,
        nullptr,
        arena,
        meta,
        errors
    );
    out.errorCount = errors.size();
    if(!errors.empty())
        out.firstError.assign(errors[0].message.data(), errors[0].message.size());
    if(!extracted)
        return;

    out.ok = true;
    out.className.assign(meta.className.data(), meta.className.size());
    out.fieldCount = meta.fields.size();
    for(usize fi = 0u; fi < meta.fields.size(); ++fi){
        if(fi > 0u)
            out.summary.push_back(';');
        const CompilerApi::LogicFieldMetadata& field = meta.fields[fi];
        out.summary.append(field.name.data(), field.name.size());
        out.summary.push_back(':');
        ::AppendUnsignedDecimal(out.summary, static_cast<u64>(field.kind));
        if(!field.auxTypeName.empty()){
            out.summary.push_back(':');
            out.summary.append(field.auxTypeName.data(), field.auxTypeName.size());
        }
        if(!field.enumEntries.empty()){
            out.summary.push_back('[');
            for(usize ei = 0u; ei < field.enumEntries.size(); ++ei){
                if(ei > 0u)
                    out.summary.push_back(',');
                out.summary.append(field.enumEntries[ei].name.data(), field.enumEntries[ei].name.size());
                out.summary.push_back('=');
                if(field.enumEntries[ei].value < 0){
                    out.summary.push_back('-');
                    ::AppendUnsignedDecimal(out.summary, static_cast<u64>(-field.enumEntries[ei].value));
                }
                else{
                    ::AppendUnsignedDecimal(out.summary, static_cast<u64>(field.enumEntries[ei].value));
                }
            }
            out.summary.push_back(']');
        }
    }
}

struct SubsystemMetadataTestResult{
    MetaApi::MString className;
    MetaApi::MString parentTypeNamesSummary;
    MetaApi::MString summary;
    MetaApi::MString firstError;
    usize fieldCount = 0u;
    usize parentCount = 0u;
    usize errorCount = 0u;
    b8 ok = false;


public:
    explicit SubsystemMetadataTestResult(MetaApi::MetaArena& arena)noexcept
        : className(arena)
        , parentTypeNamesSummary(arena)
        , summary(arena)
        , firstError(arena)
    {}
};

inline void RunExtractSubsystemMetadata(
    const MetaApi::MStringView source,
    const MetaApi::MStringView virtualPath,
    MetaApi::MetaArena& arena,
    SubsystemMetadataTestResult& out
){
    out.className.clear();
    out.parentTypeNamesSummary.clear();
    out.summary.clear();
    out.firstError.clear();
    out.fieldCount = 0u;
    out.parentCount = 0u;
    out.errorCount = 0u;
    out.ok = false;

    CompilerApi::ExtractedSubsystemClassMetadata meta(arena);
    MetaApi::MVector<MetaApi::ParseError> errors(arena);
    const b8 extracted = CompilerApi::SubsystemMetadataExtractor::ExtractFromSource(
        source,
        virtualPath,
        nullptr,
        arena,
        meta,
        errors
    );
    out.errorCount = errors.size();
    if(!errors.empty())
        out.firstError.assign(errors[0].message.data(), errors[0].message.size());
    if(!extracted)
        return;

    out.ok = true;
    out.className.assign(meta.className.data(), meta.className.size());
    out.parentCount = meta.parentSubsystemTypeNames.size();
    for(usize pi = 0u; pi < meta.parentSubsystemTypeNames.size(); ++pi){
        if(pi > 0u)
            out.parentTypeNamesSummary.push_back(';');
        out.parentTypeNamesSummary.append(meta.parentSubsystemTypeNames[pi].data(), meta.parentSubsystemTypeNames[pi].size());
    }
    out.fieldCount = meta.fields.size();
    for(usize fi = 0u; fi < meta.fields.size(); ++fi){
        if(fi > 0u)
            out.summary.push_back(';');
        const CompilerApi::SubsystemFieldMetadata& field = meta.fields[fi];
        out.summary.append(field.name.data(), field.name.size());
        out.summary.push_back(':');
        ::AppendUnsignedDecimal(out.summary, static_cast<u64>(field.kind));
        if(!field.auxTypeName.empty()){
            out.summary.push_back(':');
            out.summary.append(field.auxTypeName.data(), field.auxTypeName.size());
        }
        if(!field.defaultAssetRef.empty()){
            out.summary.push_back('=');
            out.summary.append(field.defaultAssetRef.data(), field.defaultAssetRef.size());
        }
        if(!field.defaultAssetRefList.empty()){
            out.summary.append("={");
            for(usize li = 0u; li < field.defaultAssetRefList.size(); ++li){
                if(li > 0u)
                    out.summary.push_back(',');
                out.summary.append(field.defaultAssetRefList[li].data(), field.defaultAssetRefList[li].size());
            }
            out.summary.push_back('}');
        }
        if(!field.enumEntries.empty()){
            out.summary.push_back('[');
            for(usize ei = 0u; ei < field.enumEntries.size(); ++ei){
                if(ei > 0u)
                    out.summary.push_back(',');
                out.summary.append(field.enumEntries[ei].name.data(), field.enumEntries[ei].name.size());
                out.summary.push_back('=');
                if(field.enumEntries[ei].value < 0){
                    out.summary.push_back('-');
                    ::AppendUnsignedDecimal(out.summary, static_cast<u64>(-field.enumEntries[ei].value));
                }
                else{
                    ::AppendUnsignedDecimal(out.summary, static_cast<u64>(field.enumEntries[ei].value));
                }
            }
            out.summary.push_back(']');
        }
    }
}

struct ClassMetadataTestResult{
    MetaApi::MString summary;
    MetaApi::MString firstError;
    usize classCount = 0u;
    usize errorCount = 0u;
    b8 ok = false;


public:
    explicit ClassMetadataTestResult(MetaApi::MetaArena& arena)noexcept
        : summary(arena)
        , firstError(arena)
    {}
};

inline void RunExtractClassMetadata(
    const MetaApi::MStringView source,
    MetaApi::MetaArena& arena,
    ClassMetadataTestResult& out
){
    out.summary.clear();
    out.firstError.clear();
    out.classCount = 0u;
    out.errorCount = 0u;
    out.ok = false;

    MetaApi::MVector<CompilerApi::ExtractedClassMetadata> classes(arena);
    MetaApi::MVector<MetaApi::ParseError> errors(arena);
    const b8 extracted = CompilerApi::ClassMetadataExtractor::ExtractFromSource(source, arena, classes, errors);
    out.errorCount = errors.size();
    if(!errors.empty())
        out.firstError.assign(errors[0].message.data(), errors[0].message.size());
    if(!extracted)
        return;

    out.ok = true;
    out.classCount = classes.size();
    for(usize ci = 0u; ci < classes.size(); ++ci){
        if(ci > 0u)
            out.summary.push_back('|');
        const CompilerApi::ExtractedClassMetadata& cls = classes[ci];
        out.summary.append(cls.name.data(), cls.name.size());
        out.summary.push_back(':');
        for(usize ii = 0u; ii < cls.implementedInterfaces.size(); ++ii){
            if(ii > 0u)
                out.summary.push_back(',');
            out.summary.append(cls.implementedInterfaces[ii].data(), cls.implementedInterfaces[ii].size());
        }
        out.summary.push_back('[');
        for(usize ai = 0u; ai < cls.customAttributes.size(); ++ai){
            if(ai > 0u)
                out.summary.push_back(';');
            const CompilerApi::ExtractedCustomAttribute& attr = cls.customAttributes[ai];
            out.summary.append(attr.name.data(), attr.name.size());
            out.summary.push_back('(');
            for(usize gi = 0u; gi < attr.arguments.size(); ++gi){
                if(gi > 0u)
                    out.summary.push_back(',');
                const CompilerApi::ExtractedCustomAttributeArg& arg = attr.arguments[gi];
                out.summary.append(arg.name.data(), arg.name.size());
                out.summary.push_back('=');
                out.summary.append(arg.value.data(), arg.value.size());
            }
            out.summary.push_back(')');
        }
        out.summary.push_back(']');
    }
}

};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


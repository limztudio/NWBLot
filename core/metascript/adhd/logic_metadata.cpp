// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "logic_metadata.h"

#include "bridge_utils.h"
#include "compiler.h"
#include "logic_field_utils.h"
#include "sema/const_eval.h"

#include <global/filesystem/operations_file_io.h>
#include <global/filesystem/path_identity.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_logic_metadata{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class TrackingLogicIncludeResolver final : public IIncludeResolver{
public:
    TrackingLogicIncludeResolver(
        const MStringView rootDirGeneric,
        const Span<const ::Path<MetaArena>> includeDirectories,
        MetaArena& arena,
        const MStringView rootSource,
        MVector<MString>& outIncludedPaths
    )
        : m_inner(rootDirGeneric, Span<const MStringView>{}, arena, rootSource)
        , m_includeDirs(arena)
        , m_rootDir(rootDirGeneric.data(), rootDirGeneric.size(), arena)
        , m_outIncludedPaths(outIncludedPaths)
    {
        m_includeDirs.reserve(includeDirectories.size());
        for(const ::Path<MetaArena>& dir : includeDirectories){
            if(dir.empty())
                continue;
            const auto resolved = ResolveComparisonPath(dir);
            m_includeDirs.push_back(resolved ? PathToGenericString<MChar>(arena, *resolved) : PathToGenericString<MChar>(arena, dir));
        }
    }

    [[nodiscard]] virtual b8 resolveInclude(const MStringView includePath, const b8 isAngleBracket, MetaArena& arena, MString& outResolvedKey, MString& outContent)override{
        if(!isAngleBracket){
            ::Path<MetaArena> candidate(arena, m_rootDir);
            candidate /= includePath;
            const auto regular = IsRegularFile(candidate);
            if(regular && *regular && ReadTextFile(candidate, outContent)){
                const auto resolved = ResolveComparisonPath(candidate);
                outResolvedKey = resolved ? PathToGenericString<MChar>(arena, *resolved) : PathToGenericString<MChar>(arena, candidate);
                recordUnique(outResolvedKey);
                return true;
            }
        }
        for(const MString& dir : m_includeDirs){
            ::Path<MetaArena> candidate(arena, dir);
            candidate /= includePath;
            const auto regular = IsRegularFile(candidate);
            if(regular && *regular && ReadTextFile(candidate, outContent)){
                const auto resolved = ResolveComparisonPath(candidate);
                outResolvedKey = resolved ? PathToGenericString<MChar>(arena, *resolved) : PathToGenericString<MChar>(arena, candidate);
                recordUnique(outResolvedKey);
                return true;
            }
        }
        return m_inner.resolveInclude(includePath, isAngleBracket, arena, outResolvedKey, outContent);
    }

    [[nodiscard]] virtual b8 shouldSkipMissingInclude(const MStringView includePath, const b8 isAngleBracket)noexcept override{
        return m_inner.shouldSkipMissingInclude(includePath, isAngleBracket);
    }

    virtual void popIncludeScope()noexcept override{
        m_inner.popIncludeScope();
    }

    [[nodiscard]] virtual MStringView resolveIncludeNamespace(const MStringView includePath)const noexcept override{
        return m_inner.resolveIncludeNamespace(includePath);
    }

    [[nodiscard]] virtual MString resolveCanonicalIncludePath(const MStringView includePath, MetaArena& arena)const override{
        return m_inner.resolveCanonicalIncludePath(includePath, arena);
    }

    [[nodiscard]] virtual MString resolveSiblingCppHeader(const MStringView sourcePath, MetaArena& arena, MString& outDiskPath)const override{
        return m_inner.resolveSiblingCppHeader(sourcePath, arena, outDiskPath);
    }


private:
    void recordUnique(const MString& resolvedPath){
        for(const MString& existing : m_outIncludedPaths){
            if(existing == resolvedPath)
                return;
        }
        m_outIncludedPaths.emplace_back(resolvedPath.data(), resolvedPath.size(), m_outIncludedPaths.get_allocator().arena());
    }


private:
    AdhdBridgeIncludeResolver m_inner;
    MVector<MString> m_includeDirs;
    MString m_rootDir;
    MVector<MString>& m_outIncludedPaths;
};

void PushError(MetaArena& arena, MVector<ParseError>& outErrors, const SourceSpan span, const MStringView msg){
    outErrors.push_back(ParseError{
        span.line == 0u ? 1u : span.line,
        span.column == 0u ? 1u : span.column,
        MString(msg.data(), msg.size(), arena),
    });
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 LogicMetadataExtractor::ExtractFromFile(
    const ::Path<MetaArena>& filePath,
    const Span<const ::Path<MetaArena>> includeDirectories,
    MetaArena& arena,
    ExtractedLogicClassMetadata& outMetadata,
    MVector<MString>& outIncludedPaths,
    MVector<ParseError>& outErrors
){
    outMetadata.className.clear();
    outMetadata.fields.clear();
    outIncludedPaths.clear();
    outErrors.clear();

    const auto regular = IsRegularFile(filePath);
    if(!regular || !*regular){
        __hidden_adhd_logic_metadata::PushError(arena, outErrors, {}, "logic script file does not exist");
        return false;
    }

    MString sourceText(arena);
    if(!ReadTextFile(filePath, sourceText)){
        __hidden_adhd_logic_metadata::PushError(arena, outErrors, {}, "failed to read logic script file");
        return false;
    }

    const auto resolvedFile = ResolveComparisonPath(filePath);
    const ::Path<MetaArena>& effectivePath = resolvedFile ? *resolvedFile : filePath;
    const MString genericFilePath = PathToGenericString<MChar>(arena, effectivePath);
    const MString parentDir = PathToGenericString<MChar>(arena, effectivePath.parentPath());

    __hidden_adhd_logic_metadata::TrackingLogicIncludeResolver resolver(
        MStringView(parentDir.data(), parentDir.size()),
        includeDirectories,
        arena,
        MStringView(genericFilePath.data(), genericFilePath.size()),
        outIncludedPaths
    );

    return ExtractFromSource(
        MStringView(sourceText.data(), sourceText.size()),
        MStringView(genericFilePath.data(), genericFilePath.size()),
        &resolver,
        arena,
        outMetadata,
        outErrors
    );
}

b8 LogicMetadataExtractor::ExtractFromSource(
    const MStringView source,
    const MStringView virtualFilePath,
    IIncludeResolver* const includeResolver,
    MetaArena& arena,
    ExtractedLogicClassMetadata& outMetadata,
    MVector<ParseError>& outErrors
){
    outMetadata.className.clear();
    outMetadata.fields.clear();
    outErrors.clear();

    Compiler::CompileOptions options;
    options.source = source;
    options.virtualFilePath = virtualFilePath;
    options.includeResolver = includeResolver;
    options.enableAutoProjectCppIncludes = false;
    options.emitCpp = false;
    options.emitSlang = false;

    CompileResult result(arena);
    if(!Compiler::Compile(options, arena, result)){
        outErrors.reserve(result.errors.size());
        for(const ParseError& err : result.errors)
            outErrors.push_back(err);
        if(outErrors.empty())
            __hidden_adhd_logic_metadata::PushError(arena, outErrors, {}, "failed to compile logic script metadata");
        return false;
    }

    const ClassDecl* logicClass = nullptr;
    for(const ClassDecl* cls : result.unit.classes){
        if(!cls || cls->isImported || cls->isExtern || !cls->isLogic)
            continue;
        if(logicClass){
            __hidden_adhd_logic_metadata::PushError(arena, outErrors, cls->span, "at most one '[logic]' class is allowed per .adhd file");
            return false;
        }
        logicClass = cls;
    }

    if(!logicClass){
        __hidden_adhd_logic_metadata::PushError(arena, outErrors, {}, "logic script must declare exactly one '[logic]' class");
        return false;
    }

    outMetadata.className.assign(logicClass->name.data(), logicClass->name.size());
    for(const FieldDecl* field : logicClass->orderedFields){
        if(!field || field->isStatic || !IsFieldReflected(*field) || !field->type)
            continue;
        ClassifiedLogicFieldType info;
        if(!ClassifyLogicReflectedFieldType(*field->type, result.symbols, info)){
            __hidden_adhd_logic_metadata::PushError(arena, outErrors, field->span, "unsupported reflected field type on '[logic]' class");
            return false;
        }

        LogicFieldMetadata& outField = outMetadata.fields.emplace_back(arena);
        outField.name.assign(field->name.data(), field->name.size());
        outField.kind = info.kind;
        outField.auxTypeName.assign(info.auxTypeName.data(), info.auxTypeName.size());
        if(info.kind == LogicMetadataFieldKind::EnumValue && info.enumDecl){
            i64 nextValue = 0;
            for(const EnumEntry& entry : info.enumDecl->entries){
                if(entry.valueExpr){
                    i64 evaluated = 0;
                    if(!TryEvaluateExprConstant(entry.valueExpr, result.symbols, 0u, info.enumDecl, evaluated)){
                        __hidden_adhd_logic_metadata::PushError(arena, outErrors, entry.span, "failed to evaluate enum entry value on '[logic]' field");
                        return false;
                    }
                    nextValue = evaluated;
                }
                if(IsEnumEntryReflected(entry)){
                    LogicEnumEntryMetadata& outEntry = outField.enumEntries.emplace_back(arena);
                    outEntry.name.assign(entry.name.data(), entry.name.size());
                    outEntry.value = nextValue;
                }
                ++nextValue;
            }
        }
    }

    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

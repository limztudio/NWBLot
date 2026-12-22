// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "bridge_utils.h"
#include "compiler.h"
#include "logic_metadata.h"
#include "sema/const_eval.h"

#include <global/filesystem/operations_file_io.h>
#include <global/filesystem/path_identity.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class TrackingScriptIncludeResolver final : public IIncludeResolver{
public:
    TrackingScriptIncludeResolver(
        const MStringView rootDirGeneric,
        const Span<const ::Path<MetaArena>> includeDirectories,
        MetaArena& arena,
        const MStringView rootSource,
        MVector<MString>& outIncludedPaths
    )
        : m_inner(rootDirGeneric, includeDirectories, arena, rootSource)
        , m_outIncludedPaths(outIncludedPaths)
    {}

    [[nodiscard]] virtual b8 resolveInclude(const MStringView includePath, const b8 isAngleBracket, MetaArena& arena, MString& outResolvedKey, MString& outContent)override{
        if(!m_inner.resolveInclude(includePath, isAngleBracket, arena, outResolvedKey, outContent))
            return false;
        recordUnique(outResolvedKey);
        return true;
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
    MVector<MString>& m_outIncludedPaths;
};

template<typename ExtractFromSourceFn>
[[nodiscard]] inline b8 CompileScriptFileForMetadata(
    const ::Path<MetaArena>& filePath,
    const Span<const ::Path<MetaArena>> includeDirectories,
    MetaArena& arena,
    const MStringView missingFileError,
    const MStringView readFileError,
    MVector<MString>& outIncludedPaths,
    MVector<ParseError>& outErrors,
    ExtractFromSourceFn&& extractFromSource
){
    const auto regular = IsRegularFile(filePath);
    if(!regular || !*regular){
        ReportAdhdDiagnosticClamped(arena, outErrors, {}, missingFileError);
        return false;
    }

    MString sourceText(arena);
    if(!ReadTextFile(filePath, sourceText)){
        ReportAdhdDiagnosticClamped(arena, outErrors, {}, readFileError);
        return false;
    }

    const auto resolvedFile = ResolveComparisonPath(filePath);
    const ::Path<MetaArena>& effectivePath = resolvedFile ? *resolvedFile : filePath;
    const MString genericFilePath = PathToGenericString<MChar>(arena, effectivePath);
    const MString parentDir = PathToGenericString<MChar>(arena, effectivePath.parentPath());

    TrackingScriptIncludeResolver resolver(
        MStringView(parentDir.data(), parentDir.size()),
        includeDirectories,
        arena,
        MStringView(genericFilePath.data(), genericFilePath.size()),
        outIncludedPaths
    );

    return extractFromSource(
        MStringView(sourceText.data(), sourceText.size()),
        MStringView(genericFilePath.data(), genericFilePath.size()),
        &resolver
    );
}

template<typename ClassPredicateFn>
[[nodiscard]] inline b8 CompileScriptSourceForMetadata(
    const MStringView source,
    const MStringView virtualFilePath,
    IIncludeResolver* const includeResolver,
    MetaArena& arena,
    const MStringView compileFailureError,
    const MStringView duplicateRoleError,
    const MStringView missingRoleError,
    CompileResult& outResult,
    const ClassDecl*& outRoleClass,
    MVector<ParseError>& outErrors,
    ClassPredicateFn&& matchesRole
){
    outRoleClass = nullptr;

    Compiler::CompileOptions options;
    options.source = source;
    options.virtualFilePath = virtualFilePath;
    options.includeResolver = includeResolver;
    options.enableAutoProjectCppIncludes = false;
    options.emitCpp = false;
    options.emitSlang = false;

    if(!Compiler::Compile(options, arena, outResult)){
        outErrors.reserve(outResult.errors.size());
        for(const ParseError& err : outResult.errors)
            outErrors.push_back(err);
        if(outErrors.empty())
            ReportAdhdDiagnosticClamped(arena, outErrors, {}, compileFailureError);
        return false;
    }

    for(const ClassDecl* cls : outResult.unit.classes){
        if(!cls || cls->isImported || cls->isExtern || !matchesRole(*cls))
            continue;
        if(outRoleClass){
            ReportAdhdDiagnosticClamped(arena, outErrors, cls->span, duplicateRoleError);
            return false;
        }
        outRoleClass = cls;
    }

    if(!outRoleClass){
        ReportAdhdDiagnosticClamped(arena, outErrors, {}, missingRoleError);
        return false;
    }

    return true;
}

[[nodiscard]] inline b8 ExtractReflectedEnumEntries(
    const EnumDecl& enumDecl,
    const SymbolTable& symbols,
    MetaArena& arena,
    const MStringView evalError,
    MVector<LogicEnumEntryMetadata>& outEntries,
    MVector<ParseError>& outErrors
){
    i64 nextValue = 0;
    for(const EnumEntry& entry : enumDecl.entries){
        if(entry.valueExpr){
            i64 evaluated = 0;
            if(!TryEvaluateExprConstant(entry.valueExpr, symbols, 0u, &enumDecl, evaluated)){
                ReportAdhdDiagnosticClamped(arena, outErrors, entry.span, evalError);
                return false;
            }
            nextValue = evaluated;
        }
        if(IsEnumEntryReflected(entry)){
            LogicEnumEntryMetadata& outEntry = outEntries.emplace_back(arena);
            outEntry.name.assign(entry.name.data(), entry.name.size());
            outEntry.value = nextValue;
        }
        ++nextValue;
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

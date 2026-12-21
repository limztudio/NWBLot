// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "bridge_utils.h"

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

inline void PushScriptMetadataError(MetaArena& arena, MVector<ParseError>& outErrors, const SourceSpan span, const MStringView msg){
    outErrors.push_back(ParseError{
        span.line == 0u ? 1u : span.line,
        span.column == 0u ? 1u : span.column,
        MString(msg.data(), msg.size(), arena),
    });
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

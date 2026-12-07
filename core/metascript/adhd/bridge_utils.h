// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "cache_utils.h"
#include "ast/ast_common.h"

#include <core/metascript/arena_names.h>
#include <core/metascript/preprocessor.h>
#include <core/metascript/preprocessor_semantics.h>

#include <global/filesystem/operations.h>
#include <global/filesystem/operations_file_io.h>
#include <global/filesystem/path_identity.h>
#include <global/numeric_text.h>
#include <global/sync.h>
#include <global/text_trim_parse.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AdhdBridgeDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr usize s_MaxCachedSourceEntries = 4096u;

struct CachedBridgeSourceEntry{
    MString content;
    u64 fileSize = 0u;
    u64 mtimeLow = 0u;
    u64 mtimeHigh = 0u;

    explicit CachedBridgeSourceEntry(MetaArena& arena)noexcept
        : content(arena)
    {}
};

struct BridgeSourceCacheState final : NoCopy{
    Futex lock;
    MetaArena arena;
    MStringMap<CachedBridgeSourceEntry> entries;

    BridgeSourceCacheState()noexcept
        : arena(Core::Metascript::MetascriptArenaScope::s_ParserScratch)
        , entries(arena)
    {}
};

[[nodiscard]] inline BridgeSourceCacheState& QueryBridgeSourceCacheState()noexcept{
    static BridgeSourceCacheState s_State;
    return s_State;
}

[[nodiscard]] inline b8 ReadCachedBridgeSourceText(
    const ::Path<MetaArena>& resolvedPath,
    const MStringView cacheKey,
    MString& outContent,
    ErrorCode& outError
){
    u64 fileSize = 0u;
    u64 mtimeLow = 0u;
    u64 mtimeHigh = 0u;
    const b8 stamped = CacheDetail::QueryDiskFileStamp(resolvedPath, fileSize, mtimeLow, mtimeHigh);
    if(stamped && !cacheKey.empty()){
        BridgeSourceCacheState& state = QueryBridgeSourceCacheState();
        FutexGuard guard(state.lock);
        const auto found = state.entries.find(cacheKey);
        if(
            found != state.entries.end()
            && found->second.fileSize == fileSize
            && found->second.mtimeLow == mtimeLow
            && found->second.mtimeHigh == mtimeHigh
        ){
            outContent.assign(found->second.content.data(), found->second.content.size());
            return true;
        }
    }

    const auto read = ReadTextFile(resolvedPath, outContent);
    if(!read){
        outError = read.error();
        return false;
    }
    ::StripUtf8Bom(outContent);

    if(stamped && !cacheKey.empty()){
        BridgeSourceCacheState& state = QueryBridgeSourceCacheState();
        FutexGuard guard(state.lock);
        if(state.entries.size() >= s_MaxCachedSourceEntries)
            state.entries.clear();
        const auto emplaceResult = state.entries.emplace(MString(cacheKey.data(), cacheKey.size(), state.arena), CachedBridgeSourceEntry(state.arena));
        CachedBridgeSourceEntry& entry = emplaceResult.first.value();
        entry.fileSize = fileSize;
        entry.mtimeLow = mtimeLow;
        entry.mtimeHigh = mtimeHigh;
        entry.content.assign(outContent.data(), outContent.size());
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline constexpr b8 HasAdhdShaderFragmentExtension(const MStringView path)noexcept{
    constexpr MStringView s_SurfaceExt = ".surface";
    constexpr MStringView s_BxdfExt = ".bxdf";
    return (path.size() > s_SurfaceExt.size() && path.ends_with(s_SurfaceExt))
        || (path.size() > s_BxdfExt.size() && path.ends_with(s_BxdfExt));
}

class AdhdBridgeIncludeResolver final : public Core::Metascript::IIncludeResolver{
public:
    using MetaPath = ::Path<MetaArena>;

public:
    AdhdBridgeIncludeResolver(
        const b8 allowShaderFragments,
        const MStringView rootDirGeneric,
        const Span<const ::Path<::ArenaBase>> includeDirectories,
        MetaArena& arena
    )
        : m_allowShaderFragments(allowShaderFragments)
        , m_parentDirStack(arena)
        , m_includeDirs(arena)
    {
        m_parentDirStack.emplace_back(rootDirGeneric.data(), rootDirGeneric.size(), arena);
        m_includeDirs.reserve(includeDirectories.size());
        for(const ::Path<::ArenaBase>& dir : includeDirectories){
            if(dir.empty())
                continue;
            const auto resolved = ResolveComparisonPath(MetaPath(arena, dir));
            if(resolved){
                const MString dirText = PathToGenericString<MChar>(arena, *resolved);
                if(!dirText.empty())
                    m_includeDirs.push_back(Move(dirText));
            }
            else{
                const MString dirText = PathToGenericString<MChar>(arena, MetaPath(arena, dir));
                if(!dirText.empty())
                    m_includeDirs.push_back(Move(dirText));
            }
        }
    }

    [[nodiscard]] virtual b8 resolveInclude(
        const MStringView includePath,
        const b8 isAngleBracket,
        MetaArena& arena,
        MString& outResolvedKey,
        MString& outContent
    )override{
        if(!HasAdhdExtension(includePath) && (!m_allowShaderFragments || !HasAdhdShaderFragmentExtension(includePath)))
            return false;

        b8 isAbsoluteOrDrive = false;
        if(!includePath.empty() && (includePath[0] == '/' || includePath[0] == '\\'))
            isAbsoluteOrDrive = true;
#if defined(FOUNDATION_PLATFORM_WINDOWS)
        else if(includePath.size() >= 2u && includePath[1u] == ':')
            isAbsoluteOrDrive = true;
#endif

        const auto tryCandidate = [&](const MetaPath& candidatePath) -> b8{
            const auto resolved = ResolveComparisonPath(candidatePath);
            if(!resolved)
                return false;
            const auto isDir = IsDirectory(*resolved);
            if(!isDir || *isDir)
                return false;

            const MString resolvedGeneric = PathToGenericString<MChar>(arena, *resolved);
            MString localContent(arena);
            ErrorCode readError{};
            if(!AdhdBridgeDetail::ReadCachedBridgeSourceText(*resolved, MStringView(resolvedGeneric.data(), resolvedGeneric.size()), localContent, readError))
                return false;

            const MString parentGeneric = PathToGenericString<MChar>(arena, resolved->parentPath());
            outResolvedKey.assign(resolvedGeneric.data(), resolvedGeneric.size());
            outContent.assign(localContent.data(), localContent.size());
            m_parentDirStack.push_back(Move(parentGeneric));
            return true;
        };

        const MetaPath includeRel(arena, includePath);
        if(isAbsoluteOrDrive)
            return tryCandidate(includeRel);

        if(!isAngleBracket){
            for(usize i = m_parentDirStack.size(); i > 0u; --i){
                const MString& baseDir = m_parentDirStack[i - 1u];
                const MetaPath candidate = MetaPath(arena, baseDir) / includeRel;
                if(tryCandidate(candidate))
                    return true;
            }
        }

        for(const MString& dirText : m_includeDirs){
            const MetaPath candidate = MetaPath(arena, dirText) / includeRel;
            if(tryCandidate(candidate))
                return true;
        }

        return false;
    }

    virtual void popIncludeScope()noexcept override{
        if(m_parentDirStack.size() > 1u)
            m_parentDirStack.pop_back();
    }

    [[nodiscard]] virtual MStringView resolveIncludeNamespace(MStringView)const noexcept override{
        return {};
    }

    [[nodiscard]] Span<const MString> includeDirs()const noexcept{
        return Span<const MString>(m_includeDirs.data(), m_includeDirs.size());
    }


private:
    b8 m_allowShaderFragments = false;
    MVector<MString> m_parentDirStack;
    MVector<MString> m_includeDirs;
};

inline void FormatAdhdBridgeErrors(
    const AStringView sourcePathText,
    const Span<const Core::Metascript::ParseError> errors,
    const AStringView emptyFallbackMessage,
    AString<::ArenaBase>& outErrorMessage
){
    outErrorMessage.clear();
    if(errors.empty()){
        outErrorMessage.assign(emptyFallbackMessage);
        return;
    }
    for(usize i = 0u; i < errors.size(); ++i){
        const Core::Metascript::ParseError& err = errors[i];
        if(i > 0u)
            outErrorMessage.push_back('\n');
        outErrorMessage.append(sourcePathText);
        outErrorMessage.push_back(':');
        AppendUnsignedDecimal(outErrorMessage, err.line);
        outErrorMessage.push_back(':');
        AppendUnsignedDecimal(outErrorMessage, err.column);
        outErrorMessage.append(": error: ");
        outErrorMessage.append(err.message.data(), err.message.size());
    }
}

template<typename SourceInputT>
[[nodiscard]] inline b8 ReadAdhdBridgeSourceFile(
    const SourceInputT& sourceInput,
    const b8 requireRegularFile,
    const AStringView sourceKindLabel,
    MetaArena& metaArena,
    ::Path<MetaArena>& outEffectivePath,
    MString& outSourceGeneric,
    MString& outSourceText,
    AString<::ArenaBase>& outErrorMessage
){
    using MetaPath = ::Path<MetaArena>;

    const MetaPath localSourcePath(metaArena, sourceInput);
    const auto resolvedSource = ResolveComparisonPath(localSourcePath);
    outEffectivePath = resolvedSource ? *resolvedSource : localSourcePath;
    outSourceGeneric = PathToGenericString<MChar>(metaArena, outEffectivePath);

    if(requireRegularFile){
        const auto regular = IsRegularFile(outEffectivePath);
        if(!regular){
            const auto errMsg = ErrorCodeMessage(metaArena, regular.error());
            outErrorMessage.assign("failed to inspect ");
            outErrorMessage.append(sourceKindLabel);
            outErrorMessage.append(" '");
            outErrorMessage.append(outSourceGeneric.data(), outSourceGeneric.size());
            outErrorMessage.append("': ");
            outErrorMessage.append(errMsg.data(), errMsg.size());
            return false;
        }
        if(!*regular){
            outErrorMessage.assign(sourceKindLabel);
            outErrorMessage.append(" is not a regular file: '");
            outErrorMessage.append(outSourceGeneric.data(), outSourceGeneric.size());
            outErrorMessage.push_back('\'');
            return false;
        }
    }

    ErrorCode readError{};
    if(!AdhdBridgeDetail::ReadCachedBridgeSourceText(outEffectivePath, MStringView(outSourceGeneric.data(), outSourceGeneric.size()), outSourceText, readError)){
        const auto errMsg = ErrorCodeMessage(metaArena, readError);
        outErrorMessage.assign("failed to read ");
        outErrorMessage.append(sourceKindLabel);
        outErrorMessage.append(" '");
        outErrorMessage.append(outSourceGeneric.data(), outSourceGeneric.size());
        outErrorMessage.append("': ");
        outErrorMessage.append(errMsg.data(), errMsg.size());
        return false;
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "ast/ast_common.h"

#include <core/metascript/preprocessor.h>
#include <core/metascript/preprocessor_semantics.h>

#include <global/filesystem/operations.h>
#include <global/filesystem/operations_file_io.h>
#include <global/filesystem/path_identity.h>
#include <global/numeric_text.h>
#include <global/text_trim_parse.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AdhdBridgeIncludeResolver final : public Core::Metascript::IIncludeResolver{
public:
    using MetaPath = ::Path<MetaArena>;

public:
    AdhdBridgeIncludeResolver(
        const MStringView rootDirGeneric,
        const Span<const MStringView> includeDirsGeneric,
        MetaArena& arena
    )
        : m_arena(arena)
        , m_sourceTexts(arena)
        , m_parentDirStack(arena)
        , m_includeDirs(arena)
    {
        initIncludeDirs(rootDirGeneric, includeDirsGeneric, arena);
    }

    AdhdBridgeIncludeResolver(
        const MStringView rootDirGeneric,
        const Span<const ::Path<::ArenaBase>> includeDirectories,
        MetaArena& arena
    )
        : m_arena(arena)
        , m_sourceTexts(arena)
        , m_parentDirStack(arena)
        , m_includeDirs(arena)
    {
        initIncludeDirs(rootDirGeneric, includeDirectories, arena);
    }

private:
    template<typename DirT>
    void initIncludeDirs(const MStringView rootDirGeneric, const Span<const DirT> dirs, MetaArena& arena){
        m_parentDirStack.emplace_back(rootDirGeneric.data(), rootDirGeneric.size(), arena);
        m_includeDirs.reserve(dirs.size());
        for(const DirT& dir : dirs){
            if(dir.empty())
                continue;
            const auto resolved = ResolveComparisonPath(MetaPath(arena, dir));
            const MString dirText = resolved
                ? PathToGenericString<MChar>(arena, *resolved)
                : PathToGenericString<MChar>(arena, MetaPath(arena, dir));
            if(!dirText.empty())
                m_includeDirs.push_back(Move(dirText));
        }
    }

public:

    [[nodiscard]] virtual b8 resolveInclude(
        const MStringView includePath,
        const b8 isAngleBracket,
        MetaArena& arena,
        MString& outResolvedKey,
        MString& outContent
    )override{
        if(!HasAdhdExtension(includePath))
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
            const MStringView key(resolvedGeneric.data(), resolvedGeneric.size());
            const auto found = m_sourceTexts.find(key);
            if(found != m_sourceTexts.end())
                outContent.assign(found->second.data(), found->second.size());
            else{
                if(!ReadTextFile(*resolved, outContent))
                    return false;
                ::StripUtf8Bom(outContent);
                m_sourceTexts.emplace(MString(key.data(), key.size(), m_arena), MString(outContent.data(), outContent.size(), m_arena));
            }

            const MString parentGeneric = PathToGenericString<MChar>(arena, resolved->parentPath());
            outResolvedKey.assign(resolvedGeneric.data(), resolvedGeneric.size());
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
    MetaArena& m_arena;
    MStringMap<MString> m_sourceTexts;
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

    const auto read = ReadTextFile(outEffectivePath, outSourceText);
    if(!read){
        const auto errMsg = ErrorCodeMessage(metaArena, read.error());
        outErrorMessage.assign("failed to read ");
        outErrorMessage.append(sourceKindLabel);
        outErrorMessage.append(" '");
        outErrorMessage.append(outSourceGeneric.data(), outSourceGeneric.size());
        outErrorMessage.append("': ");
        outErrorMessage.append(errMsg.data(), errMsg.size());
        return false;
    }
    ::StripUtf8Bom(outSourceText);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

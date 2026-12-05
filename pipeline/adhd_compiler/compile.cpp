// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "compile.h"
#include "output_transaction.h"

#include <core/common/log.h>
#include <core/metascript/adhd/sema/type_utils.h>
#include <core/metascript/adhd/shader_metadata.h>

#include <global/algorithm.h>
#include <global/atomic.h>
#include <global/filesystem.h>
#include <global/filesystem/path_identity.h>
#include <global/hash_utils.h>
#include <global/sync.h>
#include <global/text_utils.h>
#include <global/thread.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_COMPILER_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_compile{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static b8 IsCookTimeGeneratedIncludePath(const Core::Metascript::MStringView includePath)noexcept{
    constexpr Core::Metascript::MStringView s_Needle = "/generated/";
    if(includePath.size() >= s_Needle.size() - 1u){
        bool startsGen = true;
        for(usize i = 0u; i < 9u; ++i){
            if(includePath[i] != s_Needle[i + 1u]){
                startsGen = false;
                break;
            }
        }
        if(startsGen && (includePath[9u] == '/' || includePath[9u] == '\\'))
            return true;
    }
    if(includePath.size() >= s_Needle.size()){
        for(usize i = 0u; i + s_Needle.size() <= includePath.size(); ++i){
            const char first = includePath[i];
            const char last = includePath[i + s_Needle.size() - 1u];
            if((first == '/' || first == '\\') && (last == '/' || last == '\\')){
                bool midMatch = true;
                for(usize j = 1u; j + 1u < s_Needle.size(); ++j){
                    if(includePath[i + j] != s_Needle[j]){
                        midMatch = false;
                        break;
                    }
                }
                if(midMatch)
                    return true;
            }
        }
    }
    return false;
}

[[nodiscard]] static b8 IsRepresentableDepfilePath(const AStringView path)noexcept{
    if(path.empty() || path.front() == '~' || path.back() == ':' || path.back() == '\\')
        return false;
    constexpr AStringView s_Punctuation = "+\"'&,/_:.~()}@!- #$\\{";
    for(usize index = 0u; index < path.size(); ++index){
        const char c = path[index];
        if(static_cast<u8>(c) < 0x80u && !IsAsciiAlphaNumeric(c) && s_Punctuation.find(c) == AStringView::npos)
            return false;
        if(index > 0u && path[index - 1u] == '\\' && (c == '#' || c == ':' || c == '$'))
            return false;
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ResolvedIncludeDirectory{
    Core::Metascript::MString genericText;
    Core::Metascript::MString resolvedGenericText;
    Optional<PathExistingFileIdentity> existingId;


public:
    explicit ResolvedIncludeDirectory(Core::Metascript::MetaArena& arena)noexcept
        : genericText(arena)
        , resolvedGenericText(arena)
    {}
};

[[nodiscard]] static Core::Metascript::MVector<ResolvedIncludeDirectory> BuildResolvedIncludeDirectories(
    const Span<const Core::Metascript::MString> includeDirs,
    Core::Metascript::MetaArena& arena
){
    using namespace Core::Metascript;

    MVector<ResolvedIncludeDirectory> resolved(arena);
    resolved.reserve(includeDirs.size());
    for(const MString& dirText : includeDirs){
        if(dirText.empty())
            continue;
        ResolvedIncludeDirectory entry(arena);
        const Path<MetaArena> incPath(arena, dirText);
        MString genericIncStorage(arena);
        const MStringView genericInc = GenericNativeTextView(incPath.native(), genericIncStorage);
        entry.genericText.assign(genericInc.data(), genericInc.size());

        const auto resolvedInc = ResolveComparisonPath(incPath);
        if(resolvedInc){
            MString resolvedIncStorage(arena);
            const MStringView resolvedIncView = GenericNativeTextView(resolvedInc->native(), resolvedIncStorage);
            entry.resolvedGenericText.assign(resolvedIncView.data(), resolvedIncView.size());
            const auto existingId = QueryExistingPathIdentity(*resolvedInc);
            if(existingId && existingId->has_value())
                entry.existingId = existingId->value();
        }
        resolved.push_back(Move(entry));
    }
    return resolved;
}

[[nodiscard]] static Core::Metascript::MString DeriveRelativeCompilePath(
    const Path<Core::Metascript::MetaArena>& inputPath,
    const Path<Core::Metascript::MetaArena>& resolvedInputPath,
    const Core::Metascript::MStringView rawInputView,
    const Span<const ResolvedIncludeDirectory> includeDirs,
    const b8 preferLongest,
    Core::Metascript::MetaArena& arena
){
    using namespace Core::Metascript;

    MString genericInputStorage(arena);
    const MStringView genericView = GenericNativeTextView(inputPath.native(), genericInputStorage);
    MString resolvedGenericInputStorage(arena);
    const MStringView resolvedGenericView = GenericNativeTextView(resolvedInputPath.native(), resolvedGenericInputStorage);

    MStringView bestRelView;
    const auto considerCandidate = [&](const MStringView candidateRelView)noexcept{
        if(candidateRelView.empty())
            return;
        const b8 better = bestRelView.empty()
            || (preferLongest ? (candidateRelView.size() > bestRelView.size()) : (candidateRelView.size() < bestRelView.size()));
        if(better)
            bestRelView = candidateRelView;
    };
    const auto tryPrefixMatch = [&](const MStringView fullView, MStringView dirGeneric)noexcept{
        while(dirGeneric.size() > 1u && dirGeneric.back() == '/')
            dirGeneric.remove_suffix(1u);
        if(dirGeneric.empty() || fullView.size() <= dirGeneric.size() + 1u)
            return;
        if(SameGenericPrefixText(fullView.substr(0u, dirGeneric.size()), dirGeneric) && fullView[dirGeneric.size()] == '/')
            considerCandidate(fullView.substr(dirGeneric.size() + 1u));
    };

    for(const ResolvedIncludeDirectory& incDir : includeDirs){
        tryPrefixMatch(genericView, MStringView(incDir.genericText.data(), incDir.genericText.size()));
        if(!incDir.resolvedGenericText.empty())
            tryPrefixMatch(resolvedGenericView, MStringView(incDir.resolvedGenericText.data(), incDir.resolvedGenericText.size()));
    }

    if(!includeDirs.empty()){
        Path<MetaArena> ancestor = resolvedInputPath;
        usize slashPos = resolvedGenericView.size();
        for(;;){
            const TStringView parentView = ancestor.parentPathView();
            if(parentView.empty() || parentView == ancestor.native())
                break;
            while(slashPos > 0u && resolvedGenericView[slashPos - 1u] != '/')
                --slashPos;
            if(slashPos == 0u)
                break;
            --slashPos;
            ancestor = Move(ancestor).parentPath();

            const auto ancestorId = QueryExistingPathIdentity(ancestor);
            if(!ancestorId || !ancestorId->has_value())
                continue;
            const PathExistingFileIdentity& ancVal = ancestorId->value();
            for(const ResolvedIncludeDirectory& incDir : includeDirs){
                if(incDir.existingId.has_value() && incDir.existingId.value() == ancVal){
                    considerCandidate(resolvedGenericView.substr(slashPos + 1u));
                    break;
                }
            }
        }
    }

    if(!bestRelView.empty())
        return MString(bestRelView, arena);
    return MString(rawInputView, arena);
}

[[nodiscard]] static Core::Metascript::MString DeriveVirtualCompilePath(
    const Path<Core::Metascript::MetaArena>& inputPath,
    const Path<Core::Metascript::MetaArena>& resolvedInputPath,
    const Core::Metascript::MStringView rawInputView,
    const Span<const ResolvedIncludeDirectory> includeDirs,
    Core::Metascript::MetaArena& arena
){
    return DeriveRelativeCompilePath(inputPath, resolvedInputPath, rawInputView, includeDirs, false, arena);
}

[[nodiscard]] static Core::Metascript::MString DeriveShaderVirtualPath(
    const Path<Core::Metascript::MetaArena>& inputPath,
    const Path<Core::Metascript::MetaArena>& resolvedInputPath,
    const Core::Metascript::MStringView rawInputView,
    const Span<const ResolvedIncludeDirectory> includeDirs,
    Core::Metascript::MetaArena& arena
){
    return DeriveRelativeCompilePath(inputPath, resolvedInputPath, rawInputView, includeDirs, true, arena);
}


struct NamespacePathHash{
    using is_transparent = void;

    [[nodiscard]] usize operator()(const Core::Metascript::MStringView view)const noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
        return static_cast<usize>(UpdateFnv64TextCanonical(s_Fnv64OffsetBasis, view));
#else
        return TransparentStringHash<Core::Metascript::MString>{}(view);
#endif
    }
    [[nodiscard]] usize operator()(const Core::Metascript::MString& str)const noexcept{
        return (*this)(Core::Metascript::MStringView(str.data(), str.size()));
    }
};

struct NamespacePathEqual{
    using is_transparent = void;

    [[nodiscard]] b8 operator()(const Core::Metascript::MStringView lhs, const Core::Metascript::MStringView rhs)const noexcept{
        return SameGenericPrefixText(lhs, rhs);
    }
    [[nodiscard]] b8 operator()(const Core::Metascript::MString& lhs, const Core::Metascript::MString& rhs)const noexcept{
        return SameGenericPrefixText(lhs, rhs);
    }
    [[nodiscard]] b8 operator()(const Core::Metascript::MString& lhs, const Core::Metascript::MStringView rhs)const noexcept{
        return SameGenericPrefixText(lhs, rhs);
    }
    [[nodiscard]] b8 operator()(const Core::Metascript::MStringView lhs, const Core::Metascript::MString& rhs)const noexcept{
        return SameGenericPrefixText(lhs, rhs);
    }
};

using NamespaceMap = HashMap<
    Core::Metascript::MString,
    Core::Metascript::MString,
    Core::Metascript::MetaArena,
    NamespacePathHash,
    NamespacePathEqual
>;

[[nodiscard]] b8 IsAlreadyNormalizedAbsoluteGenericPath(const Core::Metascript::MStringView rawPath)noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    if(rawPath.size() < 3u || !IsAsciiAlpha(rawPath[0]) || rawPath[1] != ':' || rawPath[2] != '/')
        return false;
    if(rawPath.size() > 3u && rawPath.back() == '/')
        return false;
#else
    if(rawPath.empty() || rawPath[0] != '/')
        return false;
    if(rawPath.size() > 1u && rawPath.back() == '/')
        return false;
#endif
    for(usize i = 0u; i < rawPath.size(); ++i){
        const char ch = rawPath[i];
        if(ch == '\\')
            return false;
        if(ch == '/' && i + 1u < rawPath.size()){
            const char next = rawPath[i + 1u];
            if(next == '/')
                return false;
            if(next == '.'){
                if(i + 2u == rawPath.size() || rawPath[i + 2u] == '/')
                    return false;
                if(i + 2u < rawPath.size() && rawPath[i + 2u] == '.' && (i + 3u == rawPath.size() || rawPath[i + 3u] == '/'))
                    return false;
            }
        }
    }
    return true;
}

[[nodiscard]] Core::Metascript::MString NormalizeNamespaceMapKey(const Core::Metascript::MStringView rawPath, Core::Metascript::MetaArena& arena){
    using namespace Core::Metascript;

    if(IsAlreadyNormalizedAbsoluteGenericPath(rawPath))
        return MString(rawPath.data(), rawPath.size(), arena);

    const Path<MetaArena> raw(arena, rawPath);
    Path<MetaArena> normalized(arena);
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    const auto nativeText = raw.native();
    const b8 hasDriveAbs = raw.isAbsolute() || (nativeText.size() >= 3u && nativeText[1u] == FOUNDATION_TEXT(':') && (nativeText[2u] == FOUNDATION_TEXT('/') || nativeText[2u] == FOUNDATION_TEXT('\\')));
#else
    const b8 hasDriveAbs = raw.isAbsolute();
#endif
    if(hasDriveAbs){
        normalized = raw.lexicallyNormal();
    }
    else{
        const auto resolved = ResolveComparisonPath(raw);
        normalized = resolved ? *resolved : raw.lexicallyNormal();
    }
    return PathToGenericString<MChar>(arena, normalized);
}

[[nodiscard]] b8 LoadNamespaceMap(const Core::Metascript::MStringView mapPath, Core::Metascript::MetaArena& arena, NamespaceMap& outMap){
    using namespace Core::Metascript;

    MString content(arena);
    if(!ReadTextFile(Path<MetaArena>(arena, mapPath), content)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: failed to read namespace map '{}'"), ConvertString(mapPath));
        return false;
    }

    const MStringView text(content.data(), content.size());
    usize pos = 0u;
    while(pos < text.size()){
        usize lineEnd = text.find('\n', pos);
        if(lineEnd == MStringView::npos)
            lineEnd = text.size();
        MStringView line = text.substr(pos, lineEnd - pos);
        if(!line.empty() && line.back() == '\r')
            line = line.substr(0u, line.size() - 1u);
        pos = lineEnd + 1u;
        if(line.empty())
            continue;

        const usize tabPos = line.find('\t');
        if(tabPos == MStringView::npos){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: invalid namespace map entry '{}' in '{}'"), ConvertString(line), ConvertString(mapPath));
            return false;
        }
        const MStringView pathPart = line.substr(0u, tabPos);
        const MStringView nsPart = line.substr(tabPos + 1u);
        if(!nsPart.empty() && !pathPart.empty()){
            MString key = NormalizeNamespaceMapKey(pathPart, arena);
            outMap.insert_or_assign(Move(key), MString(nsPart.data(), nsPart.size(), arena));
        }
    }
    return true;
}


namespace ResolveErrorKind{
    enum Enum : u8{
        None = 0u,
        ResolveFailed,
        ReadFailed,
    };
};

struct IncludeResolveError{
    ResolveErrorKind::Enum kind = ResolveErrorKind::None;
    Core::Metascript::MString pathText;
    Core::Metascript::MString auxText;
    ErrorCode error;


public:
    explicit IncludeResolveError(Core::Metascript::MetaArena& arena)noexcept
        : pathText(arena)
        , auxText(arena)
    {}
};

inline void EmitIncludeResolveError(const IncludeResolveError& err){
    if(err.kind == ResolveErrorKind::ResolveFailed){
        NWB_LOGGER_ERROR(
            FOUNDATION_TEXT("AdhdCompiler: failed to resolve include '{}' from '{}': {}"),
            ConvertString(err.pathText),
            ConvertString(err.auxText),
            ConvertString(err.error.message())
        );
    }
    else if(err.kind == ResolveErrorKind::ReadFailed){
        NWB_LOGGER_ERROR(
            FOUNDATION_TEXT("AdhdCompiler: failed to read include '{}': {}"),
            ConvertString(err.pathText),
            ConvertString(err.error.message())
        );
    }
}

class IncludeFileCache final : NoCopy{
public:
    struct Status{
        enum Enum : u8{
            Found,
            Missing,
            Error,
        };
    };


private:
    struct LookupEntry{
        Status::Enum status = Status::Missing;
        Core::Metascript::MString resolvedKey;
        Core::Metascript::MString parentDirGeneric;
        IncludeResolveError error;


    public:
        explicit LookupEntry(Core::Metascript::MetaArena& arena)noexcept
            : resolvedKey(arena)
            , parentDirGeneric(arena)
            , error(arena)
        {}
    };


public:
    IncludeFileCache()
        : m_arena(Name("pipeline/adhd_compiler/include_cache"))
        , m_lookupCache(0, NamespacePathHash(), NamespacePathEqual(), m_arena)
        , m_contentCache(0, NamespacePathHash(), NamespacePathEqual(), m_arena)
    {}


public:
    [[nodiscard]] Status::Enum resolveFromBase(
        const Core::Metascript::MStringView baseDirGeneric,
        const Core::Metascript::MStringView includePath,
        const b8 isAbsoluteOrDrive,
        Core::Metascript::MetaArena& callerArena,
        Core::Metascript::MString& outResolvedKey,
        Core::Metascript::MString& outParentDirGeneric,
        Core::Metascript::MString& outContent,
        IncludeResolveError& outError
    ){
        using namespace Core::Metascript;

        MString lookupKey(callerArena);
        lookupKey.reserve((isAbsoluteOrDrive ? 0u : baseDirGeneric.size()) + 1u + includePath.size());
        if(!isAbsoluteOrDrive)
            lookupKey.append(baseDirGeneric.data(), baseDirGeneric.size());
        lookupKey.push_back('\n');
        lookupKey.append(includePath.data(), includePath.size());
        const MStringView lookupKeyView(lookupKey.data(), lookupKey.size());

        const auto returnHit = [&](const LookupEntry& entry) -> Status::Enum{
            if(entry.status == Status::Found){
                outResolvedKey.assign(entry.resolvedKey.data(), entry.resolvedKey.size());
                outParentDirGeneric.assign(entry.parentDirGeneric.data(), entry.parentDirGeneric.size());
                const auto contentIt = m_contentCache.find(MStringView(entry.resolvedKey.data(), entry.resolvedKey.size()));
                if(contentIt != m_contentCache.end())
                    outContent.assign(contentIt.value().data(), contentIt.value().size());
                else
                    outContent.clear();
            }
            else if(entry.status == Status::Error){
                outError.kind = entry.error.kind;
                outError.pathText.assign(entry.error.pathText.data(), entry.error.pathText.size());
                outError.auxText.assign(entry.error.auxText.data(), entry.error.auxText.size());
                outError.error = entry.error.error;
            }
            return entry.status;
        };

        UniqueLock<Futex> lock(m_mutex);

        if(const auto foundIt = m_lookupCache.find(lookupKeyView); foundIt != m_lookupCache.end())
            return returnHit(foundIt.value());

        lock.unlock();

        const Path<MetaArena> include(callerArena, includePath);
        const Path<MetaArena> baseDir(callerArena, isAbsoluteOrDrive ? MStringView{} : baseDirGeneric);
        const auto candidate = ResolveComparisonPath(isAbsoluteOrDrive ? include : baseDir / include);
        if(!candidate){
            const MString baseNative = PathToGenericString<MChar>(callerArena, baseDir);
            lock.lock();
            if(const auto foundIt = m_lookupCache.find(lookupKeyView); foundIt != m_lookupCache.end())
                return returnHit(foundIt.value());

            LookupEntry entry(m_arena);
            entry.status = Status::Error;
            entry.error.kind = ResolveErrorKind::ResolveFailed;
            entry.error.pathText.assign(includePath.data(), includePath.size());
            entry.error.auxText.assign(baseNative.data(), baseNative.size());
            entry.error.error = candidate.error();

            outError.kind = entry.error.kind;
            outError.pathText.assign(entry.error.pathText.data(), entry.error.pathText.size());
            outError.auxText.assign(entry.error.auxText.data(), entry.error.auxText.size());
            outError.error = entry.error.error;

            m_lookupCache.emplace(MString(lookupKeyView.data(), lookupKeyView.size(), m_arena), Move(entry));
            return Status::Error;
        }

        const MString candidateGenericLocal = PathToGenericString<MChar>(callerArena, *candidate);
        const MString parentGenericLocal = PathToGenericString<MChar>(callerArena, candidate->parentPath());
        const MStringView candidateLocalView(candidateGenericLocal.data(), candidateGenericLocal.size());

        lock.lock();
        if(const auto foundIt = m_lookupCache.find(lookupKeyView); foundIt != m_lookupCache.end())
            return returnHit(foundIt.value());
        if(const auto contentIt = m_contentCache.find(candidateLocalView); contentIt != m_contentCache.end()){
            LookupEntry entry(m_arena);
            entry.status = Status::Found;
            entry.resolvedKey.assign(candidateGenericLocal.data(), candidateGenericLocal.size());
            entry.parentDirGeneric.assign(parentGenericLocal.data(), parentGenericLocal.size());

            outResolvedKey.assign(entry.resolvedKey.data(), entry.resolvedKey.size());
            outParentDirGeneric.assign(entry.parentDirGeneric.data(), entry.parentDirGeneric.size());
            outContent.assign(contentIt.value().data(), contentIt.value().size());

            m_lookupCache.emplace(MString(lookupKeyView.data(), lookupKeyView.size(), m_arena), Move(entry));
            return Status::Found;
        }
        lock.unlock();

        const auto directory = IsDirectory(*candidate);
        if(!directory || *directory){
            const ErrorCode error = directory ? MakeErrorCode(ErrorCondition::is_a_directory) : directory.error();
            lock.lock();
            if(const auto foundIt = m_lookupCache.find(lookupKeyView); foundIt != m_lookupCache.end())
                return returnHit(foundIt.value());

            LookupEntry entry(m_arena);
            if(IsMissingPathError(error)){
                entry.status = Status::Missing;
                m_lookupCache.emplace(MString(lookupKeyView.data(), lookupKeyView.size(), m_arena), Move(entry));
                return Status::Missing;
            }
            entry.status = Status::Error;
            entry.error.kind = ResolveErrorKind::ReadFailed;
            entry.error.pathText.assign(candidateGenericLocal.data(), candidateGenericLocal.size());
            entry.error.error = error;

            outError.kind = entry.error.kind;
            outError.pathText.assign(entry.error.pathText.data(), entry.error.pathText.size());
            outError.error = error;

            m_lookupCache.emplace(MString(lookupKeyView.data(), lookupKeyView.size(), m_arena), Move(entry));
            return Status::Error;
        }

        MString localContent(callerArena);
        const auto read = ReadTextFile(*candidate, localContent);
        if(!read){
            lock.lock();
            if(const auto foundIt = m_lookupCache.find(lookupKeyView); foundIt != m_lookupCache.end())
                return returnHit(foundIt.value());

            LookupEntry entry(m_arena);
            if(IsMissingPathError(read.error())){
                entry.status = Status::Missing;
                m_lookupCache.emplace(MString(lookupKeyView.data(), lookupKeyView.size(), m_arena), Move(entry));
                return Status::Missing;
            }
            entry.status = Status::Error;
            entry.error.kind = ResolveErrorKind::ReadFailed;
            entry.error.pathText.assign(candidateGenericLocal.data(), candidateGenericLocal.size());
            entry.error.error = read.error();

            outError.kind = entry.error.kind;
            outError.pathText.assign(entry.error.pathText.data(), entry.error.pathText.size());
            outError.error = read.error();

            m_lookupCache.emplace(MString(lookupKeyView.data(), lookupKeyView.size(), m_arena), Move(entry));
            return Status::Error;
        }

        lock.lock();
        if(const auto foundIt = m_lookupCache.find(lookupKeyView); foundIt != m_lookupCache.end())
            return returnHit(foundIt.value());

        LookupEntry entry(m_arena);
        entry.status = Status::Found;
        entry.resolvedKey.assign(candidateGenericLocal.data(), candidateGenericLocal.size());
        entry.parentDirGeneric.assign(parentGenericLocal.data(), parentGenericLocal.size());

        outResolvedKey.assign(entry.resolvedKey.data(), entry.resolvedKey.size());
        outParentDirGeneric.assign(entry.parentDirGeneric.data(), entry.parentDirGeneric.size());
        outContent.assign(localContent.data(), localContent.size());

        if(m_contentCache.find(candidateLocalView) == m_contentCache.end()){
            MString cachedContent(localContent.data(), localContent.size(), m_arena);
            MString cachedCandidateKey(candidateGenericLocal.data(), candidateGenericLocal.size(), m_arena);
            m_contentCache.emplace(Move(cachedCandidateKey), Move(cachedContent));
        }
        m_lookupCache.emplace(MString(lookupKeyView.data(), lookupKeyView.size(), m_arena), Move(entry));
        return Status::Found;
    }


private:
    Futex m_mutex;
    Core::Metascript::MetaArena m_arena;
    HashMap<
        Core::Metascript::MString,
        LookupEntry,
        Core::Metascript::MetaArena,
        NamespacePathHash,
        NamespacePathEqual
    > m_lookupCache;
    HashMap<
        Core::Metascript::MString,
        Core::Metascript::MString,
        Core::Metascript::MetaArena,
        NamespacePathHash,
        NamespacePathEqual
    > m_contentCache;
};


class FilesystemIncludeResolver final : public Core::Metascript::IIncludeResolver{
public:
    FilesystemIncludeResolver(
        const Core::Metascript::MStringView currentFileDirGeneric,
        const Span<const ResolvedIncludeDirectory> includeDirs,
        const NamespaceMap* namespaceMap,
        IncludeFileCache& cache,
        Core::Metascript::MetaArena& arena,
        Core::Metascript::MVector<IncludeResolveError>* deferredErrors = nullptr
    )
        : m_arena(arena)
        , m_resolvedParentDirTexts(arena)
        , m_directIncludePaths(arena)
        , m_includeDirs(includeDirs)
        , m_namespaceMap(namespaceMap)
        , m_cache(cache)
        , m_deferredErrors(deferredErrors)
    {
        m_resolvedParentDirTexts.emplace_back(currentFileDirGeneric.data(), currentFileDirGeneric.size(), arena);
    }


public:
    [[nodiscard]] virtual b8 resolveInclude(const Core::Metascript::MStringView includePath, const b8 isAngleBracket, Core::Metascript::MetaArena& arena, Core::Metascript::MString& outResolvedKey, Core::Metascript::MString& outContent)override{
        using namespace Core::Metascript;

        if(!Adhd::HasAdhdExtension(includePath))
            return false;

        b8 isAbsoluteOrDrive = false;
        if(!includePath.empty() && (includePath[0] == '/' || includePath[0] == '\\'))
            isAbsoluteOrDrive = true;
#if defined(FOUNDATION_PLATFORM_WINDOWS)
        else if(includePath.size() >= 2u && includePath[1u] == ':')
            isAbsoluteOrDrive = true;
#endif

        MString parentDirGeneric(arena);
        IncludeResolveError error(arena);

        const auto handleResult = [&](const IncludeFileCache::Status::Enum result) -> b8{
            if(result == IncludeFileCache::Status::Found){
                m_resolvedParentDirTexts.push_back(Move(parentDirGeneric));
                return true;
            }
            if(result == IncludeFileCache::Status::Error){
                if(m_deferredErrors)
                    m_deferredErrors->push_back(Move(error));
                else
                    EmitIncludeResolveError(error);
            }
            return false;
        };

        if(isAbsoluteOrDrive){
            const IncludeFileCache::Status::Enum result = m_cache.resolveFromBase(
                {},
                includePath,
                true,
                arena,
                outResolvedKey,
                parentDirGeneric,
                outContent,
                error
            );
            return handleResult(result);
        }

        if(!isAngleBracket){
            for(usize i = m_resolvedParentDirTexts.size(); i > 0u; --i){
                const MString& baseText = m_resolvedParentDirTexts[i - 1u];
                const IncludeFileCache::Status::Enum result = m_cache.resolveFromBase(
                    MStringView(baseText.data(), baseText.size()),
                    includePath,
                    false,
                    arena,
                    outResolvedKey,
                    parentDirGeneric,
                    outContent,
                    error
                );
                if(result != IncludeFileCache::Status::Missing)
                    return handleResult(result);
            }
        }

        for(const ResolvedIncludeDirectory& incDir : m_includeDirs){
            const IncludeFileCache::Status::Enum result = m_cache.resolveFromBase(
                MStringView(incDir.genericText.data(), incDir.genericText.size()),
                includePath,
                false,
                arena,
                outResolvedKey,
                parentDirGeneric,
                outContent,
                error
            );
            if(result != IncludeFileCache::Status::Missing){
                if(result == IncludeFileCache::Status::Found){
                    const MStringView resolvedView(outResolvedKey.data(), outResolvedKey.size());
                    if(m_directIncludePaths.find(resolvedView) == m_directIncludePaths.end()){
                        m_directIncludePaths.emplace(
                            MString(resolvedView.data(), resolvedView.size(), m_arena),
                            MString(includePath.data(), includePath.size(), m_arena)
                        );
                    }
                }
                return handleResult(result);
            }
        }

        if(IsCookTimeGeneratedIncludePath(includePath))
            m_missingCookTimeGeneratedInclude = true;
        return false;
    }

    [[nodiscard]] virtual b8 shouldSkipMissingInclude(const Core::Metascript::MStringView includePath, const b8)noexcept override{
        if(!IsCookTimeGeneratedIncludePath(includePath))
            return false;
        m_missingCookTimeGeneratedInclude = true;
        return m_ignoreMissingCookTimeGeneratedIncludes;
    }

    void setIgnoreMissingCookTimeGeneratedIncludes(const b8 ignore)noexcept{
        m_ignoreMissingCookTimeGeneratedIncludes = ignore;
    }

    [[nodiscard]] b8 sawMissingCookTimeGeneratedInclude()const noexcept{
        return m_missingCookTimeGeneratedInclude;
    }

    virtual void popIncludeScope()noexcept override{
        if(m_resolvedParentDirTexts.size() > 1u)
            m_resolvedParentDirTexts.pop_back();
    }
    [[nodiscard]] virtual Core::Metascript::MStringView resolveIncludeNamespace(const Core::Metascript::MStringView resolvedKey)const noexcept override{
        if(!m_namespaceMap || resolvedKey.empty())
            return {};
        const auto it = m_namespaceMap->find(resolvedKey);
        if(it == m_namespaceMap->end())
            return {};
        return Core::Metascript::MStringView(it.value().data(), it.value().size());
    }
    [[nodiscard]] virtual Core::Metascript::MString resolveCanonicalIncludePath(const Core::Metascript::MStringView resolvedKey, Core::Metascript::MetaArena& arena)const override{
        using namespace Core::Metascript;

        if(resolvedKey.empty())
            return MString(arena);

        if(const auto directIt = m_directIncludePaths.find(resolvedKey); directIt != m_directIncludePaths.end()){
            const MStringView directView(directIt.value().data(), directIt.value().size());
            return MString(directView.data(), directView.size(), arena);
        }

        MStringView bestRelView;
        const auto tryPrefixMatch = [&](MStringView dirGeneric)noexcept{
            while(dirGeneric.size() > 1u && dirGeneric.back() == '/')
                dirGeneric.remove_suffix(1u);
            if(dirGeneric.empty() || resolvedKey.size() <= dirGeneric.size() + 1u)
                return;
            if(SameGenericPrefixText(resolvedKey.substr(0u, dirGeneric.size()), dirGeneric) && resolvedKey[dirGeneric.size()] == '/'){
                const MStringView candidate = resolvedKey.substr(dirGeneric.size() + 1u);
                if(!candidate.empty() && (bestRelView.empty() || candidate.size() > bestRelView.size()))
                    bestRelView = candidate;
            }
        };

        for(const ResolvedIncludeDirectory& incDir : m_includeDirs){
            tryPrefixMatch(MStringView(incDir.genericText.data(), incDir.genericText.size()));
            if(!incDir.resolvedGenericText.empty())
                tryPrefixMatch(MStringView(incDir.resolvedGenericText.data(), incDir.resolvedGenericText.size()));
        }

        if(!bestRelView.empty())
            return MString(bestRelView.data(), bestRelView.size(), arena);
        return MString(arena);
    }


private:
    Core::Metascript::MetaArena& m_arena;
    Core::Metascript::MVector<Core::Metascript::MString> m_resolvedParentDirTexts;
    Core::Metascript::MStringMap<Core::Metascript::MString> m_directIncludePaths;
    Span<const ResolvedIncludeDirectory> m_includeDirs;
    const NamespaceMap* m_namespaceMap = nullptr;
    IncludeFileCache& m_cache;
    Core::Metascript::MVector<IncludeResolveError>* m_deferredErrors = nullptr;
    b8 m_missingCookTimeGeneratedInclude = false;
    b8 m_ignoreMissingCookTimeGeneratedIncludes = false;
};


class OutputPathConflictIndex final : NoCopy{
public:
    explicit OutputPathConflictIndex(Core::Metascript::MetaArena& arena)
        : m_arena(arena)
        , m_inputPaths(arena)
        , m_inputIdentities(arena)
        , m_inputBuckets(0, Hasher<u64>(), EqualTo<u64>(), arena)
        , m_outputPaths(arena)
        , m_outputIdentities(arena)
        , m_outputBuckets(0, Hasher<u64>(), EqualTo<u64>(), arena)
    {}


public:
    void reserveInputs(const usize count){
        m_inputPaths.reserve(count);
        m_inputIdentities.reserve(count);
    }

    void reserveOutputs(const usize count){
        m_outputPaths.reserve(count);
        m_outputIdentities.reserve(count);
    }

    [[nodiscard]] b8 addInput(const Path<Core::Metascript::MetaArena>& inputPath){
        auto identity = ResolvePathOutputIdentity(inputPath, m_arena);
        if(!identity){
            NWB_LOGGER_ERROR(
                FOUNDATION_TEXT("AdhdCompiler: failed to compute identity for '{}': {}"),
                PathToString<tchar>(inputPath),
                ConvertString(identity.error().message())
            );
            return false;
        }
        const u64 hashValue = identity->hashValue;
        const usize index = m_inputPaths.size();
        m_inputPaths.push_back(inputPath);
        m_inputIdentities.push_back(Move(*identity));
        insertBucketIndex(m_inputBuckets, hashValue, index);
        return true;
    }

    [[nodiscard]] b8 addOutput(const Path<Core::Metascript::MetaArena>& outputPath){
        auto identity = ResolvePathOutputIdentity(outputPath, m_arena);
        if(!identity){
            NWB_LOGGER_ERROR(
                FOUNDATION_TEXT("AdhdCompiler: failed to compute identity for '{}': {}"),
                PathToString<tchar>(outputPath),
                ConvertString(identity.error().message())
            );
            return false;
        }
        if(conflictsWithBucket(outputPath, *identity, m_outputPaths, m_outputIdentities, m_outputBuckets))
            return false;
        if(conflictsWithBucket(outputPath, *identity, m_inputPaths, m_inputIdentities, m_inputBuckets))
            return false;

        const u64 hashValue = identity->hashValue;
        const usize index = m_outputPaths.size();
        m_outputPaths.push_back(outputPath);
        m_outputIdentities.push_back(Move(*identity));
        insertBucketIndex(m_outputBuckets, hashValue, index);
        return true;
    }

    [[nodiscard]] b8 conflictsWithOutputs(const Path<Core::Metascript::MetaArena>& candidatePath){
        auto identity = ResolvePathOutputIdentity(candidatePath, m_arena);
        if(!identity){
            NWB_LOGGER_ERROR(
                FOUNDATION_TEXT("AdhdCompiler: failed to compute identity for '{}': {}"),
                PathToString<tchar>(candidatePath),
                ConvertString(identity.error().message())
            );
            return true;
        }
        return conflictsWithBucket(candidatePath, *identity, m_outputPaths, m_outputIdentities, m_outputBuckets);
    }


private:
    using BucketMap = HashMap<
        u64,
        Core::Metascript::MVector<usize>,
        Core::Metascript::MetaArena
    >;

    void insertBucketIndex(BucketMap& buckets, const u64 hashValue, const usize index){
        const auto it = buckets.find(hashValue);
        if(it != buckets.end()){
            it.value().push_back(index);
            return;
        }
        Core::Metascript::MVector<usize> entries(m_arena);
        entries.push_back(index);
        buckets.emplace(hashValue, Move(entries));
    }

    [[nodiscard]] b8 conflictsWithBucket(
        const Path<Core::Metascript::MetaArena>& candidatePath,
        const PathOutputIdentity<Core::Metascript::MetaArena>& candidateIdentity,
        const Core::Metascript::MVector<Path<Core::Metascript::MetaArena>>& existingPaths,
        const Core::Metascript::MVector<PathOutputIdentity<Core::Metascript::MetaArena>>& existingIdentities,
        const BucketMap& buckets
    )const{
        const auto it = buckets.find(candidateIdentity.hashValue);
        if(it == buckets.end())
            return false;
        for(const usize existingIdx : it.value()){
            const auto same = existingIdentities[existingIdx].sameAs(candidateIdentity);
            if(!same){
                NWB_LOGGER_ERROR(
                    FOUNDATION_TEXT("AdhdCompiler: failed to compare '{}' and '{}': {}"),
                    PathToString<tchar>(candidatePath),
                    PathToString<tchar>(existingPaths[existingIdx]),
                    ConvertString(same.error().message())
                );
                return true;
            }
            if(*same){
                NWB_LOGGER_ERROR(
                    FOUNDATION_TEXT("AdhdCompiler: paths '{}' and '{}' have the same output name"),
                    PathToString<tchar>(candidatePath),
                    PathToString<tchar>(existingPaths[existingIdx])
                );
                return true;
            }
        }
        return false;
    }


private:
    Core::Metascript::MetaArena& m_arena;
    Core::Metascript::MVector<Path<Core::Metascript::MetaArena>> m_inputPaths;
    Core::Metascript::MVector<PathOutputIdentity<Core::Metascript::MetaArena>> m_inputIdentities;
    BucketMap m_inputBuckets;
    Core::Metascript::MVector<Path<Core::Metascript::MetaArena>> m_outputPaths;
    Core::Metascript::MVector<PathOutputIdentity<Core::Metascript::MetaArena>> m_outputIdentities;
    BucketMap m_outputBuckets;
};


struct CompileWorkerSlot{
    b8 ok = false;
    b8 readFailed = false;
    Core::Metascript::MVector<IncludeResolveError> resolverErrors;
    Core::Metascript::MVector<Core::Metascript::ParseError> parseErrors;
    Core::Metascript::MVector<Core::Metascript::MString> resolvedIncludedFiles;
    Core::Metascript::MString generatedHeader;
    Core::Metascript::MString generatedSource;
    Core::Metascript::MString generatedSlang;


public:
    explicit CompileWorkerSlot(Core::Metascript::MetaArena& arena)noexcept
        : resolverErrors(arena)
        , parseErrors(arena)
        , resolvedIncludedFiles(arena)
        , generatedHeader(arena)
        , generatedSource(arena)
        , generatedSlang(arena)
    {}
};


struct ShaderListWorkerSlot{
    b8 ok = false;
    b8 readFailed = false;
    b8 hasShaders = false;
    Core::Metascript::MVector<Core::Metascript::ParseError> errors;
    Core::Metascript::MVector<Core::Metascript::MString> resolvedIncludedFiles;


public:
    explicit ShaderListWorkerSlot(Core::Metascript::MetaArena& arena)noexcept
        : errors(arena)
        , resolvedIncludedFiles(arena)
    {}
};

void CollectTransitiveAdhdIncludesFromText(
    const Core::Metascript::MStringView sourceText,
    FilesystemIncludeResolver& resolver,
    Core::Metascript::MetaArena& scratchArena,
    Core::Metascript::MStringMap<u8>& visitedKeys,
    Core::Metascript::MVector<Core::Metascript::MString>& outResolvedFiles
){
    using namespace Core::Metascript;

    usize pos = 0u;
    const usize n = sourceText.size();
    while(pos < n){
        usize lineEnd = pos;
        while(lineEnd < n && sourceText[lineEnd] != '\n' && sourceText[lineEnd] != '\r')
            ++lineEnd;
        const MStringView line = sourceText.substr(pos, lineEnd - pos);
        pos = lineEnd;
        while(pos < n && (sourceText[pos] == '\n' || sourceText[pos] == '\r'))
            ++pos;

        usize c = 0u;
        while(c < line.size() && (line[c] == ' ' || line[c] == '\t'))
            ++c;
        if(c >= line.size() || line[c] != '#')
            continue;
        ++c;
        while(c < line.size() && (line[c] == ' ' || line[c] == '\t'))
            ++c;
        constexpr MStringView s_IncludeKw = "include";
        if(line.size() - c < s_IncludeKw.size() || line.substr(c, s_IncludeKw.size()) != s_IncludeKw)
            continue;
        c += s_IncludeKw.size();
        while(c < line.size() && (line[c] == ' ' || line[c] == '\t'))
            ++c;
        if(c >= line.size() || (line[c] != '"' && line[c] != '<'))
            continue;
        const b8 isAngle = (line[c] == '<');
        const MChar closeCh = isAngle ? '>' : '"';
        ++c;
        const usize pathStart = c;
        while(c < line.size() && line[c] != closeCh)
            ++c;
        if(c >= line.size() || c == pathStart)
            continue;
        const MStringView incPath = line.substr(pathStart, c - pathStart);
        if(!Adhd::HasAdhdExtension(incPath))
            continue;

        MString resolvedKey(scratchArena);
        MString childContent(scratchArena);
        if(!resolver.resolveInclude(incPath, isAngle, scratchArena, resolvedKey, childContent))
            continue;

        const MStringView keyView(resolvedKey.data(), resolvedKey.size());
        const b8 firstVisit = visitedKeys.find(keyView) == visitedKeys.end();
        if(firstVisit){
            visitedKeys.emplace(MString(keyView.data(), keyView.size(), outResolvedFiles.get_allocator().arena()), 1u);
            outResolvedFiles.emplace_back(keyView.data(), keyView.size(), outResolvedFiles.get_allocator().arena());
            CollectTransitiveAdhdIncludesFromText(
                MStringView(childContent.data(), childContent.size()),
                resolver,
                scratchArena,
                visitedKeys,
                outResolvedFiles
            );
        }
        resolver.popIncludeScope();
    }
}

struct CompiledAdhdOutput{
    Core::Metascript::MVector<Core::Metascript::MString> resolvedIncludedFiles;
    Core::Metascript::MString generatedHeader;
    Core::Metascript::MString generatedSource;
    Core::Metascript::MString generatedSlang;
    Core::Metascript::MVector<Core::Metascript::ParseError> errors;


public:
    explicit CompiledAdhdOutput(Core::Metascript::MetaArena& arena)noexcept
        : resolvedIncludedFiles(arena)
        , generatedHeader(arena)
        , generatedSource(arena)
        , generatedSlang(arena)
        , errors(arena)
    {}
};

[[nodiscard]] inline b8 CompileSingleAdhdInput(
    const AdhdCompileOptions& options,
    const Path<Core::Metascript::MetaArena>& resolvedInputPath,
    const Core::Metascript::MStringView inputView,
    const Span<const ResolvedIncludeDirectory> resolvedIncludeDirs,
    const NamespaceMap* const activeNamespaceMap,
    IncludeFileCache& includeCache,
    Core::Metascript::MetaArena& fileArena,
    Core::Metascript::MVector<IncludeResolveError>* const resolverErrors,
    Core::Metascript::MString* const outCppExterns,
    Core::Metascript::MString* const outSlangExterns,
    CompiledAdhdOutput& outOutput,
    b8& outReadFailed
){
    using namespace Core::Metascript;

    outReadFailed = false;
    const Path<MetaArena> inputPath(fileArena, inputView);

    MString sourceContent(fileArena);
    if(!ReadTextFile(inputPath, sourceContent)){
        outReadFailed = true;
        return false;
    }

    const Path<MetaArena> parentDir = resolvedInputPath.parentPath();
    MString inputParentText = PathToGenericString<MChar>(fileArena, parentDir);

    const MString virtualPath = DeriveVirtualCompilePath(inputPath, resolvedInputPath, inputView, resolvedIncludeDirs, fileArena);
    const MString shaderVirtualPath = DeriveShaderVirtualPath(inputPath, resolvedInputPath, inputView, resolvedIncludeDirs, fileArena);

    MVector<MString> cppIncludeDirs(fileArena);
    cppIncludeDirs.reserve(options.cppIncludeDirectories.size() + 1u);
    for(const MString& dir : options.cppIncludeDirectories)
        cppIncludeDirs.emplace_back(dir.data(), dir.size(), fileArena);
    if(!inputParentText.empty())
        cppIncludeDirs.push_back(inputParentText);

    MVector<MString> slangIncludeDirs(fileArena);
    slangIncludeDirs.reserve(options.slangIncludeDirectories.size() + 1u);
    for(const MString& dir : options.slangIncludeDirectories)
        slangIncludeDirs.emplace_back(dir.data(), dir.size(), fileArena);
    if(!inputParentText.empty())
        slangIncludeDirs.push_back(inputParentText);

    MVector<Adhd::ExtractedShaderEntry> preEntries(fileArena);
    MVector<ParseError> preErrors(fileArena);
    const b8 preOk = Adhd::ShaderMetadataExtractor::ExtractFromSource(
        MStringView(sourceContent.data(), sourceContent.size()),
        MStringView(shaderVirtualPath.data(), shaderVirtualPath.size()),
        fileArena,
        preEntries,
        preErrors
    );
    b8 isStandaloneShaderFile = preOk && !preEntries.empty();
    if(isStandaloneShaderFile){
        for(const Adhd::ExtractedShaderEntry& e : preEntries){
            if(!e.isStandaloneShaderStage){
                isStandaloneShaderFile = false;
                break;
            }
        }
    }

    MVector<MString> effectiveMacros(fileArena);
    effectiveMacros.reserve(options.macroDefinitions.size() + 8u);
    for(const MString& m : options.macroDefinitions)
        effectiveMacros.emplace_back(m.data(), m.size(), fileArena);
    if(preOk && !preEntries.empty()){
        const auto hasMacroName = [&](const MStringView defName)noexcept -> b8{
            for(const MString& existing : effectiveMacros){
                const MStringView existingView(existing.data(), existing.size());
                const usize eqPos = existingView.find('=');
                const MStringView existingName = (eqPos == MStringView::npos) ? existingView : existingView.substr(0u, eqPos);
                if(existingName == defName)
                    return true;
            }
            return false;
        };
        for(const Adhd::ExtractedShaderEntry& e : preEntries){
            for(const Adhd::ExtractedShaderDefine& axis : e.defines){
                if(axis.name.empty() || axis.values.empty())
                    continue;
                const MStringView axisNameView(axis.name.data(), axis.name.size());
                if(hasMacroName(axisNameView))
                    continue;
                MString defEntry(axis.name.data(), axis.name.size(), fileArena);
                defEntry.push_back('=');
                defEntry.append(axis.values[0].data(), axis.values[0].size());
                effectiveMacros.push_back(Move(defEntry));
            }
        }
    }

    Adhd::Compiler::CompileOptions compileOpts;
    compileOpts.source = sourceContent;
    compileOpts.virtualFilePath = virtualPath;
    compileOpts.shaderVirtualFilePath = shaderVirtualPath;
    compileOpts.customNamespace = options.customNamespace;
    compileOpts.cppHeaders = options.cppHeaders;
    compileOpts.cppIncludeDirectories = cppIncludeDirs;
    compileOpts.macroDefinitions = effectiveMacros;
    compileOpts.cppDefines = options.cppDefines;
    compileOpts.cppCompilerArgs = options.cppCompilerArgs;
    compileOpts.slangHeaders = options.slangHeaders;
    compileOpts.slangIncludeDirectories = slangIncludeDirs;
    compileOpts.slangDefines = options.slangDefines;
    compileOpts.outEmittedCppExterns = outCppExterns;
    compileOpts.outEmittedSlangExterns = outSlangExterns;

    const auto runAttempt = [&](const b8 ignoreMissingGenerated, const b8 deferCookBodies, b8& outSawMissingGenerated) -> b8{
        FilesystemIncludeResolver resolver(
            MStringView(inputParentText.data(), inputParentText.size()),
            resolvedIncludeDirs,
            activeNamespaceMap,
            includeCache,
            fileArena,
            resolverErrors
        );
        resolver.setIgnoreMissingCookTimeGeneratedIncludes(ignoreMissingGenerated);

        Adhd::Compiler::CompileOptions attemptOpts = compileOpts;
        attemptOpts.includeResolver = &resolver;
        attemptOpts.emitCpp = !isStandaloneShaderFile;
        attemptOpts.cookTimeDeferMode = deferCookBodies
            ? (isStandaloneShaderFile ? Adhd::CookTimeDeferMode::StandaloneShaderAll : Adhd::CookTimeDeferMode::GpuEntrypointsOnly)
            : Adhd::CookTimeDeferMode::None;

        Adhd::CompileResult attemptResult(fileArena);
        const b8 ok = Adhd::Compiler::Compile(attemptOpts, fileArena, attemptResult);
        outSawMissingGenerated = resolver.sawMissingCookTimeGeneratedInclude();
        if(ok){
            outOutput.resolvedIncludedFiles = Move(attemptResult.unit.resolvedIncludedFiles);
            outOutput.generatedHeader = Move(attemptResult.generatedHeader);
            outOutput.generatedSource = Move(attemptResult.generatedSource);
            outOutput.generatedSlang = Move(attemptResult.generatedSlang);
            if(isStandaloneShaderFile){
                outOutput.generatedHeader.assign(ignoreMissingGenerated
                    ? "// limztudio@gmail.com\r\n#pragma once\r\n// Cook-time standalone ADHD shader source (compiled by asset_builder).\r\n"
                    : "// limztudio@gmail.com\r\n#pragma once\r\n// Standalone ADHD shader source (compiled via Slang).\r\n");
                outOutput.generatedSource.assign(ignoreMissingGenerated
                    ? "// limztudio@gmail.com\r\n// Cook-time standalone ADHD shader source (compiled by asset_builder).\r\n"
                    : "// limztudio@gmail.com\r\n// Standalone ADHD shader source (compiled via Slang).\r\n");
            }
            if(deferCookBodies)
                outOutput.generatedSlang.clear();
            return true;
        }
        outOutput.errors = Move(attemptResult.errors);
        return false;
    };

    b8 sawMissingGenerated = false;
    if(runAttempt(false, false, sawMissingGenerated))
        return true;

    if(sawMissingGenerated){
        if(resolverErrors)
            resolverErrors->clear();
        outOutput.errors.clear();
        b8 unusedSaw = false;
        const b8 canDeferGpuBodies = preOk && !preEntries.empty();
        if(!isStandaloneShaderFile && runAttempt(true, false, unusedSaw))
            return true;
        if(canDeferGpuBodies){
            if(resolverErrors)
                resolverErrors->clear();
            outOutput.errors.clear();
            if(runAttempt(true, true, unusedSaw))
                return true;
        }
    }
    return false;
}

inline constexpr Name s_CompileWorkerArena("pipeline/adhd_compiler/worker");


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 CompileAdhd(const AdhdCompileOptions& options){
    using namespace Core::Metascript;

    MetaArena& arena = options.arena;
    const b8 hasNormalCompile = !options.outputDirectory.empty();
    const b8 hasEmitShaderList = !options.emitShaderListPath.empty();
    if(!hasNormalCompile && !hasEmitShaderList){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: provide output directory or --emit-shader-list"));
        return false;
    }
    if(!options.emitCppExternsPath.empty() && options.inputs.size() > 1u){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: --emit-cpp-externs requires a single input file"));
        return false;
    }
    if(!options.emitSlangExternsPath.empty() && options.inputs.size() > 1u){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: --emit-slang-externs requires a single input file"));
        return false;
    }

    const Path<MetaArena> outDir = hasNormalCompile ? Path<MetaArena>(arena, options.outputDirectory) : Path<MetaArena>(arena);
    MVector<Path<MetaArena>> inputPaths(arena);
    MVector<Path<MetaArena>> headerOutPaths(arena);
    MVector<Path<MetaArena>> sourceOutPaths(arena);
    MVector<Path<MetaArena>> slangOutPaths(arena);
    MVector<Path<MetaArena>> resolvedHeaderOutPaths(arena);
    MVector<Path<MetaArena>> resolvedSourceOutPaths(arena);
    MVector<Path<MetaArena>> resolvedSlangOutPaths(arena);
    __hidden_compile::OutputPathConflictIndex conflictIndex(arena);
    inputPaths.reserve(options.inputs.size());
    if(hasNormalCompile){
        headerOutPaths.reserve(options.inputs.size());
        sourceOutPaths.reserve(options.inputs.size());
        resolvedHeaderOutPaths.reserve(options.inputs.size());
        resolvedSourceOutPaths.reserve(options.inputs.size());
        slangOutPaths.resize(options.inputs.size(), Path<MetaArena>(arena));
        resolvedSlangOutPaths.resize(options.inputs.size(), Path<MetaArena>(arena));
    }

    const usize expectedOutputCount = (hasNormalCompile ? options.inputs.size() * (options.noEmitSlang ? 2u : 3u) : 0u)
        + (options.emitCppExternsPath.empty() ? 0u : 1u)
        + (options.emitSlangExternsPath.empty() ? 0u : 1u)
        + (hasEmitShaderList ? 1u : 0u)
        + (options.depfilePath.empty() ? 0u : 1u);
    conflictIndex.reserveInputs(options.inputs.size());
    conflictIndex.reserveOutputs(expectedOutputCount);
    for(const MString& input : options.inputs){
        auto absoluteInput = ResolveComparisonPath(Path<MetaArena>(arena, input));
        if(!absoluteInput){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: failed to resolve input path '{}': {}"), ConvertString(input), ConvertString(absoluteInput.error().message()));
            return false;
        }
        if(!conflictIndex.addInput(*absoluteInput))
            return false;
        inputPaths.push_back(Move(*absoluteInput));

        if(hasNormalCompile){
            Path<MetaArena> headerOutPath = outDir / Path<MetaArena>(arena, Adhd::Compiler::DeriveHeaderFilename(input, arena));
            Path<MetaArena> sourceOutPath = outDir / Path<MetaArena>(arena, Adhd::Compiler::DeriveSourceFilename(input, arena));
            auto absoluteHeader = ResolveComparisonPath(headerOutPath);
            auto absoluteSource = ResolveComparisonPath(sourceOutPath);
            if(!absoluteHeader){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: failed to resolve header path for '{}': {}"), ConvertString(input), ConvertString(absoluteHeader.error().message()));
                return false;
            }
            if(!absoluteSource){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: failed to resolve source path for '{}': {}"), ConvertString(input), ConvertString(absoluteSource.error().message()));
                return false;
            }
            headerOutPaths.push_back(Move(headerOutPath));
            sourceOutPaths.push_back(Move(sourceOutPath));
            resolvedHeaderOutPaths.push_back(Move(*absoluteHeader));
            resolvedSourceOutPaths.push_back(Move(*absoluteSource));
        }
    }
    for(const Path<MetaArena>& outPath : resolvedHeaderOutPaths){
        if(!conflictIndex.addOutput(outPath))
            return false;
    }
    for(const Path<MetaArena>& outPath : resolvedSourceOutPaths){
        if(!conflictIndex.addOutput(outPath))
            return false;
    }

    const auto registerOptionalOutput = [&](const MStringView rawPath, const tchar* kindLabel, Path<MetaArena>* outResolvedPath) -> b8{
        if(rawPath.empty())
            return true;
        auto resolved = ResolveComparisonPath(Path<MetaArena>(arena, rawPath));
        if(!resolved){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: failed to resolve {} path '{}': {}"), kindLabel, ConvertString(rawPath), ConvertString(resolved.error().message()));
            return false;
        }
        if(!conflictIndex.addOutput(*resolved))
            return false;
        if(outResolvedPath)
            *outResolvedPath = Move(*resolved);
        return true;
    };

    Path<MetaArena> emitCppExternsOutPath(arena);
    Path<MetaArena> emitSlangExternsOutPath(arena);
    Path<MetaArena> emitShaderListOutPath(arena);
    Path<MetaArena> depfileOutPath(arena);
    if(!registerOptionalOutput(options.emitCppExternsPath, FOUNDATION_TEXT("externs output"), &emitCppExternsOutPath))
        return false;
    if(!registerOptionalOutput(options.emitSlangExternsPath, FOUNDATION_TEXT("slang externs output"), &emitSlangExternsOutPath))
        return false;
    if(!registerOptionalOutput(options.emitShaderListPath, FOUNDATION_TEXT("shader list output"), &emitShaderListOutPath))
        return false;
    if(!registerOptionalOutput(options.depfilePath, FOUNDATION_TEXT("depfile"), &depfileOutPath))
        return false;

    const auto ensureOptionalParentDir = [](const Path<MetaArena>& targetPath, const MStringView rawPath, const tchar* kindLabel) -> b8{
        if(rawPath.empty())
            return true;
        const Path<MetaArena> parent = targetPath.parentPath();
        if(!parent.empty() && !EnsureDirectories(parent)){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: failed to create {} directory for '{}'"), kindLabel, ConvertString(rawPath));
            return false;
        }
        return true;
    };

    const MVector<__hidden_compile::ResolvedIncludeDirectory> resolvedIncludeDirs = __hidden_compile::BuildResolvedIncludeDirectories(options.includeDirectories, arena);
    __hidden_compile::IncludeFileCache includeCache;
    MVector<__hidden_compile::ShaderListWorkerSlot> shaderSlots(arena);

    MString emittedShaderList(arena);
    if(hasEmitShaderList){
        MStringMap<u8> seenShaderPaths(arena);
        const auto recordDiscoveredShaderPath = [&](const usize inputIndex){
            MString genericStorage(arena);
            const MStringView genericPath = GenericNativeTextView(inputPaths[inputIndex].native(), genericStorage);
            if(!genericPath.empty())
                seenShaderPaths.emplace(MString(genericPath.data(), genericPath.size(), arena), 1u);
        };

        if(!options.inputs.empty()){
            const usize inputCount = options.inputs.size();
            shaderSlots.reserve(inputCount);
            for(usize i = 0u; i < inputCount; ++i)
                shaderSlots.emplace_back(arena);

            Atomic<usize> nextIndex{ 0u };
            Futex slotMutex;
            const auto runShaderListWorker = [&](){
                for(;;){
                    const usize inputIndex = nextIndex.fetch_add(1u, MemoryOrder::relaxed);
                    if(inputIndex >= inputCount)
                        break;

                    MetaArena fileArena(__hidden_compile::s_CompileWorkerArena);
                    const MString& inputPathText = options.inputs[inputIndex];
                    const MStringView inputView(inputPathText.data(), inputPathText.size());
                    const Path<MetaArena> inputPath(fileArena, inputView);

                    MString sourceContent(fileArena);
                    if(!ReadTextFile(inputPath, sourceContent)){
                        ScopedLock<Futex> lock(slotMutex);
                        shaderSlots[inputIndex].readFailed = true;
                        continue;
                    }

                    const Path<MetaArena> resolvedInput(fileArena, inputPaths[inputIndex].native());
                    const MString virtualPath = __hidden_compile::DeriveShaderVirtualPath(inputPath, resolvedInput, inputView, resolvedIncludeDirs, fileArena);
                    MVector<Adhd::ExtractedShaderEntry> fileEntries(fileArena);
                    MVector<ParseError> extractErrors(fileArena);
                    const b8 ok = Adhd::ShaderMetadataExtractor::ExtractFromSource(
                        MStringView(sourceContent.data(), sourceContent.size()),
                        MStringView(virtualPath.data(), virtualPath.size()),
                        fileArena,
                        fileEntries,
                        extractErrors
                    );

                    MVector<MString> localIncludedFiles(fileArena);
                    if(ok && !options.depfilePath.empty()){
                        const MString parentDirGeneric = PathToGenericString<MChar>(fileArena, resolvedInput.parentPath());
                        MString resolvedGenericStorage(fileArena);
                        const MStringView resolvedInputGeneric = GenericNativeTextView(resolvedInput.native(), resolvedGenericStorage);
                        MStringMap<u8> visitedKeys(fileArena);
                        if(!resolvedInputGeneric.empty())
                            visitedKeys.emplace(MString(resolvedInputGeneric.data(), resolvedInputGeneric.size(), fileArena), 1u);
                        __hidden_compile::FilesystemIncludeResolver incResolver(
                            MStringView(parentDirGeneric.data(), parentDirGeneric.size()),
                            resolvedIncludeDirs,
                            nullptr,
                            includeCache,
                            fileArena,
                            nullptr
                        );
                        __hidden_compile::CollectTransitiveAdhdIncludesFromText(
                            MStringView(sourceContent.data(), sourceContent.size()),
                            incResolver,
                            fileArena,
                            visitedKeys,
                            localIncludedFiles
                        );
                    }

                    ScopedLock<Futex> lock(slotMutex);
                    __hidden_compile::ShaderListWorkerSlot& slot = shaderSlots[inputIndex];
                    slot.ok = ok;
                    if(!ok){
                        slot.errors.reserve(extractErrors.size());
                        for(const ParseError& err : extractErrors)
                            slot.errors.push_back(ParseError{ err.line, err.column, MString(err.message.data(), err.message.size(), arena) });
                        continue;
                    }
                    slot.hasShaders = !fileEntries.empty();
                    slot.resolvedIncludedFiles.reserve(localIncludedFiles.size());
                    for(const MString& depPath : localIncludedFiles)
                        slot.resolvedIncludedFiles.emplace_back(depPath.data(), depPath.size(), arena);
                }
            };

            const usize hwThreads = static_cast<usize>(Thread::hardware_concurrency());
            const usize workerCount = Min(inputCount, Max<usize>(1u, hwThreads > 0u ? hwThreads : 4u));
            {
                MVector<JoiningThread> threads(arena);
                threads.reserve(workerCount > 1u ? workerCount - 1u : 0u);
                for(usize w = 1u; w < workerCount; ++w)
                    threads.emplace_back(runShaderListWorker);
                runShaderListWorker();
            }

            for(usize inputIndex = 0u; inputIndex < inputCount; ++inputIndex){
                const MStringView inputView(options.inputs[inputIndex].data(), options.inputs[inputIndex].size());
                __hidden_compile::ShaderListWorkerSlot& slot = shaderSlots[inputIndex];
                if(slot.readFailed){
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: failed to read input file '{}'"), ConvertString(inputView));
                    return false;
                }
                if(!slot.ok){
                    for(const ParseError& err : slot.errors)
                        NWB_LOGGER_ERROR(FOUNDATION_TEXT("{}:{}:{}: error: {}"), ConvertString(inputView), err.line, err.column, ConvertString(err.message));
                    return false;
                }
                if(slot.hasShaders)
                    recordDiscoveredShaderPath(inputIndex);
            }
        }

        if(!seenShaderPaths.empty()){
            MVector<MStringView> sortedPaths(arena);
            sortedPaths.reserve(seenShaderPaths.size());
            for(const auto& kv : seenShaderPaths)
                sortedPaths.push_back(MStringView(kv.first.data(), kv.first.size()));
            std::sort(sortedPaths.begin(), sortedPaths.end());
            for(const MStringView p : sortedPaths){
                emittedShaderList.append(p.data(), p.size());
                emittedShaderList.push_back('\n');
            }
        }
    }

    const auto appendShaderListDepRule = [&](MString& outDep) -> b8{
        if(options.depfilePath.empty() || !hasEmitShaderList)
            return true;
        const Path<MetaArena> targetRawPath(arena, options.emitShaderListPath);
        MString targetGenericStorage(arena);
        const MStringView targetGeneric = GenericNativeTextView(targetRawPath.native(), targetGenericStorage);
        if(!__hidden_compile::IsRepresentableDepfilePath(targetGeneric)){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: depfile target '{}' cannot be represented safely"), ConvertString(options.emitShaderListPath));
            return false;
        }
        AppendDepfileEscapedPath(targetGeneric, outDep);
        outDep.push_back(':');

        MStringMap<u8> seenDepPaths(arena);
        MVector<MString> allDepPaths(arena);
        const auto recordDepPath = [&](const MStringView depText) -> b8{
            if(depText.empty())
                return true;
            if(!__hidden_compile::IsRepresentableDepfilePath(depText))
                return false;
            if(seenDepPaths.find(depText) == seenDepPaths.end()){
                seenDepPaths.emplace(MString(depText.data(), depText.size(), arena), 1u);
                allDepPaths.emplace_back(depText.data(), depText.size(), arena);
            }
            return true;
        };

        for(usize i = 0u; i < options.inputs.size(); ++i){
            const MStringView rawInput(options.inputs[i].data(), options.inputs[i].size());
            const Path<MetaArena> inputPath(arena, rawInput);
            MString inputGenericStorage(arena);
            const MStringView inputGeneric = GenericNativeTextView(inputPath.native(), inputGenericStorage);
            if(!recordDepPath(inputGeneric)){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: depfile path for '{}' cannot be represented safely"), ConvertString(rawInput));
                return false;
            }
        }
        for(const __hidden_compile::ShaderListWorkerSlot& slot : shaderSlots){
            for(const MString& depPath : slot.resolvedIncludedFiles){
                const MStringView depView(depPath.data(), depPath.size());
                if(!recordDepPath(depView)){
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: included dependency path '{}' cannot be represented safely"), ConvertString(depView));
                    return false;
                }
            }
        }
        MVector<MStringView> sortedDepViews(arena);
        sortedDepViews.reserve(allDepPaths.size());
        for(const MString& s : allDepPaths)
            sortedDepViews.push_back(MStringView(s.data(), s.size()));
        std::sort(sortedDepViews.begin(), sortedDepViews.end());
        for(const MStringView depView : sortedDepViews){
            outDep.push_back(' ');
            AppendDepfileEscapedPath(depView, outDep);
        }
        outDep.push_back('\n');
        return true;
    };

    if(!hasNormalCompile){
        MString shaderMetadataDepContent(arena);
        if(!appendShaderListDepRule(shaderMetadataDepContent))
            return false;

        if(!ensureOptionalParentDir(emitShaderListOutPath, options.emitShaderListPath, FOUNDATION_TEXT("output")))
            return false;
        if(!ensureOptionalParentDir(depfileOutPath, options.depfilePath, FOUNDATION_TEXT("depfile")))
            return false;

        MVector<AdhdStagedOutput> stagedOutputs(arena);
        stagedOutputs.emplace_back(Move(emitShaderListOutPath), emittedShaderList, options.emitShaderListPath, AdhdOutputKind::ShaderList);
        if(!options.depfilePath.empty())
            stagedOutputs.emplace_back(Move(depfileOutPath), shaderMetadataDepContent, options.depfilePath, AdhdOutputKind::Depfile);

        AdhdOutputTransaction transaction(arena, stagedOutputs);
        return transaction.publish();
    }

    MString combinedDepContent(arena);
    if(!appendShaderListDepRule(combinedDepContent))
        return false;
    MString emittedCppExterns(arena);
    MString emittedSlangExterns(arena);
    MVector<MString> generatedHeaders(arena);
    MVector<MString> generatedSources(arena);
    MVector<MString> generatedSlangs(arena);
    generatedHeaders.reserve(options.inputs.size());
    generatedSources.reserve(options.inputs.size());
    generatedSlangs.reserve(options.inputs.size());

    __hidden_compile::NamespaceMap namespaceMap(0, __hidden_compile::NamespacePathHash(), __hidden_compile::NamespacePathEqual(), arena);
    const __hidden_compile::NamespaceMap* activeNamespaceMap = nullptr;
    if(!options.namespaceMapPath.empty()){
        if(!__hidden_compile::LoadNamespaceMap(options.namespaceMapPath, arena, namespaceMap))
            return false;
        activeNamespaceMap = &namespaceMap;
    }

    HashSet<
        MString,
        MetaArena,
        __hidden_compile::NamespacePathHash,
        __hidden_compile::NamespacePathEqual
    > checkedIncludeKeys(0, __hidden_compile::NamespacePathHash(), __hidden_compile::NamespacePathEqual(), arena);

    const auto registerAndValidateSlangOutput = [&](const usize inputIndex, const MStringView inputView, const MString& generatedSlang) -> b8{
        if(options.noEmitSlang || generatedSlang.empty())
            return true;
        Path<MetaArena> slangOutPath = outDir / Path<MetaArena>(arena, Adhd::Compiler::DeriveSlangFilename(inputView, arena));
        auto absoluteSlang = ResolveComparisonPath(slangOutPath);
        if(!absoluteSlang){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: failed to resolve slang path for '{}': {}"), ConvertString(inputView), ConvertString(absoluteSlang.error().message()));
            return false;
        }
        if(!conflictIndex.addOutput(*absoluteSlang))
            return false;
        slangOutPaths[inputIndex] = Move(slangOutPath);
        resolvedSlangOutPaths[inputIndex] = Move(*absoluteSlang);
        return true;
    };

    const auto validateAndAppendDepfile = [&](const usize inputIndex, const Path<MetaArena>& inputPath, const MStringView inputView, const b8 hasSlangOutput, const Span<const MString> resolvedIncludedFiles) -> b8{
        for(const MString& includePath : resolvedIncludedFiles){
            const MStringView includeKeyView(includePath.data(), includePath.size());
            if(checkedIncludeKeys.find(includeKeyView) != checkedIncludeKeys.end())
                continue;
            const auto include = ResolveComparisonPath(Path<MetaArena>(arena, includePath));
            if(!include){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: failed to resolve included path '{}': {}"), ConvertString(includePath), ConvertString(include.error().message()));
                return false;
            }
            if(conflictIndex.conflictsWithOutputs(*include))
                return false;
            checkedIncludeKeys.emplace(includePath.data(), includePath.size(), arena);
        }

        if(!options.depfilePath.empty()){
            MString headerGenericStorage(arena);
            MString sourceGenericStorage(arena);
            MString slangGenericStorage(arena);
            MString inputGenericStorage(arena);
            const MStringView headerGeneric = GenericNativeTextView(headerOutPaths[inputIndex].native(), headerGenericStorage);
            const MStringView sourceGeneric = GenericNativeTextView(sourceOutPaths[inputIndex].native(), sourceGenericStorage);
            const MStringView slangGeneric = hasSlangOutput ? GenericNativeTextView(slangOutPaths[inputIndex].native(), slangGenericStorage) : MStringView{};
            const MStringView inputGeneric = GenericNativeTextView(inputPath.native(), inputGenericStorage);
            if(
                !__hidden_compile::IsRepresentableDepfilePath(headerGeneric)
                || !__hidden_compile::IsRepresentableDepfilePath(sourceGeneric)
                || (hasSlangOutput && !__hidden_compile::IsRepresentableDepfilePath(slangGeneric))
                || !__hidden_compile::IsRepresentableDepfilePath(inputGeneric)
            ){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: depfile path for '{}' cannot be represented safely"), ConvertString(inputView));
                return false;
            }
            for(const MString& depPath : resolvedIncludedFiles){
                if(!__hidden_compile::IsRepresentableDepfilePath(depPath)){
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: included dependency path for '{}' cannot be represented safely"), ConvertString(inputView));
                    return false;
                }
            }

            AppendDepfileEscapedPath(headerGeneric, combinedDepContent);
            combinedDepContent.push_back(' ');
            AppendDepfileEscapedPath(sourceGeneric, combinedDepContent);
            if(hasSlangOutput){
                combinedDepContent.push_back(' ');
                AppendDepfileEscapedPath(slangGeneric, combinedDepContent);
            }
            combinedDepContent.append(": ");
            AppendDepfileEscapedPath(inputGeneric, combinedDepContent);
            for(const MString& depPath : resolvedIncludedFiles){
                combinedDepContent.push_back(' ');
                AppendDepfileEscapedPath(depPath, combinedDepContent);
            }
            combinedDepContent.push_back('\n');
        }
        return true;
    };

    if(options.inputs.size() <= 1u){
        for(usize inputIndex = 0u; inputIndex < options.inputs.size(); ++inputIndex){
            const MStringView inputView(options.inputs[inputIndex].data(), options.inputs[inputIndex].size());
            const Path<MetaArena> inputPath(arena, inputView);
            MVector<__hidden_compile::IncludeResolveError> localResolverErrors(arena);
            __hidden_compile::CompiledAdhdOutput result(arena);
            b8 readFailed = false;
            const b8 ok = __hidden_compile::CompileSingleAdhdInput(
                options,
                inputPaths[inputIndex],
                inputView,
                resolvedIncludeDirs,
                activeNamespaceMap,
                includeCache,
                arena,
                &localResolverErrors,
                options.emitCppExternsPath.empty() ? nullptr : &emittedCppExterns,
                options.emitSlangExternsPath.empty() ? nullptr : &emittedSlangExterns,
                result,
                readFailed
            );
            if(readFailed){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: failed to read input file '{}'"), ConvertString(inputView));
                return false;
            }
            for(const __hidden_compile::IncludeResolveError& rErr : localResolverErrors)
                __hidden_compile::EmitIncludeResolveError(rErr);
            if(!ok){
                for(const ParseError& err : result.errors)
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("{}:{}:{}: error: {}"), ConvertString(inputView), err.line, err.column, ConvertString(err.message));
                return false;
            }

            if(!registerAndValidateSlangOutput(inputIndex, inputView, result.generatedSlang))
                return false;
            if(!validateAndAppendDepfile(inputIndex, inputPath, inputView, !options.noEmitSlang && !result.generatedSlang.empty(), result.resolvedIncludedFiles))
                return false;
            generatedHeaders.push_back(Move(result.generatedHeader));
            generatedSources.push_back(Move(result.generatedSource));
            generatedSlangs.push_back(Move(result.generatedSlang));
        }
    }
    else{
        if(const MStringView preludeError = Adhd::BuiltinPreludeLoadError(); !preludeError.empty()){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: {}"), ConvertString(preludeError));
            return false;
        }

        const usize inputCount = options.inputs.size();
        MVector<__hidden_compile::CompileWorkerSlot> slots(arena);
        slots.reserve(inputCount);
        for(usize i = 0u; i < inputCount; ++i)
            slots.emplace_back(arena);

        Atomic<usize> nextIndex{ 0u };
        Futex slotMutex;

        const auto runWorker = [&](){
            for(;;){
                const usize inputIndex = nextIndex.fetch_add(1u, MemoryOrder::relaxed);
                if(inputIndex >= inputCount)
                    break;

                MetaArena fileArena(__hidden_compile::s_CompileWorkerArena);
                const MString& inputPathText = options.inputs[inputIndex];
                const MStringView inputView(inputPathText.data(), inputPathText.size());
                const Path<MetaArena> workerResolvedInput(fileArena, inputPaths[inputIndex].native());
                MVector<__hidden_compile::IncludeResolveError> localResolverErrors(fileArena);

                __hidden_compile::CompiledAdhdOutput result(fileArena);
                b8 readFailed = false;
                const b8 ok = __hidden_compile::CompileSingleAdhdInput(
                    options,
                    workerResolvedInput,
                    inputView,
                    resolvedIncludeDirs,
                    activeNamespaceMap,
                    includeCache,
                    fileArena,
                    &localResolverErrors,
                    nullptr,
                    nullptr,
                    result,
                    readFailed
                );

                ScopedLock<Futex> lock(slotMutex);
                __hidden_compile::CompileWorkerSlot& slot = slots[inputIndex];
                slot.ok = ok;
                slot.readFailed = readFailed;
                for(const __hidden_compile::IncludeResolveError& rErr : localResolverErrors){
                    __hidden_compile::IncludeResolveError copied(arena);
                    copied.kind = rErr.kind;
                    copied.pathText.assign(rErr.pathText.data(), rErr.pathText.size());
                    copied.auxText.assign(rErr.auxText.data(), rErr.auxText.size());
                    copied.error = rErr.error;
                    slot.resolverErrors.push_back(Move(copied));
                }
                if(readFailed)
                    continue;
                if(!ok){
                    slot.parseErrors.reserve(result.errors.size());
                    for(const ParseError& err : result.errors){
                        ParseError copied{
                            err.line,
                            err.column,
                            MString(err.message.data(), err.message.size(), arena)
                        };
                        slot.parseErrors.push_back(Move(copied));
                    }
                    continue;
                }
                slot.resolvedIncludedFiles.reserve(result.resolvedIncludedFiles.size());
                for(const MString& dep : result.resolvedIncludedFiles)
                    slot.resolvedIncludedFiles.emplace_back(dep.data(), dep.size(), arena);
                slot.generatedHeader.assign(result.generatedHeader.data(), result.generatedHeader.size());
                slot.generatedSource.assign(result.generatedSource.data(), result.generatedSource.size());
                slot.generatedSlang.assign(result.generatedSlang.data(), result.generatedSlang.size());
            }
        };

        const usize hwThreads = static_cast<usize>(Thread::hardware_concurrency());
        const usize workerCount = Min(inputCount, Max<usize>(1u, hwThreads > 0u ? hwThreads : 4u));
        {
            MVector<JoiningThread> threads(arena);
            threads.reserve(workerCount > 1u ? workerCount - 1u : 0u);
            for(usize w = 1u; w < workerCount; ++w)
                threads.emplace_back(runWorker);
            runWorker();
        }

        for(usize inputIndex = 0u; inputIndex < inputCount; ++inputIndex){
            const MString& inputPathText = options.inputs[inputIndex];
            const MStringView inputView = inputPathText;
            const Path<MetaArena> inputPath(arena, inputView);
            __hidden_compile::CompileWorkerSlot& slot = slots[inputIndex];

            if(slot.readFailed){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: failed to read input file '{}'"), ConvertString(inputView));
                return false;
            }
            for(const __hidden_compile::IncludeResolveError& rErr : slot.resolverErrors)
                __hidden_compile::EmitIncludeResolveError(rErr);
            if(!slot.ok){
                for(const ParseError& err : slot.parseErrors)
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("{}:{}:{}: error: {}"), ConvertString(inputView), err.line, err.column, ConvertString(err.message));
                return false;
            }
            if(!registerAndValidateSlangOutput(inputIndex, inputView, slot.generatedSlang))
                return false;
            if(!validateAndAppendDepfile(inputIndex, inputPath, inputView, !options.noEmitSlang && !slot.generatedSlang.empty(), slot.resolvedIncludedFiles))
                return false;
            generatedHeaders.push_back(Move(slot.generatedHeader));
            generatedSources.push_back(Move(slot.generatedSource));
            generatedSlangs.push_back(Move(slot.generatedSlang));
        }
    }

    if(!EnsureDirectories(outDir)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: failed to create output directory '{}'"), ConvertString(options.outputDirectory));
        return false;
    }
    if(!ensureOptionalParentDir(emitCppExternsOutPath, options.emitCppExternsPath, FOUNDATION_TEXT("output")))
        return false;
    if(!ensureOptionalParentDir(emitSlangExternsOutPath, options.emitSlangExternsPath, FOUNDATION_TEXT("output")))
        return false;
    if(!ensureOptionalParentDir(emitShaderListOutPath, options.emitShaderListPath, FOUNDATION_TEXT("output")))
        return false;
    if(!ensureOptionalParentDir(depfileOutPath, options.depfilePath, FOUNDATION_TEXT("depfile")))
        return false;

    MVector<AdhdStagedOutput> stagedOutputs(arena);
    stagedOutputs.reserve(expectedOutputCount);
    for(usize i = 0u; i < options.inputs.size(); ++i){
        const MStringView inputLabel(options.inputs[i].data(), options.inputs[i].size());
        stagedOutputs.emplace_back(Move(resolvedHeaderOutPaths[i]), generatedHeaders[i], inputLabel, AdhdOutputKind::GeneratedFile);
        stagedOutputs.emplace_back(Move(resolvedSourceOutPaths[i]), generatedSources[i], inputLabel, AdhdOutputKind::GeneratedFile);
        if(!options.noEmitSlang && !generatedSlangs[i].empty())
            stagedOutputs.emplace_back(Move(resolvedSlangOutPaths[i]), generatedSlangs[i], inputLabel, AdhdOutputKind::GeneratedFile);
    }
    if(!options.emitCppExternsPath.empty())
        stagedOutputs.emplace_back(Move(emitCppExternsOutPath), emittedCppExterns, options.emitCppExternsPath, AdhdOutputKind::CppExterns);
    if(!options.emitSlangExternsPath.empty())
        stagedOutputs.emplace_back(Move(emitSlangExternsOutPath), emittedSlangExterns, options.emitSlangExternsPath, AdhdOutputKind::SlangExterns);
    if(hasEmitShaderList)
        stagedOutputs.emplace_back(Move(emitShaderListOutPath), emittedShaderList, options.emitShaderListPath, AdhdOutputKind::ShaderList);
    if(!options.depfilePath.empty())
        stagedOutputs.emplace_back(Move(depfileOutPath), combinedDepContent, options.depfilePath, AdhdOutputKind::Depfile);

    AdhdOutputTransaction transaction(arena, stagedOutputs);
    return transaction.publish();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_COMPILER_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


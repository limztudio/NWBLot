// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(NWB_COOK)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "script_nickname_index.h"

#include <core/common/log.h>
#include <core/metascript/lexer.h>

#include <global/algorithm.h>
#include <global/filesystem/operations.h>
#include <global/sync.h>
#include <global/text_utils.h>

#if defined(FOUNDATION_PLATFORM_WINDOWS)
#include <windows.h>
#else
#include <sys/stat.h>
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_script_nickname_index{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr AStringView s_ReservedNicknames[] = {
    "asset_bunch",
    "metadata",
    "scene",
    "entity",
    "project",
    "logic_component",
    "subsystem",
};

inline constexpr Name s_ReservedNicknameNames[] = {
    Name("asset_bunch"),
    Name("metadata"),
    Name("scene"),
    Name("entity"),
    Name("project"),
    Name("logic_component"),
    Name("subsystem"),
};


[[nodiscard]] inline b8 IsAsciiAlpha(const char ch)noexcept{
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

[[nodiscard]] inline b8 IsAsciiDigit(const char ch)noexcept{
    return ch >= '0' && ch <= '9';
}

[[nodiscard]] inline b8 IsAsciiIdentStart(const char ch)noexcept{
    return IsAsciiAlpha(ch) || ch == '_';
}

[[nodiscard]] inline b8 IsAsciiIdentChar(const char ch)noexcept{
    return IsAsciiAlpha(ch) || IsAsciiDigit(ch) || ch == '_';
}

template<typename ArenaT>
[[nodiscard]] inline b8 QueryDiskFileStamp(const ::Path<ArenaT>& diskPath, u64& outSize, u64& outMtimeLow, u64& outMtimeHigh)noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    WIN32_FILE_ATTRIBUTE_DATA attrData{};
    if(!::GetFileAttributesExW(diskPath.c_str(), GetFileExInfoStandard, &attrData))
        return false;
    if((attrData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u)
        return false;
    outSize = (static_cast<u64>(attrData.nFileSizeHigh) << 32u) | static_cast<u64>(attrData.nFileSizeLow);
    outMtimeLow = static_cast<u64>(attrData.ftLastWriteTime.dwLowDateTime);
    outMtimeHigh = static_cast<u64>(attrData.ftLastWriteTime.dwHighDateTime);
    return true;
#else
    struct stat status{};
    if(::stat(diskPath.c_str(), &status) != 0 || S_ISDIR(status.st_mode))
        return false;
    outSize = static_cast<u64>(status.st_size);
    outMtimeLow = static_cast<u64>(status.st_mtime);
#if defined(__APPLE__)
    outMtimeHigh = static_cast<u64>(status.st_mtimespec.tv_nsec);
#elif defined(_POSIX_C_SOURCE) && _POSIX_C_SOURCE >= 200809L
    outMtimeHigh = static_cast<u64>(status.st_mtim.tv_nsec);
#else
    outMtimeHigh = 0u;
#endif
    return true;
#endif
}

struct CachedScriptFileEntry final{
    AssetString canonicalKey;
    Path diskPath;
    u64 fileSize = 0u;
    u64 mtimeLow = 0u;
    u64 mtimeHigh = 0u;
    b8 hasLogic = false;
    AssetString logicNickname;
    Name logicNicknameName = s_NameNone;
    AssetString logicError;
    b8 hasSubsystem = false;
    AssetString subsystemNickname;
    Name subsystemNicknameName = s_NameNone;
    AssetString subsystemError;

    explicit CachedScriptFileEntry(AssetArena& arena)noexcept
        : canonicalKey(arena)
        , diskPath(arena)
        , logicNickname(arena)
        , logicError(arena)
        , subsystemNickname(arena)
        , subsystemError(arena)
    {}
};

static void SetPendingAttrError(AssetString& target, const AStringView message){
    if(target.empty())
        target.assign(message);
}

static void ScanScriptSource(
    const AStringView source,
    AssetArena& arena,
    b8& outHasLogic,
    AssetString& outLogicNickname,
    AssetString& outLogicError,
    b8& outHasSubsystem,
    AssetString& outSubsystemNickname,
    AssetString& outSubsystemError
){
    using namespace Core::Metascript;

    outHasLogic = false;
    outLogicNickname.clear();
    outLogicError.clear();
    outHasSubsystem = false;
    outSubsystemNickname.clear();
    outSubsystemError.clear();

    Lexer lexer(MStringView(source.data(), source.size()));
    u32 braceDepth = 0u;

    b8 pendingHasLogic = false;
    b8 pendingLogicError = false;
    AStringView pendingLogicErrorMsg{};
    MStringView pendingLogicName;
    b8 pendingHasSubsystem = false;
    b8 pendingSubsystemError = false;
    AStringView pendingSubsystemErrorMsg{};
    MStringView pendingSubsystemName;

    const auto clearPending = [&]()noexcept{
        pendingHasLogic = false;
        pendingLogicError = false;
        pendingLogicErrorMsg = {};
        pendingLogicName = {};
        pendingHasSubsystem = false;
        pendingSubsystemError = false;
        pendingSubsystemErrorMsg = {};
        pendingSubsystemName = {};
    };

    const auto recordPendingError = [&](AssetString& errOut, b8& hasFlag, const AStringView msg){
        hasFlag = true;
        SetPendingAttrError(errOut, msg);
    };

    const auto parseAttributeList = [&](){
        u32 parenDepth = 0u;
        u32 bracketDepth = 1u;

        b8 expectAttrName = true;
        MStringView currentAttrName;
        b8 inAttrArgs = false;
        u32 attrArgCount = 0u;
        b8 attrSawNamedArg = false;
        b8 attrFirstArgIsString = false;
        MStringView attrFirstArgText;

        const auto finishCurrentAttr = [&](){
            if(currentAttrName == "logic"){
                if(pendingHasLogic || pendingLogicError){
                    pendingLogicError = true;
                    if(pendingLogicErrorMsg.empty())
                        pendingLogicErrorMsg = "duplicate '[logic(...)]' attribute on class";
                }
                else if(attrArgCount != 1u || attrSawNamedArg || !attrFirstArgIsString || attrFirstArgText.empty()){
                    pendingLogicError = true;
                    pendingLogicErrorMsg = "'[logic(\"nickname\")]' requires a single non-empty string literal nickname";
                }
                else{
                    pendingHasLogic = true;
                    pendingLogicName = attrFirstArgText;
                }
            }
            else if(currentAttrName == "subsystem"){
                if(pendingHasSubsystem || pendingSubsystemError){
                    pendingSubsystemError = true;
                    if(pendingSubsystemErrorMsg.empty())
                        pendingSubsystemErrorMsg = "duplicate '[subsystem(...)]' attribute on class";
                }
                else if(attrArgCount != 1u || attrSawNamedArg || !attrFirstArgIsString || attrFirstArgText.empty()){
                    pendingSubsystemError = true;
                    pendingSubsystemErrorMsg = "'[subsystem(\"nickname\")]' requires a single non-empty string literal nickname";
                }
                else{
                    pendingHasSubsystem = true;
                    pendingSubsystemName = attrFirstArgText;
                }
            }
            currentAttrName = {};
            inAttrArgs = false;
            attrArgCount = 0u;
            attrSawNamedArg = false;
            attrFirstArgIsString = false;
            attrFirstArgText = {};
        };

        while(bracketDepth > 0u){
            const Token tok = lexer.next();
            if(tok.type == TokenType::EndOfFile || tok.type == TokenType::Error)
                break;

            if(inAttrArgs){
                if(tok.type == TokenType::LeftParen){
                    ++parenDepth;
                    continue;
                }
                if(tok.type == TokenType::RightParen){
                    if(parenDepth > 0u){
                        --parenDepth;
                    }
                    else{
                        inAttrArgs = false;
                    }
                    continue;
                }
                if(parenDepth == 0u){
                    if(tok.type == TokenType::Comma){
                        ++attrArgCount;
                        continue;
                    }
                    if(tok.type == TokenType::Equal){
                        attrSawNamedArg = true;
                        continue;
                    }
                    if(attrArgCount == 0u){
                        attrArgCount = 1u;
                        if(tok.type == TokenType::StringLiteral){
                            attrFirstArgIsString = true;
                            attrFirstArgText = tok.text;
                        }
                        else{
                            attrFirstArgIsString = false;
                        }
                    }
                    else if(attrArgCount == 1u){
                        attrFirstArgIsString = false;
                    }
                }
                continue;
            }

            if(tok.type == TokenType::LeftBracket){
                ++bracketDepth;
                continue;
            }
            if(tok.type == TokenType::RightBracket){
                --bracketDepth;
                if(bracketDepth == 0u)
                    finishCurrentAttr();
                continue;
            }
            if(bracketDepth == 1u){
                if(tok.type == TokenType::Comma){
                    finishCurrentAttr();
                    expectAttrName = true;
                    continue;
                }
                if(tok.type == TokenType::LeftParen && !currentAttrName.empty()){
                    inAttrArgs = true;
                    parenDepth = 0u;
                    attrArgCount = 0u;
                    attrSawNamedArg = false;
                    attrFirstArgIsString = false;
                    attrFirstArgText = {};
                    continue;
                }
                if(expectAttrName && tok.type == TokenType::Identifier){
                    currentAttrName = tok.text;
                    expectAttrName = false;
                }
            }
        }
    };

    b8 sawExternBeforeClass = false;
    for(;;){
        const Token tok = lexer.next();
        if(tok.type == TokenType::EndOfFile || tok.type == TokenType::Error)
            break;

        if(tok.type == TokenType::LeftBrace){
            ++braceDepth;
            clearPending();
            sawExternBeforeClass = false;
            continue;
        }
        if(tok.type == TokenType::RightBrace){
            if(braceDepth > 0u)
                --braceDepth;
            clearPending();
            sawExternBeforeClass = false;
            continue;
        }
        if(braceDepth != 0u)
            continue;

        if(tok.type == TokenType::LeftBracket){
            parseAttributeList();
            sawExternBeforeClass = false;
            continue;
        }
        if(tok.type == TokenType::Identifier && tok.text == "extern"){
            sawExternBeforeClass = true;
            continue;
        }
        if(tok.type == TokenType::Identifier && tok.text == "class"){
            if(!sawExternBeforeClass){
                if(pendingLogicError){
                    recordPendingError(outLogicError, outHasLogic, pendingLogicErrorMsg.empty() ? "invalid '[logic(\"...\")]' attribute" : pendingLogicErrorMsg);
                }
                else if(pendingHasLogic){
                    if(outHasLogic){
                        SetPendingAttrError(outLogicError, "at most one '[logic(\"...\")]' class is allowed per .adhd file");
                    }
                    else if(!IsValidScriptNickname(AStringView(pendingLogicName.data(), pendingLogicName.size()))){
                        outHasLogic = true;
                        SetPendingAttrError(outLogicError, "invalid '[logic(\"...\")]' nickname");
                    }
                    else{
                        outHasLogic = true;
                        outLogicNickname.assign(pendingLogicName.data(), pendingLogicName.size());
                    }
                }
                if(pendingSubsystemError){
                    recordPendingError(outSubsystemError, outHasSubsystem, pendingSubsystemErrorMsg.empty() ? "invalid '[subsystem(\"...\")]' attribute" : pendingSubsystemErrorMsg);
                }
                else if(pendingHasSubsystem){
                    if(outHasSubsystem){
                        SetPendingAttrError(outSubsystemError, "at most one '[subsystem(\"...\")]' class is allowed per .adhd file");
                    }
                    else if(!IsValidScriptNickname(AStringView(pendingSubsystemName.data(), pendingSubsystemName.size()))){
                        outHasSubsystem = true;
                        SetPendingAttrError(outSubsystemError, "invalid '[subsystem(\"...\")]' nickname");
                    }
                    else{
                        outHasSubsystem = true;
                        outSubsystemNickname.assign(pendingSubsystemName.data(), pendingSubsystemName.size());
                    }
                }
            }
            clearPending();
            sawExternBeforeClass = false;
            continue;
        }

        clearPending();
        sawExternBeforeClass = false;
    }

    (void)arena;
}

class ScriptNicknameCache final : NoCopy{
public:
    ScriptNicknameCache()noexcept
        : m_arena(Name("core/assets/script_nickname_cache"))
        , m_entries(m_arena)
    {}

    const CachedScriptFileEntry& loadOrRefreshLocked(const AStringView canonicalKey, const ::Path<ScratchArena>& diskPath, const u64 fileSize, const u64 mtimeLow, const u64 mtimeHigh){
        for(CachedScriptFileEntry& entry : m_entries){
            if(AStringView(entry.canonicalKey) == canonicalKey){
                if(entry.fileSize == fileSize && entry.mtimeLow == mtimeLow && entry.mtimeHigh == mtimeHigh)
                    return entry;
                refreshEntry(entry, diskPath, fileSize, mtimeLow, mtimeHigh);
                return entry;
            }
        }
        CachedScriptFileEntry& created = m_entries.emplace_back(m_arena);
        created.canonicalKey.assign(canonicalKey);
        created.diskPath = Path(m_arena, diskPath);
        refreshEntry(created, diskPath, fileSize, mtimeLow, mtimeHigh);
        return created;
    }

    Futex& mutex()noexcept{ return m_mutex; }


private:
    void refreshEntry(CachedScriptFileEntry& entry, const ::Path<ScratchArena>& diskPath, const u64 fileSize, const u64 mtimeLow, const u64 mtimeHigh){
        entry.fileSize = fileSize;
        entry.mtimeLow = mtimeLow;
        entry.mtimeHigh = mtimeHigh;
        entry.hasLogic = false;
        entry.logicNickname.clear();
        entry.logicNicknameName = s_NameNone;
        entry.logicError.clear();
        entry.hasSubsystem = false;
        entry.subsystemNickname.clear();
        entry.subsystemNicknameName = s_NameNone;
        entry.subsystemError.clear();

        ScratchArena scratch(Name("ScriptNicknameCache::refreshEntry"));
        ::Path<ScratchArena> scratchPath(scratch, diskPath);
        ScratchString sourceText(scratch);
        if(!ReadTextFile(scratchPath, sourceText)){
            entry.logicError.assign("failed to read script file");
            entry.subsystemError.assign("failed to read script file");
            return;
        }
        ScanScriptSource(
            AStringView(sourceText.data(), sourceText.size()),
            m_arena,
            entry.hasLogic,
            entry.logicNickname,
            entry.logicError,
            entry.hasSubsystem,
            entry.subsystemNickname,
            entry.subsystemError
        );
        if(entry.hasLogic && entry.logicError.empty() && !entry.logicNickname.empty()){
            if(const auto parsed = Name::FromText(AStringView(entry.logicNickname)))
                entry.logicNicknameName = *parsed;
        }
        if(entry.hasSubsystem && entry.subsystemError.empty() && !entry.subsystemNickname.empty()){
            if(const auto parsed = Name::FromText(AStringView(entry.subsystemNickname)))
                entry.subsystemNicknameName = *parsed;
        }
    }


private:
    Futex m_mutex;
    AssetArena m_arena;
    Vector<CachedScriptFileEntry, AssetArena> m_entries;
};

[[nodiscard]] ScriptNicknameCache& GetScriptNicknameCache()noexcept{
    static ScriptNicknameCache s_Cache;
    return s_Cache;
}

struct DiscoveredScriptEntry final{
    ScratchString canonicalKey;
    ::Path<ScratchArena> diskPath;
    u64 fileSize = 0u;
    u64 mtimeLow = 0u;
    u64 mtimeHigh = 0u;

    explicit DiscoveredScriptEntry(ScratchArena& arena)noexcept
        : canonicalKey(arena)
        , diskPath(arena)
    {}
};

static void CollectScriptFiles(const Span<const ResolvedAssetRoot> roots, ScratchArena& scratchArena, Vector<DiscoveredScriptEntry, ScratchArena>& outFiles){
    for(const ResolvedAssetRoot& root : roots){
        if(root.path.empty())
            continue;
        const ::Path<ScratchArena> scratchRoot(scratchArena, root.path);
        const auto isDir = IsDirectory(scratchRoot);
        if(!isDir || !*isDir)
            continue;
        const auto entries = RecursiveDirectoryIterator<ScratchArena>::Create(scratchRoot);
        if(!entries)
            continue;
        for(const auto& dirEntry : *entries){
            const auto isRegular = dirEntry.isRegularFile();
            if(!isRegular || !*isRegular)
                continue;
            const ::Path<ScratchArena>& filePath = dirEntry.path();
            const auto ext = filePath.extensionView();
            if(!EqualsAsciiIgnoreCase(ext, FOUNDATION_TEXT(".adhd")))
                continue;
            u64 fileSize = 0u;
            u64 mtimeLow = 0u;
            u64 mtimeHigh = 0u;
            if(!QueryDiskFileStamp(filePath, fileSize, mtimeLow, mtimeHigh))
                continue;
            const auto resolvedPath = AbsolutePath(filePath);
            const ::Path<ScratchArena> normalPath = resolvedPath ? resolvedPath->lexicallyNormal() : filePath.lexicallyNormal();
            ScratchString key(scratchArena);
            key = PathToString(scratchArena, normalPath);
            CanonicalizeTextInPlace(key);

            b8 duplicate = false;
            for(const DiscoveredScriptEntry& existing : outFiles){
                if(existing.canonicalKey == key){
                    duplicate = true;
                    break;
                }
            }
            if(duplicate)
                continue;

            DiscoveredScriptEntry& added = outFiles.emplace_back(scratchArena);
            added.canonicalKey = Move(key);
            added.diskPath = normalPath;
            added.fileSize = fileSize;
            added.mtimeLow = mtimeLow;
            added.mtimeHigh = mtimeHigh;
        }
    }

    Sort(outFiles.begin(), outFiles.end(), [](const DiscoveredScriptEntry& lhs, const DiscoveredScriptEntry& rhs)noexcept{
        return lhs.canonicalKey < rhs.canonicalKey;
    });
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 IsValidScriptNickname(const AStringView nickname)noexcept{
    if(nickname.empty() || nickname.size() > 127u)
        return false;
    if(!__hidden_script_nickname_index::IsAsciiIdentStart(nickname[0]))
        return false;
    for(usize i = 1u; i < nickname.size(); ++i){
        if(!__hidden_script_nickname_index::IsAsciiIdentChar(nickname[i]))
            return false;
    }
    for(const AStringView reserved : __hidden_script_nickname_index::s_ReservedNicknames){
        if(nickname == reserved)
            return false;
    }
    return true;
}

b8 IsReservedScriptNicknameName(const Name nickname)noexcept{
    if(!nickname)
        return true;
    for(const Name reserved : __hidden_script_nickname_index::s_ReservedNicknameNames){
        if(nickname == reserved)
            return true;
    }
    return false;
}

Expected<Path> ResolveScriptNicknamePathByName(
    const Span<const ResolvedAssetRoot> roots,
    const ScriptNicknameKind kind,
    const Name nickname,
    AssetArena& arena,
    Alloc::ScratchArena& scratchArena
){
    if(roots.empty() || IsReservedScriptNicknameName(nickname))
        return MakeUnexpected(Failure{});

    Vector<__hidden_script_nickname_index::DiscoveredScriptEntry, ScratchArena> files(scratchArena);
    __hidden_script_nickname_index::CollectScriptFiles(roots, scratchArena, files);
    if(files.empty())
        return MakeUnexpected(Failure{});

    __hidden_script_nickname_index::ScriptNicknameCache& cache = __hidden_script_nickname_index::GetScriptNicknameCache();
    ScopedLock lock(cache.mutex());

    b8 found = false;
    Path matchedPath(arena);
    const AStringView kindLabel = (kind == ScriptNicknameKind::Logic) ? "logic" : "subsystem";

    for(const __hidden_script_nickname_index::DiscoveredScriptEntry& file : files){
        const auto& cached = cache.loadOrRefreshLocked(AStringView(file.canonicalKey), file.diskPath, file.fileSize, file.mtimeLow, file.mtimeHigh);
        const b8 hasKind = (kind == ScriptNicknameKind::Logic) ? cached.hasLogic : cached.hasSubsystem;
        if(!hasKind)
            continue;
        const AssetString& errText = (kind == ScriptNicknameKind::Logic) ? cached.logicError : cached.subsystemError;
        const AssetString& entryNick = (kind == ScriptNicknameKind::Logic) ? cached.logicNickname : cached.subsystemNickname;
        const Name entryName = (kind == ScriptNicknameKind::Logic) ? cached.logicNicknameName : cached.subsystemNicknameName;
        if(!errText.empty()){
            NWB_LOGGER_ERROR(
                FOUNDATION_TEXT("AssetCook: invalid {} script '{}': {}"),
                ConvertString(kindLabel),
                PathToString<tchar>(cached.diskPath),
                ConvertString(AStringView(errText))
            );
            return MakeUnexpected(Failure{});
        }
        if(entryName == nickname){
            if(found){
                NWB_LOGGER_ERROR(
                    FOUNDATION_TEXT("AssetCook: duplicate {} nickname '{}' declared in '{}' and '{}'"),
                    ConvertString(kindLabel),
                    ConvertString(AStringView(entryNick)),
                    PathToString<tchar>(matchedPath),
                    PathToString<tchar>(cached.diskPath)
                );
                return MakeUnexpected(Failure{});
            }
            found = true;
            matchedPath = Path(arena, cached.diskPath);
        }
    }

    if(!found)
        return MakeUnexpected(Failure{});
    return matchedPath;
}

Expected<Path> ResolveScriptNicknamePath(
    const Span<const ResolvedAssetRoot> roots,
    const ScriptNicknameKind kind,
    const AStringView nickname,
    AssetArena& arena,
    Alloc::ScratchArena& scratchArena
){
    if(!IsValidScriptNickname(nickname))
        return MakeUnexpected(Failure{});
    const auto parsed = Name::FromText(nickname);
    if(!parsed)
        return MakeUnexpected(Failure{});
    return ResolveScriptNicknamePathByName(roots, kind, *parsed, arena, scratchArena);
}

b8 HasScriptNicknameByName(
    const Span<const ResolvedAssetRoot> roots,
    const ScriptNicknameKind kind,
    const Name nickname
){
    if(roots.empty() || IsReservedScriptNicknameName(nickname))
        return false;

    ScratchArena scratch(Name("HasScriptNicknameByName"));
    Vector<__hidden_script_nickname_index::DiscoveredScriptEntry, ScratchArena> files(scratch);
    __hidden_script_nickname_index::CollectScriptFiles(roots, scratch, files);
    if(files.empty())
        return false;

    __hidden_script_nickname_index::ScriptNicknameCache& cache = __hidden_script_nickname_index::GetScriptNicknameCache();
    ScopedLock lock(cache.mutex());

    for(const __hidden_script_nickname_index::DiscoveredScriptEntry& file : files){
        const auto& cached = cache.loadOrRefreshLocked(AStringView(file.canonicalKey), file.diskPath, file.fileSize, file.mtimeLow, file.mtimeHigh);
        const b8 hasKind = (kind == ScriptNicknameKind::Logic) ? cached.hasLogic : cached.hasSubsystem;
        if(!hasKind)
            continue;
        const AssetString& errText = (kind == ScriptNicknameKind::Logic) ? cached.logicError : cached.subsystemError;
        const Name entryName = (kind == ScriptNicknameKind::Logic) ? cached.logicNicknameName : cached.subsystemNicknameName;
        if(!errText.empty())
            continue;
        if(entryName == nickname)
            return true;
    }
    return false;
}

b8 HasScriptNickname(
    const Span<const ResolvedAssetRoot> roots,
    const ScriptNicknameKind kind,
    const AStringView nickname
){
    if(!IsValidScriptNickname(nickname))
        return false;
    const auto parsed = Name::FromText(nickname);
    if(!parsed)
        return false;
    return HasScriptNicknameByName(roots, kind, *parsed);
}

b8 ContainsAnyLogicNicknameToken(
    const Span<const ResolvedAssetRoot> logicRoots,
    const AStringView rawText
){
    if(logicRoots.empty() || rawText.empty())
        return false;

    ScratchArena scratch(Name("ContainsAnyLogicNicknameToken"));
    Vector<__hidden_script_nickname_index::DiscoveredScriptEntry, ScratchArena> files(scratch);
    __hidden_script_nickname_index::CollectScriptFiles(logicRoots, scratch, files);
    if(files.empty())
        return false;

    Vector<ScratchString, ScratchArena> nicknames(scratch);
    {
        __hidden_script_nickname_index::ScriptNicknameCache& cache = __hidden_script_nickname_index::GetScriptNicknameCache();
        ScopedLock lock(cache.mutex());
        for(const __hidden_script_nickname_index::DiscoveredScriptEntry& file : files){
            const auto& cached = cache.loadOrRefreshLocked(AStringView(file.canonicalKey), file.diskPath, file.fileSize, file.mtimeLow, file.mtimeHigh);
            if(!cached.hasLogic || !cached.logicError.empty() || cached.logicNickname.empty())
                continue;
            nicknames.emplace_back(AStringView(cached.logicNickname), scratch);
        }
    }
    if(nicknames.empty())
        return false;

    usize i = 0u;
    while(i < rawText.size()){
        if(!__hidden_script_nickname_index::IsAsciiIdentStart(rawText[i])){
            ++i;
            continue;
        }
        const usize start = i++;
        while(i < rawText.size() && __hidden_script_nickname_index::IsAsciiIdentChar(rawText[i]))
            ++i;
        const AStringView token = rawText.substr(start, i - start);
        for(const ScratchString& nick : nicknames){
            if(AStringView(nick) == token)
                return true;
        }
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

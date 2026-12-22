// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(NWB_COOK)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "script_nickname_index.h"

#include <core/common/log.h>
#include <core/metascript/lexer.h>
#include <core/metascript/script_nickname.h>

#include <global/algorithm.h>
#include <global/filesystem/operations.h>
#include <global/sync.h>
#include <global/text_utils.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_script_nickname_index{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr Name s_ReservedNicknameNames[] = {
    Name("asset_bunch"),
    Name("metadata"),
    Name("scene"),
    Name("entity"),
    Name("prefab"),
    Name("project"),
    Name("logic_component"),
    Name("subsystem"),
};

struct ScannedClassAttribute final{
    u32 classIndex = 0u;
    AssetString attributeName;
    b8 validSingleStringArg = false;
    AssetString nickname;
    Name nicknameName = s_NameNone;

    explicit ScannedClassAttribute(AssetArena& arena)noexcept
        : attributeName(arena)
        , nickname(arena)
    {}
};

struct CachedScriptFileEntry final{
    AssetString canonicalKey;
    Path diskPath;
    u64 fileSize = 0u;
    u64 mtimeLow = 0u;
    u64 mtimeHigh = 0u;
    b8 readOk = false;
    Vector<ScannedClassAttribute, AssetArena> classAttributes;

    explicit CachedScriptFileEntry(AssetArena& arena)noexcept
        : canonicalKey(arena)
        , diskPath(arena)
        , classAttributes(arena)
    {}
};

struct PendingScannedAttribute final{
    Core::Metascript::MStringView name;
    b8 validSingleStringArg = false;
    Core::Metascript::MStringView firstArgText;
};

static void ScanScriptSource(
    const AStringView source,
    AssetArena& arena,
    Vector<ScannedClassAttribute, AssetArena>& outAttributes
){
    using namespace Core::Metascript;

    outAttributes.clear();

    Lexer lexer(MStringView(source.data(), source.size()));
    u32 braceDepth = 0u;
    u32 classIndex = 0u;

    Vector<PendingScannedAttribute, AssetArena> pending(arena);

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
            if(!currentAttrName.empty()){
                PendingScannedAttribute entry;
                entry.name = currentAttrName;
                entry.validSingleStringArg = (attrArgCount == 1u && !attrSawNamedArg && attrFirstArgIsString && !attrFirstArgText.empty());
                if(entry.validSingleStringArg)
                    entry.firstArgText = attrFirstArgText;
                pending.push_back(entry);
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
            pending.clear();
            sawExternBeforeClass = false;
            continue;
        }
        if(tok.type == TokenType::RightBrace){
            if(braceDepth > 0u)
                --braceDepth;
            pending.clear();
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
                const u32 currentClassIndex = classIndex++;
                for(const PendingScannedAttribute& attr : pending){
                    ScannedClassAttribute& recorded = outAttributes.emplace_back(arena);
                    recorded.classIndex = currentClassIndex;
                    recorded.attributeName.assign(attr.name.data(), attr.name.size());
                    recorded.validSingleStringArg = attr.validSingleStringArg;
                    if(attr.validSingleStringArg){
                        recorded.nickname.assign(attr.firstArgText.data(), attr.firstArgText.size());
                        if(const auto parsed = Name::FromText(AStringView(recorded.nickname)))
                            recorded.nicknameName = *parsed;
                    }
                }
            }
            pending.clear();
            sawExternBeforeClass = false;
            continue;
        }

        pending.clear();
        sawExternBeforeClass = false;
    }
}

[[nodiscard]] static b8 EvaluateCachedFileAttribute(
    const CachedScriptFileEntry& cached,
    const AStringView attributeName,
    const ScannedClassAttribute*& outMatch,
    AStringView& outError
){
    outMatch = nullptr;
    outError = {};

    if(!cached.readOk){
        outError = "failed to read script file";
        return false;
    }

    for(const ScannedClassAttribute& entry : cached.classAttributes){
        if(AStringView(entry.attributeName) != attributeName)
            continue;
        if(outMatch != nullptr){
            if(outMatch->classIndex == entry.classIndex)
                outError = "duplicate attribute on class";
            else
                outError = "at most one class with this attribute is allowed per .adhd file";
            return false;
        }
        if(!entry.validSingleStringArg){
            outError = "attribute requires a single non-empty string literal nickname";
            return false;
        }
        if(!IsValidScriptNickname(AStringView(entry.nickname))){
            outError = "invalid attribute nickname";
            return false;
        }
        outMatch = &entry;
    }

    return true;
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
        entry.readOk = false;
        entry.classAttributes.clear();

        ScratchArena scratch(Name("ScriptNicknameCache::refreshEntry"));
        ::Path<ScratchArena> scratchPath(scratch, diskPath);
        ScratchString sourceText(scratch);
        if(!ReadTextFile(scratchPath, sourceText))
            return;
        entry.readOk = true;
        ScanScriptSource(
            AStringView(sourceText.data(), sourceText.size()),
            m_arena,
            entry.classAttributes
        );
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

static void CollectScriptFiles(const Span<const Path> roots, ScratchArena& scratchArena, Vector<DiscoveredScriptEntry, ScratchArena>& outFiles){
    for(const Path& rootPath : roots){
        if(rootPath.empty())
            continue;
        const ::Path<ScratchArena> scratchRoot(scratchArena, rootPath);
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
            const Expected<DiskFileStamp> stamp = QueryDiskFileStamp(filePath);
            if(!stamp)
                continue;
            const u64 fileSize = stamp->sizeBytes;
            const u64 mtimeLow = stamp->mtimeLow;
            const u64 mtimeHigh = stamp->mtimeHigh;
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
    return Core::Metascript::IsValidScriptNickname(nickname);
}

b8 IsReservedScriptNicknameName(const Name nickname)noexcept{
    if(!nickname)
        return true;
    for(const Name& reserved : __hidden_script_nickname_index::s_ReservedNicknameNames){
        if(nickname == reserved)
            return true;
    }
    return false;
}

Expected<Path> ResolveAttributedScriptPathByName(
    const Span<const Path> roots,
    const AStringView attributeName,
    const Name nickname,
    AssetArena& arena,
    Alloc::ScratchArena& scratchArena
){
    if(roots.empty() || attributeName.empty() || IsReservedScriptNicknameName(nickname))
        return MakeUnexpected(Failure{});

    Vector<__hidden_script_nickname_index::DiscoveredScriptEntry, ScratchArena> files(scratchArena);
    __hidden_script_nickname_index::CollectScriptFiles(roots, scratchArena, files);
    if(files.empty())
        return MakeUnexpected(Failure{});

    __hidden_script_nickname_index::ScriptNicknameCache& cache = __hidden_script_nickname_index::GetScriptNicknameCache();
    ScopedLock lock(cache.mutex());

    b8 found = false;
    Path matchedPath(arena);

    for(const __hidden_script_nickname_index::DiscoveredScriptEntry& file : files){
        const auto& cached = cache.loadOrRefreshLocked(AStringView(file.canonicalKey), file.diskPath, file.fileSize, file.mtimeLow, file.mtimeHigh);
        const __hidden_script_nickname_index::ScannedClassAttribute* matchedAttr = nullptr;
        AStringView errText{};
        if(!__hidden_script_nickname_index::EvaluateCachedFileAttribute(cached, attributeName, matchedAttr, errText)){
            NWB_LOGGER_ERROR(
                FOUNDATION_TEXT("AssetCook: invalid '[{}]' script '{}': {}"),
                ConvertString(attributeName),
                PathToString<tchar>(cached.diskPath),
                ConvertString(errText)
            );
            return MakeUnexpected(Failure{});
        }
        if(!matchedAttr)
            continue;
        if(matchedAttr->nicknameName == nickname){
            if(found){
                NWB_LOGGER_ERROR(
                    FOUNDATION_TEXT("AssetCook: duplicate '[{}]' nickname '{}' declared in '{}' and '{}'"),
                    ConvertString(attributeName),
                    ConvertString(AStringView(matchedAttr->nickname)),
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

Expected<Vector<Path, AssetArena>> CollectAttributedScriptPaths(
    const Span<const Path> roots,
    const AStringView attributeName,
    AssetArena& arena,
    Alloc::ScratchArena& scratchArena
){
    if(attributeName.empty())
        return MakeUnexpected(Failure{});

    Vector<Path, AssetArena> result(arena);
    if(roots.empty())
        return result;

    Vector<__hidden_script_nickname_index::DiscoveredScriptEntry, ScratchArena> files(scratchArena);
    __hidden_script_nickname_index::CollectScriptFiles(roots, scratchArena, files);
    if(files.empty())
        return result;

    struct SeenNicknameEntry final{
        Name nickname = s_NameNone;
        const Path* diskPath = nullptr;
    };
    Vector<SeenNicknameEntry, ScratchArena> seen(scratchArena);
    seen.reserve(files.size());
    result.reserve(files.size());

    __hidden_script_nickname_index::ScriptNicknameCache& cache = __hidden_script_nickname_index::GetScriptNicknameCache();
    ScopedLock lock(cache.mutex());

    for(const __hidden_script_nickname_index::DiscoveredScriptEntry& file : files){
        const auto& cached = cache.loadOrRefreshLocked(AStringView(file.canonicalKey), file.diskPath, file.fileSize, file.mtimeLow, file.mtimeHigh);
        const __hidden_script_nickname_index::ScannedClassAttribute* matchedAttr = nullptr;
        AStringView errText{};
        if(!__hidden_script_nickname_index::EvaluateCachedFileAttribute(cached, attributeName, matchedAttr, errText)){
            NWB_LOGGER_ERROR(
                FOUNDATION_TEXT("AssetCook: invalid '[{}]' script '{}': {}"),
                ConvertString(attributeName),
                PathToString<tchar>(cached.diskPath),
                ConvertString(errText)
            );
            return MakeUnexpected(Failure{});
        }
        if(!matchedAttr)
            continue;
        for(const SeenNicknameEntry& entry : seen){
            if(entry.nickname == matchedAttr->nicknameName){
                NWB_LOGGER_ERROR(
                    FOUNDATION_TEXT("AssetCook: duplicate '[{}]' nickname '{}' declared in '{}' and '{}'"),
                    ConvertString(attributeName),
                    ConvertString(AStringView(matchedAttr->nickname)),
                    PathToString<tchar>(*entry.diskPath),
                    PathToString<tchar>(cached.diskPath)
                );
                return MakeUnexpected(Failure{});
            }
        }
        seen.push_back(SeenNicknameEntry{ matchedAttr->nicknameName, &cached.diskPath });
        result.emplace_back(arena, cached.diskPath);
    }

    return result;
}

Expected<Path> ResolveAttributedScriptPath(
    const Span<const Path> roots,
    const AStringView attributeName,
    const AStringView nickname,
    AssetArena& arena,
    Alloc::ScratchArena& scratchArena
){
    if(attributeName.empty() || !IsValidScriptNickname(nickname))
        return MakeUnexpected(Failure{});
    const auto parsed = Name::FromText(nickname);
    if(!parsed)
        return MakeUnexpected(Failure{});
    return ResolveAttributedScriptPathByName(roots, attributeName, *parsed, arena, scratchArena);
}

b8 HasAttributedScriptNicknameByName(
    const Span<const Path> roots,
    const AStringView attributeName,
    const Name nickname
){
    if(roots.empty() || attributeName.empty() || IsReservedScriptNicknameName(nickname))
        return false;

    ScratchArena scratch(Name("HasAttributedScriptNicknameByName"));
    Vector<__hidden_script_nickname_index::DiscoveredScriptEntry, ScratchArena> files(scratch);
    __hidden_script_nickname_index::CollectScriptFiles(roots, scratch, files);
    if(files.empty())
        return false;

    __hidden_script_nickname_index::ScriptNicknameCache& cache = __hidden_script_nickname_index::GetScriptNicknameCache();
    ScopedLock lock(cache.mutex());

    for(const __hidden_script_nickname_index::DiscoveredScriptEntry& file : files){
        const auto& cached = cache.loadOrRefreshLocked(AStringView(file.canonicalKey), file.diskPath, file.fileSize, file.mtimeLow, file.mtimeHigh);
        const __hidden_script_nickname_index::ScannedClassAttribute* matchedAttr = nullptr;
        AStringView errText{};
        if(!__hidden_script_nickname_index::EvaluateCachedFileAttribute(cached, attributeName, matchedAttr, errText))
            continue;
        if(matchedAttr && matchedAttr->nicknameName == nickname)
            return true;
    }
    return false;
}

b8 HasAttributedScriptNickname(
    const Span<const Path> roots,
    const AStringView attributeName,
    const AStringView nickname
){
    if(attributeName.empty() || !IsValidScriptNickname(nickname))
        return false;
    const auto parsed = Name::FromText(nickname);
    if(!parsed)
        return false;
    return HasAttributedScriptNicknameByName(roots, attributeName, *parsed);
}

b8 ContainsAnyLogicNicknameToken(
    const Span<const Path> logicRoots,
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
            const __hidden_script_nickname_index::ScannedClassAttribute* matchedAttr = nullptr;
            AStringView errText{};
            if(!__hidden_script_nickname_index::EvaluateCachedFileAttribute(cached, "logic", matchedAttr, errText) || !matchedAttr)
                continue;
            nicknames.emplace_back(AStringView(matchedAttr->nickname), scratch);
        }
    }
    if(nicknames.empty())
        return false;

    usize i = 0u;
    while(i < rawText.size()){
        if(!IsAsciiIdentifierStart(rawText[i])){
            ++i;
            continue;
        }
        const usize start = i++;
        while(i < rawText.size() && IsAsciiIdentifierChar(rawText[i]))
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

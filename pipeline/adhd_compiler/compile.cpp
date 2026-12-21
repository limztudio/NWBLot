// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "compile.h"
#include "output_transaction.h"

#include <core/common/log.h>
#include <core/metascript/adhd/bridge_utils.h>
#include <core/metascript/adhd/sema/type_utils.h>
#include <core/metascript/adhd/shader_metadata.h>
#include <core/metascript/arena_names.h>
#include <core/metascript/preprocessor.h>

#include <global/algorithm.h>
#include <global/atomic.h>
#include <global/filesystem.h>
#include <global/filesystem/path_identity.h>
#include <global/hash_utils.h>
#include <global/numeric_text.h>
#include <global/sync.h>
#include <global/text_trim_parse.h>
#include <global/text_utils.h>
#include <global/thread.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_COMPILER_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_compile{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ParsedDispatchEntryStorage{
    u32 dispatchId = 0u;
    Core::Metascript::MString className;
    Core::Metascript::MString sourceFilePath;


public:
    explicit ParsedDispatchEntryStorage(Core::Metascript::MetaArena& arena)noexcept
        : className(arena)
        , sourceFilePath(arena)
    {}
};

struct ParsedDispatchTableStorage{
    Core::Metascript::MString interfaceName;
    Core::Metascript::MVector<ParsedDispatchEntryStorage> rawEntries;
    Core::Metascript::MVector<Core::Metascript::Adhd::Compiler::InterfaceDispatchEntry> finalEntries;


public:
    explicit ParsedDispatchTableStorage(Core::Metascript::MetaArena& arena)noexcept
        : interfaceName(arena)
        , rawEntries(arena)
        , finalEntries(arena)
    {}
};

struct ParsedProgrammaticInstStorage{
    Core::Metascript::MString targetName;
    Core::Metascript::MVector<Core::Metascript::MString> templateArgs;
    Core::Metascript::MVector<Core::Metascript::MString> extraModulePaths;
    Core::Metascript::MString shaderCustomName;


public:
    explicit ParsedProgrammaticInstStorage(Core::Metascript::MetaArena& arena)noexcept
        : targetName(arena)
        , templateArgs(arena)
        , extraModulePaths(arena)
        , shaderCustomName(arena)
    {}
};

struct ParsedLogicRoot{
    Core::Metascript::MString prefix;
    Core::Metascript::MString canonicalDir;


public:
    explicit ParsedLogicRoot(Core::Metascript::MetaArena& arena)noexcept
        : prefix(arena)
        , canonicalDir(arena)
    {}
};

struct ParsedCliCompilerConfig{
    Core::Metascript::MVector<ParsedDispatchTableStorage> tableStorage;
    Core::Metascript::MVector<Core::Metascript::Adhd::Compiler::InterfaceDispatchTable> tables;
    Core::Metascript::MVector<ParsedProgrammaticInstStorage> instStorage;
    Core::Metascript::MVector<Core::Metascript::Adhd::Compiler::ProgrammaticGpuInstantiation> instantiations;
    Core::Metascript::MVector<Core::Metascript::Adhd::NamespacePreambleConfig> preambles;
    Core::Metascript::MVector<ParsedLogicRoot> logicRoots;
    Core::Metascript::MVector<ParsedLogicRoot> subsystemRoots;


public:
    explicit ParsedCliCompilerConfig(Core::Metascript::MetaArena& arena)noexcept
        : tableStorage(arena)
        , tables(arena)
        , instStorage(arena)
        , instantiations(arena)
        , preambles(arena)
        , logicRoots(arena)
        , subsystemRoots(arena)
    {}
};

[[nodiscard]] static b8 ParseVirtualRootSpecs(
    const Span<const Core::Metascript::MString> rawRoots,
    const Core::Metascript::MStringView flagName,
    Core::Metascript::MetaArena& arena,
    Core::Metascript::MVector<ParsedLogicRoot>& outRoots
){
    using namespace Core::Metascript;
    outRoots.reserve(rawRoots.size());
    for(const MString& rawSpec : rawRoots){
        const MStringView spec = TrimView(MStringView(rawSpec.data(), rawSpec.size()));
        const usize eqPos = spec.find('=');
        if(eqPos == MStringView::npos || eqPos == 0u || eqPos + 1u >= spec.size()){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: invalid {} spec '{}' (expected <prefix>=<directory>)"), ConvertString(flagName), ConvertString(spec));
            return false;
        }
        MStringView prefix = TrimView(spec.substr(0u, eqPos));
        MStringView dirText = TrimView(spec.substr(eqPos + 1u));
        while(!prefix.empty() && prefix.back() == '/')
            prefix.remove_suffix(1u);
        if(prefix.empty() || dirText.empty()){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: empty prefix or directory in {} spec '{}'"), ConvertString(flagName), ConvertString(spec));
            return false;
        }
        const Path<MetaArena> dirPath(arena, dirText);
        const auto resolved = ResolveComparisonPath(dirPath);
        MString canonical = resolved ? PathToGenericString<MChar>(arena, *resolved) : PathToGenericString<MChar>(arena, dirPath);
        while(canonical.size() > 1u && canonical.back() == '/')
            canonical.pop_back();
        ParsedLogicRoot& entry = outRoots.emplace_back(arena);
        entry.prefix.assign(prefix.data(), prefix.size());
        entry.canonicalDir = Move(canonical);
    }
    return true;
}

[[nodiscard]] static Core::Metascript::MString DeriveVirtualPathFromRoots(
    const Core::Metascript::MStringView canonicalInputPath,
    const Span<const ParsedLogicRoot> roots,
    Core::Metascript::MetaArena& arena
){
    using namespace Core::Metascript;
    usize bestDirLen = 0u;
    const ParsedLogicRoot* bestRoot = nullptr;
    for(const ParsedLogicRoot& root : roots){
        const MStringView dirView(root.canonicalDir.data(), root.canonicalDir.size());
        if(dirView.empty() || canonicalInputPath.size() <= dirView.size())
            continue;
        if(!canonicalInputPath.starts_with(dirView))
            continue;
        if(canonicalInputPath[dirView.size()] != '/')
            continue;
        if(dirView.size() > bestDirLen){
            bestDirLen = dirView.size();
            bestRoot = &root;
        }
    }
    if(!bestRoot)
        return MString(arena);
    const MStringView relPath = canonicalInputPath.substr(bestDirLen + 1u);
    MString out(arena);
    out.reserve(bestRoot->prefix.size() + 1u + relPath.size());
    out.append(bestRoot->prefix.data(), bestRoot->prefix.size());
    out.push_back('/');
    out.append(relPath.data(), relPath.size());
    return out;
}

[[nodiscard]] static b8 ParseCliCompilerConfig(
    const Span<const Core::Metascript::MString> dispatchSpecs,
    const Span<const Core::Metascript::MString> instantiateSpecs,
    const Span<const Core::Metascript::MString> preambleSpecs,
    Core::Metascript::MetaArena& arena,
    ParsedCliCompilerConfig& outConfig
){
    using namespace Core::Metascript;

    outConfig.tableStorage.reserve(dispatchSpecs.size());
    for(const MString& rawSpec : dispatchSpecs){
        const MStringView spec = TrimView(MStringView(rawSpec.data(), rawSpec.size()));
        const usize eqPos = spec.find('=');
        if(eqPos == MStringView::npos || eqPos == 0u || eqPos + 1u >= spec.size()){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: invalid --interface-dispatch spec '{}' (expected <Iface>=<id>:<Class>[@<modulePath>])"), ConvertString(spec));
            return false;
        }
        const MStringView ifaceName = TrimView(spec.substr(0u, eqPos));
        const MStringView rhs = TrimView(spec.substr(eqPos + 1u));
        const usize colonPos = rhs.find(':');
        if(ifaceName.empty() || colonPos == MStringView::npos || colonPos == 0u || colonPos + 1u >= rhs.size()){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: invalid --interface-dispatch spec '{}' (expected <Iface>=<id>:<Class>[@<modulePath>])"), ConvertString(spec));
            return false;
        }
        const MStringView idText = TrimView(rhs.substr(0u, colonPos));
        const MStringView classAndPath = TrimView(rhs.substr(colonPos + 1u));
        const auto parsedDispatchId = ParseU64(idText);
        if(!parsedDispatchId || *parsedDispatchId > Limit<u32>::s_Max){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: invalid dispatch ID '{}' in --interface-dispatch spec '{}'"), ConvertString(idText), ConvertString(spec));
            return false;
        }
        const u32 dispatchId = static_cast<u32>(*parsedDispatchId);
        MStringView className = classAndPath;
        MStringView sourceFilePath;
        const usize atPos = classAndPath.find('@');
        if(atPos != MStringView::npos){
            className = TrimView(classAndPath.substr(0u, atPos));
            sourceFilePath = TrimView(classAndPath.substr(atPos + 1u));
            if(sourceFilePath.empty()){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: empty module path after '@' in --interface-dispatch spec '{}'"), ConvertString(spec));
                return false;
            }
        }
        if(className.empty()){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: empty class name in --interface-dispatch spec '{}'"), ConvertString(spec));
            return false;
        }

        ParsedDispatchTableStorage* targetTable = nullptr;
        for(ParsedDispatchTableStorage& existing : outConfig.tableStorage){
            if(MStringView(existing.interfaceName.data(), existing.interfaceName.size()) == ifaceName){
                targetTable = &existing;
                break;
            }
        }
        if(!targetTable){
            outConfig.tableStorage.emplace_back(arena);
            targetTable = &outConfig.tableStorage.back();
            targetTable->interfaceName.assign(ifaceName.data(), ifaceName.size());
        }
        targetTable->rawEntries.emplace_back(arena);
        ParsedDispatchEntryStorage& entry = targetTable->rawEntries.back();
        entry.dispatchId = dispatchId;
        entry.className.assign(className.data(), className.size());
        entry.sourceFilePath.assign(sourceFilePath.data(), sourceFilePath.size());
    }

    outConfig.tables.reserve(outConfig.tableStorage.size());
    for(ParsedDispatchTableStorage& tbl : outConfig.tableStorage){
        tbl.finalEntries.reserve(tbl.rawEntries.size());
        for(const ParsedDispatchEntryStorage& raw : tbl.rawEntries){
            Adhd::Compiler::InterfaceDispatchEntry entry;
            entry.dispatchId = raw.dispatchId;
            entry.className = MStringView(raw.className.data(), raw.className.size());
            entry.sourceFilePath = MStringView(raw.sourceFilePath.data(), raw.sourceFilePath.size());
            tbl.finalEntries.push_back(entry);
        }
        Adhd::Compiler::InterfaceDispatchTable table;
        table.interfaceName = MStringView(tbl.interfaceName.data(), tbl.interfaceName.size());
        table.entries = Span<const Adhd::Compiler::InterfaceDispatchEntry>(tbl.finalEntries.data(), tbl.finalEntries.size());
        outConfig.tables.push_back(table);
    }

    outConfig.instStorage.reserve(instantiateSpecs.size());
    for(const MString& rawSpec : instantiateSpecs){
        const MStringView spec = TrimView(MStringView(rawSpec.data(), rawSpec.size()));
        const usize ltPos = spec.find('<');
        if(ltPos == MStringView::npos || ltPos == 0u){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: invalid --gpu-instantiate spec '{}' (expected <Target><Args>[@<mod>...][=<CustomShaderName>])"), ConvertString(spec));
            return false;
        }
        const MStringView targetName = TrimView(spec.substr(0u, ltPos));
        if(targetName.empty()){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: empty target name in --gpu-instantiate spec '{}'"), ConvertString(spec));
            return false;
        }
        u32 angleDepth = 1u;
        usize gtPos = MStringView::npos;
        for(usize pos = ltPos + 1u; pos < spec.size(); ++pos){
            const MChar ch = spec[pos];
            if(ch == '<')
                ++angleDepth;
            else if(ch == '>'){
                --angleDepth;
                if(angleDepth == 0u){
                    gtPos = pos;
                    break;
                }
            }
        }
        if(gtPos == MStringView::npos){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: unmatched '<' in --gpu-instantiate spec '{}'"), ConvertString(spec));
            return false;
        }
        const MStringView argsInterior = TrimView(spec.substr(ltPos + 1u, gtPos - ltPos - 1u));
        if(argsInterior.empty()){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: empty template argument list in --gpu-instantiate spec '{}'"), ConvertString(spec));
            return false;
        }

        outConfig.instStorage.emplace_back(arena);
        ParsedProgrammaticInstStorage& inst = outConfig.instStorage.back();
        inst.targetName.assign(targetName.data(), targetName.size());

        u32 splitAngleDepth = 0u;
        u32 splitParenDepth = 0u;
        usize segStart = 0u;
        const auto pushArgSlice = [&](const usize endPos) -> b8{
            const MStringView argSlice = TrimView(argsInterior.substr(segStart, endPos - segStart));
            if(argSlice.empty()){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: empty template argument in --gpu-instantiate spec '{}'"), ConvertString(spec));
                return false;
            }
            inst.templateArgs.emplace_back(argSlice.data(), argSlice.size(), arena);
            return true;
        };
        for(usize pos = 0u; pos < argsInterior.size(); ++pos){
            const MChar ch = argsInterior[pos];
            if(ch == '<')
                ++splitAngleDepth;
            else if(ch == '>' && splitAngleDepth > 0u)
                --splitAngleDepth;
            else if(ch == '(')
                ++splitParenDepth;
            else if(ch == ')' && splitParenDepth > 0u)
                --splitParenDepth;
            else if(ch == ',' && splitAngleDepth == 0u && splitParenDepth == 0u){
                if(!pushArgSlice(pos))
                    return false;
                segStart = pos + 1u;
            }
        }
        if(splitAngleDepth != 0u || splitParenDepth != 0u){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: unbalanced brackets/parentheses in --gpu-instantiate spec '{}'"), ConvertString(spec));
            return false;
        }
        if(!pushArgSlice(argsInterior.size()))
            return false;

        MStringView tail = TrimView(spec.substr(gtPos + 1u));
        const usize lastEq = tail.rfind('=');
        if(lastEq != MStringView::npos){
            const MStringView customName = TrimView(tail.substr(lastEq + 1u));
            if(customName.empty()){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: empty shader name after '=' in --gpu-instantiate spec '{}'"), ConvertString(spec));
                return false;
            }
            inst.shaderCustomName.assign(customName.data(), customName.size());
            tail = TrimView(tail.substr(0u, lastEq));
        }
        if(!tail.empty()){
            if(tail.front() != '@'){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: unexpected trailing text '{}' in --gpu-instantiate spec '{}'"), ConvertString(tail), ConvertString(spec));
                return false;
            }
            tail.remove_prefix(1u);
            usize modStart = 0u;
            while(modStart <= tail.size()){
                const usize nextAt = tail.find('@', modStart);
                const usize modEnd = (nextAt == MStringView::npos) ? tail.size() : nextAt;
                const MStringView modPath = TrimView(tail.substr(modStart, modEnd - modStart));
                if(modPath.empty()){
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: empty module path after '@' in --gpu-instantiate spec '{}'"), ConvertString(spec));
                    return false;
                }
                inst.extraModulePaths.emplace_back(modPath.data(), modPath.size(), arena);
                if(nextAt == MStringView::npos)
                    break;
                modStart = nextAt + 1u;
            }
        }
    }

    outConfig.instantiations.reserve(outConfig.instStorage.size());
    for(const ParsedProgrammaticInstStorage& raw : outConfig.instStorage){
        Adhd::Compiler::ProgrammaticGpuInstantiation item;
        item.targetName = MStringView(raw.targetName.data(), raw.targetName.size());
        item.templateArgs = Span<const MString>(raw.templateArgs.data(), raw.templateArgs.size());
        item.extraModulePaths = Span<const MString>(raw.extraModulePaths.data(), raw.extraModulePaths.size());
        item.shaderCustomName = MStringView(raw.shaderCustomName.data(), raw.shaderCustomName.size());
        outConfig.instantiations.push_back(item);
    }

    outConfig.preambles.reserve(preambleSpecs.size());
    for(const MString& rawSpec : preambleSpecs){
        const MStringView specView(rawSpec.data(), rawSpec.size());
        const usize eqPos = specView.find('=');
        if(eqPos == MStringView::npos || eqPos == 0u || eqPos + 1u >= specView.size()){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: invalid --namespace-preamble spec '{}' (expected <namespace>[*]=<header>)"), ConvertString(specView));
            return false;
        }
        MStringView nsPattern = specView.substr(0u, eqPos);
        const MStringView headerText = specView.substr(eqPos + 1u);
        b8 isPrefix = false;
        if(nsPattern.ends_with("*")){
            isPrefix = true;
            nsPattern.remove_suffix(1u);
        }
        if(nsPattern.empty() || headerText.empty()){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: invalid --namespace-preamble spec '{}' (empty namespace pattern or header)"), ConvertString(specView));
            return false;
        }
        outConfig.preambles.push_back(Adhd::NamespacePreambleConfig{ nsPattern, headerText, isPrefix });
    }

    return true;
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

[[nodiscard]] inline Core::Metascript::MStringView TryStripCanonicalPrefix(
    const Core::Metascript::MStringView fullView,
    Core::Metascript::MStringView dirGeneric
)noexcept{
    while(dirGeneric.size() > 1u && dirGeneric.back() == '/')
        dirGeneric.remove_suffix(1u);
    if(dirGeneric.empty() || fullView.size() <= dirGeneric.size() + 1u)
        return {};
    if(SameGenericPrefixText(fullView.substr(0u, dirGeneric.size()), dirGeneric) && fullView[dirGeneric.size()] == '/')
        return fullView.substr(dirGeneric.size() + 1u);
    return {};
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

    for(const ResolvedIncludeDirectory& incDir : includeDirs){
        considerCandidate(TryStripCanonicalPrefix(genericView, MStringView(incDir.genericText.data(), incDir.genericText.size())));
        if(!incDir.resolvedGenericText.empty())
            considerCandidate(TryStripCanonicalPrefix(resolvedGenericView, MStringView(incDir.resolvedGenericText.data(), incDir.resolvedGenericText.size())));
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

void EmitParseErrors(
    Core::Metascript::MetaArena& arena,
    const Core::Metascript::MStringView input,
    const Span<const Core::Metascript::ParseError> errors
){
    using namespace Core::Metascript;
    struct Diagnostic{
        u32 line;
        u32 column;
        MStringView message;

        [[nodiscard]] b8 operator==(const Diagnostic&)const noexcept = default;
    };
    struct DiagnosticHash{
        [[nodiscard]] usize operator()(const Diagnostic& key)const noexcept{
            usize seed = Adhd::MStringViewHash{}(key.message);
            HashCombine(seed, key.line);
            HashCombine(seed, key.column);
            return seed;
        }
    };

    HashSet<Diagnostic, MetaArena, DiagnosticHash> seen(arena);
    for(const ParseError& err : errors){
        if(seen.insert(Diagnostic{ err.line, err.column, MStringView(err.message.data(), err.message.size()) }).second)
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("{}:{}:{}: error: {}"), ConvertString(input), err.line, err.column, ConvertString(err.message));
    }
}

inline void EmitIncludeResolveError(const IncludeResolveError& err){
    if(err.kind == ResolveErrorKind::ResolveFailed){
        NWB_LOGGER_ERROR(
            FOUNDATION_TEXT("AdhdCompiler: failed to resolve include '{}' from '{}': {}")
            , ConvertString(err.pathText)
            , ConvertString(err.auxText)
            , ConvertString(err.error.message())
        );
    }
    else if(err.kind == ResolveErrorKind::ReadFailed){
        NWB_LOGGER_ERROR(
            FOUNDATION_TEXT("AdhdCompiler: failed to read include '{}': {}")
            , ConvertString(err.pathText)
            , ConvertString(err.error.message())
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
        Core::Metascript::MVector<IncludeResolveError>* deferredErrors = nullptr,
        const Core::Metascript::MStringView inputPath = {},
        const Span<const Core::Metascript::MString> cppIncludeDirs = {}
    )
        : m_arena(arena)
        , m_resolvedParentDirTexts(arena)
        , m_directIncludePaths(arena)
        , m_includeDirs(includeDirs)
        , m_namespaceMap(namespaceMap)
        , m_cache(cache)
        , m_deferredErrors(deferredErrors)
        , m_inputPath(inputPath)
        , m_cppIncludeDirs(cppIncludeDirs)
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

        return false;
    }

    [[nodiscard]] virtual b8 shouldSkipMissingInclude(const Core::Metascript::MStringView, const b8)noexcept override{
        return m_ignoreAllMissingIncludes;
    }

    void setIgnoreAllMissingIncludes(const b8 ignore)noexcept{
        m_ignoreAllMissingIncludes = ignore;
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
    [[nodiscard]] virtual Core::Metascript::MString resolveSiblingCppHeader(
        const Core::Metascript::MStringView sourceFile,
        Core::Metascript::MetaArena& arena,
        Core::Metascript::MString& outDiskPath
    )const override{
        return Core::Metascript::Adhd::ResolvePhysicalSiblingCppHeader(*this, sourceFile.empty() ? m_inputPath : sourceFile, m_cppIncludeDirs, arena, outDiskPath);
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
        const auto considerPrefix = [&](const MStringView dirGeneric)noexcept{
            const MStringView candidate = TryStripCanonicalPrefix(resolvedKey, dirGeneric);
            if(!candidate.empty() && (bestRelView.empty() || candidate.size() > bestRelView.size()))
                bestRelView = candidate;
        };

        for(const ResolvedIncludeDirectory& incDir : m_includeDirs){
            considerPrefix(MStringView(incDir.genericText.data(), incDir.genericText.size()));
            if(!incDir.resolvedGenericText.empty())
                considerPrefix(MStringView(incDir.resolvedGenericText.data(), incDir.resolvedGenericText.size()));
        }

        if(!bestRelView.empty())
            return MString(bestRelView.data(), bestRelView.size(), arena);
        if(Adhd::HasAdhdExtension(resolvedKey) && !m_resolvedParentDirTexts.front().empty()){
            const Path<MetaArena> parent(arena, m_resolvedParentDirTexts.front());
            const Path<MetaArena> relative = Path<MetaArena>(arena, resolvedKey).lexicallyRelative(parent);
            MString storage(arena);
            const MStringView view = GenericNativeTextView(relative.native(), storage);
            if(!view.empty())
                return MString(view.data(), view.size(), arena);
        }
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
    Core::Metascript::MStringView m_inputPath;
    Span<const Core::Metascript::MString> m_cppIncludeDirs;
    b8 m_ignoreAllMissingIncludes = false;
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
                FOUNDATION_TEXT("AdhdCompiler: failed to compute identity for '{}': {}")
                , PathToString<tchar>(inputPath)
                , ConvertString(identity.error().message())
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
                FOUNDATION_TEXT("AdhdCompiler: failed to compute identity for '{}': {}")
                , PathToString<tchar>(outputPath)
                , ConvertString(identity.error().message())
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
                FOUNDATION_TEXT("AdhdCompiler: failed to compute identity for '{}': {}")
                , PathToString<tchar>(candidatePath)
                , ConvertString(identity.error().message())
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
                    FOUNDATION_TEXT("AdhdCompiler: failed to compare '{}' and '{}': {}")
                    , PathToString<tchar>(candidatePath)
                    , PathToString<tchar>(existingPaths[existingIdx])
                    , ConvertString(same.error().message())
                );
                return true;
            }
            if(*same){
                NWB_LOGGER_ERROR(
                    FOUNDATION_TEXT("AdhdCompiler: paths '{}' and '{}' have the same output name")
                    , PathToString<tchar>(candidatePath)
                    , PathToString<tchar>(existingPaths[existingIdx])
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

inline constexpr Name s_CompileWorkerArena("pipeline/adhd_compiler/worker");

[[nodiscard]] inline b8 CompileSingleAdhdInput(
    const AdhdCompileOptions& options,
    const Span<const Core::Metascript::MStringView> reservedDefineViews,
    const Span<const Core::Metascript::Adhd::Compiler::InterfaceDispatchTable> interfaceDispatchTables,
    const Span<const Core::Metascript::Adhd::Compiler::ProgrammaticGpuInstantiation> programmaticGpuInstantiations,
    const Span<const Core::Metascript::Adhd::NamespacePreambleConfig> namespacePreambles,
    const Span<const ParsedLogicRoot> logicRoots,
    const Span<const ParsedLogicRoot> subsystemRoots,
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
    const MString inputPathText = PathToGenericString<MChar>(fileArena, resolvedInputPath);

    const MString virtualPath = DeriveVirtualCompilePath(inputPath, resolvedInputPath, inputView, resolvedIncludeDirs, fileArena);
    const MString shaderVirtualPath = DeriveShaderVirtualPath(inputPath, resolvedInputPath, inputView, resolvedIncludeDirs, fileArena);
    const MString logicVirtualPath = DeriveVirtualPathFromRoots(MStringView(inputPathText.data(), inputPathText.size()), logicRoots, fileArena);
    const MString subsystemVirtualPath = DeriveVirtualPathFromRoots(MStringView(inputPathText.data(), inputPathText.size()), subsystemRoots, fileArena);

    MVector<MString> cppIncludeDirs(fileArena);
    cppIncludeDirs.reserve(options.cppIncludeDirectories.size() + 1u);
    for(const MString& dir : options.cppIncludeDirectories){
        const auto resolved = ResolveComparisonPath(Path<MetaArena>(fileArena, dir));
        if(resolved)
            cppIncludeDirs.push_back(PathToGenericString<MChar>(fileArena, *resolved));
        else
            cppIncludeDirs.emplace_back(dir.data(), dir.size(), fileArena);
    }
    if(!inputParentText.empty())
        cppIncludeDirs.push_back(inputParentText);

    MVector<MString> slangIncludeDirs(fileArena);
    slangIncludeDirs.reserve(options.slangIncludeDirectories.size() + 1u);
    for(const MString& dir : options.slangIncludeDirectories)
        slangIncludeDirs.emplace_back(dir.data(), dir.size(), fileArena);
    if(!inputParentText.empty())
        slangIncludeDirs.push_back(inputParentText);

    FilesystemIncludeResolver resolver(
        MStringView(inputParentText.data(), inputParentText.size()),
        resolvedIncludeDirs,
        activeNamespaceMap,
        includeCache,
        fileArena,
        resolverErrors,
        MStringView(inputPathText.data(), inputPathText.size()),
        cppIncludeDirs
    );

    Adhd::ShaderMetadataOptions preMetaOpts;
    preMetaOpts.reservedDefines = reservedDefineViews;
    preMetaOpts.meshComputeEmulationDefine = options.meshEmulationDefine;
    preMetaOpts.includeResolver = &resolver;

    MVector<Adhd::ExtractedShaderEntry> preEntries(fileArena);
    MVector<ParseError> preErrors(fileArena);
    const b8 preOk = Adhd::ShaderMetadataExtractor::ExtractFromSource(
        fileArena,
        preEntries,
        preErrors,
        MStringView(sourceContent.data(), sourceContent.size()),
        MStringView(shaderVirtualPath.data(), shaderVirtualPath.size()),
        preMetaOpts
    );

    MVector<MString> baseShaderVariantDefines(fileArena);

    struct VariantDefineAxis{
        MStringView name;
        MVector<MStringView> values;

        explicit VariantDefineAxis(MetaArena& arena)noexcept
            : values(arena)
        {}
    };
    MVector<VariantDefineAxis> nonCliVariantAxes(fileArena);
    b8 needsMeshEmulationShadowCheck = false;
    const auto hasMacroNameInList = [](const Span<const MString> list, const MStringView defName)noexcept -> b8{
        for(const MString& existing : list){
            const MStringView existingView(existing.data(), existing.size());
            const usize eqPos = existingView.find('=');
            const MStringView existingName = (eqPos == MStringView::npos) ? existingView : existingView.substr(0u, eqPos);
            if(existingName == defName)
                return true;
        }
        return false;
    };
    MVector<MVector<usize>> entryAxisIndicesList(fileArena);
    if(preOk && !preEntries.empty()){
        const Span<const MString> cliMacros(options.macroDefinitions.data(), options.macroDefinitions.size());
        MStringMap<usize> axisIndexByName(fileArena);
        for(const Adhd::ExtractedShaderEntry& e : preEntries){
            if(!e.meshComputeShadowEntryPoint.empty()
                && !options.meshEmulationDefine.empty()
                && !hasMacroNameInList(cliMacros, options.meshEmulationDefine))
                needsMeshEmulationShadowCheck = true;
            MVector<usize> thisEntryAxes(fileArena);
            for(const Adhd::ExtractedShaderDefine& axis : e.defines){
                if(axis.name.empty() || axis.values.empty())
                    continue;
                const MStringView axisNameView(axis.name.data(), axis.name.size());
                if(hasMacroNameInList(cliMacros, axisNameView))
                    continue;
                usize axisIdx = usize(-1);
                if(const auto existingIt = axisIndexByName.find(axisNameView); existingIt != axisIndexByName.end()){
                    axisIdx = existingIt.value();
                    VariantDefineAxis& existingAxis = nonCliVariantAxes[axisIdx];
                    for(const MString& v : axis.values){
                        const MStringView vv(v.data(), v.size());
                        b8 dupVal = false;
                        for(const MStringView ev : existingAxis.values){
                            if(ev == vv){
                                dupVal = true;
                                break;
                            }
                        }
                        if(!dupVal)
                            existingAxis.values.push_back(vv);
                    }
                }
                else{
                    axisIdx = nonCliVariantAxes.size();
                    axisIndexByName.emplace(MString(axisNameView.data(), axisNameView.size(), fileArena), axisIdx);
                    VariantDefineAxis& axisInfo = nonCliVariantAxes.emplace_back(fileArena);
                    axisInfo.name = axisNameView;
                    axisInfo.values.reserve(axis.values.size());
                    for(const MString& v : axis.values)
                        axisInfo.values.emplace_back(v.data(), v.size());

                    MString defEntry(axis.name.data(), axis.name.size(), fileArena);
                    defEntry.push_back('=');
                    defEntry.append(axis.values[0].data(), axis.values[0].size());
                    baseShaderVariantDefines.push_back(Move(defEntry));
                }
                thisEntryAxes.push_back(axisIdx);
            }
            if(!thisEntryAxes.empty())
                entryAxisIndicesList.push_back(Move(thisEntryAxes));
        }
        if(hasMacroNameInList(Span<const MString>(baseShaderVariantDefines.data(), baseShaderVariantDefines.size()), options.meshEmulationDefine)){
            for(const MString& existing : baseShaderVariantDefines){
                const MStringView existingView(existing.data(), existing.size());
                const usize eqPos = existingView.find('=');
                const MStringView existingName = (eqPos == MStringView::npos) ? existingView : existingView.substr(0u, eqPos);
                const MStringView existingVal = (eqPos == MStringView::npos) ? MStringView("1") : existingView.substr(eqPos + 1u);
                if(existingName == options.meshEmulationDefine && existingVal == "1"){
                    needsMeshEmulationShadowCheck = false;
                    break;
                }
            }
        }
    }

    Adhd::Compiler::CompileOptions compileOpts;
    compileOpts.source = sourceContent;
    compileOpts.virtualFilePath = virtualPath;
    compileOpts.shaderVirtualFilePath = shaderVirtualPath;
    compileOpts.logicVirtualPath = MStringView(logicVirtualPath.data(), logicVirtualPath.size());
    compileOpts.subsystemVirtualPath = MStringView(subsystemVirtualPath.data(), subsystemVirtualPath.size());
    compileOpts.customNamespace = options.customNamespace;
    compileOpts.cppHeaders = options.cppHeaders;
    compileOpts.cppIncludeDirectories = cppIncludeDirs;
    compileOpts.macroDefinitions = options.macroDefinitions;
    compileOpts.shaderVariantDefines = baseShaderVariantDefines;
    compileOpts.cppDefines = options.cppDefines;
    compileOpts.cppCompilerArgs = options.cppCompilerArgs;
    compileOpts.slangHeaders = options.slangHeaders;
    compileOpts.slangIncludeDirectories = slangIncludeDirs;
    compileOpts.slangDefines = options.slangDefines;
    compileOpts.reservedShaderDefines = reservedDefineViews;
    compileOpts.namespacePreambles = namespacePreambles;
    compileOpts.interfaceDispatchTables = interfaceDispatchTables;
    compileOpts.programmaticGpuInstantiations = programmaticGpuInstantiations;
    compileOpts.emitOnlyProgrammaticGpuEntrypoints = options.emitOnlyProgrammaticGpu;
    MString emittedCppSiblingHeader(fileArena);
    if(outCppExterns && !options.emitCppExternsPath.empty()){
        const auto outputPath = ResolveComparisonPath(Path<MetaArena>(fileArena, options.emitCppExternsPath));
        if(outputPath){
            const MString genericPath = PathToGenericString<MChar>(fileArena, *outputPath);
            MString diskPath(fileArena);
            emittedCppSiblingHeader = resolver.resolveSiblingCppHeader(MStringView(genericPath.data(), genericPath.size()), fileArena, diskPath);
            compileOpts.emittedCppSiblingHeader = MStringView(emittedCppSiblingHeader.data(), emittedCppSiblingHeader.size());
        }
    }
    compileOpts.outEmittedCppExterns = outCppExterns;
    compileOpts.outEmittedSlangExterns = outSlangExterns;

    compileOpts.includeResolver = &resolver;
    compileOpts.emitCpp = true;
    compileOpts.emitSlang = !options.noEmitSlang;

    Adhd::CompileResult attemptResult(fileArena);
    const b8 ok = Adhd::Compiler::Compile(compileOpts, fileArena, attemptResult);
    if(!ok){
        outOutput.errors = Move(attemptResult.errors);
        return false;
    }

    outOutput.resolvedIncludedFiles = Move(attemptResult.unit.resolvedIncludedFiles);
    outOutput.generatedHeader = Move(attemptResult.generatedHeader);
    outOutput.generatedSource = Move(attemptResult.generatedSource);
    outOutput.generatedSlang = Move(attemptResult.generatedSlang);

    if(!options.emitOnlyProgrammaticGpu){
        struct VariantMacroSet{
            MString label;
            MVector<MString> macros;

            explicit VariantMacroSet(MetaArena& arena)noexcept
                : label(arena)
                , macros(arena)
            {}
        };
        MVector<VariantMacroSet> extraVariants(fileArena);

        const auto buildVariantMacros = [&](const Span<const usize> axisChoices, const MStringView extraOverrideName, const MStringView extraOverrideValue, VariantMacroSet& outSet){
            outSet.macros.reserve(nonCliVariantAxes.size() + 1u);
            for(usize ai = 0u; ai < nonCliVariantAxes.size(); ++ai){
                const VariantDefineAxis& axis = nonCliVariantAxes[ai];
                const usize choiceIdx = (ai < axisChoices.size()) ? axisChoices[ai] : 0u;
                const MStringView val = axis.values[choiceIdx];
                if(!extraOverrideName.empty() && axis.name == extraOverrideName)
                    continue;
                MString defEntry(axis.name.data(), axis.name.size(), fileArena);
                defEntry.push_back('=');
                defEntry.append(val.data(), val.size());
                outSet.macros.push_back(Move(defEntry));
                if(choiceIdx > 0u){
                    if(!outSet.label.empty())
                        outSet.label.append(", ");
                    outSet.label.append(axis.name.data(), axis.name.size());
                    outSet.label.push_back('=');
                    outSet.label.append(val.data(), val.size());
                }
            }
            if(!extraOverrideName.empty()){
                MString defEntry(extraOverrideName.data(), extraOverrideName.size(), fileArena);
                defEntry.push_back('=');
                defEntry.append(extraOverrideValue.data(), extraOverrideValue.size());
                outSet.macros.push_back(Move(defEntry));
                if(!outSet.label.empty())
                    outSet.label.append(", ");
                outSet.label.append(extraOverrideName.data(), extraOverrideName.size());
                outSet.label.push_back('=');
                outSet.label.append(extraOverrideValue.data(), extraOverrideValue.size());
            }
        };

        static constexpr usize s_MaxFullCartesianShaderVariants = 32u;
        MStringMap<u8> seenVariantKeys(fileArena);
        {
            MVector<usize> baseChoices(fileArena);
            baseChoices.resize(nonCliVariantAxes.size(), 0u);
            VariantMacroSet baseSet(fileArena);
            buildVariantMacros(Span<const usize>(baseChoices.data(), baseChoices.size()), MStringView{}, MStringView{}, baseSet);
            MString baseKey(fileArena);
            for(const MString& m : baseSet.macros){
                if(!baseKey.empty())
                    baseKey.push_back(';');
                baseKey.append(m.data(), m.size());
            }
            seenVariantKeys.emplace(Move(baseKey), 1u);
        }
        const auto addUniqueVariantChoices = [&](const Span<const usize> choices, const MStringView extraOverrideName, const MStringView extraOverrideValue){
            VariantMacroSet cand(fileArena);
            buildVariantMacros(choices, extraOverrideName, extraOverrideValue, cand);
            MString key(fileArena);
            for(const MString& m : cand.macros){
                if(!key.empty())
                    key.push_back(';');
                key.append(m.data(), m.size());
            }
            if(seenVariantKeys.find(MStringView(key.data(), key.size())) != seenVariantKeys.end())
                return;
            seenVariantKeys.emplace(Move(key), 1u);
            extraVariants.push_back(Move(cand));
        };

        auto appendCombinationsForSubset = [&](const Span<const usize> subsetAxes){
            b8 hasMultiValueAxis = false;
            usize totalCombos = 1u;
            b8 exceedsFullCartesian = false;
            for(const usize axisIdx : subsetAxes){
                const usize valCount = nonCliVariantAxes[axisIdx].values.size();
                if(valCount > 1u)
                    hasMultiValueAxis = true;
                if(valCount > s_MaxFullCartesianShaderVariants || totalCombos > s_MaxFullCartesianShaderVariants / valCount)
                    exceedsFullCartesian = true;
                else
                    totalCombos *= valCount;
            }
            if(!hasMultiValueAxis)
                return;

            MVector<usize> choices(fileArena);
            choices.resize(nonCliVariantAxes.size(), 0u);
            if(!exceedsFullCartesian && totalCombos <= s_MaxFullCartesianShaderVariants){
                for(usize comboIdx = 1u; comboIdx < totalCombos; ++comboIdx){
                    usize rem = comboIdx;
                    for(usize ai = subsetAxes.size(); ai > 0u; --ai){
                        const usize axisIdx = subsetAxes[ai - 1u];
                        const usize base = nonCliVariantAxes[axisIdx].values.size();
                        choices[axisIdx] = rem % base;
                        rem /= base;
                    }
                    addUniqueVariantChoices(Span<const usize>(choices.data(), choices.size()), MStringView{}, MStringView{});
                }
                return;
            }

            MVector<usize> multiAxes(fileArena);
            for(const usize axisIdx : subsetAxes){
                if(nonCliVariantAxes[axisIdx].values.size() > 1u)
                    multiAxes.push_back(axisIdx);
            }
            usize pairwiseCount = 0u;
            if(multiAxes.size() == 1u){
                const usize axisIdx = multiAxes[0];
                for(usize vi = 1u; vi < nonCliVariantAxes[axisIdx].values.size(); ++vi){
                    choices[axisIdx] = vi;
                    addUniqueVariantChoices(Span<const usize>(choices.data(), choices.size()), MStringView{}, MStringView{});
                    ++pairwiseCount;
                }
            }
            else if(multiAxes.size() >= 2u){
                struct UncoveredPair{
                    usize posA = 0u;
                    usize valA = 0u;
                    usize posB = 0u;
                    usize valB = 0u;
                    b8 covered = false;
                };
                MVector<UncoveredPair> pairs(fileArena);
                for(usize pa = 0u; pa < multiAxes.size(); ++pa){
                    const usize nA = nonCliVariantAxes[multiAxes[pa]].values.size();
                    for(usize pb = pa + 1u; pb < multiAxes.size(); ++pb){
                        const usize nB = nonCliVariantAxes[multiAxes[pb]].values.size();
                        for(usize va = 0u; va < nA; ++va){
                            for(usize vb = 0u; vb < nB; ++vb){
                                if(va == 0u && vb == 0u)
                                    continue;
                                pairs.push_back(UncoveredPair{ pa, va, pb, vb, false });
                            }
                        }
                    }
                }
                MVector<usize> rowVals(fileArena);
                rowVals.resize(multiAxes.size(), 0u);
                MVector<u8> assigned(fileArena);
                assigned.resize(multiAxes.size(), 0u);
                while(true){
                    usize seedIdx = usize(-1);
                    for(usize pi = 0u; pi < pairs.size(); ++pi){
                        if(!pairs[pi].covered){
                            seedIdx = pi;
                            break;
                        }
                    }
                    if(seedIdx == usize(-1))
                        break;
                    for(usize p = 0u; p < multiAxes.size(); ++p){
                        rowVals[p] = 0u;
                        assigned[p] = 0u;
                    }
                    rowVals[pairs[seedIdx].posA] = pairs[seedIdx].valA;
                    assigned[pairs[seedIdx].posA] = 1u;
                    rowVals[pairs[seedIdx].posB] = pairs[seedIdx].valB;
                    assigned[pairs[seedIdx].posB] = 1u;
                    for(usize p = 0u; p < multiAxes.size(); ++p){
                        if(assigned[p])
                            continue;
                        const usize valCount = nonCliVariantAxes[multiAxes[p]].values.size();
                        usize bestVal = 0u;
                        usize bestGain = 0u;
                        for(usize candVal = 0u; candVal < valCount; ++candVal){
                            usize gain = 0u;
                            for(const UncoveredPair& up : pairs){
                                if(up.covered)
                                    continue;
                                if(up.posA == p && up.valA == candVal && assigned[up.posB] && rowVals[up.posB] == up.valB)
                                    ++gain;
                                else if(up.posB == p && up.valB == candVal && assigned[up.posA] && rowVals[up.posA] == up.valA)
                                    ++gain;
                            }
                            if(gain > bestGain){
                                bestGain = gain;
                                bestVal = candVal;
                            }
                        }
                        rowVals[p] = bestVal;
                        assigned[p] = 1u;
                    }
                    for(UncoveredPair& up : pairs){
                        if(!up.covered && rowVals[up.posA] == up.valA && rowVals[up.posB] == up.valB)
                            up.covered = true;
                    }
                    for(usize p = 0u; p < multiAxes.size(); ++p)
                        choices[multiAxes[p]] = rowVals[p];
                    addUniqueVariantChoices(Span<const usize>(choices.data(), choices.size()), MStringView{}, MStringView{});
                    ++pairwiseCount;
                }
            }
            NWB_LOGGER_WARNING(
                FOUNDATION_TEXT("AdhdCompiler: shader variant combination count exceeds full Cartesian limit ({}) for '{}'; verifying {} pairwise 2-way variants")
                , s_MaxFullCartesianShaderVariants
                , ConvertString(virtualPath)
                , pairwiseCount
            );
        };

        for(const MVector<usize>& entryAxes : entryAxisIndicesList)
            appendCombinationsForSubset(Span<const usize>(entryAxes.data(), entryAxes.size()));

        if(needsMeshEmulationShadowCheck)
            addUniqueVariantChoices(Span<const usize>(), options.meshEmulationDefine, "1");

        if(!extraVariants.empty()){
            MStringMap<u8> seenResolvedIncludes(fileArena);
            for(const MString& existingInc : outOutput.resolvedIncludedFiles)
                seenResolvedIncludes.emplace(MString(existingInc.data(), existingInc.size(), fileArena), 1u);

            for(const VariantMacroSet& variantSet : extraVariants){
                MetaArena variantArena(s_CompileWorkerArena);
                MVector<IncludeResolveError> variantResolverErrors(variantArena);
                FilesystemIncludeResolver variantResolver(
                    MStringView(inputParentText.data(), inputParentText.size()),
                    resolvedIncludeDirs,
                    activeNamespaceMap,
                    includeCache,
                    variantArena,
                    resolverErrors ? &variantResolverErrors : nullptr,
                    MStringView(inputPathText.data(), inputPathText.size()),
                    cppIncludeDirs
                );

                MVector<MString> variantMacroCopies(variantArena);
                variantMacroCopies.reserve(variantSet.macros.size());
                for(const MString& m : variantSet.macros)
                    variantMacroCopies.emplace_back(m.data(), m.size(), variantArena);

                Adhd::Compiler::CompileOptions variantOpts = compileOpts;
                variantOpts.macroDefinitions = options.macroDefinitions;
                variantOpts.shaderVariantDefines = variantMacroCopies;
                variantOpts.includeResolver = &variantResolver;
                variantOpts.emitCpp = false;
                variantOpts.emitSlang = false;
                variantOpts.outEmittedCppExterns = nullptr;
                variantOpts.outEmittedSlangExterns = nullptr;

                Adhd::CompileResult variantResult(variantArena);
                const b8 vOk = Adhd::Compiler::Compile(variantOpts, variantArena, variantResult);
                for(const MString& vInc : variantResult.unit.resolvedIncludedFiles){
                    const MStringView vIncView(vInc.data(), vInc.size());
                    if(seenResolvedIncludes.find(vIncView) == seenResolvedIncludes.end()){
                        seenResolvedIncludes.emplace(MString(vIncView.data(), vIncView.size(), fileArena), 1u);
                        outOutput.resolvedIncludedFiles.emplace_back(vIncView.data(), vIncView.size(), fileArena);
                    }
                }
                if(!vOk){
                    if(resolverErrors){
                        for(const IncludeResolveError& rErr : variantResolverErrors){
                            IncludeResolveError copiedErr(fileArena);
                            copiedErr.kind = rErr.kind;
                            copiedErr.pathText.assign(rErr.pathText.data(), rErr.pathText.size());
                            copiedErr.auxText.assign(rErr.auxText.data(), rErr.auxText.size());
                            copiedErr.error = rErr.error;
                            resolverErrors->push_back(Move(copiedErr));
                        }
                    }
                    outOutput.errors.clear();
                    outOutput.errors.reserve(variantResult.errors.size());
                    for(const ParseError& pErr : variantResult.errors){
                        MString msg(fileArena);
                        msg.reserve(12u + variantSet.label.size() + pErr.message.size());
                        msg.append("[variant ");
                        msg.append(variantSet.label.data(), variantSet.label.size());
                        msg.append("] ");
                        msg.append(pErr.message.data(), pErr.message.size());
                        outOutput.errors.push_back(ParseError{ pErr.line, pErr.column, Move(msg) });
                    }
                    return false;
                }
            }
        }
    }

    return true;
}

template<typename WorkerFn>
inline void RunParallelWorkers(const usize workCount, WorkerFn&& workerFn, Core::Metascript::MetaArena& arena){
    const usize hwThreads = static_cast<usize>(Thread::hardware_concurrency());
    const usize workerCount = Min(workCount, Max<usize>(1u, hwThreads > 0u ? hwThreads : 4u));
    Core::Metascript::MVector<JoiningThread> threads(arena);
    threads.reserve(workerCount > 1u ? workerCount - 1u : 0u);
    for(usize w = 1u; w < workerCount; ++w)
        threads.emplace_back(workerFn);
    workerFn();
}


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

    __hidden_compile::ParsedCliCompilerConfig parsedCliConfig(arena);
    if(!__hidden_compile::ParseCliCompilerConfig(options.interfaceDispatchSpecs, options.gpuInstantiateSpecs, options.namespacePreambles, arena, parsedCliConfig))
        return false;
    if(!__hidden_compile::ParseVirtualRootSpecs(options.logicRoots, "--logic-root", arena, parsedCliConfig.logicRoots))
        return false;
    if(!__hidden_compile::ParseVirtualRootSpecs(options.subsystemRoots, "--subsystem-root", arena, parsedCliConfig.subsystemRoots))
        return false;
    const Span<const Adhd::Compiler::InterfaceDispatchTable> cliDispatchTables(parsedCliConfig.tables.data(), parsedCliConfig.tables.size());
    const Span<const Adhd::Compiler::ProgrammaticGpuInstantiation> cliProgrammaticInsts(parsedCliConfig.instantiations.data(), parsedCliConfig.instantiations.size());
    const Span<const Adhd::NamespacePreambleConfig> cliNamespacePreambles(parsedCliConfig.preambles.data(), parsedCliConfig.preambles.size());
    const Span<const __hidden_compile::ParsedLogicRoot> cliLogicRoots(parsedCliConfig.logicRoots.data(), parsedCliConfig.logicRoots.size());
    const Span<const __hidden_compile::ParsedLogicRoot> cliSubsystemRoots(parsedCliConfig.subsystemRoots.data(), parsedCliConfig.subsystemRoots.size());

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
    MVector<MStringView> reservedDefineViewsStorage(arena);
    reservedDefineViewsStorage.reserve(options.reservedShaderDefines.size());
    for(const MString& def : options.reservedShaderDefines){
        if(!def.empty())
            reservedDefineViewsStorage.push_back(MStringView(def.data(), def.size()));
    }
    const Span<const MStringView> reservedDefineViews(reservedDefineViewsStorage.data(), reservedDefineViewsStorage.size());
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
                    const MString parentDirGeneric = PathToGenericString<MChar>(fileArena, resolvedInput.parentPath());
                    __hidden_compile::FilesystemIncludeResolver incResolver(
                        MStringView(parentDirGeneric.data(), parentDirGeneric.size()),
                        resolvedIncludeDirs,
                        nullptr,
                        includeCache,
                        fileArena,
                        nullptr
                    );
                    Adhd::ShaderMetadataOptions workerMetaOpts;
                    workerMetaOpts.reservedDefines = reservedDefineViews;
                    workerMetaOpts.meshComputeEmulationDefine = options.meshEmulationDefine;
                    workerMetaOpts.includeResolver = &incResolver;

                    MVector<Adhd::ExtractedShaderEntry> fileEntries(fileArena);
                    MVector<ParseError> extractErrors(fileArena);
                    b8 ok = Adhd::ShaderMetadataExtractor::ExtractFromSource(
                        fileArena,
                        fileEntries,
                        extractErrors,
                        MStringView(sourceContent.data(), sourceContent.size()),
                        MStringView(virtualPath.data(), virtualPath.size()),
                        workerMetaOpts
                    );

                    MVector<MString> localIncludedFiles(fileArena);
                    if(ok && !options.depfilePath.empty()){
                        MString resolvedGenericStorage(fileArena);
                        const MStringView resolvedInputGeneric = GenericNativeTextView(resolvedInput.native(), resolvedGenericStorage);
                        incResolver.setIgnoreAllMissingIncludes(true);
                        Core::Alloc::ScratchArena ppScratch(MetascriptArenaScope::s_ParserScratch);
                        MVector<ParseError> ppErrors(fileArena);
                        Preprocessor preprocessor(fileArena, ppScratch, ppErrors, &incResolver, false);
                        preprocessor.setIncludeScanMode(true);
                        MStringView scanSource(sourceContent.data(), sourceContent.size());
                        if(HasUtf8Bom(scanSource))
                            scanSource.remove_prefix(TextDetail::s_Utf8BomByteCount);
                        MString preprocessed(fileArena);
                        const b8 ppOk = preprocessor.process(scanSource, preprocessed);
                        if(!ppOk || !ppErrors.empty()){
                            ok = false;
                            extractErrors.reserve(extractErrors.size() + ppErrors.size());
                            for(ParseError& ppErr : ppErrors)
                                extractErrors.push_back(Move(ppErr));
                        }
                        else{
                            const Span<const MString> resolvedIncludes = preprocessor.resolvedIncludedFiles();
                            localIncludedFiles.reserve(resolvedIncludes.size());
                            for(const MString& depPath : resolvedIncludes){
                                const MStringView depView(depPath.data(), depPath.size());
                                if(!depView.empty() && depView != resolvedInputGeneric && Adhd::HasAdhdExtension(depView))
                                    localIncludedFiles.emplace_back(depView.data(), depView.size(), fileArena);
                            }
                        }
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

            __hidden_compile::RunParallelWorkers(inputCount, runShaderListWorker, arena);

            for(usize inputIndex = 0u; inputIndex < inputCount; ++inputIndex){
                const MStringView inputView(options.inputs[inputIndex].data(), options.inputs[inputIndex].size());
                __hidden_compile::ShaderListWorkerSlot& slot = shaderSlots[inputIndex];
                if(slot.readFailed){
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: failed to read input file '{}'"), ConvertString(inputView));
                    return false;
                }
                if(!slot.ok){
                    __hidden_compile::EmitParseErrors(arena, inputView, slot.errors);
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

    const auto finalizeCompiledInput = [&](
        const usize inputIndex,
        const Path<MetaArena>& inputPath,
        const MStringView inputView,
        const b8 ok,
        const b8 readFailed,
        const Span<const __hidden_compile::IncludeResolveError> resolverErrors,
        const Span<const ParseError> parseErrors,
        const Span<const MString> resolvedIncludedFiles,
        MString&& generatedHeader,
        MString&& generatedSource,
        MString&& generatedSlang
    ) -> b8{
        if(readFailed){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: failed to read input file '{}'"), ConvertString(inputView));
            return false;
        }
        for(const __hidden_compile::IncludeResolveError& rErr : resolverErrors)
            __hidden_compile::EmitIncludeResolveError(rErr);
        if(!ok){
            __hidden_compile::EmitParseErrors(arena, inputView, parseErrors);
            return false;
        }
        if(!registerAndValidateSlangOutput(inputIndex, inputView, generatedSlang))
            return false;
        if(!validateAndAppendDepfile(inputIndex, inputPath, inputView, !options.noEmitSlang && !generatedSlang.empty(), resolvedIncludedFiles))
            return false;
        generatedHeaders.push_back(Move(generatedHeader));
        generatedSources.push_back(Move(generatedSource));
        generatedSlangs.push_back(Move(generatedSlang));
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
                reservedDefineViews,
                cliDispatchTables,
                cliProgrammaticInsts,
                cliNamespacePreambles,
                cliLogicRoots,
                cliSubsystemRoots,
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
            if(!finalizeCompiledInput(
                inputIndex,
                inputPath,
                inputView,
                ok,
                readFailed,
                Span<const __hidden_compile::IncludeResolveError>(localResolverErrors.data(), localResolverErrors.size()),
                Span<const ParseError>(result.errors.data(), result.errors.size()),
                Span<const MString>(result.resolvedIncludedFiles.data(), result.resolvedIncludedFiles.size()),
                Move(result.generatedHeader),
                Move(result.generatedSource),
                Move(result.generatedSlang)
            ))
                return false;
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
                    reservedDefineViews,
                    cliDispatchTables,
                    cliProgrammaticInsts,
                    cliNamespacePreambles,
                    cliLogicRoots,
                    cliSubsystemRoots,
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

        __hidden_compile::RunParallelWorkers(inputCount, runWorker, arena);

        for(usize inputIndex = 0u; inputIndex < inputCount; ++inputIndex){
            const MString& inputPathText = options.inputs[inputIndex];
            const MStringView inputView = inputPathText;
            const Path<MetaArena> inputPath(arena, inputView);
            __hidden_compile::CompileWorkerSlot& slot = slots[inputIndex];

            if(!finalizeCompiledInput(
                inputIndex,
                inputPath,
                inputView,
                slot.ok,
                slot.readFailed,
                Span<const __hidden_compile::IncludeResolveError>(slot.resolverErrors.data(), slot.resolverErrors.size()),
                Span<const ParseError>(slot.parseErrors.data(), slot.parseErrors.size()),
                Span<const MString>(slot.resolvedIncludedFiles.data(), slot.resolvedIncludedFiles.size()),
                Move(slot.generatedHeader),
                Move(slot.generatedSource),
                Move(slot.generatedSlang)
            ))
                return false;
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


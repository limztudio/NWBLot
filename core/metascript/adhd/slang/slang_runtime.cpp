// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "slang_runtime.h"

#include "../cache_utils.h"
#include "../shader_metadata.h"

#include <core/metascript/preprocessor.h>

#include <global/filesystem/operations.h>
#include <global/filesystem/operations_file_io.h>
#include <global/filesystem/path_identity.h>
#include <global/hash_utils.h>
#include <global/numeric_text.h>
#include <global/optional.h>
#include <global/sync.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_slang_runtime{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct SlangRuntimeState{
    Futex lock;
    b8 initializationAttempted = false;
    Slang::ComPtr<slang::IGlobalSession> globalSession;
};

[[nodiscard]] SlangRuntimeState& GetState()noexcept{
    static SlangRuntimeState s_State;
    return s_State;
}

[[nodiscard]] Optional<MString> FindCandidatePath(const ::Path<MetaArena>& candidate, MetaArena& arena){
    const auto resolved = ResolveComparisonPath(candidate);
    const ::Path<MetaArena>& checkPath = resolved ? *resolved : candidate;
    const auto isFile = IsRegularFile(checkPath);
    if(!isFile || !*isFile)
        return {};
    MString generic = PathToGenericString<MChar>(arena, checkPath);
    if(generic.empty())
        return {};
    return generic;
}

[[nodiscard]] Expected<MString, MString> ResolveHeaderPath(const MStringView rawHeaderPath, const Span<const MString> searchDirectories, MetaArena& arena){
    const MStringView inner = StripHeaderDelimiters(rawHeaderPath);
    if(inner.empty())
        return MakeUnexpected(MString("empty Slang header path", arena));

    const TString<MetaArena> nativeInner = ConvertString(arena, inner);
    const ::Path<MetaArena> path(arena, TStringView(nativeInner.data(), nativeInner.size()));
    if(!path.isAbsolute()){
        for(const MString& dir : searchDirectories){
            if(dir.empty())
                continue;
            const TString<MetaArena> nativeDir = ConvertString(arena, MStringView(dir.data(), dir.size()));
            const ::Path<MetaArena> candidate = ::Path<MetaArena>(arena, TStringView(nativeDir.data(), nativeDir.size())) / path;
            if(auto resolved = FindCandidatePath(candidate, arena))
                return Move(*resolved);
        }
    }
    if(auto resolved = FindCandidatePath(path, arena))
        return Move(*resolved);

    MString message("unable to locate Slang header '", arena);
    message.append(inner.data(), inner.size());
    message.push_back('\'');
    return MakeUnexpected(Move(message));
}

[[nodiscard]] MString MakeSyntheticModuleName(MetaArena& arena, const MStringView resolvedPath){
    const u64 h = ComputeFnv64Bytes(resolvedPath.data(), resolvedPath.size());
    MString out(arena);
    out.append("nwb_slang_ext_");
    AppendHexU64(h, out);
    return out;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void SlangRuntime::BuildSearchDirectories(
    const MStringView virtualFilePath,
    const Span<const MString> explicitDirs,
    MetaArena& arena,
    MVector<MString>& outDirs
){
    outDirs.clear();
    MStringMap<u8> seen(arena);
    auto addDir = [&](const MStringView rawDir){
        if(rawDir.empty())
            return;
        const TString<MetaArena> nativeDir = ConvertString(arena, rawDir);
        const ::Path<MetaArena> p(arena, TStringView(nativeDir.data(), nativeDir.size()));
        const auto resolved = ResolveComparisonPath(p);
        const MString normalized = PathToGenericString<MChar>(arena, resolved ? *resolved : p);
        if(!normalized.empty())
            CacheDetail::AddExistingUnique(outDirs, seen, normalized);
    };

    if(!virtualFilePath.empty()){
        const TString<MetaArena> nativeVirtual = ConvertString(arena, virtualFilePath);
        const ::Path<MetaArena> vp(arena, TStringView(nativeVirtual.data(), nativeVirtual.size()));
        const ::Path<MetaArena> parent = vp.parentPath();
        if(!parent.empty()){
            const AString<MetaArena> parentUtf8 = PathToString<char>(arena, parent);
            addDir(MStringView(parentUtf8.data(), parentUtf8.size()));
        }
    }

    for(const MString& dir : explicitDirs)
        addDir(MStringView(dir.data(), dir.size()));

#if defined(NWB_PROJECT_SOURCE_DIR)
    addDir(MStringView(NWB_PROJECT_SOURCE_DIR));
#endif
}

Expected<SlangLoadedModule, MString> SlangRuntime::LoadModuleFromFile(const MStringView rawHeaderPath, const Span<const MString> searchDirectories, const Span<const MString> defines, MetaArena& arena){
    auto path = __hidden_slang_runtime::ResolveHeaderPath(rawHeaderPath, searchDirectories, arena);
    if(!path)
        return MakeUnexpected(Move(path.error()));

    SlangLoadedModule loaded(arena);
    loaded.resolvedPath = Move(*path);
    const TString<MetaArena> nativeResolved = ConvertString(arena, MStringView(loaded.resolvedPath.data(), loaded.resolvedPath.size()));
    const ::Path<MetaArena> diskPath(arena, TStringView(nativeResolved.data(), nativeResolved.size()));

    MString sourceText(arena);
    const auto readRes = ReadTextFile(diskPath, sourceText);
    if(!readRes){
        const auto errMsg = ErrorCodeMessage(arena, readRes.error());
        MString message("failed to read Slang header '", arena);
        message.append(loaded.resolvedPath.data(), loaded.resolvedPath.size());
        message.append("': ");
        message.append(errMsg.data(), errMsg.size());
        return MakeUnexpected(Move(message));
    }
    StripUtf8Bom(sourceText);

    MVector<MString> allSearchDirs(arena);
    MStringMap<u8> seenDirs(arena);
    const ::Path<MetaArena> fileDir = diskPath.parentPath();
    if(!fileDir.empty()){
        const MString fileDirGeneric = PathToGenericString<MChar>(arena, fileDir);
        if(!fileDirGeneric.empty())
            CacheDetail::AddExistingUnique(allSearchDirs, seenDirs, fileDirGeneric);
    }
    for(const MString& dir : searchDirectories)
        CacheDetail::AddExistingUnique(allSearchDirs, seenDirs, dir);

    MVector<const char*> searchPathPtrs(arena);
    searchPathPtrs.reserve(allSearchDirs.size());
    for(const MString& dir : allSearchDirs)
        searchPathPtrs.push_back(dir.c_str());

    MVector<MString> defineNames(arena);
    MVector<MString> defineValues(arena);
    defineNames.reserve(defines.size());
    defineValues.reserve(defines.size());
    for(const MString& def : defines){
        MStringView k;
        MStringView v;
        if(!Preprocessor::TrySplitObjectMacroDefinition(MStringView(def.data(), def.size()), k, v))
            continue;
        defineNames.emplace_back(k.data(), k.size(), arena);
        defineValues.emplace_back(v.data(), v.size(), arena);
    }
    MVector<slang::PreprocessorMacroDesc> macroDescs(arena);
    macroDescs.reserve(defineNames.size());
    for(usize i = 0u; i < defineNames.size(); ++i)
        macroDescs.push_back(slang::PreprocessorMacroDesc{ defineNames[i].c_str(), defineValues[i].c_str() });

    __hidden_slang_runtime::SlangRuntimeState& state = __hidden_slang_runtime::GetState();
    ScopedLock lock(state.lock);
    if(!state.initializationAttempted){
        state.initializationAttempted = true;
        if(!Bindings::Slang::CreateGlobalSession(state.globalSession))
            state.globalSession.setNull();
    }
    if(!state.globalSession)
        return MakeUnexpected(MString("failed to create Slang global session for shader 'extern' resolution", arena));

    slang::TargetDesc targetDesc{};
    targetDesc.structureSize = sizeof(slang::TargetDesc);
    targetDesc.format = SLANG_SPIRV;
    targetDesc.profile = state.globalSession->findProfile(MString(s_Spirv15TargetProfile.data(), s_Spirv15TargetProfile.size(), arena).c_str());

    slang::SessionDesc sessionDesc{};
    sessionDesc.structureSize = sizeof(slang::SessionDesc);
    sessionDesc.targets = &targetDesc;
    sessionDesc.targetCount = 1;
    sessionDesc.defaultMatrixLayoutMode = SLANG_MATRIX_LAYOUT_ROW_MAJOR;
    sessionDesc.searchPaths = searchPathPtrs.empty() ? nullptr : searchPathPtrs.data();
    sessionDesc.searchPathCount = static_cast<SlangInt>(searchPathPtrs.size());
    sessionDesc.preprocessorMacros = macroDescs.empty() ? nullptr : macroDescs.data();
    sessionDesc.preprocessorMacroCount = static_cast<SlangInt>(macroDescs.size());
    sessionDesc.skipSPIRVValidation = true;

    if(SLANG_FAILED(state.globalSession->createSession(sessionDesc, loaded.session.writeRef())) || loaded.session.get() == nullptr){
        MString message("failed to create Slang compilation session for '", arena);
        message.append(loaded.resolvedPath.data(), loaded.resolvedPath.size());
        message.push_back('\'');
        return MakeUnexpected(Move(message));
    }

    const MString moduleName = __hidden_slang_runtime::MakeSyntheticModuleName(arena, MStringView(loaded.resolvedPath.data(), loaded.resolvedPath.size()));
    Slang::ComPtr<ISlangBlob> diagBlob;
    loaded.module = loaded.session->loadModuleFromSourceString(
        moduleName.c_str(),
        loaded.resolvedPath.c_str(),
        sourceText.c_str(),
        diagBlob.writeRef()
    );
    if(!loaded.module){
        MString message("Slang compilation failed for header '", arena);
        message.append(loaded.resolvedPath.data(), loaded.resolvedPath.size());
        message.push_back('\'');
        if(diagBlob && diagBlob->getBufferSize() > 0u){
            message.append(":\n");
            const char* text = static_cast<const char*>(diagBlob->getBufferPointer());
            message.append(text, diagBlob->getBufferSize());
        }
        return MakeUnexpected(Move(message));
    }

    MStringMap<u8> seenDeps(arena);
    CacheDetail::AddExistingUnique(loaded.dependencies, seenDeps, loaded.resolvedPath);
    const SlangInt32 depCount = loaded.module->getDependencyFileCount();
    for(SlangInt32 i = 0; i < depCount; ++i){
        const char* depRaw = loaded.module->getDependencyFilePath(i);
        if(!depRaw || depRaw[0] == '\0')
            continue;
        const TString<MetaArena> nativeDep = ConvertString(arena, MStringView(depRaw));
        const ::Path<MetaArena> depPath(arena, TStringView(nativeDep.data(), nativeDep.size()));
        const auto resolvedDep = ResolveComparisonPath(depPath);
        const ::Path<MetaArena>& effDep = resolvedDep ? *resolvedDep : depPath;
        const auto isFile = IsRegularFile(effDep);
        if(isFile && *isFile){
            const MString depGeneric = PathToGenericString<MChar>(arena, effDep);
            if(!depGeneric.empty())
                CacheDetail::AddExistingUnique(loaded.dependencies, seenDeps, depGeneric);
        }
    }

    return loaded;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


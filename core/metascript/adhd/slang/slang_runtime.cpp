// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "slang_runtime.h"

#include "../cache_utils.h"

#include <global/environment.h>
#include <global/filesystem/executable_paths.h>
#include <global/filesystem/operations.h>
#include <global/filesystem/operations_file_io.h>
#include <global/filesystem/path_identity.h>
#include <global/hash_utils.h>
#include <global/numeric_text.h>
#include <global/sync.h>

#if defined(FOUNDATION_PLATFORM_WINDOWS)
#include <windows.h>
#else
#include <dlfcn.h>
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_slang_runtime{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct SlangRuntimeState{
    Futex lock;
    b8 initialized = false;
    b8 loaded = false;
    MetaArena initErrorArena;
    MString initError;
    SlangApi api;
    Slang::ComPtr<slang::IGlobalSession> globalSession;
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    HMODULE library = nullptr;
#else
    void* library = nullptr;
#endif


public:
    SlangRuntimeState()noexcept
        : initErrorArena(MetascriptArenaScope::s_ParserScratch)
        , initError(initErrorArena)
    {}
};

[[nodiscard]] void* LookupLibrarySymbol(const SlangRuntimeState& state, const char* name)noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    return state.library ? reinterpret_cast<void*>(::GetProcAddress(state.library, name)) : nullptr;
#else
    return state.library ? ::dlsym(state.library, name) : nullptr;
#endif
}

template<typename FnPtr>
[[nodiscard]] b8 BindSymbol(const SlangRuntimeState& state, FnPtr& outFn, const char* name, MString& outMissing)noexcept{
    outFn = reinterpret_cast<FnPtr>(LookupLibrarySymbol(state, name));
    if(outFn != nullptr)
        return true;
    outMissing.assign("failed to resolve Slang runtime symbol '");
    outMissing.append(name);
    outMissing.push_back('\'');
    return false;
}

[[nodiscard]] b8 TryOpenLibraryPath(const MString& candidatePath, MetaArena& tempArena, SlangRuntimeState& state)noexcept{
    if(candidatePath.empty())
        return false;
    const TString<MetaArena> nativePath = ConvertString(tempArena, MStringView(candidatePath.data(), candidatePath.size()));
    const ::Path<MetaArena> filePath(tempArena, TStringView(nativePath.data(), nativePath.size()));
    const auto isFile = IsRegularFile(filePath);
    if(!isFile || !*isFile)
        return false;

#if defined(FOUNDATION_PLATFORM_WINDOWS)
    state.library = ::LoadLibraryW(filePath.c_str());
#else
    state.library = ::dlopen(filePath.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
    return state.library != nullptr;
}

[[nodiscard]] b8 TryOpenSystemLibraryName(const char* libName, MetaArena& tempArena, SlangRuntimeState& state)noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    const TString<MetaArena> nativeName = ConvertString(tempArena, MStringView(libName));
    state.library = ::LoadLibraryW(nativeName.c_str());
#else
    (void)tempArena;
    state.library = ::dlopen(libName, RTLD_NOW | RTLD_LOCAL);
#endif
    return state.library != nullptr;
}

[[nodiscard]] b8 LoadSlangLibrary(SlangRuntimeState& state, MString& outError){
    MetaArena tempArena(MetascriptArenaScope::s_ParserScratch);

#if defined(NWB_SLANG_COMPILER_LIB_PATH)
    {
        const MString configuredPath(NWB_SLANG_COMPILER_LIB_PATH, tempArena);
        if(TryOpenLibraryPath(configuredPath, tempArena, state))
            return true;
    }
#endif

#if defined(FOUNDATION_PLATFORM_WINDOWS)
    constexpr MStringView s_LibNames[] = { "slang-compiler.dll" };
#else
    constexpr MStringView s_LibNames[] = { "libslang-compiler.so.0.2026.10.2", "libslang-compiler.so" };
#endif

    const auto tryOpenInDir = [&](const ::Path<MetaArena>& dir) -> b8{
        for(const MStringView libName : s_LibNames){
            const TString<MetaArena> nativeLib = ConvertString(tempArena, libName);
            const ::Path<MetaArena> full = dir / TStringView(nativeLib.data(), nativeLib.size());
            const AString<MetaArena> utf8 = PathToString<char>(tempArena, full);
            const MString candidate(utf8.data(), utf8.size(), tempArena);
            if(TryOpenLibraryPath(candidate, tempArena, state))
                return true;
        }
        return false;
    };

    if(const auto exeDir = ExecutablePaths(tempArena).directory()){
        if(tryOpenInDir(*exeDir))
            return true;
    }

#if defined(NWB_PROJECT_SOURCE_DIR)
    {
        const TString<MetaArena> srcDirText = ConvertString(tempArena, MStringView(NWB_PROJECT_SOURCE_DIR "/__cmake/slang"));
        const ::Path<MetaArena> cmakeSlangDir(tempArena, TStringView(srcDirText.data(), srcDirText.size()));
        if(tryOpenInDir(cmakeSlangDir))
            return true;
    }
#endif

    if(const auto vulkanSdk = ReadEnvironmentVariable(tempArena, "VULKAN_SDK"); vulkanSdk && vulkanSdk->has_value() && !vulkanSdk->value().empty()){
        const TString<MetaArena> nativeSdk = ConvertString(tempArena, MStringView((*vulkanSdk)->data(), (*vulkanSdk)->size()));
        const ::Path<MetaArena> sdkDir(tempArena, TStringView(nativeSdk.data(), nativeSdk.size()));
#if defined(FOUNDATION_PLATFORM_WINDOWS)
        const TStringView subDirs[] = { FOUNDATION_TEXT("Bin") };
#else
        const TStringView subDirs[] = { FOUNDATION_TEXT("lib") };
#endif
        for(const TStringView sub : subDirs){
            if(tryOpenInDir(sdkDir / sub))
                return true;
        }
    }

    for(const MStringView libName : s_LibNames){
        MString nameZ(libName.data(), libName.size(), tempArena);
        if(TryOpenSystemLibraryName(nameZ.c_str(), tempArena, state))
            return true;
    }

    outError.assign("failed to load Slang compiler shared library for shader 'extern' resolution");
    return false;
}

[[nodiscard]] b8 BindAllSlangSymbols(SlangRuntimeState& state, MString& outError){
    return BindSymbol(state, state.api.createGlobalSession2, "slang_createGlobalSession2", outError)
        && BindSymbol(state, state.api.declGetName, "spReflectionDecl_getName", outError)
        && BindSymbol(state, state.api.declGetKind, "spReflectionDecl_getKind", outError)
        && BindSymbol(state, state.api.declGetChildrenCount, "spReflectionDecl_getChildrenCount", outError)
        && BindSymbol(state, state.api.declGetChild, "spReflectionDecl_getChild", outError)
        && BindSymbol(state, state.api.declGetType, "spReflection_getTypeFromDecl", outError)
        && BindSymbol(state, state.api.declCastToVariable, "spReflectionDecl_castToVariable", outError)
        && BindSymbol(state, state.api.declCastToFunction, "spReflectionDecl_castToFunction", outError)
        && BindSymbol(state, state.api.declCastToGeneric, "spReflectionDecl_castToGeneric", outError)
        && BindSymbol(state, state.api.declFindModifier, "spReflectionDecl_findModifier", outError)
        && BindSymbol(state, state.api.fnGetName, "spReflectionFunction_GetName", outError)
        && BindSymbol(state, state.api.fnGetResultType, "spReflectionFunction_GetResultType", outError)
        && BindSymbol(state, state.api.fnGetParameterCount, "spReflectionFunction_GetParameterCount", outError)
        && BindSymbol(state, state.api.fnGetParameter, "spReflectionFunction_GetParameter", outError)
        && BindSymbol(state, state.api.fnFindModifier, "spReflectionFunction_FindModifier", outError)
        && BindSymbol(state, state.api.fnGetGenericContainer, "spReflectionFunction_GetGenericContainer", outError)
        && BindSymbol(state, state.api.fnIsOverloaded, "spReflectionFunction_isOverloaded", outError)
        && BindSymbol(state, state.api.fnGetOverloadCount, "spReflectionFunction_getOverloadCount", outError)
        && BindSymbol(state, state.api.fnGetOverload, "spReflectionFunction_getOverload", outError)
        && BindSymbol(state, state.api.genGetName, "spReflectionGeneric_GetName", outError)
        && BindSymbol(state, state.api.genGetTypeParamCount, "spReflectionGeneric_GetTypeParameterCount", outError)
        && BindSymbol(state, state.api.genGetTypeParam, "spReflectionGeneric_GetTypeParameter", outError)
        && BindSymbol(state, state.api.genGetValueParamCount, "spReflectionGeneric_GetValueParameterCount", outError)
        && BindSymbol(state, state.api.genGetValueParam, "spReflectionGeneric_GetValueParameter", outError)
        && BindSymbol(state, state.api.genGetTypeParamConstraintCount, "spReflectionGeneric_GetTypeParameterConstraintCount", outError)
        && BindSymbol(state, state.api.genGetTypeParamConstraintType, "spReflectionGeneric_GetTypeParameterConstraintType", outError)
        && BindSymbol(state, state.api.genGetInnerDecl, "spReflectionGeneric_GetInnerDecl", outError)
        && BindSymbol(state, state.api.genGetInnerKind, "spReflectionGeneric_GetInnerKind", outError)
        && BindSymbol(state, state.api.varGetName, "spReflectionVariable_GetName", outError)
        && BindSymbol(state, state.api.varGetType, "spReflectionVariable_GetType", outError)
        && BindSymbol(state, state.api.varFindModifier, "spReflectionVariable_FindModifier", outError)
        && BindSymbol(state, state.api.varHasDefaultValue, "spReflectionVariable_HasDefaultValue", outError)
        && BindSymbol(state, state.api.varGetDefaultValueInt, "spReflectionVariable_GetDefaultValueInt", outError)
        && BindSymbol(state, state.api.varGetDefaultValueFloat, "spReflectionVariable_GetDefaultValueFloat", outError)
        && BindSymbol(state, state.api.typeGetKind, "spReflectionType_GetKind", outError)
        && BindSymbol(state, state.api.typeGetFieldCount, "spReflectionType_GetFieldCount", outError)
        && BindSymbol(state, state.api.typeGetFieldByIndex, "spReflectionType_GetFieldByIndex", outError)
        && BindSymbol(state, state.api.typeGetElementCount, "spReflectionType_GetElementCount", outError)
        && BindSymbol(state, state.api.typeGetElementType, "spReflectionType_GetElementType", outError)
        && BindSymbol(state, state.api.typeGetRowCount, "spReflectionType_GetRowCount", outError)
        && BindSymbol(state, state.api.typeGetColumnCount, "spReflectionType_GetColumnCount", outError)
        && BindSymbol(state, state.api.typeGetScalarType, "spReflectionType_GetScalarType", outError)
        && BindSymbol(state, state.api.typeGetResourceResultType, "spReflectionType_GetResourceResultType", outError)
        && BindSymbol(state, state.api.typeGetResourceShape, "spReflectionType_GetResourceShape", outError)
        && BindSymbol(state, state.api.typeGetResourceAccess, "spReflectionType_GetResourceAccess", outError)
        && BindSymbol(state, state.api.typeGetName, "spReflectionType_GetName", outError)
        && BindSymbol(state, state.api.typeGetSpecializedArgCount, "spReflectionType_getSpecializedTypeArgCount", outError)
        && BindSymbol(state, state.api.typeGetSpecializedArgType, "spReflectionType_getSpecializedTypeArgType", outError);
}

[[nodiscard]] SlangRuntimeState& GetState()noexcept{
    static SlangRuntimeState s_State;
    return s_State;
}

[[nodiscard]] b8 EnsureInitializedLocked(SlangRuntimeState& state, MetaArena& errArena, MString& outError){
    if(!state.initialized){
        state.initialized = true;
        MString localErr(errArena);
        if(!LoadSlangLibrary(state, localErr) || !BindAllSlangSymbols(state, localErr)){
            state.loaded = false;
            state.initError.assign(localErr.data(), localErr.size());
        }
        else{
            SlangGlobalSessionDesc desc{};
            desc.structureSize = sizeof(SlangGlobalSessionDesc);
            desc.apiVersion = SLANG_API_VERSION;
            desc.minLanguageVersion = SLANG_LANGUAGE_VERSION_LATEST;
            desc.enableGLSL = false;
            const SlangResult res = state.api.createGlobalSession2(&desc, state.globalSession.writeRef());
            if(SLANG_FAILED(res) || state.globalSession.get() == nullptr){
                state.loaded = false;
                state.initError.assign("failed to create Slang global session for shader 'extern' resolution");
            }
            else{
                state.loaded = true;
            }
        }
    }
    if(!state.loaded){
        outError.assign(state.initError.data(), state.initError.size());
        return false;
    }
    return true;
}

[[nodiscard]] b8 TryCandidatePath(const ::Path<MetaArena>& candidate, MetaArena& arena, MString& outResolvedUtf8){
    const auto resolved = ResolveComparisonPath(candidate);
    const ::Path<MetaArena>& checkPath = resolved ? *resolved : candidate;
    const auto isFile = IsRegularFile(checkPath);
    if(!isFile || !*isFile)
        return false;
    const MString generic = PathToGenericString<MChar>(arena, checkPath);
    if(generic.empty())
        return false;
    outResolvedUtf8.assign(generic.data(), generic.size());
    return true;
}

[[nodiscard]] MString MakeSyntheticModuleName(MetaArena& arena, const MStringView resolvedPath){
    const u64 h = ComputeFnv64Bytes(resolvedPath.data(), resolvedPath.size());
    MString out(arena);
    out.append("nwb_slang_ext_");
    constexpr char s_Hex[] = "0123456789abcdef";
    for(i32 shift = 60; shift >= 0; shift -= 4)
        out.push_back(s_Hex[(h >> static_cast<u32>(shift)) & 0xFu]);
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

b8 SlangRuntime::ResolveHeaderFile(
    const MStringView rawHeaderPath,
    const Span<const MString> searchDirectories,
    MetaArena& arena,
    MString& outResolvedPath,
    MString& outError
){
    outResolvedPath.clear();
    outError.clear();

    const MStringView inner = StripHeaderDelimiters(rawHeaderPath);
    if(inner.empty()){
        outError.assign("empty Slang header path");
        return false;
    }

    const TString<MetaArena> nativeInner = ConvertString(arena, inner);
    const ::Path<MetaArena> relPath(arena, TStringView(nativeInner.data(), nativeInner.size()));
    const b8 isAbs = relPath.isAbsolute();
    if(isAbs){
        if(__hidden_slang_runtime::TryCandidatePath(relPath, arena, outResolvedPath))
            return true;
    }
    else{
        for(const MString& dir : searchDirectories){
            if(dir.empty())
                continue;
            const TString<MetaArena> nativeDir = ConvertString(arena, MStringView(dir.data(), dir.size()));
            const ::Path<MetaArena> candidate = ::Path<MetaArena>(arena, TStringView(nativeDir.data(), nativeDir.size())) / relPath;
            if(__hidden_slang_runtime::TryCandidatePath(candidate, arena, outResolvedPath))
                return true;
        }
        if(__hidden_slang_runtime::TryCandidatePath(relPath, arena, outResolvedPath))
            return true;
    }

    outError.assign("unable to locate Slang header '");
    outError.append(inner.data(), inner.size());
    outError.push_back('\'');
    return false;
}

b8 SlangRuntime::LoadModuleFromFile(
    const MStringView rawHeaderPath,
    const Span<const MString> searchDirectories,
    const Span<const MString> defines,
    MetaArena& arena,
    const SlangApi*& outApi,
    SlangLoadedModule& outModule,
    MString& outError
){
    outApi = nullptr;
    outError.clear();
    outModule.module = nullptr;
    outModule.session = nullptr;
    outModule.resolvedPath.clear();
    outModule.dependencies.clear();

    if(!ResolveHeaderFile(rawHeaderPath, searchDirectories, arena, outModule.resolvedPath, outError))
        return false;

    const TString<MetaArena> nativeResolved = ConvertString(arena, MStringView(outModule.resolvedPath.data(), outModule.resolvedPath.size()));
    const ::Path<MetaArena> diskPath(arena, TStringView(nativeResolved.data(), nativeResolved.size()));

    MString sourceText(arena);
    const auto readRes = ReadTextFile(diskPath, sourceText);
    if(!readRes){
        const auto errMsg = ErrorCodeMessage(arena, readRes.error());
        outError.assign("failed to read Slang header '");
        outError.append(outModule.resolvedPath.data(), outModule.resolvedPath.size());
        outError.append("': ");
        outError.append(errMsg.data(), errMsg.size());
        return false;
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
        const MStringView view(def.data(), def.size());
        if(view.empty())
            continue;
        const usize eqPos = view.find('=');
        if(eqPos != MStringView::npos){
            const MStringView k = view.substr(0u, eqPos);
            const MStringView v = view.substr(eqPos + 1u);
            if(k.empty())
                continue;
            defineNames.emplace_back(k.data(), k.size(), arena);
            defineValues.emplace_back(v.data(), v.size(), arena);
        }
        else{
            defineNames.emplace_back(view.data(), view.size(), arena);
            defineValues.emplace_back("1", arena);
        }
    }
    MVector<slang::PreprocessorMacroDesc> macroDescs(arena);
    macroDescs.reserve(defineNames.size());
    for(usize i = 0u; i < defineNames.size(); ++i)
        macroDescs.push_back(slang::PreprocessorMacroDesc{ defineNames[i].c_str(), defineValues[i].c_str() });

    __hidden_slang_runtime::SlangRuntimeState& state = __hidden_slang_runtime::GetState();
    FutexGuard lock(state.lock);
    if(!__hidden_slang_runtime::EnsureInitializedLocked(state, arena, outError))
        return false;

    slang::TargetDesc targetDesc{};
    targetDesc.structureSize = sizeof(slang::TargetDesc);
    targetDesc.format = SLANG_SPIRV;
    targetDesc.profile = state.globalSession->findProfile("spirv_1_5");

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

    if(SLANG_FAILED(state.globalSession->createSession(sessionDesc, outModule.session.writeRef())) || outModule.session.get() == nullptr){
        outError.assign("failed to create Slang compilation session for '");
        outError.append(outModule.resolvedPath.data(), outModule.resolvedPath.size());
        outError.push_back('\'');
        return false;
    }

    const MString moduleName = __hidden_slang_runtime::MakeSyntheticModuleName(arena, MStringView(outModule.resolvedPath.data(), outModule.resolvedPath.size()));
    Slang::ComPtr<ISlangBlob> diagBlob;
    outModule.module = outModule.session->loadModuleFromSourceString(
        moduleName.c_str(),
        outModule.resolvedPath.c_str(),
        sourceText.c_str(),
        diagBlob.writeRef()
    );
    if(!outModule.module){
        outError.assign("Slang compilation failed for header '");
        outError.append(outModule.resolvedPath.data(), outModule.resolvedPath.size());
        outError.push_back('\'');
        if(diagBlob && diagBlob->getBufferSize() > 0u){
            outError.append(":\n");
            const char* text = static_cast<const char*>(diagBlob->getBufferPointer());
            outError.append(text, diagBlob->getBufferSize());
        }
        return false;
    }

    MStringMap<u8> seenDeps(arena);
    CacheDetail::AddExistingUnique(outModule.dependencies, seenDeps, outModule.resolvedPath);
    const SlangInt32 depCount = outModule.module->getDependencyFileCount();
    for(SlangInt32 i = 0; i < depCount; ++i){
        const char* depRaw = outModule.module->getDependencyFilePath(i);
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
                CacheDetail::AddExistingUnique(outModule.dependencies, seenDeps, depGeneric);
        }
    }

    outApi = &state.api;
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

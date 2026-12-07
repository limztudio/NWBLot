// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "adhd_shader_bridge.h"

#include <core/metascript/adhd/bridge_utils.h>
#include <core/metascript/adhd/compiler.h>
#include <core/metascript/adhd/shader_metadata.h>

#include <global/sync.h>

#pragma push_macro("interface")
#undef interface
#include <slang.h>
#include <slang-com-ptr.h>
#pragma pop_macro("interface")


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Impl{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_shader_bridge{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr Name s_BridgeArenaName("impl/assets_shader/adhd_shader_bridge");
inline constexpr usize s_MaxSlangGlobalSessionSlots = 8u;
inline constexpr usize s_SlangBuildTagCapacity = 256u;
using MetaPath = ::Path<Core::Metascript::MetaArena>;

struct SlangGlobalSessionPool final : NoCopy{
    Futex lock;
    ConditionVariableAny available;
    Array<Slang::ComPtr<slang::IGlobalSession>, s_MaxSlangGlobalSessionSlots> sessions;
    Array<b8, s_MaxSlangGlobalSessionSlots> inUse = {};
    Array<char, s_SlangBuildTagCapacity> buildTagBuffer = {};
    usize buildTagLength = 0u;
    b8 hasBuildTag = false;

    ~SlangGlobalSessionPool(){
        for(usize i = 0u; i < this->sessions.size(); ++i)
            this->sessions[i] = nullptr;
    }
};

[[nodiscard]] SlangGlobalSessionPool& QuerySlangGlobalSessionPool()noexcept{
    static SlangGlobalSessionPool s_Pool;
    return s_Pool;
}

class ScopedSlangGlobalSession final : NoCopy{
public:
    ScopedSlangGlobalSession()noexcept = default;
    ~ScopedSlangGlobalSession(){
        this->release();
    }

    [[nodiscard]] b8 acquire(slang::IGlobalSession*& outSession)noexcept{
        outSession = nullptr;
        this->release();

        SlangGlobalSessionPool& pool = QuerySlangGlobalSessionPool();
        UniqueLock<Futex> guard(pool.lock);
        usize slot = s_MaxSlangGlobalSessionSlots;
        for(;;){
            for(usize i = 0u; i < s_MaxSlangGlobalSessionSlots; ++i){
                if(!pool.inUse[i]){
                    slot = i;
                    break;
                }
            }
            if(slot < s_MaxSlangGlobalSessionSlots)
                break;
            pool.available.wait(guard);
        }

        if(!pool.sessions[slot]){
            SlangGlobalSessionDesc desc{};
            desc.structureSize = sizeof(SlangGlobalSessionDesc);
            desc.apiVersion = SLANG_API_VERSION;
            desc.minLanguageVersion = SLANG_LANGUAGE_VERSION_LATEST;
            desc.enableGLSL = false;
            const SlangResult createResult = ::slang_createGlobalSession2(&desc, pool.sessions[slot].writeRef());
            if(SLANG_FAILED(createResult) || !pool.sessions[slot]){
                pool.sessions[slot] = nullptr;
                return false;
            }
            if(!pool.hasBuildTag){
                const char* rawTag = pool.sessions[slot]->getBuildTagString();
                if(rawTag && rawTag[0] != '\0'){
                    const usize rawLength = FOUNDATION_STRLEN(rawTag);
                    const usize copyLength = rawLength < (s_SlangBuildTagCapacity - 1u) ? rawLength : (s_SlangBuildTagCapacity - 1u);
                    if(copyLength > 0u)
                        FOUNDATION_MEMCPY(pool.buildTagBuffer.data(), pool.buildTagBuffer.size(), rawTag, copyLength);
                    pool.buildTagBuffer[copyLength] = '\0';
                    pool.buildTagLength = copyLength;
                    pool.hasBuildTag = true;
                }
            }
        }

        pool.inUse[slot] = true;
        this->m_slot = slot;
        outSession = pool.sessions[slot].get();
        return true;
    }

    void release()noexcept{
        if(this->m_slot >= s_MaxSlangGlobalSessionSlots)
            return;

        SlangGlobalSessionPool& pool = QuerySlangGlobalSessionPool();
        {
            UniqueLock<Futex> guard(pool.lock);
            pool.inUse[this->m_slot] = false;
            this->m_slot = s_MaxSlangGlobalSessionSlots;
        }
        pool.available.notify_one();
    }


private:
    usize m_slot = s_MaxSlangGlobalSessionSlots;
};

[[nodiscard]] b8 MapSlangStageEnum(const AStringView slangStage, SlangStage& outStage)noexcept{
    struct StageEntry{
        AStringView name;
        SlangStage stage;
    };
    static constexpr Array<StageEntry, 14u> s_StageEntries{ {
        { "vertex", SLANG_STAGE_VERTEX },
        { "hull", SLANG_STAGE_HULL },
        { "domain", SLANG_STAGE_DOMAIN },
        { "geometry", SLANG_STAGE_GEOMETRY },
        { "fragment", SLANG_STAGE_FRAGMENT },
        { "compute", SLANG_STAGE_COMPUTE },
        { "amplification", SLANG_STAGE_AMPLIFICATION },
        { "mesh", SLANG_STAGE_MESH },
        { "raygeneration", SLANG_STAGE_RAY_GENERATION },
        { "anyhit", SLANG_STAGE_ANY_HIT },
        { "closesthit", SLANG_STAGE_CLOSEST_HIT },
        { "miss", SLANG_STAGE_MISS },
        { "intersection", SLANG_STAGE_INTERSECTION },
        { "callable", SLANG_STAGE_CALLABLE },
    } };
    for(const StageEntry& entry : s_StageEntries){
        if(entry.name == slangStage){
            outStage = entry.stage;
            return true;
        }
    }
    return false;
}

void AppendSlangDiagnosticBlob(slang::IBlob* blob, AString<::ArenaBase>& outDiagnostics){
    if(!blob || blob->getBufferSize() == 0u)
        return;
    const char* text = static_cast<const char*>(blob->getBufferPointer());
    if(!text)
        return;
    usize len = blob->getBufferSize();
    while(len > 0u && text[len - 1u] == '\0')
        --len;
    if(len == 0u)
        return;
    if(!outDiagnostics.empty() && outDiagnostics.back() != '\n')
        outDiagnostics.push_back('\n');
    outDiagnostics.append(text, len);
}

void AppendPreDiagnosticError(const AStringView message, AString<::ArenaBase>& outDiagnostics){
    if(message.empty())
        return;
    if(!outDiagnostics.empty() && outDiagnostics.back() != '\n')
        outDiagnostics.push_back('\n');
    outDiagnostics.append(message.data(), message.size());
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


AStringView AdhdShaderCompilerVersionTag()noexcept{
    return AStringView(NWB_ADHD_COMPILER_VERSION);
}

AStringView SlangCompilerBuildTag()noexcept{
    __hidden_adhd_shader_bridge::SlangGlobalSessionPool& pool = __hidden_adhd_shader_bridge::QuerySlangGlobalSessionPool();
    {
        UniqueLock<Futex> guard(pool.lock);
        if(pool.hasBuildTag)
            return AStringView(pool.buildTagBuffer.data(), pool.buildTagLength);
    }

    __hidden_adhd_shader_bridge::ScopedSlangGlobalSession sessionGuard;
    slang::IGlobalSession* globalSession = nullptr;
    if(!sessionGuard.acquire(globalSession))
        return AStringView{};

    UniqueLock<Futex> guard(pool.lock);
    if(!pool.hasBuildTag)
        return AStringView{};
    return AStringView(pool.buildTagBuffer.data(), pool.buildTagLength);
}

Span<const AStringView> Spirv15BaselineCapabilities()noexcept{
    using namespace Core::Metascript::Adhd;
    return Span<const AStringView>(s_Spirv15BaselineCapabilities.data(), s_Spirv15BaselineCapabilities.size());
}

b8 ScanAdhdShaderSourceDirectives(
    const AStringView sourceText,
    Vector<AdhdScannedSourceDirective, ::ArenaBase>& outDirectives
){
    using namespace Core::Metascript;

    outDirectives.clear();
    MetaArena metaArena(__hidden_adhd_shader_bridge::s_BridgeArenaName);
    MVector<Adhd::ScannedSourceDirective> scanned(metaArena);
    if(!Adhd::ShaderMetadataExtractor::ScanSourceDirectives(
        MStringView(sourceText.data(), sourceText.size()),
        metaArena,
        scanned
    ))
        return false;

    ::ArenaBase& outArena = outDirectives.get_allocator().arena();
    outDirectives.reserve(scanned.size());
    for(const Adhd::ScannedSourceDirective& src : scanned){
        AdhdScannedSourceDirective& dst = outDirectives.emplace_back(outArena);
        dst.name.assign(src.name.data(), src.name.size());
        dst.rawLine.assign(src.rawLine.data(), src.rawLine.size());
        dst.kind = static_cast<ShaderBinaryPayload::IncludeKind::Enum>(static_cast<u8>(src.kind));
        dst.isSlangHeader = src.isSlangHeader;
    }
    return true;
}

namespace __hidden_adhd_shader_bridge{

[[nodiscard]] Core::Metascript::MVector<Core::Metascript::MString> BuildMacroDefinitions(
    Core::Metascript::MetaArena& metaArena,
    const Span<const ShaderBinaryPayload::ShaderMacroDefinition> defines
){
    using namespace Core::Metascript;

    MVector<MString> macroDefs(metaArena);
    macroDefs.reserve(defines.size());
    for(const ShaderBinaryPayload::ShaderMacroDefinition& def : defines){
        if(def.name.empty())
            continue;
        MString defText(metaArena);
        defText.reserve(def.name.size() + 1u + def.value.size());
        defText.append(def.name.data(), def.name.size());
        if(!def.value.empty()){
            defText.push_back('=');
            defText.append(def.value.data(), def.value.size());
        }
        macroDefs.push_back(Move(defText));
    }
    return macroDefs;
}

} // namespace __hidden_adhd_shader_bridge


b8 ExtractAdhdShaderMetadataWithDefinesViews(
    const TStringView sourcePathText,
    const TStringView repoRootText,
    const Span<const ShaderBinaryPayload::ShaderMacroDefinition> defines,
    Vector<AdhdExtractedShaderEntry, ::ArenaBase>& outEntries,
    AString<::ArenaBase>& outErrorMessage
){
    using namespace Core::Metascript;

    outEntries.clear();
    outErrorMessage.clear();

    MetaArena metaArena(__hidden_adhd_shader_bridge::s_BridgeArenaName);
    __hidden_adhd_shader_bridge::MetaPath effectiveSourcePath(metaArena);
    MString sourceGeneric(metaArena);
    MString sourceText(metaArena);
    if(!Adhd::ReadAdhdBridgeSourceFile(
        sourcePathText,
        true,
        "ADHD shader source",
        metaArena,
        effectiveSourcePath,
        sourceGeneric,
        sourceText,
        outErrorMessage
    ))
        return false;

    MStringView relPath(sourceGeneric.data(), sourceGeneric.size());
    if(!repoRootText.empty()){
        const __hidden_adhd_shader_bridge::MetaPath localRepoPath(metaArena, repoRootText);
        const auto resolvedRepo = ResolveComparisonPath(localRepoPath);
        const __hidden_adhd_shader_bridge::MetaPath& effectiveRepoPath = resolvedRepo ? *resolvedRepo : localRepoPath;
        MString repoGeneric = PathToGenericString<MChar>(metaArena, effectiveRepoPath);
        while(repoGeneric.size() > 1u && repoGeneric.back() == '/')
            repoGeneric.pop_back();
        if(!repoGeneric.empty() && relPath.size() > repoGeneric.size() + 1u){
            const MStringView prefix(repoGeneric.data(), repoGeneric.size());
            if(SameGenericPrefixText(relPath.substr(0u, prefix.size()), prefix) && relPath[prefix.size()] == '/')
                relPath.remove_prefix(prefix.size() + 1u);
        }
    }

    const MVector<MString> macroDefs = __hidden_adhd_shader_bridge::BuildMacroDefinitions(metaArena, defines);
    static constexpr Array<MStringView, 3u> s_ImplReservedShaderDefines = {{
        "NWB_CAUSTIC_PHOTON_TRANSPORT",
        "NWB_CSG_ENABLED",
        "NWB_MESH_SHADER_EMULATION_COMPUTE",
    }};
    Adhd::ShaderMetadataOptions metaOpts;
    metaOpts.macroDefinitions = Span<const MString>(macroDefs.data(), macroDefs.size());
    metaOpts.reservedDefines = Span<const MStringView>(s_ImplReservedShaderDefines.data(), s_ImplReservedShaderDefines.size());
    metaOpts.meshComputeEmulationDefine = "NWB_MESH_SHADER_EMULATION_COMPUTE";
    MVector<Adhd::ExtractedShaderEntry> extracted(metaArena);
    MVector<ParseError> errors(metaArena);
    if(!Adhd::ShaderMetadataExtractor::ExtractFromSource(
        MStringView(sourceText.data(), sourceText.size()),
        relPath,
        metaArena,
        extracted,
        errors,
        metaOpts
    )){
        Adhd::FormatAdhdBridgeErrors(AStringView(sourceGeneric.data(), sourceGeneric.size()), errors, "ADHD shader compilation failed with no diagnostics", outErrorMessage);
        return false;
    }
    if(extracted.empty()){
        outErrorMessage.assign("ADHD shader source '");
        outErrorMessage.append(sourceGeneric.data(), sourceGeneric.size());
        outErrorMessage.append("' declares no [shader(...)], [gpu_kernel], [gpu_pipeline], or gpu_for entrypoints");
        return false;
    }

    ::ArenaBase& outArena = outEntries.get_allocator().arena();
    outEntries.reserve(extracted.size());
    for(const Adhd::ExtractedShaderEntry& src : extracted){
        AdhdExtractedShaderEntry& dst = outEntries.emplace_back(outArena);
        dst.name.assign(src.name.data(), src.name.size());
        dst.archiveStage.assign(src.stage.data(), src.stage.size());
        dst.entryPoint.assign(src.entryPoint.data(), src.entryPoint.size());
        dst.meshComputeShadowEntryPoint.assign(src.meshComputeShadowEntryPoint.data(), src.meshComputeShadowEntryPoint.size());
        dst.sourcePath.assign(sourceGeneric.data(), sourceGeneric.size());
        if(src.optimizationLevel == "none")
            dst.optimizationLevel = ShaderBinaryPayload::ShaderOptimizationLevel::None;
        else if(src.optimizationLevel == "high")
            dst.optimizationLevel = ShaderBinaryPayload::ShaderOptimizationLevel::High;
        else if(src.optimizationLevel == "maximal")
            dst.optimizationLevel = ShaderBinaryPayload::ShaderOptimizationLevel::Maximal;
        else
            dst.optimizationLevel = ShaderBinaryPayload::ShaderOptimizationLevel::Default;
        dst.defines.reserve(src.defines.size());
        for(const Adhd::ExtractedShaderDefine& srcDef : src.defines){
            AdhdExtractedShaderDefine& dstDef = dst.defines.emplace_back(outArena);
            dstDef.name.assign(srcDef.name.data(), srcDef.name.size());
            dstDef.values.reserve(srcDef.values.size());
            for(const MString& srcVal : srcDef.values)
                dstDef.values.emplace_back(srcVal.data(), srcVal.size(), outArena);
        }
    }
    return true;
}

b8 CompileAdhdShaderToSlang(
    const ::Path<::ArenaBase>& sourcePath,
    const AStringView entryPoint,
    const Span<const ::Path<::ArenaBase>> includeDirectories,
    const Span<const ShaderBinaryPayload::ShaderMacroDefinition> defines,
    AString<::ArenaBase>& outSlangSource,
    b8& outUsesRayQuery,
    b8& outHasExternalIncludes,
    AString<::ArenaBase>& outErrorMessage
){
    using namespace Core::Metascript;

    outSlangSource.clear();
    outUsesRayQuery = false;
    outHasExternalIncludes = false;
    outErrorMessage.clear();

    MetaArena metaArena(__hidden_adhd_shader_bridge::s_BridgeArenaName);
    __hidden_adhd_shader_bridge::MetaPath effectiveSourcePath(metaArena);
    MString sourceGeneric(metaArena);
    MString sourceText(metaArena);
    if(!Adhd::ReadAdhdBridgeSourceFile(
        sourcePath.native(),
        false,
        "ADHD shader source",
        metaArena,
        effectiveSourcePath,
        sourceGeneric,
        sourceText,
        outErrorMessage
    ))
        return false;

    const MString parentDirGeneric = PathToGenericString<MChar>(metaArena, effectiveSourcePath.parentPath());
    Adhd::AdhdBridgeIncludeResolver resolver(
        true,
        MStringView(parentDirGeneric.data(), parentDirGeneric.size()),
        includeDirectories,
        metaArena
    );

    const MVector<MString> macroDefs = __hidden_adhd_shader_bridge::BuildMacroDefinitions(metaArena, defines);

    MVector<MString> slangIncludeDirs(metaArena);
    slangIncludeDirs.reserve(1u + resolver.includeDirs().size());
    if(!parentDirGeneric.empty())
        slangIncludeDirs.push_back(parentDirGeneric);
    for(const MString& dir : resolver.includeDirs())
        slangIncludeDirs.push_back(dir);

    Adhd::Compiler::CompileOptions options;
    options.source = MStringView(sourceText.data(), sourceText.size());
    options.virtualFilePath = MStringView(sourceGeneric.data(), sourceGeneric.size());
    options.includeResolver = &resolver;
    options.macroDefinitions = Span<const MString>(macroDefs.data(), macroDefs.size());
    options.slangIncludeDirectories = Span<const MString>(slangIncludeDirs.data(), slangIncludeDirs.size());
    options.slangDefines = Span<const MString>(macroDefs.data(), macroDefs.size());
    options.enableAutoProjectCppIncludes = false;
    options.emitCpp = false;
    options.allowShaderFragmentIncludes = true;

    Adhd::CompileResult result(metaArena);
    if(!Adhd::Compiler::Compile(options, metaArena, result)){
        Adhd::FormatAdhdBridgeErrors(AStringView(sourceGeneric.data(), sourceGeneric.size()), result.errors, "ADHD shader compilation failed with no diagnostics", outErrorMessage);
        return false;
    }
    if(result.generatedSlang.empty()){
        outErrorMessage.assign("ADHD shader source '");
        outErrorMessage.append(sourceGeneric.data(), sourceGeneric.size());
        outErrorMessage.append("' produced no GPU shader code");
        return false;
    }

    outHasExternalIncludes = result.slangMetadata.hasExternalIncludes;
    const MStringView epView(entryPoint.data(), entryPoint.size());
    for(const Adhd::CompiledShaderEntrypointInfo& info : result.slangMetadata.entrypoints){
        if(!epView.empty() && MStringView(info.entryPoint.data(), info.entryPoint.size()) != epView)
            continue;
        if((info.capabilityMask & Adhd::ShaderCapabilityBit::SpvRayQueryKHR) != 0u){
            outUsesRayQuery = true;
            break;
        }
    }

    outSlangSource.assign(result.generatedSlang.data(), result.generatedSlang.size());
    return true;
}

b8 QueryShaderDiskFileStamp(
    const ::Path<::ArenaBase>& filePath,
    u64& outFileSize,
    u64& outMtimeLow,
    u64& outMtimeHigh
)noexcept{
    Core::Metascript::MetaArena metaArena(__hidden_adhd_shader_bridge::s_BridgeArenaName);
    const __hidden_adhd_shader_bridge::MetaPath diskPath(metaArena, filePath);
    return Core::Metascript::Adhd::CacheDetail::QueryDiskFileStamp(diskPath, outFileSize, outMtimeLow, outMtimeHigh);
}

b8 CompileSlangSourceToSpirv(
    const AStringView loweredSlang,
    const ::Path<::ArenaBase>& sourcePath,
    const AStringView entryPoint,
    const AStringView slangStage,
    const Span<const AStringView> compilerArguments,
    const Span<const ::Path<::ArenaBase>> includeDirectories,
    const Span<const ShaderBinaryPayload::ShaderMacroDefinition> defines,
    const b8 defineFinalMacro,
    Vector<u8, ::ArenaBase>& outBytecode,
    AString<::ArenaBase>& outDiagnostics
){
    using namespace Core::Metascript;

    outBytecode.clear();
    outDiagnostics.clear();

    SlangStage stageEnum = SLANG_STAGE_NONE;
    if(!__hidden_adhd_shader_bridge::MapSlangStageEnum(slangStage, stageEnum)){
        __hidden_adhd_shader_bridge::AppendPreDiagnosticError("unsupported Slang shader stage", outDiagnostics);
        return false;
    }
    if(loweredSlang.find('\0') != AStringView::npos || entryPoint.find('\0') != AStringView::npos){
        __hidden_adhd_shader_bridge::AppendPreDiagnosticError("shader source or entry point contains an embedded null byte", outDiagnostics);
        return false;
    }

    __hidden_adhd_shader_bridge::ScopedSlangGlobalSession sessionGuard;
    slang::IGlobalSession* globalSession = nullptr;
    if(!sessionGuard.acquire(globalSession)){
        __hidden_adhd_shader_bridge::AppendPreDiagnosticError("failed to initialize Slang global session", outDiagnostics);
        return false;
    }

    MetaArena metaArena(__hidden_adhd_shader_bridge::s_BridgeArenaName);

    MString sourceZ(loweredSlang.data(), loweredSlang.size(), metaArena);
    MString entryPointZ(entryPoint.data(), entryPoint.size(), metaArena);
    const __hidden_adhd_shader_bridge::MetaPath localSourcePath(metaArena, sourcePath);
    MString sourcePathGeneric = PathToGenericString<MChar>(metaArena, localSourcePath);
    if(sourcePathGeneric.empty())
        sourcePathGeneric.assign("module.slang");

    MVector<MString> argStrings(metaArena);
    argStrings.reserve(compilerArguments.size());
    MVector<const char*> argPointers(metaArena);
    argPointers.reserve(compilerArguments.size());
    for(const AStringView arg : compilerArguments){
        argStrings.emplace_back(arg.data(), arg.size(), metaArena);
        argPointers.push_back(argStrings.back().c_str());
    }

    slang::SessionDesc sessionDesc{};
    sessionDesc.structureSize = sizeof(slang::SessionDesc);
    Slang::ComPtr<ISlangUnknown> auxAllocation;
    const SlangResult parseResult = globalSession->parseCommandLineArguments(
        static_cast<int>(argPointers.size()),
        argPointers.empty() ? nullptr : argPointers.data(),
        &sessionDesc,
        auxAllocation.writeRef()
    );
    if(SLANG_FAILED(parseResult)){
        __hidden_adhd_shader_bridge::AppendPreDiagnosticError("failed to parse Slang compiler arguments", outDiagnostics);
        return false;
    }

    sessionDesc.defaultMatrixLayoutMode = SLANG_MATRIX_LAYOUT_COLUMN_MAJOR;

    const __hidden_adhd_shader_bridge::MetaPath sourceParent = localSourcePath.parentPath();
    MVector<MString> searchPathStrings(metaArena);
    searchPathStrings.reserve((sourceParent.empty() ? 0u : 1u) + includeDirectories.size());
    if(!sourceParent.empty()){
        MString parentText = PathToGenericString<MChar>(metaArena, sourceParent);
        if(!parentText.empty())
            searchPathStrings.push_back(Move(parentText));
    }
    for(const ::Path<::ArenaBase>& dir : includeDirectories){
        const __hidden_adhd_shader_bridge::MetaPath localDir(metaArena, dir);
        MString dirText = PathToGenericString<MChar>(metaArena, localDir);
        if(!dirText.empty())
            searchPathStrings.push_back(Move(dirText));
    }
    MVector<const char*> searchPathPtrs(metaArena);
    searchPathPtrs.reserve(searchPathStrings.size());
    for(const MString& dirText : searchPathStrings)
        searchPathPtrs.push_back(dirText.c_str());
    sessionDesc.searchPaths = searchPathPtrs.empty() ? nullptr : searchPathPtrs.data();
    sessionDesc.searchPathCount = static_cast<SlangInt>(searchPathPtrs.size());

    MVector<MString> macroNames(metaArena);
    MVector<MString> macroValues(metaArena);
    macroNames.reserve(defines.size() + (defineFinalMacro ? 1u : 0u));
    macroValues.reserve(defines.size() + (defineFinalMacro ? 1u : 0u));
    if(defineFinalMacro){
        macroNames.emplace_back("NWB_FINAL", metaArena);
        macroValues.emplace_back("1", metaArena);
    }
    for(const ShaderBinaryPayload::ShaderMacroDefinition& def : defines){
        if(def.name.empty())
            continue;
        macroNames.emplace_back(def.name.data(), def.name.size(), metaArena);
        if(!def.value.empty())
            macroValues.emplace_back(def.value.data(), def.value.size(), metaArena);
        else
            macroValues.emplace_back("1", metaArena);
    }
    MVector<slang::PreprocessorMacroDesc> macroDescs(metaArena);
    macroDescs.reserve(macroNames.size());
    for(usize i = 0u; i < macroNames.size(); ++i)
        macroDescs.push_back(slang::PreprocessorMacroDesc{ macroNames[i].c_str(), macroValues[i].c_str() });
    sessionDesc.preprocessorMacros = macroDescs.empty() ? nullptr : macroDescs.data();
    sessionDesc.preprocessorMacroCount = static_cast<SlangInt>(macroDescs.size());

    Slang::ComPtr<slang::ISession> session;
    const SlangResult createSessionResult = globalSession->createSession(sessionDesc, session.writeRef());
    if(SLANG_FAILED(createSessionResult) || !session){
        __hidden_adhd_shader_bridge::AppendPreDiagnosticError("failed to create Slang compilation session", outDiagnostics);
        return false;
    }

    Slang::ComPtr<slang::IBlob> loadDiagBlob;
    slang::IModule* module = session->loadModuleFromSourceString(
        "nwb_shader_module",
        sourcePathGeneric.c_str(),
        sourceZ.c_str(),
        loadDiagBlob.writeRef()
    );
    __hidden_adhd_shader_bridge::AppendSlangDiagnosticBlob(loadDiagBlob.get(), outDiagnostics);
    if(!module){
        if(outDiagnostics.empty())
            __hidden_adhd_shader_bridge::AppendPreDiagnosticError("Slang failed to load lowered shader module", outDiagnostics);
        return false;
    }

    Slang::ComPtr<slang::IEntryPoint> entryPointComponent;
    Slang::ComPtr<slang::IBlob> entryDiagBlob;
    const SlangResult entryResult = module->findAndCheckEntryPoint(
        entryPointZ.c_str(),
        stageEnum,
        entryPointComponent.writeRef(),
        entryDiagBlob.writeRef()
    );
    __hidden_adhd_shader_bridge::AppendSlangDiagnosticBlob(entryDiagBlob.get(), outDiagnostics);
    if(SLANG_FAILED(entryResult) || !entryPointComponent){
        if(outDiagnostics.empty())
            __hidden_adhd_shader_bridge::AppendPreDiagnosticError("Slang failed to resolve or check shader entry point", outDiagnostics);
        return false;
    }

    slang::IComponentType* componentTypes[2] = { module, entryPointComponent.get() };
    Slang::ComPtr<slang::IComponentType> compositeProgram;
    Slang::ComPtr<slang::IBlob> compositeDiagBlob;
    const SlangResult compositeResult = session->createCompositeComponentType(
        componentTypes,
        2,
        compositeProgram.writeRef(),
        compositeDiagBlob.writeRef()
    );
    __hidden_adhd_shader_bridge::AppendSlangDiagnosticBlob(compositeDiagBlob.get(), outDiagnostics);
    if(SLANG_FAILED(compositeResult) || !compositeProgram){
        if(outDiagnostics.empty())
            __hidden_adhd_shader_bridge::AppendPreDiagnosticError("Slang failed to compose shader component program", outDiagnostics);
        return false;
    }

    Slang::ComPtr<slang::IComponentType> linkedProgram;
    Slang::ComPtr<slang::IBlob> linkDiagBlob;
    const SlangResult linkResult = compositeProgram->link(linkedProgram.writeRef(), linkDiagBlob.writeRef());
    __hidden_adhd_shader_bridge::AppendSlangDiagnosticBlob(linkDiagBlob.get(), outDiagnostics);
    if(SLANG_FAILED(linkResult) || !linkedProgram){
        if(outDiagnostics.empty())
            __hidden_adhd_shader_bridge::AppendPreDiagnosticError("Slang failed to link shader program", outDiagnostics);
        return false;
    }

    Slang::ComPtr<slang::IBlob> spirvBlob;
    Slang::ComPtr<slang::IBlob> codeDiagBlob;
    const SlangResult codeResult = linkedProgram->getEntryPointCode(0, 0, spirvBlob.writeRef(), codeDiagBlob.writeRef());
    __hidden_adhd_shader_bridge::AppendSlangDiagnosticBlob(codeDiagBlob.get(), outDiagnostics);
    if(SLANG_FAILED(codeResult) || !spirvBlob || spirvBlob->getBufferSize() == 0u || !spirvBlob->getBufferPointer()){
        if(outDiagnostics.empty())
            __hidden_adhd_shader_bridge::AppendPreDiagnosticError("Slang failed to emit SPIR-V entry point bytecode", outDiagnostics);
        return false;
    }

    const u8* bytes = static_cast<const u8*>(spirvBlob->getBufferPointer());
    outBytecode.assign(bytes, bytes + spirvBlob->getBufferSize());
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


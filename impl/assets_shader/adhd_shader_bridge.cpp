// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "adhd_shader_bridge.h"

#include <core/alloc/scratch.h>
#include <core/assets/asset_producer_fingerprint.h>
#include <core/metascript/adhd/bridge_utils.h>
#include <core/metascript/adhd/cache_utils.h>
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
inline constexpr usize s_AdhdVersionTagCapacity = 128u;
inline constexpr char s_HexDigits[] = "0123456789abcdef";
using MetaPath = ::Path<Core::Metascript::MetaArena>;

struct AdhdCompilerVersionTagCache final : NoCopy{
    Futex lock;
    Array<char, s_AdhdVersionTagCapacity> tagBuffer = {};
    usize tagLength = 0u;
    b8 initialized = false;
};

[[nodiscard]] AdhdCompilerVersionTagCache& QueryAdhdCompilerVersionTagCache()noexcept{
    static AdhdCompilerVersionTagCache s_Cache;
    return s_Cache;
}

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

void ResolveRepoRelativeVirtualPath(
    const TStringView repoRootText,
    const AStringView virtualSourcePath,
    const Core::Metascript::MString& sourceGeneric,
    Core::Metascript::MetaArena& metaArena,
    Core::Metascript::MString& outRepoGeneric,
    Core::Metascript::MStringView& outRelPath
){
    outRepoGeneric.clear();
    outRelPath = Core::Metascript::MStringView(sourceGeneric.data(), sourceGeneric.size());
    const b8 hasVirtualSourcePath = !virtualSourcePath.empty();
    if(hasVirtualSourcePath)
        outRelPath = Core::Metascript::MStringView(virtualSourcePath.data(), virtualSourcePath.size());
    if(repoRootText.empty())
        return;

    const MetaPath localRepoPath(metaArena, repoRootText);
    const auto resolvedRepo = ResolveComparisonPath(localRepoPath);
    const MetaPath& effectiveRepoPath = resolvedRepo ? *resolvedRepo : localRepoPath;
    outRepoGeneric = PathToGenericString<Core::Metascript::MChar>(metaArena, effectiveRepoPath);
    while(outRepoGeneric.size() > 1u && outRepoGeneric.back() == '/')
        outRepoGeneric.pop_back();
    if(!outRepoGeneric.empty() && !hasVirtualSourcePath && outRelPath.size() > outRepoGeneric.size() + 1u){
        const Core::Metascript::MStringView prefix(outRepoGeneric.data(), outRepoGeneric.size());
        if(SameGenericPrefixText(outRelPath.substr(0u, prefix.size()), prefix) && outRelPath[prefix.size()] == '/')
            outRelPath.remove_prefix(prefix.size() + 1u);
    }
}

void BuildReservedDefineViews(
    const Span<const AStringView> reservedDefines,
    Core::Metascript::MVector<Core::Metascript::MStringView>& outViews
){
    outViews.clear();
    outViews.reserve(reservedDefines.size());
    for(const AStringView def : reservedDefines){
        if(!def.empty())
            outViews.push_back(Core::Metascript::MStringView(def.data(), def.size()));
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


AStringView AdhdShaderCompilerVersionTag()noexcept{
    __hidden_adhd_shader_bridge::AdhdCompilerVersionTagCache& cache = __hidden_adhd_shader_bridge::QueryAdhdCompilerVersionTagCache();
    UniqueLock<Futex> guard(cache.lock);
    if(!cache.initialized){
        cache.tagLength = 0u;
        cache.tagBuffer[0u] = '\0';
        try{
            Core::Alloc::ScratchArena scratchArena;
            b8 resolved = true;
            Sha256Digest producerDigest{};
            Core::Assets::AssetProducerFingerprint::Resolve(scratchArena, resolved, producerDigest);
            if(resolved){
                static constexpr AStringView s_VersionPrefix(NWB_ADHD_COMPILER_VERSION);
                static_assert(s_VersionPrefix.size() + 1u + Sha256Digest::s_HexTextLength < __hidden_adhd_shader_bridge::s_AdhdVersionTagCapacity);
                usize cursor = 0u;
                if(!s_VersionPrefix.empty()){
                    FOUNDATION_MEMCPY(cache.tagBuffer.data(), cache.tagBuffer.size(), s_VersionPrefix.data(), s_VersionPrefix.size());
                    cursor += s_VersionPrefix.size();
                }
                cache.tagBuffer[cursor++] = '+';
                for(u32 i = 0u; i < Sha256Digest::s_ByteCount; ++i){
                    const u8 byte = producerDigest.bytes[i];
                    cache.tagBuffer[cursor++] = __hidden_adhd_shader_bridge::s_HexDigits[(byte >> 4u) & 0x0Fu];
                    cache.tagBuffer[cursor++] = __hidden_adhd_shader_bridge::s_HexDigits[byte & 0x0Fu];
                }
                cache.tagBuffer[cursor] = '\0';
                cache.tagLength = cursor;
            }
        }
        catch(...){
            cache.tagLength = 0u;
            cache.tagBuffer[0u] = '\0';
        }
        cache.initialized = true;
    }
    return AStringView(cache.tagBuffer.data(), cache.tagLength);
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

AStringView SpirvTargetProfileForCapabilities(const u32 capabilityMask)noexcept{
    using namespace Core::Metascript::Adhd;
    for(const ShaderCapabilityInfo& entry : s_ShaderCapabilityTable){
        if((capabilityMask & entry.bit) != 0u && entry.requiresSpirv16)
            return s_Spirv16TargetProfile;
    }
    return s_Spirv15TargetProfile;
}

void CollectSpirvCapabilitiesForMask(const u32 capabilityMask, Vector<AStringView, ::ArenaBase>& outCapabilities){
    outCapabilities.clear();
    using namespace Core::Metascript::Adhd;
    b8 addedMemoryModel = false;
    for(const ShaderCapabilityInfo& entry : s_ShaderCapabilityTable){
        if((capabilityMask & entry.bit) == 0u)
            continue;
        if(entry.requiresVulkanMemoryModel && !addedMemoryModel){
            outCapabilities.push_back(s_SpvVulkanMemoryModelCapability);
            outCapabilities.push_back(s_SpvReplicatedCompositesCapability);
            addedMemoryModel = true;
        }
        outCapabilities.push_back(entry.slangCapability);
    }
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

b8 ScanAdhdInterfaceDispatchUsages(
    const AStringView sourceText,
    Vector<AString<::ArenaBase>, ::ArenaBase>& outInterfaceNames
){
    using namespace Core::Metascript;

    outInterfaceNames.clear();
    MetaArena metaArena(__hidden_adhd_shader_bridge::s_BridgeArenaName);
    MVector<MString> scanned(metaArena);
    if(!Adhd::ShaderMetadataExtractor::ScanInterfaceDispatchUsages(
        MStringView(sourceText.data(), sourceText.size()),
        metaArena,
        scanned
    ))
        return false;

    ::ArenaBase& outArena = outInterfaceNames.get_allocator().arena();
    outInterfaceNames.reserve(scanned.size());
    for(const MString& name : scanned)
        outInterfaceNames.emplace_back(name.data(), name.size(), outArena);
    return true;
}

b8 ExtractAdhdInterfaceImplClass(
    const ::Path<::ArenaBase>& sourcePath,
    const AStringView targetInterfaceName,
    AString<::ArenaBase>& outClassName,
    AString<::ArenaBase>& outErrorMessage
){
    using namespace Core::Metascript;

    outClassName.clear();
    outErrorMessage.clear();

    MetaArena metaArena(__hidden_adhd_shader_bridge::s_BridgeArenaName);
    __hidden_adhd_shader_bridge::MetaPath effectiveSourcePath(metaArena);
    MString sourceGeneric(metaArena);
    MString sourceText(metaArena);
    if(!Adhd::ReadAdhdBridgeSourceFile(
        sourcePath.native(),
        true,
        "ADHD interface implementation source",
        metaArena,
        effectiveSourcePath,
        sourceGeneric,
        sourceText,
        outErrorMessage
    ))
        return false;

    MVector<MString> classNames(metaArena);
    MVector<ParseError> errors(metaArena);
    if(!Adhd::ShaderMetadataExtractor::ExtractInterfaceImplementers(
        MStringView(sourceText.data(), sourceText.size()),
        MStringView(targetInterfaceName.data(), targetInterfaceName.size()),
        metaArena,
        classNames,
        errors
    )){
        Adhd::FormatAdhdBridgeErrors(AStringView(sourceGeneric.data(), sourceGeneric.size()), errors, "ADHD interface implementation scan failed", outErrorMessage);
        return false;
    }

    if(classNames.empty()){
        outErrorMessage.assign("ADHD source '");
        outErrorMessage.append(sourceGeneric.data(), sourceGeneric.size());
        outErrorMessage.append("' defines no concrete class implementing '");
        outErrorMessage.append(targetInterfaceName.data(), targetInterfaceName.size());
        outErrorMessage.push_back('\'');
        return false;
    }
    if(classNames.size() > 1u){
        outErrorMessage.assign("ADHD source '");
        outErrorMessage.append(sourceGeneric.data(), sourceGeneric.size());
        outErrorMessage.append("' defines multiple classes implementing '");
        outErrorMessage.append(targetInterfaceName.data(), targetInterfaceName.size());
        outErrorMessage.push_back('\'');
        return false;
    }

    outClassName.assign(classNames[0].data(), classNames[0].size());
    return true;
}

b8 FormatAdhdProgrammaticPipelineEntryPoint(
    const AStringView targetName,
    const Span<const AStringView> templateArgs,
    const AStringView stageName,
    AString<::ArenaBase>& outEntryPoint
){
    using namespace Core::Metascript;

    outEntryPoint.clear();
    if(targetName.empty() || templateArgs.empty() || stageName.empty())
        return false;

    MetaArena metaArena(__hidden_adhd_shader_bridge::s_BridgeArenaName);
    MString canonicalArgSig(metaArena);
    for(usize i = 0u; i < templateArgs.size(); ++i){
        if(templateArgs[i].empty())
            return false;
        if(i > 0u)
            canonicalArgSig.push_back(',');
        canonicalArgSig.append(templateArgs[i].data(), templateArgs[i].size());
    }

    const MString mangledSuffix = Adhd::ShaderMetadataExtractor::FormatGpuTemplateMangledSuffix(
        MStringView(canonicalArgSig.data(), canonicalArgSig.size()),
        metaArena
    );
    const MString mangledBase = Adhd::ShaderMetadataExtractor::FormatGpuTemplateEntryBase(
        MStringView(targetName.data(), targetName.size()),
        MStringView(mangledSuffix.data(), mangledSuffix.size()),
        metaArena
    );
    outEntryPoint.reserve(mangledBase.size() + 1u + stageName.size());
    outEntryPoint.append(mangledBase.data(), mangledBase.size());
    outEntryPoint.push_back('_');
    outEntryPoint.append(stageName.data(), stageName.size());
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


b8 ExtractAdhdShaderMetadataViews(
    const TStringView sourcePathText,
    const TStringView repoRootText,
    const AStringView virtualSourcePath,
    const Span<const AStringView> reservedDefines,
    const AStringView meshComputeEmulationDefine,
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

    MVector<MStringView> includeDirsGeneric(metaArena);
    MString repoGeneric(metaArena);
    MStringView relPath;
    __hidden_adhd_shader_bridge::ResolveRepoRelativeVirtualPath(
        repoRootText,
        virtualSourcePath,
        sourceGeneric,
        metaArena,
        repoGeneric,
        relPath
    );
    if(!repoGeneric.empty())
        includeDirsGeneric.push_back(MStringView(repoGeneric.data(), repoGeneric.size()));

    const MString parentDirGeneric = PathToGenericString<MChar>(metaArena, effectiveSourcePath.parentPath());
    Adhd::AdhdBridgeIncludeResolver resolver(
        MStringView(parentDirGeneric.data(), parentDirGeneric.size()),
        Span<const MStringView>(includeDirsGeneric.data(), includeDirsGeneric.size()),
        metaArena,
        MStringView(sourceGeneric.data(), sourceGeneric.size())
    );

    MVector<MStringView> reservedDefineViews(metaArena);
    __hidden_adhd_shader_bridge::BuildReservedDefineViews(reservedDefines, reservedDefineViews);
    Adhd::ShaderMetadataOptions metaOpts;
    metaOpts.reservedDefines = Span<const MStringView>(reservedDefineViews.data(), reservedDefineViews.size());
    metaOpts.meshComputeEmulationDefine = MStringView(meshComputeEmulationDefine.data(), meshComputeEmulationDefine.size());
    metaOpts.includeResolver = &resolver;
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
        outErrorMessage.append("' declares no [gpu_kernel], pipeline stage, or gpu_for entrypoints");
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
    const ::Path<::ArenaBase>& repoRoot,
    const AStringView entryPoint,
    const Span<const ::Path<::ArenaBase>> includeDirectories,
    const Span<const ShaderBinaryPayload::ShaderMacroDefinition> defines,
    const Span<const AStringView> reservedDefines,
    const Span<const ShaderBinaryPayload::ShaderInterfaceDispatchTable> dispatchTables,
    const Span<const ShaderBinaryPayload::ShaderProgrammaticInstantiation> programmaticInstantiations,
    const b8 emitOnlyProgrammaticGpuEntrypoints,
    AString<::ArenaBase>& outSlangSource,
    u32& outCapabilityMask,
    b8& outHasExternalIncludes,
    Vector<::Path<::ArenaBase>, ::ArenaBase>& outGpuDependencies,
    AString<::ArenaBase>& outErrorMessage
){
    using namespace Core::Metascript;

    outSlangSource.clear();
    outCapabilityMask = 0u;
    outHasExternalIncludes = false;
    outGpuDependencies.clear();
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

    MString repoGeneric(metaArena);
    MStringView relPath;
    __hidden_adhd_shader_bridge::ResolveRepoRelativeVirtualPath(
        repoRoot.native(),
        AStringView{},
        sourceGeneric,
        metaArena,
        repoGeneric,
        relPath
    );

    MVector<MString> includeDirsStorage(metaArena);
    includeDirsStorage.reserve(includeDirectories.size() + 1u);
    for(const ::Path<::ArenaBase>& dir : includeDirectories){
        if(dir.empty())
            continue;
        MString dirGeneric = PathToGenericString<MChar>(metaArena, dir);
        if(!dirGeneric.empty())
            includeDirsStorage.push_back(Move(dirGeneric));
    }
    if(!repoGeneric.empty()){
        const MStringView repoView(repoGeneric.data(), repoGeneric.size());
        b8 hasRepo = false;
        for(const MString& existing : includeDirsStorage){
            if(SameGenericPrefixText(MStringView(existing.data(), existing.size()), repoView)){
                hasRepo = true;
                break;
            }
        }
        if(!hasRepo)
            includeDirsStorage.emplace_back(repoGeneric.data(), repoGeneric.size(), metaArena);
    }

    MVector<MStringView> includeDirViews(metaArena);
    includeDirViews.reserve(includeDirsStorage.size());
    for(const MString& dir : includeDirsStorage)
        includeDirViews.emplace_back(dir.data(), dir.size());

    const MString parentDirGeneric = PathToGenericString<MChar>(metaArena, effectiveSourcePath.parentPath());
    Adhd::AdhdBridgeIncludeResolver resolver(
        MStringView(parentDirGeneric.data(), parentDirGeneric.size()),
        Span<const MStringView>(includeDirViews.data(), includeDirViews.size()),
        metaArena,
        MStringView(sourceGeneric.data(), sourceGeneric.size())
    );

    const MVector<MString> macroDefs = __hidden_adhd_shader_bridge::BuildMacroDefinitions(metaArena, defines);
    MVector<MStringView> reservedDefineViews(metaArena);
    __hidden_adhd_shader_bridge::BuildReservedDefineViews(reservedDefines, reservedDefineViews);

    MVector<MString> slangIncludeDirs(metaArena);
    slangIncludeDirs.reserve(1u + resolver.includeDirs().size());
    if(!parentDirGeneric.empty())
        slangIncludeDirs.push_back(parentDirGeneric);
    for(const MString& dir : resolver.includeDirs())
        slangIncludeDirs.push_back(dir);

    MVector<MVector<Adhd::Compiler::InterfaceDispatchEntry>> dispatchEntryStorage(metaArena);
    dispatchEntryStorage.reserve(dispatchTables.size());
    MVector<Adhd::Compiler::InterfaceDispatchTable> compilerTables(metaArena);
    compilerTables.reserve(dispatchTables.size());
    for(const ShaderBinaryPayload::ShaderInterfaceDispatchTable& srcTable : dispatchTables){
        MVector<Adhd::Compiler::InterfaceDispatchEntry>& dstEntries = dispatchEntryStorage.emplace_back(metaArena);
        dstEntries.reserve(srcTable.entries.size());
        for(const ShaderBinaryPayload::ShaderInterfaceDispatchEntry& srcEntry : srcTable.entries){
            dstEntries.push_back(Adhd::Compiler::InterfaceDispatchEntry{
                srcEntry.dispatchId,
                MStringView(srcEntry.className.data(), srcEntry.className.size()),
                MStringView(srcEntry.sourcePath.data(), srcEntry.sourcePath.size())
            });
        }
        compilerTables.push_back(Adhd::Compiler::InterfaceDispatchTable{
            MStringView(srcTable.interfaceName.data(), srcTable.interfaceName.size()),
            Span<const Adhd::Compiler::InterfaceDispatchEntry>(dstEntries.data(), dstEntries.size())
        });
    }

    MVector<MVector<MString>> instTemplateArgStorage(metaArena);
    MVector<MVector<MString>> instExtraModuleStorage(metaArena);
    instTemplateArgStorage.reserve(programmaticInstantiations.size());
    instExtraModuleStorage.reserve(programmaticInstantiations.size());
    MVector<Adhd::Compiler::ProgrammaticGpuInstantiation> compilerInsts(metaArena);
    compilerInsts.reserve(programmaticInstantiations.size());
    for(const ShaderBinaryPayload::ShaderProgrammaticInstantiation& srcInst : programmaticInstantiations){
        MVector<MString>& dstArgs = instTemplateArgStorage.emplace_back(metaArena);
        dstArgs.reserve(srcInst.templateArgs.size());
        for(const AString<::ArenaBase>& arg : srcInst.templateArgs)
            dstArgs.emplace_back(arg.data(), arg.size(), metaArena);
        MVector<MString>& dstModules = instExtraModuleStorage.emplace_back(metaArena);
        dstModules.reserve(srcInst.extraModulePaths.size());
        for(const AString<::ArenaBase>& mod : srcInst.extraModulePaths)
            dstModules.emplace_back(mod.data(), mod.size(), metaArena);

        MStringView optText = "default";
        if(srcInst.optimizationLevel == ShaderBinaryPayload::ShaderOptimizationLevel::None)
            optText = "none";
        else if(srcInst.optimizationLevel == ShaderBinaryPayload::ShaderOptimizationLevel::High)
            optText = "high";
        else if(srcInst.optimizationLevel == ShaderBinaryPayload::ShaderOptimizationLevel::Maximal)
            optText = "maximal";

        compilerInsts.push_back(Adhd::Compiler::ProgrammaticGpuInstantiation{
            MStringView(srcInst.targetName.data(), srcInst.targetName.size()),
            Span<const MString>(dstArgs.data(), dstArgs.size()),
            Span<const MString>(dstModules.data(), dstModules.size()),
            MStringView(srcInst.shaderCustomName.data(), srcInst.shaderCustomName.size()),
            optText,
            srcInst.hasShaderOpt
        });
    }

    Adhd::Compiler::CompileOptions options;
    options.source = MStringView(sourceText.data(), sourceText.size());
    options.virtualFilePath = relPath;
    options.shaderVirtualFilePath = relPath;
    options.includeResolver = &resolver;
    options.macroDefinitions = Span<const MString>(macroDefs.data(), macroDefs.size());
    options.cppIncludeDirectories = Span<const MString>(slangIncludeDirs.data(), slangIncludeDirs.size());
    options.cppDefines = Span<const MString>(macroDefs.data(), macroDefs.size());
    options.slangIncludeDirectories = Span<const MString>(slangIncludeDirs.data(), slangIncludeDirs.size());
    options.slangDefines = Span<const MString>(macroDefs.data(), macroDefs.size());
    options.reservedShaderDefines = Span<const MStringView>(reservedDefineViews.data(), reservedDefineViews.size());
    options.interfaceDispatchTables = Span<const Adhd::Compiler::InterfaceDispatchTable>(compilerTables.data(), compilerTables.size());
    options.programmaticGpuInstantiations = Span<const Adhd::Compiler::ProgrammaticGpuInstantiation>(compilerInsts.data(), compilerInsts.size());
    options.enableAutoProjectCppIncludes = true;
    options.emitCpp = false;
    options.emitOnlyProgrammaticGpuEntrypoints = emitOnlyProgrammaticGpuEntrypoints;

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
        outCapabilityMask |= info.capabilityMask;
    }

    ::ArenaBase& outArena = outGpuDependencies.get_allocator().arena();
    MStringMap<u8> seenGpuDeps(metaArena);
    const auto appendGpuDep = [&](const MStringView rawPath){
        if(rawPath.empty())
            return;
        const __hidden_adhd_shader_bridge::MetaPath rawMetaPath(metaArena, rawPath);
        const auto resolvedDep = ResolveComparisonPath(rawMetaPath);
        ::Path<::ArenaBase> depPath = resolvedDep
            ? ::Path<::ArenaBase>(outArena, PathToGenericString<MChar>(metaArena, *resolvedDep))
            : ::Path<::ArenaBase>(outArena, AStringView(rawPath.data(), rawPath.size())).lexicallyNormal();
        const MString depGeneric = PathToGenericString<MChar>(metaArena, depPath);
        if(depGeneric.empty())
            return;
        const MStringView depKey(depGeneric.data(), depGeneric.size());
        if(seenGpuDeps.find(depKey) != seenGpuDeps.end())
            return;
        seenGpuDeps.emplace(MString(depKey.data(), depKey.size(), metaArena), 1u);
        outGpuDependencies.emplace_back(Move(depPath));
    };
    appendGpuDep(MStringView(sourceGeneric.data(), sourceGeneric.size()));
    for(const MString& dep : result.slangMetadata.gpuDependencies)
        appendGpuDep(MStringView(dep.data(), dep.size()));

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

    if(sessionDesc.defaultMatrixLayoutMode == SLANG_MATRIX_LAYOUT_MODE_UNKNOWN)
        sessionDesc.defaultMatrixLayoutMode = SLANG_MATRIX_LAYOUT_ROW_MAJOR;

    const __hidden_adhd_shader_bridge::MetaPath sourceParent = localSourcePath.parentPath();
    MVector<MString> searchPathStrings(metaArena);
    searchPathStrings.reserve((sourceParent.empty() ? 0u : 1u) + includeDirectories.size() + static_cast<usize>(sessionDesc.searchPathCount > 0 ? sessionDesc.searchPathCount : 0));
    const auto appendUniqueSearchPath = [&](const MStringView dirText){
        if(dirText.empty())
            return;
        for(const MString& existing : searchPathStrings){
            if(MStringView(existing.data(), existing.size()) == dirText)
                return;
        }
        searchPathStrings.emplace_back(dirText.data(), dirText.size(), metaArena);
    };
    if(!sourceParent.empty()){
        const MString parentText = PathToGenericString<MChar>(metaArena, sourceParent);
        appendUniqueSearchPath(MStringView(parentText.data(), parentText.size()));
    }
    for(const ::Path<::ArenaBase>& dir : includeDirectories){
        const __hidden_adhd_shader_bridge::MetaPath localDir(metaArena, dir);
        const MString dirText = PathToGenericString<MChar>(metaArena, localDir);
        appendUniqueSearchPath(MStringView(dirText.data(), dirText.size()));
    }
    if(sessionDesc.searchPaths && sessionDesc.searchPathCount > 0){
        for(SlangInt si = 0; si < sessionDesc.searchPathCount; ++si){
            if(sessionDesc.searchPaths[si] && sessionDesc.searchPaths[si][0] != '\0')
                appendUniqueSearchPath(MStringView(sessionDesc.searchPaths[si]));
        }
    }
    MVector<const char*> searchPathPtrs(metaArena);
    searchPathPtrs.reserve(searchPathStrings.size());
    for(const MString& dirText : searchPathStrings)
        searchPathPtrs.push_back(dirText.c_str());
    sessionDesc.searchPaths = searchPathPtrs.empty() ? nullptr : searchPathPtrs.data();
    sessionDesc.searchPathCount = static_cast<SlangInt>(searchPathPtrs.size());

    MVector<MString> macroNames(metaArena);
    MVector<MString> macroValues(metaArena);
    macroNames.reserve(defines.size() + (defineFinalMacro ? 1u : 0u) + static_cast<usize>(sessionDesc.preprocessorMacroCount > 0 ? sessionDesc.preprocessorMacroCount : 0));
    macroValues.reserve(macroNames.capacity());
    const auto upsertMacro = [&](const MStringView name, const MStringView value){
        if(name.empty())
            return;
        for(usize mi = 0u; mi < macroNames.size(); ++mi){
            if(MStringView(macroNames[mi].data(), macroNames[mi].size()) == name){
                macroValues[mi].assign(value.data(), value.size());
                return;
            }
        }
        macroNames.emplace_back(name.data(), name.size(), metaArena);
        macroValues.emplace_back(value.data(), value.size(), metaArena);
    };
    if(sessionDesc.preprocessorMacros && sessionDesc.preprocessorMacroCount > 0){
        for(SlangInt mi = 0; mi < sessionDesc.preprocessorMacroCount; ++mi){
            const slang::PreprocessorMacroDesc& parsedMacro = sessionDesc.preprocessorMacros[mi];
            if(!parsedMacro.name || parsedMacro.name[0] == '\0')
                continue;
            upsertMacro(
                MStringView(parsedMacro.name),
                (parsedMacro.value && parsedMacro.value[0] != '\0') ? MStringView(parsedMacro.value) : MStringView("1")
            );
        }
    }
    if(defineFinalMacro)
        upsertMacro("NWB_FINAL", "1");
    for(const ShaderBinaryPayload::ShaderMacroDefinition& def : defines){
        upsertMacro(
            MStringView(def.name.data(), def.name.size()),
            def.value.empty() ? MStringView("1") : MStringView(def.value.data(), def.value.size())
        );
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


// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "adhd_shader_bridge.h"

#include <core/metascript/adhd/cache_utils.h>
#include <core/metascript/adhd/codegen/codegen_common.h>
#include <core/metascript/adhd/compiler.h>
#include <core/metascript/adhd/shader_metadata.h>

#include <global/filesystem/operations.h>
#include <global/filesystem/operations_file_io.h>
#include <global/filesystem/path_identity.h>
#include <global/numeric_text.h>
#include <global/text_trim_parse.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Impl{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_shader_bridge{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr Name s_BridgeArenaName("impl/assets_shader/adhd_shader_bridge");
using MetaPath = ::Path<Core::Metascript::MetaArena>;

[[nodiscard]] constexpr b8 HasShaderFragmentExtension(const Core::Metascript::MStringView path)noexcept{
    constexpr Core::Metascript::MStringView s_BindExt = ".bind";
    constexpr Core::Metascript::MStringView s_SurfaceExt = ".surface";
    constexpr Core::Metascript::MStringView s_BxdfExt = ".bxdf";
    return (path.size() > s_BindExt.size() && path.ends_with(s_BindExt))
        || (path.size() > s_SurfaceExt.size() && path.ends_with(s_SurfaceExt))
        || (path.size() > s_BxdfExt.size() && path.ends_with(s_BxdfExt));
}


class ShaderIncludeResolver final : public Core::Metascript::IIncludeResolver{
public:
    ShaderIncludeResolver(
        const Core::Metascript::MStringView rootDirGeneric,
        const Span<const ::Path<::ArenaBase>> includeDirectories,
        Core::Metascript::MetaArena& arena
    )
        : m_parentDirStack(arena)
        , m_includeDirs(arena)
    {
        m_parentDirStack.emplace_back(rootDirGeneric.data(), rootDirGeneric.size(), arena);
        m_includeDirs.reserve(includeDirectories.size());
        for(const ::Path<::ArenaBase>& dir : includeDirectories){
            if(dir.empty())
                continue;
            const auto resolved = ResolveComparisonPath(MetaPath(arena, dir));
            if(resolved){
                const Core::Metascript::MString dirText = PathToGenericString<Core::Metascript::MChar>(arena, *resolved);
                if(!dirText.empty())
                    m_includeDirs.push_back(Move(dirText));
            }
            else{
                const Core::Metascript::MString dirText = PathToGenericString<Core::Metascript::MChar>(arena, MetaPath(arena, dir));
                if(!dirText.empty())
                    m_includeDirs.push_back(Move(dirText));
            }
        }
    }

    [[nodiscard]] virtual b8 resolveInclude(
        const Core::Metascript::MStringView includePath,
        const b8 isAngleBracket,
        Core::Metascript::MetaArena& arena,
        Core::Metascript::MString& outResolvedKey,
        Core::Metascript::MString& outContent
    )override{
        using namespace Core::Metascript;

        if(!Adhd::HasAdhdExtension(includePath) && !HasShaderFragmentExtension(includePath))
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

            MString localContent(arena);
            const auto read = ReadTextFile(*resolved, localContent);
            if(!read)
                return false;
            StripUtf8Bom(localContent);

            const MString resolvedGeneric = PathToGenericString<MChar>(arena, *resolved);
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

    [[nodiscard]] virtual Core::Metascript::MStringView resolveIncludeNamespace(Core::Metascript::MStringView)const noexcept override{
        return {};
    }

    [[nodiscard]] Span<const Core::Metascript::MString> includeDirs()const noexcept{
        return Span<const Core::Metascript::MString>(m_includeDirs.data(), m_includeDirs.size());
    }


private:
    Core::Metascript::MVector<Core::Metascript::MString> m_parentDirStack;
    Core::Metascript::MVector<Core::Metascript::MString> m_includeDirs;
};

void FormatCompileErrors(
    const AStringView sourcePathText,
    const Span<const Core::Metascript::ParseError> errors,
    AString<::ArenaBase>& outErrorMessage
){
    outErrorMessage.clear();
    if(errors.empty()){
        outErrorMessage.assign("ADHD shader compilation failed with no diagnostics");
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

[[nodiscard]] b8 ReadAdhdShaderSourceFile(
    const TStringView sourcePathText,
    const b8 requireRegularFile,
    Core::Metascript::MetaArena& metaArena,
    MetaPath& outEffectivePath,
    Core::Metascript::MString& outSourceGeneric,
    Core::Metascript::MString& outSourceText,
    AString<::ArenaBase>& outErrorMessage
){
    using namespace Core::Metascript;

    const MetaPath localSourcePath(metaArena, sourcePathText);
    const auto resolvedSource = ResolveComparisonPath(localSourcePath);
    outEffectivePath = resolvedSource ? *resolvedSource : localSourcePath;
    outSourceGeneric = PathToGenericString<MChar>(metaArena, outEffectivePath);

    if(requireRegularFile){
        const auto regular = IsRegularFile(outEffectivePath);
        if(!regular){
            const auto errMsg = ErrorCodeMessage(metaArena, regular.error());
            outErrorMessage.assign("failed to inspect ADHD shader source '");
            outErrorMessage.append(outSourceGeneric.data(), outSourceGeneric.size());
            outErrorMessage.append("': ");
            outErrorMessage.append(errMsg.data(), errMsg.size());
            return false;
        }
        if(!*regular){
            outErrorMessage.assign("ADHD shader source is not a regular file: '");
            outErrorMessage.append(outSourceGeneric.data(), outSourceGeneric.size());
            outErrorMessage.push_back('\'');
            return false;
        }
    }

    const auto read = ReadTextFile(outEffectivePath, outSourceText);
    if(!read){
        const auto errMsg = ErrorCodeMessage(metaArena, read.error());
        outErrorMessage.assign("failed to read ADHD shader source '");
        outErrorMessage.append(outSourceGeneric.data(), outSourceGeneric.size());
        outErrorMessage.append("': ");
        outErrorMessage.append(errMsg.data(), errMsg.size());
        return false;
    }
    StripUtf8Bom(outSourceText);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


AStringView AdhdShaderCompilerVersionTag()noexcept{
    return AStringView(NWB_ADHD_COMPILER_VERSION);
}

AStringView ConfiguredSlangExecutable()noexcept{
    return AStringView(NWB_SLANGC_EXECUTABLE);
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
    Vector<AdhdExtractedShaderEntry, ::ArenaBase>& outEntries,
    AString<::ArenaBase>& outErrorMessage
){
    return ExtractAdhdShaderMetadataWithDefinesViews(
        sourcePathText,
        repoRootText,
        Span<const ShaderBinaryPayload::ShaderMacroDefinition>{},
        outEntries,
        outErrorMessage
    );
}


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
    if(!__hidden_adhd_shader_bridge::ReadAdhdShaderSourceFile(
        sourcePathText,
        true,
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
    MVector<Adhd::ExtractedShaderEntry> extracted(metaArena);
    MVector<ParseError> errors(metaArena);
    if(!Adhd::ShaderMetadataExtractor::ExtractFromSource(
        MStringView(sourceText.data(), sourceText.size()),
        relPath,
        metaArena,
        extracted,
        errors,
        Span<const MString>(macroDefs.data(), macroDefs.size())
    )){
        __hidden_adhd_shader_bridge::FormatCompileErrors(AStringView(sourceGeneric.data(), sourceGeneric.size()), errors, outErrorMessage);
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
    AString<::ArenaBase>& outErrorMessage
){
    using namespace Core::Metascript;

    outSlangSource.clear();
    outUsesRayQuery = false;
    outErrorMessage.clear();

    MetaArena metaArena(__hidden_adhd_shader_bridge::s_BridgeArenaName);
    __hidden_adhd_shader_bridge::MetaPath effectiveSourcePath(metaArena);
    MString sourceGeneric(metaArena);
    MString sourceText(metaArena);
    if(!__hidden_adhd_shader_bridge::ReadAdhdShaderSourceFile(
        sourcePath.native(),
        false,
        metaArena,
        effectiveSourcePath,
        sourceGeneric,
        sourceText,
        outErrorMessage
    ))
        return false;

    const MString parentDirGeneric = PathToGenericString<MChar>(metaArena, effectiveSourcePath.parentPath());
    __hidden_adhd_shader_bridge::ShaderIncludeResolver resolver(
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
        __hidden_adhd_shader_bridge::FormatCompileErrors(AStringView(sourceGeneric.data(), sourceGeneric.size()), result.errors, outErrorMessage);
        return false;
    }
    if(result.generatedSlang.empty()){
        outErrorMessage.assign("ADHD shader source '");
        outErrorMessage.append(sourceGeneric.data(), sourceGeneric.size());
        outErrorMessage.append("' produced no GPU shader code");
        return false;
    }

    for(const Adhd::MethodDecl* fn : result.unit.freeFunctions){
        if(!fn || fn->isImported || fn->isExtern || !Adhd::SymbolTable::IsShaderEntrypoint(*fn))
            continue;
        if(!entryPoint.empty() && fn->name != MStringView(entryPoint.data(), entryPoint.size()))
            continue;
        if((fn->deducedShaderCapabilityMask & Adhd::ShaderCapabilityBit::SpvRayQueryKHR) != 0u){
            outUsesRayQuery = true;
            break;
        }
    }
    if(!outUsesRayQuery && !entryPoint.empty()){
        const MStringView epView(entryPoint.data(), entryPoint.size());
        for(const Adhd::ClassDecl* cls : result.unit.classes){
            if(!cls || cls->isImported || cls->isExtern || !cls->isGpuPipeline)
                continue;
            const usize clsLen = cls->name.size();
            if(epView.size() <= clsLen + 1u || epView[clsLen] != '_' || epView.substr(0u, clsLen) != cls->name)
                continue;
            const MStringView stageName = epView.substr(clsLen + 1u);
            for(const Adhd::MethodDecl* m : cls->methods){
                if(!m || m->access != Adhd::AccessSpecifier::Public || m->isConstructor || m->isDestructor || m->isOperator || !m->hasBody)
                    continue;
                if(m->name == stageName && (m->deducedShaderCapabilityMask & Adhd::ShaderCapabilityBit::SpvRayQueryKHR) != 0u){
                    outUsesRayQuery = true;
                    break;
                }
            }
            if(outUsesRayQuery)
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


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


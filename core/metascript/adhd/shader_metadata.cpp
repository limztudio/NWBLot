// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "shader_metadata.h"

#include "codegen/codegen_common.h"
#include "../preprocessor.h"

#include <global/filesystem/path_identity.h>
#include <global/text_trim_parse.h>
#include <global/text_utils.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_shader_metadata{


inline constexpr ShaderStageMappingInfo s_StageMappings[] = {
    { "vertex",        "vs",    "VertexShader" },
    { "hull",          "hs",    "HullShader" },
    { "domain",        "ds",    "DomainShader" },
    { "geometry",      "gs",    "GeometryShader" },
    { "fragment",      "ps",    "PixelShader" },
    { "compute",       "cs",    "ComputeShader" },
    { "amplification", "task",  "AmplificationShader" },
    { "mesh",          "mesh",  "MeshShader" },
    { "raygeneration", "rgen",  "RayGenerationShader" },
    { "anyhit",        "rahit", "AnyHitShader" },
    { "closesthit",    "rchit", "ClosestHitShader" },
    { "miss",          "rmiss", "MissShader" },
    { "intersection",  "rint",  "IntersectionShader" },
    { "callable",      "rcall", "CallableShader" },
};

inline constexpr MStringView s_OptLevels[] = {
    "none",
    "default",
    "high",
    "maximal",
};

inline constexpr MStringView s_ReservedDefines[] = {
    "NWB_BINDLESS_TLAS",
    "NWB_CAUSTIC_PHOTON_TRANSPORT",
    "NWB_CSG_ENABLED",
    "NWB_CSG_INTERVAL_SAMPLE_ENABLED",
    "NWB_MATERIAL_BIND_TYPED_BINDING",
    "NWB_MESH_SHADER_EMULATION_COMPUTE",
};

[[nodiscard]] MString NormalizeGenericSourcePath(const MStringView rawPath, MetaArena& arena){
    MString out(arena);
    out.reserve(rawPath.size());
    for(const char ch : rawPath)
        out.push_back(ch == '\\' ? '/' : ch);
    while(out.size() >= 2u && out[0] == '.' && out[1] == '/')
        out.erase(0u, 2u);
    return out;
}

[[nodiscard]] MStringView ExtractPathStemView(const MStringView pathText)noexcept{
    const usize slash = pathText.rfind('/');
    const MStringView filename = (slash == MStringView::npos) ? pathText : pathText.substr(slash + 1u);
    const usize dot = filename.rfind('.');
    return (dot == MStringView::npos) ? filename : filename.substr(0u, dot);
}

[[nodiscard]] MVector<MStringView> SplitParentDirectorySegments(const MStringView pathText, MetaArena& arena){
    MVector<MStringView> segments(arena);
    const usize slash = pathText.rfind('/');
    if(slash == MStringView::npos || slash == 0u)
        return segments;
    const MStringView dir = pathText.substr(0u, slash);
    usize start = 0u;
    while(start < dir.size()){
        const usize nextSlash = dir.find('/', start);
        const usize end = (nextSlash == MStringView::npos) ? dir.size() : nextSlash;
        if(end > start)
            segments.push_back(dir.substr(start, end - start));
        if(nextSlash == MStringView::npos)
            break;
        start = nextSlash + 1u;
    }
    return segments;
}

void RecordCookAttrLocation(ShaderCookAttrs& attrs, const u32 line, const u32 column)noexcept{
    if(!attrs.hasAnyCookAttr){
        attrs.hasAnyCookAttr = true;
        attrs.cookAttrLine = line;
        attrs.cookAttrColumn = column;
    }
}

void AppendQuotedStringLiteral(MString& out, const MStringView text){
    out.push_back('"');
    for(const char ch : text){
        if(ch == '\\' || ch == '"')
            out.push_back('\\');
        out.push_back(ch);
    }
    out.push_back('"');
}


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


const ShaderStageMappingInfo* ShaderMetadataExtractor::LookupStageMapping(const MStringView slangStage)noexcept{
    for(const ShaderStageMappingInfo& entry : __hidden_adhd_shader_metadata::s_StageMappings){
        if(entry.slangStage == slangStage)
            return &entry;
    }
    return nullptr;
}

b8 ShaderMetadataExtractor::IsValidStageName(const MStringView slangStage)noexcept{
    return LookupStageMapping(slangStage) != nullptr;
}

b8 ShaderMetadataExtractor::IsValidOptimizationLevel(const MStringView optLevel)noexcept{
    for(const MStringView candidate : __hidden_adhd_shader_metadata::s_OptLevels){
        if(candidate == optLevel)
            return true;
    }
    return false;
}

b8 ShaderMetadataExtractor::IsReservedShaderDefineName(const MStringView name)noexcept{
    for(const MStringView reserved : __hidden_adhd_shader_metadata::s_ReservedDefines){
        if(reserved == name)
            return true;
    }
    return false;
}

b8 ShaderMetadataExtractor::IsValidShaderDefineValue(const MStringView value)noexcept{
    if(value.empty() || TrimView(value) != value)
        return false;
    for(const char ch : value){
        if(ch == ';' || ch == '\0' || ch == '\r' || ch == '\n')
            return false;
    }
    return true;
}

b8 ShaderMetadataExtractor::IsShaderCookAttributeName(const MStringView attrName)noexcept{
    return attrName == KeywordSemantics::s_ShaderOpt
        || attrName == KeywordSemantics::s_ShaderRayQuery
        || attrName == KeywordSemantics::s_ShaderDefine
        || attrName == KeywordSemantics::s_ShaderMeshComputeShadow
        || attrName == KeywordSemantics::s_ShaderName;
}

b8 ShaderMetadataExtractor::TryParseCookAttribute(
    const ParsedAttribute& attr,
    ShaderCookAttrs& attrs,
    MetaArena& arena,
    MString& outErrorMsg,
    b8& outMatched
){
    outMatched = false;

    if(attr.name == KeywordSemantics::s_ShaderOpt){
        __hidden_adhd_shader_metadata::RecordCookAttrLocation(attrs, attr.line, attr.column);
        if(attrs.hasOpt){
            outErrorMsg.assign("duplicate '[shader_opt]' attribute");
            return false;
        }
        if(attr.arguments.size() != 1u || attr.arguments[0].kind != TokenType::StringLiteral || !IsValidOptimizationLevel(attr.arguments[0].text)){
            outErrorMsg.assign("'[shader_opt(\"...\")]' expects one of \"none\", \"default\", \"high\", or \"maximal\"");
            return false;
        }
        attrs.optLevel = attr.arguments[0].text;
        attrs.hasOpt = true;
        outMatched = true;
        return true;
    }

    if(attr.name == KeywordSemantics::s_ShaderRayQuery){
        __hidden_adhd_shader_metadata::RecordCookAttrLocation(attrs, attr.line, attr.column);
        if(attrs.hasRayQuery || !attr.arguments.empty()){
            outErrorMsg.assign("'[shader_ray_query]' takes no arguments and may appear once");
            return false;
        }
        attrs.rayQuery = true;
        attrs.hasRayQuery = true;
        outMatched = true;
        return true;
    }

    if(attr.name == KeywordSemantics::s_ShaderDefine){
        __hidden_adhd_shader_metadata::RecordCookAttrLocation(attrs, attr.line, attr.column);
        if(attr.arguments.size() < 2u){
            outErrorMsg.assign("'[shader_define(name, v0, ...)]' expects a define name string followed by one or more value strings");
            return false;
        }
        for(const ParsedAttributeArg& arg : attr.arguments){
            if(arg.kind != TokenType::StringLiteral){
                outErrorMsg.assign("'[shader_define(...)]' arguments must all be string literals");
                return false;
            }
        }
        const MStringView defName = attr.arguments[0].text;
        if(IsReservedShaderDefineName(defName)){
            outErrorMsg.assign("'[shader_define]' references a reserved engine implicit define");
            return false;
        }
        if(!IsAsciiIdentifier(defName)){
            outErrorMsg.assign("'[shader_define]' name must be a valid ASCII identifier");
            return false;
        }
        for(const ShaderDefineAxis& existing : attrs.defines){
            if(existing.name == defName){
                outErrorMsg.assign("duplicate '[shader_define]' key on the same shader declaration");
                return false;
            }
        }
        ShaderDefineAxis axis(arena);
        axis.name = defName;
        axis.values.reserve(attr.arguments.size() - 1u);
        for(usize i = 1u; i < attr.arguments.size(); ++i){
            const MStringView valText = attr.arguments[i].text;
            if(!IsValidShaderDefineValue(valText)){
                outErrorMsg.assign("'[shader_define]' values must be trimmed non-empty strings without ';' or newlines");
                return false;
            }
            for(const MStringView prev : axis.values){
                if(prev == valText){
                    outErrorMsg.assign("'[shader_define]' contains duplicate value on the same key");
                    return false;
                }
            }
            axis.values.push_back(valText);
        }
        attrs.defines.push_back(Move(axis));
        outMatched = true;
        return true;
    }

    if(attr.name == KeywordSemantics::s_ShaderMeshComputeShadow){
        __hidden_adhd_shader_metadata::RecordCookAttrLocation(attrs, attr.line, attr.column);
        if(attrs.hasEmitMeshComputeShadow){
            outErrorMsg.assign("duplicate '[shader_mesh_compute_shadow]' attribute");
            return false;
        }
        i64 boolVal = 0;
        if(attr.arguments.size() != 1u || attr.arguments[0].kind != TokenType::Identifier || !KeywordSemantics::TryParseBoolLiteral(attr.arguments[0].text, &boolVal)){
            outErrorMsg.assign("'[shader_mesh_compute_shadow(bool)]' expects a single 'true' or 'false' argument");
            return false;
        }
        attrs.emitMeshComputeShadow = (boolVal != 0);
        attrs.hasEmitMeshComputeShadow = true;
        outMatched = true;
        return true;
    }

    if(attr.name == KeywordSemantics::s_ShaderName){
        __hidden_adhd_shader_metadata::RecordCookAttrLocation(attrs, attr.line, attr.column);
        if(!attrs.customName.empty()){
            outErrorMsg.assign("duplicate '[shader_name]' attribute");
            return false;
        }
        if(attr.arguments.size() != 1u || attr.arguments[0].kind != TokenType::StringLiteral || attr.arguments[0].text.empty()){
            outErrorMsg.assign("'[shader_name(\"...\")]' expects a single non-empty string literal argument");
            return false;
        }
        const MStringView nameText = TrimView(attr.arguments[0].text);
        if(nameText.empty() || nameText != attr.arguments[0].text || nameText.find('"') != MStringView::npos || nameText.find('\r') != MStringView::npos || nameText.find('\n') != MStringView::npos){
            outErrorMsg.assign("'[shader_name(\"...\")]' must not contain surrounding whitespace, quotes, or newlines");
            return false;
        }
        attrs.customName = nameText;
        outMatched = true;
        return true;
    }

    return true;
}

b8 ShaderMetadataExtractor::ValidateCookAttributes(
    const ShaderCookAttrs& attrs,
    const b8 hasShaderStage,
    const b8 isGpuKernel,
    MString& outErrorMsg,
    u32& outLine,
    u32& outCol
){
    if(attrs.hasAnyCookAttr && (!hasShaderStage || isGpuKernel)){
        outErrorMsg.assign("shader cook attributes ('shader_opt', 'shader_ray_query', 'shader_define', 'shader_mesh_compute_shadow', 'shader_name') require '[shader(\"...\")]'");
        outLine = attrs.cookAttrLine;
        outCol = attrs.cookAttrColumn;
        return false;
    }
    if(attrs.hasEmitMeshComputeShadow && attrs.stage != "mesh"){
        outErrorMsg.assign("'[shader_mesh_compute_shadow(...)]' is only permitted on '[shader(\"mesh\")]' entrypoints");
        outLine = attrs.cookAttrLine;
        outCol = attrs.cookAttrColumn;
        return false;
    }
    return true;
}

b8 ShaderMetadataExtractor::ExtractFromSource(
    const MStringView sourceText,
    const MStringView sourceRelPath,
    MetaArena& arena,
    MVector<ExtractedShaderEntry>& outEntries,
    MVector<ParseError>& outErrors
){
    outEntries.clear();

    const MString normalizedRel = __hidden_adhd_shader_metadata::NormalizeGenericSourcePath(sourceRelPath, arena);
    const MStringView defaultVirtualName = StripAdhdExtension(MStringView(normalizedRel.data(), normalizedRel.size()));

    MStringView effectiveSource = sourceText;
    if(HasUtf8Bom(effectiveSource))
        effectiveSource.remove_prefix(TextDetail::s_Utf8BomByteCount);

    Alloc::ScratchArena scratchArena(MetascriptArenaScope::s_ParserScratch);
    Preprocessor preprocessor(arena, scratchArena, outErrors, nullptr, false, false);
    preprocessor.setMetadataScanMode(true);
    MString cleanSource(arena);
    if(!preprocessor.process(effectiveSource, cleanSource))
        return false;

    ParserCursor cursor(MStringView(cleanSource.data(), cleanSource.size()), arena, scratchArena, outErrors);
    MStringMap<u8> seenEntryNames(arena);

    u32 braceDepth = 0u;
    const auto skipToBraceBoundaryOrTopLevel = [&](b8 stopOnNewAttrAtZero){
        while(!cursor.check(TokenType::EndOfFile)){
            if(cursor.check(TokenType::LeftBrace)){
                ++braceDepth;
                cursor.advance();
                continue;
            }
            if(cursor.check(TokenType::RightBrace)){
                if(braceDepth > 0u)
                    --braceDepth;
                cursor.advance();
                if(braceDepth == 0u)
                    break;
                continue;
            }
            if(braceDepth == 0u){
                if(stopOnNewAttrAtZero && cursor.check(TokenType::LeftBracket))
                    break;
                if(cursor.check(TokenType::Semicolon)){
                    cursor.advance();
                    break;
                }
            }
            cursor.advance();
        }
    };

    while(!cursor.check(TokenType::EndOfFile) && !cursor.failed()){
        if(braceDepth > 0u || !cursor.check(TokenType::LeftBracket)){
            if(cursor.check(TokenType::LeftBrace))
                ++braceDepth;
            else if(cursor.check(TokenType::RightBrace) && braceDepth > 0u)
                --braceDepth;
            cursor.advance();
            continue;
        }

        MVector<ParsedAttribute> attrs(arena);
        if(!AttributeParser::ParseOptionalList(cursor, attrs))
            return false;

        b8 hasShaderOrCookAttr = false;
        for(const ParsedAttribute& attr : attrs){
            if(attr.name == KeywordSemantics::s_Shader || IsShaderCookAttributeName(attr.name)){
                hasShaderOrCookAttr = true;
                break;
            }
        }
        if(!hasShaderOrCookAttr)
            continue;

        ShaderCookAttrs cookAttrs(arena);
        b8 hasShader = false;
        b8 hasGpuKernel = false;
        b8 hasNumThreads = false;
        u32 shaderLine = 1u;
        u32 shaderCol = 1u;
        for(const ParsedAttribute& attr : attrs){
            if(attr.name == KeywordSemantics::s_Shader){
                if(hasShader){
                    cursor.error(attr.line, attr.column, "duplicate '[shader(...)]' attribute");
                    return false;
                }
                if(attr.arguments.size() != 1u || attr.arguments[0].kind != TokenType::StringLiteral || !IsValidStageName(attr.arguments[0].text)){
                    cursor.error(attr.line, attr.column, "'[shader(\"...\")]' expects a valid shader stage string literal");
                    return false;
                }
                hasShader = true;
                shaderLine = attr.line;
                shaderCol = attr.column;
                cookAttrs.stage = attr.arguments[0].text;
                continue;
            }
            if(attr.name == KeywordSemantics::s_GpuKernel){
                if(hasGpuKernel || hasNumThreads){
                    cursor.error(attr.line, attr.column, "'[gpu_kernel]' cannot be duplicated or combined with '[numthreads(...)]'");
                    return false;
                }
                hasGpuKernel = true;
                continue;
            }
            b8 matchedCook = false;
            MString errMsg(arena);
            if(!TryParseCookAttribute(attr, cookAttrs, arena, errMsg, matchedCook)){
                cursor.error(attr.line, attr.column, MStringView(errMsg.data(), errMsg.size()));
                return false;
            }
            if(matchedCook)
                continue;

            if(attr.name == KeywordSemantics::s_NumThreads){
                if(hasGpuKernel || hasNumThreads || attr.arguments.size() != 3u){
                    cursor.error(attr.line, attr.column, "'[numthreads(x, y, z)]' expects three integer or identifier arguments and cannot be combined with '[gpu_kernel]'");
                    return false;
                }
                for(usize k = 0u; k < 3u; ++k){
                    if(attr.arguments[k].kind != TokenType::IntegerLiteral && attr.arguments[k].kind != TokenType::Identifier){
                        cursor.error(attr.line, attr.column, "'[numthreads(x, y, z)]' expects integer or identifier threadgroup dimensions");
                        return false;
                    }
                }
                hasNumThreads = true;
                continue;
            }
            if(attr.name == KeywordSemantics::s_OutputTopology){
                if(attr.arguments.size() != 1u || attr.arguments[0].kind != TokenType::StringLiteral || (attr.arguments[0].text != "triangle" && attr.arguments[0].text != "line" && attr.arguments[0].text != "point")){
                    cursor.error(attr.line, attr.column, "'[outputtopology(\"...\")]' expects \"triangle\", \"line\", or \"point\"");
                    return false;
                }
                continue;
            }
            if(attr.name == KeywordSemantics::s_EarlyDepthStencil){
                if(!attr.arguments.empty()){
                    cursor.error(attr.line, attr.column, "'[earlydepthstencil]' takes no arguments");
                    return false;
                }
                continue;
            }
            if(attr.name == KeywordSemantics::s_ReturnSemantic){
                if(attr.arguments.size() != 1u || attr.arguments[0].kind != TokenType::StringLiteral || attr.arguments[0].text.empty()){
                    cursor.error(attr.line, attr.column, "'[return_semantic(\"...\")]' expects one non-empty string literal argument");
                    return false;
                }
                continue;
            }
            if(attr.name == KeywordSemantics::s_Require){
                if(attr.arguments.empty()){
                    cursor.error(attr.line, attr.column, "'[require(...)]' expects one or more capability identifiers");
                    return false;
                }
                for(const ParsedAttributeArg& capArg : attr.arguments){
                    if(capArg.kind != TokenType::Identifier || capArg.text.empty()){
                        cursor.error(attr.line, attr.column, "'[require(...)]' arguments must be capability identifiers");
                        return false;
                    }
                }
                continue;
            }

            b8 matchedExportCallable = false;
#define NWB_ADHD_EXPORT_CALLABLE_ATTRIBUTE(attrName, declField) \
            if(!matchedExportCallable && attr.name == (attrName) && attr.arguments.empty()) \
                matchedExportCallable = true;
#include "export_keywords.h"
#undef NWB_ADHD_EXPORT_CALLABLE_ATTRIBUTE
            if(matchedExportCallable)
                continue;

            cursor.error(attr.line, attr.column, "unsupported attribute on shader entrypoint");
            return false;
        }

        MString validateErr(arena);
        u32 validateLine = shaderLine;
        u32 validateCol = shaderCol;
        if(!ValidateCookAttributes(cookAttrs, hasShader, hasGpuKernel, validateErr, validateLine, validateCol)){
            cursor.error(validateLine, validateCol, MStringView(validateErr.data(), validateErr.size()));
            return false;
        }

        // Scan past return type at angleDepth == 0 to locate entrypoint identifier followed by '('
        MStringView entryPointName;
        u32 angleDepth = 0u;
        while(!cursor.check(TokenType::EndOfFile)){
            if(cursor.check(TokenType::Semicolon) || cursor.check(TokenType::LeftBrace) || cursor.check(TokenType::RightBrace) || cursor.check(TokenType::LeftBracket))
                break;
            if(cursor.check(TokenType::Less)){
                ++angleDepth;
                cursor.advance();
                continue;
            }
            if(cursor.check(TokenType::Greater)){
                if(angleDepth > 0u)
                    --angleDepth;
                cursor.advance();
                continue;
            }
            if(cursor.check(TokenType::GreaterGreater)){
                angleDepth = (angleDepth >= 2u) ? (angleDepth - 2u) : 0u;
                cursor.advance();
                continue;
            }
            if(angleDepth == 0u && cursor.check(TokenType::Identifier)){
                const Token nextTok = cursor.peekNextToken();
                if(nextTok.type == TokenType::LeftParen){
                    entryPointName = cursor.current().text;
                    cursor.advance();
                    break;
                }
            }
            cursor.advance();
        }

        if(entryPointName.empty()){
            cursor.error(shaderLine, shaderCol, "expected free shader function declaration after '[shader(...)]'");
            return false;
        }

        const ShaderStageMappingInfo* stageInfo = LookupStageMapping(cookAttrs.stage);
        if(!stageInfo){
            cursor.error(shaderLine, shaderCol, "unsupported shader stage");
            return false;
        }

        ExtractedShaderEntry entry(arena);
        if(!cookAttrs.customName.empty())
            entry.name.assign(cookAttrs.customName.data(), cookAttrs.customName.size());
        else if(entryPointName != "main"){
            entry.name.assign(defaultVirtualName.data(), defaultVirtualName.size());
            entry.name.push_back('/');
            entry.name.append(entryPointName.data(), entryPointName.size());
        }
        else
            entry.name.assign(defaultVirtualName.data(), defaultVirtualName.size());
        if(!seenEntryNames.try_emplace(entry.name, 1u).second){
            cursor.error(shaderLine, shaderCol, "duplicate resolved shader virtual name in the same file");
            return false;
        }
        entry.stage.assign(stageInfo->archiveStage.data(), stageInfo->archiveStage.size());
        entry.slangStage.assign(stageInfo->slangStage.data(), stageInfo->slangStage.size());
        entry.shaderAssetType.assign(stageInfo->shaderAssetType.data(), stageInfo->shaderAssetType.size());
        entry.entryPoint.assign(entryPointName.data(), entryPointName.size());
        entry.sourcePath.assign(normalizedRel.data(), normalizedRel.size());
        const MStringView resolvedOpt = cookAttrs.hasOpt ? cookAttrs.optLevel : MStringView("default");
        entry.optimizationLevel.assign(resolvedOpt.data(), resolvedOpt.size());
        entry.rayQuery = cookAttrs.rayQuery;
        entry.emitMeshComputeShadow = cookAttrs.emitMeshComputeShadow;
        entry.defines.reserve(cookAttrs.defines.size());
        for(const ShaderDefineAxis& axis : cookAttrs.defines){
            ExtractedShaderDefine dstAxis(arena);
            dstAxis.name.assign(axis.name.data(), axis.name.size());
            dstAxis.values.reserve(axis.values.size());
            for(const MStringView v : axis.values)
                dstAxis.values.emplace_back(v.data(), v.size(), arena);
            entry.defines.push_back(Move(dstAxis));
        }
        outEntries.push_back(Move(entry));

        skipToBraceBoundaryOrTopLevel(true);
    }

    return outErrors.empty();
}

MString ShaderMetadataExtractor::FormatShaderIdsAdhd(
    const Span<const ExtractedShaderEntry> entries,
    MetaArena& arena,
    MVector<ParseError>* const outErrors
){
    MString out(arena);
    out.append(s_AdhdGeneratedFileBanner.data(), s_AdhdGeneratedFileBanner.size());
    out.append("////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////\r\n\r\n\r\n");
    out.append("#include <impl/assets_shader/asset.adhd>\r\n\r\n\r\n");
    out.append("////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////\r\n\r\n\r\n");

    MStringMap<u8> seenVirtualNames(arena);
    MVector<MString> baseStems(arena);
    baseStems.reserve(entries.size());
    MStringMap<u32> sourceCounts(arena);
    MStringMap<MString> firstSourceByBaseStem(arena);
    MStringMap<u8> collidingBaseStems(arena);

    for(const ExtractedShaderEntry& entry : entries){
        if(!seenVirtualNames.try_emplace(entry.name, 1u).second){
            if(outErrors){
                MString msg("duplicate shader virtual name '", arena);
                msg.append(entry.name.data(), entry.name.size());
                msg.push_back('\'');
                outErrors->push_back(ParseError{ 1u, 1u, Move(msg) });
            }
            return MString(arena);
        }

        const auto srcIt = sourceCounts.try_emplace(entry.sourcePath, 0u);
        srcIt.first.value() += 1u;

        const MStringView srcPathView(entry.sourcePath.data(), entry.sourcePath.size());
        const MStringView stemView = __hidden_adhd_shader_metadata::ExtractPathStemView(srcPathView);
        MString pascalStem(arena);
        AppendPascalCaseIdentifierSegment(stemView, pascalStem);
        if(pascalStem.empty())
            pascalStem.assign("Shader");

        const auto firstIt = firstSourceByBaseStem.find(MStringView(pascalStem.data(), pascalStem.size()));
        if(firstIt == firstSourceByBaseStem.end())
            firstSourceByBaseStem.try_emplace(pascalStem, entry.sourcePath);
        else if(firstIt.value() != entry.sourcePath)
            collidingBaseStems.try_emplace(pascalStem, 1u);

        baseStems.push_back(Move(pascalStem));
    }

    MVector<MString> disambiguatedStems(arena);
    disambiguatedStems.reserve(entries.size());
    for(usize i = 0u; i < entries.size(); ++i){
        const ExtractedShaderEntry& entry = entries[i];
        const MString& baseStem = baseStems[i];
        if(collidingBaseStems.find(MStringView(baseStem.data(), baseStem.size())) == collidingBaseStems.end()){
            disambiguatedStems.push_back(baseStem);
            continue;
        }

        const MVector<MStringView> segs = __hidden_adhd_shader_metadata::SplitParentDirectorySegments(
            MStringView(entry.sourcePath.data(), entry.sourcePath.size()),
            arena
        );
        usize chosenSegCount = segs.size();
        for(usize k = 1u; k <= segs.size(); ++k){
            b8 uniqueAtK = true;
            for(usize j = 0u; j < entries.size(); ++j){
                if(j == i || entries[j].sourcePath == entry.sourcePath || baseStems[j] != baseStem)
                    continue;
                const MVector<MStringView> otherSegs = __hidden_adhd_shader_metadata::SplitParentDirectorySegments(
                    MStringView(entries[j].sourcePath.data(), entries[j].sourcePath.size()),
                    arena
                );
                if(otherSegs.size() >= k){
                    b8 suffixEqual = true;
                    for(usize s = 0u; s < k; ++s){
                        if(segs[segs.size() - k + s] != otherSegs[otherSegs.size() - k + s]){
                            suffixEqual = false;
                            break;
                        }
                    }
                    if(suffixEqual){
                        uniqueAtK = false;
                        break;
                    }
                }
            }
            if(uniqueAtK){
                chosenSegCount = k;
                break;
            }
        }

        MString fullStem(arena);
        for(usize s = segs.size() - chosenSegCount; s < segs.size(); ++s)
            AppendPascalCaseIdentifierSegment(segs[s], fullStem);
        fullStem.append(baseStem.data(), baseStem.size());
        disambiguatedStems.push_back(Move(fullStem));
    }

    MStringMap<u8> seenConstantNames(arena);
    for(usize i = 0u; i < entries.size(); ++i){
        const ExtractedShaderEntry& entry = entries[i];
        const MString& stem = disambiguatedStems[i];
        const auto srcCountIt = sourceCounts.find(MStringView(entry.sourcePath.data(), entry.sourcePath.size()));
        const u32 countForSource = (srcCountIt != sourceCounts.end()) ? srcCountIt.value() : 1u;

        MString constName(arena);
        constName.append("s_");
        if(!IsAsciiAlpha(stem[0]))
            constName.push_back('_');
        constName.append(stem.data(), stem.size());
        if(countForSource > 1u || entry.entryPoint != "main"){
            MString epPascal(arena);
            AppendPascalCaseIdentifierSegment(MStringView(entry.entryPoint.data(), entry.entryPoint.size()), epPascal);
            constName.append(epPascal.data(), epPascal.size());
        }
        constName.append("Shader");

        if(!seenConstantNames.try_emplace(constName, 1u).second){
            if(outErrors){
                MString msg("duplicate generated shader constant identifier '", arena);
                msg.append(constName.data(), constName.size());
                msg.push_back('\'');
                outErrors->push_back(ParseError{ 1u, 1u, Move(msg) });
            }
            return MString(arena);
        }

        out.append("const AssetRef<");
        out.append(entry.shaderAssetType.data(), entry.shaderAssetType.size());
        out.append("> ");
        out.append(constName.data(), constName.size());
        out.append(" = AssetRef<");
        out.append(entry.shaderAssetType.data(), entry.shaderAssetType.size());
        out.append(">(Name(");
        __hidden_adhd_shader_metadata::AppendQuotedStringLiteral(out, MStringView(entry.name.data(), entry.name.size()));
        out.append("));\r\n");
    }

    if(!entries.empty())
        out.append("\r\n\r\n");
    out.append("////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////\r\n\r\n");
    return out;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

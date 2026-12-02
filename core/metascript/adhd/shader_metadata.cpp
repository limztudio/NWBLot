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

void AppendPascalAxisIdentifier(const MStringView raw, MString& out){
    b8 hasLower = false;
    for(const char ch : raw){
        if(IsAsciiLower(ch)){
            hasLower = true;
            break;
        }
    }
    if(hasLower){
        AppendPascalCaseIdentifierSegment(raw, out);
        return;
    }
    b8 capitalizeNext = true;
    b8 emittedAny = false;
    for(const char c : raw){
        const b8 isUpper = IsAsciiUpper(c);
        const b8 isDigit = (c >= '0' && c <= '9');
        if(!isUpper && !isDigit){
            capitalizeNext = true;
            continue;
        }
        if(!emittedAny && isDigit)
            out.push_back('_');
        if(isUpper)
            out.push_back(capitalizeNext ? c : static_cast<char>(c + ('a' - 'A')));
        else
            out.push_back(c);
        capitalizeNext = false;
        emittedAny = true;
    }
}

[[nodiscard]] MString FormatDefineEnumMemberName(
    const MStringView rawValue,
    const MVector<MString>& existingNames,
    MetaArena& arena
){
    MString candidate(arena);
    b8 allDigits = !rawValue.empty();
    for(const char ch : rawValue){
        if(ch < '0' || ch > '9'){
            allDigits = false;
            break;
        }
    }
    if(allDigits){
        candidate.push_back('V');
        candidate.append(rawValue.data(), rawValue.size());
    }
    else{
        AppendPascalAxisIdentifier(rawValue, candidate);
        if(candidate.empty() || (!IsAsciiAlpha(candidate[0]) && candidate[0] != '_'))
            candidate.insert(0u, "V");
    }

    auto existsInNames = [&](const MStringView name) -> b8{
        for(const MString& existing : existingNames){
            if(existing == name)
                return true;
        }
        return false;
    };
    if(!existsInNames(MStringView(candidate.data(), candidate.size())))
        return candidate;

    for(u32 suffix = 1u;; ++suffix){
        MString deduped(candidate, arena);
        deduped.push_back('_');
        AppendUnsignedDecimal(deduped, suffix);
        if(!existsInNames(MStringView(deduped.data(), deduped.size())))
            return deduped;
    }
}

void AppendVariantAxisParamName(const MStringView axisName, const usize index, MString& out){
    out.assign("v");
    AppendUnsignedDecimal(out, static_cast<u32>(index));
    if(!axisName.empty()){
        out.push_back('_');
        for(const char ch : axisName){
            if(IsAsciiAlpha(ch) || (ch >= '0' && ch <= '9') || ch == '_')
                out.push_back(ch);
        }
    }
}

struct PreparedVariantAxes final{
    MVector<const ShaderDefineAxis*> sortedAxes;
    MVector<MString> enumNames;
    MVector<MVector<MString>> memberNamesByAxis;
    MVector<MString> paramNames;
    MVector<usize> strides;
    usize totalCombos = 1u;
    b8 overflow = false;

    explicit PreparedVariantAxes(MetaArena& arena)noexcept
        : sortedAxes(arena)
        , enumNames(arena)
        , memberNamesByAxis(arena)
        , paramNames(arena)
        , strides(arena)
    {}
};

void PrepareVariantAxes(
    const Span<const ShaderDefineAxis> defines,
    const MStringView enumPrefix,
    const b8 useFallbackPrefix,
    MetaArena& arena,
    PreparedVariantAxes& out
){
    out.sortedAxes.clear();
    out.sortedAxes.reserve(defines.size());
    for(const ShaderDefineAxis& def : defines){
        if(!def.values.empty())
            out.sortedAxes.push_back(&def);
    }
    if(out.sortedAxes.empty())
        return;

    for(usize k = 1u; k < out.sortedAxes.size(); ++k){
        const ShaderDefineAxis* key = out.sortedAxes[k];
        usize j = k;
        while(j > 0u && out.sortedAxes[j - 1u]->name > key->name){
            out.sortedAxes[j] = out.sortedAxes[j - 1u];
            --j;
        }
        out.sortedAxes[j] = key;
    }

    out.totalCombos = 1u;
    out.overflow = false;
    for(const ShaderDefineAxis* ax : out.sortedAxes){
        if(out.totalCombos > 1024u / ax->values.size()){
            out.overflow = true;
            break;
        }
        out.totalCombos *= ax->values.size();
    }

    out.enumNames.reserve(out.sortedAxes.size());
    out.memberNamesByAxis.reserve(out.sortedAxes.size());
    out.paramNames.reserve(out.sortedAxes.size());
    MStringMap<u8> seenEnumNames(arena);

    for(usize ai = 0u; ai < out.sortedAxes.size(); ++ai){
        const ShaderDefineAxis& axis = *out.sortedAxes[ai];
        MString axisPascal(arena);
        AppendPascalAxisIdentifier(axis.name, axisPascal);
        MString enumName(enumPrefix, arena);
        enumName.append(axisPascal.data(), axisPascal.size());
        if(useFallbackPrefix && (enumName.empty() || !IsAsciiAlpha(enumName[0])))
            enumName.insert(0u, "Variant");
        if(!seenEnumNames.try_emplace(enumName, 1u).second){
            enumName.push_back('_');
            AppendUnsignedDecimal(enumName, static_cast<u32>(ai));
        }

        MVector<MString> members(arena);
        members.reserve(axis.values.size());
        for(usize vi = 0u; vi < axis.values.size(); ++vi)
            members.push_back(FormatDefineEnumMemberName(axis.values[vi], members, arena));

        out.enumNames.push_back(Move(enumName));
        out.memberNamesByAxis.push_back(Move(members));

        MString paramName(arena);
        AppendVariantAxisParamName(axis.name, ai, paramName);
        out.paramNames.push_back(Move(paramName));
    }

    if(!out.overflow && out.sortedAxes.size() > 1u){
        out.strides.resize(out.sortedAxes.size(), 1u);
        for(usize ai = out.sortedAxes.size() - 1u; ai > 0u; --ai)
            out.strides[ai - 1u] = out.strides[ai] * out.sortedAxes[ai]->values.size();
    }
}

void EmitPreparedVariantDeclsAndSelector(
    MString& out,
    const PreparedVariantAxes& prep,
    const MStringView adhdSelectorBaseIdent,
    const b8 isCpp,
    MetaArena& arena
){
    if(prep.sortedAxes.empty())
        return;

    const MStringView declIndent = isCpp ? MStringView("    ") : MStringView("");
    const MStringView memIndent = isCpp ? MStringView("        ") : MStringView("    ");

    out.append(isCpp ? "" : "\r\n");
    for(usize ai = 0u; ai < prep.sortedAxes.size(); ++ai){
        const ShaderDefineAxis& axis = *prep.sortedAxes[ai];
        out.append(declIndent).append(isCpp ? "enum class " : "enum<u32> ").append(prep.enumNames[ai])
            .append(isCpp ? " : ::u32{\r\n" : "{\r\n");
        for(usize vi = 0u; vi < axis.values.size(); ++vi){
            out.append(memIndent).append(prep.memberNamesByAxis[ai][vi]);
            if(vi + 1u < axis.values.size())
                out.push_back(',');
            out.append("\r\n");
        }
        out.append(declIndent).append(isCpp ? "};\r\n" : "}\r\n");
    }

    if(prep.overflow)
        return;

    if(isCpp)
        out.append("\r\n    [[nodiscard]] static constexpr ::StringView VariantName(");
    else
        out.append("StringView ").append(adhdSelectorBaseIdent).append("ShaderVariant(");

    for(usize ai = 0u; ai < prep.sortedAxes.size(); ++ai){
        if(ai > 0u)
            out.append(", ");
        out.append(isCpp ? "const " : "in ").append(prep.enumNames[ai]).push_back(' ');
        out.append(prep.paramNames[ai].data(), prep.paramNames[ai].size());
    }
    out.append(isCpp ? ")noexcept{\r\n" : "){\r\n");

    const MStringView bodyIndent = isCpp ? MStringView("        ") : MStringView("    ");
    if(prep.sortedAxes.size() == 1u){
        const ShaderDefineAxis& axis = *prep.sortedAxes[0];
        out.append(bodyIndent).append("switch(").append(prep.paramNames[0]).append("){\r\n");
        for(usize vi = 0u; vi < axis.values.size(); ++vi){
            MString sig(axis.name.data(), axis.name.size(), arena);
            sig.push_back('=');
            sig.append(axis.values[vi].data(), axis.values[vi].size());
            out.append(bodyIndent).append("case ").append(prep.enumNames[0]).append("::").append(prep.memberNamesByAxis[0][vi]).append(": return ");
            if(isCpp){
                out.append("::StringView(");
                AppendQuotedStringLiteral(out, MStringView(sig.data(), sig.size()));
                out.append(");\r\n");
            }
            else{
                AppendQuotedStringLiteral(out, MStringView(sig.data(), sig.size()));
                out.append(";\r\n");
            }
        }
        out.append(bodyIndent).append(isCpp ? "default: return ::StringView();\r\n" : "default: return \"\";\r\n");
        out.append(bodyIndent).append("}\r\n");
    }
    else{
        out.append(bodyIndent).append(isCpp ? "const ::u32 idx = " : "const u32 idx = ");
        for(usize ai = 0u; ai < prep.sortedAxes.size(); ++ai){
            if(ai > 0u)
                out.append(" + ");
            const MStringView castPrefix = isCpp ? MStringView("static_cast<::u32>(") : MStringView("cast<u32>(");
            if(prep.strides[ai] > 1u){
                out.append("(").append(castPrefix).append(prep.paramNames[ai]).append(") * ");
                AppendUnsignedDecimal(out, static_cast<u32>(prep.strides[ai]));
                out.append("u)");
            }
            else{
                out.append(castPrefix).append(prep.paramNames[ai]).push_back(')');
            }
        }
        out.append(";\r\n").append(bodyIndent).append("switch(idx){\r\n");
        for(usize comboIdx = 0u; comboIdx < prep.totalCombos; ++comboIdx){
            MString sig(arena);
            for(usize ai = 0u; ai < prep.sortedAxes.size(); ++ai){
                const usize valIdx = (comboIdx / prep.strides[ai]) % prep.sortedAxes[ai]->values.size();
                if(ai > 0u)
                    sig.push_back(';');
                sig.append(prep.sortedAxes[ai]->name.data(), prep.sortedAxes[ai]->name.size());
                sig.push_back('=');
                sig.append(prep.sortedAxes[ai]->values[valIdx].data(), prep.sortedAxes[ai]->values[valIdx].size());
            }
            out.append(bodyIndent).append("case ");
            AppendUnsignedDecimal(out, static_cast<u32>(comboIdx));
            out.append("u: return ");
            if(isCpp){
                out.append("::StringView(");
                AppendQuotedStringLiteral(out, MStringView(sig.data(), sig.size()));
                out.append(");\r\n");
            }
            else{
                AppendQuotedStringLiteral(out, MStringView(sig.data(), sig.size()));
                out.append(";\r\n");
            }
        }
        out.append(bodyIndent).append(isCpp ? "default: return ::StringView();\r\n" : "default: return \"\";\r\n");
        out.append(bodyIndent).append("}\r\n");
    }
    out.append(declIndent).append("}\r\n");
    if(isCpp)
        out.append("\r\n");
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
        || attrName == KeywordSemantics::s_ShaderDefine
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
    const b8 isShaderEntryOwner,
    MString& outErrorMsg,
    u32& outLine,
    u32& outCol
){
    if(attrs.hasAnyCookAttr && !isShaderEntryOwner){
        outErrorMsg.assign("shader cook attributes ('shader_opt', 'shader_define', 'shader_name') require '[shader(\"...\")]', '[gpu_kernel]', or '[gpu_pipeline]'");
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

    struct PendingGpuForEntry{
        MStringView ownerClass;
        MStringView callableName;
        u32 line = 1u;
        u32 column = 1u;
    };
    MVector<PendingGpuForEntry> classGpuFors(arena);
    MVector<PendingGpuForEntry> freeFnGpuFors(arena);

    const auto appendShaderEntry = [&](
        const MStringView customName,
        const MStringView stageName,
        const MStringView entryPointName,
        const MStringView optLevel,
        const Span<const ShaderDefineAxis> defines,
        const u32 errLine,
        const u32 errCol
    ) -> b8{
        const ShaderStageMappingInfo* stageInfo = LookupStageMapping(stageName);
        if(!stageInfo){
            cursor.error(errLine, errCol, "unsupported shader stage");
            return false;
        }
        ExtractedShaderEntry entry(arena);
        if(!customName.empty())
            entry.name.assign(customName.data(), customName.size());
        else
            entry.name = ComputeDefaultVirtualShaderName(defaultVirtualName, entryPointName, arena);
        if(!seenEntryNames.try_emplace(entry.name, 1u).second){
            cursor.error(errLine, errCol, "duplicate resolved shader virtual name in the same file");
            return false;
        }
        entry.stage.assign(stageInfo->archiveStage.data(), stageInfo->archiveStage.size());
        entry.slangStage.assign(stageInfo->slangStage.data(), stageInfo->slangStage.size());
        entry.shaderAssetType.assign(stageInfo->shaderAssetType.data(), stageInfo->shaderAssetType.size());
        entry.entryPoint.assign(entryPointName.data(), entryPointName.size());
        entry.sourcePath.assign(normalizedRel.data(), normalizedRel.size());
        const MStringView resolvedOpt = optLevel.empty() ? MStringView("default") : optLevel;
        entry.optimizationLevel.assign(resolvedOpt.data(), resolvedOpt.size());
        entry.defines.reserve(defines.size());
        for(const ShaderDefineAxis& axis : defines){
            ExtractedShaderDefine dstAxis(arena);
            dstAxis.name.assign(axis.name.data(), axis.name.size());
            dstAxis.values.reserve(axis.values.size());
            for(const MStringView v : axis.values)
                dstAxis.values.emplace_back(v.data(), v.size(), arena);
            entry.defines.push_back(Move(dstAxis));
        }
        outEntries.push_back(Move(entry));
        return true;
    };

    const auto scanBalancedBracesForGpuFor = [&](const MStringView ownerClass, const MStringView callableName, MVector<PendingGpuForEntry>& dst){
        // Assumes opening '{' has already been consumed; depth starts at 1.
        u32 depth = 1u;
        while(depth > 0u && !cursor.check(TokenType::EndOfFile)){
            if(cursor.check(TokenType::LeftBrace)){
                ++depth;
                cursor.advance();
                continue;
            }
            if(cursor.check(TokenType::RightBrace)){
                --depth;
                cursor.advance();
                continue;
            }
            if(cursor.check(TokenType::Identifier) && cursor.current().text == KeywordSemantics::s_GpuFor){
                const Token tok = cursor.current();
                const Token nextTok = cursor.peekNextToken();
                if(nextTok.type == TokenType::LeftParen || nextTok.type == TokenType::LeftBracket)
                    dst.push_back(PendingGpuForEntry{ ownerClass, callableName, tok.line, tok.column });
            }
            cursor.advance();
        }
    };

    while(!cursor.check(TokenType::EndOfFile) && !cursor.failed()){
        if(cursor.check(TokenType::Semicolon)){
            cursor.advance();
            continue;
        }

        MVector<ParsedAttribute> attrs(arena);
        if(cursor.check(TokenType::LeftBracket)){
            if(!AttributeParser::ParseOptionalList(cursor, attrs))
                return false;
        }

        b8 hasShaderOrKernelOrCookAttr = false;
        b8 hasGpuPipelineAttr = false;
        for(const ParsedAttribute& attr : attrs){
            if(attr.name == KeywordSemantics::s_Shader || attr.name == KeywordSemantics::s_GpuKernel || IsShaderCookAttributeName(attr.name))
                hasShaderOrKernelOrCookAttr = true;
            if(attr.name == KeywordSemantics::s_GpuPipeline)
                hasGpuPipelineAttr = true;
        }

        if(cursor.check(TokenType::Identifier) && (cursor.current().text == "class" || cursor.current().text == "enum" || cursor.current().text == "flag" || cursor.current().text == "interface")){
            const b8 isClass = (cursor.current().text == "class");
            cursor.advance();
            MStringView declName;
            if(cursor.check(TokenType::Identifier)){
                declName = cursor.current().text;
                cursor.advance();
            }

            ShaderCookAttrs pipelineCookAttrs(arena);
            if(hasGpuPipelineAttr && isClass){
                for(const ParsedAttribute& attr : attrs){
                    b8 matchedCook = false;
                    MString errMsg(arena);
                    if(!TryParseCookAttribute(attr, pipelineCookAttrs, arena, errMsg, matchedCook)){
                        cursor.error(attr.line, attr.column, MStringView(errMsg.data(), errMsg.size()));
                        return false;
                    }
                }
                MString validateErr(arena);
                u32 validateLine = 1u;
                u32 validateCol = 1u;
                if(!ValidateCookAttributes(pipelineCookAttrs, true, validateErr, validateLine, validateCol)){
                    cursor.error(validateLine, validateCol, MStringView(validateErr.data(), validateErr.size()));
                    return false;
                }
            }
            else if(hasShaderOrKernelOrCookAttr){
                cursor.error(cursor.current().line, cursor.current().column, "shader cook attributes require '[shader(\"...\")]', '[gpu_kernel]', or '[gpu_pipeline]'");
                return false;
            }

            while(!cursor.check(TokenType::EndOfFile) && !cursor.check(TokenType::Semicolon) && !cursor.check(TokenType::LeftBrace))
                cursor.advance();
            if(cursor.check(TokenType::Semicolon)){
                cursor.advance();
                continue;
            }
            if(!cursor.check(TokenType::LeftBrace))
                continue;
            cursor.advance();

            if(!isClass){
                MVector<PendingGpuForEntry> unused(arena);
                scanBalancedBracesForGpuFor({}, {}, unused);
                continue;
            }

            while(!cursor.check(TokenType::EndOfFile) && !cursor.check(TokenType::RightBrace)){
                if(cursor.check(TokenType::Semicolon)){
                    cursor.advance();
                    continue;
                }
                b8 memberPublic = false;
                b8 sawParen = false;
                b8 sawAssign = false;
                u32 parenDepth = 0u;
                u32 angleDepth = 0u;
                MStringView lastIdent;
                MStringView memberName;
                u32 memberLine = cursor.current().line;
                u32 memberCol = cursor.current().column;

                while(!cursor.check(TokenType::EndOfFile) && !cursor.check(TokenType::RightBrace)){
                    if(cursor.check(TokenType::LeftBracket) && parenDepth == 0u){
                        u32 bDepth = 1u;
                        cursor.advance();
                        while(bDepth > 0u && !cursor.check(TokenType::EndOfFile)){
                            if(cursor.check(TokenType::LeftBracket)) ++bDepth;
                            else if(cursor.check(TokenType::RightBracket)) --bDepth;
                            cursor.advance();
                        }
                        continue;
                    }
                    if(parenDepth == 0u && cursor.check(TokenType::Semicolon)){
                        cursor.advance();
                        break;
                    }
                    if(parenDepth == 0u && cursor.check(TokenType::LeftBrace)){
                        cursor.advance();
                        if(!sawAssign && !memberName.empty()){
                            if(hasGpuPipelineAttr && memberPublic && memberName != declName && LookupStageMapping(memberName) != nullptr){
                                MString epName(arena);
                                epName.append(declName.data(), declName.size());
                                epName.push_back('_');
                                epName.append(memberName.data(), memberName.size());
                                MString stageCustomName(arena);
                                if(!pipelineCookAttrs.customName.empty()){
                                    stageCustomName.append(pipelineCookAttrs.customName.data(), pipelineCookAttrs.customName.size());
                                    stageCustomName.push_back('/');
                                    stageCustomName.append(memberName.data(), memberName.size());
                                }
                                const MStringView pipeOpt = pipelineCookAttrs.hasOpt ? pipelineCookAttrs.optLevel : MStringView("default");
                                if(!appendShaderEntry(
                                    MStringView(stageCustomName.data(), stageCustomName.size()),
                                    memberName,
                                    MStringView(epName.data(), epName.size()),
                                    pipeOpt,
                                    Span<const ShaderDefineAxis>(pipelineCookAttrs.defines.data(), pipelineCookAttrs.defines.size()),
                                    memberLine,
                                    memberCol
                                ))
                                    return false;
                            }
                            scanBalancedBracesForGpuFor(declName, memberName, classGpuFors);
                        }
                        else{
                            MVector<PendingGpuForEntry> unused(arena);
                            scanBalancedBracesForGpuFor({}, {}, unused);
                        }
                        break;
                    }
                    if(cursor.check(TokenType::LeftParen)){
                        if(!sawParen && !sawAssign)
                            memberName = lastIdent;
                        sawParen = true;
                        ++parenDepth;
                        cursor.advance();
                        continue;
                    }
                    if(cursor.check(TokenType::RightParen)){
                        if(parenDepth > 0u)
                            --parenDepth;
                        cursor.advance();
                        continue;
                    }
                    if(parenDepth == 0u){
                        if(cursor.check(TokenType::Equal) && lastIdent != "operator")
                            sawAssign = true;
                        else if(cursor.check(TokenType::Less))
                            ++angleDepth;
                        else if(cursor.check(TokenType::Greater) && angleDepth > 0u)
                            --angleDepth;
                        else if(cursor.check(TokenType::GreaterGreater))
                            angleDepth = (angleDepth >= 2u) ? (angleDepth - 2u) : 0u;
                        else if(cursor.check(TokenType::Identifier)){
                            const Token& tok = cursor.current();
                            if(tok.text == "public")
                                memberPublic = true;
                            else if(tok.text == "private" || tok.text == "protected")
                                memberPublic = false;
                            else if(angleDepth == 0u && !sawParen && !sawAssign){
                                lastIdent = tok.text;
                                memberLine = tok.line;
                                memberCol = tok.column;
                            }
                        }
                    }
                    cursor.advance();
                }
            }
            if(cursor.check(TokenType::RightBrace))
                cursor.advance();
            continue;
        }

        ShaderCookAttrs cookAttrs(arena);
        b8 hasShader = false;
        b8 hasGpuKernel = false;
        b8 hasNumThreads = false;
        u32 shaderLine = 1u;
        u32 shaderCol = 1u;
        if(hasShaderOrKernelOrCookAttr){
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
                    if(attr.arguments.size() > 3u){
                        cursor.error(attr.line, attr.column, "'[gpu_kernel]' accepts at most 3 threadgroup dimensions");
                        return false;
                    }
                    for(usize k = 0u; k < attr.arguments.size(); ++k){
                        if(attr.arguments[k].kind != TokenType::IntegerLiteral && attr.arguments[k].kind != TokenType::Identifier){
                            cursor.error(attr.line, attr.column, "'[gpu_kernel(...)]' expects integer or identifier threadgroup dimensions");
                            return false;
                        }
                    }
                    hasGpuKernel = true;
                    shaderLine = attr.line;
                    shaderCol = attr.column;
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

                b8 matchedExportCallable = false;
#define NWB_ADHD_EXPORT_CALLABLE_ATTRIBUTE(attrName, declField) \
                if(!matchedExportCallable && attr.name == (attrName) && attr.arguments.empty()) \
                    matchedExportCallable = true;
#include "export_keywords.h"
#undef NWB_ADHD_EXPORT_CALLABLE_ATTRIBUTE
                if(matchedExportCallable)
                    continue;

                MStringView prohibitedErr;
#define NWB_ADHD_EXPORT_PROHIBITED_CALLABLE_ATTRIBUTE(attrName, errorMessage) \
                if(attr.name == (attrName)) prohibitedErr = (errorMessage);
#include "export_keywords.h"
#undef NWB_ADHD_EXPORT_PROHIBITED_CALLABLE_ATTRIBUTE
                if(!prohibitedErr.empty())
                    cursor.error(attr.line, attr.column, prohibitedErr);
                else
                    cursor.error(attr.line, attr.column, "unsupported attribute on shader entrypoint");
                return false;
            }

            MString validateErr(arena);
            u32 validateLine = shaderLine;
            u32 validateCol = shaderCol;
            if(!ValidateCookAttributes(cookAttrs, hasShader || hasGpuKernel, validateErr, validateLine, validateCol)){
                cursor.error(validateLine, validateCol, MStringView(validateErr.data(), validateErr.size()));
                return false;
            }

            if(hasGpuKernel && !hasShader)
                cookAttrs.stage = "compute";
        }

        // Scan top-level callable signature or statement up to ';' or '{'
        MStringView ownerClassName;
        MStringView callableName;
        MStringView prevIdent;
        b8 prevWasColonColon = false;
        b8 sawParen = false;
        b8 sawAssign = false;
        b8 isOutOfLine = false;
        u32 parenDepth = 0u;
        u32 angleDepth = 0u;
        while(!cursor.check(TokenType::EndOfFile)){
            if(parenDepth == 0u && cursor.check(TokenType::Semicolon)){
                cursor.advance();
                break;
            }
            if(parenDepth == 0u && cursor.check(TokenType::LeftBrace)){
                cursor.advance();
                if(!sawAssign && (hasShader || hasGpuKernel)){
                    if(callableName.empty()){
                        cursor.error(shaderLine, shaderCol, "expected free shader function declaration after '[shader(...)]' or '[gpu_kernel]'");
                        return false;
                    }
                    const MStringView opt = cookAttrs.hasOpt ? cookAttrs.optLevel : MStringView("default");
                    if(!appendShaderEntry(
                        cookAttrs.customName,
                        cookAttrs.stage,
                        callableName,
                        opt,
                        Span<const ShaderDefineAxis>(cookAttrs.defines.data(), cookAttrs.defines.size()),
                        shaderLine,
                        shaderCol
                    ))
                        return false;
                }
                if(!sawAssign && !callableName.empty()){
                    scanBalancedBracesForGpuFor(
                        ownerClassName,
                        callableName,
                        isOutOfLine ? classGpuFors : freeFnGpuFors
                    );
                }
                else{
                    MVector<PendingGpuForEntry> unused(arena);
                    scanBalancedBracesForGpuFor({}, {}, unused);
                }
                break;
            }
            if(parenDepth == 0u && hasShaderOrKernelOrCookAttr && cursor.check(TokenType::LeftBracket)){
                if(callableName.empty()){
                    cursor.error(shaderLine, shaderCol, "expected free shader function declaration after '[shader(...)]'");
                    return false;
                }
                break;
            }
            if(cursor.check(TokenType::LeftParen)){
                sawParen = true;
                ++parenDepth;
                cursor.advance();
                continue;
            }
            if(cursor.check(TokenType::RightParen)){
                if(parenDepth > 0u)
                    --parenDepth;
                cursor.advance();
                continue;
            }
            if(parenDepth == 0u && !sawParen && !sawAssign){
                if(cursor.check(TokenType::Equal)){
                    sawAssign = true;
                }
                else if(cursor.check(TokenType::Less)){
                    ++angleDepth;
                }
                else if(cursor.check(TokenType::Greater)){
                    if(angleDepth > 0u)
                        --angleDepth;
                }
                else if(cursor.check(TokenType::GreaterGreater)){
                    angleDepth = (angleDepth >= 2u) ? (angleDepth - 2u) : 0u;
                }
                else if(angleDepth == 0u && cursor.check(TokenType::ColonColon)){
                    if(!prevIdent.empty())
                        ownerClassName = prevIdent;
                    prevWasColonColon = true;
                    isOutOfLine = true;
                }
                else if(angleDepth == 0u && cursor.check(TokenType::Identifier)){
                    const Token nextTok = cursor.peekNextToken();
                    if(nextTok.type == TokenType::LeftParen){
                        callableName = cursor.current().text;
                    }
                    else{
                        if(!prevWasColonColon)
                            ownerClassName = {};
                        prevIdent = cursor.current().text;
                        prevWasColonColon = false;
                    }
                }
                else if(angleDepth == 0u && !cursor.check(TokenType::Identifier)){
                    prevWasColonColon = false;
                }
            }
            cursor.advance();
        }

        if((hasShader || hasGpuKernel) && callableName.empty()){
            cursor.error(shaderLine, shaderCol, "expected free shader function declaration after '[shader(...)]' or '[gpu_kernel]'");
            return false;
        }
    }

    u32 gpuForSeq = 0u;
    const auto emitGpuForEntries = [&](const MVector<PendingGpuForEntry>& list) -> b8{
        for(const PendingGpuForEntry& gf : list){
            const MString epName = FormatGpuForKernelName(
                arena,
                gf.ownerClass,
                gf.callableName,
                SourceSpan{ gf.line, gf.column },
                gpuForSeq++
            );
            if(!appendShaderEntry({}, "compute", MStringView(epName.data(), epName.size()), {}, {}, gf.line, gf.column))
                return false;
        }
        return true;
    };
    if(!emitGpuForEntries(classGpuFors) || !emitGpuForEntries(freeFnGpuFors))
        return false;

    return outErrors.empty();
}

MString ShaderMetadataExtractor::FormatGpuForKernelName(
    MetaArena& arena,
    const MStringView ownerClassName,
    const MStringView callableName,
    const SourceSpan span,
    const u32 seq
){
    MString out(arena);
    out.reserve(64u);
    out.append("GpuFor_");
    if(!ownerClassName.empty()){
        out.append(ownerClassName.data(), ownerClassName.size());
        out.push_back('_');
    }
    if(!callableName.empty())
        out.append(callableName.data(), callableName.size());
    else
        out.append("Fn");
    out.append("_L");
    AppendUnsignedDecimal(out, span.line);
    out.append("_C");
    AppendUnsignedDecimal(out, span.column);
    out.push_back('_');
    AppendUnsignedDecimal(out, seq);
    return out;
}

MString ShaderMetadataExtractor::ComputeDefaultVirtualShaderName(
    const MStringView sourceRelPath,
    const MStringView entryPointName,
    MetaArena& arena
){
    const MString normalizedRel = __hidden_adhd_shader_metadata::NormalizeGenericSourcePath(sourceRelPath, arena);
    const MStringView defaultVirtualName = StripAdhdExtension(MStringView(normalizedRel.data(), normalizedRel.size()));
    MString out(arena);
    out.assign(defaultVirtualName.data(), defaultVirtualName.size());
    if(!entryPointName.empty() && entryPointName != "main"){
        if(!out.empty())
            out.push_back('/');
        out.append(entryPointName.data(), entryPointName.size());
    }
    return out;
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
    MVector<MString> baseVariantIdents(arena);
    baseVariantIdents.reserve(entries.size());
    for(usize i = 0u; i < entries.size(); ++i){
        const ExtractedShaderEntry& entry = entries[i];
        const MString& stem = disambiguatedStems[i];
        const auto srcCountIt = sourceCounts.find(MStringView(entry.sourcePath.data(), entry.sourcePath.size()));
        const u32 countForSource = (srcCountIt != sourceCounts.end()) ? srcCountIt.value() : 1u;

        MString baseIdent(arena);
        if(!IsAsciiAlpha(stem[0]))
            baseIdent.push_back('_');
        baseIdent.append(stem.data(), stem.size());
        if(countForSource > 1u || entry.entryPoint != "main"){
            MString epPascal(arena);
            AppendPascalCaseIdentifierSegment(MStringView(entry.entryPoint.data(), entry.entryPoint.size()), epPascal);
            baseIdent.append(epPascal.data(), epPascal.size());
        }

        MString constName(arena);
        constName.append("s_");
        constName.append(baseIdent.data(), baseIdent.size());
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
        baseVariantIdents.push_back(Move(baseIdent));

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

    for(usize i = 0u; i < entries.size(); ++i){
        const ExtractedShaderEntry& entry = entries[i];
        if(entry.defines.empty())
            continue;
        MString baseIdent = baseVariantIdents[i];
        if(!baseIdent.empty() && !IsAsciiAlpha(baseIdent[0])){
            if(baseIdent[0] == '_')
                baseIdent.erase(0u, 1u);
            if(baseIdent.empty() || !IsAsciiAlpha(baseIdent[0]))
                baseIdent.insert(0u, "Shader");
        }

        MVector<ShaderDefineAxis> tmpAxes(arena);
        tmpAxes.reserve(entry.defines.size());
        for(const ExtractedShaderDefine& d : entry.defines){
            ShaderDefineAxis ax(arena);
            ax.name = MStringView(d.name.data(), d.name.size());
            ax.values.reserve(d.values.size());
            for(const MString& v : d.values)
                ax.values.push_back(MStringView(v.data(), v.size()));
            tmpAxes.push_back(Move(ax));
        }

        __hidden_adhd_shader_metadata::PreparedVariantAxes prep(arena);
        __hidden_adhd_shader_metadata::PrepareVariantAxes(
            Span<const ShaderDefineAxis>(tmpAxes.data(), tmpAxes.size()),
            MStringView(baseIdent.data(), baseIdent.size()),
            false,
            arena,
            prep
        );
        __hidden_adhd_shader_metadata::EmitPreparedVariantDeclsAndSelector(
            out,
            prep,
            MStringView(baseIdent.data(), baseIdent.size()),
            false,
            arena
        );
    }

    if(!entries.empty())
        out.append("\r\n\r\n");
    out.append("////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////\r\n\r\n");
    return out;
}

void ShaderMetadataExtractor::EmitVariantEnumsAndSelectorCpp(
    MString& out,
    const Span<const ShaderDefineAxis> defines,
    MetaArena& arena,
    MVector<MString>* const outEnumNames,
    b8* const outOverflow
){
    if(outEnumNames)
        outEnumNames->clear();
    if(outOverflow)
        *outOverflow = false;
    if(defines.empty())
        return;
    __hidden_adhd_shader_metadata::PreparedVariantAxes prep(arena);
    __hidden_adhd_shader_metadata::PrepareVariantAxes(defines, {}, true, arena, prep);
    __hidden_adhd_shader_metadata::EmitPreparedVariantDeclsAndSelector(out, prep, {}, true, arena);
    if(outOverflow)
        *outOverflow = prep.overflow;
    if(outEnumNames){
        outEnumNames->reserve(prep.enumNames.size());
        for(MString& n : prep.enumNames)
            outEnumNames->push_back(Move(n));
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

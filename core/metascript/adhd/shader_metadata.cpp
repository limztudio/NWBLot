// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "shader_metadata.h"

#include "codegen/codegen_common.h"
#include "../preprocessor.h"

#include <global/filesystem/path_identity.h>
#include <global/source_text.h>
#include <global/text_trim_parse.h>
#include <global/text_utils.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_shader_metadata{


inline constexpr ShaderStageMappingInfo s_StageMappings[] = {
    { "vertex",        "vs"    },
    { "hull",          "hs"    },
    { "domain",        "ds"    },
    { "geometry",      "gs"    },
    { "fragment",      "ps"    },
    { "compute",       "cs"    },
    { "amplification", "task"  },
    { "mesh",          "mesh"  },
    { "raygeneration", "rgen"  },
    { "anyhit",        "rahit" },
    { "closesthit",    "rchit" },
    { "miss",          "rmiss" },
    { "intersection",  "rint"  },
    { "callable",      "rcall" },
};

inline constexpr MStringView s_OptLevels[] = {
    "none",
    "default",
    "high",
    "maximal",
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
        MString enumName(axisPascal.data(), axisPascal.size(), arena);
        if(enumName.empty() || !IsAsciiAlpha(enumName[0]))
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

void EmitPreparedVariantDeclsAndSelectorCpp(
    MString& out,
    const PreparedVariantAxes& prep,
    MetaArena& arena
){
    if(prep.sortedAxes.empty())
        return;

    constexpr MStringView declIndent = "    ";
    constexpr MStringView memIndent = "        ";

    for(usize ai = 0u; ai < prep.sortedAxes.size(); ++ai){
        const ShaderDefineAxis& axis = *prep.sortedAxes[ai];
        out.append(declIndent).append("enum class ").append(prep.enumNames[ai]).append(" : ::u32{\r\n");
        for(usize vi = 0u; vi < axis.values.size(); ++vi){
            out.append(memIndent).append(prep.memberNamesByAxis[ai][vi]);
            if(vi + 1u < axis.values.size())
                out.push_back(',');
            out.append("\r\n");
        }
        out.append(declIndent).append("};\r\n");
    }

    if(prep.overflow)
        return;

    out.append("\r\n    [[nodiscard]] static constexpr ::StringView VariantName(");
    for(usize ai = 0u; ai < prep.sortedAxes.size(); ++ai){
        if(ai > 0u)
            out.append(", ");
        out.append("const ").append(prep.enumNames[ai]).push_back(' ');
        out.append(prep.paramNames[ai].data(), prep.paramNames[ai].size());
    }
    out.append(")noexcept{\r\n");

    constexpr MStringView bodyIndent = "        ";
    if(prep.sortedAxes.size() == 1u){
        const ShaderDefineAxis& axis = *prep.sortedAxes[0];
        out.append(bodyIndent).append("switch(").append(prep.paramNames[0]).append("){\r\n");
        for(usize vi = 0u; vi < axis.values.size(); ++vi){
            MString sig(axis.name.data(), axis.name.size(), arena);
            sig.push_back('=');
            sig.append(axis.values[vi].data(), axis.values[vi].size());
            out.append(bodyIndent).append("case ").append(prep.enumNames[0]).append("::").append(prep.memberNamesByAxis[0][vi]).append(": return ::StringView(");
            AppendQuotedStringLiteral(out, MStringView(sig.data(), sig.size()));
            out.append(");\r\n");
        }
        out.append(bodyIndent).append("default: return ::StringView();\r\n");
        out.append(bodyIndent).append("}\r\n");
    }
    else{
        out.append(bodyIndent).append("const ::u32 idx = ");
        for(usize ai = 0u; ai < prep.sortedAxes.size(); ++ai){
            if(ai > 0u)
                out.append(" + ");
            if(prep.strides[ai] > 1u){
                out.append("(static_cast<::u32>(").append(prep.paramNames[ai]).append(") * ");
                AppendUnsignedDecimal(out, static_cast<u32>(prep.strides[ai]));
                out.append("u)");
            }
            else{
                out.append("static_cast<::u32>(").append(prep.paramNames[ai]).push_back(')');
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
            out.append("u: return ::StringView(");
            AppendQuotedStringLiteral(out, MStringView(sig.data(), sig.size()));
            out.append(");\r\n");
        }
        out.append(bodyIndent).append("default: return ::StringView();\r\n");
        out.append(bodyIndent).append("}\r\n");
    }
    out.append(declIndent).append("}\r\n\r\n");
}


struct ExtractedOwnerMeta{
    MString ownerPipelineClass;
    MString customName;


public:
    explicit ExtractedOwnerMeta(MetaArena& arena)noexcept
        : ownerPipelineClass(arena)
        , customName(arena)
    {}
};

[[nodiscard]] b8 ExtractFromSourceImpl(
    const MStringView sourceText,
    const MStringView sourceRelPath,
    MetaArena& arena,
    const Span<const MString> macroDefinitions,
    const Span<const MStringView> reservedDefines,
    MVector<ExtractedShaderEntry>& outEntries,
    MVector<ExtractedOwnerMeta>& outOwners,
    MVector<ParseError>& outErrors
){
    outEntries.clear();
    outOwners.clear();

    const MString normalizedRel = __hidden_adhd_shader_metadata::NormalizeGenericSourcePath(sourceRelPath, arena);
    const MStringView defaultVirtualName = StripAdhdExtension(MStringView(normalizedRel.data(), normalizedRel.size()));

    MStringView effectiveSource = sourceText;
    if(HasUtf8Bom(effectiveSource))
        effectiveSource.remove_prefix(TextDetail::s_Utf8BomByteCount);

    Alloc::ScratchArena scratchArena(MetascriptArenaScope::s_ParserScratch);
    Preprocessor preprocessor(arena, scratchArena, outErrors, nullptr, false, false);
    preprocessor.setMetadataScanMode(true);
    for(const MString& defText : macroDefinitions){
        const MStringView defView(defText.data(), defText.size());
        if(defView.empty())
            continue;
        const usize eqPos = defView.find('=');
        if(eqPos != MStringView::npos)
            preprocessor.defineObjectMacro(defView.substr(0u, eqPos), defView.substr(eqPos + 1u));
        else
            preprocessor.defineObjectMacro(defView, PreprocessorSemantics::s_DefaultDefinedMacroBody);
    }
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
        const MStringView ownerPipelineClass,
        const MStringView stageName,
        const MStringView entryPointName,
        const MStringView optLevel,
        const Span<const ShaderDefineAxis> defines,
        const u32 errLine,
        const u32 errCol,
        const b8 isStandaloneShaderStage = false
    ) -> b8{
        const ShaderStageMappingInfo* stageInfo = ShaderMetadataExtractor::LookupStageMapping(stageName);
        if(!stageInfo){
            cursor.error(errLine, errCol, "unsupported shader stage");
            return false;
        }
        ExtractedShaderEntry entry(arena);
        if(!customName.empty())
            entry.name.assign(customName.data(), customName.size());
        else
            entry.name = ShaderMetadataExtractor::ComputeDefaultVirtualShaderName(defaultVirtualName, entryPointName, arena);
        if(!seenEntryNames.try_emplace(entry.name, 1u).second){
            cursor.error(errLine, errCol, "duplicate resolved shader virtual name in the same file");
            return false;
        }
        entry.stage.assign(stageInfo->archiveStage.data(), stageInfo->archiveStage.size());
        entry.entryPoint.assign(entryPointName.data(), entryPointName.size());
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
        entry.isStandaloneShaderStage = isStandaloneShaderStage;
        outEntries.push_back(Move(entry));
        ExtractedOwnerMeta ownerMeta(arena);
        ownerMeta.ownerPipelineClass.assign(ownerPipelineClass.data(), ownerPipelineClass.size());
        ownerMeta.customName.assign(customName.data(), customName.size());
        outOwners.push_back(Move(ownerMeta));
        return true;
    };

    const auto scanBalancedBracesForGpuFor = [&](const MStringView ownerClass, const MStringView callableName, MVector<PendingGpuForEntry>& dst){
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
            if(attr.name == KeywordSemantics::s_Shader || attr.name == KeywordSemantics::s_GpuKernel || ShaderMetadataExtractor::IsShaderCookAttributeName(attr.name))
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
                    if(!ShaderMetadataExtractor::TryParseCookAttribute(attr, pipelineCookAttrs, arena, errMsg, matchedCook, reservedDefines)){
                        cursor.error(attr.line, attr.column, MStringView(errMsg.data(), errMsg.size()));
                        return false;
                    }
                }
                MString validateErr(arena);
                u32 validateLine = 1u;
                u32 validateCol = 1u;
                if(!ShaderMetadataExtractor::ValidateCookAttributes(pipelineCookAttrs, true, validateErr, validateLine, validateCol)){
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
                            if(hasGpuPipelineAttr && memberPublic && memberName != declName && ShaderMetadataExtractor::LookupStageMapping(memberName) != nullptr){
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
                                    declName,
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
                    if(attr.arguments.size() != 1u || attr.arguments[0].kind != TokenType::StringLiteral || !ShaderMetadataExtractor::IsValidStageName(attr.arguments[0].text)){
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
                if(!ShaderMetadataExtractor::TryParseCookAttribute(attr, cookAttrs, arena, errMsg, matchedCook, reservedDefines)){
                    cursor.error(attr.line, attr.column, MStringView(errMsg.data(), errMsg.size()));
                    return false;
                }
                if(matchedCook)
                    continue;

                if(attr.name == KeywordSemantics::s_NumThreads){
                    if(hasGpuKernel || hasNumThreads){
                        cursor.error(attr.line, attr.column, "'[numthreads(...)]' cannot be duplicated or combined with '[gpu_kernel]'");
                        return false;
                    }
                    Array<MStringView, 3u> parsedThreads{};
                    MStringView ntErr;
                    if(!ShaderMetadataExtractor::TryParseNumThreadsAttribute(attr, parsedThreads, ntErr)){
                        cursor.error(attr.line, attr.column, ntErr);
                        return false;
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

                if(attr.arguments.empty() && KeywordSemantics::IsNoArgCallableAttribute(attr.name))
                    continue;

                const MStringView prohibitedErr = KeywordSemantics::FindProhibitedCallableAttributeError(attr.name);
                if(!prohibitedErr.empty())
                    cursor.error(attr.line, attr.column, prohibitedErr);
                else
                    cursor.error(attr.line, attr.column, "unsupported attribute on shader entrypoint");
                return false;
            }

            MString validateErr(arena);
            u32 validateLine = shaderLine;
            u32 validateCol = shaderCol;
            if(!ShaderMetadataExtractor::ValidateCookAttributes(cookAttrs, hasShader || hasGpuKernel, validateErr, validateLine, validateCol)){
                cursor.error(validateLine, validateCol, MStringView(validateErr.data(), validateErr.size()));
                return false;
            }

            if(hasGpuKernel && !hasShader)
                cookAttrs.stage = "compute";
        }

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
                        {},
                        cookAttrs.stage,
                        callableName,
                        opt,
                        Span<const ShaderDefineAxis>(cookAttrs.defines.data(), cookAttrs.defines.size()),
                        shaderLine,
                        shaderCol,
                        hasShader && !hasGpuKernel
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
            const MString epName = ShaderMetadataExtractor::FormatGpuForKernelName(
                arena,
                gf.ownerClass,
                gf.callableName,
                SourceSpan{ gf.line, gf.column },
                gpuForSeq++
            );
            if(!appendShaderEntry({}, {}, "compute", MStringView(epName.data(), epName.size()), {}, {}, gf.line, gf.column))
                return false;
        }
        return true;
    };
    if(!emitGpuForEntries(classGpuFors) || !emitGpuForEntries(freeFnGpuFors))
        return false;

    return outErrors.empty();
}

[[nodiscard]] b8 HasDefineName(const Span<const MString> macroDefinitions, const MStringView targetDefine)noexcept{
    if(targetDefine.empty())
        return false;
    for(const MString& defText : macroDefinitions){
        const MStringView defView(defText.data(), defText.size());
        const usize eqPos = defView.find('=');
        const MStringView defName = (eqPos == MStringView::npos) ? defView : defView.substr(0u, eqPos);
        if(defName == targetDefine)
            return true;
    }
    return false;
}

[[nodiscard]] b8 HasAsciiSuffixIgnoreCase(const MStringView text, const MStringView suffix)noexcept{
    if(text.size() < suffix.size())
        return false;
    const MStringView tail = text.substr(text.size() - suffix.size());
    for(usize i = 0u; i < suffix.size(); ++i){
        char a = tail[i];
        char b = suffix[i];
        if(a >= 'A' && a <= 'Z')
            a = static_cast<char>(a + ('a' - 'A'));
        if(b >= 'A' && b <= 'Z')
            b = static_cast<char>(b + ('a' - 'A'));
        if(a != b)
            return false;
    }
    return true;
}

[[nodiscard]] b8 HasSlangExternHeaderExtension(const MStringView path)noexcept{
    return HasAsciiSuffixIgnoreCase(path, ".slang") || HasAsciiSuffixIgnoreCase(path, ".slangi");
}

void PopulateScannedDirectiveHeaderSpec(const MStringView rawPath, ScannedSourceDirective& outDirective){
    const MStringView trimmed = TrimView(rawPath);
    if(trimmed.size() >= 2u && trimmed.front() == '<' && trimmed.back() == '>'){
        const MStringView inner = TrimView(trimmed.substr(1u, trimmed.size() - 2u));
        outDirective.kind = SourceDirectiveKind::Standard;
        outDirective.name.assign(inner.data(), inner.size());
        return;
    }
    outDirective.kind = SourceDirectiveKind::Relative;
    outDirective.name.assign(trimmed.data(), trimmed.size());
}

[[nodiscard]] b8 TryParseScanIncludeLine(const MStringView line, ScannedSourceDirective& outDirective){
    usize cursor = 0u;
    while(cursor < line.size() && (line[cursor] == ' ' || line[cursor] == '\t' || line[cursor] == '\r'))
        ++cursor;
    if(cursor >= line.size() || line[cursor] != '#')
        return false;
    ++cursor;
    while(cursor < line.size() && (line[cursor] == ' ' || line[cursor] == '\t'))
        ++cursor;
    const usize dirBegin = cursor;
    while(cursor < line.size() && IsAsciiIdentifierChar(line[cursor]))
        ++cursor;
    const MStringView directive = line.substr(dirBegin, cursor - dirBegin);
    const MStringView trimmedLine = TrimView(line);
    if(directive == "include_next" || directive == "import"){
        const MStringView rest = TrimView(line.substr(cursor));
        outDirective.kind = SourceDirectiveKind::Unsupported;
        outDirective.name.assign(rest.data(), rest.size());
        outDirective.rawLine.assign(trimmedLine.data(), trimmedLine.size());
        outDirective.isSlangHeader = false;
        return true;
    }
    if(directive != "include" && directive != "include_generated")
        return false;

    while(cursor < line.size() && (line[cursor] == ' ' || line[cursor] == '\t'))
        ++cursor;
    outDirective.rawLine.assign(trimmedLine.data(), trimmedLine.size());
    outDirective.isSlangHeader = false;
    if(cursor >= line.size()){
        outDirective.kind = SourceDirectiveKind::Unsupported;
        return true;
    }

    MChar closeDelim = '"';
    if(line[cursor] == '"'){
        outDirective.kind = SourceDirectiveKind::Relative;
    }
    else if(line[cursor] == '<'){
        outDirective.kind = SourceDirectiveKind::Standard;
        closeDelim = '>';
    }
    else{
        const MStringView rest = TrimView(line.substr(cursor));
        outDirective.kind = SourceDirectiveKind::Macro;
        outDirective.name.assign(rest.data(), rest.size());
        return true;
    }
    ++cursor;
    const usize closePos = line.find(closeDelim, cursor);
    if(closePos == MStringView::npos || closePos <= cursor){
        outDirective.kind = SourceDirectiveKind::Unsupported;
        return true;
    }
    const MStringView incName = line.substr(cursor, closePos - cursor);
    outDirective.name.assign(incName.data(), incName.size());
    return true;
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

b8 ShaderMetadataExtractor::IsReservedShaderDefineName(const MStringView name, const Span<const MStringView> reservedDefines)noexcept{
    for(const MStringView reserved : reservedDefines){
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

b8 ShaderMetadataExtractor::TryParseNumThreadsAttribute(
    const ParsedAttribute& attr,
    Array<MStringView, 3u>& outNumThreads,
    MStringView& outErrorMsg
)noexcept{
    if(attr.arguments.empty() || attr.arguments.size() > 3u){
        outErrorMsg = "'[numthreads(...)]' expects 1 to 3 integer or identifier arguments";
        return false;
    }
    outNumThreads[0] = "1";
    outNumThreads[1] = "1";
    outNumThreads[2] = "1";
    for(usize i = 0u; i < attr.arguments.size(); ++i){
        if(attr.arguments[i].kind != TokenType::IntegerLiteral && attr.arguments[i].kind != TokenType::Identifier){
            outErrorMsg = "'[numthreads(...)]' expects integer or identifier threadgroup dimensions";
            return false;
        }
        outNumThreads[i] = attr.arguments[i].text;
    }
    return true;
}

b8 ShaderMetadataExtractor::TryParseCookAttribute(
    const ParsedAttribute& attr,
    ShaderCookAttrs& attrs,
    MetaArena& arena,
    MString& outErrorMsg,
    b8& outMatched,
    const Span<const MStringView> reservedDefines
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
        if(IsReservedShaderDefineName(defName, reservedDefines)){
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
    MVector<ParseError>& outErrors,
    const ShaderMetadataOptions& options
){
    MVector<__hidden_adhd_shader_metadata::ExtractedOwnerMeta> primaryOwners(arena);
    if(!__hidden_adhd_shader_metadata::ExtractFromSourceImpl(
        sourceText,
        sourceRelPath,
        arena,
        options.macroDefinitions,
        options.reservedDefines,
        outEntries,
        primaryOwners,
        outErrors
    ))
        return false;

    b8 hasMeshEntry = false;
    for(const ExtractedShaderEntry& entry : outEntries){
        if(entry.stage == "mesh"){
            hasMeshEntry = true;
            break;
        }
    }
    if(!hasMeshEntry || options.meshComputeEmulationDefine.empty() || __hidden_adhd_shader_metadata::HasDefineName(options.macroDefinitions, options.meshComputeEmulationDefine))
        return true;

    MVector<MString> shadowMacros(arena);
    shadowMacros.reserve(options.macroDefinitions.size() + 1u);
    for(const MString& defText : options.macroDefinitions)
        shadowMacros.push_back(defText);
    {
        MString emulDef(options.meshComputeEmulationDefine.data(), options.meshComputeEmulationDefine.size(), arena);
        emulDef.append("=1");
        shadowMacros.push_back(Move(emulDef));
    }

    MVector<ExtractedShaderEntry> shadowEntries(arena);
    MVector<__hidden_adhd_shader_metadata::ExtractedOwnerMeta> shadowOwners(arena);
    MVector<ParseError> shadowErrors(arena);
    if(!__hidden_adhd_shader_metadata::ExtractFromSourceImpl(
        sourceText,
        sourceRelPath,
        arena,
        Span<const MString>(shadowMacros.data(), shadowMacros.size()),
        options.reservedDefines,
        shadowEntries,
        shadowOwners,
        shadowErrors
    )){
        for(ParseError& err : shadowErrors)
            outErrors.push_back(Move(err));
        return false;
    }

    for(usize meshIdx = 0u; meshIdx < outEntries.size(); ++meshIdx){
        ExtractedShaderEntry& meshEntry = outEntries[meshIdx];
        if(meshEntry.stage != "mesh")
            continue;
        const __hidden_adhd_shader_metadata::ExtractedOwnerMeta& meshOwner = primaryOwners[meshIdx];

        b8 stillMesh = false;
        for(usize sIdx = 0u; sIdx < shadowEntries.size(); ++sIdx){
            const ExtractedShaderEntry& sEntry = shadowEntries[sIdx];
            const __hidden_adhd_shader_metadata::ExtractedOwnerMeta& sOwner = shadowOwners[sIdx];
            if(sEntry.stage != "mesh")
                continue;
            if(!meshOwner.ownerPipelineClass.empty()){
                if(sOwner.ownerPipelineClass == meshOwner.ownerPipelineClass){
                    stillMesh = true;
                    break;
                }
            }
            else if(sEntry.name == meshEntry.name || sEntry.entryPoint == meshEntry.entryPoint){
                stillMesh = true;
                break;
            }
        }
        if(stillMesh)
            continue;

        const ExtractedShaderEntry* matchedCompute = nullptr;
        for(usize sIdx = 0u; sIdx < shadowEntries.size(); ++sIdx){
            const ExtractedShaderEntry& sEntry = shadowEntries[sIdx];
            const __hidden_adhd_shader_metadata::ExtractedOwnerMeta& sOwner = shadowOwners[sIdx];
            if(sEntry.stage != "cs")
                continue;
            if(!meshOwner.ownerPipelineClass.empty()){
                if(sOwner.ownerPipelineClass == meshOwner.ownerPipelineClass){
                    matchedCompute = &sEntry;
                    break;
                }
            }
            else{
                b8 existedAsComputeInPrimary = false;
                for(const ExtractedShaderEntry& pEntry : outEntries){
                    if(pEntry.stage == "cs" && pEntry.name == sEntry.name && pEntry.entryPoint == sEntry.entryPoint){
                        existedAsComputeInPrimary = true;
                        break;
                    }
                }
                if(existedAsComputeInPrimary)
                    continue;
                if(
                    (!meshOwner.customName.empty() && sOwner.customName == meshOwner.customName)
                    || sEntry.name == meshEntry.name
                    || sEntry.entryPoint == meshEntry.entryPoint
                ){
                    matchedCompute = &sEntry;
                    break;
                }
            }
        }
        if(matchedCompute)
            meshEntry.meshComputeShadowEntryPoint.assign(matchedCompute->entryPoint.data(), matchedCompute->entryPoint.size());
    }

    return true;
}

b8 ShaderMetadataExtractor::ScanSourceDirectives(
    const MStringView sourceText,
    MetaArena& arena,
    MVector<ScannedSourceDirective>& outDirectives
){
    outDirectives.clear();

    MStringView effectiveSource = sourceText;
    if(HasUtf8Bom(effectiveSource))
        effectiveSource.remove_prefix(TextDetail::s_Utf8BomByteCount);

    MString masked(effectiveSource.data(), effectiveSource.size(), arena);
    SpliceSourceLines(masked);
    MaskCStyleSourceComments(masked);

    struct ScanCondFrame{
        b8 parentActive = true;
        b8 active = true;
        b8 branchTaken = false;
    };
    MVector<ScanCondFrame> condStack(arena);
    const auto isCurrentlyActive = [&]() -> b8{
        return condStack.empty() || condStack.back().active;
    };

    MString codeOnly(arena);
    codeOnly.reserve(masked.size());

    usize cursor = 0u;
    while(cursor < masked.size()){
        const usize lineBegin = cursor;
        usize lineEnd = cursor;
        while(lineEnd < masked.size() && masked[lineEnd] != '\n')
            ++lineEnd;
        const usize nextCursor = (lineEnd < masked.size()) ? (lineEnd + 1u) : lineEnd;
        const MStringView line(masked.data() + lineBegin, lineEnd - lineBegin);

        usize pos = 0u;
        while(pos < line.size() && (line[pos] == ' ' || line[pos] == '\t' || line[pos] == '\r'))
            ++pos;

        if(pos < line.size() && line[pos] == '#'){
            usize dirPos = pos + 1u;
            while(dirPos < line.size() && (line[dirPos] == ' ' || line[dirPos] == '\t'))
                ++dirPos;
            const usize idBegin = dirPos;
            while(dirPos < line.size() && IsAsciiIdentifierChar(line[dirPos]))
                ++dirPos;
            const MStringView dirName = line.substr(idBegin, dirPos - idBegin);
            const MStringView rest = TrimView(line.substr(dirPos));

            if(dirName == "if"){
                const b8 parentActive = isCurrentlyActive();
                const b8 literalFalse = (rest == "0" || rest == "false");
                const b8 literalTrue = (rest == "1" || rest == "true");
                condStack.push_back(ScanCondFrame{ parentActive, parentActive && !literalFalse, literalTrue });
            }
            else if(dirName == "ifdef" || dirName == "ifndef"){
                const b8 parentActive = isCurrentlyActive();
                condStack.push_back(ScanCondFrame{ parentActive, parentActive, false });
            }
            else if(dirName == "elif"){
                if(!condStack.empty()){
                    ScanCondFrame& top = condStack.back();
                    if(top.branchTaken){
                        top.active = false;
                    }
                    else{
                        const b8 literalFalse = (rest == "0" || rest == "false");
                        const b8 literalTrue = (rest == "1" || rest == "true");
                        top.active = top.parentActive && !literalFalse;
                        if(literalTrue)
                            top.branchTaken = true;
                    }
                }
            }
            else if(dirName == "else"){
                if(!condStack.empty()){
                    ScanCondFrame& top = condStack.back();
                    top.active = top.branchTaken ? false : top.parentActive;
                    top.branchTaken = true;
                }
            }
            else if(dirName == "endif"){
                if(!condStack.empty())
                    condStack.pop_back();
            }
            else if(isCurrentlyActive()){
                ScannedSourceDirective parsed(arena);
                if(__hidden_adhd_shader_metadata::TryParseScanIncludeLine(line, parsed))
                    outDirectives.push_back(Move(parsed));
            }
            codeOnly.push_back('\n');
        }
        else if(isCurrentlyActive()){
            codeOnly.append(line.data(), line.size());
            if(lineEnd < masked.size())
                codeOnly.push_back('\n');
        }
        else{
            if(lineEnd < masked.size())
                codeOnly.push_back('\n');
        }

        cursor = nextCursor;
    }

    Lexer lexer(MStringView(codeOnly.data(), codeOnly.size()));
    Token prev = lexer.next();
    while(prev.type != TokenType::EndOfFile){
        if(prev.type == TokenType::Identifier && prev.text == "extern"){
            const Token nextTok = lexer.next();
            if(nextTok.type == TokenType::StringLiteral && !nextTok.text.empty()){
                ScannedSourceDirective dir(arena);
                __hidden_adhd_shader_metadata::PopulateScannedDirectiveHeaderSpec(nextTok.text, dir);
                if(!dir.name.empty() && __hidden_adhd_shader_metadata::HasSlangExternHeaderExtension(MStringView(dir.name.data(), dir.name.size()))){
                    dir.isSlangHeader = true;
                    outDirectives.push_back(Move(dir));
                }
            }
            prev = nextTok;
            continue;
        }
        if(prev.type == TokenType::LeftBracket){
            u32 bracketDepth = 1u;
            Token tok = lexer.next();
            while(tok.type != TokenType::EndOfFile && bracketDepth > 0u){
                if(tok.type == TokenType::LeftBracket){
                    ++bracketDepth;
                    tok = lexer.next();
                    continue;
                }
                if(tok.type == TokenType::RightBracket){
                    --bracketDepth;
                    tok = lexer.next();
                    continue;
                }
                if(bracketDepth == 1u && tok.type == TokenType::Identifier && tok.text == KeywordSemantics::s_ExternAttrSlangHeader){
                    const Token lparen = lexer.next();
                    if(lparen.type == TokenType::LeftParen){
                        const Token strTok = lexer.next();
                        if(strTok.type == TokenType::StringLiteral && !strTok.text.empty()){
                            const Token rparen = lexer.next();
                            if(rparen.type == TokenType::RightParen){
                                ScannedSourceDirective dir(arena);
                                __hidden_adhd_shader_metadata::PopulateScannedDirectiveHeaderSpec(strTok.text, dir);
                                if(!dir.name.empty()){
                                    dir.isSlangHeader = true;
                                    outDirectives.push_back(Move(dir));
                                }
                                tok = lexer.next();
                                continue;
                            }
                            tok = rparen;
                            continue;
                        }
                        tok = strTok;
                        continue;
                    }
                    tok = lparen;
                    continue;
                }
                tok = lexer.next();
            }
            prev = tok;
            continue;
        }
        prev = lexer.next();
    }

    return true;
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
    __hidden_adhd_shader_metadata::PrepareVariantAxes(defines, arena, prep);
    __hidden_adhd_shader_metadata::EmitPreparedVariantDeclsAndSelectorCpp(out, prep, arena);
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


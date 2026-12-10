// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "shader_metadata.h"

#include "codegen/codegen_common.h"
#include "parser/decl_parser.h"
#include "../literal_decoder.h"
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

[[nodiscard]] const ShaderStageMappingInfo* LookupStageMapping(const MStringView slangStage)noexcept{
    for(const ShaderStageMappingInfo& entry : s_StageMappings){
        if(entry.slangStage == slangStage)
            return &entry;
    }
    return nullptr;
}

[[nodiscard]] b8 IsValidOptimizationLevel(const MStringView optLevel)noexcept{
    for(const MStringView candidate : s_OptLevels){
        if(candidate == optLevel)
            return true;
    }
    return false;
}

[[nodiscard]] b8 IsReservedShaderDefineName(const MStringView name, const Span<const MStringView> reservedDefines)noexcept{
    for(const MStringView reserved : reservedDefines){
        if(reserved == name)
            return true;
    }
    return false;
}

[[nodiscard]] b8 IsValidShaderDefineValue(const MStringView value)noexcept{
    if(value.empty() || TrimView(value) != value)
        return false;
    for(const char ch : value){
        if(ch == ';' || ch == '|' || ch == '\0' || ch == '\r' || ch == '\n')
            return false;
    }
    return true;
}

void MergeShaderDefineAxes(MVector<ShaderDefineAxis>& outDefines, const Span<const ShaderDefineAxis> srcDefines){
    for(const ShaderDefineAxis& ax : srcDefines){
        if(ax.values.empty())
            continue;
        b8 found = false;
        for(ShaderDefineAxis& existing : outDefines){
            if(existing.name == ax.name){
                found = true;
                for(const MStringView val : ax.values){
                    b8 hasVal = false;
                    for(const MStringView prev : existing.values){
                        if(prev == val){
                            hasVal = true;
                            break;
                        }
                    }
                    if(!hasVal)
                        existing.values.push_back(val);
                }
                break;
            }
        }
        if(!found)
            outDefines.push_back(ax);
    }
}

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

void EmitEnumDeclsAndSelectorFromPrepared(
    MString& out,
    const PreparedVariantAxes& prep,
    const Span<const MString> paramEnumTypes,
    const MStringView selectorName,
    const b8 emitEnumDecls,
    MetaArena& arena
){
    constexpr MStringView declIndent = "    ";
    constexpr MStringView memIndent = "        ";

    if(emitEnumDecls){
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
    }

    if(prep.overflow)
        return;

    if(prep.sortedAxes.empty()){
        out.append("\r\n    [[nodiscard]] static constexpr ::StringView ").append(selectorName).append("()noexcept{ return ::StringView(\"default\"); }\r\n");
        return;
    }

    out.append("\r\n    [[nodiscard]] static constexpr ::StringView ").append(selectorName).append("(");
    for(usize ai = 0u; ai < prep.sortedAxes.size(); ++ai){
        if(ai > 0u)
            out.append(", ");
        const MString& enumTypeName = (ai < paramEnumTypes.size()) ? paramEnumTypes[ai] : prep.enumNames[ai];
        out.append("const ").append(enumTypeName).push_back(' ');
        out.append(prep.paramNames[ai].data(), prep.paramNames[ai].size());
    }
    out.append(")noexcept{\r\n");

    constexpr MStringView bodyIndent = "        ";
    if(prep.sortedAxes.size() == 1u){
        const ShaderDefineAxis& axis = *prep.sortedAxes[0];
        const MString& enumTypeName = (!paramEnumTypes.empty()) ? paramEnumTypes[0] : prep.enumNames[0];
        out.append(bodyIndent).append("switch(").append(prep.paramNames[0]).append("){\r\n");
        for(usize vi = 0u; vi < axis.values.size(); ++vi){
            MString sig(axis.name.data(), axis.name.size(), arena);
            sig.push_back('=');
            sig.append(axis.values[vi].data(), axis.values[vi].size());
            out.append(bodyIndent).append("case ").append(enumTypeName).append("::").append(prep.memberNamesByAxis[0][vi]).append(": return ::StringView(");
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

void EmitPreparedVariantDeclsAndSelectorCpp(
    MString& out,
    const PreparedVariantAxes& prep,
    MetaArena& arena
){
    if(prep.sortedAxes.empty())
        return;
    EmitEnumDeclsAndSelectorFromPrepared(out, prep, {}, "VariantName", true, arena);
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

[[nodiscard]] b8 TryFormatCanonicalGpuConstantExpr(
    const Expr& expr,
    MString& out,
    MStringView& outErrorMsg
){
    if(expr.kind == ExprKind::BoolLiteral){
        out.append(expr.text.data(), expr.text.size());
        return true;
    }
    if(expr.kind == ExprKind::IntegerLiteral){
        u64 val = 0u;
        if(!LiteralDecoder::TryParseUnsignedIntegerLiteral(expr.text, val)){
            outErrorMsg = "'gpu_instantiate' constant integer argument could not be decoded";
            return false;
        }
        AppendUnsignedDecimal(out, static_cast<usize>(val));
        return true;
    }
    if(expr.kind == ExprKind::Unary && expr.op == TokenType::Minus && !expr.isPostfix && expr.lhs && expr.lhs->kind == ExprKind::IntegerLiteral){
        u64 val = 0u;
        if(!LiteralDecoder::TryParseUnsignedIntegerLiteral(expr.lhs->text, val)){
            outErrorMsg = "'gpu_instantiate' constant integer argument could not be decoded";
            return false;
        }
        if(val != 0u)
            out.push_back('-');
        AppendUnsignedDecimal(out, static_cast<usize>(val));
        return true;
    }
    if(expr.kind == ExprKind::ScopeAccess && !expr.lhs && !expr.scopeChain.empty()){
        for(usize i = 0u; i < expr.scopeChain.size(); ++i){
            if(i > 0u)
                out.append("::");
            out.append(expr.scopeChain[i].data(), expr.scopeChain[i].size());
        }
        return true;
    }
    outErrorMsg = "'gpu_instantiate' constant arguments must be integer literals, booleans, or scoped enum members";
    return false;
}

[[nodiscard]] b8 TryFormatCanonicalGpuTypeRef(
    const TypeRef& type,
    MString& out,
    MStringView& outErrorMsg
){
    if(type.refMode != ParamPassingMode::None || type.isFuncType || type.isAuto || type.name.empty()){
        outErrorMsg = "'gpu_instantiate' type arguments must be canonical concrete types";
        return false;
    }
    out.append(type.name.data(), type.name.size());
    if(!type.templateArgs.empty()){
        out.push_back('<');
        for(usize i = 0u; i < type.templateArgs.size(); ++i){
            if(i > 0u)
                out.push_back(',');
            const TypeArg& ta = type.templateArgs[i];
            if(ta.type){
                if(!TryFormatCanonicalGpuTypeRef(*ta.type, out, outErrorMsg))
                    return false;
            }
            else if(ta.constantExpr){
                if(!TryFormatCanonicalGpuConstantExpr(*ta.constantExpr, out, outErrorMsg))
                    return false;
            }
            else{
                outErrorMsg = "'gpu_instantiate' received empty template argument";
                return false;
            }
        }
        out.push_back('>');
    }
    return true;
}

[[nodiscard]] b8 ExtractFromSourceImpl(
    const MStringView sourceText,
    const MStringView sourceRelPath,
    MetaArena& arena,
    const Span<const MString> macroDefinitions,
    const Span<const MStringView> reservedDefines,
    MVector<ExtractedShaderEntry>& outEntries,
    MVector<ExtractedOwnerMeta>& outOwners,
    MVector<ParseError>& outErrors,
    IIncludeResolver* const includeResolver = nullptr,
    const b8 expandIncludes = false
){
    outEntries.clear();
    outOwners.clear();

    if(!expandIncludes){
        const b8 mightContainShaderDecl =
            sourceText.find("shader") != MStringView::npos
            || sourceText.find("gpu_kernel") != MStringView::npos
            || sourceText.find("gpu_pipeline") != MStringView::npos
            || sourceText.find("gpu_for") != MStringView::npos
            || sourceText.find("gpu_instantiate") != MStringView::npos;
        if(!mightContainShaderDecl)
            return true;
    }

    const MString normalizedRel = __hidden_adhd_shader_metadata::NormalizeGenericSourcePath(sourceRelPath, arena);
    const MStringView defaultVirtualName = StripAdhdExtension(MStringView(normalizedRel.data(), normalizedRel.size()));

    MStringView effectiveSource = sourceText;
    if(HasUtf8Bom(effectiveSource))
        effectiveSource.remove_prefix(TextDetail::s_Utf8BomByteCount);

    Alloc::ScratchArena scratchArena(MetascriptArenaScope::s_ParserScratch);
    Preprocessor preprocessor(arena, scratchArena, outErrors, expandIncludes ? includeResolver : nullptr, false);
    preprocessor.setMetadataScanMode(!expandIncludes);
    preprocessor.defineObjectMacros(macroDefinitions);
    MString cleanSource(arena);
    if(!preprocessor.process(effectiveSource, cleanSource))
        return false;

    const MStringView cleanView(cleanSource.data(), cleanSource.size());
    TranslationUnit unit(arena);
    ParserCursor cursor(cleanView, arena, scratchArena, outErrors, &preprocessor);
    DeclParser parser(cursor, cleanView, &preprocessor);
    parser.setReservedShaderDefines(reservedDefines);
    if(!parser.parseTranslationUnit(unit)){
        if(!expandIncludes && includeResolver != nullptr){
            outEntries.clear();
            outOwners.clear();
            outErrors.clear();
            return ExtractFromSourceImpl(
                sourceText,
                sourceRelPath,
                arena,
                macroDefinitions,
                reservedDefines,
                outEntries,
                outOwners,
                outErrors,
                includeResolver,
                true
            );
        }
        return false;
    }

    MStringMap<const MethodDecl*> templateKernels(arena);
    MStringMap<const ClassDecl*> templatePipelines(arena);
    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && fn->isGpuKernel && !fn->templateParams.empty() && !fn->name.empty())
            templateKernels.try_emplace(MString(fn->name.data(), fn->name.size(), arena), fn);
    }
    for(const ClassDecl* cls : unit.classes){
        if(cls && cls->isGpuPipeline && !cls->templateParams.empty() && !cls->name.empty())
            templatePipelines.try_emplace(MString(cls->name.data(), cls->name.size(), arena), cls);
    }

    if(!expandIncludes && includeResolver != nullptr){
        b8 needsIncludedTemplates = false;
        for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
            if(!inst || inst->isImported || inst->targetName.empty())
                continue;
            const MString key(inst->targetName.data(), inst->targetName.size(), arena);
            if(templateKernels.find(key) == templateKernels.end()
                && templatePipelines.find(key) == templatePipelines.end())
            {
                needsIncludedTemplates = true;
                break;
            }
        }
        if(needsIncludedTemplates){
            outEntries.clear();
            outOwners.clear();
            outErrors.clear();
            return ExtractFromSourceImpl(
                sourceText,
                sourceRelPath,
                arena,
                macroDefinitions,
                reservedDefines,
                outEntries,
                outOwners,
                outErrors,
                includeResolver,
                true
            );
        }
    }

    MStringMap<u8> seenEntryNames(arena);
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
        const ShaderStageMappingInfo* stageInfo = __hidden_adhd_shader_metadata::LookupStageMapping(stageName);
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

    const auto findOutOfLineBody = [&](const ClassDecl& cls, const MethodDecl& m)noexcept -> const MethodDecl*{
        for(const MethodDecl* om : unit.outOfLineMethods){
            if(om && om->hasBody && om->ownerClassName == cls.name && om->name == m.name && om->isImported == m.isImported)
                return om;
        }
        return nullptr;
    };
    const auto collectPipelineStageMethods = [&](const ClassDecl& cls, MVector<const MethodDecl*>& outStages){
        outStages.clear();
        for(const MethodDecl* m : cls.methods){
            if(!m || m->access != AccessSpecifier::Public || m->isConstructor || m->isDestructor || m->isOperator)
                continue;
            if(!ShaderMetadataExtractor::IsValidStageName(m->name))
                continue;
            if(!m->hasBody && !findOutOfLineBody(cls, *m))
                continue;
            outStages.push_back(m);
        }
    };
    const auto collectStageDefinesForMethod = [&](const ClassDecl& cls, const MethodDecl& stageMethod, MVector<ShaderDefineAxis>& outDefs){
        outDefs.clear();
        __hidden_adhd_shader_metadata::MergeShaderDefineAxes(outDefs, Span<const ShaderDefineAxis>(cls.shaderDefines.data(), cls.shaderDefines.size()));
        __hidden_adhd_shader_metadata::MergeShaderDefineAxes(outDefs, Span<const ShaderDefineAxis>(stageMethod.shaderDefines.data(), stageMethod.shaderDefines.size()));
    };

    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || fn->isImported || fn->isExtern || !fn->templateParams.empty())
            continue;
        if(!fn->isGpuKernel && fn->shaderStage.empty())
            continue;
        const MStringView stageName = fn->isGpuKernel ? MStringView("compute") : fn->shaderStage;
        const MStringView optLevel = fn->hasShaderOpt ? fn->shaderOptLevel : MStringView{};
        const b8 isStandaloneStage = !fn->isGpuKernel && !fn->shaderStage.empty();
        if(!appendShaderEntry(
            fn->shaderCustomName,
            {},
            stageName,
            fn->name,
            optLevel,
            Span<const ShaderDefineAxis>(fn->shaderDefines.data(), fn->shaderDefines.size()),
            fn->span.line,
            fn->span.column,
            isStandaloneStage
        ))
            return false;
    }

    MVector<const MethodDecl*> stageMethods(arena);
    MVector<ShaderDefineAxis> stageDefines(arena);
    for(const ClassDecl* cls : unit.classes){
        if(!cls || cls->isImported || cls->isExtern || !cls->isGpuPipeline || !cls->templateParams.empty())
            continue;
        collectPipelineStageMethods(*cls, stageMethods);
        for(const MethodDecl* m : stageMethods){
            MString epName(arena);
            epName.append(cls->name.data(), cls->name.size());
            epName.push_back('_');
            epName.append(m->name.data(), m->name.size());

            MString resolvedCustom(arena);
            if(!m->shaderCustomName.empty())
                resolvedCustom.assign(m->shaderCustomName.data(), m->shaderCustomName.size());
            else if(!cls->shaderCustomName.empty()){
                resolvedCustom.append(cls->shaderCustomName.data(), cls->shaderCustomName.size());
                resolvedCustom.push_back('/');
                resolvedCustom.append(m->name.data(), m->name.size());
            }

            const MStringView resolvedOpt = m->hasShaderOpt
                ? m->shaderOptLevel
                : (cls->hasShaderOpt ? cls->shaderOptLevel : MStringView{});
            collectStageDefinesForMethod(*cls, *m, stageDefines);
            if(!appendShaderEntry(
                MStringView(resolvedCustom.data(), resolvedCustom.size()),
                cls->name,
                m->name,
                MStringView(epName.data(), epName.size()),
                resolvedOpt,
                Span<const ShaderDefineAxis>(stageDefines.data(), stageDefines.size()),
                m->span.line,
                m->span.column,
                false
            ))
                return false;
        }
    }

    for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst || inst->isImported)
            continue;
        MString canonicalSig(arena);
        MStringView canonErr;
        if(!ShaderMetadataExtractor::TryFormatCanonicalGpuTemplateArgs(
            Span<const TypeArg>(inst->templateArgs.data(), inst->templateArgs.size()),
            arena,
            canonicalSig,
            canonErr
        )){
            cursor.error(inst->span.line, inst->span.column, canonErr);
            return false;
        }
        const MString mangledSuffix = ShaderMetadataExtractor::FormatGpuTemplateMangledSuffix(
            MStringView(canonicalSig.data(), canonicalSig.size()),
            arena
        );
        const MString mangledEntryBase = ShaderMetadataExtractor::FormatGpuTemplateEntryBase(
            inst->targetName,
            MStringView(mangledSuffix.data(), mangledSuffix.size()),
            arena
        );

        const MString targetKey(inst->targetName.data(), inst->targetName.size(), arena);
        const auto kernelIt = templateKernels.find(targetKey);
        if(kernelIt != templateKernels.end()){
            const MethodDecl* const k = kernelIt.value();
            const MString resolvedAssetName = ShaderMetadataExtractor::ResolveGpuTemplateKernelAssetName(
                k->shaderCustomName,
                inst->shaderCustomName,
                MStringView(mangledSuffix.data(), mangledSuffix.size()),
                MStringView(mangledEntryBase.data(), mangledEntryBase.size()),
                defaultVirtualName,
                arena
            );
            const MStringView resolvedOpt = inst->hasShaderOpt
                ? inst->shaderOptLevel
                : (k->hasShaderOpt ? k->shaderOptLevel : MStringView("default"));
            if(!appendShaderEntry(
                MStringView(resolvedAssetName.data(), resolvedAssetName.size()),
                {},
                "compute",
                MStringView(mangledEntryBase.data(), mangledEntryBase.size()),
                resolvedOpt,
                Span<const ShaderDefineAxis>(k->shaderDefines.data(), k->shaderDefines.size()),
                inst->span.line,
                inst->span.column,
                false
            ))
                return false;
            continue;
        }

        const auto pipelineIt = templatePipelines.find(targetKey);
        if(pipelineIt == templatePipelines.end()){
            cursor.error(inst->span.line, inst->span.column, "'gpu_instantiate' references unknown template kernel or pipeline");
            return false;
        }
        const ClassDecl* const p = pipelineIt.value();
        collectPipelineStageMethods(*p, stageMethods);
        const MStringView mangledBaseView(mangledEntryBase.data(), mangledEntryBase.size());
        for(const MethodDecl* st : stageMethods){
            const MString resolvedAssetName = ShaderMetadataExtractor::ResolveGpuTemplatePipelineStageAssetName(
                p->shaderCustomName,
                inst->shaderCustomName,
                st->shaderCustomName,
                MStringView(mangledSuffix.data(), mangledSuffix.size()),
                mangledBaseView,
                st->name,
                defaultVirtualName,
                arena
            );
            const MStringView resolvedOpt = inst->hasShaderOpt
                ? inst->shaderOptLevel
                : (st->hasShaderOpt ? st->shaderOptLevel : (p->hasShaderOpt ? p->shaderOptLevel : MStringView("default")));
            MString epName(arena);
            epName.append(mangledEntryBase.data(), mangledEntryBase.size());
            epName.push_back('_');
            epName.append(st->name.data(), st->name.size());
            collectStageDefinesForMethod(*p, *st, stageDefines);
            if(!appendShaderEntry(
                MStringView(resolvedAssetName.data(), resolvedAssetName.size()),
                mangledBaseView,
                st->name,
                MStringView(epName.data(), epName.size()),
                resolvedOpt,
                Span<const ShaderDefineAxis>(stageDefines.data(), stageDefines.size()),
                inst->span.line,
                inst->span.column,
                false
            ))
                return false;
        }
    }

    struct PendingGpuForEntry{
        MStringView ownerClass;
        MStringView callableName;
        u32 line = 1u;
        u32 column = 1u;
        MStringView customName;
        MStringView optLevel;
        MVector<ShaderDefineAxis> defines;
    };
    MVector<PendingGpuForEntry> classGpuFors(arena);
    MVector<PendingGpuForEntry> freeFnGpuFors(arena);

    auto collectGpuForFromStmt = [&](const auto& self, const Stmt* const stmt, const MStringView ownerClass, const MStringView callableName, MVector<PendingGpuForEntry>& dst) -> void{
        if(!stmt)
            return;
        if(stmt->kind == StmtKind::GpuFor){
            PendingGpuForEntry gf{ ownerClass, callableName, stmt->span.line, stmt->span.column, stmt->shaderCustomName, stmt->hasShaderOpt ? stmt->shaderOptLevel : MStringView{}, MVector<ShaderDefineAxis>(arena) };
            gf.defines.reserve(stmt->shaderDefines.size());
            for(const ShaderDefineAxis& ax : stmt->shaderDefines)
                gf.defines.push_back(ax);
            dst.push_back(Move(gf));
            return;
        }
        self(self, stmt->initStmt, ownerClass, callableName, dst);
        for(const Stmt* s : stmt->statements)
            self(self, s, ownerClass, callableName, dst);
        for(const Stmt* s : stmt->elseStatements)
            self(self, s, ownerClass, callableName, dst);
        for(const SwitchCase& sc : stmt->switchCases){
            for(const Stmt* s : sc.statements)
                self(self, s, ownerClass, callableName, dst);
        }
    };
    const auto collectGpuForFromBody = [&](const Span<Stmt* const> body, const MStringView ownerClass, const MStringView callableName, MVector<PendingGpuForEntry>& dst){
        for(const Stmt* s : body)
            collectGpuForFromStmt(collectGpuForFromStmt, s, ownerClass, callableName, dst);
    };

    MVector<const MethodDecl*> visitedOutOfLine(arena);
    const auto hasVisitedOutOfLine = [&](const MethodDecl* const om)noexcept -> b8{
        for(const MethodDecl* prev : visitedOutOfLine){
            if(prev == om)
                return true;
        }
        return false;
    };
    for(const ClassDecl* cls : unit.classes){
        if(!cls || cls->isImported || cls->isExtern)
            continue;
        for(const MethodDecl* m : cls->methods){
            if(!m || m->isImported || m->isExtern)
                continue;
            if(m->hasBody){
                collectGpuForFromBody(Span<Stmt* const>(m->body.data(), m->body.size()), cls->name, m->name, classGpuFors);
            }
            else if(const MethodDecl* om = findOutOfLineBody(*cls, *m)){
                visitedOutOfLine.push_back(om);
                collectGpuForFromBody(Span<Stmt* const>(om->body.data(), om->body.size()), cls->name, m->name, classGpuFors);
            }
        }
    }
    for(const MethodDecl* om : unit.outOfLineMethods){
        if(!om || om->isImported || om->isExtern || !om->hasBody || hasVisitedOutOfLine(om))
            continue;
        collectGpuForFromBody(Span<Stmt* const>(om->body.data(), om->body.size()), om->ownerClassName, om->name, classGpuFors);
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || fn->isImported || fn->isExtern || !fn->hasBody)
            continue;
        collectGpuForFromBody(Span<Stmt* const>(fn->body.data(), fn->body.size()), {}, fn->name, freeFnGpuFors);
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
            if(!appendShaderEntry(
                gf.customName,
                {},
                "compute",
                MStringView(epName.data(), epName.size()),
                gf.optLevel,
                Span<const ShaderDefineAxis>(gf.defines.data(), gf.defines.size()),
                gf.line,
                gf.column
            ))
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
    if(directive == "include_next" || directive == "import" || directive == "include_generated"){
        const MStringView rest = TrimView(line.substr(cursor));
        outDirective.kind = SourceDirectiveKind::Unsupported;
        outDirective.name.assign(rest.data(), rest.size());
        outDirective.rawLine.assign(trimmedLine.data(), trimmedLine.size());
        outDirective.isSlangHeader = false;
        return true;
    }
    if(directive != "include")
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


void ShaderMetadataExtractor::AppendCapitalizedStageName(MString& out, const MStringView stageName){
    if(stageName.empty())
        return;
    MChar first = stageName[0];
    if(first >= 'a' && first <= 'z')
        first = static_cast<MChar>(first - 'a' + 'A');
    out.push_back(first);
    if(stageName.size() > 1u)
        out.append(stageName.data() + 1u, stageName.size() - 1u);
}

b8 ShaderMetadataExtractor::IsValidStageName(const MStringView slangStage)noexcept{
    return __hidden_adhd_shader_metadata::LookupStageMapping(slangStage) != nullptr;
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

b8 ShaderMetadataExtractor::TryParseStageBehaviorAttribute(
    const ParsedAttribute& attr,
    ShaderStageBehaviorAttrs& attrs,
    MStringView& outErrorMsg,
    b8& outMatched
)noexcept{
    outMatched = false;
    auto assignUnique = [&](MStringView& dst, const b8 valid, const MStringView err)noexcept -> b8{
        outMatched = true;
        if(!dst.empty()){
            outErrorMsg = "duplicate shader stage behavior attribute";
            return false;
        }
        if(!valid){
            outErrorMsg = err;
            return false;
        }
        dst = attr.arguments[0].text;
        return true;
    };

    const b8 singlePositional = (attr.arguments.size() == 1u && !AttributeParser::HasNamedArguments(attr));
    const b8 singleString = singlePositional && attr.arguments[0].kind == TokenType::StringLiteral;
    const b8 singleIntOrIdent = singlePositional && (attr.arguments[0].kind == TokenType::IntegerLiteral || attr.arguments[0].kind == TokenType::Identifier);
    const b8 singleFloatOrIntOrIdent = singleIntOrIdent || (singlePositional && attr.arguments[0].kind == TokenType::FloatLiteral);

    if(attr.name == KeywordSemantics::s_OutputTopology){
        const b8 validTopo = singleString && (
            attr.arguments[0].text == "triangle"
            || attr.arguments[0].text == "line"
            || attr.arguments[0].text == "point"
            || attr.arguments[0].text == "triangle_cw"
            || attr.arguments[0].text == "triangle_ccw"
        );
        return assignUnique(attrs.outputTopology, validTopo, "'[outputtopology(\"...\")]' expects \"triangle\", \"line\", \"point\", \"triangle_cw\", or \"triangle_ccw\"");
    }
    if(attr.name == KeywordSemantics::s_Partitioning){
        const b8 validPart = singleString && (
            attr.arguments[0].text == "integer"
            || attr.arguments[0].text == "fractional_even"
            || attr.arguments[0].text == "fractional_odd"
            || attr.arguments[0].text == "pow2"
        );
        return assignUnique(attrs.tessPartitioning, validPart, "'[partitioning(\"...\")]' expects \"integer\", \"fractional_even\", \"fractional_odd\", or \"pow2\"");
    }
    if(attr.name == KeywordSemantics::s_OutputControlPoints)
        return assignUnique(attrs.outputControlPointsText, singleIntOrIdent, "'[outputcontrolpoints(N)]' expects one integer literal or identifier");
    if(attr.name == KeywordSemantics::s_PatchConstantFunc)
        return assignUnique(attrs.patchConstantFunc, singleString && !attr.arguments[0].text.empty(), "'[patchconstantfunc(\"...\")]' expects one non-empty string literal");
    if(attr.name == KeywordSemantics::s_MaxTessFactor)
        return assignUnique(attrs.maxTessFactorText, singleFloatOrIntOrIdent, "'[maxtessfactor(F)]' expects one positive float/integer literal or identifier");
    if(attr.name == KeywordSemantics::s_MaxVertexCount)
        return assignUnique(attrs.maxVertexCountText, singleIntOrIdent, "'[maxvertexcount(N)]' expects one integer literal or identifier");
    if(attr.name == KeywordSemantics::s_Instance)
        return assignUnique(attrs.geometryInstanceCountText, singleIntOrIdent, "'[instance(N)]' expects one integer literal or identifier");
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
        if(attr.arguments.size() != 1u || AttributeParser::HasNamedArguments(attr) || attr.arguments[0].kind != TokenType::StringLiteral || !__hidden_adhd_shader_metadata::IsValidOptimizationLevel(attr.arguments[0].text)){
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
            if(!arg.name.empty() || arg.kind != TokenType::StringLiteral){
                outErrorMsg.assign("'[shader_define(...)]' arguments must all be string literals");
                return false;
            }
        }
        const MStringView defName = attr.arguments[0].text;
        if(__hidden_adhd_shader_metadata::IsReservedShaderDefineName(defName, reservedDefines)){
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
            if(!__hidden_adhd_shader_metadata::IsValidShaderDefineValue(valText)){
                outErrorMsg.assign("'[shader_define]' values must be trimmed non-empty strings without ';', '|', or newlines");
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
        if(attr.arguments.size() != 1u || AttributeParser::HasNamedArguments(attr) || attr.arguments[0].kind != TokenType::StringLiteral || attr.arguments[0].text.empty()){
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
        outErrors,
        options.includeResolver,
        false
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
        shadowErrors,
        options.includeResolver,
        false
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
                if(!dir.name.empty() && HasSlangExternExtension(MStringView(dir.name.data(), dir.name.size()))){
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

b8 ShaderMetadataExtractor::ScanInterfaceDispatchUsages(
    const MStringView sourceText,
    MetaArena& arena,
    MVector<MString>& outInterfaceNames
){
    outInterfaceNames.clear();
    if(sourceText.find("GpuDispatchInterface") == MStringView::npos)
        return true;

    MStringView effectiveSource = sourceText;
    if(HasUtf8Bom(effectiveSource))
        effectiveSource.remove_prefix(TextDetail::s_Utf8BomByteCount);

    Alloc::ScratchArena scratchArena(MetascriptArenaScope::s_ParserScratch);
    MVector<ParseError> ppErrors(arena);
    Preprocessor preprocessor(arena, scratchArena, ppErrors, nullptr, false);
    preprocessor.setMetadataScanMode(true);
    MString cleanSource(arena);
    if(!preprocessor.process(effectiveSource, cleanSource))
        return true;

    const MStringView cleanView(cleanSource.data(), cleanSource.size());
    if(cleanView.find("GpuDispatchInterface") == MStringView::npos)
        return true;

    HashMap<MStringView, u8, MetaArena, MStringViewHash> seen(arena);
    const auto extractLeafName = [](const MStringView rawName)noexcept -> MStringView{
        const usize sep = rawName.rfind("::");
        return (sep != MStringView::npos) ? rawName.substr(sep + 2u) : rawName;
    };
    const auto recordInterfaceName = [&](const MStringView rawName){
        const MStringView leaf = extractLeafName(rawName);
        if(!leaf.empty() && seen.emplace(leaf, 1u).second)
            outInterfaceNames.emplace_back(leaf.data(), leaf.size(), arena);
    };

    MVector<ParseError> parseErrors(arena);
    TranslationUnit unit(arena);
    ParserCursor parseCursor(cleanView, arena, scratchArena, parseErrors, &preprocessor);
    DeclParser parser(parseCursor, cleanView, &preprocessor);
    if(parser.parseTranslationUnit(unit)){
        MVector<MStringView> activeTemplateParams(arena);
        const auto isShadowedByTemplateParam = [&](const MStringView name)noexcept -> b8{
            for(const MStringView tp : activeTemplateParams){
                if(tp == name)
                    return true;
            }
            return false;
        };
        const auto pushTemplateParams = [&](const Span<const TemplateParamDecl> params){
            for(const TemplateParamDecl& tp : params){
                if(!tp.name.empty())
                    activeTemplateParams.push_back(tp.name);
            }
        };

        auto walkExpr = [&](const auto& selfExpr, const auto& selfStmt, const Expr* const e, const u32 depth) -> void{
            if(!e || depth > 64u)
                return;
            if(e->kind == ExprKind::Call
                && e->lhs
                && e->lhs->kind == ExprKind::Identifier
                && e->lhs->text == "GpuDispatchInterface"
                && e->callTemplateArgs.size() == 1u
                && e->callTemplateArgs[0].type != nullptr
                && !e->callTemplateArgs[0].type->name.empty())
            {
                const MStringView rawTypeName = e->callTemplateArgs[0].type->name;
                const b8 isQualified = (rawTypeName.find("::") != MStringView::npos);
                if(isQualified || !isShadowedByTemplateParam(rawTypeName))
                    recordInterfaceName(rawTypeName);
            }
            selfExpr(selfExpr, selfStmt, e->lhs, depth + 1u);
            selfExpr(selfExpr, selfStmt, e->rhs, depth + 1u);
            for(const Expr* arg : e->arguments)
                selfExpr(selfExpr, selfStmt, arg, depth + 1u);
            for(const TypeArg& ta : e->callTemplateArgs)
                selfExpr(selfExpr, selfStmt, ta.constantExpr, depth + 1u);
            for(const TypeArg& ta : e->deducedTemplateArgs)
                selfExpr(selfExpr, selfStmt, ta.constantExpr, depth + 1u);
            for(const Stmt* ls : e->lambdaBody)
                selfStmt(selfExpr, selfStmt, ls, depth + 1u);
        };
        auto walkStmt = [&](const auto& selfExpr, const auto& selfStmt, const Stmt* const s, const u32 depth) -> void{
            if(!s || depth > 64u)
                return;
            selfStmt(selfExpr, selfStmt, s->initStmt, depth + 1u);
            selfExpr(selfExpr, selfStmt, s->expr, depth + 1u);
            selfExpr(selfExpr, selfStmt, s->condition, depth + 1u);
            selfExpr(selfExpr, selfStmt, s->stepExpr, depth + 1u);
            for(const Expr* arg : s->arguments)
                selfExpr(selfExpr, selfStmt, arg, depth + 1u);
            for(const Stmt* cs : s->statements)
                selfStmt(selfExpr, selfStmt, cs, depth + 1u);
            for(const Stmt* es : s->elseStatements)
                selfStmt(selfExpr, selfStmt, es, depth + 1u);
            for(const SwitchCase& sc : s->switchCases){
                selfExpr(selfExpr, selfStmt, sc.matchExpr, depth + 1u);
                for(const Stmt* cs : sc.statements)
                    selfStmt(selfExpr, selfStmt, cs, depth + 1u);
            }
            for(const Stmt* gs : s->gpuForInitStmts)
                selfStmt(selfExpr, selfStmt, gs, depth + 1u);
            for(const Expr* e : s->gpuForConditions)
                selfExpr(selfExpr, selfStmt, e, depth + 1u);
            for(const Expr* e : s->gpuForStepExprs)
                selfExpr(selfExpr, selfStmt, e, depth + 1u);
            for(const Expr* e : s->gpuForCounts)
                selfExpr(selfExpr, selfStmt, e, depth + 1u);
            for(const Expr* e : s->gpuForStarts)
                selfExpr(selfExpr, selfStmt, e, depth + 1u);
            for(const Expr* e : s->gpuForSteps)
                selfExpr(selfExpr, selfStmt, e, depth + 1u);
            selfExpr(selfExpr, selfStmt, s->gpuCommandExpr, depth + 1u);
            selfExpr(selfExpr, selfStmt, s->gpuCpuThresholdExpr, depth + 1u);
            selfExpr(selfExpr, selfStmt, s->gpuShaderVariantExpr, depth + 1u);
        };
        const auto walkMethod = [&](const MethodDecl* const m) -> void{
            if(!m)
                return;
            const usize saved = activeTemplateParams.size();
            pushTemplateParams(Span<const TemplateParamDecl>(m->ownerTemplateParamDecls.data(), m->ownerTemplateParamDecls.size()));
            pushTemplateParams(Span<const TemplateParamDecl>(m->templateParams.data(), m->templateParams.size()));
            for(const Stmt* s : m->body)
                walkStmt(walkExpr, walkStmt, s, 0u);
            activeTemplateParams.resize(saved);
        };

        for(const EnumDecl* en : unit.enums){
            if(!en)
                continue;
            for(const EnumEntry& ee : en->entries)
                walkExpr(walkExpr, walkStmt, ee.valueExpr, 0u);
        }
        for(const ClassDecl* cls : unit.classes){
            if(!cls)
                continue;
            const usize saved = activeTemplateParams.size();
            pushTemplateParams(Span<const TemplateParamDecl>(cls->templateParams.data(), cls->templateParams.size()));
            for(const FieldDecl* f : cls->fields){
                if(!f)
                    continue;
                walkExpr(walkExpr, walkStmt, f->defaultExpr, 0u);
                for(const Expr* arg : f->ctorArgs)
                    walkExpr(walkExpr, walkStmt, arg, 0u);
            }
            for(const MethodDecl* m : cls->methods)
                walkMethod(m);
            activeTemplateParams.resize(saved);
        }
        for(const Stmt* gc : unit.globalConstants)
            walkStmt(walkExpr, walkStmt, gc, 0u);
        for(const MethodDecl* fn : unit.freeFunctions)
            walkMethod(fn);
        for(const MethodDecl* om : unit.outOfLineMethods)
            walkMethod(om);
        return true;
    }

    Lexer lexer(cleanView);
    Token tok = lexer.next();
    while(tok.type != TokenType::EndOfFile){
        if(tok.type == TokenType::Identifier && tok.text == "GpuDispatchInterface"){
            const Token ltTok = lexer.next();
            if(ltTok.type == TokenType::Less){
                Token cur = lexer.next();
                MStringView lastIdent;
                b8 validChain = (cur.type == TokenType::Identifier && !cur.text.empty());
                if(validChain){
                    lastIdent = cur.text;
                    cur = lexer.next();
                    while(cur.type == TokenType::ColonColon){
                        cur = lexer.next();
                        if(cur.type != TokenType::Identifier || cur.text.empty()){
                            validChain = false;
                            break;
                        }
                        lastIdent = cur.text;
                        cur = lexer.next();
                    }
                }
                if(validChain && cur.type == TokenType::Greater){
                    recordInterfaceName(lastIdent);
                    tok = lexer.next();
                    continue;
                }
                tok = cur;
                continue;
            }
            tok = ltTok;
            continue;
        }
        tok = lexer.next();
    }
    return true;
}

b8 ShaderMetadataExtractor::ExtractInterfaceImplementers(
    const MStringView sourceText,
    const MStringView targetInterfaceName,
    MetaArena& arena,
    MVector<MString>& outClassNames,
    MVector<ParseError>& outErrors
){
    outClassNames.clear();
    if(targetInterfaceName.empty())
        return true;

    MStringView effectiveSource = sourceText;
    if(HasUtf8Bom(effectiveSource))
        effectiveSource.remove_prefix(TextDetail::s_Utf8BomByteCount);

    Alloc::ScratchArena scratchArena(MetascriptArenaScope::s_ParserScratch);
    Preprocessor preprocessor(arena, scratchArena, outErrors, nullptr, false);
    preprocessor.setMetadataScanMode(true);
    MString cleanSource(arena);
    if(!preprocessor.process(effectiveSource, cleanSource))
        return false;

    const MStringView cleanView(cleanSource.data(), cleanSource.size());
    TranslationUnit unit(arena);
    ParserCursor cursor(cleanView, arena, scratchArena, outErrors, &preprocessor);
    DeclParser parser(cursor, cleanView, &preprocessor);
    if(!parser.parseTranslationUnit(unit))
        return false;

    for(const ClassDecl* cls : unit.classes){
        if(!cls || cls->isExtern || cls->isImported || !cls->templateParams.empty())
            continue;
        for(const TypeRef* base : cls->implementedInterfaces){
            if(!base || base->name.empty())
                continue;
            const usize sep = base->name.rfind("::");
            const MStringView leaf = (sep != MStringView::npos) ? base->name.substr(sep + 2u) : base->name;
            if(leaf == targetInterfaceName){
                outClassNames.emplace_back(cls->name.data(), cls->name.size(), arena);
                break;
            }
        }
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

b8 ShaderMetadataExtractor::TryFormatCanonicalGpuTemplateArgs(
    const Span<const TypeArg> args,
    [[maybe_unused]] MetaArena& arena,
    MString& outCanonicalSig,
    MStringView& outErrorMsg
){
    outCanonicalSig.clear();
    if(args.empty()){
        outErrorMsg = "'gpu_instantiate' requires at least one template argument";
        return false;
    }
    for(usize i = 0u; i < args.size(); ++i){
        if(i > 0u)
            outCanonicalSig.push_back(',');
        const TypeArg& ta = args[i];
        if(ta.type){
            if(!__hidden_adhd_shader_metadata::TryFormatCanonicalGpuTypeRef(*ta.type, outCanonicalSig, outErrorMsg))
                return false;
        }
        else if(ta.constantExpr){
            if(!__hidden_adhd_shader_metadata::TryFormatCanonicalGpuConstantExpr(*ta.constantExpr, outCanonicalSig, outErrorMsg))
                return false;
        }
        else{
            outErrorMsg = "'gpu_instantiate' received empty template argument";
            return false;
        }
    }
    return true;
}

MString ShaderMetadataExtractor::FormatGpuTemplateMangledSuffix(
    const MStringView canonicalArgSig,
    MetaArena& arena
){
    u32 hash = 2166136261u;
    for(const MChar ch : canonicalArgSig){
        hash ^= static_cast<u32>(static_cast<u8>(ch));
        hash *= 16777619u;
    }

    MString stem(arena);
    b8 lastUnderscore = false;
    for(const MChar ch : canonicalArgSig){
        if(IsAsciiAlpha(ch) || IsAsciiDigit(ch)){
            stem.push_back(ch);
            lastUnderscore = false;
        }
        else if(!stem.empty() && !lastUnderscore){
            stem.push_back('_');
            lastUnderscore = true;
        }
        if(stem.size() >= 48u)
            break;
    }
    while(!stem.empty() && stem.back() == '_')
        stem.pop_back();
    if(stem.empty())
        stem.assign("spec");

    static constexpr MChar s_HexDigits[] = "0123456789abcdef";
    stem.append("__");
    for(i32 shift = 28; shift >= 0; shift -= 4)
        stem.push_back(s_HexDigits[(hash >> static_cast<u32>(shift)) & 0xFu]);
    return stem;
}

MString ShaderMetadataExtractor::FormatGpuTemplateEntryBase(
    const MStringView targetName,
    const MStringView mangledSuffix,
    MetaArena& arena
){
    MString out(arena);
    out.append(targetName.data(), targetName.size());
    out.append("__");
    out.append(mangledSuffix.data(), mangledSuffix.size());
    return out;
}

MString ShaderMetadataExtractor::ResolveGpuTemplateKernelAssetName(
    const MStringView templateCustomName,
    const MStringView instCustomName,
    const MStringView mangledSuffix,
    const MStringView mangledEntryBase,
    const MStringView sourceRelPath,
    MetaArena& arena
){
    if(!instCustomName.empty())
        return MString(instCustomName.data(), instCustomName.size(), arena);
    if(!templateCustomName.empty()){
        MString out(arena);
        out.append(templateCustomName.data(), templateCustomName.size());
        out.append("__");
        out.append(mangledSuffix.data(), mangledSuffix.size());
        return out;
    }
    return ComputeDefaultVirtualShaderName(sourceRelPath, mangledEntryBase, arena);
}

MString ShaderMetadataExtractor::ResolveGpuTemplatePipelineStageAssetName(
    const MStringView templateCustomName,
    const MStringView instCustomName,
    const MStringView stageCustomName,
    const MStringView mangledSuffix,
    const MStringView mangledEntryBase,
    const MStringView stageName,
    const MStringView sourceRelPath,
    MetaArena& arena
){
    MString out(arena);
    if(!instCustomName.empty()){
        out.append(instCustomName.data(), instCustomName.size());
        out.push_back('/');
        out.append(stageName.data(), stageName.size());
        return out;
    }
    if(!stageCustomName.empty()){
        out.append(stageCustomName.data(), stageCustomName.size());
        out.append("__");
        out.append(mangledSuffix.data(), mangledSuffix.size());
        return out;
    }
    if(!templateCustomName.empty()){
        out.append(templateCustomName.data(), templateCustomName.size());
        out.append("__");
        out.append(mangledSuffix.data(), mangledSuffix.size());
        out.push_back('/');
        out.append(stageName.data(), stageName.size());
        return out;
    }
    MString epName(arena);
    epName.append(mangledEntryBase.data(), mangledEntryBase.size());
    epName.push_back('_');
    epName.append(stageName.data(), stageName.size());
    return ComputeDefaultVirtualShaderName(sourceRelPath, MStringView(epName.data(), epName.size()), arena);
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

void ShaderMetadataExtractor::CollectPipelineUnionDefines(
    const ClassDecl& pipeline,
    MVector<ShaderDefineAxis>& outDefines
){
    outDefines.clear();
    __hidden_adhd_shader_metadata::MergeShaderDefineAxes(outDefines, Span<const ShaderDefineAxis>(pipeline.shaderDefines.data(), pipeline.shaderDefines.size()));
    for(const MethodDecl* method : pipeline.methods){
        if(!method || method->access != AccessSpecifier::Public || method->isConstructor || method->isDestructor || method->isOperator || !method->hasBody)
            continue;
        __hidden_adhd_shader_metadata::MergeShaderDefineAxes(outDefines, Span<const ShaderDefineAxis>(method->shaderDefines.data(), method->shaderDefines.size()));
    }
}

void ShaderMetadataExtractor::CollectPipelineStageDefines(
    const ClassDecl& pipeline,
    const MStringView stageName,
    MVector<ShaderDefineAxis>& outDefines
){
    outDefines.clear();
    __hidden_adhd_shader_metadata::MergeShaderDefineAxes(outDefines, Span<const ShaderDefineAxis>(pipeline.shaderDefines.data(), pipeline.shaderDefines.size()));
    for(const MethodDecl* method : pipeline.methods){
        if(!method || method->access != AccessSpecifier::Public || method->isConstructor || method->isDestructor || method->isOperator || !method->hasBody)
            continue;
        if(method->name != stageName)
            continue;
        __hidden_adhd_shader_metadata::MergeShaderDefineAxes(outDefines, Span<const ShaderDefineAxis>(method->shaderDefines.data(), method->shaderDefines.size()));
        break;
    }
}

void ShaderMetadataExtractor::CollectPreparedVariantAxes(
    const Span<const ShaderDefineAxis> defines,
    MetaArena& arena,
    MVector<PreparedVariantAxisInfo>& outAxes,
    b8* const outOverflow
){
    outAxes.clear();
    if(outOverflow)
        *outOverflow = false;
    if(defines.empty())
        return;
    __hidden_adhd_shader_metadata::PreparedVariantAxes prep(arena);
    __hidden_adhd_shader_metadata::PrepareVariantAxes(defines, arena, prep);
    if(outOverflow)
        *outOverflow = prep.overflow;
    outAxes.reserve(prep.sortedAxes.size());
    for(usize ai = 0u; ai < prep.sortedAxes.size(); ++ai){
        PreparedVariantAxisInfo info(arena);
        info.enumName = Move(prep.enumNames[ai]);
        info.defineName = prep.sortedAxes[ai]->name;
        info.memberNames = Move(prep.memberNamesByAxis[ai]);
        info.values.reserve(prep.sortedAxes[ai]->values.size());
        for(const MStringView v : prep.sortedAxes[ai]->values)
            info.values.push_back(v);
        outAxes.push_back(Move(info));
    }
}

void ShaderMetadataExtractor::EmitPipelineVariantEnumsAndSelectorsCpp(
    MString& out,
    const ClassDecl& pipeline,
    MetaArena& arena,
    MVector<MString>* const outEnumNames,
    b8* const outOverflow
){
    if(outEnumNames)
        outEnumNames->clear();
    if(outOverflow)
        *outOverflow = false;

    MVector<ShaderDefineAxis> unionDefines(arena);
    CollectPipelineUnionDefines(pipeline, unionDefines);

    __hidden_adhd_shader_metadata::PreparedVariantAxes unionPrep(arena);
    if(!unionDefines.empty())
        __hidden_adhd_shader_metadata::PrepareVariantAxes(Span<const ShaderDefineAxis>(unionDefines.data(), unionDefines.size()), arena, unionPrep);

    if(outOverflow)
        *outOverflow = unionPrep.overflow;
    if(outEnumNames){
        outEnumNames->reserve(unionPrep.enumNames.size());
        for(const MString& n : unionPrep.enumNames)
            outEnumNames->emplace_back(n.data(), n.size(), arena);
    }

    MVector<const MethodDecl*> stageMethods(arena);
    for(const MethodDecl* method : pipeline.methods){
        if(!method || method->access != AccessSpecifier::Public || method->isConstructor || method->isDestructor || method->isOperator || !method->hasBody)
            continue;
        stageMethods.push_back(method);
    }

    struct StageVariantSet{
        MStringView stageName;
        MVector<ShaderDefineAxis> defines;
        __hidden_adhd_shader_metadata::PreparedVariantAxes prep;

        explicit StageVariantSet(MetaArena& a)noexcept
            : defines(a)
            , prep(a)
        {}
    };
    MVector<StageVariantSet> stageSets(arena);
    stageSets.reserve(stageMethods.size());
    for(const MethodDecl* m : stageMethods){
        StageVariantSet s(arena);
        s.stageName = m->name;
        CollectPipelineStageDefines(pipeline, m->name, s.defines);
        if(!s.defines.empty())
            __hidden_adhd_shader_metadata::PrepareVariantAxes(Span<const ShaderDefineAxis>(s.defines.data(), s.defines.size()), arena, s.prep);
        stageSets.push_back(Move(s));
    }

    b8 allMatchUnion = !stageSets.empty();
    for(const StageVariantSet& ss : stageSets){
        if(ss.prep.sortedAxes.size() != unionPrep.sortedAxes.size()){
            allMatchUnion = false;
            break;
        }
        for(usize ai = 0u; ai < unionPrep.sortedAxes.size(); ++ai){
            const ShaderDefineAxis& uAx = *unionPrep.sortedAxes[ai];
            const ShaderDefineAxis& sAx = *ss.prep.sortedAxes[ai];
            if(uAx.name != sAx.name || uAx.values.size() != sAx.values.size()){
                allMatchUnion = false;
                break;
            }
            for(usize vi = 0u; vi < uAx.values.size(); ++vi){
                if(uAx.values[vi] != sAx.values[vi]){
                    allMatchUnion = false;
                    break;
                }
            }
            if(!allMatchUnion)
                break;
        }
        if(!allMatchUnion)
            break;
    }

    if(!unionPrep.sortedAxes.empty()){
        if(allMatchUnion){
            __hidden_adhd_shader_metadata::EmitPreparedVariantDeclsAndSelectorCpp(out, unionPrep, arena);
        }
        else{
            for(usize ai = 0u; ai < unionPrep.sortedAxes.size(); ++ai){
                const ShaderDefineAxis& axis = *unionPrep.sortedAxes[ai];
                out.append("    enum class ").append(unionPrep.enumNames[ai]).append(" : ::u32{\r\n");
                for(usize vi = 0u; vi < axis.values.size(); ++vi){
                    out.append("        ").append(unionPrep.memberNamesByAxis[ai][vi]);
                    if(vi + 1u < axis.values.size())
                        out.push_back(',');
                    out.append("\r\n");
                }
                out.append("    };\r\n");
            }

            if(!unionPrep.overflow){
                auto findStageSet = [&](const MStringView name) -> const StageVariantSet*{
                    for(const StageVariantSet& ss : stageSets){
                        if(ss.stageName == name)
                            return &ss;
                    }
                    return nullptr;
                };
                auto formatStageSigForCombo = [&](const StageVariantSet& ss, const usize comboIdx) -> MString{
                    if(ss.prep.sortedAxes.empty())
                        return MString("default", arena);
                    MString sig(arena);
                    for(usize sai = 0u; sai < ss.prep.sortedAxes.size(); ++sai){
                        const ShaderDefineAxis* sax = ss.prep.sortedAxes[sai];
                        MStringView val;
                        for(usize uai = 0u; uai < unionPrep.sortedAxes.size(); ++uai){
                            if(unionPrep.sortedAxes[uai]->name == sax->name){
                                const usize uStrides = (unionPrep.sortedAxes.size() > 1u) ? unionPrep.strides[uai] : 1u;
                                const usize valIdx = (comboIdx / uStrides) % unionPrep.sortedAxes[uai]->values.size();
                                val = unionPrep.sortedAxes[uai]->values[valIdx];
                                break;
                            }
                        }
                        if(sai > 0u)
                            sig.push_back(';');
                        sig.append(sax->name.data(), sax->name.size());
                        sig.push_back('=');
                        sig.append(val.data(), val.size());
                    }
                    return sig;
                };

                out.append("\r\n    [[nodiscard]] static constexpr ::StringView VariantName(");
                for(usize ai = 0u; ai < unionPrep.sortedAxes.size(); ++ai){
                    if(ai > 0u)
                        out.append(", ");
                    out.append("const ").append(unionPrep.enumNames[ai]).push_back(' ');
                    out.append(unionPrep.paramNames[ai].data(), unionPrep.paramNames[ai].size());
                }
                out.append(")noexcept{\r\n");

                if(unionPrep.sortedAxes.size() == 1u)
                    out.append("        const ::u32 idx = static_cast<::u32>(").append(unionPrep.paramNames[0]).append(");\r\n");
                else{
                    out.append("        const ::u32 idx = ");
                    for(usize ai = 0u; ai < unionPrep.sortedAxes.size(); ++ai){
                        if(ai > 0u)
                            out.append(" + ");
                        if(unionPrep.strides[ai] > 1u){
                            out.append("(static_cast<::u32>(").append(unionPrep.paramNames[ai]).append(") * ");
                            AppendUnsignedDecimal(out, static_cast<u32>(unionPrep.strides[ai]));
                            out.append("u)");
                        }
                        else{
                            out.append("static_cast<::u32>(").append(unionPrep.paramNames[ai]).push_back(')');
                        }
                    }
                    out.append(";\r\n");
                }

                const StageVariantSet* const meshSet = findStageSet("mesh");
                const StageVariantSet* const ampSet = findStageSet("amplification");
                const StageVariantSet* const vsSet = findStageSet("vertex");
                const StageVariantSet* const hsSet = findStageSet("hull");
                const StageVariantSet* const dsSet = findStageSet("domain");
                const StageVariantSet* const gsSet = findStageSet("geometry");
                const StageVariantSet* const fsSet = findStageSet("fragment");
                const StageVariantSet* const rgenSet = findStageSet("raygeneration");
                const StageVariantSet* const missSet = findStageSet("miss");
                const StageVariantSet* const chitSet = findStageSet("closesthit");
                const StageVariantSet* const ahitSet = findStageSet("anyhit");
                const StageVariantSet* const isectSet = findStageSet("intersection");
                const StageVariantSet* const callSet = findStageSet("callable");

                out.append("        switch(idx){\r\n");
                for(usize comboIdx = 0u; comboIdx < unionPrep.totalCombos; ++comboIdx){
                    MString composite(arena);
                    if(meshSet){
                        const MString meshSig = formatStageSigForCombo(*meshSet, comboIdx);
                        const MString ampSig = ampSet ? formatStageSigForCombo(*ampSet, comboIdx) : MString(meshSig.data(), meshSig.size(), arena);
                        const MString fragSig = fsSet ? formatStageSigForCombo(*fsSet, comboIdx) : MString(meshSig.data(), meshSig.size(), arena);
                        if(ampSig == meshSig){
                            if(meshSig == fragSig)
                                composite = MString(meshSig.data(), meshSig.size(), arena);
                            else{
                                composite.assign(meshSig.data(), meshSig.size());
                                composite.push_back('|');
                                composite.append(fragSig.data(), fragSig.size());
                            }
                        }
                        else{
                            composite.assign(ampSig.data(), ampSig.size());
                            composite.push_back('|');
                            composite.append(meshSig.data(), meshSig.size());
                            composite.push_back('|');
                            composite.append(fragSig.data(), fragSig.size());
                        }
                    }
                    else if(vsSet){
                        const MString vsSig = formatStageSigForCombo(*vsSet, comboIdx);
                        const MString hsSig = hsSet ? formatStageSigForCombo(*hsSet, comboIdx) : MString(vsSig.data(), vsSig.size(), arena);
                        const MString dsSig = dsSet ? formatStageSigForCombo(*dsSet, comboIdx) : MString(vsSig.data(), vsSig.size(), arena);
                        const MString gsSig = gsSet ? formatStageSigForCombo(*gsSet, comboIdx) : MString(vsSig.data(), vsSig.size(), arena);
                        const MString fragSig = fsSet ? formatStageSigForCombo(*fsSet, comboIdx) : MString(vsSig.data(), vsSig.size(), arena);
                        if(vsSig == hsSig && vsSig == dsSig && vsSig == gsSig){
                            if(vsSig == fragSig)
                                composite = MString(vsSig.data(), vsSig.size(), arena);
                            else{
                                composite.assign(vsSig.data(), vsSig.size());
                                composite.push_back('|');
                                composite.append(fragSig.data(), fragSig.size());
                            }
                        }
                        else{
                            composite.assign(vsSig.data(), vsSig.size());
                            composite.push_back('|');
                            composite.append(hsSig.data(), hsSig.size());
                            composite.push_back('|');
                            composite.append(dsSig.data(), dsSig.size());
                            composite.push_back('|');
                            composite.append(gsSig.data(), gsSig.size());
                            composite.push_back('|');
                            composite.append(fragSig.data(), fragSig.size());
                        }
                    }
                    else if(rgenSet || missSet || chitSet || ahitSet || isectSet || callSet){
                        const StageVariantSet* const rtStageSets[6u] = { rgenSet, missSet, chitSet, ahitSet, isectSet, callSet };
                        const StageVariantSet* baseRtSet = nullptr;
                        for(const StageVariantSet* const st : rtStageSets){
                            if(st){
                                baseRtSet = st;
                                break;
                            }
                        }
                        const MString baseSig = formatStageSigForCombo(*baseRtSet, comboIdx);
                        MString rtSigs[6u] = {
                            MString(arena), MString(arena), MString(arena),
                            MString(arena), MString(arena), MString(arena)
                        };
                        b8 allEqual = true;
                        for(usize si = 0u; si < 6u; ++si){
                            rtSigs[si] = rtStageSets[si]
                                ? formatStageSigForCombo(*rtStageSets[si], comboIdx)
                                : MString(baseSig.data(), baseSig.size(), arena);
                            if(si > 0u && rtSigs[si] != rtSigs[0])
                                allEqual = false;
                        }
                        if(allEqual){
                            composite = MString(rtSigs[0].data(), rtSigs[0].size(), arena);
                        }
                        else{
                            for(usize si = 0u; si < 6u; ++si){
                                if(si > 0u)
                                    composite.push_back('|');
                                composite.append(rtSigs[si].data(), rtSigs[si].size());
                            }
                        }
                    }
                    else if(!stageSets.empty()){
                        composite = formatStageSigForCombo(stageSets[0], comboIdx);
                    }
                    out.append("        case ");
                    AppendUnsignedDecimal(out, static_cast<u32>(comboIdx));
                    out.append("u: return ::StringView(");
                    __hidden_adhd_shader_metadata::AppendQuotedStringLiteral(out, MStringView(composite.data(), composite.size()));
                    out.append(");\r\n");
                }
                out.append("        default: return ::StringView();\r\n        }\r\n    }\r\n\r\n");
            }
        }
    }

    for(const StageVariantSet& ss : stageSets){
        MString stageSelector(arena);
        AppendCapitalizedStageName(stageSelector, ss.stageName);
        stageSelector.append("VariantName");
        MVector<MString> unionEnumTypes(arena);
        unionEnumTypes.reserve(ss.prep.sortedAxes.size());
        for(const ShaderDefineAxis* sax : ss.prep.sortedAxes){
            MString mapped(arena);
            for(usize uai = 0u; uai < unionPrep.sortedAxes.size(); ++uai){
                if(unionPrep.sortedAxes[uai]->name == sax->name){
                    mapped.assign(unionPrep.enumNames[uai].data(), unionPrep.enumNames[uai].size());
                    break;
                }
            }
            unionEnumTypes.push_back(Move(mapped));
        }
        __hidden_adhd_shader_metadata::EmitEnumDeclsAndSelectorFromPrepared(
            out,
            ss.prep,
            Span<const MString>(unionEnumTypes.data(), unionEnumTypes.size()),
            MStringView(stageSelector.data(), stageSelector.size()),
            false,
            arena
        );
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


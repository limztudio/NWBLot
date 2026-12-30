// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "decl_parser.h"

#include <core/metascript/adhd/shader_metadata.h>
#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/keyword_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>
#include <core/metascript/adhd/sema/type_utils.h>

#include <global/algorithm.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 DeclParser::parseTranslationUnit(TranslationUnit& outUnit, const IIncludeResolver* includeResolver){
    ScopedAstNodePool astPoolScope(outUnit.astNodePool);
    m_includeResolver = includeResolver;
    TranslationUnit* const prevUnit = m_activeUnit;
    m_activeUnit = &outUnit;

    b8 ok = true;
    while(!m_cursor.check(TokenType::EndOfFile)){
        if(!parseTopLevelDeclaration(outUnit)){
            ok = false;
            break;
        }
    }

    if(ok && !m_cursor.failed() && includeResolver)
        inferExternBindings(outUnit);
    m_activeUnit = prevUnit;
    return ok && !m_cursor.failed();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_decl_parser_custom_attr{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr Array<MStringView, 98> s_BuiltinAttributeNames = {{
    "cpp_name", "cpp_header", "slang_name", "slang_header",
    "serialize", "extensible", "reflect", "arena",
    "asset", "system", "component", "logic", "subsystem", "subsystem_depends",
    "friend", "align", "gpu_pipeline", "cpu_threshold", "no_param_spill",
    "material_constant", "material_mutable", "material_interface", "material_context", "material_instance", "material_loader",
    "slang_struct", "topology", "raster", "depth_stencil", "blend",
    "rt_formats", "depth_format", "sample_count", "ray_tracing", "ray_hit_group", "use_stage",
    "transient", "readonly", "vertex_format", "vertex_stream", "vertex_instanced",
    "semantic", "globallycoherent", "nointerpolation", "noperspective", "centroid", "sample", "perprimitive",
    "gpu_kernel", "numthreads", "wavesize", "shader", "shader_opt", "shader_define", "shader_name", "shader_variant",
    "outputtopology", "partitioning", "outputcontrolpoints", "patchconstantfunc", "maxtessfactor", "maxvertexcount",
    "instance", "earlydepthstencil", "return_semantic", "ray_stage", "shader_record", "payload", "patchconstant",
    "spec_const", "vk_location", "vk_constant_id", "vk_binding", "push_constant", "groupshared", "row_major",
    "owner_result", "forward", "copy", "borrow",
    "unroll", "force_unroll", "loop", "branch", "flatten",
    "core", "priority", "essential",
    "target", "repeatable",
    "inline", "noinline", "require", "shader_ray_query", "shader_mesh_compute_shadow", "domain",
    "attribute", "registration",
}};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 IsBuiltinAttributeName(const MStringView name)noexcept{
    for(const MStringView entry : s_BuiltinAttributeNames){
        if(entry == name)
            return true;
    }
    return false;
}

[[nodiscard]] b8 TryParseAttributeTargetBit(const MStringView text, AttributeTargetMask::Flag& outBit)noexcept{
    if(text == "class"){
        outBit = AttributeTargetMask::Class;
        return true;
    }
    if(text == "interface"){
        outBit = AttributeTargetMask::Interface;
        return true;
    }
    if(text == "enum"){
        outBit = AttributeTargetMask::Enum;
        return true;
    }
    if(text == "field"){
        outBit = AttributeTargetMask::Field;
        return true;
    }
    if(text == "method"){
        outBit = AttributeTargetMask::Method;
        return true;
    }
    if(text == "function"){
        outBit = AttributeTargetMask::Function;
        return true;
    }
    return false;
}

[[nodiscard]] b8 TryParseAttributeParamKind(const MStringView text, AttributeParamKind::Enum& outKind)noexcept{
    if(text == "StringView" || text == "String"){
        outKind = AttributeParamKind::String;
        return true;
    }
    if(text == "i8" || text == "i16" || text == "i32" || text == "i64" || text == "u8" || text == "u16" || text == "u32" || text == "u64" || text == "usize" || text == "isize"){
        outKind = AttributeParamKind::Integer;
        return true;
    }
    if(text == "f32" || text == "f64"){
        outKind = AttributeParamKind::Float;
        return true;
    }
    if(text == "b8"){
        outKind = AttributeParamKind::Bool;
        return true;
    }
    return false;
}

[[nodiscard]] b8 MatchesAttributeParamKind(const AttributeParamKind::Enum kind, const TokenType::Enum tokKind, const MStringView text)noexcept{
    switch(kind){
    case AttributeParamKind::String:
        return tokKind == TokenType::StringLiteral;
    case AttributeParamKind::Integer:
        return tokKind == TokenType::IntegerLiteral;
    case AttributeParamKind::Float:
        return tokKind == TokenType::IntegerLiteral || tokKind == TokenType::FloatLiteral || tokKind == TokenType::DoubleLiteral;
    case AttributeParamKind::Bool:
        return tokKind == TokenType::Identifier && KeywordSemantics::TryParseBoolLiteral(text);
    }
    return false;
}

[[nodiscard]] b8 AreAttributeDeclsEqual(const AttributeDecl& lhs, const AttributeDecl& rhs)noexcept{
    if(lhs.targetMask != rhs.targetMask || lhs.isRepeatable != rhs.isRepeatable || lhs.params.size() != rhs.params.size())
        return false;
    for(usize i = 0u; i < lhs.params.size(); ++i){
        const AttributeParamDecl& a = lhs.params[i];
        const AttributeParamDecl& b = rhs.params[i];
        if(a.name != b.name || a.kind != b.kind || a.hasDefault != b.hasDefault || a.defaultValue != b.defaultValue || a.defaultKind != b.defaultKind)
            return false;
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 DeclParser::inferSiblingHeader(const MStringView sourceFile, const SourceSpan span, TranslationUnit& unit, MStringView& header){
    if(!m_includeResolver)
        return false;
    MetaArena& arena = m_cursor.arena();
    auto [it, inserted] = m_siblingHeaders.try_emplace(sourceFile, arena);
    SiblingHeader& sibling = it.value();
    if(inserted){
        const MString path = m_includeResolver->resolveSiblingCppHeader(sourceFile, arena, sibling.diskPath);
        if(!path.empty())
            sibling.include = InternAngleBracketHeader(arena, MStringView(path.data(), path.size()));
    }
    if(sibling.include.empty())
        return false;
    if(!header.empty()){
        if(header == sibling.include)
            m_cursor.error(span.line, span.column, "redundant '[cpp_header(...)]' attribute; the sibling C++ header is inferred automatically");
        return false;
    }
    header = sibling.include;
    if(!sibling.diskPath.empty()){
        unit.resolvedIncludedFiles.push_back(Move(sibling.diskPath));
        sibling.diskPath.clear();
    }
    return true;
}

void DeclParser::inferExternBindings(TranslationUnit& unit){
    MetaArena& arena = m_cursor.arena();
    const auto infer = [&](auto& decl){
        if(!decl.isExtern || decl.isSlangExtern || !inferSiblingHeader(decl.importedSourceFile, decl.span, unit, decl.requiredHeader))
            return false;
        if(IsDefaultSiblingCppName(decl.name, decl.cppExportName) && IsAsciiIdentifier(decl.name)){
            m_cursor.error(decl.span.line, decl.span.column, "redundant '[cpp_name(...)]' attribute; the sibling C++ header already implies this global name");
            return false;
        }
        if(decl.cppExportName.empty() && IsAsciiIdentifier(decl.name)){
            MString qualified("::", arena);
            qualified.append(decl.name.data(), decl.name.size());
            decl.cppExportName = InternArenaString(arena, MStringView(qualified.data(), qualified.size()));
        }
        return true;
    };
    for(Stmt* decl : unit.globalConstants)
        infer(*decl);
    for(TypeAliasDecl* decl : unit.typeAliases)
        infer(*decl);
    for(EnumDecl* decl : unit.enums){
        if(infer(*decl))
            decl->isDirectCppEnum = !ContractSemantics::HasWrappedNwbEnumSuffix(decl->cppExportName);
    }
    for(InterfaceDecl* decl : unit.interfaces)
        infer(*decl);
    for(ClassDecl* decl : unit.classes){
        if(infer(*decl)){
            for(MethodDecl* method : decl->methods){
                if(method->requiredHeader.empty())
                    method->requiredHeader = decl->requiredHeader;
            }
        }
    }
    for(MethodDecl* decl : unit.freeFunctions)
        infer(*decl);
}

b8 DeclParser::computeCurrentTokenOffset(usize& outOffset)const noexcept{
    if(!m_preprocessor || m_activeSource.empty() || m_cursor.current().text.empty())
        return false;
    const MChar* base = m_activeSource.data();
    const MChar* tokPtr = m_cursor.current().text.data();
    if(tokPtr < base || tokPtr >= base + m_activeSource.size())
        return false;
    outOffset = static_cast<usize>(tokPtr - base);
    return true;
}

DeclParser::ImportedTokenOrigin DeclParser::currentTokenImportOrigin()const noexcept{
    ImportedTokenOrigin origin;
    usize offset = 0u;
    if(!computeCurrentTokenOffset(offset) || !m_preprocessor->isOffsetInIncludedRange(offset))
        return origin;
    origin.isImported = true;
    origin.cppNamespace = m_preprocessor->resolveIncludedNamespaceAtOffset(offset);
    origin.topInclude = m_preprocessor->topLevelIncludedFileAtOffset(offset);
    origin.sourceFile = m_preprocessor->includedFileAtOffset(offset);
    return origin;
}

const AttributeDecl* DeclParser::findAttributeDecl(const MStringView name)const noexcept{
    if(!m_activeUnit)
        return nullptr;
    for(const AttributeDecl* decl : m_activeUnit->attributeDecls){
        if(decl && decl->name == name)
            return decl;
    }
    return nullptr;
}

b8 DeclParser::validateAttributeDuplicates(const Span<const ParsedAttribute> attributes){
    for(usize i = 0u; i < attributes.size(); ++i){
        const ParsedAttribute& attr = attributes[i];
        if(attr.name == "shader_define" || attr.name == "blend" || attr.name == "ray_hit_group" || attr.name == "use_stage")
            continue;
        const AttributeDecl* customDecl = findAttributeDecl(attr.name);
        if(customDecl && customDecl->isRepeatable)
            continue;
        for(usize j = 0u; j < i; ++j){
            if(attributes[j].name == attr.name){
                m_cursor.error(attr.line, attr.column, "duplicate attribute in '[...]' list");
                return false;
            }
        }
    }
    return true;
}

b8 DeclParser::parseAttributeDecl(TranslationUnit& unit, const Span<const ParsedAttribute> attributes, const b8 isExtern, const ImportedTokenOrigin& origin){
    const SourceSpan span{m_cursor.current().line, m_cursor.current().column, m_cursor.current().fileIndex};
    if(!validateAttributeDuplicates(attributes))
        return false;
    if(isExtern){
        m_cursor.error(span.line, span.column, "'attribute' declarations cannot be marked 'extern'");
        return false;
    }

    u8 targetMask = AttributeTargetMask::All;
    b8 seenTarget = false;
    b8 isRepeatable = false;
    for(const ParsedAttribute& attr : attributes){
        if(attr.name == "target"){
            if(seenTarget || attr.arguments.empty() || AttributeParser::HasNamedArguments(attr)){
                m_cursor.error(attr.line, attr.column, "'[target(...)]' requires one or more target identifiers ('class', 'interface', 'enum', 'field', 'method', 'function')");
                return false;
            }
            u8 parsedMask = AttributeTargetMask::None;
            for(const ParsedAttributeArg& arg : attr.arguments){
                AttributeTargetMask::Flag bit = AttributeTargetMask::None;
                if(arg.isExpression || arg.kind != TokenType::Identifier || !__hidden_adhd_decl_parser_custom_attr::TryParseAttributeTargetBit(arg.text, bit)){
                    m_cursor.error(arg.line, arg.column, "invalid '[target(...)]' target; expected 'class', 'interface', 'enum', 'field', 'method', or 'function'");
                    return false;
                }
                if((parsedMask & bit) != 0u){
                    m_cursor.error(arg.line, arg.column, "duplicate target in '[target(...)]'");
                    return false;
                }
                parsedMask |= bit;
            }
            targetMask = parsedMask;
            seenTarget = true;
        }
        else if(attr.name == "repeatable"){
            if(!attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[repeatable]' does not accept arguments");
                return false;
            }
            isRepeatable = true;
        }
        else{
            m_cursor.error(attr.line, attr.column, "unsupported attribute on 'attribute' declaration; expected 'target(...)' or 'repeatable'");
            return false;
        }
    }

    if(!m_cursor.check(TokenType::Identifier) || !IsAsciiIdentifier(m_cursor.current().text)){
        m_cursor.errorExpected("expected attribute name after 'attribute'");
        return false;
    }
    const MStringView name = m_cursor.current().text;
    const SourceSpan nameSpan{m_cursor.current().line, m_cursor.current().column, m_cursor.current().fileIndex};
    m_cursor.advance();

    if(__hidden_adhd_decl_parser_custom_attr::IsBuiltinAttributeName(name)){
        m_cursor.error(nameSpan.line, nameSpan.column, "custom 'attribute' declaration cannot shadow a built-in compiler attribute");
        return false;
    }

    AttributeDecl* decl = AllocateAstNode<AttributeDecl>(m_cursor.arena());
    decl->name = name;
    decl->targetMask = targetMask;
    decl->isRepeatable = isRepeatable;
    decl->span = span;
    decl->isImported = origin.isImported;

    if(m_cursor.match(TokenType::LeftParen)){
        if(m_cursor.check(TokenType::RightParen)){
            m_cursor.errorExpected("empty attribute parameter list '()' is not allowed; omit '()' for marker attributes");
            return false;
        }
        b8 seenDefault = false;
        do{
            if(m_cursor.checkIdentifier(KeywordSemantics::s_Const))
                m_cursor.advance();
            if(!m_cursor.check(TokenType::Identifier)){
                m_cursor.errorExpected("expected parameter type in 'attribute' declaration");
                return false;
            }
            const MStringView typeName = m_cursor.current().text;
            AttributeParamKind::Enum paramKind = AttributeParamKind::String;
            if(!__hidden_adhd_decl_parser_custom_attr::TryParseAttributeParamKind(typeName, paramKind)){
                m_cursor.error("unsupported parameter type in 'attribute' declaration; expected StringView, String, integer, f32, f64, or b8");
                return false;
            }
            m_cursor.advance();

            if(!m_cursor.check(TokenType::Identifier) || !IsAsciiIdentifier(m_cursor.current().text)){
                m_cursor.errorExpected("expected parameter name in 'attribute' declaration");
                return false;
            }
            const MStringView paramName = m_cursor.current().text;
            const SourceSpan paramSpan{m_cursor.current().line, m_cursor.current().column, m_cursor.current().fileIndex};
            m_cursor.advance();
            for(const AttributeParamDecl& existingParam : decl->params){
                if(existingParam.name == paramName){
                    m_cursor.error(paramSpan.line, paramSpan.column, "duplicate parameter name in 'attribute' declaration");
                    return false;
                }
            }

            AttributeParamDecl param;
            param.name = paramName;
            param.kind = paramKind;
            if(m_cursor.match(TokenType::Equal)){
                const b8 hasMinus = m_cursor.match(TokenType::Minus);
                const Token& valTok = m_cursor.current();
                if(hasMinus && paramKind != AttributeParamKind::Integer && paramKind != AttributeParamKind::Float){
                    m_cursor.error(valTok.line, valTok.column, "unary '-' is only valid for numeric default values in 'attribute' declaration");
                    return false;
                }
                if(!__hidden_adhd_decl_parser_custom_attr::MatchesAttributeParamKind(paramKind, valTok.type, valTok.text)){
                    m_cursor.error(valTok.line, valTok.column, "default value type mismatch in 'attribute' declaration");
                    return false;
                }
                if(hasMinus){
                    MChar* const buf = static_cast<MChar*>(m_cursor.arena().allocate(alignof(MChar), valTok.text.size() + 1u));
                    buf[0] = '-';
                    for(usize ci = 0u; ci < valTok.text.size(); ++ci)
                        buf[1u + ci] = valTok.text[ci];
                    param.defaultValue = MStringView(buf, valTok.text.size() + 1u);
                }
                else{
                    param.defaultValue = valTok.text;
                }
                param.defaultKind = valTok.type;
                param.hasDefault = true;
                seenDefault = true;
                m_cursor.advance();
            }
            else if(seenDefault){
                m_cursor.error(paramSpan.line, paramSpan.column, "non-default parameter cannot follow a defaulted parameter in 'attribute' declaration");
                return false;
            }
            decl->params.push_back(param);
        }while(m_cursor.match(TokenType::Comma));
        if(!m_cursor.expect(TokenType::RightParen, "expected ')' after 'attribute' parameters"))
            return false;
    }

    if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after 'attribute' declaration"))
        return false;

    for(const AttributeDecl* existing : unit.attributeDecls){
        if(existing && existing->name == decl->name){
            if(__hidden_adhd_decl_parser_custom_attr::AreAttributeDeclsEqual(*existing, *decl))
                return true;
            m_cursor.error(span.line, span.column, "conflicting redeclaration of custom 'attribute'");
            return false;
        }
    }
    unit.attributeDecls.push_back(decl);
    return true;
}

b8 DeclParser::tryMatchCustomAttribute(const ParsedAttribute& attr, const AttributeTargetMask::Flag targetBit, MVector<CustomAttribute>& outCustomAttrs, b8& outMatched){
    outMatched = false;
    const AttributeDecl* decl = findAttributeDecl(attr.name);
    if(!decl)
        return true;

    if((decl->targetMask & targetBit) == 0u){
        m_cursor.error(attr.line, attr.column, "custom attribute is not permitted on this declaration target");
        return false;
    }
    if(!decl->isRepeatable){
        for(const CustomAttribute& existing : outCustomAttrs){
            if(existing.name == decl->name){
                m_cursor.error(attr.line, attr.column, "duplicate non-repeatable custom attribute");
                return false;
            }
        }
    }

    MVector<u8> assigned(m_cursor.arena());
    assigned.resize(decl->params.size(), 0u);
    CustomAttribute resolved(m_cursor.arena());
    resolved.name = decl->name;
    resolved.span = SourceSpan{ attr.line, attr.column, attr.fileIndex };
    resolved.arguments.resize(decl->params.size());
    for(usize pi = 0u; pi < decl->params.size(); ++pi){
        resolved.arguments[pi].paramName = decl->params[pi].name;
        resolved.arguments[pi].kind = decl->params[pi].kind;
        resolved.arguments[pi].span = resolved.span;
    }

    b8 seenNamed = false;
    usize nextPositional = 0u;
    for(const ParsedAttributeArg& arg : attr.arguments){
        if(arg.isExpression){
            m_cursor.error(arg.line, arg.column, "custom attribute arguments must be literal values");
            return false;
        }
        usize paramIndex = decl->params.size();
        if(!arg.name.empty()){
            seenNamed = true;
            for(usize pi = 0u; pi < decl->params.size(); ++pi){
                if(decl->params[pi].name == arg.name){
                    paramIndex = pi;
                    break;
                }
            }
            if(paramIndex >= decl->params.size()){
                m_cursor.error(arg.line, arg.column, "unknown named argument for custom attribute");
                return false;
            }
        }
        else{
            if(seenNamed){
                m_cursor.error(arg.line, arg.column, "positional argument cannot follow a named argument in custom attribute");
                return false;
            }
            if(nextPositional >= decl->params.size()){
                m_cursor.error(arg.line, arg.column, "too many arguments for custom attribute");
                return false;
            }
            paramIndex = nextPositional++;
        }

        if(assigned[paramIndex] != 0u){
            m_cursor.error(arg.line, arg.column, "duplicate argument for custom attribute parameter");
            return false;
        }
        const AttributeParamDecl& param = decl->params[paramIndex];
        if(!__hidden_adhd_decl_parser_custom_attr::MatchesAttributeParamKind(param.kind, arg.kind, arg.text)){
            m_cursor.error(arg.line, arg.column, "argument type mismatch for custom attribute parameter");
            return false;
        }
        assigned[paramIndex] = 1u;
        resolved.arguments[paramIndex].value = arg.text;
        resolved.arguments[paramIndex].span = SourceSpan{ arg.line, arg.column, arg.fileIndex };
    }

    for(usize pi = 0u; pi < decl->params.size(); ++pi){
        if(assigned[pi] != 0u)
            continue;
        const AttributeParamDecl& param = decl->params[pi];
        if(!param.hasDefault){
            m_cursor.error(attr.line, attr.column, "missing required argument for custom attribute");
            return false;
        }
        resolved.arguments[pi].value = param.defaultValue;
    }

    outCustomAttrs.push_back(Move(resolved));
    outMatched = true;
    return true;
}

b8 DeclParser::tryParseExternAttribute(const ParsedAttribute& attr, const b8 isExtern, ExternBindingAttrs& outAttrs, b8& outMatched){
    outMatched = false;
    const auto* info = KeywordSemantics::FindExternAttribute(attr.name);
    if(!info)
        return true;

    if(!isExtern){
        m_cursor.error(attr.line, attr.column, "'[cpp_name(...)]', '[cpp_header(...)]', '[slang_name(...)]', and '[slang_header(...)]' are only permitted on 'extern' declarations");
        return false;
    }
    if(attr.arguments.size() != 1u || AttributeParser::HasNamedArguments(attr) || attr.arguments[0].kind != TokenType::StringLiteral || attr.arguments[0].text.empty()){
        m_cursor.error(attr.line, attr.column, info->argErrorMessage);
        return false;
    }

    if(info->kind == ExternAttributeKind::CppName){
        if(!outAttrs.cppExportName.empty()){
            m_cursor.error(attr.line, attr.column, info->duplicateErrorMessage);
            return false;
        }
        outAttrs.cppExportName = attr.arguments[0].text;
    }
    else if(info->kind == ExternAttributeKind::CppHeader){
        if(!outAttrs.cppRequiredHeader.empty()){
            m_cursor.error(attr.line, attr.column, info->duplicateErrorMessage);
            return false;
        }
        const MStringView rawHdr = attr.arguments[0].text;
        b8 hadAngles = false;
        b8 hadQuotes = false;
        const MStringView strippedHdr = StripHeaderDelimiters(rawHdr, &hadAngles, &hadQuotes);
        outAttrs.cppRequiredHeader = (hadAngles || hadQuotes) ? rawHdr : InternAngleBracketHeader(m_cursor.arena(), strippedHdr);
    }
    else if(info->kind == ExternAttributeKind::SlangName){
        if(!outAttrs.slangExportName.empty()){
            m_cursor.error(attr.line, attr.column, info->duplicateErrorMessage);
            return false;
        }
        outAttrs.slangExportName = attr.arguments[0].text;
        outAttrs.isSlangExtern = true;
    }
    else{
        if(!outAttrs.slangRequiredHeader.empty()){
            m_cursor.error(attr.line, attr.column, info->duplicateErrorMessage);
            return false;
        }
        const MStringView rawHdr = attr.arguments[0].text;
        b8 hadAngles = false;
        b8 hadQuotes = false;
        const MStringView strippedHdr = StripHeaderDelimiters(rawHdr, &hadAngles, &hadQuotes);
        outAttrs.slangRequiredHeader = (hadAngles || hadQuotes) ? rawHdr : InternQuotedHeader(m_cursor.arena(), strippedHdr);
        outAttrs.isSlangExtern = true;
    }

    outMatched = true;
    return true;
}

b8 DeclParser::parseShaderGlobalDecl(
    TranslationUnit& outUnit,
    const SourceSpan span,
    const Span<const ParsedAttribute> attributes,
    const b8 isExtern,
    const b8 isImported,
    const MStringView importedNamespace,
    const MStringView importedTopInclude,
    const MStringView importedSourceFile
){
    if(isExtern){
        m_cursor.error(span.line, span.column, "shader global '[groupshared]' variables cannot be marked 'extern'");
        return false;
    }
    if(!validateAttributeDuplicates(attributes))
        return false;

    b8 hasGroupShared = false;

    for(const ParsedAttribute& attr : attributes){
        if(attr.name == KeywordSemantics::s_GroupShared){
            if(hasGroupShared){
                m_cursor.error(attr.line, attr.column, "duplicate '[groupshared]' attribute on shader global declaration");
                return false;
            }
            if(!attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[groupshared]' does not accept arguments");
                return false;
            }
            hasGroupShared = true;
        }
        else if(attr.name == KeywordSemantics::s_PushConstant){
            m_cursor.error(attr.line, attr.column, "'[push_constant]' is retired; pass scalar/struct parameters directly to '[gpu_kernel]' or '[gpu_pipeline]' methods");
            return false;
        }
        else if(attr.name == KeywordSemantics::s_VkBinding){
            m_cursor.error(attr.line, attr.column, "'[vk_binding(...)]' is retired; pass typed GPU handles ('GpuSpan<T>', 'GpuBuffer<T>', 'GpuTexture2D<T>', etc.) as '[gpu_kernel]' or '[gpu_pipeline]' parameters");
            return false;
        }
        else if(attr.name == KeywordSemantics::s_GloballyCoherent){
            m_cursor.error(attr.line, attr.column, "'[globallycoherent]' is only permitted on GPU kernel/pipeline parameters or GPU struct fields; file-scope '[vk_binding]' globals are retired");
            return false;
        }
        else{
            m_cursor.error(attr.line, attr.column, "unsupported attribute on shader global declaration");
            return false;
        }
    }

    if(!hasGroupShared){
        m_cursor.error(span.line, span.column, "file-scope shader global requires '[groupshared]'");
        return false;
    }

    TypeRef* varType = m_typeParser.parseType(false, false);
    if(!varType)
        return false;
    if(varType->name == "UnboundedArray"){
        m_cursor.error(span.line, span.column, "'UnboundedArray' globals are retired; use typed GPU handles ('GpuSpan<T>', 'GpuBuffer<T>', 'GpuTexture2D<T>', etc.)");
        return false;
    }

    if(!m_cursor.check(TokenType::Identifier)){
        m_cursor.errorExpected("expected shader global variable name");
        return false;
    }
    const MStringView name = m_cursor.current().text;
    m_cursor.advance();

    if(m_cursor.check(TokenType::LeftBracket)){
        m_cursor.error(s_ProhibitedCStyleArrayError);
        return false;
    }

    if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after shader global declaration"))
        return false;

    ShaderGlobalDecl* decl = AllocateAstNode<ShaderGlobalDecl>(m_cursor.arena());
    decl->type = varType;
    decl->name = name;
    decl->span = span;
    decl->cppNamespace = importedNamespace;
    decl->importedTopInclude = importedTopInclude;
    decl->importedSourceFile = importedSourceFile;
    decl->isImported = isImported;
    outUnit.shaderGlobals.push_back(decl);
    return true;
}

b8 DeclParser::parseRegistration(TranslationUnit& unit, const Span<const ParsedAttribute> attributes, const b8 isExtern, const ImportedTokenOrigin& origin){
    const SourceSpan span{m_cursor.current().line, m_cursor.current().column, m_cursor.current().fileIndex};
    if(!validateAttributeDuplicates(attributes))
        return false;
    if(!m_cursor.check(TokenType::Identifier) || !IsAsciiIdentifier(m_cursor.current().text)){
        m_cursor.error("expected a registration name");
        return false;
    }
    const MStringView name = m_cursor.current().text;
    m_cursor.advance();
    if(!m_cursor.expect(TokenType::LeftParen, "expected '(' after registration name"))
        return false;

    MVector<MStringView> arguments(m_cursor.arena());
    if(!m_cursor.check(TokenType::RightParen)){
        do{
            if(isExtern){
                if(!m_cursor.check(TokenType::Identifier) || !IsAsciiIdentifier(m_cursor.current().text)){
                    m_cursor.error("extern registration parameters must be identifiers");
                    return false;
                }
                arguments.push_back(m_cursor.current().text);
                m_cursor.advance();
                continue;
            }
            if(m_cursor.check(TokenType::StringLiteral)){
                arguments.push_back(InternQuotedText(m_cursor.arena(), m_cursor.current().text));
                m_cursor.advance();
                continue;
            }
            const b8 hasLeadingScope = m_cursor.match(TokenType::ColonColon);
            if(!m_cursor.check(TokenType::Identifier) || !IsAsciiIdentifier(m_cursor.current().text)){
                m_cursor.error("registration arguments must be identifiers, qualified identifiers, or string literals");
                return false;
            }
            const MStringView firstIdent = m_cursor.current().text;
            m_cursor.advance();
            if(!hasLeadingScope && !m_cursor.check(TokenType::ColonColon)){
                arguments.push_back(firstIdent);
                continue;
            }
            MString qualified(m_cursor.arena());
            if(hasLeadingScope)
                qualified.append("::");
            qualified.append(firstIdent.data(), firstIdent.size());
            while(m_cursor.match(TokenType::ColonColon)){
                if(!m_cursor.check(TokenType::Identifier) || !IsAsciiIdentifier(m_cursor.current().text)){
                    m_cursor.error("expected identifier after '::' in registration argument");
                    return false;
                }
                qualified.append("::");
                qualified.append(m_cursor.current().text.data(), m_cursor.current().text.size());
                m_cursor.advance();
            }
            arguments.push_back(InternArenaString(m_cursor.arena(), MStringView(qualified.data(), qualified.size())));
        }while(m_cursor.match(TokenType::Comma));
    }
    if(!m_cursor.expect(TokenType::RightParen, "expected ')' after registration arguments") || !m_cursor.expect(TokenType::Semicolon, "expected ';' after registration"))
        return false;

    const RegistrationBinding* existing = FindIfPointer(unit.registrationBindings, [name](const RegistrationBinding& binding){ return binding.name == name; });
    if(isExtern){
        RegistrationBinding binding{ name, {}, {}, arguments.size() };
        ExternBindingAttrs extAttrs;
        for(const ParsedAttribute& attr : attributes){
            b8 matched = false;
            if(!tryParseExternAttribute(attr, true, extAttrs, matched))
                return false;
            if(!matched || extAttrs.isSlangExtern){
                m_cursor.error(attr.line, attr.column, "unsupported registration attribute");
                return false;
            }
        }
        binding.cppName = extAttrs.cppExportName;
        binding.header = extAttrs.cppRequiredHeader;
        inferSiblingHeader(origin.sourceFile, span, unit, binding.header);
        if(binding.header.empty() || !IsAsciiIdentifier(binding.cppName)){
            m_cursor.error(span.line, span.column, "extern registration requires a sibling header or '[cpp_header(...)]' and a macro identifier in '[cpp_name(...)]'");
            return false;
        }
        if(existing){
            if(existing->cppName == binding.cppName && existing->header == binding.header && existing->parameterCount == binding.parameterCount)
                return true;
            m_cursor.error(span.line, span.column, "conflicting extern registration declarations");
            return false;
        }
        unit.registrationBindings.push_back(binding);
        return true;
    }
    if(!existing)
        existing = FindBuiltinRegistration(name);
    if(!attributes.empty() || !existing || arguments.size() != existing->parameterCount){
        m_cursor.error(span.line, span.column, "registration must match a declared registrar and its identifier count");
        return false;
    }
    if(!origin.isImported){
        if(!FindIfPointer(unit.registrationHeaders, [existing](const MStringView header){ return header == existing->header; }))
            unit.registrationHeaders.push_back(existing->header);
        unit.registrationCalls.push_back(RegistrationCall{ existing->cppName, Move(arguments) });
    }
    return true;
}

b8 DeclParser::parseTopLevelDeclaration(TranslationUnit& outUnit){
    const ImportedTokenOrigin importOrigin = currentTokenImportOrigin();
    const b8 isImported = importOrigin.isImported;
    const MStringView importedNamespace = importOrigin.cppNamespace;
    const MStringView importedTopInclude = importOrigin.topInclude;
    const MStringView importedSourceFile = importOrigin.sourceFile;

    MVector<ParsedAttribute> attributes(m_cursor.arena());
    if(!AttributeParser::ParseOptionalList(m_cursor, attributes, true))
        return false;

    const SourceSpan span{m_cursor.current().line, m_cursor.current().column, m_cursor.current().fileIndex};
    const b8 isExtern = m_cursor.matchIdentifier(KeywordSemantics::s_Extern);

    if(m_cursor.matchIdentifier(KeywordSemantics::s_Registration))
        return parseRegistration(outUnit, attributes, isExtern, importOrigin);

    if(m_cursor.matchIdentifier(KeywordSemantics::s_Attribute))
        return parseAttributeDecl(outUnit, attributes, isExtern, importOrigin);

    if(m_cursor.matchIdentifier(KeywordSemantics::s_RegisterAsset)){
        if(isExtern || !attributes.empty()){
            m_cursor.error(span.line, span.column, "register_asset does not accept attributes or extern");
            return false;
        }
        if(!m_cursor.check(TokenType::Identifier)){
            m_cursor.error("expected a concrete asset type after register_asset");
            return false;
        }
        const MStringView name = m_cursor.current().text;
        m_cursor.advance();
        if(!m_cursor.matchIdentifier(KeywordSemantics::s_Using)){
            m_cursor.error("expected 'using' and a registrar type after the asset type");
            return false;
        }
        TypeRef* registrar = m_typeParser.parseType();
        if(!registrar)
            return false;
        if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after register_asset"))
            return false;
        if(!isImported){
            for(const AssetRegistration& registration : outUnit.assetRegistrations){
                if(registration.className == name){
                    m_cursor.error(span.line, span.column, "duplicate asset registration in this module");
                    return false;
                }
            }
            outUnit.assetRegistrations.push_back(AssetRegistration{ name, registrar, span });
        }
        return true;
    }

    if(m_cursor.matchIdentifier(KeywordSemantics::s_GpuInstantiate)){
        if(isExtern){
            m_cursor.error(span.line, span.column, "'gpu_instantiate' cannot be marked 'extern'");
            return false;
        }
        ShaderCookAttrs cookAttrs(m_cursor.arena());
        for(const ParsedAttribute& attr : attributes){
            const auto cookAttribute = ShaderMetadataExtractor::ParseCookAttribute(attr, {}, m_cursor.arena(), cookAttrs);
            if(!cookAttribute){
                m_cursor.error(attr.line, attr.column, cookAttribute.error());
                return false;
            }
            const b8 matchedCook = *cookAttribute;
            if(!matchedCook){
                m_cursor.error(attr.line, attr.column, "'gpu_instantiate' does not support attributes");
                return false;
            }
            if(attr.name == KeywordSemantics::s_ShaderDefine){
                m_cursor.error(attr.line, attr.column, "'[shader_define]' must be declared on '[gpu_kernel]', '[gpu_pipeline]', or its stage methods, not 'gpu_instantiate'");
                return false;
            }
        }
        const b8 hasLeadingScope = m_cursor.match(TokenType::ColonColon);
        if(!m_cursor.check(TokenType::Identifier)){
            m_cursor.errorExpected("expected '[gpu_kernel]' or '[gpu_pipeline]' name after 'gpu_instantiate'");
            return false;
        }
        MVector<MStringView> targetSegs(m_cursor.arena());
        targetSegs.push_back(m_cursor.current().text);
        m_cursor.advance();
        while(m_cursor.check(TokenType::ColonColon)){
            m_cursor.advance();
            if(!m_cursor.check(TokenType::Identifier)){
                m_cursor.errorExpected("expected identifier after '::' in 'gpu_instantiate'");
                return false;
            }
            targetSegs.push_back(m_cursor.current().text);
            m_cursor.advance();
        }
        GpuTemplateInstantiation* inst = AllocateAstNode<GpuTemplateInstantiation>(m_cursor.arena());
        inst->targetName = targetSegs.back();
        if(hasLeadingScope || targetSegs.size() > 1u){
            MString qualBuf(m_cursor.arena());
            if(hasLeadingScope)
                qualBuf.append("::");
            for(usize si = 0u; si + 1u < targetSegs.size(); ++si){
                if(si > 0u)
                    qualBuf.append("::");
                qualBuf.append(targetSegs[si].data(), targetSegs[si].size());
            }
            inst->targetQualifier = InternArenaString(m_cursor.arena(), MStringView(qualBuf.data(), qualBuf.size()));
        }
        inst->span = span;
        inst->isImported = isImported;
        inst->cppNamespace = isImported ? importedNamespace : MStringView{};
        inst->requiredHeader = isImported && !importedTopInclude.empty() ? InternAngleBracketHeader(m_cursor.arena(), importedTopInclude) : MStringView{};
        inst->importedSourceFile = isImported ? importedSourceFile : MStringView{};

        if(!m_typeParser.parseTypeArgList(inst->templateArgs) || m_typeParser.hasPendingRightAngles()){
            m_typeParser.resetPendingRightAngles();
            return false;
        }
        if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after 'gpu_instantiate' declaration"))
            return false;
        outUnit.gpuTemplateInstantiations.push_back(inst);
        return true;
    }

    if(m_cursor.matchIdentifier(KeywordSemantics::s_StaticAssert)){
        if(isExtern || !attributes.empty()){
            m_cursor.error(span.line, span.column, "static_assert does not accept attributes or extern");
            return false;
        }
        if(!m_cursor.expect(TokenType::LeftParen, "expected '(' after static_assert"))
            return false;
        Expr* condition = m_exprParser.parseExpression();
        if(!condition)
            return false;
        Expr* message = nullptr;
        if(m_cursor.match(TokenType::Comma)){
            if(!m_cursor.check(TokenType::StringLiteral)){
                m_cursor.error("static_assert message must be a string literal");
                return false;
            }
            message = m_exprParser.parseExpression();
            if(!message)
                return false;
            if(message->kind != ExprKind::StringLiteral){
                m_cursor.error(span.line, span.column, "static_assert message must be a string literal");
                return false;
            }
        }
        if(!m_cursor.expect(TokenType::RightParen, "expected ')' after static_assert") || !m_cursor.expect(TokenType::Semicolon, "expected ';' after static_assert"))
            return false;
        if(!isImported)
            outUnit.staticAssertions.push_back(StaticAssertion{ condition, message });
        return true;
    }

    if(m_cursor.matchIdentifier(KeywordSemantics::s_NamespaceWrapper)){
        if(isExtern || !attributes.empty()){
            m_cursor.error(span.line, span.column, "namespace_wrapper does not accept attributes or extern");
            return false;
        }
        if(!m_cursor.check(TokenType::Identifier) || !IsAsciiIdentifier(m_cursor.current().text)){
            m_cursor.error("expected a macro prefix after namespace_wrapper");
            return false;
        }
        if(m_cursor.current().text == ContractSemantics::s_DefaultRootNamespace){
            m_cursor.error("namespace_wrapper prefix is reserved for the engine namespace");
            return false;
        }
        if(!isImported){
            if(!outUnit.namespaceWrapper.empty()){
                m_cursor.error(span.line, span.column, "only one namespace_wrapper is allowed per file");
                return false;
            }
            outUnit.namespaceWrapper = m_cursor.current().text;
        }
        m_siblingHeaders.try_emplace(importedSourceFile, m_cursor.arena());
        m_cursor.advance();
        return m_cursor.expect(TokenType::Semicolon, "expected ';' after namespace_wrapper");
    }

    if(isExtern && m_cursor.check(TokenType::StringLiteral)){
        if(!attributes.empty()){
            m_cursor.error(span.line, span.column, "attributes are not permitted on 'extern \"<header>\"' import directives");
            return false;
        }
        const MStringView rawHeader = m_cursor.current().text;
        m_cursor.advance();
        if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after 'extern \"...\"' header import"))
            return false;

        b8 hasAngles = false;
        MStringView inner = StripHeaderDelimiters(rawHeader, nullptr, nullptr);
        inner = StripHeaderDelimiters(inner, &hasAngles, nullptr);
        if(inner.empty()){
            m_cursor.error(span.line, span.column, "header path in 'extern \"...\"' cannot be empty");
            return false;
        }

        if(HasSlangExternExtension(inner)){
            ImportedSlangHeader hdr;
            hdr.headerPath = rawHeader;
            hdr.span = span;
            hdr.isSystemHeader = hasAngles;
            outUnit.importedSlangHeaders.push_back(hdr);
            return true;
        }

        ImportedCppHeader hdr;
        hdr.headerPath = rawHeader;
        hdr.span = span;
        hdr.isSystemHeader = hasAngles;
        outUnit.importedCppHeaders.push_back(hdr);
        return true;
    }

    if(m_cursor.check(TokenType::Identifier)){
        const MStringView prohibitedErr = KeywordSemantics::FindProhibitedTopLevelKeywordError(m_cursor.current().text);
        if(!prohibitedErr.empty()){
            m_cursor.error(prohibitedErr);
            return false;
        }
    }

    if(m_cursor.checkIdentifier(KeywordSemantics::s_Const) && !looksTopLevelConstCallable(isExtern)){
        m_cursor.advance();
        ExternBindingAttrs extAttrs;
        b8 isSpecConst = false;
        for(const ParsedAttribute& attr : attributes){
            b8 matchedExtern = false;
            if(!tryParseExternAttribute(attr, isExtern, extAttrs, matchedExtern))
                return false;
            if(!matchedExtern){
                if(!isExtern && attr.name == KeywordSemantics::s_VkConstantId){
                    m_cursor.error(attr.line, attr.column, "'[vk_constant_id(...)]' is retired; use '[spec_const]' (constant IDs are assigned automatically)");
                    return false;
                }
                if(!isExtern && attr.name == KeywordSemantics::s_SpecConst){
                    if(isSpecConst){
                        m_cursor.error(attr.line, attr.column, "duplicate '[spec_const]' attribute on constant declaration");
                        return false;
                    }
                    if(!attr.arguments.empty()){
                        m_cursor.error(attr.line, attr.column, "'[spec_const]' does not accept arguments (constant IDs are assigned automatically)");
                        return false;
                    }
                    isSpecConst = true;
                    continue;
                }
                m_cursor.error(
                    span.line,
                    span.column,
                    isExtern ? "unsupported attribute on 'extern const' declaration; only extern name/header attributes are permitted" : "attributes are not permitted on file-level 'const' declarations; only '[spec_const]' is supported"
                );
                return false;
            }
        }
        Stmt* stmt = m_stmtParser.parseConstDeclaration(span, isExtern, false);
        if(!stmt)
            return false;
        stmt->isSpecConst = isSpecConst;
        stmt->specConstId = 0u;
        stmt->cppNamespace = importedNamespace;
        ApplyExternBindingAttrs(*stmt, extAttrs);
        stmt->importedTopInclude = importedTopInclude;
        stmt->importedSourceFile = importedSourceFile;
        stmt->isImported = isImported || isExtern;
        stmt->isExtern = isExtern;
        outUnit.globalConstants.push_back(stmt);
        return true;
    }

    if(m_cursor.matchIdentifier(KeywordSemantics::s_Type)){
        TypeAliasDecl* aliasDecl = parseTypeAlias(span, attributes, isExtern);
        if(!aliasDecl)
            return false;
        aliasDecl->cppNamespace = importedNamespace;
        aliasDecl->importedTopInclude = importedTopInclude;
        aliasDecl->importedSourceFile = importedSourceFile;
        aliasDecl->isImported = isImported || isExtern;
        aliasDecl->isExtern = isExtern;
        outUnit.typeAliases.push_back(aliasDecl);
        return true;
    }

    b8 isFlagDecl = false;
    if(m_cursor.check(TokenType::Identifier) && KeywordSemantics::TryParseEnumDeclKeyword(m_cursor.current().text, &isFlagDecl)){
        m_cursor.advance();
        EnumDecl* enumDecl = parseEnumDecl(span, attributes, isFlagDecl, isExtern);
        if(!enumDecl)
            return false;
        enumDecl->cppNamespace = importedNamespace;
        enumDecl->importedTopInclude = importedTopInclude;
        enumDecl->importedSourceFile = importedSourceFile;
        enumDecl->isImported = isImported || isExtern;
        enumDecl->isExtern = isExtern;
        outUnit.enums.push_back(enumDecl);
        return true;
    }

    if(m_cursor.matchIdentifier(KeywordSemantics::s_Interface)){
        InterfaceDecl* ifaceDecl = parseInterfaceDecl(span, attributes, isExtern);
        if(!ifaceDecl)
            return false;
        ifaceDecl->cppNamespace = importedNamespace;
        ifaceDecl->importedTopInclude = importedTopInclude;
        ifaceDecl->importedSourceFile = importedSourceFile;
        ifaceDecl->isImported = isImported || isExtern;
        ifaceDecl->isExtern = isExtern;
        outUnit.interfaces.push_back(ifaceDecl);
        return true;
    }

    if(m_cursor.matchIdentifier(KeywordSemantics::s_Class)){
        ClassDecl* classDecl = parseClassDecl(span, attributes, isExtern, isImported);
        if(!classDecl)
            return false;
        classDecl->cppNamespace = importedNamespace;
        classDecl->importedTopInclude = importedTopInclude;
        classDecl->importedSourceFile = importedSourceFile;
        classDecl->isImported = isImported || isExtern;
        classDecl->isExtern = isExtern;
        const b8 classIsCppExtern = classDecl->isCppExtern();
        for(MethodDecl* m : classDecl->methods){
            m->cppNamespace = importedNamespace;
            m->importedTopInclude = importedTopInclude;
            m->importedSourceFile = importedSourceFile;
            m->isImported = isImported || isExtern;
            m->isExtern = isExtern;
            m->isSlangExtern = m->isSlangExtern || classDecl->isSlangExtern;
            m->isCppExternMember = classIsCppExtern;
            if(m->requiredHeader.empty())
                m->requiredHeader = classDecl->requiredHeader;
            if(m->slangRequiredHeader.empty())
                m->slangRequiredHeader = classDecl->slangRequiredHeader;
        }
        outUnit.classes.push_back(classDecl);
        return true;
    }

    for(const ParsedAttribute& attr : attributes){
        if(attr.name == KeywordSemantics::s_GroupShared || attr.name == KeywordSemantics::s_VkBinding || attr.name == KeywordSemantics::s_PushConstant || attr.name == KeywordSemantics::s_GloballyCoherent)
            return parseShaderGlobalDecl(outUnit, span, attributes, isExtern, isImported, importedNamespace, importedTopInclude, importedSourceFile);
    }

    if(m_cursor.check(TokenType::Identifier) && m_cursor.current().text == "UnboundedArray"){
        m_cursor.error(span.line, span.column, "'UnboundedArray' globals are retired; use typed GPU handles ('GpuSpan<T>', 'GpuBuffer<T>', 'GpuTexture2D<T>', etc.)");
        return false;
    }

    MethodDecl* callable = parseFreeOrOutOfLineCallable(span, attributes, isExtern, isImported);
    if(!callable)
        return false;
    callable->cppNamespace = importedNamespace;
    callable->importedTopInclude = importedTopInclude;
    callable->importedSourceFile = importedSourceFile;
    callable->isImported = isImported || isExtern;
    callable->isExtern = isExtern;

    if(callable->ownerClassName.empty())
        outUnit.freeFunctions.push_back(callable);
    else
        outUnit.outOfLineMethods.push_back(callable);

    return true;
}

TypeAliasDecl* DeclParser::parseTypeAlias(const SourceSpan span, const Span<const ParsedAttribute> attributes, const b8 isExtern){
    if(!validateAttributeDuplicates(attributes))
        return nullptr;
    ExternBindingAttrs extAttrs;
    for(const ParsedAttribute& attr : attributes){
        b8 matchedExtern = false;
        if(!tryParseExternAttribute(attr, isExtern, extAttrs, matchedExtern))
            return nullptr;
        if(!matchedExtern){
            m_cursor.error(span.line, span.column, isExtern ? "unsupported attribute on 'extern type' declaration; only extern name/header attributes are permitted" : "attributes are not permitted on 'type' alias declarations");
            return nullptr;
        }
    }
    if(!m_cursor.check(TokenType::Identifier)){
        m_cursor.errorExpected("expected alias name after 'type'");
        return nullptr;
    }

    TypeAliasDecl* decl = AllocateAstNode<TypeAliasDecl>(m_cursor.arena());
    decl->name = m_cursor.current().text;
    decl->span = span;
    ApplyExternBindingAttrs(*decl, extAttrs);
    decl->isImported = isExtern;
    decl->isExtern = isExtern;
    m_cursor.advance();

    if(m_cursor.check(TokenType::Less)){
        if(!m_typeParser.parseTemplateParamList(decl->templateParams))
            return nullptr;
    }

    if(isExtern && m_cursor.match(TokenType::Semicolon))
        return decl;

    if(!m_cursor.expect(TokenType::Equal, "expected '=' in 'type' alias declaration"))
        return nullptr;

    decl->aliasedType = m_typeParser.parseType(true, false);
    if(!decl->aliasedType)
        return nullptr;

    if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after 'type' alias declaration"))
        return nullptr;

    return decl;
}

EnumDecl* DeclParser::parseEnumDecl(const SourceSpan span, const Span<const ParsedAttribute> attributes, const b8 isFlag, const b8 isExtern){
    if(!validateAttributeDuplicates(attributes))
        return nullptr;
    EnumDecl* decl = AllocateAstNode<EnumDecl>(m_cursor.arena());
    ExternBindingAttrs extAttrs;
    for(const ParsedAttribute& attr : attributes){
        b8 matchedAttr = false;
        if(!tryParseExternAttribute(attr, isExtern, extAttrs, matchedAttr))
            return nullptr;
        if(!matchedAttr && !isExtern && !tryMatchCustomAttribute(attr, AttributeTargetMask::Enum, decl->customAttributes, matchedAttr))
            return nullptr;
        if(!matchedAttr){
            if(attr.name == "reflect")
                m_cursor.error(attr.line, attr.column, "'reflect' attribute is prohibited on 'enum' and 'flag' in adhd; enum and flag reflection is decided automatically by the adhd compiler");
            else if(isExtern)
                m_cursor.error(attr.line, attr.column, isFlag ? "unsupported attribute on 'extern flag'; only extern name/header attributes are permitted" : "unsupported attribute on 'extern enum'; only extern name/header attributes are permitted");
            else
                m_cursor.error(attr.line, attr.column, isFlag ? "attributes are not permitted on 'flag'" : "attributes are not permitted on 'enum'");
            return nullptr;
        }
    }

    MStringView sizeTypeName;
    usize underlyingSize = 4u;
    usize underlyingAlign = 4u;
    MStringView enumName;

    const auto parseFixedWidthUnderlyingType = [&](const MStringView expectedIdentMsg) -> b8{
        if(!m_cursor.check(TokenType::Identifier)){
            m_cursor.errorExpected(expectedIdentMsg);
            return false;
        }
        sizeTypeName = m_cursor.current().text;
        if(!BuiltinTypeSemantics::ResolveFixedWidthIntScalar(sizeTypeName, underlyingSize, underlyingAlign)){
            m_cursor.error("invalid enum/flag underlying type; expected u8, u16, u32, u64, i8, i16, i32, or i64");
            return false;
        }
        m_cursor.advance();
        return true;
    };

    if(isExtern){
        if(m_cursor.check(TokenType::Less)){
            m_cursor.error(isFlag ? "'extern flag' must use 'extern flag Name : SizeType' syntax" : "'extern enum' must use 'extern enum Name : SizeType' syntax");
            return nullptr;
        }
        if(!m_cursor.check(TokenType::Identifier)){
            m_cursor.errorExpected(isFlag ? "expected flag name" : "expected enum name");
            return nullptr;
        }
        enumName = m_cursor.current().text;
        m_cursor.advance();

        if(!m_cursor.expect(TokenType::Colon, "expected ':' and integer underlying type after extern enum/flag name"))
            return nullptr;
        if(!parseFixedWidthUnderlyingType("expected integer underlying type after ':'"))
            return nullptr;
    }
    else{
        if(!m_cursor.match(TokenType::Less)){
            m_cursor.error(isFlag ? "'flag' must explicitly specify an integer size type: 'flag<u8|u16|u32|u64|i8|i16|i32|i64> Name'" : "'enum' must explicitly specify an integer size type: 'enum<u8|u16|u32|u64|i8|i16|i32|i64> Name'");
            return nullptr;
        }
        if(!parseFixedWidthUnderlyingType(isFlag ? "expected integer size type inside 'flag<...>'" : "expected integer size type inside 'enum<...>'"))
            return nullptr;

        if(!m_cursor.expect(TokenType::Greater, "expected '>' after underlying size type"))
            return nullptr;

        if(!m_cursor.check(TokenType::Identifier)){
            m_cursor.errorExpected(isFlag ? "expected flag name" : "expected enum name");
            return nullptr;
        }
        enumName = m_cursor.current().text;
        m_cursor.advance();
    }

    decl->name = enumName;
    decl->sizeTypeName = sizeTypeName;
    decl->underlyingSize = underlyingSize;
    decl->underlyingAlign = underlyingAlign;
    decl->span = span;
    decl->isFlag = isFlag;
    ApplyExternBindingAttrs(*decl, extAttrs);
    decl->isImported = isExtern;
    decl->isExtern = isExtern;
    if(isExtern && !extAttrs.cppExportName.empty()){
        const b8 hasWrappedSuffix = ContractSemantics::HasWrappedNwbEnumSuffix(extAttrs.cppExportName);
        decl->isDirectCppEnum = !hasWrappedSuffix;
    }

    if(!m_cursor.expect(TokenType::LeftBrace, isFlag ? "expected '{' to start flag body" : "expected '{' to start enum body"))
        return nullptr;

    while(!m_cursor.check(TokenType::RightBrace) && !m_cursor.check(TokenType::EndOfFile)){
        if(!m_cursor.check(TokenType::Identifier)){
            m_cursor.errorExpected(isFlag ? "expected flag enumerator name" : "expected enum enumerator name");
            return nullptr;
        }

        EnumEntry entry;
        entry.name = m_cursor.current().text;
        entry.span = SourceSpan{m_cursor.current().line, m_cursor.current().column, m_cursor.current().fileIndex};
        m_cursor.advance();

        if(KeywordSemantics::TryParseEnumDeclKeyword(entry.name) && m_cursor.check(TokenType::Identifier)){
            m_cursor.error("enumerator entries must not be prefixed with 'enum' or 'flag'");
            return nullptr;
        }

        if(m_cursor.match(TokenType::Equal)){
            entry.valueExpr = m_exprParser.parseExpression();
            if(!entry.valueExpr)
                return nullptr;
        }

        decl->entries.push_back(entry);

        if(m_cursor.check(TokenType::RightBrace))
            break;
        if(!m_cursor.expect(TokenType::Comma, isFlag ? "expected ',' or '}' in flag body" : "expected ',' or '}' in enum body"))
            return nullptr;
    }

    if(!m_cursor.expect(TokenType::RightBrace, isFlag ? "expected '}' to close flag declaration" : "expected '}' to close enum declaration"))
        return nullptr;
    while(m_cursor.match(TokenType::Semicolon)){}

    return decl;
}

InterfaceDecl* DeclParser::parseInterfaceDecl(const SourceSpan span, const Span<const ParsedAttribute> attributes, const b8 isExtern){
    if(!validateAttributeDuplicates(attributes))
        return nullptr;
    InterfaceDecl* decl = AllocateAstNode<InterfaceDecl>(m_cursor.arena());
    decl->span = span;
    decl->isImported = isExtern;
    decl->isExtern = isExtern;
    ExternBindingAttrs extAttrs;
    for(const ParsedAttribute& attr : attributes){
        b8 matchedAttr = false;
        if(!tryParseExternAttribute(attr, isExtern, extAttrs, matchedAttr))
            return nullptr;
        struct InterfaceStringAttrDesc{
            MStringView attrName;
            MStringView InterfaceDecl::* field;
        };
        static constexpr Array<InterfaceStringAttrDesc, 1> s_InterfaceStringAttrs = {{
            { .attrName = "asset", .field = &InterfaceDecl::assetTypeName },
        }};
        for(const InterfaceStringAttrDesc& entry : s_InterfaceStringAttrs){
            if(!matchedAttr && attr.name == entry.attrName && attr.arguments.size() == 1u && attr.arguments[0].kind == TokenType::StringLiteral){
                decl->*(entry.field) = attr.arguments[0].text;
                matchedAttr = true;
                break;
            }
        }
        if(!matchedAttr && !isExtern && !tryMatchCustomAttribute(attr, AttributeTargetMask::Interface, decl->customAttributes, matchedAttr))
            return nullptr;
        if(!matchedAttr){
            if(attr.name == "reflect")
                m_cursor.error(attr.line, attr.column, "'reflect' attribute is prohibited on 'interface' in adhd; interface reflection is decided automatically by the adhd compiler");
            else
                m_cursor.error(attr.line, attr.column, "unsupported attribute on 'interface'; expected 'asset(\"...\")'");
            return nullptr;
        }
    }
    ApplyExternBindingAttrs(*decl, extAttrs);
    if(!m_cursor.check(TokenType::Identifier)){
        m_cursor.errorExpected("expected interface name");
        return nullptr;
    }

    decl->name = m_cursor.current().text;
    m_cursor.advance();

    if(m_cursor.check(TokenType::Less)){
        if(!m_typeParser.parseTemplateParamList(decl->templateParams))
            return nullptr;
    }

    if(!parseColonTypeList(decl->baseInterfaces, "expected base interface name after ':'", false))
        return nullptr;

    if(!m_cursor.expect(TokenType::LeftBrace, "expected '{' to start interface body"))
        return nullptr;

    while(!m_cursor.check(TokenType::RightBrace) && !m_cursor.check(TokenType::EndOfFile)){
        MVector<ParsedAttribute> methodAttrs(m_cursor.arena());
        if(!AttributeParser::ParseOptionalList(m_cursor, methodAttrs, true))
            return nullptr;

        if(m_cursor.check(TokenType::Identifier) && KeywordSemantics::ParseAccessSpecifierKeyword(m_cursor.current().text) != AccessSpecifier::None){
            m_cursor.error("interface methods are implicitly public; do not write access specifiers inside 'interface'");
            return nullptr;
        }
        if(m_cursor.check(TokenType::Identifier)){
            const MStringView prohibitedErr = KeywordSemantics::FindProhibitedMemberKeywordError(m_cursor.current().text, true);
            if(!prohibitedErr.empty()){
                m_cursor.error(prohibitedErr);
                return nullptr;
            }
        }
        if(m_cursor.check(TokenType::Identifier) && KeywordSemantics::IsNestedTypeKeyword(m_cursor.current().text, true)){
            m_cursor.error("nested type declarations inside 'interface' are prohibited in adhd; declare types at file scope");
            return nullptr;
        }

        const SourceSpan methodSpan{m_cursor.current().line, m_cursor.current().column, m_cursor.current().fileIndex};
        TypeRef* retType = m_typeParser.parseType(true, false);
        if(!retType)
            return nullptr;

        MethodDecl* method = AllocateAstNode<MethodDecl>(m_cursor.arena());
        method->access = AccessSpecifier::Public;
        method->returnType = retType;
        method->span = methodSpan;
        method->isImported = isExtern;
        method->isExtern = isExtern;
        method->allowsCppUnwind = isExtern;
        if(!applyCallableAttributes(*method, methodAttrs, false, false, true))
            return nullptr;
        method->isSlangExtern = method->isSlangExtern || decl->isSlangExtern;
        method->isCppExternMember = decl->isCppExtern();
        if(method->requiredHeader.empty())
            method->requiredHeader = decl->requiredHeader;
        if(method->slangRequiredHeader.empty())
            method->slangRequiredHeader = decl->slangRequiredHeader;
        if(method->isReflect){
            m_cursor.error(methodSpan.line, methodSpan.column, "'reflect' attribute is prohibited on 'interface' methods; interface reflection is decided automatically by the adhd compiler");
            return nullptr;
        }

        if(!parseMethodOrOperatorName(method->name, method->isOperator, "expected interface method name"))
            return nullptr;

        if(m_cursor.check(TokenType::Less)){
            m_cursor.error(methodSpan.line, methodSpan.column, "interface methods cannot be templated; parameterize the enclosing 'interface' instead");
            return nullptr;
        }
        if(!m_cursor.check(TokenType::LeftParen)){
            m_cursor.error(methodSpan.line, methodSpan.column, "data members are prohibited inside 'interface'; only method contracts are allowed");
            return nullptr;
        }

        if(!parseMethodParamsAndValidateArity(*method, methodSpan))
            return nullptr;

        parseClassMethodQualifiers(*method);
        if(method->isOverride){
            m_cursor.error(methodSpan.line, methodSpan.column, "'override' is only permitted on 'class' methods implementing an 'interface', not inside 'interface' itself");
            return nullptr;
        }

        if(m_cursor.check(TokenType::LeftBrace)){
            m_cursor.error(methodSpan.line, methodSpan.column, "interface methods cannot have inline bodies");
            return nullptr;
        }

        if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after interface method declaration"))
            return nullptr;

        decl->methods.push_back(method);
    }

    if(!m_cursor.expect(TokenType::RightBrace, "expected '}' to close interface declaration"))
        return nullptr;
    while(m_cursor.match(TokenType::Semicolon)){}

    return decl;
}

b8 DeclParser::parseColonTypeList(MVector<TypeRef*>& outTypes, const MStringView expectedTypeMsg, const b8 rejectAccessSpecifiers){
    if(!m_cursor.match(TokenType::Colon))
        return true;

    for(;;){
        if(rejectAccessSpecifiers && m_cursor.check(TokenType::Identifier) && KeywordSemantics::ParseAccessSpecifierKeyword(m_cursor.current().text) != AccessSpecifier::None){
            m_cursor.error("do not write 'public'/'private'/'protected' before implemented interface names in adhd");
            return false;
        }
        if(!m_cursor.check(TokenType::Identifier)){
            m_cursor.errorExpected(expectedTypeMsg);
            return false;
        }
        TypeRef* baseType = m_typeParser.parseType(false, false);
        if(!baseType)
            return false;
        outTypes.push_back(baseType);
        if(!m_cursor.match(TokenType::Comma))
            break;
    }
    return true;
}

b8 DeclParser::parseMethodOrOperatorName(MStringView& outName, b8& outIsOperator, const MStringView expectedNameMsg){
    outIsOperator = false;
    if(m_cursor.matchIdentifier(KeywordSemantics::s_Operator)){
        if(!parseOperatorName(outName))
            return false;
        outIsOperator = true;
        return true;
    }
    if(m_cursor.check(TokenType::Identifier)){
        outName = m_cursor.current().text;
        m_cursor.advance();
        return true;
    }
    m_cursor.errorExpected(expectedNameMsg);
    return false;
}

b8 DeclParser::initializeDestructorDecl(const MStringView ownerName, const MStringView missingLeftParenMsg, MethodDecl& method, MVector<MStringView>* const ownerTemplateParams, MVector<TemplateParamDecl>* const ownerTemplateParamDecls){
    method.ownerClassName = ownerName;
    if(ownerTemplateParams)
        method.ownerTemplateParams = Move(*ownerTemplateParams);
    if(ownerTemplateParamDecls)
        method.ownerTemplateParamDecls = Move(*ownerTemplateParamDecls);
    method.name = ownerName;
    method.isDestructor = true;
    if(method.isReflect){
        m_cursor.error(method.span.line, method.span.column, "'reflect' attribute is not permitted on constructors or destructors");
        return false;
    }
    return parseDestructorEmptyParams(missingLeftParenMsg);
}

b8 DeclParser::initializeConstructorDecl(const MStringView ownerName, MethodDecl& method, MVector<MStringView>* const ownerTemplateParams, MVector<TemplateParamDecl>* const ownerTemplateParamDecls){
    method.ownerClassName = ownerName;
    if(ownerTemplateParams)
        method.ownerTemplateParams = Move(*ownerTemplateParams);
    if(ownerTemplateParamDecls)
        method.ownerTemplateParamDecls = Move(*ownerTemplateParamDecls);
    method.name = ownerName;
    method.isConstructor = true;
    if(method.isReflect){
        m_cursor.error(method.span.line, method.span.column, "'reflect' attribute is not permitted on constructors or destructors");
        return false;
    }
    return parseConstructorParamsAndRejectInitList(method);
}

b8 DeclParser::looksLikeCallableParamList(const b8 isExtern, const b8 checkAfterParenForDefinition){
    if(!m_cursor.check(TokenType::LeftParen))
        return false;

    const ParserCursor::Checkpoint cp = m_cursor.save();
    const ParserCursor::SuppressErrorsScope suppressErrors(m_cursor);
    m_cursor.advance();

    b8 isCallable = m_cursor.check(TokenType::RightParen) && (!checkAfterParenForDefinition || isExtern);
    b8 okSpeculativeAttrs = true;
    if(!isCallable){
        if(m_cursor.check(TokenType::LeftBracket)){
            MVector<ParsedAttribute> speculativeAttrs(m_cursor.arena());
            okSpeculativeAttrs = AttributeParser::ParseOptionalList(m_cursor, speculativeAttrs);
        }
        if(okSpeculativeAttrs){
            if(m_cursor.check(TokenType::Identifier)){
                const MStringView firstText = m_cursor.current().text;
                const ParamPassingMode::Enum mode = KeywordSemantics::ParseParamPassingModeKeyword(firstText);
                if(mode == ParamPassingMode::Const || mode == ParamPassingMode::Mut || (mode == ParamPassingMode::Out && m_cursor.peekNextToken().type == TokenType::Identifier) || firstText == KeywordSemantics::s_RetiredIn){
                    isCallable = true;
                }
            }
            else if(isExtern && m_cursor.check(TokenType::Dot)){
                isCallable = true;
            }
        }
    }
    if(!isCallable && okSpeculativeAttrs && m_cursor.check(TokenType::Identifier)){
        if(!KeywordSemantics::FindProhibitedTypeKeywordError(m_cursor.current().text).empty()){
            isCallable = true;
        }
        else{
            TypeRef* maybeParamType = m_typeParser.parseType(false, isExtern);
            if(maybeParamType && !m_typeParser.hasPendingRightAngles() && m_cursor.check(TokenType::Identifier))
                isCallable = true;
            else if(!maybeParamType && (m_cursor.check(TokenType::Star) || m_cursor.check(TokenType::Ampersand))){
                while(m_cursor.check(TokenType::Star) || m_cursor.check(TokenType::Ampersand))
                    m_cursor.advance();
                if(m_cursor.check(TokenType::Identifier))
                    isCallable = true;
            }
            m_typeParser.resetPendingRightAngles();
        }
    }
    if(!isCallable && checkAfterParenForDefinition){
        m_cursor.restore(cp);
        m_typeParser.resetPendingRightAngles();
        m_cursor.advance();
        u32 parenDepth = 1u;
        while(parenDepth > 0u && !m_cursor.check(TokenType::EndOfFile)){
            if(m_cursor.check(TokenType::LeftParen))
                ++parenDepth;
            else if(m_cursor.check(TokenType::RightParen))
                --parenDepth;
            m_cursor.advance();
        }
        if(parenDepth == 0u){
            if(m_cursor.check(TokenType::LeftBrace) || (m_cursor.check(TokenType::Identifier) && KeywordSemantics::IsMethodQualifierKeyword(m_cursor.current().text))){
                isCallable = true;
            }
        }
    }

    m_cursor.restore(cp);
    m_typeParser.resetPendingRightAngles();
    return isCallable;
}

b8 DeclParser::looksTopLevelConstCallable(const b8 isExtern){
    if(!m_cursor.checkIdentifier(KeywordSemantics::s_Const))
        return false;

    const ParserCursor::Checkpoint cp = m_cursor.save();
    const ParserCursor::SuppressErrorsScope suppressErrors(m_cursor);
    m_cursor.advance();

    b8 looksCallable = false;
    TypeRef* maybeType = m_typeParser.parseType(false, true);
    if(maybeType && !m_typeParser.hasPendingRightAngles()){
        if(m_cursor.checkIdentifier(KeywordSemantics::s_Operator)){
            looksCallable = true;
        }
        else if(m_cursor.check(TokenType::Identifier)){
            m_cursor.advance();
            if(m_cursor.check(TokenType::ColonColon) || m_cursor.check(TokenType::Less))
                looksCallable = true;
            else if(m_cursor.check(TokenType::LeftParen))
                looksCallable = looksLikeCallableParamList(isExtern, true);
        }
    }

    m_cursor.restore(cp);
    m_typeParser.resetPendingRightAngles();
    return looksCallable;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "decl_parser.h"

#include <core/metascript/adhd/ast/keyword_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>
#include <core/metascript/adhd/shader_metadata.h>
#include <core/metascript/literal_decoder.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


ClassDecl* DeclParser::parseClassDecl(const SourceSpan span, const Span<const ParsedAttribute> attributes, const b8 isExtern, const b8 isImported){
    if(!m_cursor.check(TokenType::Identifier)){
        m_cursor.errorExpected("expected class name");
        return nullptr;
    }

    ClassDecl* decl = AllocateAstNode<ClassDecl>(m_cursor.arena());
    decl->name = m_cursor.current().text;
    decl->span = span;
    decl->isImported = isImported || isExtern;
    decl->isExtern = isExtern;
    m_cursor.advance();

    b8 seenExplicitArena = false;
    SourceSpan explicitArenaSpan{};
    b8 seenExplicitReflect = false;
    SourceSpan explicitReflectSpan{};
    ExternBindingAttrs extAttrs;
    ShaderCookAttrs classCookAttrs(m_cursor.arena());
    for(const ParsedAttribute& attr : attributes){
        b8 matchedAttr = false;
        if(!tryParseExternAttribute(attr, extAttrs, isExtern, matchedAttr))
            return nullptr;
        if(!matchedAttr && !isExtern && ShaderMetadataExtractor::IsShaderCookAttributeName(attr.name)){
            MString cookErr(m_cursor.arena());
            if(!ShaderMetadataExtractor::TryParseCookAttribute(attr, classCookAttrs, m_cursor.arena(), cookErr, matchedAttr, m_reservedShaderDefines)){
                m_cursor.error(attr.line, attr.column, MStringView(cookErr.data(), cookErr.size()));
                return nullptr;
            }
        }
        struct ClassFlagAttrDesc{
            MStringView attrName;
            b8 ClassDecl::* field;
            b8 isExplicitArena;
            b8 isExplicitReflect;
        };
        static constexpr Array<ClassFlagAttrDesc, 4> s_ClassFlagAttrs = {{
            { .attrName = "serialize",  .field = &ClassDecl::isSerialize,  .isExplicitArena = false, .isExplicitReflect = false },
            { .attrName = "extensible", .field = &ClassDecl::isExtensible, .isExplicitArena = false, .isExplicitReflect = false },
            { .attrName = "reflect",    .field = &ClassDecl::isReflect,    .isExplicitArena = false, .isExplicitReflect = true  },
            { .attrName = "arena",      .field = &ClassDecl::isArenaOwner, .isExplicitArena = true,  .isExplicitReflect = false },
        }};
        if(!matchedAttr && !isExtern && attr.arguments.empty()){
            for(const ClassFlagAttrDesc& entry : s_ClassFlagAttrs){
                if(attr.name == entry.attrName){
                    decl->*(entry.field) = true;
                    if(entry.isExplicitArena){ seenExplicitArena = true; explicitArenaSpan = { attr.line, attr.column }; }
                    if(entry.isExplicitReflect){ seenExplicitReflect = true; explicitReflectSpan = { attr.line, attr.column }; }
                    matchedAttr = true;
                    break;
                }
            }
        }
        struct ClassStringAttrDesc{
            MStringView attrName;
            MStringView ClassDecl::* field;
            b8 impliesArena;
            b8 impliesReflect;
            MStringView argErrorMessage;
        };
        static constexpr Array<ClassStringAttrDesc, 4> s_ClassStringAttrs = {{
            { .attrName = "asset",     .field = &ClassDecl::assetTypeName,     .impliesArena = true, .impliesReflect = true,  .argErrorMessage = "'[asset(\"...\")]' requires a single string literal argument"     },
            { .attrName = "system",    .field = &ClassDecl::systemTypeName,    .impliesArena = true, .impliesReflect = false, .argErrorMessage = "'[system(\"...\")]' requires a single string literal argument"    },
            { .attrName = "subsystem", .field = &ClassDecl::subsystemTypeName, .impliesArena = true, .impliesReflect = false, .argErrorMessage = "'[subsystem(\"...\")]' requires a single string literal argument" },
            { .attrName = "component", .field = &ClassDecl::componentTypeName, .impliesArena = true, .impliesReflect = true,  .argErrorMessage = "'[component(\"...\")]' requires a single string literal argument" },
        }};
        if(!matchedAttr){
            for(const ClassStringAttrDesc& entry : s_ClassStringAttrs){
                if(attr.name == entry.attrName){
                    if(attr.arguments.size() != 1u || attr.arguments[0].kind != TokenType::StringLiteral){
                        m_cursor.error(attr.line, attr.column, entry.argErrorMessage);
                        return nullptr;
                    }
                    decl->*(entry.field) = attr.arguments[0].text;
                    if(entry.impliesArena)
                        decl->isArenaOwner = true;
                    if(entry.impliesReflect)
                        decl->isReflect = true;
                    matchedAttr = true;
                    break;
                }
            }
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_Friend){
            if(isExtern || !decl->friendClasses.empty() || attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[friend(...)]' requires one list of peer class names on an authored class");
                return nullptr;
            }
            for(const ParsedAttributeArg& peer : attr.arguments){
                if(peer.kind != TokenType::Identifier || peer.text == decl->name || ContainsStringView(decl->friendClasses, peer.text)){
                    m_cursor.error(attr.line, attr.column, "'[friend(...)]' requires distinct peer class names");
                    return nullptr;
                }
                decl->friendClasses.push_back(peer.text);
            }
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_RecordAlign){
            u64 alignment = 0u;
            if(isExtern || decl->recordAlignment || attr.arguments.size() != 1u || attr.arguments[0].kind != TokenType::IntegerLiteral
                || !LiteralDecoder::TryParseUnsignedIntegerLiteral(attr.arguments[0].text, alignment)
                || !alignment || (alignment & (alignment - 1u)) || alignment > Limit<usize>::s_Max){
                m_cursor.error(attr.line, attr.column, "align requires one power-of-two alignment on an ordinary class");
                return nullptr;
            }
            decl->recordAlignment = static_cast<usize>(alignment);
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_GpuPipeline){
            if(isExtern || decl->isGpuPipeline || !attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[gpu_pipeline]' takes no arguments and may appear once on an authored class");
                return nullptr;
            }
            decl->isGpuPipeline = true;
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_MaterialConstant){
            if(isExtern || decl->isMaterialConstant || !attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[material_constant]' takes no arguments and may appear once on an authored class");
                return nullptr;
            }
            decl->isMaterialConstant = true;
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_MaterialMutable){
            if(isExtern || decl->isMaterialMutable || !attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[material_mutable]' takes no arguments and may appear once on an authored class");
                return nullptr;
            }
            decl->isMaterialMutable = true;
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_MaterialInterface){
            if(isExtern || decl->isMaterialInterface || !attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[material_interface]' takes no arguments and may appear once on an authored class");
                return nullptr;
            }
            decl->isMaterialInterface = true;
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_MaterialContext){
            if(isExtern || decl->isMaterialContext || !attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[material_context]' takes no arguments and may appear once on an authored class");
                return nullptr;
            }
            decl->isMaterialContext = true;
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_MaterialInstance){
            if(isExtern || decl->isMaterialInstance || !attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[material_instance]' takes no arguments and may appear once on an authored class");
                return nullptr;
            }
            decl->isMaterialInstance = true;
            matchedAttr = true;
        }
        if(!matchedAttr){
            m_cursor.error(attr.line, attr.column, "unsupported attribute on class; expected 'align(alignment)', 'friend(...)', 'serialize', 'reflect', 'arena', 'extensible', 'gpu_pipeline', 'material_constant', 'material_mutable', 'material_interface', 'material_context', 'material_instance', 'asset(\"...\")', 'system(\"...\")', 'subsystem(\"...\")', or 'component(\"...\")'");
            return nullptr;
        }
    }
    decl->cppExportName = extAttrs.cppExportName;
    decl->requiredHeader = extAttrs.cppRequiredHeader;
    decl->slangExportName = extAttrs.slangExportName;
    decl->slangRequiredHeader = extAttrs.slangRequiredHeader;
    decl->isSlangExtern = extAttrs.isSlangExtern;
    if(classCookAttrs.hasAnyCookAttr){
        MString cookErr(m_cursor.arena());
        u32 cookErrLine = span.line;
        u32 cookErrCol = span.column;
        if(!ShaderMetadataExtractor::ValidateCookAttributes(classCookAttrs, decl->isGpuPipeline, cookErr, cookErrLine, cookErrCol)){
            m_cursor.error(cookErrLine, cookErrCol, MStringView(cookErr.data(), cookErr.size()));
            return nullptr;
        }
        decl->shaderOptLevel = classCookAttrs.optLevel;
        decl->shaderCustomName = classCookAttrs.customName;
        decl->shaderDefines = Move(classCookAttrs.defines);
        decl->hasShaderOpt = classCookAttrs.hasOpt;
    }
    if(!isExtern){
        if(seenExplicitArena && (!decl->assetTypeName.empty() || !decl->systemTypeName.empty() || !decl->subsystemTypeName.empty() || !decl->componentTypeName.empty())){
            m_cursor.error(explicitArenaSpan.line, explicitArenaSpan.column, "'arena' attribute is prohibited on 'asset', 'system', 'subsystem', and 'component' classes; arena ownership is decided automatically by the adhd compiler");
            return nullptr;
        }
        if(seenExplicitReflect && (decl->isSerialize || !decl->assetTypeName.empty() || !decl->componentTypeName.empty())){
            m_cursor.error(explicitReflectSpan.line, explicitReflectSpan.column, "'reflect' attribute is prohibited on 'serialize', 'asset', and 'component' classes; reflection is decided automatically by the adhd compiler");
            return nullptr;
        }
    }

    if(m_cursor.check(TokenType::Less)){
        if(!m_typeParser.parseTemplateParamList(decl->templateParams))
            return nullptr;
    }

    if(!parseColonTypeList(decl->implementedInterfaces, "expected implemented interface name after ':'", true))
        return nullptr;

    if(decl->isGpuPipeline && (decl->isSerialize || decl->isReflect || decl->isArenaOwner || decl->isExtensible || decl->isMaterialConstant || decl->isMaterialMutable || decl->isMaterialInterface || decl->isMaterialContext || decl->isMaterialInstance || decl->recordAlignment || !decl->assetTypeName.empty() || !decl->systemTypeName.empty() || !decl->subsystemTypeName.empty() || !decl->componentTypeName.empty() || !decl->templateParams.empty() || !decl->implementedInterfaces.empty())){
        m_cursor.error(span.line, span.column, "'[gpu_pipeline]' cannot be combined with other class roles, templates, alignment, or base interfaces");
        return nullptr;
    }
    const u32 materialRoleCount =
        (decl->isMaterialConstant ? 1u : 0u)
        + (decl->isMaterialMutable ? 1u : 0u)
        + (decl->isMaterialInterface ? 1u : 0u);
    if(materialRoleCount > 1u){
        m_cursor.error(span.line, span.column, "'[material_constant]', '[material_mutable]', and '[material_interface]' are mutually exclusive");
        return nullptr;
    }
    if(materialRoleCount != 0u && (decl->isSerialize || decl->isReflect || decl->isArenaOwner || decl->isExtensible || decl->isGpuPipeline || decl->isMaterialContext || decl->isMaterialInstance || decl->recordAlignment || !decl->assetTypeName.empty() || !decl->systemTypeName.empty() || !decl->subsystemTypeName.empty() || !decl->componentTypeName.empty() || !decl->templateParams.empty() || !decl->implementedInterfaces.empty())){
        m_cursor.error(span.line, span.column, "material attributes cannot be combined with other class roles, templates, alignment, or base interfaces");
        return nullptr;
    }
    if(decl->isMaterialContext && decl->isMaterialInstance){
        m_cursor.error(span.line, span.column, "'[material_context]' and '[material_instance]' are mutually exclusive");
        return nullptr;
    }
    if((decl->isMaterialContext || decl->isMaterialInstance) && (decl->isSerialize || decl->isReflect || decl->isArenaOwner || decl->isExtensible || decl->isGpuPipeline || !decl->assetTypeName.empty() || !decl->systemTypeName.empty() || !decl->subsystemTypeName.empty() || !decl->componentTypeName.empty() || !decl->templateParams.empty() || !decl->implementedInterfaces.empty())){
        m_cursor.error(span.line, span.column, "'[material_context]' and '[material_instance]' cannot be combined with other class roles, templates, or base interfaces");
        return nullptr;
    }

    if(decl->recordAlignment && (decl->isArenaOwner || !decl->implementedInterfaces.empty() || !decl->subsystemTypeName.empty() || !decl->assetTypeName.empty() || !decl->componentTypeName.empty() || !decl->systemTypeName.empty())){
        m_cursor.error(span.line, span.column, "align is only supported on plain value records");
        return nullptr;
    }

    if(isExtern && m_cursor.match(TokenType::Semicolon))
        return decl;

    if(!m_cursor.expect(TokenType::LeftBrace, "expected '{' to start class body"))
        return nullptr;

    while(!m_cursor.check(TokenType::RightBrace) && !m_cursor.check(TokenType::EndOfFile)){
        if(!parseClassMember(*decl))
            return nullptr;
    }

    if(!m_cursor.expect(TokenType::RightBrace, "expected '}' to close class declaration"))
        return nullptr;
    while(m_cursor.match(TokenType::Semicolon)){}

    return decl;
}

void DeclParser::parseClassMethodQualifiers(MethodDecl& method){
    while(m_cursor.check(TokenType::Identifier)){
        b8 matched = false;
        for(const MethodQualifierInfo& entry : KeywordSemantics::MethodQualifiers()){
            if(!m_cursor.matchIdentifier(entry.keyword))
                continue;
            b8& flag = (entry.kind == MethodQualifierKind::Const) ? method.isConst : method.isOverride;
            if(flag)
                m_cursor.error(entry.duplicateErrorMessage);
            flag = true;
            matched = true;
            break;
        }
        if(!matched)
            break;
    }
}

b8 DeclParser::parseClassMemberCallableBody(const ClassDecl& ownerClass, MethodDecl& method, const MStringView missingTerminatorMessage){
    (void)ownerClass;
    if(m_cursor.check(TokenType::LeftBrace)){
        if(method.isExtern){
            m_cursor.error(method.span.line, method.span.column, "'extern' methods cannot define a body");
            return false;
        }
        method.hasBody = true;
        return m_stmtParser.parseBlockStatements(method.body);
    }
    return m_cursor.expect(TokenType::Semicolon, missingTerminatorMessage);
}

b8 DeclParser::parseDestructorEmptyParams(const MStringView missingLeftParenMessage){
    if(!m_cursor.expect(TokenType::LeftParen, missingLeftParenMessage))
        return false;
    return m_cursor.expect(TokenType::RightParen, "destructor cannot take parameters");
}

b8 DeclParser::parseConstructorParamsAndRejectInitList(MethodDecl& method){
    if(!m_typeParser.parseParamList(method.params, method.isExtern, method.isExtern, &method.minArgCount, &method.hasDefaultArgs, &method.isVariadic))
        return false;
    if(m_cursor.check(TokenType::Colon)){
        m_cursor.error("C++ constructor initializer lists (': member(...)') are prohibited in adhd; initialize 'this.member' inside the constructor body");
        return false;
    }
    return true;
}

b8 DeclParser::parseMethodParamsAndValidateArity(MethodDecl& method, const SourceSpan span){
    if(!m_typeParser.parseParamList(method.params, method.isExtern, method.isExtern, &method.minArgCount, &method.hasDefaultArgs, &method.isVariadic))
        return false;
    if(method.isOperator){
        MStringView opErr;
        if(!OperatorSemantics::ValidateMemberOperatorArity(method.name, method.params.size(), opErr)){
            m_cursor.error(span.line, span.column, opErr);
            return false;
        }
    }
    return true;
}

b8 DeclParser::parseClassMethodOrOperatorTail(
    ClassDecl& classDecl,
    const AccessSpecifier::Enum access,
    const b8 isStatic,
    const b8 isExtern,
    TypeRef* returnType,
    const MStringView name,
    const b8 isOperator,
    MVector<TemplateParamDecl>&& templateParams,
    const Span<const ParsedAttribute> attributes,
    const SourceSpan span,
    const MStringView missingTerminatorMessage
){
    MethodDecl* method = AllocateAstNode<MethodDecl>(m_cursor.arena());
    method->access = access;
    method->ownerClassName = classDecl.name;
    method->templateParams = Move(templateParams);
    method->returnType = returnType;
    method->returnsReference = (returnType && returnType->refMode != ParamPassingMode::None);
    method->name = name;
    method->isOperator = isOperator;
    method->isStatic = isStatic;
    method->isImported = classDecl.isImported || isExtern;
    method->isExtern = isExtern;
    method->allowsCppUnwind = isExtern;
    method->span = span;

    const b8 allowPipelineStageAttrs = classDecl.isGpuPipeline && !isExtern && !isStatic && !isOperator && access == AccessSpecifier::Public;
    if(!applyCallableAttributes(attributes, *method, false, allowPipelineStageAttrs))
        return false;
    method->isSlangExtern = method->isSlangExtern || classDecl.isSlangExtern;
    method->isCppExternMember = classDecl.isCppExtern();
    if(method->requiredHeader.empty())
        method->requiredHeader = classDecl.requiredHeader;
    if(method->slangRequiredHeader.empty())
        method->slangRequiredHeader = classDecl.slangRequiredHeader;
    if(method->isReflect){
        if(access == AccessSpecifier::Public){
            m_cursor.error(span.line, span.column, "'reflect' attribute is prohibited on 'public' methods; public methods in reflected classes are reflected automatically");
            return false;
        }
        classDecl.isReflect = true;
    }
    if(!parseMethodParamsAndValidateArity(*method, span))
        return false;

    parseClassMethodQualifiers(*method);
    if(!parseClassMemberCallableBody(classDecl, *method, missingTerminatorMessage))
        return false;

    classDecl.methods.push_back(method);
    return true;
}

b8 DeclParser::parseClassMember(ClassDecl& classDecl){
    MVector<ParsedAttribute> attributes(m_cursor.arena());
    if(!AttributeParser::ParseOptionalList(m_cursor, attributes))
        return false;

    const SourceSpan span{m_cursor.current().line, m_cursor.current().column, m_cursor.current().fileIndex};

    AccessSpecifier::Enum access = AccessSpecifier::None;
    if(m_cursor.check(TokenType::Identifier)){
        access = KeywordSemantics::ParseAccessSpecifierKeyword(m_cursor.current().text);
        if(access != AccessSpecifier::None)
            m_cursor.advance();
    }

    if(access != AccessSpecifier::None && m_cursor.check(TokenType::Colon)){
        m_cursor.error("C++-style 'public:' section labels are prohibited in adhd; write the access specifier on each member");
        return false;
    }

    const b8 isMemberStatic = classDecl.isExtern && m_cursor.matchIdentifier(KeywordSemantics::s_Static);
    const b8 isMemberExtern = classDecl.isExtern;
    if(classDecl.isExtern && m_cursor.checkIdentifier(KeywordSemantics::s_Extern)){
        m_cursor.error("redundant 'extern' keyword is prohibited on members inside an 'extern class'");
        return false;
    }

    if(m_cursor.check(TokenType::Identifier)){
        const MStringView prohibitedErr = KeywordSemantics::FindProhibitedMemberKeywordError(m_cursor.current().text, false);
        if(!prohibitedErr.empty()){
            m_cursor.error(prohibitedErr);
            return false;
        }
    }
    if(m_cursor.check(TokenType::Identifier) && KeywordSemantics::IsNestedTypeKeyword(m_cursor.current().text, true)){
        m_cursor.error("nested type declarations inside a class are prohibited in adhd");
        return false;
    }
    if(access == AccessSpecifier::None){
        if(classDecl.isExtern)
            access = AccessSpecifier::Public;
        else{
            m_cursor.error("every class member in adhd must explicitly specify 'public', 'private', or 'protected'");
            return false;
        }
    }

    if(!isMemberStatic && m_cursor.match(TokenType::Tilde)){
        if(!m_cursor.checkIdentifier(classDecl.name)){
            m_cursor.errorExpected("expected class name after '~' for destructor");
            return false;
        }
        m_cursor.advance();

        MethodDecl* dtor = AllocateAstNode<MethodDecl>(m_cursor.arena());
        dtor->access = access;
        dtor->isImported = classDecl.isImported || isMemberExtern;
        dtor->isExtern = isMemberExtern;
        dtor->allowsCppUnwind = isMemberExtern;
        dtor->span = span;

        if(!applyCallableAttributes(attributes, *dtor))
            return false;
        dtor->isSlangExtern = dtor->isSlangExtern || classDecl.isSlangExtern;
        dtor->isCppExternMember = classDecl.isCppExtern();
        if(dtor->requiredHeader.empty())
            dtor->requiredHeader = classDecl.requiredHeader;
        if(dtor->slangRequiredHeader.empty())
            dtor->slangRequiredHeader = classDecl.slangRequiredHeader;
        if(!initializeDestructorDecl(*dtor, classDecl.name, "expected '(' for destructor"))
            return false;
        if(!parseClassMemberCallableBody(classDecl, *dtor, "expected '{' or ';' after destructor declaration"))
            return false;

        classDecl.methods.push_back(dtor);
        return true;
    }

    if(!isMemberStatic && m_cursor.checkIdentifier(classDecl.name)){
        const ParserCursor::Checkpoint cp = m_cursor.save();
        m_cursor.advance();
        if(m_cursor.check(TokenType::LeftParen)){
            MethodDecl* ctor = AllocateAstNode<MethodDecl>(m_cursor.arena());
            ctor->access = access;
            ctor->isImported = classDecl.isImported || isMemberExtern;
            ctor->isExtern = isMemberExtern;
            ctor->allowsCppUnwind = isMemberExtern;
            ctor->span = span;

            if(!applyCallableAttributes(attributes, *ctor))
                return false;
            ctor->isSlangExtern = ctor->isSlangExtern || classDecl.isSlangExtern;
            ctor->isCppExternMember = classDecl.isCppExtern();
            if(ctor->requiredHeader.empty())
                ctor->requiredHeader = classDecl.requiredHeader;
            if(ctor->slangRequiredHeader.empty())
                ctor->slangRequiredHeader = classDecl.slangRequiredHeader;
            if(!initializeConstructorDecl(*ctor, classDecl.name))
                return false;
            if(!parseClassMemberCallableBody(classDecl, *ctor, "expected '{' or ';' after constructor declaration"))
                return false;

            classDecl.methods.push_back(ctor);
            return true;
        }
        m_cursor.restore(cp);
    }

    if(m_cursor.checkIdentifier(KeywordSemantics::s_Operator)){
        m_cursor.error("implicit type-conversion operators are prohibited in adhd; use 'cast<T>(x)' or an explicit named method");
        return false;
    }

    TypeRef* memberType = m_typeParser.parseType(true, isMemberExtern);
    if(!memberType)
        return false;

    if(m_cursor.matchIdentifier(KeywordSemantics::s_Operator)){
        MStringView opName;
        if(!parseOperatorName(opName))
            return false;

        MVector<TemplateParamDecl> emptyTemplateParams(m_cursor.arena());
        return parseClassMethodOrOperatorTail(classDecl, access, isMemberStatic, isMemberExtern, memberType, opName, true, Move(emptyTemplateParams), attributes, span, "expected '{' or ';' after operator declaration");
    }

    if(!m_cursor.check(TokenType::Identifier)){
        m_cursor.errorExpected("expected member name");
        return false;
    }

    const MStringView memberName = m_cursor.current().text;
    m_cursor.advance();

    if(m_cursor.check(TokenType::Colon)){
        m_cursor.error("C-style bitfields are prohibited in adhd; use 'flag<SizeType> Name'");
        return false;
    }
    if(m_cursor.check(TokenType::LeftBracket)){
        m_cursor.error(s_ProhibitedCStyleArrayError);
        return false;
    }

    MVector<TemplateParamDecl> methodTemplateParams(m_cursor.arena());
    if(m_cursor.check(TokenType::Less)){
        if(!m_typeParser.parseTemplateParamList(methodTemplateParams))
            return false;
        if(!m_cursor.check(TokenType::LeftParen)){
            m_cursor.error("data members cannot be templated");
            return false;
        }
    }

    if(m_cursor.check(TokenType::LeftParen)){
        const ParserCursor::Checkpoint cp = m_cursor.save();
        m_cursor.advance();
        b8 isMethodSig = m_cursor.check(TokenType::RightParen);
        if(!isMethodSig){
            if(m_cursor.check(TokenType::LeftBracket)){
                MVector<ParsedAttribute> speculativeAttrs(m_cursor.arena());
                (void)AttributeParser::ParseOptionalList(m_cursor, speculativeAttrs);
            }
            isMethodSig = MatchParamPassingMode(m_cursor) != ParamPassingMode::None
                || (isMemberExtern && m_cursor.check(TokenType::Dot));
        }
        if(!isMethodSig && m_cursor.check(TokenType::Identifier)){
            if(!KeywordSemantics::FindProhibitedTypeKeywordError(m_cursor.current().text).empty()){
                isMethodSig = true;
            }
            else{
                TypeRef* maybeParamType = m_typeParser.parseType(false, isMemberExtern);
                if(maybeParamType && !m_typeParser.hasPendingRightAngles() && m_cursor.check(TokenType::Identifier))
                    isMethodSig = true;
                else if(!maybeParamType && (m_cursor.check(TokenType::Star) || m_cursor.check(TokenType::Ampersand))){
                    while(m_cursor.check(TokenType::Star) || m_cursor.check(TokenType::Ampersand))
                        m_cursor.advance();
                    if(m_cursor.check(TokenType::Identifier))
                        isMethodSig = true;
                }
                m_typeParser.resetPendingRightAngles();
            }
        }
        m_cursor.restore(cp);

        if(isMethodSig)
            return parseClassMethodOrOperatorTail(classDecl, access, isMemberStatic, isMemberExtern, memberType, memberName, false, Move(methodTemplateParams), attributes, span, "expected '{' or ';' after method declaration");
    }

    FieldDecl* field = AllocateAstNode<FieldDecl>(m_cursor.arena());
    field->access = access;
    field->type = memberType;
    field->name = memberName;
    field->span = span;
    field->originalIndex = classDecl.fields.size();
    field->isStatic = isMemberStatic;

    for(const ParsedAttribute& attr : attributes){
        b8 matchedAttr = false;
        struct FieldAttrDesc{
            MStringView attrName;
            b8 FieldDecl::* field;
            b8 impliesClassReflect;
        };
        static constexpr Array<FieldAttrDesc, 2> s_FieldAttrs = {{
            { .attrName = "transient", .field = &FieldDecl::isTransient, .impliesClassReflect = false },
            { .attrName = "reflect",   .field = &FieldDecl::isReflect,   .impliesClassReflect = true  },
        }};
        if(attr.arguments.empty()){
            for(const FieldAttrDesc& entry : s_FieldAttrs){
                if(attr.name == entry.attrName){
                    field->*(entry.field) = true;
                    if(entry.impliesClassReflect)
                        classDecl.isReflect = true;
                    matchedAttr = true;
                    break;
                }
            }
        }
        if(!matchedAttr && !isMemberStatic && attr.arguments.empty() && attr.name == KeywordSemantics::s_GloballyCoherent){
            field->isGloballyCoherent = true;
            matchedAttr = true;
        }
        if(!matchedAttr){
            const char* ioErr = nullptr;
            if(TryParseShaderIoAttribute(attr, !isMemberStatic, field->shaderSemantic, field->vkLocationText, field->hasVkLocation, field->shaderInterpolationMask, field->isRowMajor, ioErr)){
                matchedAttr = true;
            }
            else if(ioErr){
                m_cursor.error(attr.line, attr.column, ioErr);
                return false;
            }
        }
        if(!matchedAttr){
            m_cursor.error(attr.line, attr.column, "unsupported attribute on field; expected 'transient', 'reflect', 'semantic(\"...\")', 'vk_location(...)', 'row_major', 'globallycoherent', or interpolation qualifier");
            return false;
        }
    }
    if((!field->shaderSemantic.empty() || field->hasVkLocation || field->isRowMajor || field->isGloballyCoherent || field->shaderInterpolationMask != 0u) && (field->isReflect || field->isTransient)){
        m_cursor.error(span.line, span.column, "shader field attributes ('semantic', 'vk_location', 'row_major', 'globallycoherent', interpolation qualifiers) cannot be combined with 'reflect' or 'transient'");
        return false;
    }
    if(field->isReflect && field->access == AccessSpecifier::Public){
        m_cursor.error(span.line, span.column, "'reflect' attribute is prohibited on 'public' fields; public fields in reflected classes are reflected automatically");
        return false;
    }
    if(field->isReflect && field->isTransient){
        m_cursor.error(span.line, span.column, "'reflect' and 'transient' attributes cannot be combined on the same field");
        return false;
    }

    if(m_cursor.match(TokenType::Equal)){
        field->defaultExpr = m_exprParser.parseExpression();
        if(!field->defaultExpr)
            return false;
    }
    else if(m_cursor.check(TokenType::LeftParen)){
        field->hasCtorInit = true;
        if(!m_exprParser.parseArgumentList(field->ctorArgs))
            return false;
    }

    if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after field declaration"))
        return false;

    classDecl.fields.push_back(field);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


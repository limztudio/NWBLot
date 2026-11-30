// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/metascript/adhd/ast/keyword_semantics.h>

#include <core/metascript/adhd/ast/operator_semantics.h>
#include <core/metascript/adhd/sema/symbol_table.h>
#include <core/metascript/adhd/shader_metadata.h>

#include "decl_parser.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 DeclParser::parseCallableOwnerOrTemplateHeader(const b8 failOnInvalidTemplateParams, MVector<MStringView>& outOwnerTemplateParams, MVector<TemplateParamDecl>& outOwnerTemplateParamDecls, MVector<TemplateParamDecl>& outTemplateParams){
    if(!m_cursor.check(TokenType::Less))
        return true;

    const ParserCursor::Checkpoint cp = m_cursor.save();
    MVector<TypeArg> ownerTypeArgs(m_cursor.arena());
    if(m_typeParser.parseTypeArgList(ownerTypeArgs) && !m_typeParser.hasPendingRightAngles() && m_cursor.check(TokenType::ColonColon)){
        for(const TypeArg& arg : ownerTypeArgs){
            if(arg.type && arg.type->refMode == ParamPassingMode::None && arg.type->templateArgs.empty() && !arg.type->isFuncType)
                outOwnerTemplateParams.push_back(arg.type->name);
            else
                outOwnerTemplateParams.push_back(arg.constantText);
        }
        return true;
    }

    m_cursor.restore(cp);
    m_typeParser.resetPendingRightAngles();
    MVector<TemplateParamDecl> parsedTemplateParams(m_cursor.arena());
    if(!m_typeParser.parseTemplateParamList(parsedTemplateParams))
        return !failOnInvalidTemplateParams;

    if(m_cursor.check(TokenType::ColonColon)){
        for(const TemplateParamDecl& tp : parsedTemplateParams)
            outOwnerTemplateParams.push_back(tp.name);
        outOwnerTemplateParamDecls = Move(parsedTemplateParams);
    }
    else{
        outTemplateParams = Move(parsedTemplateParams);
    }
    return true;
}

MethodDecl* DeclParser::parseFreeOrOutOfLineCallable(const SourceSpan span, const Span<const ParsedAttribute> attributes, const b8 isExtern, const b8 isImported){
    MethodDecl* decl = AllocateAstNode<MethodDecl>(m_cursor.arena());
    decl->span = span;
    decl->isImported = isImported || isExtern;
    decl->isExtern = isExtern;
    decl->allowsCppUnwind = isExtern;

    if(!applyCallableAttributes(attributes, *decl, !isExtern))
        return nullptr;

    if(!isExtern && m_cursor.check(TokenType::Identifier)){
        const TokenType::Enum nextType = m_cursor.peekNextToken().type;
        if(nextType == TokenType::ColonColon || nextType == TokenType::Less){
            const ParserCursor::Checkpoint cp = m_cursor.save();
            const MStringView maybeClass = m_cursor.current().text;
            m_cursor.advance();

            MVector<MStringView> parsedOwnerTemplateParams(m_cursor.arena());
            MVector<TemplateParamDecl> parsedOwnerTemplateParamDecls(m_cursor.arena());
            MVector<TemplateParamDecl> ignoredLookaheadTemplateParams(m_cursor.arena());
            if(parseCallableOwnerOrTemplateHeader(false, parsedOwnerTemplateParams, parsedOwnerTemplateParamDecls, ignoredLookaheadTemplateParams) && m_cursor.match(TokenType::ColonColon)){
                if(m_cursor.match(TokenType::Tilde)){
                    if(!m_cursor.checkIdentifier(maybeClass)){
                        m_cursor.errorExpected("expected class name after '~' in out-of-line destructor");
                        return nullptr;
                    }
                    m_cursor.advance();
                    if(!initializeDestructorDecl(*decl, maybeClass, "expected '(' in out-of-line destructor", &parsedOwnerTemplateParams, &parsedOwnerTemplateParamDecls))
                        return nullptr;
                    decl->hasBody = true;
                    if(!m_stmtParser.parseBlockStatements(decl->body))
                        return nullptr;
                    return decl;
                }

                if(m_cursor.checkIdentifier(maybeClass)){
                    m_cursor.advance();
                    if(!initializeConstructorDecl(*decl, maybeClass, &parsedOwnerTemplateParams, &parsedOwnerTemplateParamDecls))
                        return nullptr;
                    decl->hasBody = true;
                    if(!m_stmtParser.parseBlockStatements(decl->body))
                        return nullptr;
                    return decl;
                }
            }
            m_cursor.restore(cp);
            m_typeParser.resetPendingRightAngles();
        }
    }

    decl->returnType = m_typeParser.parseType(true, isExtern);
    if(!decl->returnType)
        return nullptr;
    decl->returnsReference = (decl->returnType->refMode != ParamPassingMode::None);

    if(m_cursor.checkIdentifier(KeywordSemantics::s_Operator)){
        m_cursor.error("free operator overloads are prohibited in adhd; overload operators as instance member methods on a class");
        return nullptr;
    }

    if(!m_cursor.check(TokenType::Identifier)){
        m_cursor.errorExpected("expected function or class name");
        return nullptr;
    }

    const MStringView firstName = m_cursor.current().text;
    m_cursor.advance();

    MVector<MStringView> parsedOwnerTemplateParams(m_cursor.arena());
    MVector<TemplateParamDecl> parsedOwnerTemplateParamDecls(m_cursor.arena());
    if(!parseCallableOwnerOrTemplateHeader(true, parsedOwnerTemplateParams, parsedOwnerTemplateParamDecls, decl->templateParams))
        return nullptr;

    if(m_cursor.match(TokenType::ColonColon)){
        decl->ownerClassName = firstName;
        decl->ownerTemplateParams = Move(parsedOwnerTemplateParams);
        decl->ownerTemplateParamDecls = Move(parsedOwnerTemplateParamDecls);
        if(!parseMethodOrOperatorName(decl->name, decl->isOperator, "expected method name after '::'"))
            return nullptr;
        if(!decl->isOperator && m_cursor.check(TokenType::Less)){
            if(!m_typeParser.parseTemplateParamList(decl->templateParams))
                return nullptr;
        }
    }
    else{
        decl->name = firstName;
    }

    if(!decl->ownerClassName.empty() && (!decl->shaderStage.empty() || decl->isGpuKernel || decl->hasNumThreads || !decl->outputTopology.empty() || decl->isEarlyDepthStencil || !decl->returnSemantic.empty() || !decl->shaderRequireCapabilities.empty())){
        m_cursor.error(span.line, span.column, "shader stage attributes are only permitted on free functions");
        return nullptr;
    }

    if(!m_cursor.check(TokenType::LeftParen)){
        m_cursor.error(span.line, span.column, "mutable global variables are prohibited in adhd; use 'const' for compile-time constants");
        return nullptr;
    }

    if(!parseMethodParamsAndValidateArity(*decl, span))
        return nullptr;

    if(decl->ownerClassName.empty()){
        if(decl->isReflect){
            m_cursor.error(span.line, span.column, "'reflect' attribute is only permitted on non-public class methods, not free functions");
            return nullptr;
        }
        if(m_cursor.check(TokenType::Identifier) && KeywordSemantics::IsMethodQualifierKeyword(m_cursor.current().text)){
            m_cursor.error(span.line, span.column, "'const' and 'override' qualifiers are only permitted on class methods, not free functions");
            return nullptr;
        }
    }
    else{
        parseClassMethodQualifiers(*decl);
    }

    if(m_cursor.check(TokenType::LeftBrace)){
        if(decl->isExtern){
            m_cursor.error(span.line, span.column, "'extern' function declarations cannot define a body");
            return nullptr;
        }
        decl->hasBody = true;
        if(!m_stmtParser.parseBlockStatements(decl->body))
            return nullptr;
    }
    else if(!decl->ownerClassName.empty()){
        m_cursor.error(span.line, span.column, isExtern
            ? "out-of-line method declarations cannot be marked 'extern'"
            : "out-of-line method definition must have a '{ ... }' body");
        return nullptr;
    }
    else if(!m_cursor.expect(TokenType::Semicolon, "expected '{' or ';' after function declaration"))
        return nullptr;

    return decl;
}

b8 DeclParser::applyCallableAttributes(const Span<const ParsedAttribute> attributes, MethodDecl& decl, const b8 allowShaderAttributes){
    const auto isValidOutputTopology = [](const MStringView topo)noexcept{
        return topo == "triangle" || topo == "line" || topo == "point";
    };

    ExternBindingAttrs extAttrs;
    ShaderCookAttrs shaderCookAttrs(m_cursor.arena());
    for(const ParsedAttribute& attr : attributes){
        b8 matchedAttr = false;
        if(!tryParseExternAttribute(attr, extAttrs, decl.isExtern, matchedAttr))
            return false;
        if(matchedAttr){
            if(!extAttrs.cppExportName.empty())
                decl.cppExportName = extAttrs.cppExportName;
            if(!extAttrs.cppRequiredHeader.empty())
                decl.requiredHeader = extAttrs.cppRequiredHeader;
            if(!extAttrs.slangExportName.empty())
                decl.slangExportName = extAttrs.slangExportName;
            if(!extAttrs.slangRequiredHeader.empty())
                decl.slangRequiredHeader = extAttrs.slangRequiredHeader;
            if(extAttrs.isSlangExtern)
                decl.isSlangExtern = true;
        }
        if(!matchedAttr && ShaderMetadataExtractor::IsShaderCookAttributeName(attr.name)){
            MString cookErr(m_cursor.arena());
            if(!ShaderMetadataExtractor::TryParseCookAttribute(attr, shaderCookAttrs, m_cursor.arena(), cookErr, matchedAttr)){
                m_cursor.error(attr.line, attr.column, MStringView(cookErr.data(), cookErr.size()));
                return false;
            }
        }
        if(attr.name == KeywordSemantics::s_CppExplicitBool || attr.name == KeywordSemantics::s_CppTakeAssignment){
            b8& enabled = attr.name == KeywordSemantics::s_CppExplicitBool ? decl.exportsExplicitBool : decl.exportsTakingAssignment;
            if(enabled || !attr.arguments.empty() || decl.isExtern){
                m_cursor.error(attr.line, attr.column, "a C++ operator export takes no arguments and may appear once on an ADHD instance method");
                return false;
            }
            enabled = true;
            matchedAttr = true;
        }
        if(attr.name == KeywordSemantics::s_CppRvalueOverload){
            if(decl.exportsRvalueOverload || !attr.arguments.empty() || decl.isExtern){
                m_cursor.error(attr.line, attr.column, "'[cpp_rvalue_overload]' takes no arguments and may appear once on an ADHD instance method");
                return false;
            }
            decl.exportsRvalueOverload = true;
            matchedAttr = true;
        }
        if(attr.name == KeywordSemantics::s_OwnerResult){
            if(decl.returnsFromOwnerArena || !attr.arguments.empty() || decl.isExtern){
                m_cursor.error(attr.line, attr.column, "'[owner_result]' takes no arguments and may appear once on a class method");
                return false;
            }
            decl.returnsFromOwnerArena = true;
            matchedAttr = true;
        }
        if(attr.name == KeywordSemantics::s_Shader){
            if(!allowShaderAttributes || decl.isExtern){
                m_cursor.error(attr.line, attr.column, "'[shader(...)]' is only permitted on authored free shader functions");
                return false;
            }
            if(decl.isGpuKernel || !decl.shaderStage.empty()){
                m_cursor.error(attr.line, attr.column, "'[shader(...)]' cannot be duplicated or combined with '[gpu_kernel]'");
                return false;
            }
            if(attr.arguments.size() != 1u || attr.arguments[0].kind != TokenType::StringLiteral || !SymbolTable::IsValidShaderStageName(attr.arguments[0].text)){
                m_cursor.error(attr.line, attr.column, "'[shader(\"...\")]' expects one stage name (e.g. \"compute\", \"vertex\", \"fragment\", \"mesh\")");
                return false;
            }
            decl.shaderStage = attr.arguments[0].text;
            matchedAttr = true;
        }
        if(attr.name == KeywordSemantics::s_GpuKernel){
            if(!allowShaderAttributes || decl.isExtern){
                m_cursor.error(attr.line, attr.column, "'[gpu_kernel]' is only permitted on authored free functions");
                return false;
            }
            if(decl.isGpuKernel || !decl.shaderStage.empty() || decl.hasNumThreads){
                m_cursor.error(attr.line, attr.column, "'[gpu_kernel]' cannot be duplicated or combined with '[shader(...)]' or '[numthreads(...)]'");
                return false;
            }
            if(attr.arguments.size() > 3u){
                m_cursor.error(attr.line, attr.column, "'[gpu_kernel]' accepts at most 3 threadgroup dimensions");
                return false;
            }
            decl.numThreads[0] = "64";
            decl.numThreads[1] = "1";
            decl.numThreads[2] = "1";
            for(usize i = 0u; i < attr.arguments.size(); ++i){
                if(attr.arguments[i].kind != TokenType::IntegerLiteral && attr.arguments[i].kind != TokenType::Identifier){
                    m_cursor.error(attr.line, attr.column, "'[gpu_kernel(...)]' expects integer or identifier threadgroup dimensions");
                    return false;
                }
                decl.numThreads[i] = attr.arguments[i].text;
            }
            decl.gpuKernelDim = attr.arguments.size() == 2u ? 2u : (attr.arguments.size() == 3u ? 3u : 1u);
            decl.isGpuKernel = true;
            decl.hasNumThreads = true;
            decl.shaderStage = "compute";
            matchedAttr = true;
        }
        if(attr.name == KeywordSemantics::s_NumThreads){
            if(!allowShaderAttributes || decl.isExtern){
                m_cursor.error(attr.line, attr.column, "'[numthreads(...)]' is only permitted on authored free shader functions");
                return false;
            }
            if(decl.isGpuKernel){
                m_cursor.error(attr.line, attr.column, "'[numthreads(...)]' cannot be combined with '[gpu_kernel]'");
                return false;
            }
            if(attr.arguments.size() != 3u){
                m_cursor.error(attr.line, attr.column, "'[numthreads(x, y, z)]' expects three integer or identifier arguments");
                return false;
            }
            for(usize i = 0u; i < 3u; ++i){
                if(attr.arguments[i].kind != TokenType::IntegerLiteral && attr.arguments[i].kind != TokenType::Identifier){
                    m_cursor.error(attr.line, attr.column, "'[numthreads(x, y, z)]' expects integer or identifier threadgroup dimensions");
                    return false;
                }
                decl.numThreads[i] = attr.arguments[i].text;
            }
            decl.hasNumThreads = true;
            matchedAttr = true;
        }
        if(attr.name == KeywordSemantics::s_OutputTopology){
            if(!allowShaderAttributes || decl.isExtern){
                m_cursor.error(attr.line, attr.column, "'[outputtopology(...)]' is only permitted on authored free shader functions");
                return false;
            }
            if(attr.arguments.size() != 1u || attr.arguments[0].kind != TokenType::StringLiteral || !isValidOutputTopology(attr.arguments[0].text)){
                m_cursor.error(attr.line, attr.column, "'[outputtopology(\"...\")]' expects \"triangle\", \"line\", or \"point\"");
                return false;
            }
            decl.outputTopology = attr.arguments[0].text;
            matchedAttr = true;
        }
        if(attr.name == KeywordSemantics::s_EarlyDepthStencil){
            if(!allowShaderAttributes || decl.isExtern || !attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[earlydepthstencil]' takes no arguments and is only permitted on authored free shader functions");
                return false;
            }
            decl.isEarlyDepthStencil = true;
            matchedAttr = true;
        }
        if(attr.name == KeywordSemantics::s_ReturnSemantic){
            if(!allowShaderAttributes || decl.isExtern || attr.arguments.size() != 1u || attr.arguments[0].kind != TokenType::StringLiteral || attr.arguments[0].text.empty()){
                m_cursor.error(attr.line, attr.column, "'[return_semantic(\"...\")]' expects one non-empty string literal argument on authored free shader functions");
                return false;
            }
            decl.returnSemantic = attr.arguments[0].text;
            matchedAttr = true;
        }
        if(attr.name == KeywordSemantics::s_Require){
            if(!allowShaderAttributes || decl.isExtern || attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[require(...)]' expects one or more capability identifiers on authored free shader functions");
                return false;
            }
            for(const ParsedAttributeArg& capArg : attr.arguments){
                if(capArg.kind != TokenType::Identifier || capArg.text.empty()){
                    m_cursor.error(attr.line, attr.column, "'[require(...)]' arguments must be capability identifiers");
                    return false;
                }
                decl.shaderRequireCapabilities.push_back(capArg.text);
            }
            matchedAttr = true;
        }
#define NWB_ADHD_EXPORT_CALLABLE_ATTRIBUTE(attrName, declField) \
        if(!matchedAttr && attr.name == attrName && attr.arguments.empty()){ \
            decl.declField = true; \
            matchedAttr = true; \
        }
#include "../export_keywords.h"
#undef NWB_ADHD_EXPORT_CALLABLE_ATTRIBUTE
        if(!matchedAttr){
            MStringView prohibitedErr;
#define NWB_ADHD_EXPORT_PROHIBITED_CALLABLE_ATTRIBUTE(attrName, errorMessage) \
            if(attr.name == attrName) prohibitedErr = errorMessage;
#include "../export_keywords.h"
#undef NWB_ADHD_EXPORT_PROHIBITED_CALLABLE_ATTRIBUTE
            if(!prohibitedErr.empty())
                m_cursor.error(attr.line, attr.column, prohibitedErr);
            else
                m_cursor.error(attr.line, attr.column, "unsupported attribute on callable");
            return false;
        }
    }

    if(shaderCookAttrs.hasAnyCookAttr){
        shaderCookAttrs.stage = decl.shaderStage;
        MString cookErr(m_cursor.arena());
        u32 cookErrLine = decl.span.line;
        u32 cookErrCol = decl.span.column;
        if(!ShaderMetadataExtractor::ValidateCookAttributes(shaderCookAttrs, !decl.shaderStage.empty(), decl.isGpuKernel, cookErr, cookErrLine, cookErrCol)){
            m_cursor.error(cookErrLine, cookErrCol, MStringView(cookErr.data(), cookErr.size()));
            return false;
        }
        decl.shaderOptLevel = shaderCookAttrs.optLevel;
        decl.shaderCustomName = shaderCookAttrs.customName;
        decl.shaderDefines = Move(shaderCookAttrs.defines);
        decl.shaderRayQuery = shaderCookAttrs.rayQuery;
        decl.shaderEmitMeshComputeShadow = shaderCookAttrs.emitMeshComputeShadow;
        decl.hasShaderOpt = shaderCookAttrs.hasOpt;
        decl.hasShaderEmitMeshComputeShadow = shaderCookAttrs.hasEmitMeshComputeShadow;
    }
    return true;
}

b8 DeclParser::parseOperatorName(MStringView& outOpName){
    const MStringView prohibitedOverloadErr = OperatorSemantics::FindProhibitedOperatorOverloadError(m_cursor.current().type);
    if(!prohibitedOverloadErr.empty()){
        m_cursor.error(prohibitedOverloadErr);
        return false;
    }

    TokenType::Enum closeBracket = TokenType::EndOfFile;
    MStringView bracketSym;
    MStringView missingCloseErr;
    if(OperatorSemantics::TryGetBracketOperator(m_cursor.current().type, closeBracket, bracketSym, missingCloseErr)){
        m_cursor.advance();
        if(!m_cursor.expect(closeBracket, missingCloseErr))
            return false;
        outOpName = bracketSym;
        return true;
    }

    const Token tok = m_cursor.current();
    if(OperatorSemantics::IsOverloadableOperatorToken(tok.type)){
        outOpName = tok.text;
        m_cursor.advance();
        return true;
    }
    m_cursor.error("unsupported operator overload in adhd");
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


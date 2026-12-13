// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "codegen_common.h"

#include "../sema/declaration_dependency_analyzer.h"
#include "../sema/symbol_table.h"
#include "../sema/type_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void SplitNamespacePath(const MStringView namespacePath, MVector<MStringView>& outSegments){
    outSegments.clear();
    if(namespacePath.empty())
        return;

    constexpr MStringView s_Sep = ContractSemantics::s_CppScopeSeparator;
    usize segStart = 0u;
    while(segStart < namespacePath.size()){
        const usize sepPos = namespacePath.find(s_Sep, segStart);
        if(sepPos == MStringView::npos){
            const MStringView seg = namespacePath.substr(segStart);
            if(!seg.empty())
                outSegments.push_back(seg);
            break;
        }
        const MStringView seg = namespacePath.substr(segStart, sepPos - segStart);
        if(!seg.empty())
            outSegments.push_back(seg);
        segStart = sepPos + s_Sep.size();
    }
}

void AppendEscapedLineDirectivePath(MString& out, const AStringView path){
    for(const MChar ch : path){
        if(ch == '\\')
            out.push_back('/');
        else if(ch == '"')
            out.append("\\\"");
        else if(ch != '\r' && ch != '\n')
            out.push_back(ch);
    }
}

MString DeriveGeneratedOutputName(const MStringView virtualFilePath, const MStringView suffix, MetaArena& arena){
    const MStringView base = ExtractAdhdFileStem(virtualFilePath);
    MString out(arena);
    if(base.empty())
        out.append(ContractSemantics::s_FallbackModuleStem.data(), ContractSemantics::s_FallbackModuleStem.size());
    else
        out.append(base.data(), base.size());
    out.append(suffix.data(), suffix.size());
    return out;
}

void LineDirectiveTracker::advancePhysicalLineCounter(const MString& out)const noexcept{
    const MChar* const data = out.data();
    const usize size = out.size();
    for(usize i = m_countedOffset; i < size; ++i){
        if(data[i] == '\n')
            ++m_physicalLine;
    }
    m_countedOffset = size;
}

void LineDirectiveTracker::emitLine(MString& out, const SourceSpan span)const{
    if(!m_unit || span.line == 0u)
        return;
    const AStringView filePath = m_unit->sourceFileForIndex(span.fileIndex);
    if(filePath.empty())
        return;
    if(!m_inGeneratedCode && m_lastFileIndex == span.fileIndex && m_lastLine == span.line)
        return;
    out.append("#line ");
    AppendUnsignedDecimal(out, span.line);
    if(m_inGeneratedCode || m_lastFileIndex != span.fileIndex){
        out.append(" \"");
        AppendEscapedLineDirectivePath(out, filePath);
        out.push_back('"');
    }
    out.append("\r\n");
    m_lastFileIndex = span.fileIndex;
    m_lastLine = span.line;
    m_inGeneratedCode = false;
    m_hasEmittedUserLine = true;
}

void LineDirectiveTracker::resetToGenerated(MString& out)const{
    if(m_inGeneratedCode || !m_hasEmittedUserLine || m_generatedFilename.empty())
        return;
    advancePhysicalLineCounter(out);
    out.append("#line ");
    AppendUnsignedDecimal(out, m_physicalLine + 1u);
    out.append(" \"");
    AppendEscapedLineDirectivePath(out, m_generatedFilename);
    out.append("\"\r\n");
    m_lastFileIndex = Limit<u32>::s_Max;
    m_lastLine = 0u;
    m_inGeneratedCode = true;
    advancePhysicalLineCounter(out);
}

void PartitionUnitDeclarations(const TranslationUnit& unit, const SymbolTable& symbols, MetaArena& arena, PartitionedUnitDecls& out){
    const auto typeRefUsesAnyName = [&](const auto& self, const TypeRef& type, const HashMap<MStringView, u8, MetaArena, MStringViewHash>& names, const u32 depth)noexcept -> b8{
        if(depth > 16u)
            return false;
        if(names.find(type.name) != names.end())
            return true;
        if(type.isFuncType){
            if(type.funcReturnType && self(self, *type.funcReturnType, names, depth + 1u))
                return true;
            for(const FuncParamType& fp : type.funcParams){
                if(fp.type && self(self, *fp.type, names, depth + 1u))
                    return true;
            }
        }
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && self(self, *targ.type, names, depth + 1u))
                return true;
        }
        return false;
    };

    const auto typeRefUsesAnyClassByValue = [&](const auto& self, const TypeRef& type, const HashMap<MStringView, u8, MetaArena, MStringViewHash>& classNames, const u32 depth)noexcept -> b8{
        if(depth > 16u || type.isFuncType || symbols.resolveRefMode(&type) != ParamPassingMode::None)
            return false;
        if(classNames.find(type.name) != classNames.end())
            return true;
        if(const TypeRef* unwrapped = symbols.unwrapTypeAlias(&type)){
            if(unwrapped != &type && self(self, *unwrapped, classNames, depth + 1u))
                return true;
        }
        if(IsAssetHandleType(symbols.resolveBaseTypeName(type.name)))
            return false;
        if(const ClassDecl* cls = symbols.findClass(type.name); cls && !cls->templateParams.empty()){
            if(cls->concreteBase && classNames.find(cls->concreteBase->name) != classNames.end())
                return true;
            for(const FieldDecl* field : cls->fields){
                if(field && field->type && self(self, *field->type, classNames, depth + 1u))
                    return true;
            }
        }
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && self(self, *targ.type, classNames, depth + 1u))
                return true;
        }
        return false;
    };

    MVector<const TypeAliasDecl*> localAliases(arena);
    for(const TypeAliasDecl* aliasDecl : unit.typeAliases){
        if(aliasDecl && !aliasDecl->isImported && !aliasDecl->isExtern){
            out.localAliasNames.emplace(aliasDecl->name, 1u);
            localAliases.push_back(aliasDecl);
        }
    }

    MVector<const ClassDecl*> localClasses(arena);
    for(const ClassDecl* classDecl : unit.classes){
        if(classDecl && !classDecl->isImported && !classDecl->isExtern){
            out.localClassNames.emplace(classDecl->name, 1u);
            localClasses.push_back(classDecl);
        }
    }

    const auto exprUsesLocalGpuWrapper = [&](const auto& self, const Expr* const expr, const HashMap<const Stmt*, u8, MetaArena>& postGpuConsts, const u32 depth)noexcept -> b8{
        if(!expr || depth > 32u)
            return false;
        if(expr->isGpuHostIntrinsic()){
            if((expr->resolvedGpuPipeline && !expr->resolvedGpuPipeline->isImported && !expr->resolvedGpuPipeline->isExtern)
                || (expr->resolvedGpuKernel && !expr->resolvedGpuKernel->isImported && !expr->resolvedGpuKernel->isExtern))
                return true;
        }
        if(expr->kind == ExprKind::ScopeAccess && expr->scopeChain.size() >= 2u){
            const usize scSize = expr->scopeChain.size();
            const MStringView q2 = SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr->scopeChain.data(), scSize - 2u), expr->hasLeadingScope, arena);
            const GpuVariantTargetInfo* vt = symbols.findGpuVariantTargetQualified(q2, expr->scopeChain[scSize - 2u]);
            if(!vt && scSize >= 3u){
                const MStringView q3 = SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr->scopeChain.data(), scSize - 3u), expr->hasLeadingScope, arena);
                vt = symbols.findGpuVariantTargetQualified(q3, expr->scopeChain[scSize - 3u]);
            }
            if(vt){
                if((vt->pipeline && !vt->pipeline->isImported && !vt->pipeline->isExtern)
                    || (vt->kernel && !vt->kernel->isImported && !vt->kernel->isExtern))
                    return true;
            }
        }
        if(expr->kind == ExprKind::Identifier){
            if(const Stmt* gc = symbols.findGlobalConstant(expr->text); gc && postGpuConsts.find(gc) != postGpuConsts.end())
                return true;
        }
        if(expr->targetType && TypeRefUsesLocalGpuVariantEnum(*expr->targetType, symbols))
            return true;
        if(self(self, expr->lhs, postGpuConsts, depth + 1u) || self(self, expr->rhs, postGpuConsts, depth + 1u))
            return true;
        for(const Expr* a : expr->arguments){
            if(self(self, a, postGpuConsts, depth + 1u))
                return true;
        }
        return false;
    };

    HashMap<const Stmt*, u8, MetaArena> postGpuConstSet(arena);
    for(const Stmt* c : unit.globalConstants){
        if(!c || c->isImported || c->isExtern)
            continue;
        const TypeRef* effectiveType = (c->varType && !c->varType->isAuto) ? c->varType : c->inferredAutoType;
        if(!effectiveType)
            continue;
        b8 usesLocalGpuWrapper = TypeRefUsesLocalGpuVariantEnum(*effectiveType, symbols)
            || exprUsesLocalGpuWrapper(exprUsesLocalGpuWrapper, c->expr, postGpuConstSet, 0u);
        for(const Expr* a : c->arguments){
            if(!usesLocalGpuWrapper && exprUsesLocalGpuWrapper(exprUsesLocalGpuWrapper, a, postGpuConstSet, 0u))
                usesLocalGpuWrapper = true;
        }
        if(usesLocalGpuWrapper){
            postGpuConstSet.emplace(c, 1u);
            out.postGpuWrapperConsts.push_back(c);
            continue;
        }
        if(!out.localClassNames.empty() && typeRefUsesAnyClassByValue(typeRefUsesAnyClassByValue, *effectiveType, out.localClassNames, 0u)){
            out.postClassConsts.push_back(c);
            continue;
        }
        if(!out.localAliasNames.empty() && typeRefUsesAnyName(typeRefUsesAnyName, *effectiveType, out.localAliasNames, 0u)){
            out.preClassConsts.push_back(c);
            continue;
        }
        out.preAliasConsts.push_back(c);
    }

    const DeclarationDependencyAnalyzer declarationDependencies(arena, symbols);
    if(!localAliases.empty())
        declarationDependencies.sortTypeAliasesTopologically(localAliases, out.sortedAliases);

    MVector<const InterfaceDecl*> localInterfaces(arena);
    for(const InterfaceDecl* ifaceDecl : unit.interfaces){
        if(ifaceDecl && !ifaceDecl->isImported && !ifaceDecl->isExtern)
            localInterfaces.push_back(ifaceDecl);
    }
    if(!localInterfaces.empty())
        declarationDependencies.sortInterfacesTopologically(localInterfaces, out.sortedInterfaces);

    if(!localClasses.empty())
        declarationDependencies.sortClassesTopologically(localClasses, out.sortedClasses);
}

b8 StatementsContainBreak(const Span<const Stmt* const> statements)noexcept{
    for(const Stmt* s : statements){
        if(!s)
            continue;
        if(s->kind == StmtKind::Break)
            return true;
        if(s->kind == StmtKind::Block || s->kind == StmtKind::If){
            if(StatementsContainBreak(s->statements) || StatementsContainBreak(s->elseStatements))
                return true;
        }
    }
    return false;
}

b8 StatementsContainOuterLoopContinue(const Span<const Stmt* const> statements)noexcept{
    for(const Stmt* s : statements){
        if(!s)
            continue;
        if(s->kind == StmtKind::Continue)
            return true;
        if(s->kind == StmtKind::Block || s->kind == StmtKind::If){
            if(StatementsContainOuterLoopContinue(s->statements) || StatementsContainOuterLoopContinue(s->elseStatements))
                return true;
        }
        else if(s->kind == StmtKind::Switch){
            for(const SwitchCase& sc : s->switchCases){
                if(StatementsContainOuterLoopContinue(sc.statements))
                    return true;
            }
        }
    }
    return false;
}

b8 CaseNeedsDoWhileBreakLowering(const Span<const Stmt* const> statements)noexcept{
    for(usize i = 0u; i < statements.size(); ++i){
        const Stmt* s = statements[i];
        if(!s)
            continue;
        const b8 isLast = (i + 1u == statements.size())
            || (i + 2u == statements.size() && statements.back() && statements.back()->kind == StmtKind::Break);
        if(s->kind == StmtKind::Break && !isLast)
            return true;
        if(s->kind == StmtKind::Block || s->kind == StmtKind::If){
            if(!isLast && (StatementsContainBreak(s->statements) || StatementsContainBreak(s->elseStatements)))
                return true;
            if(CaseNeedsDoWhileBreakLowering(s->statements) || CaseNeedsDoWhileBreakLowering(s->elseStatements))
                return true;
        }
    }
    return false;
}

b8 TypeRefUsesLocalGpuVariantEnum(const TypeRef& type, const SymbolTable& symbols, const u32 depth)noexcept{
    if(depth > 16u)
        return false;
    if(const EnumDecl* ed = symbols.findEnum(type.name)){
        if(const GpuVariantEnumOwner* owner = symbols.findGpuVariantOwnerForEnum(ed)){
            if((owner->pipeline && !owner->pipeline->isImported && !owner->pipeline->isExtern)
                || (owner->kernel && !owner->kernel->isImported && !owner->kernel->isExtern))
                return true;
        }
    }
    if(const TypeRef* unwrapped = symbols.unwrapTypeAlias(&type)){
        if(unwrapped != &type && TypeRefUsesLocalGpuVariantEnum(*unwrapped, symbols, depth + 1u))
            return true;
    }
    if(type.isFuncType){
        if(type.funcReturnType && TypeRefUsesLocalGpuVariantEnum(*type.funcReturnType, symbols, depth + 1u))
            return true;
        for(const FuncParamType& fp : type.funcParams){
            if(fp.type && TypeRefUsesLocalGpuVariantEnum(*fp.type, symbols, depth + 1u))
                return true;
        }
    }
    for(const TypeArg& targ : type.templateArgs){
        if(targ.type && TypeRefUsesLocalGpuVariantEnum(*targ.type, symbols, depth + 1u))
            return true;
    }
    return false;
}

GpuPushConstantFieldInfo ClassifyGpuPushConstantField(const TypeRef& type, const SymbolTable& symbols)noexcept{
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&type);
    const TypeRef& effective = unwrapped ? *unwrapped : type;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind::Enum handleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    GpuPushConstantFieldInfo info{ GpuPushConstantKind::Regular, handleKind, baseName, &effective };
    if(handleKind == GpuHandleKind::Span)
        info.kind = GpuPushConstantKind::Span;
    else if(handleKind == GpuHandleKind::Ptr)
        info.kind = GpuPushConstantKind::Ptr;
    else if(handleKind != GpuHandleKind::None)
        info.kind = GpuPushConstantKind::OpaqueHandle;
    else if(baseName == BuiltinTypeSemantics::BoolScalarTypeName())
        info.kind = GpuPushConstantKind::Bool32;
    return info;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


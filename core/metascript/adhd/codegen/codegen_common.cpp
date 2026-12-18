// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "codegen_common.h"
#include "slang/slang_type_emitter.h"

#include "../sema/declaration_dependency_analyzer.h"
#include "../sema/symbol_table.h"
#include "../sema/type_utils.h"
#include "../sema/type_comparator.h"

#include <core/metascript/literal_decoder.h>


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

void AppendIntegerLiteral(MString& out, const MStringView text, const b8 stripSeparators){
    MStringView digits = text;
    while(!digits.empty() && LiteralDecoder::IsIntegerLiteralSuffixChar(digits.back()))
        digits.remove_suffix(1u);
    const b8 leadingZero = digits.size() > 1u && digits.front() == '0' && (IsAsciiDigit(digits[1]) || digits[1] == '\'');
    u64 decoded = 0u;
    if(!digits.empty() && (digits.front() == '\'' || leadingZero) && LiteralDecoder::TryParseUnsignedIntegerLiteral(digits, decoded))
        AppendUnsignedDecimal(out, decoded);
    else if(stripSeparators){
        for(const MChar ch : digits){
            if(ch != '\'')
                out.push_back(ch);
        }
    }
    else
        out.append(digits);
    const MStringView type = IntegerLiteralTypeName(text);
    const b8 wide = type == "u64" || type == "i64";
    const b8 unsignedType = BuiltinTypeSemantics::IsUnsignedIntegerScalarType(type);
    const MStringView suffix = text.substr(digits.size());
    if(suffix.size() == (wide ? 2u : 0u) + (unsignedType ? 1u : 0u)){
        out.append(suffix);
        return;
    }
    if(unsignedType)
        out.push_back('u');
    if(wide)
        out.append("ll");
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

void LineDirectiveTracker::advancePhysicalLineCounter(const MString& out)const noexcept{
    const MChar* const data = out.data();
    const usize size = out.size();
    for(usize i = m_countedOffset; i < size; ++i){
        if(data[i] == '\n')
            ++m_physicalLine;
    }
    m_countedOffset = size;
}

GlobalInitializerAnalysis::Kind GlobalInitializerAnalysis::classify(const Stmt& decl){
    if(const auto it = m_kinds.find(&decl); it != m_kinds.end())
        return it->second;
    m_kinds.emplace(&decl, Runtime);
    Kind kind = classifyInitializer(decl.expr, decl.arguments);
    if(kind == Constant){
        const TypeRef* type = decl.varType && !decl.varType->isAuto ? decl.varType : decl.inferredAutoType;
        const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(type);
        const TypeRef* element = UnwrapArrayElementType(m_symbols, type);
        const ClassDecl* cls = element ? m_symbols.findClassForTypeRef(*element) : nullptr;
        if(cls && (classNeedsRuntime(*cls, element)
            || (m_target == Slang && unwrapped && unwrapped->name == "Array" && SlangTypeEmitter::NeedsArrayFactory(*cls, m_symbols))))
            kind = Runtime;
    }
    m_kinds[&decl] = kind;
    return kind;
}

b8 GlobalInitializerAnalysis::classNeedsRuntime(const ClassDecl& cls, const TypeRef* instance){
    if(cls.isExtern)
        return false;
    for(const ClassInit& entry : m_classes){
        if(entry.cls != &cls)
            continue;
        if(cls.templateParams.empty() || instance == entry.instance
            || (instance && entry.instance && TypeComparator(m_symbols).areEquivalent(instance, entry.instance)))
            return entry.runtime;
    }
    const usize index = m_classes.size();
    m_classes.push_back(ClassInit{ &cls, instance, true });
    if(m_target == Slang && SlangTypeEmitter::NeedsDefaultFactory(cls, m_symbols))
        return true;
    for(const MethodDecl* method : cls.methods){
        if(method && method->isConstructor && (m_target == Slang || !method->isGpuOnly))
            return true;
    }
    if(cls.concreteBase && classNeedsRuntime(*cls.concreteBase, nullptr))
        return true;
    for(const FieldDecl* field : cls.fields){
        if(!field || field->isStatic)
            continue;
        if(classifyInitializer(field->defaultExpr, field->ctorArgs) != Constant)
            return true;
        const TypeRef* type = m_symbols.substituteTypeParams(field->type, cls.templateParams, instance);
        if(!type || m_symbols.resolveRefMode(type) != ParamPassingMode::None)
            continue;
        const TypeRef* element = UnwrapArrayElementType(m_symbols, type);
        const ClassDecl* fieldClass = element ? m_symbols.findClassForTypeRef(*element) : nullptr;
        if(fieldClass && classNeedsRuntime(*fieldClass, element))
            return true;
    }
    m_classes[index].runtime = false;
    return false;
}

GlobalInitializerAnalysis::Kind GlobalInitializerAnalysis::classifyExpr(const Expr* expr){
    if(!expr)
        return Constant;
    Kind kind = Constant;
    if(const Stmt* global = m_symbols.findGlobalConstantRef(*expr); global && !global->isExtern && classify(*global) != Constant)
        kind = Runtime;
    if(expr->kind == ExprKind::Call){
        const MStringView target = expr->lhs && expr->lhs->kind == ExprKind::Identifier
            ? m_symbols.resolveBaseTypeName(expr->lhs->text) : MStringView{};
        const MethodDecl* callee = expr->resolvedCallee;
        if(!callee && !target.empty() && !expr->isBuiltinCall)
            callee = m_symbols.findFreeFunction(target);
        if(callee && !callee->isExtern)
            kind = Runtime;
        if(const TypeRef* instance = m_symbols.classConstructorType(*expr)){
            if(const ClassDecl* cls = m_symbols.findClassForTypeRef(*instance); cls && classNeedsRuntime(*cls, instance))
                kind = Runtime;
        }
        if(m_target == Cpp){
            if(SymbolTable::IsSimdRegisterType(target))
                return Scoped;
            if(SymbolTable::IsSimdOrUnalignedStorageType(target)){
                for(const Expr* arg : expr->arguments){
                    if(!arg)
                        continue;
                    MStringView source = arg->resolvedSimdType.empty() ? arg->resolvedUnalignedType : arg->resolvedSimdType;
                    if(source.empty()){
                        if(const Stmt* global = m_symbols.findGlobalConstantRef(*arg); global && global->varType)
                            source = m_symbols.resolveBaseTypeName(global->varType->name);
                    }
                    if(SymbolTable::IsSimdOrUnalignedStorageType(source) && (source != target || expr->arguments.size() != 1u))
                        return Scoped;
                }
            }
        }
    }
    if(m_target == Cpp && SymbolTable::IsSimdRegisterType(expr->resolvedSimdType))
        return Scoped;
    kind = Max(kind, classifyExpr(expr->lhs));
    return Max(kind, classifyInitializer(expr->rhs, expr->arguments));
}

GlobalInitializerAnalysis::Kind GlobalInitializerAnalysis::classifyInitializer(const Expr* expr, const Span<const Expr* const> args){
    Kind kind = classifyExpr(expr);
    for(const Expr* arg : args)
        kind = Max(kind, classifyExpr(arg));
    return kind;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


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

    enum ConstPhase : u8{ BeforeAliases, AfterAliases, AfterClasses, AfterGpuWrappers };
    HashMap<const Stmt*, ConstPhase, MetaArena> phases(arena);
    const auto typePhase = [&](const TypeRef& type)noexcept -> ConstPhase{
        if(TypeRefUsesLocalGpuVariantEnum(type, symbols))
            return AfterGpuWrappers;
        if(!out.localClassNames.empty() && typeRefUsesAnyClassByValue(typeRefUsesAnyClassByValue, type, out.localClassNames, 0u))
            return AfterClasses;
        if(!out.localAliasNames.empty() && typeRefUsesAnyName(typeRefUsesAnyName, type, out.localAliasNames, 0u))
            return AfterAliases;
        return BeforeAliases;
    };
    const auto exprPhase = [&](const auto& self, const auto& globalPhase, const Expr* expr)noexcept -> ConstPhase{
        if(!expr)
            return BeforeAliases;
        if(expr->isGpuHostIntrinsic()){
            if((expr->resolvedGpuPipeline && !expr->resolvedGpuPipeline->isImported && !expr->resolvedGpuPipeline->isExtern)
                || (expr->resolvedGpuKernel && !expr->resolvedGpuKernel->isImported && !expr->resolvedGpuKernel->isExtern))
                return AfterGpuWrappers;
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
                    return AfterGpuWrappers;
            }
        }
        ConstPhase phase = expr->targetType ? typePhase(*expr->targetType) : BeforeAliases;
        if(const Stmt* global = symbols.findGlobalConstantRef(*expr))
            phase = Max(phase, globalPhase(globalPhase, global));
        if(expr->resolvedCallee && !expr->resolvedCallee->isImported && !expr->resolvedCallee->isExtern)
            phase = Max(phase, AfterClasses);
        if(expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::Identifier){
            const MStringView name = expr->lhs->text;
            if(out.localClassNames.find(symbols.resolveBaseTypeName(name)) != out.localClassNames.end())
                phase = Max(phase, AfterClasses);
            else if(out.localAliasNames.find(name) != out.localAliasNames.end())
                phase = Max(phase, AfterAliases);
        }
        phase = Max(phase, self(self, globalPhase, expr->lhs));
        phase = Max(phase, self(self, globalPhase, expr->rhs));
        for(const Expr* arg : expr->arguments)
            phase = Max(phase, self(self, globalPhase, arg));
        return phase;
    };

    const DeclarationDependencyAnalyzer declarationDependencies(arena, symbols);
    const auto globalPhase = [&](const auto& self, const Stmt* c)noexcept -> ConstPhase{
        if(!c || c->isImported || c->isExtern)
            return BeforeAliases;
        const TypeRef* effectiveType = (c->varType && !c->varType->isAuto) ? c->varType : c->inferredAutoType;
        if(!effectiveType)
            return BeforeAliases;
        if(const auto it = phases.find(c); it != phases.end())
            return it->second;
        phases.emplace(c, BeforeAliases);
        ConstPhase phase = Max(typePhase(*effectiveType), exprPhase(exprPhase, self, c->expr));
        for(const Expr* arg : c->arguments)
            phase = Max(phase, exprPhase(exprPhase, self, arg));
        const TypeRef* element = UnwrapArrayElementType(symbols, effectiveType);
        const ClassDecl* cls = element ? symbols.findClassForTypeRef(*element) : nullptr;
        if(cls && !cls->isExtern && !cls->isImported){
            MVector<const Stmt*> constants(arena);
            declarationDependencies.collectInitializerDependencies(*cls, constants);
            for(const Stmt* dep : constants)
                phase = Max(phase, self(self, dep));
        }
        phases[c] = phase;
        switch(phase){
        case BeforeAliases: out.preAliasConsts.push_back(c); break;
        case AfterAliases: out.preClassConsts.push_back(c); break;
        case AfterClasses: out.postClassConsts.push_back(c); break;
        case AfterGpuWrappers: out.postGpuWrapperConsts.push_back(c); break;
        }
        return phase;
    };
    for(const Stmt* c : unit.globalConstants)
        globalPhase(globalPhase, c);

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


// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "source_emitter.h"
#include "constructor_argument_emitter.h"
#include "parallel_statement_emitter.h"
#include "simd_expression_analysis.h"

#include "reflection_emitter.h"
#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>
#include <core/metascript/adhd/sema/asset_type_analyzer.h>
#include <core/metascript/adhd/sema/gpu_partition_analyzer.h>
#include <core/metascript/adhd/sema/type_layout_analyzer.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_source_emitter{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] constexpr b8 IsNonFloatLiteralExpr(const Expr* const expr)noexcept{
    return expr && (expr->kind == ExprKind::IntegerLiteral || expr->kind == ExprKind::BoolLiteral || expr->kind == ExprKind::StringLiteral);
}

[[nodiscard]] b8 StatementsNeedSimdFloatingPointEnv(const Span<const Stmt* const> stmts, const SymbolTable& symbols, b8 hasSimdScalarLocal = false)noexcept;

[[nodiscard]] b8 ExprNeedsSimdFloatingPointEnv(const Expr* const expr, const SymbolTable& symbols, const b8 hasSimdScalarLocal)noexcept{
    if(!expr)
        return false;
    if(!expr->resolvedSimdType.empty() && !IsIntSimdType(expr->resolvedSimdType))
        return true;
    if(BuiltinTypeSemantics::IsFloatScalarType(expr->resolvedScalarType) && (expr->kind == ExprKind::Binary || expr->kind == ExprKind::Unary || expr->kind == ExprKind::Call))
        return true;
    if(const BuiltinUnalignedVectorInfo* info = FindBuiltinUnalignedVectorType(expr->resolvedUnalignedType); info && (info->isHalfFloat || BuiltinTypeSemantics::IsFloatScalarType(info->laneScalarType)))
        return true;
    if(expr->kind == ExprKind::Binary && OperatorSemantics::IsRelationalOrEqualityOperatorToken(expr->op)){
        if((hasSimdScalarLocal && !IsNonFloatLiteralExpr(expr->lhs) && !IsNonFloatLiteralExpr(expr->rhs))
            || SimdExpressionAnalysis::ExprContainsSimdMath(expr->lhs, symbols)
            || SimdExpressionAnalysis::ExprContainsSimdMath(expr->rhs, symbols))
            return true;
    }
    if(expr->kind == ExprKind::Call && expr->isBuiltinCall && expr->lhs && expr->lhs->kind == ExprKind::Identifier){
        if(const BuiltinFunctionInfo* fnInfo = FindBuiltinFunction(expr->lhs->text); fnInfo && fnInfo->rejectsSimdStorage){
            if(hasSimdScalarLocal)
                return true;
            for(const Expr* arg : expr->arguments){
                if(SimdExpressionAnalysis::ExprContainsSimdMath(arg, symbols))
                    return true;
            }
        }
    }
    if(expr->kind == ExprKind::Lambda && StatementsNeedSimdFloatingPointEnv(expr->lambdaBody, symbols, hasSimdScalarLocal))
        return true;
    if(ExprNeedsSimdFloatingPointEnv(expr->lhs, symbols, hasSimdScalarLocal)
        || ExprNeedsSimdFloatingPointEnv(expr->rhs, symbols, hasSimdScalarLocal))
        return true;
    for(const Expr* arg : expr->arguments){
        if(ExprNeedsSimdFloatingPointEnv(arg, symbols, hasSimdScalarLocal))
            return true;
    }
    return false;
}

[[nodiscard]] b8 StatementsNeedSimdFloatingPointEnv(const Span<const Stmt* const> stmts, const SymbolTable& symbols, b8 hasSimdScalarLocal)noexcept{
    for(const Stmt* stmt : stmts){
        if(!stmt)
            continue;
        if(!hasSimdScalarLocal){
            if(stmt->kind == StmtKind::VarDecl && SimdExpressionAnalysis::ResolveLocalVarDeclSimdType(*stmt, symbols).empty()){
                if(stmt->expr && SimdExpressionAnalysis::ExprContainsSimdMath(stmt->expr, symbols))
                    hasSimdScalarLocal = true;
                for(const Expr* arg : stmt->arguments){
                    if(hasSimdScalarLocal)
                        break;
                    if(SimdExpressionAnalysis::ExprContainsSimdMath(arg, symbols))
                        hasSimdScalarLocal = true;
                }
            }
            if(!hasSimdScalarLocal && stmt->kind == StmtKind::ExprStmt && stmt->expr && stmt->expr->kind == ExprKind::Binary && stmt->expr->rhs && SimdExpressionAnalysis::ExprContainsSimdMath(stmt->expr->rhs, symbols))
                hasSimdScalarLocal = true;
        }
        if(ExprNeedsSimdFloatingPointEnv(stmt->expr, symbols, hasSimdScalarLocal)
            || ExprNeedsSimdFloatingPointEnv(stmt->condition, symbols, hasSimdScalarLocal)
            || ExprNeedsSimdFloatingPointEnv(stmt->stepExpr, symbols, hasSimdScalarLocal))
            return true;
        if(stmt->initStmt){
            const Stmt* const initPtr = stmt->initStmt;
            if(StatementsNeedSimdFloatingPointEnv(Span<const Stmt* const>(&initPtr, 1u), symbols, hasSimdScalarLocal))
                return true;
        }
        for(const Expr* arg : stmt->arguments){
            if(ExprNeedsSimdFloatingPointEnv(arg, symbols, hasSimdScalarLocal))
                return true;
        }
        if(StatementsNeedSimdFloatingPointEnv(stmt->statements, symbols, hasSimdScalarLocal)
            || StatementsNeedSimdFloatingPointEnv(stmt->elseStatements, symbols, hasSimdScalarLocal))
            return true;
        for(const SwitchCase& sc : stmt->switchCases){
            if(ExprNeedsSimdFloatingPointEnv(sc.matchExpr, symbols, hasSimdScalarLocal)
                || StatementsNeedSimdFloatingPointEnv(sc.statements, symbols, hasSimdScalarLocal))
                return true;
        }
    }
    return false;
}

template<typename IsReadyField>
[[nodiscard]] b8 ExprDisallowsMemberInitializerLift(const Expr* const expr, const IsReadyField& isReadyField)noexcept{
    if(!expr)
        return false;
    if((expr->kind == ExprKind::ThisMember && !expr->text.empty() && !isReadyField(expr->text)) || expr->kind == ExprKind::Lambda || expr->injectScratchArena)
        return true;
    if(ExprDisallowsMemberInitializerLift(expr->lhs, isReadyField) || ExprDisallowsMemberInitializerLift(expr->rhs, isReadyField))
        return true;
    for(const Expr* arg : expr->arguments){
        if(ExprDisallowsMemberInitializerLift(arg, isReadyField))
            return true;
    }
    return false;
}

void CollectThisMembersInExpr(const Expr* const expr, HashSet<MStringView, MetaArena, MStringViewHash>& outMembers){
    if(!expr || expr->kind == ExprKind::Lambda)
        return;
    if(expr->kind == ExprKind::ThisMember && !expr->text.empty())
        outMembers.insert(expr->text);
    CollectThisMembersInExpr(expr->lhs, outMembers);
    CollectThisMembersInExpr(expr->rhs, outMembers);
    for(const Expr* arg : expr->arguments)
        CollectThisMembersInExpr(arg, outMembers);
}

struct CtorFieldAssignInfo{
    const Expr* firstFound = nullptr;
    usize totalMatches = 0u;
    b8 firstIsTopLevel = false;
    b8 firstInLeadingPrefix = false;
};

void CollectCtorFieldAssignments(
    const Span<const Stmt* const> stmts,
    HashMap<MStringView, CtorFieldAssignInfo, MetaArena, MStringViewHash>& assignMap
){
    b8 stillInLeadingPrefix = true;
    const auto walk = [&](const auto& self, const Span<const Stmt* const> list, const b8 topLevel) -> void{
        for(const Stmt* stmt : list){
            if(!stmt)
                continue;
            const b8 isThisMemberAssign = IsThisMemberSimpleAssignStmt(*stmt);
            if(isThisMemberAssign && stmt->expr->rhs){
                CtorFieldAssignInfo& entry = assignMap[stmt->expr->lhs->text];
                if(!entry.firstFound){
                    entry.firstFound = stmt->expr;
                    entry.firstIsTopLevel = topLevel;
                    entry.firstInLeadingPrefix = topLevel && stillInLeadingPrefix;
                }
                ++entry.totalMatches;
            }
            if(topLevel && !isThisMemberAssign)
                stillInLeadingPrefix = false;
            if(stmt->kind == StmtKind::Block || stmt->kind == StmtKind::If){
                self(self, stmt->statements, false);
                self(self, stmt->elseStatements, false);
            }
            else if(stmt->kind == StmtKind::Switch){
                for(const SwitchCase& sc : stmt->switchCases)
                    self(self, sc.statements, false);
            }
        }
    };
    walk(walk, stmts, true);
}

void MarkUsedParamNamesInStmts(
    const Span<const Stmt* const> stmts,
    const Span<const ParamDecl> params,
    u64& usedMask,
    MVector<u8>* const overflowUsed,
    const HashMap<MStringView, usize, MetaArena, MStringViewHash>* const overflowIndex,
    usize& remainingCount
)noexcept{
    const auto markName = [&](const MStringView name)noexcept{
        if(remainingCount == 0u)
            return;
        if(params.size() <= 64u){
            for(usize i = 0u; i < params.size(); ++i){
                const u64 bit = 1ull << i;
                if((usedMask & bit) == 0u && params[i].name == name){
                    usedMask |= bit;
                    --remainingCount;
                }
            }
            return;
        }
        if(overflowUsed && overflowIndex){
            if(const auto it = overflowIndex->find(name); it != overflowIndex->end()){
                if((*overflowUsed)[it->second] == 0u){
                    (*overflowUsed)[it->second] = 1u;
                    --remainingCount;
                }
            }
        }
    };

    const auto scanExpr = [&](const auto& selfExpr, const Expr* const expr)noexcept -> void{
        if(!expr || remainingCount == 0u)
            return;
        if(expr->kind == ExprKind::Identifier)
            markName(expr->text);
        else if(expr->kind == ExprKind::Lambda){
            for(const LambdaCapture& cap : expr->lambdaCaptures)
                markName(cap.name);
            MarkUsedParamNamesInStmts(expr->lambdaBody, params, usedMask, overflowUsed, overflowIndex, remainingCount);
        }
        selfExpr(selfExpr, expr->lhs);
        selfExpr(selfExpr, expr->rhs);
        for(const Expr* arg : expr->arguments)
            selfExpr(selfExpr, arg);
    };

    for(const Stmt* stmt : stmts){
        if(!stmt || remainingCount == 0u)
            break;
        scanExpr(scanExpr, stmt->expr);
        scanExpr(scanExpr, stmt->condition);
        scanExpr(scanExpr, stmt->stepExpr);
        if(stmt->initStmt){
            const Stmt* const initPtr = stmt->initStmt;
            MarkUsedParamNamesInStmts(Span<const Stmt* const>(&initPtr, 1u), params, usedMask, overflowUsed, overflowIndex, remainingCount);
        }
        for(const Expr* arg : stmt->arguments)
            scanExpr(scanExpr, arg);
        MarkUsedParamNamesInStmts(stmt->statements, params, usedMask, overflowUsed, overflowIndex, remainingCount);
        MarkUsedParamNamesInStmts(stmt->elseStatements, params, usedMask, overflowUsed, overflowIndex, remainingCount);
        for(const SwitchCase& sc : stmt->switchCases){
            scanExpr(scanExpr, sc.matchExpr);
            MarkUsedParamNamesInStmts(sc.statements, params, usedMask, overflowUsed, overflowIndex, remainingCount);
        }
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static b8 HasOnlyGlobalConstants(const TranslationUnit& unit)noexcept{
    return !unit.globalConstants.empty()
        && unit.staticAssertions.empty()
        && unit.assetRegistrations.empty()
        && unit.registrationCalls.empty()
        && unit.includedAdhdFiles.empty()
        && unit.resolvedIncludedFiles.empty()
        && unit.importedCppHeaders.empty()
        && unit.typeAliases.empty()
        && unit.enums.empty()
        && unit.interfaces.empty()
        && unit.classes.empty()
        && unit.templateInstantiations.empty()
        && unit.freeFunctions.empty()
        && unit.outOfLineMethods.empty();
}

b8 IsNameLiteralOnlyUnit(const TranslationUnit& unit)noexcept{
    if(!HasOnlyGlobalConstants(unit) || !unit.requiredGlobalHeaders.empty())
        return false;
    for(const Stmt* constant : unit.globalConstants){
        if(!constant || constant->isImported || constant->isExtern || !constant->varType || !IsLiteralConstObjectType(constant->varType->name) || !constant->varType->templateArgs.empty() || constant->isCtorInit || !constant->expr || constant->expr->kind != ExprKind::StringLiteral)
            return false;
    }
    return true;
}

[[nodiscard]] static b8 IsSimpleScalarExpression(const Expr& value, const TranslationUnit& unit, const usize precedingCount, const b8 allowNegative, const b8 allowFloating)noexcept{
    if(value.kind == ExprKind::IntegerLiteral)
        return true;
    if(value.kind == ExprKind::FloatLiteral || value.kind == ExprKind::DoubleLiteral)
        return allowFloating;
    if(value.kind == ExprKind::Identifier && !value.isBuiltinConstant){
        for(usize index = 0u; index < precedingCount; ++index){
            const Stmt* previous = unit.globalConstants[index];
            if(previous && previous->name == value.text && previous->varType)
                return !IsStringBorrowViewType(previous->varType->name) && !BuiltinTypeSemantics::IsBoolScalarType(previous->varType->name);
        }
        return false;
    }
    if(value.kind == ExprKind::Unary)
        return allowNegative && !value.isPostfix && value.op == TokenType::Minus && value.lhs && IsSimpleScalarExpression(*value.lhs, unit, precedingCount, allowNegative, allowFloating);
    if(value.kind != ExprKind::Binary || value.isNotNullRebind || !value.lhs || !value.rhs || (value.op != TokenType::Plus && value.op != TokenType::Minus && value.op != TokenType::Star))
        return false;
    return IsSimpleScalarExpression(*value.lhs, unit, precedingCount, allowNegative, allowFloating)
        && IsSimpleScalarExpression(*value.rhs, unit, precedingCount, allowNegative, allowFloating);
}

b8 IsScalarLiteralOnlyUnit(const TranslationUnit& unit)noexcept{
    if(!HasOnlyGlobalConstants(unit) || !unit.requiredGlobalHeaders.empty())
        return false;
    for(usize index = 0u; index < unit.globalConstants.size(); ++index){
        const Stmt* constant = unit.globalConstants[index];
        if(!constant || constant->isImported || constant->isExtern || !constant->varType || constant->varType->isFuncType || constant->varType->isAuto
            || constant->varType->refMode != ParamPassingMode::None || !constant->varType->templateArgs.empty() || constant->isCtorInit || !constant->expr)
            return false;
        const MStringView typeName = constant->varType->name;
        const Expr* value = constant->expr;
        if(IsStringBorrowViewType(typeName)){
            if(value->kind != ExprKind::StringLiteral || value->adaptToTChar)
                return false;
            continue;
        }
        if(BuiltinTypeSemantics::IsBoolScalarType(typeName)){
            if(value->kind != ExprKind::BoolLiteral)
                return false;
            continue;
        }
        const BuiltinScalarTypeInfo* scalarInfo = BuiltinTypeSemantics::FindBuiltinScalarType(typeName);
        if(!scalarInfo || (!scalarInfo->isInteger && !scalarInfo->isFloat))
            return false;
        const b8 isSignedInteger = scalarInfo->isInteger && scalarInfo->isSigned;
        const b8 isFloating = scalarInfo->isFloat;
        if(!IsSimpleScalarExpression(*value, unit, index, isSignedInteger || isFloating, isFloating))
            return false;
    }
    return true;
}


MString SourceEmitter::emitSource(const TranslationUnit& unit, const MStringView headerIncludePath, const MStringView namespacePath)const{
    m_typeEmitter.setCurrentNamespace(namespacePath);
    MString out(m_arena);
    out.reserve(s_AdhdEmitReserveBytes);

    ReflectionEmitter reflectionEmitter(m_symbols, m_typeEmitter);
    const AssetTypeAnalyzer assetTypes(m_symbols);
    const AssetCodecContractInfo& codec = ContractSemantics::s_AssetCodec;

    const auto needsAutoCodecRegistrar = [&](const ClassDecl& classDecl)noexcept -> b8{
        if(classDecl.assetTypeName.empty())
            return false;
        if(assetTypes.findImplementedAssetInterface(classDecl) != nullptr)
            return false;
        return assetTypes.findAssetLoadBinaryMethod(classDecl, true) != nullptr;
    };
    b8 hasAutoCodecRegistrar = false;
    for(const ClassDecl* classDecl : unit.classes){
        if(classDecl && needsAutoCodecRegistrar(*classDecl)){
            hasAutoCodecRegistrar = true;
            break;
        }
    }

    out.append(s_AdhdGeneratedFileBanner.data(), s_AdhdGeneratedFileBanner.size());
    out.append("////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////\r\n\r\n\r\n");
    out.append(CodegenSymbols::s_IncludePrefix.data(), CodegenSymbols::s_IncludePrefix.size());
    out.push_back('"');
    out.append(headerIncludePath.data(), headerIncludePath.size());
    out.append("\"\r\n");
    for(const MStringView header : unit.registrationHeaders){
        out.append("#include ");
        out.append(header.data(), header.size());
        out.append("\r\n");
    }
    if(!IsNameLiteralOnlyUnit(unit) && !IsScalarLiteralOnlyUnit(unit)){
        out.append("\r\n");
        ContractSemantics::ForEachPreambleHeader(PreambleHeaderGroup::SourceDefault, [&](const MStringView hdr){
            out.append(CodegenSymbols::s_IncludePrefix.data(), CodegenSymbols::s_IncludePrefix.size());
            out.append(hdr.data(), hdr.size());
            out.append("\r\n");
        });
        if(hasAutoCodecRegistrar && !codec.registrarHeader.empty()){
            out.append(CodegenSymbols::s_IncludePrefix.data(), CodegenSymbols::s_IncludePrefix.size());
            out.append(codec.registrarHeader.data(), codec.registrarHeader.size());
            out.append("\r\n");
        }
    }
    out.append("\r\n\r\n");
    out.append("////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////\r\n\r\n\r\n");

    if(!namespacePath.empty()){
        out.append("namespace ");
        out.append(namespacePath.data(), namespacePath.size());
        out.append("{\r\n\r\n\r\n");
    }

    for(const ClassDecl* classDecl : unit.classes){
        if(!classDecl || classDecl->isExtern || classDecl->isGpuOnly)
            continue;

        if(classDecl->templateParams.empty()){
            for(const MethodDecl* method : classDecl->methods){
                if(!method || method->isExtern || method->isImported || method->isGpuOnly || !method->hasBody || ShouldEmitCallableInHeader(classDecl, *method))
                    continue;

                emitOutOfClassCallable(out, classDecl, *method, true, false, false);
            }
        }

        if(!classDecl->isImported && classDecl->templateParams.empty() && classDecl->assetTypeName.empty() && (classDecl->isSerialize || classDecl->isReflect))
            reflectionEmitter.emitClassReflectionDefinitions(out, *classDecl);
        if(needsAutoCodecRegistrar(*classDecl)){
            const MStringView codecSuffix = ContractSemantics::ResolveAssetCodecSuffix(classDecl->name);
            out.append("static ");
            out.append(codec.registrarCppType.data(), codec.registrarCppType.size());
            out.push_back(' ');
            out.append(CodegenSymbols::s_AssetCodecRegPrefix.data(), CodegenSymbols::s_AssetCodecRegPrefix.size());
            out.append(classDecl->name.data(), classDecl->name.size());
            out.append("(&");
            out.append(codec.factoryCppTemplate.data(), codec.factoryCppTemplate.size());
            out.push_back('<');
            out.append(classDecl->name.data(), classDecl->name.size());
            out.append(codecSuffix.data(), codecSuffix.size());
            out.append(">);\r\n\r\n");
        }
    }

    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || fn->isImported || fn->isExtern || fn->isGpuOnly || !fn->hasBody || ShouldEmitCallableInHeader(nullptr, *fn))
            continue;

        emitOutOfClassCallable(out, nullptr, *fn, true, false, false);
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || fn->isImported || fn->isExtern || !fn->isGpuKernel || !GpuPartitionAnalyzer::SupportsCpuKernelRun(*fn, m_symbols))
            continue;

        emitGpuKernelCpuRunner(out, *fn);
    }
    for(const AssetRegistration& registration : unit.assetRegistrations){
        const TypeRef* registrar = m_symbols.unwrapTypeAlias(registration.registrar);
        const b8 cookOnly = registrar && (registrar->name == ContractSemantics::s_FamilyCookRegistrationType || registrar->name == ContractSemantics::s_CompositeRootRegistrationType || registrar->name == ContractSemantics::s_NonStandaloneAssetRegistrationType);
        if(cookOnly)
            out.append("#if defined(NWB_COOK)\r\n");
        out.append("static ");
        CppTypeEmitter(m_symbols).emitTypeCpp(out, *registration.registrar);
        out.append(" s_").append(registration.className).append("AssetRegistrar;\r\n");
        if(cookOnly)
            out.append("#endif\r\n");
    }

    for(const RegistrationCall& registration : unit.registrationCalls){
        out.append(registration.cppName.data(), registration.cppName.size());
        out.push_back('(');
        for(usize i = 0u; i < registration.arguments.size(); ++i){
            if(i)
                out.append(", ");
            const auto argument = registration.arguments[i];
            out.append(argument.data(), argument.size());
        }
        out.append(")\r\n\r\n");
    }

    if(!namespacePath.empty()){
        out.append("};\r\n\r\n\r\n");
    }

    out.append("////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////\r\n\r\n");
    return out;
}

void SourceEmitter::emitGpuKernelCpuRunnerSignature(MString& out, const MethodDecl& kernel, const b8 isDefinition)const{
    const u8 dim = kernel.gpuKernelDim >= 1u && kernel.gpuKernelDim <= 3u ? kernel.gpuKernelDim : 1u;
    if(isDefinition){
        out.append("void ").append(kernel.name).append("GpuKernel::RunCpu(const ::u32 countX");
    }
    else{
        out.append("    static void RunCpu(const ::u32 countX");
    }
    if(dim >= 2u)
        out.append(", const ::u32 countY");
    if(dim >= 3u)
        out.append(", const ::u32 countZ");
    for(const ParamDecl& p : kernel.params){
        if(!p.type)
            continue;
        out.append(", ");
        const TypeRef* pUnwrapped = m_symbols.unwrapTypeAlias(p.type);
        const TypeRef& pEff = pUnwrapped ? *pUnwrapped : *p.type;
        const MStringView pBase = m_symbols.resolveBaseTypeName(pEff.name);
        const GpuHandleKind pHk = BuiltinTypeSemantics::ClassifyGpuHandleType(pBase);
        if(BuiltinTypeSemantics::IsGpuHandleCpuBufferCompatible(pHk) && pEff.templateArgs.size() == 1u && pEff.templateArgs[0].type){
            out.append("const ::Span<");
            if(p.mode != ParamPassingMode::Mut)
                out.append("const ");
            m_typeEmitter.emitTypeCpp(out, *pEff.templateArgs[0].type);
            out.append("> ");
            out.append(p.name.data(), p.name.size());
        }
        else{
            m_typeEmitter.emitParamTypeCpp(out, p.mode, *p.type, true, false);
            out.push_back(' ');
            out.append(p.name.data(), p.name.size());
        }
    }
    out.append(isDefinition ? "){\r\n" : ");\r\n");
}

void SourceEmitter::emitGpuKernelCpuRunner(MString& out, const MethodDecl& kernel)const{
    const u8 dim = kernel.gpuKernelDim >= 1u && kernel.gpuKernelDim <= 3u ? kernel.gpuKernelDim : 1u;
    const ClassDecl* prevOwnerClass = m_activeOwnerClass;
    const b8 prevOwnerNeedsArena = m_activeOwnerNeedsArena;
    const b8 prevInGpuCpuRunner = m_inGpuCpuRunner;
    m_activeOwnerClass = nullptr;
    m_activeOwnerNeedsArena = false;

    emitGpuKernelCpuRunnerSignature(out, kernel, true);
    emitUnusedParamSuppressions(out, kernel.params, kernel.body, 1u);
    out.append("    if(countX == 0u");
    if(dim >= 2u)
        out.append(" || countY == 0u");
    if(dim >= 3u)
        out.append(" || countZ == 0u");
    out.append(")\r\n        return;\r\n");

    u32 indent = 1u;
    if(dim >= 3u){
        emitIndent(out, indent++);
        out.append("for(::u32 __adhd_tid_z = 0u; __adhd_tid_z < countZ; ++__adhd_tid_z)\r\n");
    }
    if(dim >= 2u){
        emitIndent(out, indent++);
        out.append("for(::u32 __adhd_tid_y = 0u; __adhd_tid_y < countY; ++__adhd_tid_y)\r\n");
    }
    emitIndent(out, indent++);
    out.append("for(::u32 __adhd_tid_x = 0u; __adhd_tid_x < countX; ++__adhd_tid_x){\r\n");
    emitIndent(out, indent);
    out.append("[&]() -> void {\r\n");
    m_inGpuCpuRunner = true;
    emitStatementList(out, kernel.body, indent + 1u);
    m_inGpuCpuRunner = prevInGpuCpuRunner;
    emitIndent(out, indent);
    out.append("}();\r\n");
    --indent;
    emitIndent(out, indent);
    out.append("}\r\n}\r\n\r\n");

    m_activeOwnerClass = prevOwnerClass;
    m_activeOwnerNeedsArena = prevOwnerNeedsArena;
}

void SourceEmitter::emitOutOfClassCallable(MString& out, const ClassDecl* ownerClass, const MethodDecl& callable, const b8 emitBody, const b8 emitInlineKeyword, const b8 includeTemplateDefaults)const{
    const ClassDecl* prevOwnerClass = m_activeOwnerClass;
    const b8 prevOwnerNeedsArena = m_activeOwnerNeedsArena;
    m_activeOwnerClass = ownerClass;
    m_activeOwnerNeedsArena = ownerClass ? ownerClass->needsClassArena : false;

    if(ownerClass && !ownerClass->templateParams.empty())
        m_typeEmitter.emitTemplateHeaderCpp(out, ownerClass->templateParams);
    m_typeEmitter.emitCallableTemplateHeaderCpp(out, callable, includeTemplateDefaults);
    if(emitBody && emitInlineKeyword)
        out.append("inline ");

    m_typeEmitter.emitMethodSignature(out, ownerClass, callable, false, m_activeOwnerNeedsArena);
    if(emitBody){
        if(ownerClass && callable.isConstructor)
            emitConstructorNotNullInitializers(out, ownerClass->orderedFields, callable);
        out.append("{\r\n");
        emitMethodBodyBlock(out, callable, 1u);
        out.append("}\r\n\r\n");
    }
    else{
        out.append(";\r\n\r\n");
    }

    m_activeOwnerClass = prevOwnerClass;
    m_activeOwnerNeedsArena = prevOwnerNeedsArena;
}

b8 SourceEmitter::instantiatedExprNeedsScratchArena(const Expr* const expr)const{
    if(!expr || m_activeTemplateParams.empty())
        return false;
    if(expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::Identifier && !expr->isBuiltinCall && !m_symbols.findFreeFunction(expr->lhs->text)){
        TypeRef candidateType(m_arena);
        candidateType.name = expr->lhs->text;
        candidateType.templateArgs = expr->callTemplateArgs;
        if(const TypeRef* subType = m_symbols.substituteTypeParams(candidateType, m_activeTemplateParams, m_activeTemplateArgs)){
            const TypeLayoutAnalyzer layoutAnalyzer(m_symbols);
            const MStringView subBase = m_symbols.resolveBaseTypeName(subType->name);
            if(layoutAnalyzer.requiresMotherArena(*subType) || SymbolTable::IsArenaBackedContainer(subBase) || layoutAnalyzer.isNonRootMotherArenaType(*subType))
                return true;
        }
    }
    if(instantiatedExprNeedsScratchArena(expr->lhs) || instantiatedExprNeedsScratchArena(expr->rhs))
        return true;
    for(const Expr* arg : expr->arguments){
        if(instantiatedExprNeedsScratchArena(arg))
            return true;
    }
    return instantiatedStatementsNeedScratchArena(expr->lambdaBody);
}

b8 SourceEmitter::instantiatedStatementsNeedScratchArena(const Span<const Stmt* const> statements)const{
    if(m_activeTemplateParams.empty())
        return false;
    const TypeLayoutAnalyzer layoutAnalyzer(m_symbols);
    for(const Stmt* stmt : statements){
        if(!stmt)
            continue;
        if(stmt->varType && !stmt->varType->isAuto){
            if(const TypeRef* subVar = m_symbols.substituteTypeParams(*stmt->varType, m_activeTemplateParams, m_activeTemplateArgs)){
                if(layoutAnalyzer.requiresMotherArena(*subVar))
                    return true;
            }
        }
        if(instantiatedExprNeedsScratchArena(stmt->expr)
            || instantiatedExprNeedsScratchArena(stmt->condition)
            || instantiatedExprNeedsScratchArena(stmt->stepExpr))
            return true;
        for(const Expr* arg : stmt->arguments){
            if(instantiatedExprNeedsScratchArena(arg))
                return true;
        }
        if(stmt->initStmt){
            const Stmt* const initPtr = stmt->initStmt;
            if(instantiatedStatementsNeedScratchArena(Span<const Stmt* const>(&initPtr, 1u)))
                return true;
        }
        if(instantiatedStatementsNeedScratchArena(stmt->statements) || instantiatedStatementsNeedScratchArena(stmt->elseStatements))
            return true;
        for(const SwitchCase& sc : stmt->switchCases){
            if(instantiatedExprNeedsScratchArena(sc.matchExpr) || instantiatedStatementsNeedScratchArena(sc.statements))
                return true;
        }
    }
    return false;
}

void SourceEmitter::emitMethodBodyBlock(MString& out, const MethodDecl& method, const u32 indent)const{
    if(statementsNeedSimdFloatingPointEnv(method.body))
        out.append("#pragma STDC FENV_ACCESS ON\r\n");
    emitUnusedParamSuppressions(out, method.params, method.body, indent);
    const b8 needsScratch = method.usesScratchArena || instantiatedStatementsNeedScratchArena(method.body);
    if(method.returnsFromOwnerArena){
        emitIndent(out, indent);
        out.append("::ArenaBase& __adhd_caller_arena = ").append(activeClassArenaExpr()).append(";\r\n");
    }
    const b8 hasResultArena = method.injectsCallerArena || method.returnsFromOwnerArena;
    if(!method.isConstructor && !method.isDestructor && hasResultArena){
        emitIndent(out, indent);
        if(needsScratch)
            out.append("[[maybe_unused]] ::ArenaBase& __adhd_scratch = __adhd_caller_arena;\r\n");
        else
            out.append("(void)__adhd_caller_arena;\r\n");
    }
    else if(needsScratch){
        emitScratchArenaPrologue(out, indent, method.name);
    }
    if(method.usesTaskScope)
        ParallelStatementEmitter(*this).emitTaskSchedulerPrologue(out, indent);

    const b8 prevUnwind = m_allowsCppUnwind;
    const b8 prevConditionalNoexcept = m_inConditionalNoexcept;
    m_allowsCppUnwind = method.allowsCppUnwind || !method.synthesizedNoexceptClauses.empty();
    m_inConditionalNoexcept = !method.synthesizedNoexceptClauses.empty();
    const b8 prevScalarSimd = m_emittingScalarSimd;
    m_emittingScalarSimd = true;
    const TypeRef* prevCallerReturnType = m_activeCallerArenaReturnType;
    const u32 prevParallelWorkerDepth = m_parallelWorkerDepth;
    const b8 prevHasActiveTaskScope = m_hasActiveTaskScope;
    const u32 prevTaskGuardCounter = m_taskGuardCounter;
    const u32 prevSwitchBreakLabel = m_activeSwitchBreakLabelLine;
    m_activeCallerArenaReturnType = (!method.isConstructor && !method.isDestructor && hasResultArena) ? method.returnType : nullptr;
    m_parallelWorkerDepth = 0u;
    m_hasActiveTaskScope = false;
    m_taskGuardCounter = 0u;
    m_activeSwitchBreakLabelLine = 0u;
    m_activeLocalVarDecls.clear();
    m_remainingBlockStatements = {};
    emitStatementList(out, method.body, indent);
    m_activeLocalVarDecls.clear();
    m_remainingBlockStatements = {};
    m_activeSwitchBreakLabelLine = prevSwitchBreakLabel;
    m_taskGuardCounter = prevTaskGuardCounter;
    m_hasActiveTaskScope = prevHasActiveTaskScope;
    m_parallelWorkerDepth = prevParallelWorkerDepth;
    m_activeCallerArenaReturnType = prevCallerReturnType;
    m_emittingScalarSimd = prevScalarSimd;
    m_inConditionalNoexcept = prevConditionalNoexcept;
    m_allowsCppUnwind = prevUnwind;
    m_skippedCtorAssignExprs = nullptr;
}

b8 SourceEmitter::statementsNeedSimdFloatingPointEnv(const Span<const Stmt* const> statements)const noexcept{
    return __hidden_adhd_source_emitter::StatementsNeedSimdFloatingPointEnv(statements, m_symbols);
}

void SourceEmitter::emitUnusedParamSuppressions(MString& out, const Span<const ParamDecl> params, const Span<const Stmt* const> statements, const u32 indent)const{
    usize nonEmptyCount = 0u;
    for(const ParamDecl& param : params){
        if(!param.name.empty())
            ++nonEmptyCount;
    }
    if(nonEmptyCount == 0u)
        return;

    u64 usedMask = 0ull;
    MVector<u8> overflowUsed(m_arena);
    HashMap<MStringView, usize, MetaArena, MStringViewHash> overflowIndex(m_arena);
    usize remainingCount = nonEmptyCount;
    if(params.size() > 64u){
        overflowUsed.resize(params.size(), 0u);
        overflowIndex.reserve(params.size());
        for(usize i = 0u; i < params.size(); ++i){
            if(!params[i].name.empty())
                overflowIndex.emplace(params[i].name, i);
        }
        remainingCount = overflowIndex.size();
    }

    __hidden_adhd_source_emitter::MarkUsedParamNamesInStmts(
        statements,
        params,
        usedMask,
        params.size() > 64u ? &overflowUsed : nullptr,
        params.size() > 64u ? &overflowIndex : nullptr,
        remainingCount
    );

    if(remainingCount == 0u)
        return;

    for(usize i = 0u; i < params.size(); ++i){
        const ParamDecl& param = params[i];
        if(param.name.empty())
            continue;
        const b8 isUsed = (params.size() <= 64u) ? ((usedMask & (1ull << i)) != 0ull) : (overflowUsed[overflowIndex.find(param.name)->second] != 0u);
        if(!isUsed){
            emitIndent(out, indent);
            out.append("(void)");
            out.append(param.name.data(), param.name.size());
            out.append(";\r\n");
        }
    }
}

void SourceEmitter::emitConstructorNotNullInitializers(MString& out, const Span<const FieldDecl* const> orderedFields, const MethodDecl& ctor)const{
    m_skippedCtorAssignExprs = nullptr;
    if(!ctor.isConstructor || !ctor.hasBody)
        return;

    MVector<const Expr*>* skipped = AllocateAstNode<MVector<const Expr*>>(m_arena);
    b8 firstInit = true;
    if(m_activeOwnerClass && !m_activeOwnerClass->systemTypeName.empty()){
        if(const ClassRoleContractInfo* sysContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::System)){
            out.append(" : ");
            out.append(sysContract->cppBaseTypeOrTemplate.data(), sysContract->cppBaseTypeOrTemplate.size());
            out.push_back('(');
            out.append(CodegenSymbols::s_MotherArenaVar.data(), CodegenSymbols::s_MotherArenaVar.size());
            out.push_back(')');
            firstInit = false;
        }
    }
    if(m_activeOwnerClass){
        for(const TypeRef* iface : m_activeOwnerClass->implementedInterfaces){
            if(!iface)
                continue;
            if(m_activeOwnerClass->concreteBase && m_symbols.resolveBaseTypeName(iface->name) == m_activeOwnerClass->concreteBase->name){
                if(m_activeOwnerClass->concreteBase->canBorrowMotherArena() && m_activeOwnerClass->concreteBase->needsClassArena){
                    out.append(firstInit ? " : " : ", ");
                    firstInit = false;
                    m_typeEmitter.emitTypeCpp(out, *iface);
                    out.push_back('(');
                    out.append(CodegenSymbols::s_MotherArenaVar).push_back(')');
                }
                continue;
            }
            for(const MethodDecl::DeducedCppBaseInit& baseInit : ctor.deducedCppBaseInits){
                if(baseInit.baseName == iface->name){
                    out.append(firstInit ? " : " : ", ");
                    firstInit = false;
                    m_typeEmitter.emitTypeCpp(out, *iface);
                    out.push_back('(');
                    for(usize i = 0u; i < baseInit.argNames.size(); ++i){
                        if(i > 0u)
                            out.append(", ");
                        const MStringView argument = baseInit.argNames[i];
                        out.append(argument.data(), argument.size());
                    }
                    out.push_back(')');
                    break;
                }
            }
        }
    }
    if(
        m_activeOwnerClass
        && m_activeOwnerClass->canBorrowMotherArena()
        && m_activeOwnerNeedsArena
    ){
        out.append(firstInit ? " : " : ", ");
        firstInit = false;
        out.append(CodegenSymbols::s_MemberArenaVar.data(), CodegenSymbols::s_MemberArenaVar.size());
        out.push_back('(');
        out.append(CodegenSymbols::s_MakeNotNullFunc.data(), CodegenSymbols::s_MakeNotNullFunc.size());
        out.append("(&");
        out.append(CodegenSymbols::s_MotherArenaVar.data(), CodegenSymbols::s_MotherArenaVar.size());
        out.append("))");
    }
    HashMap<MStringView, __hidden_adhd_source_emitter::CtorFieldAssignInfo, MetaArena, MStringViewHash> ctorAssignMap(m_arena);
    HashSet<MStringView, MetaArena, MStringViewHash> referencedByLeadingAssign(m_arena);
    if(!orderedFields.empty()){
        __hidden_adhd_source_emitter::CollectCtorFieldAssignments(ctor.body, ctorAssignMap);
        for(const auto& entry : ctorAssignMap){
            if(entry.second.firstFound && entry.second.firstIsTopLevel && entry.second.totalMatches == 1u && entry.second.firstInLeadingPrefix && entry.second.firstFound->rhs)
                __hidden_adhd_source_emitter::CollectThisMembersInExpr(entry.second.firstFound->rhs, referencedByLeadingAssign);
        }
    }

    MVector<MStringView> readyFields(m_arena);
    const auto isReadyField = [&](const MStringView name)noexcept{
        if(m_activeOwnerClass && m_activeOwnerClass->concreteBase){
            const FieldDecl* inherited = SymbolTable::FindClassField(*m_activeOwnerClass, name);
            if(inherited && inherited->declaringClass != m_activeOwnerClass)
                return true;
        }
        for(const MStringView ready : readyFields){
            if(ready == name)
                return true;
        }
        return false;
    };
    for(const FieldDecl* field : orderedFields){
        if(!field || !field->type)
            continue;
        const auto assignIt = ctorAssignMap.find(field->name);
        const Expr* rhs = (assignIt != ctorAssignMap.end() && assignIt->second.firstFound) ? assignIt->second.firstFound->rhs : nullptr;
        const Expr* uniqueAssign = (assignIt != ctorAssignMap.end() && assignIt->second.firstIsTopLevel && assignIt->second.totalMatches == 1u) ? assignIt->second.firstFound : nullptr;
        const b8 inLeadingPrefix = (uniqueAssign != nullptr) && assignIt->second.firstInLeadingPrefix;
        if(!rhs){
            readyFields.push_back(field->name);
            continue;
        }
        if(field->defaultExpr || field->hasCtorInit)
            continue;
        const ParamPassingMode::Enum fieldRefMode = m_symbols.resolveRefMode(field->type);
        if(fieldRefMode != ParamPassingMode::None){
            if(uniqueAssign)
                skipped->push_back(uniqueAssign);
            out.append(firstInit ? " : " : ", ");
            firstInit = false;
            out.append(field->name.data(), field->name.size());
            out.append("(::MakeNotNull(::AddressOf(");
            emitExpr(out, *rhs);
            out.append(")))");
        }
        else if(uniqueAssign && inLeadingPrefix && !__hidden_adhd_source_emitter::ExprDisallowsMemberInitializerLift(rhs, isReadyField)){
            const MStringView baseFieldType = m_symbols.resolveBaseTypeName(field->type->name);
            const b8 isDirectCtorCall = rhs->kind == ExprKind::Call
                && !rhs->isBuiltinCall
                && rhs->lhs
                && rhs->lhs->kind == ExprKind::Identifier
                && m_symbols.resolveBaseTypeName(rhs->lhs->text) == baseFieldType
                && !SymbolTable::IsSimdType(baseFieldType)
                && !SymbolTable::IsUnalignedVectorType(baseFieldType)
                && m_symbols.findFreeFunction(baseFieldType) == nullptr;
            const TypeLayoutAnalyzer layoutAnalyzer(m_symbols);
            const b8 requiresMemberInit = !m_symbols.isSelfDefaultedType(field->type->name, m_activeOwnerClass);
            const ClassDecl* fieldClass = m_symbols.findClass(baseFieldType);
            const b8 fieldAssignable = layoutAnalyzer.isTypeAssignable(*field->type, false)
                || (fieldClass && SymbolTable::HasCustomAssignOperator(*fieldClass));
            const b8 constructsAsset = isDirectCtorCall && fieldClass && !fieldClass->assetTypeName.empty();
            if(field->usesClassArena && !requiresMemberInit && !constructsAsset && fieldAssignable)
                continue;
            const b8 neededByLaterMemberInit = referencedByLeadingAssign.find(field->name) != referencedByLeadingAssign.end()
                && !uniqueAssign->isNotNullRebind
                && !uniqueAssign->useAdhdWrappedClassAssign
                && !uniqueAssign->useAdhdWrappedScratchAssign
                && !uniqueAssign->useAdhdAssign;
            if(!isDirectCtorCall && !requiresMemberInit && !neededByLaterMemberInit && fieldAssignable)
                continue;
            skipped->push_back(uniqueAssign);
            out.append(firstInit ? " : " : ", ");
            firstInit = false;
            out.append(field->name.data(), field->name.size());
            if(isDirectCtorCall){
                const MStringView injectedArena = (field->usesClassArena || rhs->injectClassArena) ? activeClassArenaExpr() : MStringView{};
                ConstructorArgumentEmitter(*this).emit(out, baseFieldType, rhs->arguments, injectedArena, false, true);
            }
            else{
                out.push_back('(');
                emitExpr(out, *rhs);
                out.push_back(')');
            }
        }
        else
            continue;
        readyFields.push_back(field->name);
    }
    if(!skipped->empty())
        m_skippedCtorAssignExprs = skipped;
}




void SourceEmitter::emitIndent(MString& out, const u32 indent)const{
    for(u32 i = 0u; i < indent; ++i)
        out.append("    ");
}

void SourceEmitter::emitScratchArenaPrologue(MString& out, const u32 indent, const MStringView arenaName)const{
    emitIndent(out, indent);
    out.append("::NWB::Core::Alloc::ScratchArena __adhd_scratch_storage(::Name(\"");
    out.append(arenaName.data(), arenaName.size());
    out.append("\"));\r\n");
    emitIndent(out, indent);
    out.append("[[maybe_unused]] ::ArenaBase& __adhd_scratch = __adhd_scratch_storage;\r\n");
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


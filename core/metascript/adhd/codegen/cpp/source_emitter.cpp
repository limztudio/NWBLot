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

[[nodiscard]] constexpr MStringView CpuTextureCppTypePrefix(const GpuHandleKind::Enum hk)noexcept{
    if(hk == GpuHandleKind::Texture3D || hk == GpuHandleKind::RWTexture3D)
        return "::GpuCpuTexture3D<";
    if(hk == GpuHandleKind::Texture2DArray || hk == GpuHandleKind::RWTexture2DArray)
        return "::GpuCpuTexture2DArray<";
    return "::GpuCpuTexture2D<";
}

[[nodiscard]] constexpr b8 IsReadOnlyGpuTextureKind(const GpuHandleKind::Enum hk)noexcept{
    return hk == GpuHandleKind::Texture2D || hk == GpuHandleKind::Texture3D || hk == GpuHandleKind::Texture2DArray;
}

[[nodiscard]] constexpr MStringView CpuSamplerCppType(const GpuHandleKind::Enum hk)noexcept{
    return hk == GpuHandleKind::SamplerComparison ? "const ::GpuSamplerComparison " : "const ::GpuSampler ";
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
        if(!fn || fn->isImported || fn->isExtern || !fn->isGpuKernel
            || !GpuPartitionAnalyzer::SupportsCpuKernelRun(*fn, m_symbols)
            || GpuPartitionAnalyzer::HasCpuRunnerTemplatedStructParam(*fn, m_symbols))
            continue;

        emitGpuKernelCpuRunner(out, *fn);
    }
    for(const ClassDecl* cls : unit.classes){
        if(!cls || cls->isImported || cls->isExtern || !cls->isGpuPipeline
            || !GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(*cls, m_symbols)
            || GpuPartitionAnalyzer::HasCpuRunnerTemplatedStructParam(*cls, m_symbols))
            continue;

        if(const MethodDecl* computeMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*cls, "compute"))
            emitGpuKernelCpuRunner(out, *computeMethod, cls);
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

struct SourceEmitter::CpuRunnerEmitScope final{
    explicit CpuRunnerEmitScope(const SourceEmitter& self)noexcept
        : m_self(self)
        , m_prevOwnerClass(self.m_activeOwnerClass)
        , m_prevOwnerNeedsArena(self.m_activeOwnerNeedsArena)
        , m_prevInGpuCpuRunner(self.m_inGpuCpuRunner)
        , m_prevInGpuCpuCoroutine(self.m_inGpuCpuCoroutine)
        , m_prevInGpuCpuWaveCoroutine(self.m_inGpuCpuWaveCoroutine)
        , m_prevWaveSiteCounter(self.m_gpuCpuWaveSiteCounter)
        , m_prevScalarSimd(self.m_emittingScalarSimd)
        , m_prevHelpers(self.m_cpuRunnerHelpers)
        , m_prevPipeline(self.m_cpuRunnerPipeline)
        , m_prevGroupSharedRemap(self.m_cpuRunnerGroupSharedRemap)
    {
        m_self.m_activeOwnerClass = nullptr;
        m_self.m_activeOwnerNeedsArena = false;
        m_self.m_emittingScalarSimd = true;
    }
    CpuRunnerEmitScope(const CpuRunnerEmitScope&) = delete;
    CpuRunnerEmitScope& operator=(const CpuRunnerEmitScope&) = delete;

    void activateRunner(
        const MVector<const MethodDecl*>* const helpers,
        const ClassDecl* const ownerPipeline,
        const b8 isCoroutine = false,
        const b8 isWaveCoroutine = false,
        const HashMap<MStringView, MString, MetaArena, MStringViewHash>* const groupSharedRemap = nullptr
    )noexcept{
        m_self.m_inGpuCpuRunner = true;
        m_self.m_inGpuCpuCoroutine = isCoroutine;
        m_self.m_inGpuCpuWaveCoroutine = isWaveCoroutine;
        m_self.m_gpuCpuWaveSiteCounter = 0u;
        m_self.m_cpuRunnerHelpers = helpers;
        m_self.m_cpuRunnerPipeline = ownerPipeline;
        m_self.m_cpuRunnerGroupSharedRemap = groupSharedRemap;
    }

    ~CpuRunnerEmitScope()noexcept{
        m_self.m_cpuRunnerGroupSharedRemap = m_prevGroupSharedRemap;
        m_self.m_cpuRunnerPipeline = m_prevPipeline;
        m_self.m_cpuRunnerHelpers = m_prevHelpers;
        m_self.m_emittingScalarSimd = m_prevScalarSimd;
        m_self.m_gpuCpuWaveSiteCounter = m_prevWaveSiteCounter;
        m_self.m_inGpuCpuWaveCoroutine = m_prevInGpuCpuWaveCoroutine;
        m_self.m_inGpuCpuCoroutine = m_prevInGpuCpuCoroutine;
        m_self.m_inGpuCpuRunner = m_prevInGpuCpuRunner;
        m_self.m_activeOwnerNeedsArena = m_prevOwnerNeedsArena;
        m_self.m_activeOwnerClass = m_prevOwnerClass;
    }

private:
    const SourceEmitter& m_self;
    const ClassDecl* m_prevOwnerClass;
    b8 m_prevOwnerNeedsArena;
    b8 m_prevInGpuCpuRunner;
    b8 m_prevInGpuCpuCoroutine;
    b8 m_prevInGpuCpuWaveCoroutine;
    u32 m_prevWaveSiteCounter;
    b8 m_prevScalarSimd;
    const MVector<const MethodDecl*>* m_prevHelpers;
    const ClassDecl* m_prevPipeline;
    const HashMap<MStringView, MString, MetaArena, MStringViewHash>* m_prevGroupSharedRemap;
};

b8 SourceEmitter::collectCpuRunnerHelpers(const MethodDecl& kernel, const ClassDecl* const ownerPipeline, MVector<const MethodDecl*>& outHelpers)const noexcept{
    if(ownerPipeline)
        return GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(*ownerPipeline, m_symbols, &outHelpers);
    return GpuPartitionAnalyzer::SupportsCpuKernelRun(kernel, m_symbols, &outHelpers);
}

void SourceEmitter::emitParallelForIndexLambda(MString& out)const{
    if(m_hasActiveTaskScope){
        out.append("[&](const ::u32 __adhd_par_n, auto&& __adhd_par_fn)noexcept{ __adhd_task_scope.parallelForChecked(static_cast<::usize>(0u), static_cast<::usize>(__adhd_par_n), static_cast<::usize>(1u), [&](const ::usize __adhd_par_i)noexcept{ __adhd_par_fn(static_cast<::u32>(__adhd_par_i)); }); }");
    }
    else{
        out.append("[&](const ::u32 __adhd_par_n, auto&& __adhd_par_fn)noexcept{ ::NWB::Core::CpuTaskScope __adhd_par_scope(s_AdhdTaskScheduler); __adhd_par_scope.parallelForChecked(static_cast<::usize>(0u), static_cast<::usize>(__adhd_par_n), static_cast<::usize>(1u), [&](const ::usize __adhd_par_i)noexcept{ __adhd_par_fn(static_cast<::u32>(__adhd_par_i)); }); }");
    }
}

void SourceEmitter::emitGpuCpuHelperMethods(MString& out, const ClassDecl* const ownerPipeline, const MVector<const MethodDecl*>& helpers)const{
    if(helpers.empty())
        return;

    CpuRunnerEmitScope emitScope(*this);
    emitScope.activateRunner(&helpers, ownerPipeline);

    out.append("private:\r\n");
    for(usize hi = 0u; hi < helpers.size(); ++hi){
        const MethodDecl* h = helpers[hi];
        if(!h)
            continue;
        MVector<u8> isTemplatedParam(h->params.size(), 0u, m_arena);
        u32 templatedCount = 0u;
        for(usize pi = 0u; pi < h->params.size(); ++pi){
            const ParamDecl& p = h->params[pi];
            if(!p.type)
                continue;
            const TypeRef* unw = m_symbols.unwrapTypeAlias(p.type);
            const MStringView baseName = m_symbols.resolveBaseTypeName(unw ? unw->name : p.type->name);
            if(BuiltinTypeSemantics::ClassifyGpuHandleType(baseName) != GpuHandleKind::None || GpuPartitionAnalyzer::IsGpuHandleStructType(*p.type, m_symbols)){
                isTemplatedParam[pi] = 1u;
                ++templatedCount;
            }
        }
        out.append("    template<bool IsParallel");
        for(u32 ti = 0u; ti < templatedCount; ++ti){
            out.append(", typename __AdhdCpuH_");
            AppendUnsignedDecimal(out, ti);
        }
        out.append(">\r\n    static ");
        if(h->returnType)
            m_typeEmitter.emitTypeCpp(out, *h->returnType);
        else
            out.append("void");
        out.append(" __adhd_cpu_helper_");
        AppendUnsignedDecimal(out, static_cast<u32>(hi));
        out.push_back('_');
        out.append(h->name.data(), h->name.size());
        out.append("(const ::u32 __adhd_tid_x, const ::u32 __adhd_tid_y, const ::u32 __adhd_tid_z, const ::u32 __adhd_ltid_x, const ::u32 __adhd_ltid_y, const ::u32 __adhd_ltid_z, const ::u32 __adhd_gid_x, const ::u32 __adhd_gid_y, const ::u32 __adhd_gid_z, const ::u32 __adhd_gidx");
        u32 curTIdx = 0u;
        for(usize pi = 0u; pi < h->params.size(); ++pi){
            out.append(", ");
            const ParamDecl& p = h->params[pi];
            if(isTemplatedParam[pi]){
                if(p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out){
                    out.append("__AdhdCpuH_");
                    AppendUnsignedDecimal(out, curTIdx++);
                    out.append("&& ");
                }
                else{
                    out.append("const __AdhdCpuH_");
                    AppendUnsignedDecimal(out, curTIdx++);
                    out.append("& ");
                }
                out.append(p.name.data(), p.name.size());
            }
            else if(p.type){
                m_typeEmitter.emitParamTypeCpp(out, p.mode, *p.type, true, false);
                out.push_back(' ');
                out.append(p.name.data(), p.name.size());
            }
        }
        out.append("){\r\n");
        out.append("        (void)__adhd_tid_x; (void)__adhd_tid_y; (void)__adhd_tid_z;\r\n");
        out.append("        (void)__adhd_ltid_x; (void)__adhd_ltid_y; (void)__adhd_ltid_z;\r\n");
        out.append("        (void)__adhd_gid_x; (void)__adhd_gid_y; (void)__adhd_gid_z; (void)__adhd_gidx;\r\n");
        emitUnusedParamSuppressions(out, h->params, h->body, 2u);
        emitStatementList(out, h->body, 2u);
        out.append("    }\r\n");
    }
    out.append("public:\r\n");
}

SourceEmitter::CpuAtomicOp::Enum SourceEmitter::TryClassifyCpuAtomicOp(const MStringView opName)noexcept{
    MStringView suffix = opName;
    if(suffix.starts_with("atomic"))
        suffix = suffix.substr(6u);
    else if(suffix.starts_with("Interlocked"))
        suffix = suffix.substr(11u);
    else
        return CpuAtomicOp::None;

    struct AtomicNameEntry final{ MStringView suffix; CpuAtomicOp::Enum op; };
    static constexpr AtomicNameEntry s_Entries[] = {
        { "Add",             CpuAtomicOp::Add             },
        { "And",             CpuAtomicOp::And             },
        { "Or",              CpuAtomicOp::Or              },
        { "Xor",             CpuAtomicOp::Xor             },
        { "Exchange",        CpuAtomicOp::Exchange        },
        { "Min",             CpuAtomicOp::Min             },
        { "Max",             CpuAtomicOp::Max             },
        { "CompareExchange", CpuAtomicOp::CompareExchange },
    };
    for(const AtomicNameEntry& e : s_Entries){
        if(suffix == e.suffix)
            return e.op;
    }
    return CpuAtomicOp::None;
}

void SourceEmitter::EmitCpuAtomicBody(
    MString& out,
    const CpuAtomicOp::Enum op,
    const MStringView destVar,
    const MStringView elemType,
    const MStringView valExpr,
    const MStringView cmpExpr,
    const MStringView parallelCond,
    const b8 isConstexprParallel,
    const MStringView prevOutVar
){
    if(op == CpuAtomicOp::None)
        return;

    const MStringView ifKw = isConstexprParallel ? MStringView("if constexpr(") : MStringView("if(");
    if(op == CpuAtomicOp::CompareExchange){
        out.append("const ").append(elemType).append(" __adhd_ac = static_cast<").append(elemType).append(">(").append(cmpExpr).append("); ");
        out.append("const ").append(elemType).append(" __adhd_av = static_cast<").append(elemType).append(">(").append(valExpr).append("); ");
        out.append(ifKw).append(parallelCond).append("){ ").append(prevOutVar).append(" = __adhd_ac; ::std::atomic_ref<").append(elemType).append(">(").append(destVar).append(").compare_exchange_strong(").append(prevOutVar).append(", __adhd_av); } else { ")
            .append(prevOutVar).append(" = ").append(destVar).append("; if(").append(prevOutVar).append(" == __adhd_ac) ").append(destVar).append(" = __adhd_av; }");
        return;
    }

    out.append("const ").append(elemType).append(" __adhd_av = static_cast<").append(elemType).append(">(").append(valExpr).append("); ");
    if(op == CpuAtomicOp::Min || op == CpuAtomicOp::Max){
        const MStringView cmpOp = (op == CpuAtomicOp::Min) ? "<" : ">";
        out.append(ifKw).append(parallelCond).append("){ ::std::atomic_ref<").append(elemType).append("> __adhd_atom(").append(destVar).append("); ")
            .append(prevOutVar).append(" = __adhd_atom.load(); while(__adhd_av ").append(cmpOp).append(" ").append(prevOutVar)
            .append(" && !__adhd_atom.compare_exchange_weak(").append(prevOutVar).append(", __adhd_av)){} } else { ")
            .append(prevOutVar).append(" = ").append(destVar).append("; if(__adhd_av ").append(cmpOp).append(" ").append(destVar).append(") ")
            .append(destVar).append(" = __adhd_av; }");
        return;
    }

    struct SimpleAtomicDesc final{ CpuAtomicOp::Enum op; MStringView atomicFn; MStringView assignOp; };
    static constexpr SimpleAtomicDesc s_Simple[] = {
        { CpuAtomicOp::Add,      "fetch_add", "+=" },
        { CpuAtomicOp::And,      "fetch_and", "&=" },
        { CpuAtomicOp::Or,       "fetch_or",  "|=" },
        { CpuAtomicOp::Xor,      "fetch_xor", "^=" },
        { CpuAtomicOp::Exchange, "exchange",  "="  },
    };
    for(const SimpleAtomicDesc& d : s_Simple){
        if(op == d.op){
            out.append(ifKw).append(parallelCond).append("){ ").append(prevOutVar).append(" = ::std::atomic_ref<").append(elemType).append(">(").append(destVar).append(").")
                .append(d.atomicFn).append("(__adhd_av); } else { ").append(prevOutVar).append(" = ").append(destVar).append("; ").append(destVar).append(" ").append(d.assignOp).append(" __adhd_av; }");
            return;
        }
    }
}

void SourceEmitter::emitHoistedGroupSharedVarDecl(MString& out, const Stmt& stmt, const MStringView remappedName, const u32 indent)const{
    emitIndent(out, indent);
    if(stmt.isConst)
        out.append("const ");
    const TypeRef* resolvedType = (stmt.varType && !stmt.varType->isAuto) ? stmt.varType : stmt.inferredAutoType;
    if(resolvedType)
        m_typeEmitter.emitTypeCpp(out, *resolvedType);
    else
        out.append("auto");
    out.push_back(' ');
    out.append(remappedName.data(), remappedName.size());
    out.append("{};\r\n");
}

void SourceEmitter::emitGpuKernelCpuRunnerSignature(MString& out, const MethodDecl& kernel, const CpuRunnerEmitKind::Enum kind, const ClassDecl* const ownerPipeline)const{
    const u8 dim = ownerPipeline ? 3u : (kernel.gpuKernelDim >= 1u && kernel.gpuKernelDim <= 3u ? kernel.gpuKernelDim : 1u);
    const b8 hasStructParams = ownerPipeline
        ? GpuPartitionAnalyzer::HasCpuRunnerTemplatedStructParam(*ownerPipeline, m_symbols)
        : GpuPartitionAnalyzer::HasCpuRunnerTemplatedStructParam(kernel, m_symbols);
    const auto isSkippedStageIo = [&](const usize paramIndex, const ParamDecl& p)noexcept -> b8{
        return ownerPipeline != nullptr && GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*ownerPipeline, kernel, paramIndex, p, m_symbols);
    };
    const auto appendTargetStructPrefix = [&](){
        if(ownerPipeline)
            out.append(ownerPipeline->name.data(), ownerPipeline->name.size());
        else
            out.append(kernel.name.data(), kernel.name.size()).append("GpuKernel");
    };
    const auto emitTemplateHeader = [&](const MStringView leadTemplateDecl){
        b8 needHeader = !leadTemplateDecl.empty() || hasStructParams;
        if(!needHeader)
            return;
        out.append("    template<");
        b8 firstT = true;
        if(!leadTemplateDecl.empty()){
            out.append(leadTemplateDecl.data(), leadTemplateDecl.size());
            firstT = false;
        }
        for(usize pi = 0u; pi < kernel.params.size(); ++pi){
            const ParamDecl& p = kernel.params[pi];
            if(isSkippedStageIo(pi, p))
                continue;
            if(p.type && GpuPartitionAnalyzer::IsGpuHandleStructType(*p.type, m_symbols)){
                if(!firstT)
                    out.append(", ");
                firstT = false;
                out.append("typename __AdhdCpuParam_");
                AppendUnsignedDecimal(out, static_cast<u32>(pi));
            }
        }
        out.append(">\r\n");
    };
    const auto emitParamList = [&](const b8 includeParallelFnType, const b8 includeParallelFnParam, const b8 wrapRawOrConstName){
        b8 first = true;
        auto comma = [&](){
            if(!first)
                out.append(", ");
            first = false;
        };
        if(includeParallelFnParam){
            comma();
            if(includeParallelFnType)
                out.append("ParallelForFn&& ");
            out.append("forEachIndex");
        }
        comma();
        out.append(ownerPipeline ? "const ::u32 groupX" : "const ::u32 countX");
        if(dim >= 2u)
            out.append(ownerPipeline ? ", const ::u32 groupY" : ", const ::u32 countY");
        if(dim >= 3u)
            out.append(ownerPipeline ? ", const ::u32 groupZ" : ", const ::u32 countZ");
        for(usize pi = 0u; pi < kernel.params.size(); ++pi){
            const ParamDecl& p = kernel.params[pi];
            if(!p.type || isSkippedStageIo(pi, p))
                continue;
            out.append(", ");
            const TypeRef* pUnwrapped = m_symbols.unwrapTypeAlias(p.type);
            const TypeRef& pEff = pUnwrapped ? *pUnwrapped : *p.type;
            const MStringView pBase = m_symbols.resolveBaseTypeName(pEff.name);
            const GpuHandleKind::Enum pHk = BuiltinTypeSemantics::ClassifyGpuHandleType(pBase);
            const b8 pIsMut = (p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out);
            if((pHk == GpuHandleKind::Span || pHk == GpuHandleKind::Buffer) && pEff.templateArgs.size() == 1u && pEff.templateArgs[0].type){
                out.append("const ::Span<");
                if(!pIsMut)
                    out.append("const ");
                m_typeEmitter.emitTypeCpp(out, *pEff.templateArgs[0].type);
                out.append("> ");
                out.append(p.name.data(), p.name.size());
            }
            else if(pHk == GpuHandleKind::Constant && pEff.templateArgs.size() == 1u && pEff.templateArgs[0].type){
                out.append("const ");
                m_typeEmitter.emitTypeCpp(out, *pEff.templateArgs[0].type);
                out.append("& ");
                if(wrapRawOrConstName)
                    out.append("__adhd_arg_");
                out.append(p.name.data(), p.name.size());
            }
            else if(pHk == GpuHandleKind::RawBuffer || pHk == GpuHandleKind::RWRawBuffer){
                const b8 isRawWrite = (pHk == GpuHandleKind::RWRawBuffer) && pIsMut;
                out.append(isRawWrite ? "const ::Span<::u8> " : "const ::Span<const ::u8> ");
                if(wrapRawOrConstName)
                    out.append("__adhd_arg_");
                out.append(p.name.data(), p.name.size());
            }
            else if(BuiltinTypeSemantics::IsGpuHandleCpuTextureCompatible(pHk) && pEff.templateArgs.size() == 1u && pEff.templateArgs[0].type){
                out.append("const ");
                out.append(__hidden_adhd_source_emitter::CpuTextureCppTypePrefix(pHk));
                if(__hidden_adhd_source_emitter::IsReadOnlyGpuTextureKind(pHk) || !pIsMut)
                    out.append("const ");
                m_typeEmitter.emitTypeCpp(out, *pEff.templateArgs[0].type);
                out.append(">& ");
                out.append(p.name.data(), p.name.size());
            }
            else if(pHk == GpuHandleKind::Sampler || pHk == GpuHandleKind::SamplerComparison){
                out.append(__hidden_adhd_source_emitter::CpuSamplerCppType(pHk));
                out.append(p.name.data(), p.name.size());
            }
            else if(GpuPartitionAnalyzer::IsGpuHandleStructType(*p.type, m_symbols)){
                if(!pIsMut)
                    out.append("const ");
                out.append("__AdhdCpuParam_");
                AppendUnsignedDecimal(out, static_cast<u32>(pi));
                out.append("& ");
                if(wrapRawOrConstName)
                    out.append("__adhd_arg_");
                out.append(p.name.data(), p.name.size());
            }
            else{
                m_typeEmitter.emitParamTypeCpp(out, p.mode, *p.type, true, false);
                out.push_back(' ');
                out.append(p.name.data(), p.name.size());
            }
        }
    };
    const auto emitForwardArgs = [&](){
        out.append(ownerPipeline ? "groupX" : "countX");
        if(dim >= 2u)
            out.append(ownerPipeline ? ", groupY" : ", countY");
        if(dim >= 3u)
            out.append(ownerPipeline ? ", groupZ" : ", countZ");
        for(usize pi = 0u; pi < kernel.params.size(); ++pi){
            const ParamDecl& p = kernel.params[pi];
            if(!p.type || isSkippedStageIo(pi, p))
                continue;
            out.append(", ");
            out.append(p.name.data(), p.name.size());
        }
    };

    if(kind == CpuRunnerEmitKind::DeclRunCpu){
        MVector<const MethodDecl*> helpers(m_arena);
        if(collectCpuRunnerHelpers(kernel, ownerPipeline, helpers))
            emitGpuCpuHelperMethods(out, ownerPipeline, helpers);

        b8 needsRawRead = false;
        b8 needsRawWrite = false;
        auto scanRawKinds = [&](const auto& self, const TypeRef* tr, const b8 parentIsMut, const u32 depth) -> void{
            if(!tr || depth > 16u || tr->isFuncType)
                return;
            const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(tr);
            const TypeRef& eff = unwrapped ? *unwrapped : *tr;
            const MStringView baseName = m_symbols.resolveBaseTypeName(eff.name);
            const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
            if(hk == GpuHandleKind::RawBuffer || (hk == GpuHandleKind::RWRawBuffer && !parentIsMut))
                needsRawRead = true;
            else if(hk == GpuHandleKind::RWRawBuffer)
                needsRawWrite = true;
            else if(const ClassDecl* cls = m_symbols.findClass(baseName); cls && !cls->isExtern && !cls->isGpuPipeline){
                for(const FieldDecl* f : cls->fields){
                    if(f && !f->isStatic && f->type)
                        self(self, f->type, parentIsMut, depth + 1u);
                }
            }
        };
        for(usize pi = 0u; pi < kernel.params.size(); ++pi){
            const ParamDecl& kp = kernel.params[pi];
            if(!isSkippedStageIo(pi, kp))
                scanRawKinds(scanRawKinds, kp.type, kp.mode == ParamPassingMode::Mut || kp.mode == ParamPassingMode::Out, 0u);
        }
        const auto emitRawViewStruct = [&](const b8 isRW){
            out.append(isRW ? "    struct __AdhdCpuRawWrite final{\r\n" : "    struct __AdhdCpuRawRead final{\r\n");
            out.append(isRW ? "        const ::Span<::u8> data;\r\n        const bool isParallel = false;\r\n" : "        const ::Span<const ::u8> data;\r\n");
            out.append("        [[nodiscard]] constexpr ::b8 valid()const noexcept{ return data.data() != nullptr; }\r\n");
            out.append("        template<typename ElemT> [[nodiscard]] ElemT load(const ::u32 byteOffset)const noexcept{ ElemT __v{}; if(data.data() != nullptr && static_cast<::usize>(byteOffset) + sizeof(ElemT) <= data.size()) ::std::memcpy(&__v, data.data() + byteOffset, sizeof(ElemT)); return __v; }\r\n");
            out.append("        template<typename ElemT> [[nodiscard]] ElemT loadUniform(const ::u32 byteOffset)const noexcept{ return load<ElemT>(byteOffset); }\r\n");
            out.append("        [[nodiscard]] ::u32 loadU32(const ::u32 byteOffset)const noexcept{ return load<::u32>(byteOffset); }\r\n");
            out.append("        [[nodiscard]] ::u32 loadU32Uniform(const ::u32 byteOffset)const noexcept{ return load<::u32>(byteOffset); }\r\n");
            out.append("        [[nodiscard]] ::UInt2U loadU32x2(const ::u32 byteOffset)const noexcept{ return ::UInt2U(loadU32(byteOffset), loadU32(byteOffset + 4u)); }\r\n");
            out.append("        [[nodiscard]] ::UInt2U loadU32x2Uniform(const ::u32 byteOffset)const noexcept{ return loadU32x2(byteOffset); }\r\n");
            out.append("        [[nodiscard]] ::UInt3U loadU32x3(const ::u32 byteOffset)const noexcept{ return ::UInt3U(loadU32(byteOffset), loadU32(byteOffset + 4u), loadU32(byteOffset + 8u)); }\r\n");
            out.append("        [[nodiscard]] ::UInt3U loadU32x3Uniform(const ::u32 byteOffset)const noexcept{ return loadU32x3(byteOffset); }\r\n");
            out.append("        [[nodiscard]] ::UInt4 loadU32x4(const ::u32 byteOffset)const noexcept{ const ::UInt4U __u = load<::UInt4U>(byteOffset); return ::UInt4(__u.x, __u.y, __u.z, __u.w); }\r\n");
            out.append("        [[nodiscard]] ::UInt4 loadU32x4Uniform(const ::u32 byteOffset)const noexcept{ return loadU32x4(byteOffset); }\r\n");
            if(isRW){
                out.append("        template<typename ElemT> void store(const ::u32 byteOffset, const ElemT& v)const noexcept{ if(data.data() != nullptr && static_cast<::usize>(byteOffset) + sizeof(ElemT) <= data.size()) ::std::memcpy(data.data() + byteOffset, &v, sizeof(ElemT)); }\r\n");
                out.append("        template<typename ElemT> void storeUniform(const ::u32 byteOffset, const ElemT& v)const noexcept{ store<ElemT>(byteOffset, v); }\r\n");
                out.append("        void storeU32(const ::u32 byteOffset, const ::u32 v)const noexcept{ store<::u32>(byteOffset, v); }\r\n");
                out.append("        void storeU32Uniform(const ::u32 byteOffset, const ::u32 v)const noexcept{ storeU32(byteOffset, v); }\r\n");
                out.append("        void storeU32x2(const ::u32 byteOffset, const ::UInt2U& v)const noexcept{ store<::UInt2U>(byteOffset, v); }\r\n");
                out.append("        void storeU32x2Uniform(const ::u32 byteOffset, const ::UInt2U& v)const noexcept{ storeU32x2(byteOffset, v); }\r\n");
                out.append("        void storeU32x3(const ::u32 byteOffset, const ::UInt3U& v)const noexcept{ store<::UInt3U>(byteOffset, v); }\r\n");
                out.append("        void storeU32x3Uniform(const ::u32 byteOffset, const ::UInt3U& v)const noexcept{ storeU32x3(byteOffset, v); }\r\n");
                out.append("        void storeU32x4(const ::u32 byteOffset, const ::UInt4& v)const noexcept{ storeU32(byteOffset, v.x); storeU32(byteOffset + 4u, v.y); storeU32(byteOffset + 8u, v.z); storeU32(byteOffset + 12u, v.w); }\r\n");
                out.append("        void storeU32x4Uniform(const ::u32 byteOffset, const ::UInt4& v)const noexcept{ storeU32x4(byteOffset, v); }\r\n");
                struct RawAtomicEntry final{ MStringView name; CpuAtomicOp::Enum op; };
                static constexpr RawAtomicEntry s_RawAtomicOps[] = {
                    { "atomicAdd",      CpuAtomicOp::Add      },
                    { "atomicAnd",      CpuAtomicOp::And      },
                    { "atomicOr",       CpuAtomicOp::Or       },
                    { "atomicXor",      CpuAtomicOp::Xor      },
                    { "atomicExchange", CpuAtomicOp::Exchange },
                    { "atomicMin",      CpuAtomicOp::Min      },
                    { "atomicMax",      CpuAtomicOp::Max      },
                };
                for(const RawAtomicEntry& entry : s_RawAtomicOps){
                    out.append("        [[nodiscard]] ::u32 ").append(entry.name)
                        .append("(const ::u32 byteOffset, const ::u32 v)const noexcept{ if(data.data() == nullptr || (byteOffset & 3u) != 0u || static_cast<::usize>(byteOffset) + sizeof(::u32) > data.size()) return 0u; auto& __r = *reinterpret_cast<::u32*>(data.data() + byteOffset); ::u32 __p{}; ");
                    EmitCpuAtomicBody(out, entry.op, "__r", "::u32", "v", {}, "isParallel", false, "__p");
                    out.append(" return __p; }\r\n");
                }
                out.append("        [[nodiscard]] ::u32 atomicCompareExchange(const ::u32 byteOffset, const ::u32 cmp, const ::u32 v)const noexcept{ if(data.data() == nullptr || (byteOffset & 3u) != 0u || static_cast<::usize>(byteOffset) + sizeof(::u32) > data.size()) return 0u; auto& __r = *reinterpret_cast<::u32*>(data.data() + byteOffset); ::u32 __p{}; ");
                EmitCpuAtomicBody(out, CpuAtomicOp::CompareExchange, "__r", "::u32", "v", "cmp", "isParallel", false, "__p");
                out.append(" return __p; }\r\n");
            }
            out.append("    };\r\n\r\n");
        };
        if(needsRawRead)
            emitRawViewStruct(false);
        if(needsRawWrite)
            emitRawViewStruct(true);

        emitTemplateHeader("bool IsParallel, typename ParallelForFn");
        out.append("    static void RunCpuImpl(");
        emitParamList(true, true, true);
        out.append(");\r\n\r\n");

        emitTemplateHeader("typename ParallelForFn");
        out.append("    static void RunCpuWith(");
        emitParamList(true, true, false);
        out.append("){\r\n        RunCpuImpl<true>(forEachIndex, ");
        emitForwardArgs();
        out.append(");\r\n    }\r\n\r\n");

        if(hasStructParams){
            emitTemplateHeader({});
            out.append("    static void RunCpu(");
            emitParamList(false, false, false);
            out.append("){\r\n");
            out.append("        RunCpuImpl<false>([](const ::u32 __adhd_n, auto&& __adhd_fn){\r\n");
            out.append("            for(::u32 __adhd_i = 0u; __adhd_i < __adhd_n; ++__adhd_i)\r\n");
            out.append("                __adhd_fn(__adhd_i);\r\n");
            out.append("        }, ");
            emitForwardArgs();
            out.append(");\r\n    }\r\n");
        }
        else{
            out.append("    static void RunCpu(");
            emitParamList(false, false, false);
            out.append(");\r\n");
        }
    }
    else if(kind == CpuRunnerEmitKind::DefRunCpu){
        out.append("void ");
        appendTargetStructPrefix();
        out.append("::RunCpu(");
        emitParamList(false, false, false);
        out.append("){\r\n");
    }
    else{
        emitTemplateHeader("bool IsParallel, typename ParallelForFn");
        out.append("inline void ");
        appendTargetStructPrefix();
        out.append("::RunCpuImpl(");
        emitParamList(true, true, true);
        out.append("){\r\n");
    }
}

void SourceEmitter::emitGpuKernelCpuRunnerImpl(MString& out, const MethodDecl& kernel, const ClassDecl* const ownerPipeline)const{
    const u8 dim = kernel.gpuKernelDim >= 1u && kernel.gpuKernelDim <= 3u ? kernel.gpuKernelDim : 1u;
    CpuRunnerEmitScope emitScope(*this);

    MVector<const MethodDecl*> helpers(m_arena);
    if(!collectCpuRunnerHelpers(kernel, ownerPipeline, helpers))
        return;

    const auto isSkippedStageIo = [&](const usize paramIndex, const ParamDecl& p)noexcept -> b8{
        return ownerPipeline != nullptr && GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*ownerPipeline, kernel, paramIndex, p, m_symbols);
    };

    auto emitCpuConstantHelperStruct = [&](const MStringView structName, const TypeRef& elemType){
        out.append("    struct ").append(structName).append(" final{\r\n");
        out.append("        const ");
        m_typeEmitter.emitTypeCpp(out, elemType);
        out.append("& value;\r\n");
        out.append("        [[nodiscard]] constexpr const ");
        m_typeEmitter.emitTypeCpp(out, elemType);
        out.append("& load()const noexcept{ return value; }\r\n");
        out.append("        [[nodiscard]] constexpr const ");
        m_typeEmitter.emitTypeCpp(out, elemType);
        out.append("& loadUniform()const noexcept{ return value; }\r\n");
        out.append("        [[nodiscard]] constexpr ::b8 valid()const noexcept{ return true; }\r\n");
        out.append("    };\r\n");
    };

    emitGpuKernelCpuRunnerSignature(out, kernel, CpuRunnerEmitKind::DefRunCpuImpl, ownerPipeline);
    for(usize pi = 0u; pi < kernel.params.size(); ++pi){
        const ParamDecl& p = kernel.params[pi];
        if(!p.type || isSkippedStageIo(pi, p))
            continue;
        const TypeRef* pUnwrapped = m_symbols.unwrapTypeAlias(p.type);
        const TypeRef& pEff = pUnwrapped ? *pUnwrapped : *p.type;
        const MStringView pBase = m_symbols.resolveBaseTypeName(pEff.name);
        const GpuHandleKind::Enum pHk = BuiltinTypeSemantics::ClassifyGpuHandleType(pBase);
        if(pHk == GpuHandleKind::Constant && pEff.templateArgs.size() == 1u && pEff.templateArgs[0].type){
            MString structName(m_arena);
            structName.append("__AdhdCpuConst_").append(p.name);
            emitCpuConstantHelperStruct(MStringView(structName.data(), structName.size()), *pEff.templateArgs[0].type);
            out.append("    const ").append(structName).append(" ").append(p.name).append("{ __adhd_arg_").append(p.name).append(" };\r\n");
        }
        else if(pHk == GpuHandleKind::RawBuffer || pHk == GpuHandleKind::RWRawBuffer){
            const b8 isRW = (pHk == GpuHandleKind::RWRawBuffer) && (p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out);
            out.append(isRW ? "    const __AdhdCpuRawWrite " : "    const __AdhdCpuRawRead ")
                .append(p.name).append("{ __adhd_arg_").append(p.name);
            if(isRW)
                out.append(", IsParallel");
            out.append(" };\r\n");
        }
        else if(GpuPartitionAnalyzer::IsGpuHandleStructType(*p.type, m_symbols)){
            if(const ClassDecl* pCls = m_symbols.findClass(pBase)){
                const auto classFieldsSpan = [](const ClassDecl& cls)noexcept -> Span<const FieldDecl* const>{
                    return cls.orderedFields.empty()
                        ? Span<const FieldDecl* const>(cls.fields.data(), cls.fields.size())
                        : Span<const FieldDecl* const>(cls.orderedFields.data(), cls.orderedFields.size());
                };
                const auto makeSubPrefix = [&](const MStringView prefix, const MStringView fieldName) -> MString{
                    MString subPrefix(prefix.data(), prefix.size(), m_arena);
                    subPrefix.push_back('_');
                    subPrefix.append(fieldName.data(), fieldName.size());
                    return subPrefix;
                };
                auto emitStructHelpersAndType = [&](const auto& self, const ClassDecl& cls, const MStringView prefix) -> void{
                    const Span<const FieldDecl* const> fields = classFieldsSpan(cls);
                    for(const FieldDecl* f : fields){
                        if(!f || f->isStatic || !f->type)
                            continue;
                        const TypeRef* fUnw = m_symbols.unwrapTypeAlias(f->type);
                        const TypeRef& fEff = fUnw ? *fUnw : *f->type;
                        const MStringView fBase = m_symbols.resolveBaseTypeName(fEff.name);
                        const GpuHandleKind::Enum fHk = BuiltinTypeSemantics::ClassifyGpuHandleType(fBase);
                        const MString subPrefix = makeSubPrefix(prefix, f->name);
                        if(fHk == GpuHandleKind::Constant && fEff.templateArgs.size() == 1u && fEff.templateArgs[0].type){
                            MString cName(m_arena);
                            cName.append("__AdhdCpuConst_").append(subPrefix);
                            emitCpuConstantHelperStruct(MStringView(cName.data(), cName.size()), *fEff.templateArgs[0].type);
                        }
                        else if(fHk == GpuHandleKind::None && GpuPartitionAnalyzer::ContainsGpuHandleField(fEff, m_symbols, false)){
                            if(const ClassDecl* subCls = m_symbols.findClass(fBase))
                                self(self, *subCls, MStringView(subPrefix.data(), subPrefix.size()));
                        }
                    }
                    out.append("    struct __AdhdCpuWrap_").append(prefix).append(" final{\r\n");
                    for(const FieldDecl* f : fields){
                        if(!f || f->isStatic || !f->type)
                            continue;
                        const TypeRef* fUnw = m_symbols.unwrapTypeAlias(f->type);
                        const TypeRef& fEff = fUnw ? *fUnw : *f->type;
                        const MStringView fBase = m_symbols.resolveBaseTypeName(fEff.name);
                        const GpuHandleKind::Enum fHk = BuiltinTypeSemantics::ClassifyGpuHandleType(fBase);
                        const MString subPrefix = makeSubPrefix(prefix, f->name);
                        if((fHk == GpuHandleKind::Span || fHk == GpuHandleKind::Buffer) && fEff.templateArgs.size() == 1u && fEff.templateArgs[0].type){
                            out.append("        const ::Span<");
                            if(p.mode != ParamPassingMode::Mut && p.mode != ParamPassingMode::Out)
                                out.append("const ");
                            m_typeEmitter.emitTypeCpp(out, *fEff.templateArgs[0].type);
                            out.append("> ").append(f->name).append(";\r\n");
                        }
                        else if(fHk == GpuHandleKind::RawBuffer || fHk == GpuHandleKind::RWRawBuffer){
                            const b8 isFieldRW = (fHk == GpuHandleKind::RWRawBuffer) && (p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out);
                            out.append(isFieldRW ? "        const __AdhdCpuRawWrite " : "        const __AdhdCpuRawRead ")
                                .append(f->name).append(";\r\n");
                        }
                        else if(fHk == GpuHandleKind::Constant){
                            out.append("        const __AdhdCpuConst_").append(subPrefix).append(" ").append(f->name).append(";\r\n");
                        }
                        else if(BuiltinTypeSemantics::IsGpuHandleCpuTextureCompatible(fHk) && fEff.templateArgs.size() == 1u && fEff.templateArgs[0].type){
                            out.append("        const ");
                            out.append(__hidden_adhd_source_emitter::CpuTextureCppTypePrefix(fHk));
                            if(__hidden_adhd_source_emitter::IsReadOnlyGpuTextureKind(fHk) || (p.mode != ParamPassingMode::Mut && p.mode != ParamPassingMode::Out))
                                out.append("const ");
                            m_typeEmitter.emitTypeCpp(out, *fEff.templateArgs[0].type);
                            out.append("> ").append(f->name).append(";\r\n");
                        }
                        else if(fHk == GpuHandleKind::Sampler || fHk == GpuHandleKind::SamplerComparison){
                            out.append("        ");
                            out.append(__hidden_adhd_source_emitter::CpuSamplerCppType(fHk));
                            out.append(f->name).append(";\r\n");
                        }
                        else if(GpuPartitionAnalyzer::ContainsGpuHandleField(fEff, m_symbols, false)){
                            out.append((p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out) ? "        __AdhdCpuWrap_" : "        const __AdhdCpuWrap_")
                                .append(subPrefix).append(" ").append(f->name).append(";\r\n");
                        }
                        else{
                            out.append("        ");
                            m_typeEmitter.emitTypeCpp(out, *f->type);
                            out.append(" ").append(f->name).append("{};\r\n");
                        }
                    }
                    out.append("    };\r\n");
                };
                auto emitStructInit = [&](const auto& self, const ClassDecl& cls, const MStringView srcExpr, const MStringView prefix) -> void{
                    out.append("{ ");
                    const Span<const FieldDecl* const> fields = classFieldsSpan(cls);
                    b8 firstInit = true;
                    for(const FieldDecl* f : fields){
                        if(!f || f->isStatic || !f->type)
                            continue;
                        if(!firstInit)
                            out.append(", ");
                        firstInit = false;
                        const TypeRef* fUnw = m_symbols.unwrapTypeAlias(f->type);
                        const TypeRef& fEff = fUnw ? *fUnw : *f->type;
                        const MStringView fBase = m_symbols.resolveBaseTypeName(fEff.name);
                        const GpuHandleKind::Enum fHk = BuiltinTypeSemantics::ClassifyGpuHandleType(fBase);
                        MString fieldSrc(srcExpr.data(), srcExpr.size(), m_arena);
                        fieldSrc.push_back('.');
                        fieldSrc.append(f->name.data(), f->name.size());
                        const MString subPrefix = makeSubPrefix(prefix, f->name);
                        if((fHk == GpuHandleKind::Span || fHk == GpuHandleKind::Buffer) && fEff.templateArgs.size() == 1u && fEff.templateArgs[0].type){
                            out.append("::Span<");
                            if(p.mode != ParamPassingMode::Mut && p.mode != ParamPassingMode::Out)
                                out.append("const ");
                            m_typeEmitter.emitTypeCpp(out, *fEff.templateArgs[0].type);
                            out.append(">(").append(fieldSrc).append(".data(), static_cast<::usize>(").append(fieldSrc).append(".size()))");
                        }
                        else if(fHk == GpuHandleKind::RawBuffer){
                            out.append("{ ::Span<const ::u8>(::__hidden_gpu_span::ResolveCpuRawSpan(static_cast<const ::std::remove_reference_t<decltype(").append(fieldSrc).append(")>&>(").append(fieldSrc).append("))) }");
                        }
                        else if(fHk == GpuHandleKind::RWRawBuffer){
                            if(p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out)
                                out.append("{ ::__hidden_gpu_span::ResolveCpuRawSpan(").append(fieldSrc).append("), IsParallel }");
                            else
                                out.append("{ ::Span<const ::u8>(::__hidden_gpu_span::ResolveCpuRawSpan(static_cast<const ::std::remove_reference_t<decltype(").append(fieldSrc).append(")>&>(").append(fieldSrc).append("))) }");
                        }
                        else if(fHk == GpuHandleKind::Constant){
                            out.append("{ ").append(fieldSrc).append(" }");
                        }
                        else if(BuiltinTypeSemantics::IsGpuHandleCpuTextureCompatible(fHk) && fEff.templateArgs.size() == 1u && fEff.templateArgs[0].type){
                            out.append(__hidden_adhd_source_emitter::CpuTextureCppTypePrefix(fHk));
                            if(__hidden_adhd_source_emitter::IsReadOnlyGpuTextureKind(fHk) || (p.mode != ParamPassingMode::Mut && p.mode != ParamPassingMode::Out))
                                out.append("const ");
                            m_typeEmitter.emitTypeCpp(out, *fEff.templateArgs[0].type);
                            out.append(">(").append(fieldSrc).append(")");
                        }
                        else if(fHk == GpuHandleKind::Sampler || fHk == GpuHandleKind::SamplerComparison){
                            out.append(fieldSrc.data(), fieldSrc.size());
                        }
                        else if(GpuPartitionAnalyzer::ContainsGpuHandleField(fEff, m_symbols, false)){
                            if(const ClassDecl* subCls = m_symbols.findClass(fBase))
                                self(self, *subCls, MStringView(fieldSrc.data(), fieldSrc.size()), MStringView(subPrefix.data(), subPrefix.size()));
                            else
                                out.append("{}");
                        }
                        else{
                            out.append(fieldSrc.data(), fieldSrc.size());
                        }
                    }
                    out.append(" }");
                };
                emitStructHelpersAndType(emitStructHelpersAndType, *pCls, p.name);
                MString rootSrc("__adhd_arg_", m_arena);
                rootSrc.append(p.name.data(), p.name.size());
                out.append((p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out) ? "    __AdhdCpuWrap_" : "    const __AdhdCpuWrap_");
                out.append(p.name).append(" ").append(p.name);
                emitStructInit(emitStructInit, *pCls, MStringView(rootSrc.data(), rootSrc.size()), p.name);
                out.append(";\r\n");
            }
        }
    }
    MVector<ParamDecl> forwardedParams(m_arena);
    forwardedParams.reserve(kernel.params.size());
    for(usize pi = 0u; pi < kernel.params.size(); ++pi){
        if(!isSkippedStageIo(pi, kernel.params[pi]))
            forwardedParams.push_back(kernel.params[pi]);
    }
    emitUnusedParamSuppressions(out, forwardedParams, kernel.body, 1u);

    const b8 hasGroupShared = GpuPartitionAnalyzer::CpuRunnerHasGroupShared(kernel, m_symbols, ownerPipeline);
    const b8 usesGroupSync = GpuPartitionAnalyzer::CpuRunnerUsesGroupSync(kernel, m_symbols, ownerPipeline);
    const b8 usesWaveSync = GpuPartitionAnalyzer::CpuRunnerUsesWaveSync(kernel, m_symbols, ownerPipeline);
    const b8 usesWorkgroupCoords = GpuPartitionAnalyzer::CpuRunnerUsesWorkgroupCoords(kernel, m_symbols, ownerPipeline);
    const b8 usesCoroutine = usesGroupSync || usesWaveSync;
    const b8 useGroupLoop = (ownerPipeline != nullptr || hasGroupShared || usesCoroutine || usesWorkgroupCoords);

    if(useGroupLoop){
        const MStringView tgx = ownerPipeline ? MStringView("s_ComputeThreadGroupSizeX") : MStringView("s_ThreadGroupSizeX");
        const MStringView tgy = ownerPipeline ? MStringView("s_ComputeThreadGroupSizeY") : MStringView("s_ThreadGroupSizeY");
        const MStringView tgz = ownerPipeline ? MStringView("s_ComputeThreadGroupSizeZ") : MStringView("s_ThreadGroupSizeZ");
        MStringView gxExpr = "groupX";
        MStringView gyExpr = "groupY";
        if(ownerPipeline){
            out.append("    if(groupX == 0u || groupY == 0u || groupZ == 0u)\r\n        return;\r\n");
            out.append("    const ::u32 __adhd_gxy = groupX * groupY;\r\n");
            out.append("    const ::u32 __adhd_total_groups = __adhd_gxy * groupZ;\r\n");
        }
        else{
            out.append("    if(countX == 0u");
            if(dim >= 2u) out.append(" || countY == 0u");
            if(dim >= 3u) out.append(" || countZ == 0u");
            out.append(")\r\n        return;\r\n");
            out.append("    const ::u32 __adhd_gx = (countX + ").append(tgx).append(" - 1u) / ").append(tgx).append(";\r\n");
            out.append(dim >= 2u
                ? MString("    const ::u32 __adhd_gy = (countY + ", m_arena).append(tgy).append(" - 1u) / ").append(tgy).append(";\r\n")
                : MString("    constexpr ::u32 __adhd_gy = 1u;\r\n", m_arena));
            out.append(dim >= 3u
                ? MString("    const ::u32 __adhd_gz = (countZ + ", m_arena).append(tgz).append(" - 1u) / ").append(tgz).append(";\r\n")
                : MString("    constexpr ::u32 __adhd_gz = 1u;\r\n", m_arena));
            out.append("    const ::u32 __adhd_gxy = __adhd_gx * __adhd_gy;\r\n");
            out.append("    const ::u32 __adhd_total_groups = __adhd_gxy * __adhd_gz;\r\n");
            gxExpr = "__adhd_gx";
            gyExpr = "__adhd_gy";
        }

        if(usesCoroutine){
            out.append("    struct __AdhdCpuLaneTask final{\r\n");
            out.append("        struct promise_type final{\r\n");
            if(usesWaveSync)
                out.append("            ::u8 waitKind = 0u;\r\n            ::u32 waitSite = 0u;\r\n            ::u32 waitEpoch = 0u;\r\n            void* waitAwaiter = nullptr;\r\n            void (*resolveWave)(void* const*, ::u32)noexcept = nullptr;\r\n");
            out.append("            static constexpr ::std::size_t FrameAlign()noexcept{ return (alignof(::SIMDVectorDouble) > alignof(::std::max_align_t)) ? alignof(::SIMDVectorDouble) : alignof(::std::max_align_t); }\r\n");
            out.append("            static void* operator new(const ::std::size_t size){ return ::operator new(size, ::std::align_val_t{ FrameAlign() }); }\r\n");
            out.append("            static void operator delete(void* const ptr, const ::std::size_t size)noexcept{ ::operator delete(ptr, size, ::std::align_val_t{ FrameAlign() }); }\r\n");
            out.append("            __AdhdCpuLaneTask get_return_object()noexcept{ return __AdhdCpuLaneTask{ ::std::coroutine_handle<promise_type>::from_promise(*this) }; }\r\n");
            out.append("            ::std::suspend_always initial_suspend()const noexcept{ return {}; }\r\n");
            out.append("            ::std::suspend_always final_suspend()const noexcept{ return {}; }\r\n");
            out.append("            void return_void()const noexcept{}\r\n");
            out.append("            void unhandled_exception()const noexcept{}\r\n");
            out.append("        };\r\n");
            out.append("        ::std::coroutine_handle<promise_type> handle{};\r\n");
            out.append("        explicit __AdhdCpuLaneTask(::std::coroutine_handle<promise_type> h = {})noexcept : handle(h){}\r\n");
            out.append("        __AdhdCpuLaneTask(__AdhdCpuLaneTask&& o)noexcept : handle(o.handle){ o.handle = {}; }\r\n");
            out.append("        __AdhdCpuLaneTask& operator=(__AdhdCpuLaneTask&& o)noexcept{ if(this != &o){ if(handle) handle.destroy(); handle = o.handle; o.handle = {}; } return *this; }\r\n");
            out.append("        __AdhdCpuLaneTask(const __AdhdCpuLaneTask&) = delete;\r\n");
            out.append("        __AdhdCpuLaneTask& operator=(const __AdhdCpuLaneTask&) = delete;\r\n");
            out.append("        ~__AdhdCpuLaneTask()noexcept{ if(handle) handle.destroy(); }\r\n");
            out.append("    };\r\n");
        }
        if(usesWaveSync){
            out.append("    struct __AdhdCpuWaveState final{\r\n");
            out.append("        ::u32 readyMask = 0u;\r\n");
            out.append("    };\r\n");
            out.append("    struct __AdhdCpuBarrierAwaiter final{\r\n");
            out.append("        bool await_ready()const noexcept{ return false; }\r\n");
            out.append("        void await_suspend(::std::coroutine_handle<typename __AdhdCpuLaneTask::promise_type> h)const noexcept{ auto& __p = h.promise(); __p.waitKind = 2u; __p.waitSite = 0u; __p.waitEpoch = 0u; __p.waitAwaiter = nullptr; __p.resolveWave = nullptr; }\r\n");
            out.append("        void await_resume()const noexcept{}\r\n");
            out.append("    };\r\n");
            out.append("    auto __adhd_wave_first_lane = [](__AdhdCpuWaveState& __w, const ::u32 __lane, const ::u32 __site, const ::u32 __epoch)noexcept{\r\n");
            out.append("        struct __Awaiter final{\r\n");
            out.append("            __AdhdCpuWaveState& wave; ::u32 lane; ::u32 site; ::u32 epoch;\r\n");
            out.append("            bool await_ready()const noexcept{ return false; }\r\n");
            out.append("            void await_suspend(::std::coroutine_handle<typename __AdhdCpuLaneTask::promise_type> h)noexcept{ auto& __p = h.promise(); __p.waitKind = 1u; __p.waitSite = site; __p.waitEpoch = epoch; __p.waitAwaiter = nullptr; __p.resolveWave = nullptr; }\r\n");
            out.append("            ::b8 await_resume()const noexcept{ return lane == static_cast<::u32>(::std::countr_zero(wave.readyMask)); }\r\n");
            out.append("        };\r\n");
            out.append("        return __Awaiter{ __w, __lane, __site, __epoch };\r\n");
            out.append("    };\r\n");
            out.append("    auto __adhd_wave_bool = [](auto __tag, __AdhdCpuWaveState& __w, const ::u32 __lane, const ::u32 __site, const ::u32 __epoch, const bool __pred)noexcept{\r\n");
            out.append("        constexpr int __Mode = decltype(__tag)::value;\r\n");
            out.append("        (void)__w;\r\n");
            out.append("        struct __Awaiter final{\r\n");
            out.append("            ::u32 lane; ::u32 site; ::u32 epoch; ::u8 pred; ::u32 resultU32 = 0u; ::b8 resultBool = false;\r\n");
            out.append("            static void Resolve(void* const* __awaiters, const ::u32 __readyMask)noexcept{\r\n");
            out.append("                ::u32 trueMask = 0u;\r\n");
            out.append("                ::u32 m = __readyMask;\r\n");
            out.append("                while(m != 0u){ const ::u32 li = static_cast<::u32>(::std::countr_zero(m)); m &= ~(1u << li); if(static_cast<const __Awaiter*>(__awaiters[li])->pred != 0u) trueMask |= (1u << li); }\r\n");
            out.append("                ::u32 w = __readyMask;\r\n");
            out.append("                while(w != 0u){\r\n");
            out.append("                    const ::u32 li = static_cast<::u32>(::std::countr_zero(w)); w &= ~(1u << li);\r\n");
            out.append("                    __Awaiter* __a = static_cast<__Awaiter*>(__awaiters[li]);\r\n");
            out.append("                    if constexpr(__Mode == 0) __a->resultU32 = static_cast<::u32>(::std::popcount(trueMask));\r\n");
            out.append("                    else if constexpr(__Mode == 1){ const ::u32 bm = (li == 0u) ? 0u : (trueMask & ((1u << li) - 1u)); __a->resultU32 = static_cast<::u32>(::std::popcount(bm)); }\r\n");
            out.append("                    else if constexpr(__Mode == 2) __a->resultBool = static_cast<::b8>(trueMask == __readyMask);\r\n");
            out.append("                    else __a->resultBool = static_cast<::b8>(trueMask != 0u);\r\n");
            out.append("                }\r\n");
            out.append("            }\r\n");
            out.append("            bool await_ready()const noexcept{ return false; }\r\n");
            out.append("            void await_suspend(::std::coroutine_handle<typename __AdhdCpuLaneTask::promise_type> h)noexcept{ (void)lane; auto& __p = h.promise(); __p.waitKind = 1u; __p.waitSite = site; __p.waitEpoch = epoch; __p.waitAwaiter = this; __p.resolveWave = &Resolve; }\r\n");
            out.append("            auto await_resume()const noexcept{ if constexpr(__Mode == 0 || __Mode == 1) return resultU32; else return resultBool; }\r\n");
            out.append("        };\r\n");
            out.append("        return __Awaiter{ __lane, __site, __epoch, __pred ? ::u8(1u) : ::u8(0u) };\r\n");
            out.append("    };\r\n");
            out.append("    auto __adhd_wave_read_first = [](__AdhdCpuWaveState& __w, const ::u32 __lane, const ::u32 __site, const ::u32 __epoch, const auto& __val)noexcept{\r\n");
            out.append("        using __ValT = ::std::remove_cvref_t<decltype(__val)>;\r\n");
            out.append("        (void)__w; (void)__lane;\r\n");
            out.append("        struct __Awaiter final{\r\n");
            out.append("            ::u32 site; ::u32 epoch; __ValT val; __ValT result{};\r\n");
            out.append("            static void Resolve(void* const* __awaiters, const ::u32 __readyMask)noexcept{\r\n");
            out.append("                const ::u32 first = static_cast<::u32>(::std::countr_zero(__readyMask));\r\n");
            out.append("                const __ValT __v = static_cast<const __Awaiter*>(__awaiters[first])->val;\r\n");
            out.append("                ::u32 w = __readyMask;\r\n");
            out.append("                while(w != 0u){ const ::u32 li = static_cast<::u32>(::std::countr_zero(w)); w &= ~(1u << li); static_cast<__Awaiter*>(__awaiters[li])->result = __v; }\r\n");
            out.append("            }\r\n");
            out.append("            bool await_ready()const noexcept{ return false; }\r\n");
            out.append("            void await_suspend(::std::coroutine_handle<typename __AdhdCpuLaneTask::promise_type> h)noexcept{ auto& __p = h.promise(); __p.waitKind = 1u; __p.waitSite = site; __p.waitEpoch = epoch; __p.waitAwaiter = this; __p.resolveWave = &Resolve; }\r\n");
            out.append("            __ValT await_resume()const noexcept{ return result; }\r\n");
            out.append("        };\r\n");
            out.append("        return __Awaiter{ __site, __epoch, __val };\r\n");
            out.append("    };\r\n");
            out.append("    auto __adhd_wave_read_at = [](__AdhdCpuWaveState& __w, const ::u32 __lane, const ::u32 __site, const ::u32 __epoch, const auto& __val, const ::u32 __targetLane)noexcept{\r\n");
            out.append("        using __ValT = ::std::remove_cvref_t<decltype(__val)>;\r\n");
            out.append("        (void)__w; (void)__lane;\r\n");
            out.append("        struct __Awaiter final{\r\n");
            out.append("            ::u32 site; ::u32 epoch; __ValT val; ::u32 targetLane; __ValT result{};\r\n");
            out.append("            static void Resolve(void* const* __awaiters, const ::u32 __readyMask)noexcept{\r\n");
            out.append("                ::u32 w = __readyMask;\r\n");
            out.append("                while(w != 0u){\r\n");
            out.append("                    const ::u32 li = static_cast<::u32>(::std::countr_zero(w)); w &= ~(1u << li);\r\n");
            out.append("                    __Awaiter* __a = static_cast<__Awaiter*>(__awaiters[li]);\r\n");
            out.append("                    if(__a->targetLane < 32u && (__readyMask & (1u << __a->targetLane)) != 0u)\r\n");
            out.append("                        __a->result = static_cast<const __Awaiter*>(__awaiters[__a->targetLane])->val;\r\n");
            out.append("                }\r\n");
            out.append("            }\r\n");
            out.append("            bool await_ready()const noexcept{ return false; }\r\n");
            out.append("            void await_suspend(::std::coroutine_handle<typename __AdhdCpuLaneTask::promise_type> h)noexcept{ auto& __p = h.promise(); __p.waitKind = 1u; __p.waitSite = site; __p.waitEpoch = epoch; __p.waitAwaiter = this; __p.resolveWave = &Resolve; }\r\n");
            out.append("            __ValT await_resume()const noexcept{ return result; }\r\n");
            out.append("        };\r\n");
            out.append("        return __Awaiter{ __site, __epoch, __val, __targetLane };\r\n");
            out.append("    };\r\n");
            out.append("    auto __adhd_wave_reduce = [](auto __tag, __AdhdCpuWaveState& __w, const ::u32 __lane, const ::u32 __site, const ::u32 __epoch, const auto& __val)noexcept{\r\n");
            out.append("        constexpr int __Op = decltype(__tag)::value;\r\n");
            out.append("        using __ValT = ::std::remove_cvref_t<decltype(__val)>;\r\n");
            out.append("        (void)__w; (void)__lane;\r\n");
            out.append("        struct __Awaiter final{\r\n");
            out.append("            ::u32 site; ::u32 epoch; __ValT val; __ValT result{};\r\n");
            out.append("            static void Resolve(void* const* __awaiters, const ::u32 __readyMask)noexcept{\r\n");
            out.append("                const auto __applyScalar = [](auto& __a, const auto& __b)noexcept{\r\n");
            out.append("                    using __S = ::std::remove_cvref_t<decltype(__a)>;\r\n");
            out.append("                    if constexpr(__Op == 0 || __Op == 5 || __Op == 8) __a = static_cast<__S>(__a + __b);\r\n");
            out.append("                    else if constexpr(__Op == 1 || __Op == 6 || __Op == 9){ if(__b < __a) __a = __b; }\r\n");
            out.append("                    else if constexpr(__Op == 2 || __Op == 7 || __Op == 10){ if(__b > __a) __a = __b; }\r\n");
            out.append("                    else if constexpr(__Op == 3){ if constexpr(::std::is_integral_v<__S>) __a = static_cast<__S>(__a | __b); }\r\n");
            out.append("                    else if constexpr(__Op == 4){ if constexpr(::std::is_integral_v<__S>) __a = static_cast<__S>(__a & __b); }\r\n");
            out.append("                };\r\n");
            out.append("                const auto __applyVal = [&](__ValT& __acc, const __ValT& __cur)noexcept{\r\n");
            out.append("                    if constexpr(::std::is_same_v<__ValT, ::SIMDVectorSingle>){\r\n");
            out.append("                        if constexpr(__Op == 0) __acc = ::VectorAdd(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 1) __acc = ::VectorMin(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 2) __acc = ::VectorMax(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 3) __acc = ::VectorOrInt(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 4) __acc = ::VectorAndInt(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 5 || __Op == 8) __acc = ::VectorAddInt(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 6) __acc = ::VectorMinInt(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 7) __acc = ::VectorMaxInt(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 9) __acc = ::VectorMinUInt(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 10) __acc = ::VectorMaxUInt(__acc, __cur);\r\n");
            out.append("                    }\r\n");
            out.append("                    else if constexpr(::std::is_same_v<__ValT, ::SIMDVectorDouble>){\r\n");
            out.append("                        if constexpr(__Op == 0) __acc = ::VectorDoubleAdd(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 1) __acc = ::VectorDoubleMin(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 2) __acc = ::VectorDoubleMax(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 3) __acc = ::VectorDoubleOrInt(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 4) __acc = ::VectorDoubleAndInt(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 5 || __Op == 8) __acc = ::VectorDoubleAddInt(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 6) __acc = ::VectorDoubleMinInt(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 7) __acc = ::VectorDoubleMaxInt(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 9) __acc = ::VectorDoubleMinUInt(__acc, __cur);\r\n");
            out.append("                        else if constexpr(__Op == 10) __acc = ::VectorDoubleMaxUInt(__acc, __cur);\r\n");
            out.append("                    }\r\n");
            out.append("                    else if constexpr(requires{ __acc.x; __acc.y; }){\r\n");
            out.append("                        __applyScalar(__acc.x, __cur.x);\r\n");
            out.append("                        __applyScalar(__acc.y, __cur.y);\r\n");
            out.append("                        if constexpr(requires{ __acc.z; }) __applyScalar(__acc.z, __cur.z);\r\n");
            out.append("                        if constexpr(requires{ __acc.w; }) __applyScalar(__acc.w, __cur.w);\r\n");
            out.append("                    }\r\n");
            out.append("                    else{\r\n");
            out.append("                        __applyScalar(__acc, __cur);\r\n");
            out.append("                    }\r\n");
            out.append("                };\r\n");
            out.append("                ::u32 m = __readyMask;\r\n");
            out.append("                const ::u32 first = static_cast<::u32>(::std::countr_zero(m));\r\n");
            out.append("                __ValT acc = static_cast<const __Awaiter*>(__awaiters[first])->val;\r\n");
            out.append("                m &= ~(1u << first);\r\n");
            out.append("                while(m != 0u){ const ::u32 li = static_cast<::u32>(::std::countr_zero(m)); m &= ~(1u << li); __applyVal(acc, static_cast<const __Awaiter*>(__awaiters[li])->val); }\r\n");
            out.append("                ::u32 w = __readyMask;\r\n");
            out.append("                while(w != 0u){ const ::u32 li = static_cast<::u32>(::std::countr_zero(w)); w &= ~(1u << li); static_cast<__Awaiter*>(__awaiters[li])->result = acc; }\r\n");
            out.append("            }\r\n");
            out.append("            bool await_ready()const noexcept{ return false; }\r\n");
            out.append("            void await_suspend(::std::coroutine_handle<typename __AdhdCpuLaneTask::promise_type> h)noexcept{ auto& __p = h.promise(); __p.waitKind = 1u; __p.waitSite = site; __p.waitEpoch = epoch; __p.waitAwaiter = this; __p.resolveWave = &Resolve; }\r\n");
            out.append("            __ValT await_resume()const noexcept{ return result; }\r\n");
            out.append("        };\r\n");
            out.append("        return __Awaiter{ __site, __epoch, __val };\r\n");
            out.append("    };\r\n");
            out.append("    (void)__adhd_wave_first_lane; (void)__adhd_wave_bool; (void)__adhd_wave_read_first; (void)__adhd_wave_read_at; (void)__adhd_wave_reduce;\r\n");
        }

        const auto emitSemanticLocals = [&](const u32 bodyIndent){
            if(!ownerPipeline)
                return;
            for(usize pi = 0u; pi < kernel.params.size(); ++pi){
                const ParamDecl& p = kernel.params[pi];
                if(!p.type || !isSkippedStageIo(pi, p))
                    continue;
                const GpuComputeSemanticKind::Enum sem = GpuPartitionAnalyzer::ClassifyGpuComputeSemantic(p.shaderSemantic);
                if(sem == GpuComputeSemanticKind::None)
                    continue;
                const TypeRef* unw = m_symbols.unwrapTypeAlias(p.type);
                const MStringView baseName = m_symbols.resolveBaseTypeName(unw ? unw->name : p.type->name);
                emitIndent(out, bodyIndent);
                out.append("const ");
                m_typeEmitter.emitTypeCpp(out, *p.type);
                out.push_back(' ');
                out.append(p.name.data(), p.name.size());
                out.append(" = ");
                if(sem == GpuComputeSemanticKind::GroupIndex){
                    out.append("__adhd_gidx");
                }
                else{
                    const MStringView px = (sem == GpuComputeSemanticKind::DispatchThreadId)
                        ? MStringView("__adhd_tid_x")
                        : ((sem == GpuComputeSemanticKind::GroupId) ? MStringView("__adhd_gid_x") : MStringView("__adhd_ltid_x"));
                    const MStringView py = (sem == GpuComputeSemanticKind::DispatchThreadId)
                        ? MStringView("__adhd_tid_y")
                        : ((sem == GpuComputeSemanticKind::GroupId) ? MStringView("__adhd_gid_y") : MStringView("__adhd_ltid_y"));
                    const MStringView pz = (sem == GpuComputeSemanticKind::DispatchThreadId)
                        ? MStringView("__adhd_tid_z")
                        : ((sem == GpuComputeSemanticKind::GroupId) ? MStringView("__adhd_gid_z") : MStringView("__adhd_ltid_z"));
                    if(baseName == "u32x3u")
                        out.append("::UInt3U(").append(px).append(", ").append(py).append(", ").append(pz).push_back(')');
                    else if(baseName == "u32x2u")
                        out.append("::UInt2U(").append(px).append(", ").append(py).push_back(')');
                    else
                        out.append(px.data(), px.size());
                }
                out.append(";\r\n");
                emitIndent(out, bodyIndent);
                out.append("(void)").append(p.name).append(";\r\n");
            }
        };

        HashMap<MStringView, MString, MetaArena, MStringViewHash> gsRemap(m_arena);
        u32 gsCounter = 0u;
        const auto emitHoistedGroupShared = [&](const auto& self, const Span<const Stmt* const> stmts) -> void{
            for(const Stmt* s : stmts){
                if(!s)
                    continue;
                if(s->kind == StmtKind::VarDecl && s->isGroupShared){
                    MString remapped("__adhd_gs_", m_arena);
                    AppendUnsignedDecimal(remapped, gsCounter++);
                    remapped.push_back('_');
                    remapped.append(s->name.data(), s->name.size());
                    gsRemap.emplace(s->name, remapped);
                    emitHoistedGroupSharedVarDecl(out, *s, MStringView(remapped.data(), remapped.size()), 2u);
                    continue;
                }
                if(s->initStmt){
                    const Stmt* const initPtr = s->initStmt;
                    self(self, Span<const Stmt* const>(&initPtr, 1u));
                }
                self(self, Span<const Stmt* const>(s->statements.data(), s->statements.size()));
                self(self, Span<const Stmt* const>(s->elseStatements.data(), s->elseStatements.size()));
                for(const SwitchCase& sc : s->switchCases)
                    self(self, Span<const Stmt* const>(sc.statements.data(), sc.statements.size()));
            }
        };

        out.append("    forEachIndex(__adhd_total_groups, [&](const ::u32 __adhd_glinear){\r\n");
        emitHoistedGroupShared(emitHoistedGroupShared, Span<const Stmt* const>(kernel.body.data(), kernel.body.size()));

        if(usesCoroutine){
            out.append("        const ::u32 __adhd_grp_z = __adhd_glinear / __adhd_gxy;\r\n");
            out.append("        const ::u32 __adhd_grem = __adhd_glinear % __adhd_gxy;\r\n");
            out.append("        const ::u32 __adhd_grp_y = __adhd_grem / ").append(gxExpr).append(";\r\n");
            out.append("        const ::u32 __adhd_grp_x = __adhd_grem % ").append(gxExpr).append(";\r\n");
            if(!ownerPipeline)
                out.append("        (void)").append(gyExpr).append(";\r\n");
            out.append("        constexpr ::u32 __adhd_group_lanes = ").append(tgx).append(" * ").append(tgy).append(" * ").append(tgz).append(";\r\n");
            if(usesWaveSync){
                out.append("        constexpr ::u32 __adhd_wave_count = (__adhd_group_lanes + 31u) / 32u;\r\n");
                out.append("        __AdhdCpuWaveState __adhd_waves[__adhd_wave_count]{};\r\n");
            }
            out.append("        auto __adhd_make_lane = [&](const ::u32 __adhd_gid_x, const ::u32 __adhd_gid_y, const ::u32 __adhd_gid_z, const ::u32 __adhd_ltid_x, const ::u32 __adhd_ltid_y, const ::u32 __adhd_ltid_z, const ::u32 __adhd_tid_x, const ::u32 __adhd_tid_y, const ::u32 __adhd_tid_z, const ::u32 __adhd_gidx) -> __AdhdCpuLaneTask {\r\n");
            out.append("            (void)__adhd_gid_x; (void)__adhd_gid_y; (void)__adhd_gid_z;\r\n");
            out.append("            (void)__adhd_ltid_x; (void)__adhd_ltid_y; (void)__adhd_ltid_z;\r\n");
            out.append("            (void)__adhd_tid_x; (void)__adhd_tid_y; (void)__adhd_tid_z; (void)__adhd_gidx;\r\n");
            if(usesWaveSync)
                out.append("            ::u32 __adhd_wave_epoch = 0u;\r\n            (void)__adhd_wave_epoch;\r\n");
            if(!ownerPipeline){
                out.append("            if(__adhd_tid_x >= countX");
                if(dim >= 2u) out.append(" || __adhd_tid_y >= countY");
                if(dim >= 3u) out.append(" || __adhd_tid_z >= countZ");
                out.append(")\r\n                co_return;\r\n");
            }
            else{
                emitSemanticLocals(3u);
            }
            emitScope.activateRunner(&helpers, ownerPipeline, true, usesWaveSync, &gsRemap);
            emitStatementList(out, kernel.body, 3u);
            out.append("            co_return;\r\n        };\r\n");
            out.append("        __AdhdCpuLaneTask __adhd_lanes[__adhd_group_lanes];\r\n");
            out.append("        for(::u32 __adhd_lz = 0u; __adhd_lz < ").append(tgz).append("; ++__adhd_lz){\r\n");
            out.append("            for(::u32 __adhd_ly = 0u; __adhd_ly < ").append(tgy).append("; ++__adhd_ly){\r\n");
            out.append("                for(::u32 __adhd_lx = 0u; __adhd_lx < ").append(tgx).append("; ++__adhd_lx){\r\n");
            out.append("                    const ::u32 __adhd_tx = __adhd_grp_x * ").append(tgx).append(" + __adhd_lx;\r\n");
            out.append("                    const ::u32 __adhd_ty = __adhd_grp_y * ").append(tgy).append(" + __adhd_ly;\r\n");
            out.append("                    const ::u32 __adhd_tz = __adhd_grp_z * ").append(tgz).append(" + __adhd_lz;\r\n");
            out.append("                    const ::u32 __adhd_li = (__adhd_lz * ").append(tgy).append(" + __adhd_ly) * ").append(tgx).append(" + __adhd_lx;\r\n");
            out.append("                    __adhd_lanes[__adhd_li] = __adhd_make_lane(__adhd_grp_x, __adhd_grp_y, __adhd_grp_z, __adhd_lx, __adhd_ly, __adhd_lz, __adhd_tx, __adhd_ty, __adhd_tz, __adhd_li);\r\n");
            out.append("                }\r\n            }\r\n        }\r\n");
            if(usesWaveSync){
                out.append("        while(true){\r\n");
                out.append("            ::b8 __adhd_progressed = true;\r\n");
                out.append("            while(__adhd_progressed){\r\n");
                out.append("                __adhd_progressed = false;\r\n");
                out.append("                for(::u32 __adhd_li = 0u; __adhd_li < __adhd_group_lanes; ++__adhd_li){\r\n");
                out.append("                    auto& __adhd_h = __adhd_lanes[__adhd_li].handle;\r\n");
                out.append("                    if(__adhd_h && !__adhd_h.done() && __adhd_h.promise().waitKind == 0u){\r\n");
                out.append("                        __adhd_h.resume();\r\n");
                out.append("                        __adhd_progressed = true;\r\n");
                out.append("                    }\r\n");
                out.append("                }\r\n");
                out.append("            }\r\n");
                out.append("            ::b8 __adhd_resolved_wave = false;\r\n");
                out.append("            for(::u32 __adhd_wi = 0u; __adhd_wi < __adhd_wave_count; ++__adhd_wi){\r\n");
                out.append("                const ::u32 __adhd_base = __adhd_wi * 32u;\r\n");
                out.append("                const ::u32 __adhd_end = (__adhd_base + 32u < __adhd_group_lanes) ? (__adhd_base + 32u) : __adhd_group_lanes;\r\n");
                out.append("                ::u64 __adhd_target_key = ~::u64(0u);\r\n");
                out.append("                for(::u32 __adhd_li = __adhd_base; __adhd_li < __adhd_end; ++__adhd_li){\r\n");
                out.append("                    auto& __adhd_h = __adhd_lanes[__adhd_li].handle;\r\n");
                out.append("                    if(__adhd_h && !__adhd_h.done() && __adhd_h.promise().waitKind == 1u){\r\n");
                out.append("                        const auto& __adhd_p = __adhd_h.promise();\r\n");
                out.append("                        const ::u64 __adhd_key = (static_cast<::u64>(__adhd_p.waitEpoch) << 32u) | static_cast<::u64>(__adhd_p.waitSite);\r\n");
                out.append("                        if(__adhd_key < __adhd_target_key)\r\n");
                out.append("                            __adhd_target_key = __adhd_key;\r\n");
                out.append("                    }\r\n");
                out.append("                }\r\n");
                out.append("                if(__adhd_target_key != ~::u64(0u)){\r\n");
                out.append("                    ::u32 __adhd_mask = 0u;\r\n");
                out.append("                    void* __adhd_waiters[32u]{};\r\n");
                out.append("                    void (*__adhd_resolve)(void* const*, ::u32)noexcept = nullptr;\r\n");
                out.append("                    for(::u32 __adhd_li = __adhd_base; __adhd_li < __adhd_end; ++__adhd_li){\r\n");
                out.append("                        auto& __adhd_h = __adhd_lanes[__adhd_li].handle;\r\n");
                out.append("                        if(__adhd_h && !__adhd_h.done() && __adhd_h.promise().waitKind == 1u){\r\n");
                out.append("                            auto& __adhd_p = __adhd_h.promise();\r\n");
                out.append("                            const ::u64 __adhd_key = (static_cast<::u64>(__adhd_p.waitEpoch) << 32u) | static_cast<::u64>(__adhd_p.waitSite);\r\n");
                out.append("                            if(__adhd_key == __adhd_target_key){\r\n");
                out.append("                                const ::u32 __adhd_wl = __adhd_li - __adhd_base;\r\n");
                out.append("                                __adhd_mask |= (1u << __adhd_wl);\r\n");
                out.append("                                __adhd_waiters[__adhd_wl] = __adhd_p.waitAwaiter;\r\n");
                out.append("                                if(!__adhd_resolve)\r\n");
                out.append("                                    __adhd_resolve = __adhd_p.resolveWave;\r\n");
                out.append("                                __adhd_p.waitKind = 0u;\r\n");
                out.append("                                __adhd_p.waitSite = 0u;\r\n");
                out.append("                                __adhd_p.waitEpoch = 0u;\r\n");
                out.append("                                __adhd_p.waitAwaiter = nullptr;\r\n");
                out.append("                                __adhd_p.resolveWave = nullptr;\r\n");
                out.append("                            }\r\n");
                out.append("                        }\r\n");
                out.append("                    }\r\n");
                out.append("                    __adhd_waves[__adhd_wi].readyMask = __adhd_mask;\r\n");
                out.append("                    if(__adhd_resolve)\r\n");
                out.append("                        __adhd_resolve(__adhd_waiters, __adhd_mask);\r\n");
                out.append("                    __adhd_resolved_wave = true;\r\n");
                out.append("                }\r\n");
                out.append("            }\r\n");
                out.append("            if(__adhd_resolved_wave)\r\n                continue;\r\n");
                out.append("            ::b8 __adhd_released_barrier = false;\r\n");
                out.append("            for(::u32 __adhd_li = 0u; __adhd_li < __adhd_group_lanes; ++__adhd_li){\r\n");
                out.append("                auto& __adhd_h = __adhd_lanes[__adhd_li].handle;\r\n");
                out.append("                if(__adhd_h && !__adhd_h.done() && __adhd_h.promise().waitKind == 2u){\r\n");
                out.append("                    __adhd_h.promise().waitKind = 0u;\r\n");
                out.append("                    __adhd_released_barrier = true;\r\n");
                out.append("                }\r\n");
                out.append("            }\r\n");
                out.append("            if(!__adhd_released_barrier)\r\n                break;\r\n");
                out.append("        }\r\n");
            }
            else{
                out.append("        ::b8 __adhd_any_running = true;\r\n");
                out.append("        while(__adhd_any_running){\r\n");
                out.append("            __adhd_any_running = false;\r\n");
                out.append("            for(::u32 __adhd_lane_i = 0u; __adhd_lane_i < __adhd_group_lanes; ++__adhd_lane_i){\r\n");
                out.append("                if(__adhd_lanes[__adhd_lane_i].handle && !__adhd_lanes[__adhd_lane_i].handle.done()){\r\n");
                out.append("                    __adhd_lanes[__adhd_lane_i].handle.resume();\r\n");
                out.append("                    if(!__adhd_lanes[__adhd_lane_i].handle.done())\r\n");
                out.append("                        __adhd_any_running = true;\r\n");
                out.append("                }\r\n            }\r\n        }\r\n");
            }
            out.append("    });\r\n}\r\n\r\n");
        }
        else{
            out.append("        const ::u32 __adhd_gid_z = __adhd_glinear / __adhd_gxy;\r\n");
            out.append("        const ::u32 __adhd_grem = __adhd_glinear % __adhd_gxy;\r\n");
            out.append("        const ::u32 __adhd_gid_y = __adhd_grem / ").append(gxExpr).append(";\r\n");
            out.append("        const ::u32 __adhd_gid_x = __adhd_grem % ").append(gxExpr).append(";\r\n");
            if(!ownerPipeline)
                out.append("        (void)").append(gyExpr).append(";\r\n");
            out.append("        for(::u32 __adhd_ltid_z = 0u; __adhd_ltid_z < ").append(tgz).append("; ++__adhd_ltid_z){\r\n");
            out.append("            for(::u32 __adhd_ltid_y = 0u; __adhd_ltid_y < ").append(tgy).append("; ++__adhd_ltid_y){\r\n");
            out.append("                for(::u32 __adhd_ltid_x = 0u; __adhd_ltid_x < ").append(tgx).append("; ++__adhd_ltid_x){\r\n");
            out.append("                    const ::u32 __adhd_tid_x = __adhd_gid_x * ").append(tgx).append(" + __adhd_ltid_x;\r\n");
            out.append("                    const ::u32 __adhd_tid_y = __adhd_gid_y * ").append(tgy).append(" + __adhd_ltid_y;\r\n");
            out.append("                    const ::u32 __adhd_tid_z = __adhd_gid_z * ").append(tgz).append(" + __adhd_ltid_z;\r\n");
            out.append("                    const ::u32 __adhd_gidx = (__adhd_ltid_z * ").append(tgy).append(" + __adhd_ltid_y) * ").append(tgx).append(" + __adhd_ltid_x;\r\n");
            out.append("                    (void)__adhd_tid_x; (void)__adhd_tid_y; (void)__adhd_tid_z;\r\n");
            out.append("                    (void)__adhd_ltid_x; (void)__adhd_ltid_y; (void)__adhd_ltid_z;\r\n");
            out.append("                    (void)__adhd_gid_x; (void)__adhd_gid_y; (void)__adhd_gid_z; (void)__adhd_gidx;\r\n");
            if(!ownerPipeline){
                out.append("                    if(__adhd_tid_x >= countX");
                if(dim >= 2u) out.append(" || __adhd_tid_y >= countY");
                if(dim >= 3u) out.append(" || __adhd_tid_z >= countZ");
                out.append(")\r\n                        continue;\r\n");
            }
            else{
                emitSemanticLocals(5u);
            }
            out.append("                    [&]() -> void {\r\n");
            emitScope.activateRunner(&helpers, ownerPipeline, false, false, &gsRemap);
            emitStatementList(out, kernel.body, 6u);
            out.append("                    }();\r\n");
            out.append("                }\r\n            }\r\n        }\r\n    });\r\n}\r\n\r\n");
        }
    }
    else{
        out.append("    if(countX == 0u");
        if(dim >= 2u)
            out.append(" || countY == 0u");
        if(dim >= 3u)
            out.append(" || countZ == 0u");
        out.append(")\r\n        return;\r\n");

        if(dim == 1u){
            out.append("    forEachIndex(countX, [&](const ::u32 __adhd_tid_x){\r\n");
            out.append("        constexpr ::u32 __adhd_tid_y = 0u;\r\n        constexpr ::u32 __adhd_tid_z = 0u;\r\n");
        }
        else if(dim == 2u){
            out.append("    const ::u32 __adhd_total = countX * countY;\r\n");
            out.append("    forEachIndex(__adhd_total, [&](const ::u32 __adhd_linear){\r\n");
            out.append("        const ::u32 __adhd_tid_x = __adhd_linear % countX;\r\n");
            out.append("        const ::u32 __adhd_tid_y = __adhd_linear / countX;\r\n");
            out.append("        constexpr ::u32 __adhd_tid_z = 0u;\r\n");
        }
        else{
            out.append("    const ::u32 __adhd_xy = countX * countY;\r\n");
            out.append("    const ::u32 __adhd_total = __adhd_xy * countZ;\r\n");
            out.append("    forEachIndex(__adhd_total, [&](const ::u32 __adhd_linear){\r\n");
            out.append("        const ::u32 __adhd_tid_z = __adhd_linear / __adhd_xy;\r\n");
            out.append("        const ::u32 __adhd_rem = __adhd_linear % __adhd_xy;\r\n");
            out.append("        const ::u32 __adhd_tid_y = __adhd_rem / countX;\r\n");
            out.append("        const ::u32 __adhd_tid_x = __adhd_rem % countX;\r\n");
        }
        out.append("        constexpr ::u32 __adhd_ltid_x = 0u; constexpr ::u32 __adhd_ltid_y = 0u; constexpr ::u32 __adhd_ltid_z = 0u;\r\n");
        out.append("        constexpr ::u32 __adhd_gid_x = 0u; constexpr ::u32 __adhd_gid_y = 0u; constexpr ::u32 __adhd_gid_z = 0u; constexpr ::u32 __adhd_gidx = 0u;\r\n");
        out.append("        (void)__adhd_tid_x; (void)__adhd_tid_y; (void)__adhd_tid_z;\r\n");
        out.append("        (void)__adhd_ltid_x; (void)__adhd_ltid_y; (void)__adhd_ltid_z;\r\n");
        out.append("        (void)__adhd_gid_x; (void)__adhd_gid_y; (void)__adhd_gid_z; (void)__adhd_gidx;\r\n");

        emitScope.activateRunner(&helpers, nullptr, false, false);
        emitStatementList(out, kernel.body, 2u);
        out.append("    });\r\n}\r\n\r\n");
    }
}

void SourceEmitter::emitGpuKernelCpuRunner(MString& out, const MethodDecl& kernel, const ClassDecl* const ownerPipeline)const{
    const u8 dim = ownerPipeline ? 3u : (kernel.gpuKernelDim >= 1u && kernel.gpuKernelDim <= 3u ? kernel.gpuKernelDim : 1u);
    emitGpuKernelCpuRunnerSignature(out, kernel, CpuRunnerEmitKind::DefRunCpu, ownerPipeline);
    out.append("    RunCpuImpl<false>([](const ::u32 __adhd_n, auto&& __adhd_fn){\r\n");
    out.append("        for(::u32 __adhd_i = 0u; __adhd_i < __adhd_n; ++__adhd_i)\r\n");
    out.append("            __adhd_fn(__adhd_i);\r\n");
    out.append("    }, ");
    out.append(ownerPipeline ? "groupX" : "countX");
    if(dim >= 2u)
        out.append(ownerPipeline ? ", groupY" : ", countY");
    if(dim >= 3u)
        out.append(ownerPipeline ? ", groupZ" : ", countZ");
    for(usize pi = 0u; pi < kernel.params.size(); ++pi){
        const ParamDecl& p = kernel.params[pi];
        if(!p.type || (ownerPipeline != nullptr && GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*ownerPipeline, kernel, pi, p, m_symbols)))
            continue;
        out.append(", ");
        out.append(p.name.data(), p.name.size());
    }
    out.append(");\r\n}\r\n\r\n");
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


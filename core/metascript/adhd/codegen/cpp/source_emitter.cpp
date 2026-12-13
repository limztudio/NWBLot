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
#include <core/metascript/adhd/sema/const_eval.h>
#include <core/metascript/adhd/sema/gpu_partition_analyzer.h>
#include <core/metascript/adhd/sema/type_comparator.h>
#include <core/metascript/adhd/sema/type_layout_analyzer.h>
#include <core/metascript/literal_decoder.h>

#include <global/hash_utils.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_source_emitter{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] constexpr b8 IsNonFloatLiteralExpr(const Expr* const expr)noexcept{
    return expr && (expr->kind == ExprKind::IntegerLiteral || expr->kind == ExprKind::BoolLiteral || expr->kind == ExprKind::StringLiteral);
}

inline void AppendCpuStructMangledName(
    MString& out,
    const ClassDecl& cls,
    const Span<const TypeArg> concreteArgs,
    const CppTypeEmitter& typeEmitter,
    MetaArena& arena
){
    out.append("__AdhdCpuStruct_");
    out.append(cls.name.data(), cls.name.size());
    const b8 hasTmplArgs = !cls.templateParams.empty() && !concreteArgs.empty();
    if(cls.cppNamespace.empty() && !hasTmplArgs)
        return;

    u64 hash = s_Fnv64OffsetBasis;
    const auto mixSlice = [&](const MStringView s)noexcept{
        hash = UpdateFnv64TextExact(hash, s);
        hash = UpdateFnv64Byte(hash, 0x1fu);
    };
    mixSlice(cls.cppNamespace);
    mixSlice(cls.name);
    if(hasTmplArgs){
        MString raw(arena);
        typeEmitter.emitTypeArgListCpp(raw, concreteArgs);
        mixSlice(MStringView(raw.data(), raw.size()));
    }
    out.append("_h");
    static constexpr char kHex[] = "0123456789abcdef";
    for(u32 shift = 60u; ; shift -= 4u){
        out.push_back(kHex[(hash >> shift) & 0xfu]);
        if(shift == 0u)
            break;
    }
}

[[nodiscard]] b8 DetermineCpuHelperReturnIsMut(
    const MethodDecl& helper,
    const ClassDecl* const ownerPipeline,
    const SymbolTable& symbols
)noexcept{
    const auto isExprMutable = [&](const auto& selfExpr, const Expr& e)noexcept -> b8{
        switch(e.kind){
        case ExprKind::Identifier:{
            for(const ParamDecl& p : helper.params){
                if(p.name != e.text)
                    continue;
                if(p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out)
                    return true;
                if(p.type){
                    const TypeRef* unw = symbols.unwrapTypeAlias(p.type);
                    const MStringView bn = symbols.resolveBaseTypeName(unw ? unw->name : p.type->name);
                    if(BuiltinTypeSemantics::ClassifyGpuHandleType(bn) == GpuHandleKind::Constant)
                        return true;
                }
                return false;
            }
            if(const Stmt* d = e.resolvedLocalDecl){
                if(d->kind == StmtKind::ForRange || d->kind == StmtKind::ParallelForRange)
                    return d->rangeMode != ParamPassingMode::In;
                return !d->isConst;
            }
            if(symbols.findGlobalConstant(e.text) != nullptr)
                return false;
            return true;
        }
        case ExprKind::ThisMember:{
            if(helper.isConst)
                return false;
            if(ownerPipeline){
                if(const FieldDecl* f = SymbolTable::FindClassField(*ownerPipeline, e.text))
                    return !f->isConst;
            }
            return true;
        }
        case ExprKind::MemberAccess:{
            if(!e.lhs)
                return true;
            if(e.lhs->cachedTypeRef){
                const TypeRef* unw = symbols.unwrapTypeAlias(e.lhs->cachedTypeRef);
                const MStringView baseName = symbols.resolveBaseTypeName(unw ? unw->name : e.lhs->cachedTypeRef->name);
                if(const ClassDecl* cls = symbols.findClass(baseName)){
                    if(const FieldDecl* f = SymbolTable::FindClassField(*cls, e.text); f && f->isConst)
                        return false;
                }
            }
            return selfExpr(selfExpr, *e.lhs);
        }
        case ExprKind::Index:
            return !e.lhs || selfExpr(selfExpr, *e.lhs);
        case ExprKind::Cast:
            return !e.lhs || selfExpr(selfExpr, *e.lhs);
        case ExprKind::Call:{
            if(e.lhs && e.lhs->kind == ExprKind::MemberAccess && e.lhs->lhs){
                if(e.lhs->lhs->cachedTypeRef){
                    const TypeRef* unw = symbols.unwrapTypeAlias(e.lhs->lhs->cachedTypeRef);
                    const MStringView baseName = symbols.resolveBaseTypeName(unw ? unw->name : e.lhs->lhs->cachedTypeRef->name);
                    if(BuiltinTypeSemantics::ClassifyGpuHandleType(baseName) == GpuHandleKind::Constant)
                        return true;
                }
                return selfExpr(selfExpr, *e.lhs->lhs);
            }
            return true;
        }
        default:
            return true;
        }
    };

    b8 sawReturnExpr = false;
    b8 allMutable = true;
    const auto visitStmts = [&](const auto& selfStmt, const Span<const Stmt* const> stmts)noexcept -> void{
        for(const Stmt* const s : stmts){
            if(!s || !allMutable)
                continue;
            if(s->kind == StmtKind::Return && s->expr){
                sawReturnExpr = true;
                if(!isExprMutable(isExprMutable, *s->expr)){
                    allMutable = false;
                    return;
                }
            }
            if(s->initStmt){
                const Stmt* const p = s->initStmt;
                selfStmt(selfStmt, Span<const Stmt* const>(&p, 1u));
            }
            selfStmt(selfStmt, Span<const Stmt* const>(s->statements.data(), s->statements.size()));
            selfStmt(selfStmt, Span<const Stmt* const>(s->elseStatements.data(), s->elseStatements.size()));
            for(const SwitchCase& sc : s->switchCases)
                selfStmt(selfStmt, Span<const Stmt* const>(sc.statements.data(), sc.statements.size()));
        }
    };
    visitStmts(visitStmts, Span<const Stmt* const>(helper.body.data(), helper.body.size()));
    return !sawReturnExpr || allMutable;
}

struct AtomicNameEntry final{
    MStringView suffix;
    MStringView rawMethodName;
    SourceEmitter::CpuAtomicOp::Enum op;
};

inline constexpr Array<AtomicNameEntry, 9> s_AtomicOpEntries = {{
    { "Add",             "atomicAdd",             SourceEmitter::CpuAtomicOp::Add             },
    { "Mul",             "atomicMul",             SourceEmitter::CpuAtomicOp::Mul             },
    { "And",             "atomicAnd",             SourceEmitter::CpuAtomicOp::And             },
    { "Or",              "atomicOr",              SourceEmitter::CpuAtomicOp::Or              },
    { "Xor",             "atomicXor",             SourceEmitter::CpuAtomicOp::Xor             },
    { "Exchange",        "atomicExchange",        SourceEmitter::CpuAtomicOp::Exchange        },
    { "Min",             "atomicMin",             SourceEmitter::CpuAtomicOp::Min             },
    { "Max",             "atomicMax",             SourceEmitter::CpuAtomicOp::Max             },
    { "CompareExchange", "atomicCompareExchange", SourceEmitter::CpuAtomicOp::CompareExchange },
}};

[[nodiscard]] constexpr MStringView CpuSamplerCppType(const GpuHandleKind::Enum hk)noexcept{
    return hk == GpuHandleKind::SamplerComparison ? "const ::GpuCpuSamplerComparison& " : "const ::GpuCpuSampler& ";
}

struct HelperGroupSharedEntry final{
    usize helperIndex = 0u;
    const Stmt* decl = nullptr;
    MString fieldName;
};

void CollectHelperGroupSharedEntries(
    const MVector<CpuRunnerHelperSpec>& helpers,
    MetaArena& arena,
    MVector<HelperGroupSharedEntry>& outEntries
){
    u32 counter = 0u;
    for(usize hi = 0u; hi < helpers.size(); ++hi){
        const MethodDecl* h = helpers[hi].method;
        if(!h)
            continue;
        auto visitStmts = [&](const auto& self, const Span<const Stmt* const> stmts) -> void{
            for(const Stmt* s : stmts){
                if(!s)
                    continue;
                if(s->kind == StmtKind::VarDecl && s->isGroupShared){
                    MString fieldName("__adhd_h", arena);
                    AppendUnsignedDecimal(fieldName, static_cast<u32>(hi));
                    fieldName.append("_gs_");
                    AppendUnsignedDecimal(fieldName, counter++);
                    fieldName.push_back('_');
                    fieldName.append(s->name.data(), s->name.size());
                    outEntries.push_back(HelperGroupSharedEntry{ hi, s, Move(fieldName) });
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
        visitStmts(visitStmts, Span<const Stmt* const>(h->body.data(), h->body.size()));
    }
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
        && unit.gpuTemplateInstantiations.empty()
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
    const MString generatedSourceName = DeriveGeneratedOutputName(unit.sourceVirtualFilePath, ContractSemantics::s_GeneratedSourceSuffix, m_arena);
    m_lineTracker.begin(&unit, MStringView(generatedSourceName.data(), generatedSourceName.size()));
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
        if(!fn || fn->isImported || fn->isExtern || !fn->isGpuKernel || !fn->templateParams.empty()
            || !GpuPartitionAnalyzer::SupportsCpuKernelRun(*fn, m_symbols)
            || GpuPartitionAnalyzer::HasCpuRunnerTemplatedStructParam(*fn, m_symbols))
            continue;

        emitGpuKernelCpuRunner(out, *fn);
    }
    for(const ClassDecl* cls : unit.classes){
        if(!cls || cls->isImported || cls->isExtern || !cls->isGpuPipeline || !cls->templateParams.empty()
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
        , m_prevHasHelperGroupShared(self.m_inGpuCpuHasHelperGroupShared)
        , m_prevRunnerUsesWaveSync(self.m_inGpuCpuRunnerUsesWaveSync)
        , m_prevUsesSpecConst(self.m_inGpuCpuUsesSpecConst)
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
        const MVector<CpuRunnerHelperSpec>* const helpers,
        const ClassDecl* const ownerPipeline,
        const b8 isCoroutine = false,
        const b8 isWaveCoroutine = false,
        const HashMap<const Stmt*, MString, MetaArena>* const groupSharedRemap = nullptr,
        const b8 hasHelperGroupShared = false,
        const b8 runnerUsesWaveSync = false,
        const b8 runnerUsesSpecConsts = false
    )noexcept{
        m_self.m_inGpuCpuRunner = true;
        m_self.m_inGpuCpuCoroutine = isCoroutine;
        m_self.m_inGpuCpuWaveCoroutine = isWaveCoroutine;
        m_self.m_inGpuCpuHasHelperGroupShared = hasHelperGroupShared;
        m_self.m_inGpuCpuRunnerUsesWaveSync = runnerUsesWaveSync;
        m_self.m_inGpuCpuUsesSpecConst = runnerUsesSpecConsts;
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
        m_self.m_inGpuCpuUsesSpecConst = m_prevUsesSpecConst;
        m_self.m_inGpuCpuRunnerUsesWaveSync = m_prevRunnerUsesWaveSync;
        m_self.m_inGpuCpuHasHelperGroupShared = m_prevHasHelperGroupShared;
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
    b8 m_prevHasHelperGroupShared;
    b8 m_prevRunnerUsesWaveSync;
    b8 m_prevUsesSpecConst;
    u32 m_prevWaveSiteCounter;
    b8 m_prevScalarSimd;
    const MVector<CpuRunnerHelperSpec>* m_prevHelpers;
    const ClassDecl* m_prevPipeline;
    const HashMap<const Stmt*, MString, MetaArena>* m_prevGroupSharedRemap;
};

b8 SourceEmitter::collectCpuRunnerHelpers(const MethodDecl& kernel, const ClassDecl* const ownerPipeline, MVector<CpuRunnerHelperSpec>& outHelpers)const noexcept{
    if(ownerPipeline)
        return GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(*ownerPipeline, m_symbols, &outHelpers, m_activeTemplateParams, m_activeTemplateArgs);
    return GpuPartitionAnalyzer::SupportsCpuKernelRun(kernel, m_symbols, &outHelpers, m_activeTemplateParams, m_activeTemplateArgs);
}

void SourceEmitter::emitParallelForIndexLambda(MString& out)const{
    if(m_hasActiveTaskScope){
        out.append("[&, __adhd_par_tbl = ::GpuCpuBindlessTable::Current()](const ::u32 __adhd_par_n, auto&& __adhd_par_fn)noexcept{ __adhd_task_scope.parallelForChecked(static_cast<::usize>(0u), static_cast<::usize>(__adhd_par_n), static_cast<::usize>(1u), [&](const ::usize __adhd_par_i)noexcept{ const ::GpuCpuBindlessScope __adhd_par_bindless(__adhd_par_tbl); __adhd_par_fn(static_cast<::u32>(__adhd_par_i)); }); }");
    }
    else{
        out.append("[&, __adhd_par_tbl = ::GpuCpuBindlessTable::Current()](const ::u32 __adhd_par_n, auto&& __adhd_par_fn)noexcept{ ::NWB::Core::CpuTaskScope __adhd_par_scope(s_AdhdTaskScheduler); __adhd_par_scope.parallelForChecked(static_cast<::usize>(0u), static_cast<::usize>(__adhd_par_n), static_cast<::usize>(1u), [&](const ::usize __adhd_par_i)noexcept{ const ::GpuCpuBindlessScope __adhd_par_bindless(__adhd_par_tbl); __adhd_par_fn(static_cast<::u32>(__adhd_par_i)); }); }");
    }
}

SourceEmitter::IndirectBufferAdaptKind::Enum SourceEmitter::classifyIndirectBufferAdaptKind(const Expr* const ibArg)const noexcept{
    if(!ibArg || !ibArg->cachedTypeRef)
        return IndirectBufferAdaptKind::None;
    const TypeRef* unw = m_symbols.unwrapTypeAlias(ibArg->cachedTypeRef);
    const MStringView baseName = m_symbols.resolveBaseTypeName(unw ? unw->name : ibArg->cachedTypeRef->name);
    if(BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(baseName)
        || BuiltinTypeSemantics::IsGpuOwnedDualRawBufferTypeName(baseName))
        return IndirectBufferAdaptKind::OwnedDual;
    if(BuiltinTypeSemantics::IsGpuDualSpanTypeName(baseName)
        || BuiltinTypeSemantics::IsGpuDualBufferTypeName(baseName))
        return IndirectBufferAdaptKind::Dual;
    if(BuiltinTypeSemantics::IsGpuDualRawBufferTypeName(baseName))
        return IndirectBufferAdaptKind::DualRaw;
    return IndirectBufferAdaptKind::None;
}

void SourceEmitter::emitCpuBindlessHandleResolveCpp(
    MString& out,
    const TypeRef& handleType,
    const MStringView slotOrAddrExpr,
    const MStringView countExpr,
    const MStringView byteOffsetExpr,
    const MStringView allowMutCond,
    const MStringView isParallelExpr
)const{
    const TypeRef* trUnw = m_symbols.unwrapTypeAlias(&handleType);
    const TypeRef& eff = trUnw ? *trUnw : handleType;
    const MStringView baseName = m_symbols.resolveBaseTypeName(eff.name);
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    const TypeRef* elemType = (!eff.templateArgs.empty() && eff.templateArgs[0].type) ? eff.templateArgs[0].type : nullptr;

    const auto emitQualElem = [&](){
        if(allowMutCond == "true"){
            m_typeEmitter.emitTypeCpp(out, *elemType);
        }
        else if(allowMutCond == "false"){
            out.append("const ");
            m_typeEmitter.emitTypeCpp(out, *elemType);
        }
        else{
            out.append("::std::conditional_t<").append(allowMutCond).append(", ");
            m_typeEmitter.emitTypeCpp(out, *elemType);
            out.append(", const ");
            m_typeEmitter.emitTypeCpp(out, *elemType);
            out.push_back('>');
        }
    };

    if((hk == GpuHandleKind::Span || hk == GpuHandleKind::Buffer) && elemType){
        if(GpuPartitionAnalyzer::ContainsGpuHandleField(*elemType, m_symbols, false)){
            out.append("([&]()noexcept{ auto __adhd_tbl = ::GpuCpuBindlessTable::Current(); auto __adhd_base = __adhd_tbl ? __adhd_tbl->");
            if(hk == GpuHandleKind::Span){
                out.append("resolveSpan<const ");
                m_typeEmitter.emitTypeCpp(out, *elemType);
                out.append(">(").append(slotOrAddrExpr).append(", ").append(countExpr).append(", ").append(byteOffsetExpr).append(")");
            }
            else{
                out.append("resolveBuffer<const ");
                m_typeEmitter.emitTypeCpp(out, *elemType);
                out.append(">(").append(slotOrAddrExpr).append(")");
            }
            out.append(" : ::Span<const ");
            m_typeEmitter.emitTypeCpp(out, *elemType);
            out.append(">{}; return ::MakeGpuCpuMappedSpan<");
            emitCpuRunnerTypeCpp(out, *elemType, false);
            out.append(">(__adhd_base, +[](const ");
            m_typeEmitter.emitTypeCpp(out, *elemType);
            out.append("& __adhd_e, const ::b8 __adhd_par)noexcept{ return ");
            emitCpuRunnerTypeCpp(out, *elemType, false);
            out.append("::FromSlotStruct(__adhd_e, __adhd_par); }, ").append(isParallelExpr).append("); }())");
            return;
        }
        out.append("(::GpuCpuBindlessTable::Current() ? ::GpuCpuBindlessTable::Current()->");
        out.append(hk == GpuHandleKind::Span ? "resolveSpan<" : "resolveBuffer<");
        emitQualElem();
        out.append(">(").append(slotOrAddrExpr);
        if(hk == GpuHandleKind::Span)
            out.append(", ").append(countExpr).append(", ").append(byteOffsetExpr);
        out.append(") : ::Span<");
        emitQualElem();
        out.append(">{})");
        return;
    }
    if(hk == GpuHandleKind::Ptr && elemType){
        if(GpuPartitionAnalyzer::ContainsGpuHandleField(*elemType, m_symbols, false)){
            out.append("::GpuCpuMappedPtr<");
            m_typeEmitter.emitTypeCpp(out, *elemType);
            out.append(", ");
            emitCpuRunnerTypeCpp(out, *elemType, false);
            out.append(">(").append(slotOrAddrExpr).append(", &");
            emitCpuRunnerTypeCpp(out, *elemType, false);
            out.append("::FromSlotStruct, ").append(isParallelExpr).append(")");
            return;
        }
        out.append("::GpuCpuPtr<");
        emitQualElem();
        out.append(">(").append(slotOrAddrExpr).append(", ").append(isParallelExpr).append(")");
        return;
    }
    if(hk == GpuHandleKind::Constant && elemType){
        if(GpuPartitionAnalyzer::ContainsGpuHandleField(*elemType, m_symbols, false)){
            out.append("([&]()noexcept{ auto __adhd_tbl = ::GpuCpuBindlessTable::Current(); auto __adhd_c = __adhd_tbl ? __adhd_tbl->resolveConstant<");
            m_typeEmitter.emitTypeCpp(out, *elemType);
            out.append(">(").append(slotOrAddrExpr).append(") : ::GpuCpuConstant<");
            m_typeEmitter.emitTypeCpp(out, *elemType);
            out.append(">{}; ");
            emitCpuRunnerTypeCpp(out, handleType, true);
            out.append(" __adhd_r{}; if(__adhd_c.valid()){ __adhd_r.value = ");
            emitCpuRunnerTypeCpp(out, *elemType, true);
            out.append("::FromSlotStruct(__adhd_c.load(), ").append(isParallelExpr).append("); __adhd_r.isValid = true; } return __adhd_r; }())");
            return;
        }
        out.append("(::GpuCpuBindlessTable::Current() ? ::GpuCpuBindlessTable::Current()->resolveConstant<");
        m_typeEmitter.emitTypeCpp(out, *elemType);
        out.append(">(").append(slotOrAddrExpr).append(") : ::GpuCpuConstant<");
        m_typeEmitter.emitTypeCpp(out, *elemType);
        out.append(">{})");
        return;
    }
    if(hk == GpuHandleKind::RawBuffer){
        out.append("(::GpuCpuBindlessTable::Current() ? ::GpuCpuBindlessTable::Current()->resolveRawBuffer(").append(slotOrAddrExpr).append(") : ::GpuCpuRawBuffer{})");
        return;
    }
    if(hk == GpuHandleKind::RWRawBuffer){
        out.append("(::GpuCpuBindlessTable::Current() ? ::GpuCpuBindlessTable::Current()->resolveRWRawBuffer(").append(slotOrAddrExpr).append(", ").append(isParallelExpr).append(") : ::GpuCpuRWRawBuffer{})");
        return;
    }
    if(BuiltinTypeSemantics::IsGpuHandleCpuTextureCompatible(hk) && elemType){
        const MStringView resolver = SourceEmitter::CpuBindlessTextureResolverName(hk);
        const MStringView texPrefix = SourceEmitter::CpuTextureCppTypePrefix(hk);
        const b8 isAlwaysRo = SourceEmitter::IsReadOnlyGpuTextureKind(hk);
        out.append("(::GpuCpuBindlessTable::Current() ? ::GpuCpuBindlessTable::Current()->").append(resolver);
        if(isAlwaysRo)
            out.append("const ");
        m_typeEmitter.emitTypeCpp(out, *elemType);
        out.append(">(").append(slotOrAddrExpr).append(") : ").append(texPrefix);
        if(isAlwaysRo)
            out.append("const ");
        m_typeEmitter.emitTypeCpp(out, *elemType);
        out.append(">{})");
        return;
    }
    if(hk == GpuHandleKind::Sampler){
        out.append("(::GpuCpuBindlessTable::Current() ? ::GpuCpuBindlessTable::Current()->resolveSampler(").append(slotOrAddrExpr).append(") : ::GpuCpuSampler{})");
        return;
    }
    if(hk == GpuHandleKind::SamplerComparison){
        out.append("(::GpuCpuBindlessTable::Current() ? ::GpuCpuBindlessTable::Current()->resolveSamplerComparison(").append(slotOrAddrExpr).append(") : ::GpuCpuSamplerComparison{})");
        return;
    }
    if(hk == GpuHandleKind::AccelStruct){
        out.append("(::GpuCpuBindlessTable::Current() ? ::GpuCpuBindlessTable::Current()->resolveAccelStruct(").append(slotOrAddrExpr).append(") : ::GpuCpuAccelStruct{})");
        return;
    }
    emitCpuRunnerTypeCpp(out, eff, allowMutCond != "false");
    out.append("{}");
}

void SourceEmitter::emitCpuMirrorToHandleExprCpp(
    MString& out,
    const TypeRef& tr,
    const MStringView allowMutCond,
    const MStringView srcExpr,
    const MStringView isParallelExpr
)const{
    const TypeRef* trUnw = m_symbols.unwrapTypeAlias(&tr);
    const TypeRef& eff = trUnw ? *trUnw : tr;
    const MStringView baseName = m_symbols.resolveBaseTypeName(eff.name);
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    const auto emitQualElem = [&](const TypeRef& elemType){
        if(allowMutCond == "true"){
            m_typeEmitter.emitTypeCpp(out, elemType);
        }
        else if(allowMutCond == "false"){
            out.append("const ");
            m_typeEmitter.emitTypeCpp(out, elemType);
        }
        else{
            out.append("::std::conditional_t<").append(allowMutCond).append(", ");
            m_typeEmitter.emitTypeCpp(out, elemType);
            out.append(", const ");
            m_typeEmitter.emitTypeCpp(out, elemType);
            out.push_back('>');
        }
    };
    if((hk == GpuHandleKind::Span || hk == GpuHandleKind::Buffer) && eff.templateArgs.size() == 1u && eff.templateArgs[0].type){
        const TypeRef& elemType = *eff.templateArgs[0].type;
        if(GpuPartitionAnalyzer::ContainsGpuHandleField(elemType, m_symbols, false)){
            out.append("([&]()noexcept{ using __AdhdSrcE = ::std::remove_cv_t<::std::remove_pointer_t<decltype(").append(srcExpr).append(".data())>>; return ::MakeGpuCpuMappedSpan<");
            emitCpuRunnerTypeCpp(out, elemType, false);
            out.append(">(::Span<const __AdhdSrcE>(").append(srcExpr).append(".data(), static_cast<::usize>(").append(srcExpr).append(".size())), +[](const __AdhdSrcE& __adhd_e, const ::b8 __adhd_par)noexcept{ return ");
            emitCpuRunnerTypeCpp(out, elemType, false);
            out.append("::FromAny(__adhd_e, __adhd_par); }, ").append(isParallelExpr).append("); }())");
            return;
        }
        out.append("::Span<");
        emitQualElem(elemType);
        out.append(">(").append(srcExpr).append(".data(), static_cast<::usize>(").append(srcExpr).append(".size()))");
        return;
    }
    if(hk == GpuHandleKind::Ptr && eff.templateArgs.size() == 1u && eff.templateArgs[0].type){
        const TypeRef& elemType = *eff.templateArgs[0].type;
        if(GpuPartitionAnalyzer::ContainsGpuHandleField(elemType, m_symbols, false)){
            out.append("::GpuCpuMappedPtr<");
            m_typeEmitter.emitTypeCpp(out, elemType);
            out.append(", ");
            emitCpuRunnerTypeCpp(out, elemType, false);
            out.append(">(::GpuCpuPtr<const ");
            m_typeEmitter.emitTypeCpp(out, elemType);
            out.append(">(").append(srcExpr).append(", ").append(isParallelExpr).append(").address, &");
            emitCpuRunnerTypeCpp(out, elemType, false);
            out.append("::FromSlotStruct, ").append(isParallelExpr).append(")");
            return;
        }
        out.append("::GpuCpuPtr<");
        emitQualElem(elemType);
        out.append(">(").append(srcExpr).append(", ").append(isParallelExpr).append(")");
        return;
    }
    if(hk == GpuHandleKind::RawBuffer){
        out.append("::GpuCpuRawBuffer(::Span<const ::u8>(::__hidden_gpu_span::ResolveCpuRawSpan(static_cast<const ::std::remove_reference_t<decltype(").append(srcExpr).append(")>&>(").append(srcExpr).append("))))");
        return;
    }
    if(hk == GpuHandleKind::RWRawBuffer){
        out.append("::GpuCpuRWRawBuffer(::__hidden_gpu_span::ResolveCpuRawSpan(").append(srcExpr).append("), ").append(isParallelExpr).append(")");
        return;
    }
    if(hk == GpuHandleKind::Constant && eff.templateArgs.size() == 1u && eff.templateArgs[0].type){
        const TypeRef& elemType = *eff.templateArgs[0].type;
        if(GpuPartitionAnalyzer::ContainsGpuHandleField(elemType, m_symbols, false)){
            emitCpuRunnerTypeCpp(out, tr, true);
            out.append("{ ");
            emitCpuRunnerTypeCpp(out, elemType, true);
            out.append("::FromAny(").append(srcExpr).append(", ").append(isParallelExpr).append("), true }");
            return;
        }
        out.append("::GpuCpuConstant<");
        m_typeEmitter.emitTypeCpp(out, elemType);
        out.append(">(").append(srcExpr).append(")");
        return;
    }
    if(BuiltinTypeSemantics::IsGpuHandleCpuTextureCompatible(hk) && eff.templateArgs.size() == 1u && eff.templateArgs[0].type){
        out.append(SourceEmitter::CpuTextureCppTypePrefix(hk));
        if(SourceEmitter::IsReadOnlyGpuTextureKind(hk))
            out.append("const ");
        m_typeEmitter.emitTypeCpp(out, *eff.templateArgs[0].type);
        out.append(">(").append(srcExpr).append(")");
        return;
    }
    if(hk == GpuHandleKind::Sampler || hk == GpuHandleKind::SamplerComparison){
        out.append(srcExpr.data(), srcExpr.size());
        return;
    }
    if(baseName == "Array" && eff.templateArgs.size() >= 2u && eff.templateArgs[0].type && GpuPartitionAnalyzer::ContainsGpuHandleField(eff, m_symbols, false)){
        u64 parsedCount = 0u;
        const usize arrCount = TryEvaluateGpuHandleArrayExtent(eff.templateArgs[1], m_symbols, parsedCount)
            ? static_cast<usize>(parsedCount)
            : 0u;
        out.append("{ { ");
        for(usize ai = 0u; ai < arrCount; ++ai){
            if(ai > 0u)
                out.append(", ");
            MString elemSrc(srcExpr.data(), srcExpr.size(), m_arena);
            elemSrc.push_back('[');
            AppendUnsignedDecimal(elemSrc, static_cast<u32>(ai));
            elemSrc.push_back(']');
            emitCpuMirrorToHandleExprCpp(out, *eff.templateArgs[0].type, allowMutCond, MStringView(elemSrc.data(), elemSrc.size()), isParallelExpr);
        }
        out.append(" } }");
        return;
    }
    if(hk == GpuHandleKind::None && GpuPartitionAnalyzer::ContainsGpuHandleField(eff, m_symbols, false)){
        if(const ClassDecl* subCls = m_symbols.findClass(baseName)){
            MString subMangled(m_arena);
            __hidden_adhd_source_emitter::AppendCpuStructMangledName(subMangled, *subCls, eff.templateArgs, m_typeEmitter, m_arena);
            const MStringView tmplArg = (allowMutCond == "true")
                ? MStringView("<true>")
                : ((allowMutCond == "false") ? MStringView("<false>") : MStringView("<__AdhdIsMut>"));
            out.append(subMangled).append(tmplArg).append("::FromAny(").append(srcExpr).append(", ").append(isParallelExpr).append(")");
            return;
        }
        out.append("{}");
        return;
    }
    out.append(srcExpr.data(), srcExpr.size());
}

void SourceEmitter::emitGpuCpuHelperMethods(MString& out, const ClassDecl* const ownerPipeline, const MVector<CpuRunnerHelperSpec>& helpers, const b8 runnerUsesWaveSync, const b8 runnerUsesSpecConsts)const{
    if(helpers.empty())
        return;

    CpuRunnerEmitScope emitScope(*this);

    MVector<__hidden_adhd_source_emitter::HelperGroupSharedEntry> helperGsEntries(m_arena);
    __hidden_adhd_source_emitter::CollectHelperGroupSharedEntries(helpers, m_arena, helperGsEntries);
    const b8 hasHelperGroupShared = !helperGsEntries.empty();

    out.append("private:\r\n");
    if(hasHelperGroupShared){
        out.append("    struct __AdhdCpuHelperGroupShared final{\r\n");
        for(const __hidden_adhd_source_emitter::HelperGroupSharedEntry& entry : helperGsEntries){
            if(entry.decl)
                emitHoistedGroupSharedVarDecl(out, *entry.decl, MStringView(entry.fieldName.data(), entry.fieldName.size()), 2u);
        }
        out.append("    };\r\n");
    }

    const Span<const TemplateParamDecl> savedParams = m_activeTemplateParams;
    const Span<const TypeArg> savedArgs = m_activeTemplateArgs;
    for(usize hi = 0u; hi < helpers.size(); ++hi){
        const CpuRunnerHelperSpec& spec = helpers[hi];
        const MethodDecl* h = spec.method;
        if(!h)
            continue;
        if(!h->templateParams.empty() && spec.templateArgs.size() == h->templateParams.size()){
            m_activeTemplateParams = Span<const TemplateParamDecl>(h->templateParams.data(), h->templateParams.size());
            m_activeTemplateArgs = spec.templateArgs;
        }
        else{
            m_activeTemplateParams = {};
            m_activeTemplateArgs = {};
        }
        auto resolveHelperType = [&](const TypeRef* const tr) -> const TypeRef*{
            if(!tr || m_activeTemplateParams.empty())
                return tr;
            const TypeRef* sub = m_symbols.substituteTypeParams(*tr, m_activeTemplateParams, m_activeTemplateArgs);
            return sub ? sub : tr;
        };
        const b8 helperIsCoro = GpuPartitionAnalyzer::CpuHelperNeedsCoroutine(*h, m_symbols, ownerPipeline);
        MVector<u8> isTemplatedParam(h->params.size(), 0u, m_arena);
        u32 templatedCount = 0u;
        for(usize pi = 0u; pi < h->params.size(); ++pi){
            const ParamDecl& p = h->params[pi];
            if(!p.type)
                continue;
            const TypeRef* resolvedP = resolveHelperType(p.type);
            const TypeRef* unw = m_symbols.unwrapTypeAlias(resolvedP);
            const MStringView baseName = m_symbols.resolveBaseTypeName(unw ? unw->name : resolvedP->name);
            if(BuiltinTypeSemantics::ClassifyGpuHandleType(baseName) != GpuHandleKind::None
                || GpuPartitionAnalyzer::IsCpuRunnerTemplatedParamType(*resolvedP, m_symbols)){
                isTemplatedParam[pi] = 1u;
                ++templatedCount;
            }
        }
        const TypeRef* resolvedRetType = resolveHelperType(h->returnType);
        const b8 hasHandleReturn = resolvedRetType
            && GpuPartitionAnalyzer::ContainsGpuHandleField(*resolvedRetType, m_symbols, false);
        const b8 retIsMut = !hasHandleReturn || __hidden_adhd_source_emitter::DetermineCpuHelperReturnIsMut(*h, ownerPipeline, m_symbols);
        out.append("    template<bool IsParallel, ::u32 WaveSize = 32u");
        for(u32 ti = 0u; ti < templatedCount; ++ti){
            out.append(", typename __AdhdCpuH_");
            AppendUnsignedDecimal(out, ti);
        }
        out.append(">\r\n    static ");
        if(helperIsCoro){
            out.append("::__hidden_gpu_span::CpuHelperTask<");
            if(resolvedRetType)
                emitCpuRunnerTypeCpp(out, *resolvedRetType, retIsMut);
            else
                out.append("void");
            out.append(", ::std::conditional_t<(WaveSize > 32u), ::u64, ::u32>>");
        }
        else if(resolvedRetType){
            emitCpuRunnerTypeCpp(out, *resolvedRetType, retIsMut);
        }
        else{
            out.append("void");
        }
        out.append(" __adhd_cpu_helper_");
        AppendUnsignedDecimal(out, static_cast<u32>(hi));
        out.push_back('_');
        out.append(h->name.data(), h->name.size());
        out.append("(const ::u32 __adhd_tid_x, const ::u32 __adhd_tid_y, const ::u32 __adhd_tid_z, const ::u32 __adhd_ltid_x, const ::u32 __adhd_ltid_y, const ::u32 __adhd_ltid_z, const ::u32 __adhd_gid_x, const ::u32 __adhd_gid_y, const ::u32 __adhd_gid_z, const ::u32 __adhd_gidx");
        if(runnerUsesSpecConsts)
            out.append(", const SpecConstants& __adhd_spec");
        if(hasHelperGroupShared)
            out.append(", __AdhdCpuHelperGroupShared& __adhd_hgs");
        if(helperIsCoro && runnerUsesWaveSync)
            out.append(", ::__hidden_gpu_span::CpuWaveState<::std::conditional_t<(WaveSize > 32u), ::u64, ::u32>>* const __adhd_waves, ::__hidden_gpu_span::CpuWaveKey& __adhd_wave_key");
        u32 curTIdx = 0u;
        for(usize pi = 0u; pi < h->params.size(); ++pi){
            out.append(", ");
            const ParamDecl& p = h->params[pi];
            const TypeRef* resolvedP = resolveHelperType(p.type);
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
            else if(resolvedP){
                m_typeEmitter.emitParamTypeCpp(out, p.mode, *resolvedP, true, false);
                out.push_back(' ');
                out.append(p.name.data(), p.name.size());
            }
        }
        out.append("){\r\n");
        if(helperIsCoro){
            out.append("        static_assert(WaveSize == 4u || WaveSize == 8u || WaveSize == 16u || WaveSize == 32u || WaveSize == 64u, \"CPU runner WaveSize must be 4, 8, 16, 32, or 64\");\r\n");
            out.append("        using __AdhdWaveMask [[maybe_unused]] = ::std::conditional_t<(WaveSize > 32u), ::u64, ::u32>;\r\n");
        }
        out.append("        (void)__adhd_tid_x; (void)__adhd_tid_y; (void)__adhd_tid_z;\r\n");
        out.append("        (void)__adhd_ltid_x; (void)__adhd_ltid_y; (void)__adhd_ltid_z;\r\n");
        out.append("        (void)__adhd_gid_x; (void)__adhd_gid_y; (void)__adhd_gid_z; (void)__adhd_gidx;\r\n");
        if(runnerUsesSpecConsts)
            out.append("        (void)__adhd_spec;\r\n");
        if(hasHelperGroupShared)
            out.append("        (void)__adhd_hgs;\r\n");
        if(helperIsCoro && runnerUsesWaveSync)
            out.append("        (void)__adhd_waves; (void)__adhd_wave_key;\r\n");
        HashMap<const Stmt*, MString, MetaArena> helperGsRemap(m_arena);
        for(const __hidden_adhd_source_emitter::HelperGroupSharedEntry& entry : helperGsEntries){
            if(entry.decl && entry.helperIndex == hi){
                MString access("__adhd_hgs.", m_arena);
                access.append(entry.fieldName.data(), entry.fieldName.size());
                helperGsRemap.emplace(entry.decl, Move(access));
            }
        }
        emitScope.activateRunner(
            &helpers,
            ownerPipeline,
            helperIsCoro,
            helperIsCoro && runnerUsesWaveSync,
            helperGsRemap.empty() ? nullptr : &helperGsRemap,
            hasHelperGroupShared,
            runnerUsesWaveSync,
            runnerUsesSpecConsts
        );
        emitUnusedParamSuppressions(out, h->params, h->body, 2u);
        const TypeRef* prevHelperRetType = m_activeReturnType;
        m_activeReturnType = resolvedRetType;
        emitStatementList(out, h->body, 2u);
        m_activeReturnType = prevHelperRetType;
        if(helperIsCoro && (!resolvedRetType || BuiltinTypeSemantics::IsVoidTypeName(resolvedRetType->name)))
            out.append("        co_return;\r\n");
        out.append("    }\r\n");
    }
    m_activeTemplateParams = savedParams;
    m_activeTemplateArgs = savedArgs;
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

    for(const __hidden_adhd_source_emitter::AtomicNameEntry& e : __hidden_adhd_source_emitter::s_AtomicOpEntries){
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
        out.append(ifKw).append(parallelCond).append("){ ")
            .append("if constexpr(::std::is_same_v<").append(elemType).append(", ::Float16>){ ::u16 __adhd_cb = __adhd_ac.bits; ::std::atomic_ref<::u16>(").append(destVar).append(".bits).compare_exchange_strong(__adhd_cb, __adhd_av.bits); ").append(prevOutVar).append(" = ::Float16::FromBits(__adhd_cb); } ")
            .append("else { ").append(prevOutVar).append(" = __adhd_ac; ::std::atomic_ref<").append(elemType).append(">(").append(destVar).append(").compare_exchange_strong(").append(prevOutVar).append(", __adhd_av); } } else { ")
            .append(prevOutVar).append(" = ").append(destVar).append("; if constexpr(::std::is_same_v<").append(elemType).append(", ::Float16>){ if(").append(prevOutVar).append(".bits == __adhd_ac.bits) ").append(destVar).append(" = __adhd_av; } ")
            .append("else if constexpr(::std::is_floating_point_v<").append(elemType).append("> && sizeof(").append(elemType).append(") == 4u){ if(::std::bit_cast<::u32>(").append(prevOutVar).append(") == ::std::bit_cast<::u32>(__adhd_ac)) ").append(destVar).append(" = __adhd_av; } else { if(").append(prevOutVar).append(" == __adhd_ac) ").append(destVar).append(" = __adhd_av; } }");
        return;
    }

    out.append("const ").append(elemType).append(" __adhd_av = static_cast<").append(elemType).append(">(").append(valExpr).append("); ");
    if(op == CpuAtomicOp::Min || op == CpuAtomicOp::Max){
        const MStringView cmpOp = (op == CpuAtomicOp::Min) ? "<" : ">";
        out.append(ifKw).append(parallelCond).append("){ ")
            .append("if constexpr(::std::is_same_v<").append(elemType).append(", ::Float16>){ ::std::atomic_ref<::u16> __adhd_atom(").append(destVar).append(".bits); ::u16 __adhd_cb = __adhd_atom.load(); ")
            .append("for(;;){ ").append(prevOutVar).append(" = ::Float16::FromBits(__adhd_cb); if(!(static_cast<float>(__adhd_av) ").append(cmpOp).append(" static_cast<float>(").append(prevOutVar).append("))) break; if(__adhd_atom.compare_exchange_weak(__adhd_cb, __adhd_av.bits)) break; } } ")
            .append("else { ::std::atomic_ref<").append(elemType).append("> __adhd_atom(").append(destVar).append("); ")
            .append(prevOutVar).append(" = __adhd_atom.load(); while(__adhd_av ").append(cmpOp).append(" ").append(prevOutVar)
            .append(" && !__adhd_atom.compare_exchange_weak(").append(prevOutVar).append(", __adhd_av)){} } } else { ")
            .append(prevOutVar).append(" = ").append(destVar).append("; if constexpr(::std::is_same_v<").append(elemType).append(", ::Float16>){ if(static_cast<float>(__adhd_av) ").append(cmpOp).append(" static_cast<float>(").append(destVar).append(")) ").append(destVar).append(" = __adhd_av; } ")
            .append("else { if(__adhd_av ").append(cmpOp).append(" ").append(destVar).append(") ").append(destVar).append(" = __adhd_av; } }");
        return;
    }

    struct SimpleAtomicDesc final{ CpuAtomicOp::Enum op; MStringView atomicFn; MStringView assignOp; };
    static constexpr SimpleAtomicDesc s_Simple[] = {
        { CpuAtomicOp::Add,      "fetch_add", "+=" },
        { CpuAtomicOp::Mul,      {},          "*=" },
        { CpuAtomicOp::And,      "fetch_and", "&=" },
        { CpuAtomicOp::Or,       "fetch_or",  "|=" },
        { CpuAtomicOp::Xor,      "fetch_xor", "^=" },
        { CpuAtomicOp::Exchange, "exchange",  "="  },
    };
    for(const SimpleAtomicDesc& d : s_Simple){
        if(op == d.op){
            out.append(ifKw).append(parallelCond).append("){ ");
            if(op == CpuAtomicOp::Add){
                out.append("if constexpr(::std::is_same_v<").append(elemType).append(", ::Float16>){ ::std::atomic_ref<::u16> __adhd_atom(").append(destVar).append(".bits); ::u16 __adhd_cb = __adhd_atom.load(); for(;;){ ")
                    .append(prevOutVar).append(" = ::Float16::FromBits(__adhd_cb); const ::Float16 __adhd_nv(").append(prevOutVar).append(" + __adhd_av); if(__adhd_atom.compare_exchange_weak(__adhd_cb, __adhd_nv.bits)) break; } } ")
                    .append("else if constexpr(::std::is_floating_point_v<").append(elemType).append(">){ ::std::atomic_ref<").append(elemType).append("> __adhd_atom(").append(destVar)
                    .append("); ").append(prevOutVar).append(" = __adhd_atom.load(); while(!__adhd_atom.compare_exchange_weak(").append(prevOutVar)
                    .append(", ").append(prevOutVar).append(" + __adhd_av)){} } else { ")
                    .append(prevOutVar).append(" = ::std::atomic_ref<").append(elemType).append(">(").append(destVar).append(").fetch_add(__adhd_av); }");
            }
            else if(op == CpuAtomicOp::Mul){
                out.append("if constexpr(::std::is_same_v<").append(elemType).append(", ::Float16>){ ::std::atomic_ref<::u16> __adhd_atom(").append(destVar).append(".bits); ::u16 __adhd_cb = __adhd_atom.load(); for(;;){ ")
                    .append(prevOutVar).append(" = ::Float16::FromBits(__adhd_cb); const ::Float16 __adhd_nv(").append(prevOutVar).append(" * __adhd_av); if(__adhd_atom.compare_exchange_weak(__adhd_cb, __adhd_nv.bits)) break; } } ")
                    .append("else { ::std::atomic_ref<").append(elemType).append("> __adhd_atom(").append(destVar)
                    .append("); ").append(prevOutVar).append(" = __adhd_atom.load(); while(!__adhd_atom.compare_exchange_weak(").append(prevOutVar)
                    .append(", static_cast<").append(elemType).append(">(").append(prevOutVar).append(" * __adhd_av))){} }");
            }
            else if(op == CpuAtomicOp::And || op == CpuAtomicOp::Or || op == CpuAtomicOp::Xor){
                out.append("if constexpr(::std::is_integral_v<").append(elemType).append(">){ ")
                    .append(prevOutVar).append(" = ::std::atomic_ref<").append(elemType).append(">(").append(destVar).append(").").append(d.atomicFn).append("(__adhd_av); }");
            }
            else{
                out.append("if constexpr(::std::is_same_v<").append(elemType).append(", ::Float16>){ ")
                    .append(prevOutVar).append(" = ::Float16::FromBits(::std::atomic_ref<::u16>(").append(destVar).append(".bits).exchange(__adhd_av.bits)); } ")
                    .append("else { ").append(prevOutVar).append(" = ::std::atomic_ref<").append(elemType).append(">(").append(destVar).append(").exchange(__adhd_av); }");
            }
            out.append(" } else { ").append(prevOutVar).append(" = ").append(destVar).append("; ");
            if(op == CpuAtomicOp::And || op == CpuAtomicOp::Or || op == CpuAtomicOp::Xor){
                out.append("if constexpr(::std::is_integral_v<").append(elemType).append(">){ ").append(destVar).append(" ").append(d.assignOp).append(" __adhd_av; }");
            }
            else{
                out.append(destVar).append(" ").append(d.assignOp).append(" __adhd_av;");
            }
            out.append(" }");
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

void SourceEmitter::emitCpuRunnerTypeCpp(MString& out, const TypeRef& type, const b8 isMut)const{
    const TypeRef* resolvedType = (!m_activeTemplateParams.empty() && m_activeTemplateArgs.size() == m_activeTemplateParams.size())
        ? m_symbols.substituteTypeParams(type, m_activeTemplateParams, m_activeTemplateArgs)
        : &type;
    if(!resolvedType)
        resolvedType = &type;
    const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(resolvedType);
    const TypeRef& eff = unwrapped ? *unwrapped : *resolvedType;
    const MStringView baseName = m_symbols.resolveBaseTypeName(eff.name);
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if((hk == GpuHandleKind::Span || hk == GpuHandleKind::Buffer) && eff.templateArgs.size() == 1u && eff.templateArgs[0].type){
        if(GpuPartitionAnalyzer::ContainsGpuHandleField(*eff.templateArgs[0].type, m_symbols, false)){
            out.append("::GpuCpuMappedSpan<");
            m_typeEmitter.emitTypeCpp(out, *eff.templateArgs[0].type);
            out.append(", ");
            emitCpuRunnerTypeCpp(out, *eff.templateArgs[0].type, false);
            out.push_back('>');
            return;
        }
        out.append("::Span<");
        if(!isMut)
            out.append("const ");
        m_typeEmitter.emitTypeCpp(out, *eff.templateArgs[0].type);
        out.push_back('>');
        return;
    }
    if(hk == GpuHandleKind::Ptr && eff.templateArgs.size() == 1u && eff.templateArgs[0].type){
        const TypeRef& elemType = *eff.templateArgs[0].type;
        if(GpuPartitionAnalyzer::ContainsGpuHandleField(elemType, m_symbols, false)){
            out.append("::GpuCpuMappedPtr<");
            m_typeEmitter.emitTypeCpp(out, elemType);
            out.append(", ");
            emitCpuRunnerTypeCpp(out, elemType, false);
            out.push_back('>');
            return;
        }
        out.append("::GpuCpuPtr<");
        if(!isMut)
            out.append("const ");
        m_typeEmitter.emitTypeCpp(out, elemType);
        out.push_back('>');
        return;
    }
    if(hk == GpuHandleKind::Constant && eff.templateArgs.size() == 1u && eff.templateArgs[0].type){
        if(GpuPartitionAnalyzer::ContainsGpuHandleField(*eff.templateArgs[0].type, m_symbols, false)){
            out.append("::GpuCpuMappedConstant<");
            emitCpuRunnerTypeCpp(out, *eff.templateArgs[0].type, true);
            out.push_back('>');
            return;
        }
        out.append("::GpuCpuConstant<");
        m_typeEmitter.emitTypeCpp(out, *eff.templateArgs[0].type);
        out.push_back('>');
        return;
    }
    if(hk == GpuHandleKind::RawBuffer){
        out.append("::GpuCpuRawBuffer");
        return;
    }
    if(hk == GpuHandleKind::RWRawBuffer){
        out.append("::GpuCpuRWRawBuffer");
        return;
    }
    if(BuiltinTypeSemantics::IsGpuHandleCpuTextureCompatible(hk) && eff.templateArgs.size() == 1u && eff.templateArgs[0].type){
        out.append(SourceEmitter::CpuTextureCppTypePrefix(hk));
        if(SourceEmitter::IsReadOnlyGpuTextureKind(hk))
            out.append("const ");
        m_typeEmitter.emitTypeCpp(out, *eff.templateArgs[0].type);
        out.push_back('>');
        return;
    }
    if(hk == GpuHandleKind::Sampler || hk == GpuHandleKind::SamplerComparison){
        out.append(hk == GpuHandleKind::SamplerComparison ? "::GpuCpuSamplerComparison" : "::GpuCpuSampler");
        return;
    }
    if(hk == GpuHandleKind::AccelStruct){
        out.append("::GpuCpuAccelStruct");
        return;
    }
    if(baseName == "Array" && eff.templateArgs.size() >= 2u && eff.templateArgs[0].type && GpuPartitionAnalyzer::ContainsGpuHandleField(eff, m_symbols, false)){
        u64 parsedCount = 0u;
        const usize arrCount = TryEvaluateGpuHandleArrayExtent(eff.templateArgs[1], m_symbols, parsedCount)
            ? static_cast<usize>(parsedCount)
            : 0u;
        out.append("::Array<");
        emitCpuRunnerTypeCpp(out, *eff.templateArgs[0].type, isMut);
        out.append(", ");
        AppendUnsignedDecimal(out, static_cast<u32>(arrCount));
        out.push_back('>');
        return;
    }
    if(hk == GpuHandleKind::None && GpuPartitionAnalyzer::ContainsGpuHandleField(eff, m_symbols, false)){
        if(const ClassDecl* cls = m_symbols.findClass(baseName); cls && !cls->isExtern && !cls->isGpuPipeline){
            __hidden_adhd_source_emitter::AppendCpuStructMangledName(out, *cls, Span<const TypeArg>(eff.templateArgs.data(), eff.templateArgs.size()), m_typeEmitter, m_arena);
            out.append(isMut ? "<true>" : "<false>");
            return;
        }
    }
    m_typeEmitter.emitTypeCpp(out, *resolvedType);
}

void SourceEmitter::emitCpuRunnerHandleStructDefs(
    MString& out,
    const MethodDecl& kernel,
    const Span<const CpuRunnerHelperSpec> helpers,
    const ClassDecl* const ownerPipeline
)const{
    struct OrderedCpuStructEntry{
        const ClassDecl* cls = nullptr;
        MVector<TypeArg> concreteArgs;
        MString mangledName;
    };
    MVector<OrderedCpuStructEntry> orderedStructs(m_arena);
    MVector<OrderedCpuStructEntry> activeStructs(m_arena);

    auto findOrderedStruct = [&](const ClassDecl* const cls, const Span<const TypeArg> args) -> const OrderedCpuStructEntry*{
        for(const OrderedCpuStructEntry& e : orderedStructs){
            if(e.cls == cls && GpuPartitionAnalyzer::AreTemplateArgSpansEqual(e.concreteArgs, args, m_symbols))
                return &e;
        }
        return nullptr;
    };
    auto findActiveStruct = [&](const ClassDecl* const cls, const Span<const TypeArg> args) -> b8{
        for(const OrderedCpuStructEntry& e : activeStructs){
            if(e.cls == cls && GpuPartitionAnalyzer::AreTemplateArgSpansEqual(e.concreteArgs, args, m_symbols))
                return true;
        }
        return false;
    };

    const auto substType = [&](const TypeRef* const tr) -> const TypeRef*{
        if(!tr || m_activeTemplateParams.empty() || m_activeTemplateArgs.size() != m_activeTemplateParams.size())
            return tr;
        const TypeRef* sub = m_symbols.substituteTypeParams(*tr, m_activeTemplateParams, m_activeTemplateArgs);
        return sub ? sub : tr;
    };

    auto collectFromExpr = [&](const auto& selfExpr, const auto& selfStmts, const auto& selfType, const Expr* const e) -> void{
        if(!e)
            return;
        if(e->isGpuLoadMaterial() && e->resolvedMaterialInterface){
            TypeRef matRef(m_arena);
            matRef.name = e->resolvedMaterialInterface->name;
            selfType(selfType, &matRef, 0u);
        }
        selfExpr(selfExpr, selfStmts, selfType, e->lhs);
        selfExpr(selfExpr, selfStmts, selfType, e->rhs);
        for(const TypeArg& ta : e->callTemplateArgs){
            if(ta.type)
                selfType(selfType, ta.type, 0u);
        }
        for(const Expr* const arg : e->arguments)
            selfExpr(selfExpr, selfStmts, selfType, arg);
        if(!e->lambdaBody.empty())
            selfStmts(selfStmts, selfType, e->lambdaBody);
    };
    auto collectFromStmts = [&](const auto& selfStmts, const auto& selfType, const Span<const Stmt* const> stmts) -> void{
        for(const Stmt* s : stmts){
            if(!s)
                continue;
            if(s->varType)
                selfType(selfType, s->varType, 0u);
            if(s->inferredAutoType)
                selfType(selfType, s->inferredAutoType, 0u);
            if(s->initStmt){
                const Stmt* p = s->initStmt;
                selfStmts(selfStmts, selfType, Span<const Stmt* const>(&p, 1u));
            }
            collectFromExpr(collectFromExpr, selfStmts, selfType, s->condition);
            collectFromExpr(collectFromExpr, selfStmts, selfType, s->stepExpr);
            collectFromExpr(collectFromExpr, selfStmts, selfType, s->expr);
            for(const Expr* const a : s->arguments)
                collectFromExpr(collectFromExpr, selfStmts, selfType, a);
            if(!s->statements.empty())
                selfStmts(selfStmts, selfType, s->statements);
            if(!s->elseStatements.empty())
                selfStmts(selfStmts, selfType, s->elseStatements);
            for(const SwitchCase& sc : s->switchCases){
                collectFromExpr(collectFromExpr, selfStmts, selfType, sc.matchExpr);
                if(!sc.statements.empty())
                    selfStmts(selfStmts, selfType, sc.statements);
            }
        }
    };

    auto collectFromType = [&](const auto& selfType, const TypeRef* tr, const u32 depth) -> void{
        if(!tr || depth > 16u || tr->isFuncType)
            return;
        const TypeRef* subTr = substType(tr);
        const TypeRef* unw = m_symbols.unwrapTypeAlias(subTr);
        const TypeRef& eff = unw ? *unw : *subTr;
        const MStringView baseName = m_symbols.resolveBaseTypeName(eff.name);
        if(baseName == "Array" && !eff.templateArgs.empty() && eff.templateArgs[0].type){
            selfType(selfType, eff.templateArgs[0].type, depth + 1u);
            return;
        }
        const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
        if(hk != GpuHandleKind::None){
            if((hk == GpuHandleKind::Constant || hk == GpuHandleKind::Span || hk == GpuHandleKind::Buffer || hk == GpuHandleKind::Ptr)
                && eff.templateArgs.size() == 1u && eff.templateArgs[0].type){
                selfType(selfType, eff.templateArgs[0].type, depth + 1u);
            }
            return;
        }
        if(const ClassDecl* cls = m_symbols.findClass(baseName);
            cls && !cls->isExtern && !cls->isGpuPipeline && GpuPartitionAnalyzer::ContainsGpuHandleField(eff, m_symbols, false)){
            if(findOrderedStruct(cls, Span<const TypeArg>(eff.templateArgs.data(), eff.templateArgs.size()))
                || findActiveStruct(cls, Span<const TypeArg>(eff.templateArgs.data(), eff.templateArgs.size())))
                return;
            const Span<const FieldDecl* const> fields = cls->orderedFields.empty()
                ? Span<const FieldDecl* const>(cls->fields.data(), cls->fields.size())
                : Span<const FieldDecl* const>(cls->orderedFields.data(), cls->orderedFields.size());
            MVector<TypeArg> concreteArgs(m_arena);
            concreteArgs.reserve(eff.templateArgs.size());
            for(const TypeArg& ta : eff.templateArgs)
                concreteArgs.push_back(ta);
            {
                MString activeMangled(m_arena);
                __hidden_adhd_source_emitter::AppendCpuStructMangledName(activeMangled, *cls, concreteArgs, m_typeEmitter, m_arena);
                MVector<TypeArg> activeArgs(m_arena);
                activeArgs.reserve(concreteArgs.size());
                for(const TypeArg& ta : concreteArgs)
                    activeArgs.push_back(ta);
                activeStructs.push_back(OrderedCpuStructEntry{ cls, Move(activeArgs), Move(activeMangled) });
            }
            const auto scanClassDeclsAndMethods = [&](){
                for(const FieldDecl* f : fields){
                    if(f && !f->isStatic && f->type)
                        selfType(selfType, f->type, depth + 1u);
                }
                for(const MethodDecl* cm : cls->methods){
                    if(!cm || cm->isExtern || !cm->hasBody || cm->isConstructor || cm->isDestructor || cm->isSynthesizedMaterialMethod)
                        continue;
                    if(!GpuPartitionAnalyzer::SupportsCpuMethodBody(*cls, *cm, m_symbols, cls->templateParams, concreteArgs))
                        continue;
                    if(cm->returnType)
                        selfType(selfType, cm->returnType, depth + 1u);
                    for(const ParamDecl& cp : cm->params)
                        selfType(selfType, cp.type, depth + 1u);
                    collectFromStmts(collectFromStmts, selfType, cm->body);
                }
            };
            if(!cls->templateParams.empty() && concreteArgs.size() == cls->templateParams.size()){
                const Span<const TemplateParamDecl> prevP = m_activeTemplateParams;
                const Span<const TypeArg> prevA = m_activeTemplateArgs;
                m_activeTemplateParams = cls->templateParams;
                m_activeTemplateArgs = concreteArgs;
                scanClassDeclsAndMethods();
                m_activeTemplateParams = prevP;
                m_activeTemplateArgs = prevA;
            }
            else{
                scanClassDeclsAndMethods();
            }
            activeStructs.pop_back();
            if(!findOrderedStruct(cls, concreteArgs)){
                MString mangled(m_arena);
                __hidden_adhd_source_emitter::AppendCpuStructMangledName(mangled, *cls, concreteArgs, m_typeEmitter, m_arena);
                orderedStructs.push_back(OrderedCpuStructEntry{ cls, Move(concreteArgs), Move(mangled) });
            }
        }
    };

    for(usize pi = 0u; pi < kernel.params.size(); ++pi){
        const ParamDecl& p = kernel.params[pi];
        if(ownerPipeline && GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*ownerPipeline, kernel, pi, p, m_symbols))
            continue;
        collectFromType(collectFromType, p.type, 0u);
    }
    collectFromStmts(collectFromStmts, collectFromType, kernel.body);
    {
        const Span<const TemplateParamDecl> savedParams = m_activeTemplateParams;
        const Span<const TypeArg> savedArgs = m_activeTemplateArgs;
        for(const CpuRunnerHelperSpec& spec : helpers){
            const MethodDecl* h = spec.method;
            if(!h)
                continue;
            if(!h->templateParams.empty() && spec.templateArgs.size() == h->templateParams.size()){
                m_activeTemplateParams = h->templateParams;
                m_activeTemplateArgs = spec.templateArgs;
            }
            else{
                m_activeTemplateParams = {};
                m_activeTemplateArgs = {};
            }
            collectFromType(collectFromType, h->returnType, 0u);
            for(const ParamDecl& hp : h->params)
                collectFromType(collectFromType, hp.type, 0u);
            collectFromStmts(collectFromStmts, collectFromType, h->body);
        }
        m_activeTemplateParams = savedParams;
        m_activeTemplateArgs = savedArgs;
    }

    const auto classFieldsSpan = [](const ClassDecl& c)noexcept -> Span<const FieldDecl* const>{
        return c.orderedFields.empty()
            ? Span<const FieldDecl* const>(c.fields.data(), c.fields.size())
            : Span<const FieldDecl* const>(c.orderedFields.data(), c.orderedFields.size());
    };

    const auto emitFieldFromSlot = [&](const auto& selfSlot, const TypeRef& tr, const b8 fieldConst, const MStringView srcExpr) -> void{
        const TypeRef* trUnw = m_symbols.unwrapTypeAlias(&tr);
        const TypeRef& eff = trUnw ? *trUnw : tr;
        const MStringView baseName = m_symbols.resolveBaseTypeName(eff.name);
        const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
        const MStringView allowMutCond = fieldConst ? MStringView("false") : MStringView("__AdhdIsMut");
        if(hk != GpuHandleKind::None){
            MString slotExpr(m_arena);
            MString countExpr(m_arena);
            MString byteOffsetExpr(m_arena);
            slotExpr.append(srcExpr.data(), srcExpr.size()).append(hk == GpuHandleKind::Ptr ? ".address" : ".slot");
            if(hk == GpuHandleKind::Span){
                countExpr.append(srcExpr.data(), srcExpr.size()).append(".count");
                byteOffsetExpr.append(srcExpr.data(), srcExpr.size()).append(".byteOffset");
            }
            emitCpuBindlessHandleResolveCpp(
                out,
                eff,
                MStringView(slotExpr.data(), slotExpr.size()),
                MStringView(countExpr.data(), countExpr.size()),
                MStringView(byteOffsetExpr.data(), byteOffsetExpr.size()),
                allowMutCond,
                "isParallel"
            );
            return;
        }
        if(baseName == "Array" && eff.templateArgs.size() >= 2u && eff.templateArgs[0].type && GpuPartitionAnalyzer::ContainsGpuHandleField(eff, m_symbols, false)){
            u64 parsedCount = 0u;
            const usize arrCount = TryEvaluateGpuHandleArrayExtent(eff.templateArgs[1], m_symbols, parsedCount)
                ? static_cast<usize>(parsedCount)
                : 0u;
            out.append("{ { ");
            for(usize ai = 0u; ai < arrCount; ++ai){
                if(ai > 0u)
                    out.append(", ");
                MString elemSrc(srcExpr.data(), srcExpr.size(), m_arena);
                elemSrc.push_back('[');
                AppendUnsignedDecimal(elemSrc, static_cast<u32>(ai));
                elemSrc.push_back(']');
                selfSlot(selfSlot, *eff.templateArgs[0].type, fieldConst, MStringView(elemSrc.data(), elemSrc.size()));
            }
            out.append(" } }");
            return;
        }
        if(GpuPartitionAnalyzer::ContainsGpuHandleField(eff, m_symbols, false)){
            if(const ClassDecl* subCls = m_symbols.findClass(baseName)){
                MString subMangled(m_arena);
                __hidden_adhd_source_emitter::AppendCpuStructMangledName(subMangled, *subCls, eff.templateArgs, m_typeEmitter, m_arena);
                out.append(subMangled).append(fieldConst ? "<false>" : "<__AdhdIsMut>").append("::FromSlotStruct(").append(srcExpr).append(", isParallel)");
            }
            else{
                out.append("{}");
            }
            return;
        }
        out.append(srcExpr.data(), srcExpr.size());
    };

    for(const OrderedCpuStructEntry& entry : orderedStructs){
        out.append("    template<bool __AdhdIsMut = true>\r\n");
        out.append("    struct ").append(entry.mangledName).append(";\r\n");
    }

    const Span<const TemplateParamDecl> outerSavedP = m_activeTemplateParams;
    const Span<const TypeArg> outerSavedA = m_activeTemplateArgs;
    for(const OrderedCpuStructEntry& entry : orderedStructs){
        const ClassDecl* const cls = entry.cls;
        if(!cls)
            continue;
        if(!cls->templateParams.empty() && entry.concreteArgs.size() == cls->templateParams.size()){
            m_activeTemplateParams = cls->templateParams;
            m_activeTemplateArgs = entry.concreteArgs;
        }
        else{
            m_activeTemplateParams = {};
            m_activeTemplateArgs = {};
        }

        out.append("    template<bool __AdhdIsMut>\r\n");
        out.append("    struct ").append(entry.mangledName).append(" final{\r\n");
        const Span<const FieldDecl* const> fields = classFieldsSpan(*cls);
        for(const FieldDecl* f : fields){
            if(!f || f->isStatic || !f->type)
                continue;
            const TypeRef* resolvedFT = substType(f->type);
            out.append("        ");
            if(GpuPartitionAnalyzer::ContainsGpuHandleField(*resolvedFT, m_symbols, false)){
                if(f->isConst){
                    emitCpuRunnerTypeCpp(out, *resolvedFT, false);
                }
                else{
                    out.append("::std::conditional_t<__AdhdIsMut, ");
                    emitCpuRunnerTypeCpp(out, *resolvedFT, true);
                    out.append(", ");
                    emitCpuRunnerTypeCpp(out, *resolvedFT, false);
                    out.push_back('>');
                }
            }
            else{
                m_typeEmitter.emitTypeCpp(out, *resolvedFT);
            }
            out.push_back(' ');
            out.append(f->name.data(), f->name.size());
            out.append("{};\r\n");
        }
        const auto emitConversionOperator = [&](const b8 toMut){
            out.append("        [[nodiscard]] operator ").append(entry.mangledName).append(toMut ? "<true>" : "<false>").append("()const noexcept requires (").append(toMut ? "!__AdhdIsMut" : "__AdhdIsMut").append("){\r\n");
            out.append("            return ").append(entry.mangledName).append(toMut ? "<true>{ " : "<false>{ ");
            b8 firstField = true;
            for(const FieldDecl* f : fields){
                if(!f || f->isStatic || !f->type)
                    continue;
                if(!firstField)
                    out.append(", ");
                firstField = false;
                const TypeRef* resolvedFT = substType(f->type);
                const TypeRef* fUnw = m_symbols.unwrapTypeAlias(resolvedFT);
                const TypeRef& fEff = fUnw ? *fUnw : *resolvedFT;
                const MStringView fBase = m_symbols.resolveBaseTypeName(fEff.name);
                u64 arrCount = 0u;
                if(fBase == "Array" && fEff.templateArgs.size() >= 2u && fEff.templateArgs[0].type
                    && GpuPartitionAnalyzer::ContainsGpuHandleField(fEff, m_symbols, false)
                    && TryEvaluateGpuHandleArrayExtent(fEff.templateArgs[1], m_symbols, arrCount)){
                    out.append("{ { ");
                    for(u64 ai = 0u; ai < arrCount; ++ai){
                        if(ai > 0u)
                            out.append(", ");
                        out.append(f->name.data(), f->name.size()).push_back('[');
                        AppendUnsignedDecimal(out, static_cast<u32>(ai));
                        out.push_back(']');
                    }
                    out.append(" } }");
                }
                else{
                    out.append(f->name.data(), f->name.size());
                }
            }
            out.append(" };\r\n        }\r\n");
        };
        emitConversionOperator(false);

        auto fieldTypeHasDualModeMut = [&](const auto& selfDual, const TypeRef& tr, const u32 depth) -> b8{
            if(depth > 16u || tr.isFuncType)
                return false;
            const TypeRef* rTr = substType(&tr);
            const TypeRef* unw = m_symbols.unwrapTypeAlias(rTr);
            const TypeRef& eff = unw ? *unw : *rTr;
            const MStringView bn = m_symbols.resolveBaseTypeName(eff.name);
            if(bn == "Array" && !eff.templateArgs.empty() && eff.templateArgs[0].type)
                return selfDual(selfDual, *eff.templateArgs[0].type, depth + 1u);
            const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(bn);
            if(hk != GpuHandleKind::None){
                if((hk == GpuHandleKind::Span || hk == GpuHandleKind::Buffer || hk == GpuHandleKind::Ptr)
                    && eff.templateArgs.size() == 1u && eff.templateArgs[0].type
                    && GpuPartitionAnalyzer::ContainsGpuHandleField(*eff.templateArgs[0].type, m_symbols, false))
                    return false;
                return hk == GpuHandleKind::Span || hk == GpuHandleKind::Buffer || hk == GpuHandleKind::Ptr;
            }
            if(const ClassDecl* sub = m_symbols.findClass(bn); sub && !sub->isExtern && !sub->isGpuPipeline){
                const Span<const FieldDecl* const> sFields = classFieldsSpan(*sub);
                const Span<const TemplateParamDecl> sp = m_activeTemplateParams;
                const Span<const TypeArg> sa = m_activeTemplateArgs;
                if(!sub->templateParams.empty() && eff.templateArgs.size() == sub->templateParams.size()){
                    m_activeTemplateParams = sub->templateParams;
                    m_activeTemplateArgs = eff.templateArgs;
                }
                else{
                    m_activeTemplateParams = {};
                    m_activeTemplateArgs = {};
                }
                b8 anyDual = false;
                for(const FieldDecl* sf : sFields){
                    if(sf && !sf->isStatic && !sf->isConst && sf->type && selfDual(selfDual, *sf->type, depth + 1u)){
                        anyDual = true;
                        break;
                    }
                }
                m_activeTemplateParams = sp;
                m_activeTemplateArgs = sa;
                return anyDual;
            }
            return false;
        };
        b8 hasDualModeMutField = false;
        for(const FieldDecl* f : fields){
            if(f && !f->isStatic && !f->isConst && f->type && fieldTypeHasDualModeMut(fieldTypeHasDualModeMut, *f->type, 0u)){
                hasDualModeMutField = true;
                break;
            }
        }
        if(!hasDualModeMutField)
            emitConversionOperator(true);

        for(const MethodDecl* m : cls->methods){
            if(!m || m->isExtern || !m->hasBody || m->isConstructor || m->isDestructor || m->isSynthesizedMaterialMethod)
                continue;
            if(m->templateParams.empty()){
                if(!GpuPartitionAnalyzer::SupportsCpuMethodBody(*cls, *m, m_symbols, cls->templateParams, entry.concreteArgs))
                    continue;
            }
            else if(m->isGpuKernel || (m->isExtern && m->isSlangExtern && !m->isCppExtern()) || GpuPartitionAnalyzer::CpuHelperNeedsCoroutine(*m, m_symbols, nullptr)){
                continue;
            }

            MVector<u8> isHandleParam(m->params.size(), 0u, m_arena);
            u32 handleParamCount = 0u;
            for(usize pi = 0u; pi < m->params.size(); ++pi){
                const ParamDecl& p = m->params[pi];
                if(!p.type)
                    continue;
                const TypeRef* resolvedP = substType(p.type);
                const TypeRef* pUnw = m_symbols.unwrapTypeAlias(resolvedP);
                const TypeRef& pEff = pUnw ? *pUnw : *resolvedP;
                const MStringView pBase = m_symbols.resolveBaseTypeName(pEff.name);
                if(BuiltinTypeSemantics::ClassifyGpuHandleType(pBase) != GpuHandleKind::None
                    || GpuPartitionAnalyzer::IsGpuHandleStructType(*resolvedP, m_symbols))
                {
                    isHandleParam[pi] = 1u;
                    ++handleParamCount;
                }
            }

            if(!m->templateParams.empty() || handleParamCount > 0u){
                out.append("        template<");
                b8 firstTp = true;
                for(const TemplateParamDecl& tp : m->templateParams){
                    if(!firstTp)
                        out.append(", ");
                    firstTp = false;
                    m_typeEmitter.appendTemplateParamDeclCpp(out, tp);
                }
                for(u32 hi = 0u; hi < handleParamCount; ++hi){
                    if(!firstTp)
                        out.append(", ");
                    firstTp = false;
                    out.append("typename __AdhdMp_");
                    AppendUnsignedDecimal(out, hi);
                }
                out.append(">\r\n");
            }

            out.append("        ");
            if(m->isStatic)
                out.append("static ");
            const TypeRef* resolvedRet = m->returnType ? substType(m->returnType) : nullptr;
            const TypeRef* retUnw = resolvedRet ? m_symbols.unwrapTypeAlias(resolvedRet) : nullptr;
            if(!resolvedRet || IsVoidTypeRef(retUnw)){
                out.append("void");
            }
            else{
                const MStringView retBase = m_symbols.resolveBaseTypeName(retUnw ? retUnw->name : resolvedRet->name);
                if(BuiltinTypeSemantics::ClassifyGpuHandleType(retBase) != GpuHandleKind::None
                    || GpuPartitionAnalyzer::ContainsGpuHandleField(*resolvedRet, m_symbols, false))
                    emitCpuRunnerTypeCpp(out, *resolvedRet, !m->isStatic && !m->isConst);
                else
                    m_typeEmitter.emitReturnTypeCpp(out, *resolvedRet);
            }
            out.push_back(' ');
            if(m->isOperator)
                out.append("operator");
            out.append(m->name.data(), m->name.size());
            out.push_back('(');

            u32 mpIdx = 0u;
            for(usize pi = 0u; pi < m->params.size(); ++pi){
                if(pi > 0u)
                    out.append(", ");
                const ParamDecl& p = m->params[pi];
                const TypeRef* resolvedP = p.type ? substType(p.type) : nullptr;
                if(isHandleParam[pi]){
                    const b8 pIsMut = (p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out);
                    out.append(pIsMut ? "__AdhdMp_" : "const __AdhdMp_");
                    AppendUnsignedDecimal(out, mpIdx++);
                    out.append(pIsMut ? "&& " : "& ");
                    out.append(p.name.data(), p.name.size());
                }
                else if(resolvedP){
                    m_typeEmitter.emitParamTypeCpp(out, p.mode, *resolvedP, true, false);
                    out.push_back(' ');
                    out.append(p.name.data(), p.name.size());
                }
            }
            out.push_back(')');
            if(m->isConst && !m->isStatic)
                out.append("const");
            out.append("{\r\n");

            {
                CpuRunnerEmitScope methodScope(*this);
                methodScope.activateRunner(nullptr, nullptr, false, false, nullptr, false, false, false);
                m_activeOwnerClass = cls;
                emitMethodBodyBlock(out, *m, 3u, resolvedRet);
            }
            out.append("        }\r\n");
        }

        b8 firstField = true;

        MString cppSlotStruct(m_arena);
        m_typeEmitter.appendQualifiedName(cppSlotStruct, cls->cppNamespace, cls->name);
        if(!entry.concreteArgs.empty())
            m_typeEmitter.emitTypeArgListCpp(cppSlotStruct, entry.concreteArgs);

        out.append("        [[nodiscard]] static ").append(entry.mangledName).append("<__AdhdIsMut> FromSlotStruct(const ").append(cppSlotStruct).append("& __adhd_src, const ::b8 isParallel)noexcept{\r\n");
        out.append("            (void)__adhd_src; (void)isParallel;\r\n");
        out.append("            return ").append(entry.mangledName).append("<__AdhdIsMut>{ ");
        firstField = true;
        for(const FieldDecl* f : fields){
            if(!f || f->isStatic || !f->type)
                continue;
            if(!firstField)
                out.append(", ");
            firstField = false;
            const TypeRef* resolvedFT = substType(f->type);
            MString fSrc("__adhd_src.", m_arena);
            fSrc.append(f->name.data(), f->name.size());
            emitFieldFromSlot(emitFieldFromSlot, *resolvedFT, f->isConst, MStringView(fSrc.data(), fSrc.size()));
        }
        out.append(" };\r\n        }\r\n");

        out.append("        template<typename SrcT>\r\n");
        out.append("        [[nodiscard]] static ").append(entry.mangledName).append("<__AdhdIsMut> FromAny(SrcT&& __adhd_src, const ::b8 isParallel)noexcept{\r\n");
        out.append("            if constexpr(::std::is_same_v<::std::remove_cvref_t<SrcT>, ").append(cppSlotStruct).append(">){\r\n");
        out.append("                return FromSlotStruct(__adhd_src, isParallel);\r\n");
        out.append("            }\r\n");
        out.append("            else{\r\n");
        out.append("                (void)__adhd_src; (void)isParallel;\r\n");
        out.append("                return ").append(entry.mangledName).append("<__AdhdIsMut>{ ");
        firstField = true;
        for(const FieldDecl* f : fields){
            if(!f || f->isStatic || !f->type)
                continue;
            if(!firstField)
                out.append(", ");
            firstField = false;
            const TypeRef* resolvedFT = substType(f->type);
            MString fSrc("__adhd_src.", m_arena);
            fSrc.append(f->name.data(), f->name.size());
            emitCpuMirrorToHandleExprCpp(out, *resolvedFT, f->isConst ? MStringView("false") : MStringView("__AdhdIsMut"), MStringView(fSrc.data(), fSrc.size()), "isParallel");
        }
        out.append(" };\r\n            }\r\n        }\r\n");
        out.append("    };\r\n\r\n");
    }
    m_activeTemplateParams = outerSavedP;
    m_activeTemplateArgs = outerSavedA;
}

void SourceEmitter::emitGpuKernelCpuRunnerSignature(MString& out, const MethodDecl& kernel, const CpuRunnerEmitKind::Enum kind, const ClassDecl* const ownerPipeline, const GpuTemplateInstantiation* const gpuTemplateInst, const b8 withSpecConst)const{
    const u8 dim = ownerPipeline ? 3u : (kernel.gpuKernelDim >= 1u && kernel.gpuKernelDim <= 3u ? kernel.gpuKernelDim : 1u);
    const b8 hasStructParams = ownerPipeline
        ? GpuPartitionAnalyzer::HasCpuRunnerTemplatedStructParam(*ownerPipeline, m_symbols)
        : GpuPartitionAnalyzer::HasCpuRunnerTemplatedStructParam(kernel, m_symbols);
    MVector<const Stmt*> specConsts(m_arena);
    GpuPartitionAnalyzer::CollectReferencedSpecConstDecls(ownerPipeline ? nullptr : &kernel, ownerPipeline, m_symbols, m_arena, specConsts);
    const b8 hasSpecConsts = !specConsts.empty();
    const auto isSkippedStageIo = [&](const usize paramIndex, const ParamDecl& p)noexcept -> b8{
        return ownerPipeline != nullptr && GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*ownerPipeline, kernel, paramIndex, p, m_symbols);
    };
    const auto appendTargetStructPrefix = [&](){
        if(gpuTemplateInst){
            if(ownerPipeline && gpuTemplateInst->templatePipeline)
                out.append(gpuTemplateInst->templatePipeline->name.data(), gpuTemplateInst->templatePipeline->name.size());
            else if(gpuTemplateInst->templateKernel)
                out.append(gpuTemplateInst->templateKernel->name.data(), gpuTemplateInst->templateKernel->name.size()).append("GpuKernel");
            else if(ownerPipeline)
                out.append(ownerPipeline->name.data(), ownerPipeline->name.size());
            else
                out.append(kernel.name.data(), kernel.name.size()).append("GpuKernel");
            m_typeEmitter.emitTypeArgListCpp(out, gpuTemplateInst->templateArgs);
        }
        else if(ownerPipeline){
            out.append(ownerPipeline->name.data(), ownerPipeline->name.size());
        }
        else{
            out.append(kernel.name.data(), kernel.name.size()).append("GpuKernel");
        }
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
            if(p.type && GpuPartitionAnalyzer::IsCpuRunnerTemplatedParamType(*p.type, m_symbols)){
                if(!firstT)
                    out.append(", ");
                firstT = false;
                out.append("typename __AdhdCpuParam_");
                AppendUnsignedDecimal(out, static_cast<u32>(pi));
            }
        }
        out.append(">\r\n");
    };
    const auto emitParamList = [&](const b8 includeParallelFnType, const b8 includeParallelFnParam, const b8 wrapRawOrConstName, const b8 includeSpecConstParam){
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
        if(includeSpecConstParam){
            comma();
            out.append("const SpecConstants& __adhd_spec");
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
                if(GpuPartitionAnalyzer::ContainsGpuHandleField(*pEff.templateArgs[0].type, m_symbols, false)){
                    out.append("const __AdhdCpuParam_");
                    AppendUnsignedDecimal(out, static_cast<u32>(pi));
                    out.append("& ");
                    if(wrapRawOrConstName)
                        out.append("__adhd_arg_");
                    out.append(p.name.data(), p.name.size());
                }
                else{
                    out.append("const ::Span<");
                    if(!pIsMut)
                        out.append("const ");
                    m_typeEmitter.emitTypeCpp(out, *pEff.templateArgs[0].type);
                    out.append("> ");
                    out.append(p.name.data(), p.name.size());
                }
            }
            else if(pHk == GpuHandleKind::Ptr && pEff.templateArgs.size() == 1u && pEff.templateArgs[0].type){
                out.append(pIsMut ? "__AdhdCpuParam_" : "const __AdhdCpuParam_");
                AppendUnsignedDecimal(out, static_cast<u32>(pi));
                out.append(pIsMut ? "&& " : "& ");
                if(wrapRawOrConstName)
                    out.append("__adhd_arg_");
                out.append(p.name.data(), p.name.size());
            }
            else if(pHk == GpuHandleKind::Constant && pEff.templateArgs.size() == 1u && pEff.templateArgs[0].type){
                if(GpuPartitionAnalyzer::ContainsGpuHandleField(*pEff.templateArgs[0].type, m_symbols, false)){
                    out.append("const __AdhdCpuParam_");
                    AppendUnsignedDecimal(out, static_cast<u32>(pi));
                    out.append("& ");
                    if(wrapRawOrConstName)
                        out.append("__adhd_arg_");
                    out.append(p.name.data(), p.name.size());
                }
                else{
                    out.append("const ");
                    m_typeEmitter.emitTypeCpp(out, *pEff.templateArgs[0].type);
                    out.append("& ");
                    if(wrapRawOrConstName)
                        out.append("__adhd_arg_");
                    out.append(p.name.data(), p.name.size());
                }
            }
            else if(pHk == GpuHandleKind::RawBuffer || pHk == GpuHandleKind::RWRawBuffer){
                const b8 isRawWrite = (pHk == GpuHandleKind::RWRawBuffer);
                out.append(isRawWrite ? "const ::Span<::u8> " : "const ::Span<const ::u8> ");
                if(wrapRawOrConstName)
                    out.append("__adhd_arg_");
                out.append(p.name.data(), p.name.size());
            }
            else if(BuiltinTypeSemantics::IsGpuHandleCpuTextureCompatible(pHk) && pEff.templateArgs.size() == 1u && pEff.templateArgs[0].type){
                out.append("const ");
                out.append(SourceEmitter::CpuTextureCppTypePrefix(pHk));
                if(SourceEmitter::IsReadOnlyGpuTextureKind(pHk))
                    out.append("const ");
                m_typeEmitter.emitTypeCpp(out, *pEff.templateArgs[0].type);
                out.append(">& ");
                out.append(p.name.data(), p.name.size());
            }
            else if(pHk == GpuHandleKind::Sampler || pHk == GpuHandleKind::SamplerComparison){
                out.append(__hidden_adhd_source_emitter::CpuSamplerCppType(pHk));
                out.append(p.name.data(), p.name.size());
            }
            else if(pHk == GpuHandleKind::AccelStruct){
                out.append("const ::GpuCpuAccelStruct& ");
                out.append(p.name.data(), p.name.size());
            }
            else if(GpuPartitionAnalyzer::IsGpuHandleStructType(*p.type, m_symbols)){
                out.append(pIsMut ? "__AdhdCpuParam_" : "const __AdhdCpuParam_");
                AppendUnsignedDecimal(out, static_cast<u32>(pi));
                out.append(pIsMut ? "&& " : "& ");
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
        MVector<CpuRunnerHelperSpec> helpers(m_arena);
        const b8 runnerUsesWaveSync = GpuPartitionAnalyzer::CpuRunnerUsesWaveSync(kernel, m_symbols, ownerPipeline);
        if(collectCpuRunnerHelpers(kernel, ownerPipeline, helpers)){
            emitCpuRunnerHandleStructDefs(out, kernel, Span<const CpuRunnerHelperSpec>(helpers.data(), helpers.size()), ownerPipeline);
            emitGpuCpuHelperMethods(out, ownerPipeline, helpers, runnerUsesWaveSync, hasSpecConsts);
        }

        const u32 defaultWaveSize = (kernel.hasWaveSize && (kernel.waveSize == 4u || kernel.waveSize == 8u || kernel.waveSize == 16u || kernel.waveSize == 32u || kernel.waveSize == 64u))
            ? kernel.waveSize
            : 32u;
        MString runImplTmpl(m_arena);
        runImplTmpl.append("bool IsParallel, ::u32 WaveSize = ");
        AppendUnsignedDecimal(runImplTmpl, defaultWaveSize);
        runImplTmpl.append("u, typename ParallelForFn");
        emitTemplateHeader(MStringView(runImplTmpl.data(), runImplTmpl.size()));
        out.append("    static void RunCpuImpl(");
        emitParamList(true, true, true, hasSpecConsts);
        out.append(");\r\n\r\n");

        emitTemplateHeader("typename ParallelForFn");
        out.append("    static void RunCpuWith(");
        emitParamList(true, true, false, false);
        out.append("){\r\n        RunCpuImpl<true>(forEachIndex, ");
        if(hasSpecConsts)
            out.append("SpecConstants{}, ");
        emitForwardArgs();
        out.append(");\r\n    }\r\n\r\n");

        if(hasSpecConsts){
            emitTemplateHeader("typename ParallelForFn");
            out.append("    static void RunCpuWith(");
            emitParamList(true, true, false, true);
            out.append("){\r\n        RunCpuImpl<true>(forEachIndex, __adhd_spec, ");
            emitForwardArgs();
            out.append(");\r\n    }\r\n\r\n");
        }

        if(hasStructParams || gpuTemplateInst != nullptr){
            emitTemplateHeader({});
            out.append("    static void RunCpu(");
            emitParamList(false, false, false, false);
            out.append("){\r\n");
            out.append("        RunCpuImpl<false>([](const ::u32 __adhd_n, auto&& __adhd_fn){\r\n");
            out.append("            for(::u32 __adhd_i = 0u; __adhd_i < __adhd_n; ++__adhd_i)\r\n");
            out.append("                __adhd_fn(__adhd_i);\r\n");
            out.append("        }, ");
            if(hasSpecConsts)
                out.append("SpecConstants{}, ");
            emitForwardArgs();
            out.append(");\r\n    }\r\n");
            if(hasSpecConsts){
                emitTemplateHeader({});
                out.append("    static void RunCpu(");
                emitParamList(false, false, false, true);
                out.append("){\r\n");
                out.append("        RunCpuImpl<false>([](const ::u32 __adhd_n, auto&& __adhd_fn){\r\n");
                out.append("            for(::u32 __adhd_i = 0u; __adhd_i < __adhd_n; ++__adhd_i)\r\n");
                out.append("                __adhd_fn(__adhd_i);\r\n");
                out.append("        }, __adhd_spec, ");
                emitForwardArgs();
                out.append(");\r\n    }\r\n");
            }
        }
        else{
            out.append("    static void RunCpu(");
            emitParamList(false, false, false, false);
            out.append(");\r\n");
            if(hasSpecConsts){
                out.append("    static void RunCpu(");
                emitParamList(false, false, false, true);
                out.append(");\r\n");
            }
        }
    }
    else if(kind == CpuRunnerEmitKind::DefRunCpu){
        out.append("void ");
        appendTargetStructPrefix();
        out.append("::RunCpu(");
        emitParamList(false, false, false, withSpecConst);
        out.append("){\r\n");
    }
    else{
        emitTemplateHeader("bool IsParallel, ::u32 WaveSize, typename ParallelForFn");
        out.append("inline void ");
        appendTargetStructPrefix();
        out.append("::RunCpuImpl(");
        emitParamList(true, true, true, hasSpecConsts);
        out.append("){\r\n");
    }
}

void SourceEmitter::emitGpuKernelCpuRunnerImpl(MString& out, const MethodDecl& kernel, const ClassDecl* const ownerPipeline, const GpuTemplateInstantiation* const gpuTemplateInst)const{
    const u8 dim = kernel.gpuKernelDim >= 1u && kernel.gpuKernelDim <= 3u ? kernel.gpuKernelDim : 1u;
    CpuRunnerEmitScope emitScope(*this);

    MVector<CpuRunnerHelperSpec> helpers(m_arena);
    if(!collectCpuRunnerHelpers(kernel, ownerPipeline, helpers))
        return;

    MVector<const Stmt*> specConsts(m_arena);
    GpuPartitionAnalyzer::CollectReferencedSpecConstDecls(ownerPipeline ? nullptr : &kernel, ownerPipeline, m_symbols, m_arena, specConsts);
    const b8 hasSpecConsts = !specConsts.empty();

    const auto isSkippedStageIo = [&](const usize paramIndex, const ParamDecl& p)noexcept -> b8{
        return ownerPipeline != nullptr && GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*ownerPipeline, kernel, paramIndex, p, m_symbols);
    };

    emitGpuKernelCpuRunnerSignature(out, kernel, CpuRunnerEmitKind::DefRunCpuImpl, ownerPipeline, gpuTemplateInst);
    if(hasSpecConsts)
        out.append("    (void)__adhd_spec;\r\n");
    for(usize pi = 0u; pi < kernel.params.size(); ++pi){
        const ParamDecl& p = kernel.params[pi];
        if(!p.type || isSkippedStageIo(pi, p))
            continue;
        const TypeRef* pUnwrapped = m_symbols.unwrapTypeAlias(p.type);
        const TypeRef& pEff = pUnwrapped ? *pUnwrapped : *p.type;
        const MStringView pBase = m_symbols.resolveBaseTypeName(pEff.name);
        const GpuHandleKind::Enum pHk = BuiltinTypeSemantics::ClassifyGpuHandleType(pBase);
        const b8 pIsMut = (p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out);
        if((pHk == GpuHandleKind::Span || pHk == GpuHandleKind::Buffer)
            && pEff.templateArgs.size() == 1u && pEff.templateArgs[0].type
            && GpuPartitionAnalyzer::ContainsGpuHandleField(*pEff.templateArgs[0].type, m_symbols, false)){
            const TypeRef& elemType = *pEff.templateArgs[0].type;
            out.append("    using __AdhdSrcElem_");
            AppendUnsignedDecimal(out, static_cast<u32>(pi));
            out.append(" = ::std::remove_cv_t<::std::remove_pointer_t<decltype(__adhd_arg_").append(p.name).append(".data())>>;\r\n");
            out.append("    const auto ").append(p.name).append(" = ::MakeGpuCpuMappedSpan<");
            emitCpuRunnerTypeCpp(out, elemType, false);
            out.append(">(::Span<const __AdhdSrcElem_");
            AppendUnsignedDecimal(out, static_cast<u32>(pi));
            out.append(">(__adhd_arg_").append(p.name).append(".data(), static_cast<::usize>(__adhd_arg_").append(p.name).append(".size())), +[](const __AdhdSrcElem_");
            AppendUnsignedDecimal(out, static_cast<u32>(pi));
            out.append("& __adhd_e, const ::b8 __adhd_par)noexcept{ return ");
            emitCpuRunnerTypeCpp(out, elemType, false);
            out.append("::FromAny(__adhd_e, __adhd_par); }, IsParallel);\r\n");
        }
        else if(pHk == GpuHandleKind::Ptr && pEff.templateArgs.size() == 1u && pEff.templateArgs[0].type){
            const TypeRef& elemType = *pEff.templateArgs[0].type;
            if(GpuPartitionAnalyzer::ContainsGpuHandleField(elemType, m_symbols, false)){
                out.append("    const ::GpuCpuMappedPtr<");
                m_typeEmitter.emitTypeCpp(out, elemType);
                out.append(", ");
                emitCpuRunnerTypeCpp(out, elemType, false);
                out.append("> ").append(p.name).append("{ ::GpuCpuPtr<const ");
                m_typeEmitter.emitTypeCpp(out, elemType);
                out.append(">(__adhd_arg_").append(p.name).append(", IsParallel).address, &");
                emitCpuRunnerTypeCpp(out, elemType, false);
                out.append("::FromSlotStruct, IsParallel };\r\n");
            }
            else{
                out.append("    const ::GpuCpuPtr<");
                if(!pIsMut)
                    out.append("const ");
                m_typeEmitter.emitTypeCpp(out, elemType);
                out.append("> ").append(p.name).append("{ __adhd_arg_").append(p.name).append(", IsParallel };\r\n");
            }
        }
        else if(pHk == GpuHandleKind::Constant && pEff.templateArgs.size() == 1u && pEff.templateArgs[0].type){
            out.append("    const ");
            emitCpuRunnerTypeCpp(out, pEff, true);
            out.push_back(' ');
            if(GpuPartitionAnalyzer::ContainsGpuHandleField(*pEff.templateArgs[0].type, m_symbols, false)){
                out.append(p.name).append("{ ");
                emitCpuRunnerTypeCpp(out, *pEff.templateArgs[0].type, true);
                out.append("::FromAny(__adhd_arg_").append(p.name).append(", IsParallel), true };\r\n");
            }
            else{
                out.append(p.name).append("{ __adhd_arg_").append(p.name).append(" };\r\n");
            }
        }
        else if(pHk == GpuHandleKind::RawBuffer || pHk == GpuHandleKind::RWRawBuffer){
            const b8 isRW = (pHk == GpuHandleKind::RWRawBuffer);
            out.append(isRW ? "    const ::GpuCpuRWRawBuffer " : "    const ::GpuCpuRawBuffer ")
                .append(p.name).append("{ __adhd_arg_").append(p.name);
            if(isRW)
                out.append(", IsParallel");
            out.append(" };\r\n");
        }
        else if(GpuPartitionAnalyzer::IsGpuHandleStructType(*p.type, m_symbols)){
            const b8 isTopHandleArray = (pBase == "Array" && pEff.templateArgs.size() >= 2u && pEff.templateArgs[0].type != nullptr);
            if(const ClassDecl* pCls = m_symbols.findClass(pBase)){
                out.append(pIsMut ? "    " : "    const ");
                emitCpuRunnerTypeCpp(out, *p.type, pIsMut);
                out.push_back(' ');
                out.append(p.name).append(" = ");
                MString subMangled(m_arena);
                __hidden_adhd_source_emitter::AppendCpuStructMangledName(subMangled, *pCls, pEff.templateArgs, m_typeEmitter, m_arena);
                out.append(subMangled).append(pIsMut ? "<true>" : "<false>").append("::FromAny(__adhd_arg_").append(p.name).append(", IsParallel);\r\n");
            }
            else if(isTopHandleArray){
                MString rootSrc("__adhd_arg_", m_arena);
                rootSrc.append(p.name.data(), p.name.size());
                out.append(pIsMut ? "    " : "    const ");
                emitCpuRunnerTypeCpp(out, *p.type, pIsMut);
                out.push_back(' ');
                out.append(p.name).append(" = ");
                emitCpuMirrorToHandleExprCpp(out, *p.type, pIsMut ? MStringView("true") : MStringView("false"), MStringView(rootSrc.data(), rootSrc.size()), "IsParallel");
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

    out.append("    static_assert(WaveSize == 4u || WaveSize == 8u || WaveSize == 16u || WaveSize == 32u || WaveSize == 64u, \"CPU runner WaveSize must be 4, 8, 16, 32, or 64\");\r\n");

    const b8 hasGroupShared = GpuPartitionAnalyzer::CpuRunnerHasGroupShared(kernel, m_symbols, ownerPipeline);
    const b8 usesGroupSync = GpuPartitionAnalyzer::CpuRunnerUsesGroupSync(kernel, m_symbols, ownerPipeline);
    const b8 usesWaveSync = GpuPartitionAnalyzer::CpuRunnerUsesWaveSync(kernel, m_symbols, ownerPipeline);
    const b8 usesWorkgroupCoords = GpuPartitionAnalyzer::CpuRunnerUsesWorkgroupCoords(kernel, m_symbols, ownerPipeline);
    MVector<__hidden_adhd_source_emitter::HelperGroupSharedEntry> helperGsEntries(m_arena);
    __hidden_adhd_source_emitter::CollectHelperGroupSharedEntries(helpers, m_arena, helperGsEntries);
    const b8 hasHelperGroupShared = !helperGsEntries.empty();
    const b8 usesCoroutine = usesGroupSync || usesWaveSync;
    if(usesCoroutine)
        out.append("    using __AdhdWaveMask = ::std::conditional_t<(WaveSize > 32u), ::u64, ::u32>;\r\n");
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

        HashMap<const Stmt*, MString, MetaArena> gsRemap(m_arena);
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
                    gsRemap.emplace(s, remapped);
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
        if(hasHelperGroupShared)
            out.append("        __AdhdCpuHelperGroupShared __adhd_hgs{};\r\n");
        emitHoistedGroupShared(emitHoistedGroupShared, Span<const Stmt* const>(kernel.body.data(), kernel.body.size()));

        if(usesCoroutine){
            out.append("        ::__hidden_gpu_span::CpuCoroutineSlabScope __adhd_coro_slab{};\r\n");
            out.append("        const ::u32 __adhd_grp_z = __adhd_glinear / __adhd_gxy;\r\n");
            out.append("        const ::u32 __adhd_grem = __adhd_glinear % __adhd_gxy;\r\n");
            out.append("        const ::u32 __adhd_grp_y = __adhd_grem / ").append(gxExpr).append(";\r\n");
            out.append("        const ::u32 __adhd_grp_x = __adhd_grem % ").append(gxExpr).append(";\r\n");
            if(!ownerPipeline)
                out.append("        (void)").append(gyExpr).append(";\r\n");
            out.append("        constexpr ::u32 __adhd_group_lanes = ").append(tgx).append(" * ").append(tgy).append(" * ").append(tgz).append(";\r\n");
            if(usesWaveSync){
                out.append("        constexpr ::u32 __adhd_wave_count = (__adhd_group_lanes + WaveSize - 1u) / WaveSize;\r\n");
                out.append("        ::__hidden_gpu_span::CpuWaveState<__AdhdWaveMask> __adhd_waves[__adhd_wave_count]{};\r\n");
            }
            out.append("        auto __adhd_make_lane = [&](const ::u32 __adhd_gid_x, const ::u32 __adhd_gid_y, const ::u32 __adhd_gid_z, const ::u32 __adhd_ltid_x, const ::u32 __adhd_ltid_y, const ::u32 __adhd_ltid_z, const ::u32 __adhd_tid_x, const ::u32 __adhd_tid_y, const ::u32 __adhd_tid_z, const ::u32 __adhd_gidx) -> ::__hidden_gpu_span::CpuLaneTask<__AdhdWaveMask> {\r\n");
            out.append("            (void)__adhd_gid_x; (void)__adhd_gid_y; (void)__adhd_gid_z;\r\n");
            out.append("            (void)__adhd_ltid_x; (void)__adhd_ltid_y; (void)__adhd_ltid_z;\r\n");
            out.append("            (void)__adhd_tid_x; (void)__adhd_tid_y; (void)__adhd_tid_z; (void)__adhd_gidx;\r\n");
            if(usesWaveSync)
                out.append("            ::__hidden_gpu_span::CpuWaveKey __adhd_wave_key{};\r\n            (void)__adhd_wave_key;\r\n");
            if(!ownerPipeline && !usesGroupSync){
                out.append("            if(__adhd_tid_x >= countX");
                if(dim >= 2u) out.append(" || __adhd_tid_y >= countY");
                if(dim >= 3u) out.append(" || __adhd_tid_z >= countZ");
                out.append(")\r\n                co_return;\r\n");
            }
            else{
                emitSemanticLocals(3u);
            }
            emitScope.activateRunner(&helpers, ownerPipeline, true, usesWaveSync, &gsRemap, hasHelperGroupShared, usesWaveSync, hasSpecConsts);
            const TypeRef* prevKernelRetType = m_activeReturnType;
            m_activeReturnType = nullptr;
            emitStatementList(out, kernel.body, 3u);
            m_activeReturnType = prevKernelRetType;
            out.append("            co_return;\r\n        };\r\n");
            out.append("        ::__hidden_gpu_span::CpuLaneTaskStorage<__AdhdWaveMask, __adhd_group_lanes> __adhd_lanes{};\r\n");
            out.append("        for(::u32 __adhd_lz = 0u; __adhd_lz < ").append(tgz).append("; ++__adhd_lz){\r\n");
            out.append("            for(::u32 __adhd_ly = 0u; __adhd_ly < ").append(tgy).append("; ++__adhd_ly){\r\n");
            out.append("                for(::u32 __adhd_lx = 0u; __adhd_lx < ").append(tgx).append("; ++__adhd_lx){\r\n");
            out.append("                    const ::u32 __adhd_tx = __adhd_grp_x * ").append(tgx).append(" + __adhd_lx;\r\n");
            out.append("                    const ::u32 __adhd_ty = __adhd_grp_y * ").append(tgy).append(" + __adhd_ly;\r\n");
            out.append("                    const ::u32 __adhd_tz = __adhd_grp_z * ").append(tgz).append(" + __adhd_lz;\r\n");
            out.append("                    const ::u32 __adhd_li = (__adhd_lz * ").append(tgy).append(" + __adhd_ly) * ").append(tgx).append(" + __adhd_lx;\r\n");
            out.append("                    __adhd_lanes[__adhd_li] = __adhd_make_lane(__adhd_grp_x, __adhd_grp_y, __adhd_grp_z, __adhd_lx, __adhd_ly, __adhd_lz, __adhd_tx, __adhd_ty, __adhd_tz, __adhd_li);\r\n");
            out.append("                }\r\n            }\r\n        }\r\n");
            out.append(usesWaveSync
                ? "        ::__hidden_gpu_span::RunCpuCoroutineWorkgroup<WaveSize, __AdhdWaveMask>(__adhd_group_lanes, __adhd_lanes.data(), true, __adhd_waves);\r\n"
                : "        ::__hidden_gpu_span::RunCpuCoroutineWorkgroup<WaveSize, __AdhdWaveMask>(__adhd_group_lanes, __adhd_lanes.data(), false, nullptr);\r\n");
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
            emitScope.activateRunner(&helpers, ownerPipeline, false, false, &gsRemap, hasHelperGroupShared, false, hasSpecConsts);
            const TypeRef* prevKernelRetType = m_activeReturnType;
            m_activeReturnType = nullptr;
            emitStatementList(out, kernel.body, 6u);
            m_activeReturnType = prevKernelRetType;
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

        emitScope.activateRunner(&helpers, nullptr, false, false, nullptr, false, false, hasSpecConsts);
        const TypeRef* prevKernelRetType = m_activeReturnType;
        m_activeReturnType = nullptr;
        emitStatementList(out, kernel.body, 2u);
        m_activeReturnType = prevKernelRetType;
        out.append("    });\r\n}\r\n\r\n");
    }
    m_lineTracker.resetToGenerated(out);
}

void SourceEmitter::emitGpuKernelCpuRunner(MString& out, const MethodDecl& kernel, const ClassDecl* const ownerPipeline)const{
    const u8 dim = ownerPipeline ? 3u : (kernel.gpuKernelDim >= 1u && kernel.gpuKernelDim <= 3u ? kernel.gpuKernelDim : 1u);
    MVector<const Stmt*> specConsts(m_arena);
    GpuPartitionAnalyzer::CollectReferencedSpecConstDecls(ownerPipeline ? nullptr : &kernel, ownerPipeline, m_symbols, m_arena, specConsts);
    const b8 hasSpecConsts = !specConsts.empty();

    const auto emitDefBody = [&](const b8 withSpecConst){
        emitGpuKernelCpuRunnerSignature(out, kernel, CpuRunnerEmitKind::DefRunCpu, ownerPipeline, nullptr, withSpecConst);
        out.append("    RunCpuImpl<false>([](const ::u32 __adhd_n, auto&& __adhd_fn){\r\n");
        out.append("        for(::u32 __adhd_i = 0u; __adhd_i < __adhd_n; ++__adhd_i)\r\n");
        out.append("            __adhd_fn(__adhd_i);\r\n");
        out.append("    }, ");
        if(hasSpecConsts)
            out.append(withSpecConst ? "__adhd_spec, " : "SpecConstants{}, ");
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
    };

    emitDefBody(false);
    if(hasSpecConsts)
        emitDefBody(true);
}

void SourceEmitter::emitOutOfClassCallable(MString& out, const ClassDecl* ownerClass, const MethodDecl& callable, const b8 emitBody, const b8 emitInlineKeyword, const b8 includeTemplateDefaults)const{
    const ClassDecl* prevOwnerClass = m_activeOwnerClass;
    const b8 prevOwnerNeedsArena = m_activeOwnerNeedsArena;
    m_activeOwnerClass = ownerClass;
    m_activeOwnerNeedsArena = ownerClass ? ownerClass->needsClassArena : false;

    if(emitBody && m_suppressLineDirectivesDepth == 0u)
        m_lineTracker.emitLine(out, callable.span);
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
        m_lineTracker.resetToGenerated(out);
    }
    else{
        out.append(";\r\n\r\n");
    }

    m_activeOwnerClass = prevOwnerClass;
    m_activeOwnerNeedsArena = prevOwnerNeedsArena;
}

void SourceEmitter::emitSynthesizedNoexceptClauses(MString& out, const Span<const NoexceptClause> clauses)const{
    if(clauses.empty())
        return;

    HashSet<MStringView, MetaArena, MStringViewHash> seenClauses(m_arena);
    MVector<MString> renderedClauses(m_arena);
    renderedClauses.reserve(clauses.size());

    const MStringMap<MString>* const prevLocalSubs = m_noexceptLocalSubstitutions;
    const HashMap<const Expr*, MString, MetaArena>* const prevSubexprSubs = m_noexceptSubexprSubstitutions;

    for(const NoexceptClause& clause : clauses){
        MString rendered(m_arena);
        switch(clause.kind){
        case NoexceptClauseKind::NothrowDestructible:
            if(clause.targetType){
                rendered.append("::IsNothrowDestructible_V<");
                m_typeEmitter.emitTypeCpp(rendered, *clause.targetType);
                rendered.push_back('>');
            }
            break;
        case NoexceptClauseKind::NothrowDefaultConstructible:
            if(clause.targetType){
                rendered.append("::IsNothrowDefaultConstructible_V<");
                m_typeEmitter.emitTypeCpp(rendered, *clause.targetType);
                rendered.push_back('>');
            }
            break;
        case NoexceptClauseKind::ExprNoexcept:
            if(clause.expr){
                MStringMap<MString> localSubs(m_arena);
                for(const NoexceptLocalBinding& lb : clause.localBindings){
                    if(!lb.type || lb.name.empty())
                        continue;
                    MString sub("::DeclVal<", m_arena);
                    if(lb.isConst)
                        sub.append("const ");
                    m_typeEmitter.emitTypeCpp(sub, *lb.type);
                    sub.append("&>()");
                    localSubs.emplace(MString(lb.name.data(), lb.name.size(), m_arena), Move(sub));
                }

                HashMap<const Expr*, MString, MetaArena> subexprSubs(m_arena);
                for(const NoexceptSubexprBinding& sb : clause.subexprBindings){
                    if(!sb.expr || !sb.type)
                        continue;
                    MString sub("::DeclVal<", m_arena);
                    if(sb.preserveRefMode){
                        m_typeEmitter.emitTypeCpp(sub, *sb.type);
                    }
                    else if(sb.isMutableLvalue){
                        m_typeEmitter.emitTypeCpp(sub, *sb.type, true);
                        sub.push_back('&');
                    }
                    else{
                        if(sb.isConstRef)
                            sub.append("const ");
                        m_typeEmitter.emitTypeCpp(sub, *sb.type, true);
                        if(sb.isConstRef)
                            sub.push_back('&');
                    }
                    sub.append(">()");
                    subexprSubs.emplace(sb.expr, Move(sub));
                }

                rendered.append("noexcept(");
                if(clause.staticCastBool){
                    rendered.append("static_cast<b8>(");
                }
                else if(clause.conversionTarget){
                    rendered.append("::DeclVal<void(*)(");
                    m_typeEmitter.emitTypeCpp(rendered, *clause.conversionTarget);
                    rendered.append(")noexcept>()(");
                }
                m_noexceptLocalSubstitutions = localSubs.empty() ? nullptr : &localSubs;
                m_noexceptSubexprSubstitutions = subexprSubs.empty() ? nullptr : &subexprSubs;
                emitExpr(rendered, *clause.expr);
                m_noexceptSubexprSubstitutions = prevSubexprSubs;
                m_noexceptLocalSubstitutions = prevLocalSubs;
                if(clause.staticCastBool || clause.conversionTarget)
                    rendered.push_back(')');
                rendered.push_back(')');
            }
            break;
        }
        if(rendered.empty())
            continue;
        const MStringView view(rendered.data(), rendered.size());
        if(seenClauses.find(view) != seenClauses.end())
            continue;
        renderedClauses.push_back(Move(rendered));
        const MString& stored = renderedClauses.back();
        seenClauses.insert(MStringView(stored.data(), stored.size()));
    }

    if(renderedClauses.empty())
        return;

    out.append("noexcept(");
    for(usize i = 0u; i < renderedClauses.size(); ++i){
        if(i != 0u)
            out.append(" && ");
        const MString& c = renderedClauses[i];
        out.append(c.data(), c.size());
    }
    out.push_back(')');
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

void SourceEmitter::emitMethodBodyBlock(MString& out, const MethodDecl& method, const u32 indent, const TypeRef* const overrideReturnType)const{
    const Span<const TemplateParamDecl> prevCallableTemplateParams = m_activeCallableTemplateParams;
    m_activeCallableTemplateParams = method.templateParams;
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
    const TypeRef* prevActiveReturnType = m_activeReturnType;
    const u32 prevParallelWorkerDepth = m_parallelWorkerDepth;
    const b8 prevHasActiveTaskScope = m_hasActiveTaskScope;
    const u32 prevTaskGuardCounter = m_taskGuardCounter;
    const u32 prevSwitchBreakLabel = m_activeSwitchBreakLabelLine;
    const TypeRef* const effRetType = overrideReturnType ? overrideReturnType : method.returnType;
    m_activeCallerArenaReturnType = (!method.isConstructor && !method.isDestructor && hasResultArena) ? effRetType : nullptr;
    m_activeReturnType = (!method.isConstructor && !method.isDestructor) ? effRetType : nullptr;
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
    m_activeReturnType = prevActiveReturnType;
    m_activeCallerArenaReturnType = prevCallerReturnType;
    m_emittingScalarSimd = prevScalarSimd;
    m_inConditionalNoexcept = prevConditionalNoexcept;
    m_allowsCppUnwind = prevUnwind;
    m_skippedCtorAssignExprs = nullptr;
    m_activeCallableTemplateParams = prevCallableTemplateParams;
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
            const b8 requiresMemberInit = !m_symbols.isSelfDefaultedType(*field->type, m_activeOwnerClass);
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


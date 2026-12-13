// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/metascript/adhd/ast/ast_clone.h>
#include <core/metascript/adhd/ast/builtin_type_semantics.h>

#include "type_checker.h"
#include "type_utils.h"
#include "return_statement_checker.h"
#include "local_variable_checker.h"
#include "callable_argument_checker.h"

#include "borrow_lifetime_analyzer.h"
#include "gpu_partition_analyzer.h"
#include "lambda_capture_analyzer.h"
#include "last_use_move_analyzer.h"
#include "type_layout_analyzer.h"
#include "../shader_metadata.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_adhd_stmt{


namespace GpuForReductionKind{
    enum Enum : u8{
        None = 0u,
        Add,
        Mul,
        Min,
        Max,
        BitOr,
        BitAnd,
        BitXor,
        LogicalOr,
        LogicalAnd,
    };
};

struct GpuForCaptureInfo{
    explicit GpuForCaptureInfo(MetaArena& arena)noexcept
        : memberChain(arena)
    {}

    const ScopedVarInfo* outerVar = nullptr;
    const FieldDecl* ownerField = nullptr;
    MVector<MStringView> memberChain;
    MStringView rewrittenName;
    MStringView scalarBufName;
    b8 mutated = false;
    b8 hasRead = false;
    b8 unconditionalWholeWrite = false;
    b8 mutatedInHelper = false;
    u8 writeOnlyKind = GpuForWriteOnlyKind::None;
    b8 needsIndexedExtentCheck = false;
    GpuForReductionKind::Enum reductionKind = GpuForReductionKind::None;
    b8 hasAnyReductionOp = false;
    b8 readOutsideReduction = false;
    b8 hasNonReductionMutation = false;
    b8 isPureReduction = false;
    u8 vectorLanes = 0u;
    MStringView vectorLaneBase;
};

struct GpuForCapturedMethodInfo{
    explicit GpuForCapturedMethodInfo(MetaArena& arena)noexcept
        : referencedFields(arena)
        , calledMethods(arena)
        , extraFieldParams(arena)
    {}

    MethodDecl* method = nullptr;
    MStringView rewrittenName;
    MVector<const FieldDecl*> referencedFields;
    MVector<const MethodDecl*> calledMethods;
    MVector<ParamDecl> extraFieldParams;
    b8 usesWholeThis = false;
};

struct GpuForMethodUsageTrace{
    explicit GpuForMethodUsageTrace(MetaArena& arena)noexcept
        : referencedFields(arena)
        , calledMethods(arena)
    {}

    MVector<const FieldDecl*> referencedFields;
    MVector<const MethodDecl*> calledMethods;
    b8 usesWholeThis = false;
};

[[nodiscard]] b8 ExprReferencesAnyName(const Expr* const e, const Span<const MStringView> names)noexcept{
    if(!e)
        return false;
    if(e->kind == ExprKind::Identifier && ContainsStringView(names, e->text))
        return true;
    if(ExprReferencesAnyName(e->lhs, names) || ExprReferencesAnyName(e->rhs, names))
        return true;
    for(const Expr* a : e->arguments){
        if(ExprReferencesAnyName(a, names))
            return true;
    }
    return false;
}

[[nodiscard]] Expr* MakeTypedScalarLiteralExpr(MetaArena& arena, const MStringView text, const SourceSpan span, const b8 isFloat = false){
    Expr* lit = AllocateAstNode<Expr>(arena);
    lit->kind = isFloat ? ExprKind::FloatLiteral : ExprKind::IntegerLiteral;
    lit->text = text;
    lit->span = span;
    return lit;
}

[[nodiscard]] Expr* MakeTypedBitCastConstantExpr(MetaArena& arena, const MStringView elemBase, const MStringView bitsText, const SourceSpan span){
    TypeRef* target = AllocateAstNode<TypeRef>(arena);
    target->name = elemBase;
    target->span = span;

    Expr* bitsLit = AllocateAstNode<Expr>(arena);
    bitsLit->kind = ExprKind::IntegerLiteral;
    bitsLit->text = bitsText;
    bitsLit->span = span;

    Expr* bc = AllocateAstNode<Expr>(arena);
    bc->kind = ExprKind::BitCast;
    bc->targetType = target;
    bc->lhs = bitsLit;
    bc->span = span;
    return bc;
}

[[nodiscard]] Expr* MakeCastScalarExpr(MetaArena& arena, const MStringView targetBase, Expr* const inner, const SourceSpan span){
    TypeRef* target = AllocateAstNode<TypeRef>(arena);
    target->name = targetBase;
    target->span = span;

    Expr* c = AllocateAstNode<Expr>(arena);
    c->kind = ExprKind::Cast;
    c->targetType = target;
    c->lhs = inner;
    c->span = span;
    return c;
}

[[nodiscard]] Expr* MakeZeroScalarExpr(MetaArena& arena, const MStringView elemBase, const SourceSpan span){
    if(elemBase == "b8"){
        Expr* lit = AllocateAstNode<Expr>(arena);
        lit->kind = ExprKind::BoolLiteral;
        lit->text = "false";
        lit->span = span;
        return lit;
    }
    if(elemBase == "f16")
        return MakeCastScalarExpr(arena, "f16", MakeTypedScalarLiteralExpr(arena, "0.0f", span, true), span);
    if(elemBase == "f64")
        return MakeTypedScalarLiteralExpr(arena, "0.0", span, true);
    if(elemBase == "f32")
        return MakeTypedScalarLiteralExpr(arena, "0.0f", span, true);
    if(elemBase == "u64")
        return MakeTypedScalarLiteralExpr(arena, "0ull", span);
    if(elemBase == "i64")
        return MakeTypedScalarLiteralExpr(arena, "0ll", span);
    if(elemBase == "i32")
        return MakeTypedScalarLiteralExpr(arena, "0", span);
    return MakeTypedScalarLiteralExpr(arena, "0u", span);
}

[[nodiscard]] Expr* MakeOneScalarExpr(MetaArena& arena, const MStringView elemBase, const SourceSpan span){
    if(elemBase == "f16")
        return MakeCastScalarExpr(arena, "f16", MakeTypedScalarLiteralExpr(arena, "1.0f", span, true), span);
    if(elemBase == "f64")
        return MakeTypedScalarLiteralExpr(arena, "1.0", span, true);
    if(elemBase == "f32")
        return MakeTypedScalarLiteralExpr(arena, "1.0f", span, true);
    if(elemBase == "u64")
        return MakeTypedScalarLiteralExpr(arena, "1ull", span);
    if(elemBase == "i64")
        return MakeTypedScalarLiteralExpr(arena, "1ll", span);
    if(elemBase == "i32")
        return MakeTypedScalarLiteralExpr(arena, "1", span);
    return MakeTypedScalarLiteralExpr(arena, "1u", span);
}

[[nodiscard]] Expr* MakeReductionIdentityExpr(MetaArena& arena, const MStringView elemBase, const GpuForReductionKind::Enum kind, const SourceSpan span){
    if(kind == GpuForReductionKind::LogicalOr){
        Expr* lit = AllocateAstNode<Expr>(arena);
        lit->kind = ExprKind::BoolLiteral;
        lit->text = "false";
        lit->span = span;
        return lit;
    }
    if(kind == GpuForReductionKind::LogicalAnd){
        Expr* lit = AllocateAstNode<Expr>(arena);
        lit->kind = ExprKind::BoolLiteral;
        lit->text = "true";
        lit->span = span;
        return lit;
    }
    if(kind == GpuForReductionKind::Mul)
        return MakeOneScalarExpr(arena, elemBase, span);
    if(kind == GpuForReductionKind::Add || kind == GpuForReductionKind::BitOr || kind == GpuForReductionKind::BitXor)
        return MakeZeroScalarExpr(arena, elemBase, span);
    if(kind == GpuForReductionKind::BitAnd){
        if(elemBase == "u64")
            return MakeTypedScalarLiteralExpr(arena, "0xffffffffffffffffull", span);
        if(elemBase == "i64")
            return MakeTypedBitCastConstantExpr(arena, elemBase, "0xffffffffffffffffull", span);
        if(elemBase == "i32")
            return MakeTypedBitCastConstantExpr(arena, elemBase, "0xffffffffu", span);
        return MakeTypedScalarLiteralExpr(arena, "0xffffffffu", span);
    }
    if(kind == GpuForReductionKind::Min){
        if(elemBase == "f16")
            return MakeCastScalarExpr(arena, "f16", MakeTypedScalarLiteralExpr(arena, "65504.0f", span, true), span);
        if(elemBase == "f64")
            return MakeTypedBitCastConstantExpr(arena, elemBase, "0x7ff0000000000000ull", span);
        if(elemBase == "f32")
            return MakeTypedBitCastConstantExpr(arena, elemBase, "0x7f800000u", span);
        if(elemBase == "u64")
            return MakeTypedScalarLiteralExpr(arena, "0xffffffffffffffffull", span);
        if(elemBase == "i64")
            return MakeTypedScalarLiteralExpr(arena, "9223372036854775807ll", span);
        if(elemBase == "i32")
            return MakeTypedScalarLiteralExpr(arena, "2147483647", span);
        return MakeTypedScalarLiteralExpr(arena, "0xffffffffu", span);
    }
    if(elemBase == "f16")
        return MakeCastScalarExpr(arena, "f16", MakeTypedScalarLiteralExpr(arena, "-65504.0f", span, true), span);
    if(elemBase == "f64")
        return MakeTypedBitCastConstantExpr(arena, elemBase, "0xfff0000000000000ull", span);
    if(elemBase == "f32")
        return MakeTypedBitCastConstantExpr(arena, elemBase, "0xff800000u", span);
    if(elemBase == "u64")
        return MakeTypedScalarLiteralExpr(arena, "0ull", span);
    if(elemBase == "i64")
        return MakeTypedBitCastConstantExpr(arena, elemBase, "0x8000000000000000ull", span);
    if(elemBase == "i32")
        return MakeTypedBitCastConstantExpr(arena, elemBase, "0x80000000u", span);
    return MakeTypedScalarLiteralExpr(arena, "0u", span);
}

[[nodiscard]] b8 TryResolveVectorReductionInfo(const MStringView baseName, u8& outLanes, MStringView& outLaneBase)noexcept{
    outLanes = 0u;
    outLaneBase = {};
    if(const BuiltinUnalignedVectorInfo* unalignedInfo = FindBuiltinUnalignedVectorType(baseName)){
        if(!unalignedInfo->isHalfFloat && unalignedInfo->laneScalarType != "b8" && unalignedInfo->lanes >= 2u && unalignedInfo->lanes <= 4u){
            outLanes = unalignedInfo->lanes;
            outLaneBase = unalignedInfo->laneScalarType;
            return true;
        }
        return false;
    }
    if(const BuiltinSimdVectorInfo* simdInfo = FindBuiltinSimdVectorType(baseName)){
        if(!simdInfo->isMixed && !simdInfo->isShaderOnly && simdInfo->lanes == 4u){
            outLanes = 4u;
            outLaneBase = simdInfo->xyzScalarType;
            return true;
        }
    }
    return false;
}

[[nodiscard]] Expr* MakeVectorReductionIdentityExpr(
    MetaArena& arena,
    const MStringView vecBase,
    const MStringView laneBase,
    const u8 lanes,
    const GpuForReductionKind::Enum kind,
    const SourceSpan span
){
    Expr* callee = AllocateAstNode<Expr>(arena);
    callee->kind = ExprKind::Identifier;
    callee->text = vecBase;
    callee->span = span;

    Expr* call = AllocateAstNode<Expr>(arena);
    call->kind = ExprKind::Call;
    call->lhs = callee;
    call->span = span;
    for(u8 i = 0u; i < lanes; ++i)
        call->arguments.push_back(MakeReductionIdentityExpr(arena, laneBase, kind, span));
    return call;
}

[[nodiscard]] b8 IsAtomicScalarReductionSupported(const MStringView elemBase, const GpuForReductionKind::Enum kind)noexcept{
    if(kind == GpuForReductionKind::None)
        return false;
    if(elemBase == "b8")
        return kind == GpuForReductionKind::LogicalOr || kind == GpuForReductionKind::LogicalAnd;
    if(elemBase == "u32" || elemBase == "i32" || elemBase == "u64" || elemBase == "i64")
        return kind != GpuForReductionKind::LogicalOr && kind != GpuForReductionKind::LogicalAnd;
    if(elemBase == "f32" || elemBase == "f64" || elemBase == "f16")
        return kind == GpuForReductionKind::Add || kind == GpuForReductionKind::Mul || kind == GpuForReductionKind::Min || kind == GpuForReductionKind::Max;
    return false;
}

[[nodiscard]] b8 IsAtomicReductionSupported(const MStringView elemBase, const GpuForReductionKind::Enum kind)noexcept{
    if(IsAtomicScalarReductionSupported(elemBase, kind))
        return true;
    u8 lanes = 0u;
    MStringView laneBase;
    if(TryResolveVectorReductionInfo(elemBase, lanes, laneBase))
        return IsAtomicScalarReductionSupported(laneBase, kind);
    return false;
}

[[nodiscard]] b8 SupportsWaveReduction(const MStringView elemBase, const GpuForReductionKind::Enum kind)noexcept{
    if(elemBase == "b8")
        return kind == GpuForReductionKind::LogicalOr || kind == GpuForReductionKind::LogicalAnd;
    return
        (kind == GpuForReductionKind::Add
        || kind == GpuForReductionKind::Mul
        || kind == GpuForReductionKind::Min
        || kind == GpuForReductionKind::Max
        || kind == GpuForReductionKind::BitOr
        || kind == GpuForReductionKind::BitAnd
        || kind == GpuForReductionKind::BitXor)
        && (elemBase == "u32" || elemBase == "i32" || elemBase == "f32")
    ;
}

[[nodiscard]] MStringView ReductionWaveBuiltinName(const GpuForReductionKind::Enum kind)noexcept{
    switch(kind){
    case GpuForReductionKind::Add:    return "WaveActiveSum";
    case GpuForReductionKind::Mul:    return "WaveActiveProduct";
    case GpuForReductionKind::Min:    return "WaveActiveMin";
    case GpuForReductionKind::Max:    return "WaveActiveMax";
    case GpuForReductionKind::BitOr:  return "WaveActiveBitOr";
    case GpuForReductionKind::BitAnd: return "WaveActiveBitAnd";
    case GpuForReductionKind::BitXor: return "WaveActiveBitXor";
    default:                          return {};
    }
}

[[nodiscard]] MStringView ReductionAtomicMethodName(const GpuForReductionKind::Enum kind)noexcept{
    switch(kind){
    case GpuForReductionKind::Add:        return "atomicAdd";
    case GpuForReductionKind::Mul:        return "atomicMul";
    case GpuForReductionKind::Min:        return "atomicMin";
    case GpuForReductionKind::Max:        return "atomicMax";
    case GpuForReductionKind::BitOr:      return "atomicOr";
    case GpuForReductionKind::LogicalOr:  return "atomicOr";
    case GpuForReductionKind::BitAnd:     return "atomicAnd";
    case GpuForReductionKind::LogicalAnd: return "atomicAnd";
    case GpuForReductionKind::BitXor:     return "atomicXor";
    default:                              return {};
    }
}

[[nodiscard]] GpuForReductionKind::Enum CompoundOpReductionKind(const TokenType::Enum op)noexcept{
    switch(op){
    case TokenType::PlusEqual:
    case TokenType::MinusEqual:     return GpuForReductionKind::Add;
    case TokenType::StarEqual:      return GpuForReductionKind::Mul;
    case TokenType::PipeEqual:      return GpuForReductionKind::BitOr;
    case TokenType::AmpersandEqual: return GpuForReductionKind::BitAnd;
    case TokenType::CaretEqual:     return GpuForReductionKind::BitXor;
    default:                        return GpuForReductionKind::None;
    }
}

[[nodiscard]] GpuForReductionKind::Enum BinaryOpReductionKind(const TokenType::Enum op)noexcept{
    switch(op){
    case TokenType::Plus:               return GpuForReductionKind::Add;
    case TokenType::Star:               return GpuForReductionKind::Mul;
    case TokenType::Pipe:               return GpuForReductionKind::BitOr;
    case TokenType::Ampersand:          return GpuForReductionKind::BitAnd;
    case TokenType::Caret:              return GpuForReductionKind::BitXor;
    case TokenType::PipePipe:           return GpuForReductionKind::LogicalOr;
    case TokenType::AmpersandAmpersand: return GpuForReductionKind::LogicalAnd;
    default:                            return GpuForReductionKind::None;
    }
}

template<typename ExprT>
[[nodiscard]] b8 TryDecomposeAssignReduction(
    ExprT& expr,
    ExprT*& outTargetExpr,
    GpuForReductionKind::Enum& outKind,
    ExprT*& outOtherOperand,
    b8& outSubtractRhs
)noexcept{
    outTargetExpr = nullptr;
    outKind = GpuForReductionKind::None;
    outOtherOperand = nullptr;
    outSubtractRhs = false;
    if(expr.kind == ExprKind::Unary && (expr.op == TokenType::PlusPlus || expr.op == TokenType::MinusMinus) && expr.lhs){
        outTargetExpr = expr.lhs;
        outKind = GpuForReductionKind::Add;
        return true;
    }
    if(expr.kind != ExprKind::Binary || !expr.lhs || !expr.rhs)
        return false;
    const GpuForReductionKind::Enum ck = CompoundOpReductionKind(expr.op);
    if(ck != GpuForReductionKind::None){
        outTargetExpr = expr.lhs;
        outKind = ck;
        outOtherOperand = expr.rhs;
        outSubtractRhs = (expr.op == TokenType::MinusEqual);
        return true;
    }
    if(expr.op != TokenType::Equal)
        return false;
    if(expr.rhs->kind == ExprKind::Call
        && expr.rhs->lhs
        && expr.rhs->lhs->kind == ExprKind::Identifier
        && expr.rhs->callTemplateArgs.empty()
        && expr.rhs->arguments.size() == 2u
        && expr.rhs->arguments[0]
        && expr.rhs->arguments[1])
    {
        GpuForReductionKind::Enum mmKind = GpuForReductionKind::None;
        if(expr.rhs->lhs->text == "Min")
            mmKind = GpuForReductionKind::Min;
        else if(expr.rhs->lhs->text == "Max")
            mmKind = GpuForReductionKind::Max;
        if(mmKind != GpuForReductionKind::None){
            if(ExprsStructurallyEqual(expr.lhs, expr.rhs->arguments[0])){
                outTargetExpr = expr.lhs;
                outKind = mmKind;
                outOtherOperand = expr.rhs->arguments[1];
                return true;
            }
            if(ExprsStructurallyEqual(expr.lhs, expr.rhs->arguments[1])){
                outTargetExpr = expr.lhs;
                outKind = mmKind;
                outOtherOperand = expr.rhs->arguments[0];
                return true;
            }
        }
    }
    if(expr.rhs->kind == ExprKind::Binary && expr.rhs->lhs && expr.rhs->rhs){
        if(expr.rhs->op == TokenType::Minus){
            if(ExprsStructurallyEqual(expr.lhs, expr.rhs->lhs)){
                outTargetExpr = expr.lhs;
                outKind = GpuForReductionKind::Add;
                outOtherOperand = expr.rhs->rhs;
                outSubtractRhs = true;
                return true;
            }
            return false;
        }
        const GpuForReductionKind::Enum bk = BinaryOpReductionKind(expr.rhs->op);
        if(bk != GpuForReductionKind::None){
            if(ExprsStructurallyEqual(expr.lhs, expr.rhs->lhs)){
                outTargetExpr = expr.lhs;
                outKind = bk;
                outOtherOperand = expr.rhs->rhs;
                return true;
            }
            if(ExprsStructurallyEqual(expr.lhs, expr.rhs->rhs)){
                outTargetExpr = expr.lhs;
                outKind = bk;
                outOtherOperand = expr.rhs->lhs;
                return true;
            }
        }
    }
    return false;
}

class GpuForCaptureCollector final{
public:
    GpuForCaptureCollector(
        MetaArena& arena,
        const TypeChecker& checker,
        const SymbolTable& symbols,
        const ClassDecl* ownerClass,
        const MethodDecl& outerMethod,
        const b8 isConstThis,
        const Span<const ScopedVarInfo> outerScope,
        const Span<const MStringView> indexNames,
        MVector<GpuForCaptureInfo>& outCaptures,
        MVector<GpuForCapturedMethodInfo>& outCapturedMethods
    )noexcept
        : m_arena(arena)
        , m_checker(checker)
        , m_symbols(symbols)
        , m_ownerClass(ownerClass)
        , m_outerMethod(outerMethod)
        , m_isConstThis(isConstThis)
        , m_outerScope(outerScope)
        , m_axisNames(indexNames)
        , m_captures(outCaptures)
        , m_capturedMethods(outCapturedMethods)
        , m_visitingMethods(arena)
        , m_activeMethodTraces(arena)
        , m_localNames(arena)
    {
        for(const MStringView indexName : indexNames){
            if(!indexName.empty() && !ContainsStringView(m_localNames, indexName))
                m_localNames.push_back(indexName);
        }
    }

    b8 sawThisCapture = false;
    SourceSpan firstThisSpan{};
    b8 capturesWholeThis = false;
    b8 wholeThisMutated = false;
    SourceSpan firstWholeThisSpan{};
    b8 sawNonConstMethodCall = false;
    SourceSpan nonConstMethodSpan{};
    b8 sawUnsupportedTemplateCall = false;
    SourceSpan unsupportedTemplateCallSpan{};

    void addIgnoredLocalName(const MStringView localName){
        if(!localName.empty() && !ContainsStringView(m_localNames, localName))
            m_localNames.push_back(localName);
    }

    void finalizeWriteOnly()noexcept{
        for(GpuForCaptureInfo& cap : m_captures){
            cap.writeOnlyKind = (cap.mutated && !cap.hasRead && cap.unconditionalWholeWrite)
                ? static_cast<u8>(GpuForWriteOnlyKind::FullStatic)
                : static_cast<u8>(GpuForWriteOnlyKind::None);
        }
    }

    void scanStmtList(const Span<Stmt* const> stmts){
        const usize savedLocals = m_localNames.size();
        for(const Stmt* s : stmts){
            if(s)
                scanStmt(*s);
        }
        while(m_localNames.size() > savedLocals)
            m_localNames.pop_back();
    }

    void scanStmt(const Stmt& stmt){
        switch(stmt.kind){
        case StmtKind::GpuFor:
            return;
        case StmtKind::VarDecl:
            if(stmt.expr)
                scanExpr(*stmt.expr, false);
            for(const Expr* a : stmt.arguments){
                if(a)
                    scanExpr(*a, false);
            }
            if(!stmt.name.empty() && !ContainsStringView(m_localNames, stmt.name))
                m_localNames.push_back(stmt.name);
            return;
        case StmtKind::Block:
        case StmtKind::ParallelBlock:
            scanStmtList(stmt.statements);
            return;
        case StmtKind::ExprStmt:
            if(stmt.expr)
                scanExprStmt(*stmt.expr);
            return;
        case StmtKind::Continue:
            if(!m_inCapturedMethod && m_innerLoopDepth == 0u)
                m_sawEarlyExit = true;
            return;
        case StmtKind::ParallelCall:
        case StmtKind::Return:
            if(stmt.kind == StmtKind::Return && !m_inCapturedMethod)
                m_sawEarlyExit = true;
            if(stmt.expr)
                scanExpr(*stmt.expr, false);
            return;
        case StmtKind::If:{
            if(stmt.condition)
                scanExpr(*stmt.condition, false);
            const b8 prevBranch = m_inConditionalOrLoopBranch;
            m_inConditionalOrLoopBranch = true;
            scanStmtList(stmt.statements);
            scanStmtList(stmt.elseStatements);
            m_inConditionalOrLoopBranch = prevBranch;
            return;
        }
        case StmtKind::Switch:{
            if(stmt.expr)
                scanExpr(*stmt.expr, false);
            const b8 prevBranch = m_inConditionalOrLoopBranch;
            m_inConditionalOrLoopBranch = true;
            for(const SwitchCase& sc : stmt.switchCases){
                if(sc.matchExpr)
                    scanExpr(*sc.matchExpr, false);
                scanStmtList(sc.statements);
            }
            m_inConditionalOrLoopBranch = prevBranch;
            return;
        }
        case StmtKind::ForRange:
        case StmtKind::ParallelForRange:{
            const usize savedLocals = m_localNames.size();
            if(stmt.expr)
                scanExpr(*stmt.expr, false);
            if(!stmt.name.empty() && !ContainsStringView(m_localNames, stmt.name))
                m_localNames.push_back(stmt.name);
            const b8 prevBranch = m_inConditionalOrLoopBranch;
            m_inConditionalOrLoopBranch = true;
            ++m_innerLoopDepth;
            scanStmtList(stmt.statements);
            --m_innerLoopDepth;
            m_inConditionalOrLoopBranch = prevBranch;
            while(m_localNames.size() > savedLocals)
                m_localNames.pop_back();
            return;
        }
        case StmtKind::ForIndex:
        case StmtKind::ParallelForIndex:{
            const usize savedLocals = m_localNames.size();
            if(stmt.initStmt)
                scanStmt(*stmt.initStmt);
            if(stmt.condition)
                scanExpr(*stmt.condition, false);
            if(stmt.stepExpr)
                scanExpr(*stmt.stepExpr, false);
            const b8 prevBranch = m_inConditionalOrLoopBranch;
            m_inConditionalOrLoopBranch = true;
            ++m_innerLoopDepth;
            scanStmtList(stmt.statements);
            --m_innerLoopDepth;
            m_inConditionalOrLoopBranch = prevBranch;
            while(m_localNames.size() > savedLocals)
                m_localNames.pop_back();
            return;
        }
        case StmtKind::While:
        case StmtKind::DoWhile:{
            if(stmt.condition)
                scanExpr(*stmt.condition, false);
            const b8 prevBranch = m_inConditionalOrLoopBranch;
            m_inConditionalOrLoopBranch = true;
            ++m_innerLoopDepth;
            scanStmtList(stmt.statements);
            --m_innerLoopDepth;
            m_inConditionalOrLoopBranch = prevBranch;
            return;
        }
        case StmtKind::Diagnostic:
            for(const Expr* a : stmt.arguments){
                if(a)
                    scanExpr(*a, false);
            }
            return;
        default:
            return;
        }
    }

    void scanExprStmt(const Expr& expr){
        const Expr* redTarget = nullptr;
        GpuForReductionKind::Enum redKind = GpuForReductionKind::None;
        const Expr* redOther = nullptr;
        b8 redSubtractRhs = false;
        if(TryDecomposeAssignReduction(expr, redTarget, redKind, redOther, redSubtractRhs)
            && redTarget
            && isReductionCapturableTarget(*redTarget))
        {
            if(!m_inCapturedMethod || redTarget->kind == ExprKind::ThisMember || unwrapMemberRootIsThis(*redTarget)){
                if(recordTargetReduction(*redTarget, redKind)){
                    if(redOther)
                        scanExpr(*redOther, false);
                    return;
                }
            }
        }

        if(!m_inCapturedMethod && !m_inConditionalOrLoopBranch && !m_sawEarlyExit){
            if(expr.kind == ExprKind::Binary
                && expr.op == TokenType::Equal
                && expr.lhs
                && expr.rhs
                && expr.lhs->kind == ExprKind::Index
                && expr.lhs->lhs
                && expr.lhs->rhs
                && isWholeCapturableTarget(*expr.lhs->lhs)
                && m_axisNames.size() == 1u
                && expr.lhs->rhs->kind == ExprKind::Identifier
                && expr.lhs->rhs->text == m_axisNames[0])
            {
                scanExpr(*expr.rhs, false);
                recordWholeTargetUnconditionalWrite(*expr.lhs->lhs);
                return;
            }
            if(expr.kind == ExprKind::Call
                && expr.lhs
                && expr.lhs->kind == ExprKind::MemberAccess
                && expr.lhs->text == "store"
                && expr.lhs->lhs
                && isWholeCapturableTarget(*expr.lhs->lhs)
                && expr.arguments.size() == 2u
                && expr.arguments[0]
                && expr.arguments[1]
                && isTopLevelAxisCoordExpr(*expr.arguments[0]))
            {
                scanExpr(*expr.arguments[1], false);
                recordWholeTargetUnconditionalWrite(*expr.lhs->lhs);
                return;
            }
        }

        scanExpr(expr, false);
    }

    void scanExpr(const Expr& expr, const b8 isMutatedUse){
        switch(expr.kind){
        case ExprKind::ThisMember:{
            if(expr.text.empty()){
                recordWholeThisCapture(expr.span, isMutatedUse);
                return;
            }
            const FieldDecl* field = m_ownerClass ? SymbolTable::FindClassField(*m_ownerClass, expr.text) : nullptr;
            if(field){
                if(!field->isStatic)
                    recordFieldCapture(field, isMutatedUse, false);
                return;
            }
            if(!sawThisCapture){
                sawThisCapture = true;
                firstThisSpan = expr.span;
            }
            return;
        }
        case ExprKind::Identifier:
            if(KeywordSemantics::IsThisKeyword(expr.text)){
                recordWholeThisCapture(expr.span, isMutatedUse);
                return;
            }
            recordCapture(expr.text, isMutatedUse, false);
            return;
        case ExprKind::ScopeAccess:
            if(!expr.scopeChain.empty() && KeywordSemantics::IsThisKeyword(expr.scopeChain[0]))
                return;
            return;
        case ExprKind::MemberAccess:{
            if(const GpuForCaptureInfo* existingChain = findExistingMemberChainCapture(expr)){
                if(!existingChain->memberChain.empty()){
                    if(existingChain->outerVar){
                        recordChainCapture(existingChain->outerVar, nullptr, existingChain->memberChain, existingChain->rewrittenName, isMutatedUse, false, GpuForReductionKind::None, false);
                    }
                    else if(existingChain->ownerField){
                        recordChainCapture(nullptr, existingChain->ownerField, existingChain->memberChain, existingChain->rewrittenName, isMutatedUse, false, GpuForReductionKind::None, false);
                    }
                    return;
                }
            }
            if(expr.lhs)
                scanExpr(*expr.lhs, isMutatedUse);
            return;
        }
        case ExprKind::Index:
            if(expr.lhs)
                scanExpr(*expr.lhs, isMutatedUse);
            if(expr.rhs)
                scanExpr(*expr.rhs, false);
            return;
        case ExprKind::Unary:{
            const b8 incDec = (expr.op == TokenType::PlusPlus || expr.op == TokenType::MinusMinus);
            if(expr.lhs)
                scanExpr(*expr.lhs, isMutatedUse || incDec);
            return;
        }
        case ExprKind::Binary:
            if(OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op)){
                if(expr.lhs)
                    scanExpr(*expr.lhs, true);
                if(expr.rhs)
                    scanExpr(*expr.rhs, false);
            }
            else{
                if(expr.lhs)
                    scanExpr(*expr.lhs, false);
                if(expr.rhs)
                    scanExpr(*expr.rhs, false);
            }
            return;
        case ExprKind::Cast:
        case ExprKind::BitCast:
            if(expr.lhs)
                scanExpr(*expr.lhs, false);
            return;
        case ExprKind::Call:{
            const MethodDecl* freeCallee = nullptr;
            const MethodDecl* classCallee = nullptr;
            if(expr.lhs){
                if(expr.lhs->kind == ExprKind::Identifier){
                    const usize argCount = expr.arguments.size();
                    freeCallee = (expr.resolvedCallee && !expr.resolvedCallee->declaringClass)
                        ? expr.resolvedCallee
                        : m_symbols.findFreeFunction(expr.lhs->text, &argCount);
                    if(!freeCallee && FindOuterVar(expr.lhs->text))
                        scanExpr(*expr.lhs, false);
                }
                else if(expr.lhs->kind == ExprKind::ThisMember && !expr.lhs->text.empty() && m_ownerClass){
                    if(const FieldDecl* field = SymbolTable::FindClassField(*m_ownerClass, expr.lhs->text); field && !field->isStatic){
                        scanExpr(*expr.lhs, false);
                    }
                    else if(field && field->isStatic){
                    }
                    else{
                        const usize argCount = expr.arguments.size();
                        MVector<MStringView> argTypeNames(m_arena);
                        MVector<u8> argIsMut(m_arena);
                        const MethodDecl& activeMethod = m_visitingMethods.empty() ? m_outerMethod : *m_visitingMethods.back();
                        MVector<ScopedVarInfo> methodScope(m_arena);
                        Span<const ScopedVarInfo> callHintScope = m_outerScope;
                        if(!m_visitingMethods.empty()){
                            methodScope.reserve(activeMethod.params.size());
                            for(const ParamDecl& p : activeMethod.params){
                                ScopedVarInfo pv;
                                pv.name = p.name;
                                pv.type = p.type;
                                if(p.type){
                                    const TypeRef* unw = m_symbols.unwrapTypeAlias(p.type);
                                    pv.inferredTypeName = m_symbols.resolveBaseTypeName(unw ? unw->name : p.type->name);
                                }
                                pv.mode = p.mode;
                                pv.isConst = (p.mode == ParamPassingMode::In);
                                pv.isParam = true;
                                methodScope.push_back(pv);
                            }
                            callHintScope = Span<const ScopedVarInfo>(methodScope.data(), methodScope.size());
                        }
                        m_checker.buildCallArgHints(
                            m_ownerClass,
                            &activeMethod,
                            Span<const Expr* const>(expr.arguments.data(), expr.arguments.size()),
                            callHintScope,
                            argTypeNames,
                            argIsMut
                        );
                        MethodDecl* candidate = m_symbols.findClassMethod(
                            *m_ownerClass,
                            expr.lhs->text,
                            &argCount,
                            m_isConstThis,
                            false,
                            Span<const MStringView>(argTypeNames.data(), argTypeNames.size()),
                            Span<const u8>(argIsMut.data(), argIsMut.size())
                        );
                        if(candidate && candidate->isStatic && candidate->hasBody && !candidate->isExtern){
                            classCallee = candidate;
                        }
                        else if(candidate && candidate->hasBody && !candidate->isStatic && !candidate->isOpenVirtualContract && !candidate->isExtern && !candidate->isConstructor && !candidate->isDestructor){
                            if(!expr.callTemplateArgs.empty() && candidate->templateParams.empty()){
                                if(!sawUnsupportedTemplateCall){
                                    sawUnsupportedTemplateCall = true;
                                    unsupportedTemplateCallSpan = expr.span;
                                }
                            }
                            else{
                                classCallee = candidate;
                                if(m_isConstThis && !candidate->isConst && !sawNonConstMethodCall){
                                    sawNonConstMethodCall = true;
                                    nonConstMethodSpan = expr.span;
                                }
                                if(!m_activeMethodTraces.empty()){
                                    MVector<const MethodDecl*>& called = m_activeMethodTraces.back().calledMethods;
                                    b8 alreadyCalled = false;
                                    for(const MethodDecl* existing : called){
                                        if(existing == candidate){
                                            alreadyCalled = true;
                                            break;
                                        }
                                    }
                                    if(!alreadyCalled)
                                        called.push_back(candidate);
                                }
                                recordCapturedMethod(candidate);
                            }
                        }
                        else{
                            scanExpr(*expr.lhs, false);
                        }
                    }
                }
                else{
                    b8 isMutMemberCall = expr.lhs->kind == ExprKind::MemberAccess
                        && BuiltinTypeSemantics::IsGpuMutatingMethodName(expr.lhs->text);
                    if(!isMutMemberCall && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
                        if(expr.resolvedCallee){
                            if(!expr.resolvedCallee->isConst)
                                isMutMemberCall = true;
                        }
                        else{
                            auto resolveClassFromExpr = [&](const auto& selfCls, const Expr& target) -> const ClassDecl*{
                                const TypeRef* foundType = nullptr;
                                if(target.kind == ExprKind::Identifier){
                                    if(!ContainsStringView(m_localNames, target.text)){
                                        if(const ScopedVarInfo* ov = FindOuterVar(target.text))
                                            foundType = ov->type;
                                    }
                                }
                                else if(target.kind == ExprKind::ThisMember && m_ownerClass){
                                    if(target.text.empty())
                                        return m_ownerClass;
                                    if(const FieldDecl* f = SymbolTable::FindClassField(*m_ownerClass, target.text); f && !f->isStatic)
                                        foundType = f->type;
                                }
                                else if(target.kind == ExprKind::MemberAccess && target.lhs){
                                    if(const ClassDecl* parentCls = selfCls(selfCls, *target.lhs)){
                                        if(const FieldDecl* f = SymbolTable::FindClassField(*parentCls, target.text); f && !f->isStatic)
                                            foundType = f->type;
                                    }
                                }
                                if(!foundType)
                                    return nullptr;
                                const TypeRef* unw = m_symbols.unwrapTypeAlias(foundType);
                                const MStringView baseName = m_symbols.resolveBaseTypeName(unw ? unw->name : foundType->name);
                                return m_symbols.findClass(baseName);
                            };
                            if(const ClassDecl* recvCls = resolveClassFromExpr(resolveClassFromExpr, *expr.lhs->lhs)){
                                for(const MethodDecl* cm : recvCls->methods){
                                    if(cm && !cm->isConstructor && !cm->isDestructor && !cm->isOperator
                                        && !cm->isStatic && cm->name == expr.lhs->text
                                        && cm->acceptsArgCount(expr.arguments.size()) && !cm->isConst){
                                        isMutMemberCall = true;
                                        break;
                                    }
                                }
                            }
                        }
                    }
                    if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs)
                        scanExpr(*expr.lhs->lhs, isMutMemberCall);
                    else
                        scanExpr(*expr.lhs, isMutMemberCall);
                }
            }
            const MethodDecl* paramCallee = freeCallee ? freeCallee : classCallee;
            for(usize ai = 0u; ai < expr.arguments.size(); ++ai){
                const Expr* arg = expr.arguments[ai];
                if(!arg)
                    continue;
                b8 argMut = arg->isMutArg;
                if(paramCallee && ai < paramCallee->params.size()){
                    const ParamPassingMode::Enum pm = paramCallee->params[ai].mode;
                    if(pm == ParamPassingMode::Mut || pm == ParamPassingMode::Out)
                        argMut = true;
                }
                scanExpr(*arg, argMut);
            }
            return;
        }
        case ExprKind::Lambda:{
            const usize savedLocals = m_localNames.size();
            const b8 prevBranch = m_inConditionalOrLoopBranch;
            m_inConditionalOrLoopBranch = true;
            for(const ParamDecl& p : expr.lambdaParams){
                if(!p.name.empty() && !ContainsStringView(m_localNames, p.name))
                    m_localNames.push_back(p.name);
            }
            scanStmtList(expr.lambdaBody);
            m_inConditionalOrLoopBranch = prevBranch;
            while(m_localNames.size() > savedLocals)
                m_localNames.pop_back();
            return;
        }
        default:
            return;
        }
    }

private:
    [[nodiscard]] const ScopedVarInfo* FindOuterVar(const MStringView name)const noexcept{
        for(usize i = m_outerScope.size(); i > 0u; --i){
            if(m_outerScope[i - 1u].name == name)
                return &m_outerScope[i - 1u];
        }
        return nullptr;
    }

    [[nodiscard]] b8 isWholeCapturableTarget(const Expr& e)const noexcept{
        if(e.kind == ExprKind::Identifier)
            return !e.text.empty() && !KeywordSemantics::IsThisKeyword(e.text) && !ContainsStringView(m_localNames, e.text) && FindOuterVar(e.text) != nullptr;
        if(e.kind == ExprKind::ThisMember && !e.text.empty() && m_ownerClass){
            const FieldDecl* field = SymbolTable::FindClassField(*m_ownerClass, e.text);
            return field != nullptr && !field->isStatic;
        }
        return false;
    }

    [[nodiscard]] b8 unwrapMemberRootIsThis(const Expr& e)const noexcept{
        const Expr* cur = &e;
        while(cur && cur->kind == ExprKind::MemberAccess)
            cur = cur->lhs;
        return cur && cur->kind == ExprKind::ThisMember && !cur->text.empty();
    }

    [[nodiscard]] b8 tryExtractMemberChainTarget(
        const Expr& e,
        const ScopedVarInfo*& outOuter,
        const FieldDecl*& outOwnerField,
        MVector<MStringView>& outChain
    )const noexcept{
        outOuter = nullptr;
        outOwnerField = nullptr;
        outChain.clear();
        if(isWholeCapturableTarget(e)){
            if(e.kind == ExprKind::Identifier)
                outOuter = FindOuterVar(e.text);
            else
                outOwnerField = SymbolTable::FindClassField(*m_ownerClass, e.text);
            return outOuter != nullptr || outOwnerField != nullptr;
        }
        if(e.kind != ExprKind::MemberAccess)
            return false;
        MVector<MStringView> revChain(m_arena);
        const Expr* cur = &e;
        while(cur && cur->kind == ExprKind::MemberAccess){
            if(cur->text.empty())
                return false;
            revChain.push_back(cur->text);
            cur = cur->lhs;
        }
        if(!cur || !isWholeCapturableTarget(*cur))
            return false;
        const TypeRef* rootType = nullptr;
        if(cur->kind == ExprKind::Identifier){
            outOuter = FindOuterVar(cur->text);
            if(!outOuter)
                return false;
            rootType = outOuter->type;
        }
        else{
            outOwnerField = m_ownerClass ? SymbolTable::FindClassField(*m_ownerClass, cur->text) : nullptr;
            if(!outOwnerField || outOwnerField->isStatic)
                return false;
            rootType = outOwnerField->type;
        }
        outChain.reserve(revChain.size());
        for(usize i = revChain.size(); i > 0u; --i)
            outChain.push_back(revChain[i - 1u]);

        const TypeRef* stepType = rootType;
        for(const MStringView memName : outChain){
            if(!stepType)
                return false;
            const TypeRef* unw = m_symbols.unwrapTypeAlias(stepType);
            const MStringView baseName = m_symbols.resolveBaseTypeName(unw ? unw->name : stepType->name);
            const ClassDecl* cls = m_symbols.findClass(baseName);
            if(!cls || cls->isExtern || cls->isGpuPipeline)
                return false;
            const FieldDecl* f = SymbolTable::FindClassField(*cls, memName);
            if(!f || f->isStatic || !f->type)
                return false;
            stepType = cls->templateParams.empty()
                ? f->type
                : m_symbols.substituteTypeParams(f->type, cls->templateParams, unw);
        }
        if(!stepType)
            return false;
        const TypeRef* leafUnw = m_symbols.unwrapTypeAlias(stepType);
        const MStringView leafBase = m_symbols.resolveBaseTypeName(leafUnw ? leafUnw->name : stepType->name);
        u8 unusedLanes = 0u;
        MStringView unusedLaneBase;
        return BuiltinTypeSemantics::IsScalarType(leafBase) || TryResolveVectorReductionInfo(leafBase, unusedLanes, unusedLaneBase);
    }

    [[nodiscard]] const GpuForCaptureInfo* findExistingMemberChainCapture(const Expr& e)const noexcept{
        if(e.kind != ExprKind::MemberAccess)
            return nullptr;
        MVector<MStringView> revChain(m_arena);
        const Expr* cur = &e;
        while(cur && cur->kind == ExprKind::MemberAccess){
            if(cur->text.empty())
                return nullptr;
            revChain.push_back(cur->text);
            cur = cur->lhs;
        }
        if(!cur)
            return nullptr;
        const ScopedVarInfo* ov = nullptr;
        const FieldDecl* of = nullptr;
        if(cur->kind == ExprKind::Identifier)
            ov = !ContainsStringView(m_localNames, cur->text) ? FindOuterVar(cur->text) : nullptr;
        else if(cur->kind == ExprKind::ThisMember && !cur->text.empty() && m_ownerClass)
            of = SymbolTable::FindClassField(*m_ownerClass, cur->text);
        if(!ov && !of)
            return nullptr;
        for(const GpuForCaptureInfo& cap : m_captures){
            if(cap.memberChain.size() != revChain.size())
                continue;
            const b8 sameRoot = ov
                ? (cap.outerVar && cap.outerVar->name == ov->name)
                : (cap.ownerField == of);
            if(!sameRoot)
                continue;
            b8 match = true;
            for(usize i = 0u; i < cap.memberChain.size(); ++i){
                if(cap.memberChain[i] != revChain[cap.memberChain.size() - 1u - i]){
                    match = false;
                    break;
                }
            }
            if(match)
                return &cap;
        }
        return nullptr;
    }

    [[nodiscard]] b8 isReductionCapturableTarget(const Expr& e)const noexcept{
        if(isWholeCapturableTarget(e))
            return true;
        const ScopedVarInfo* ov = nullptr;
        const FieldDecl* of = nullptr;
        MVector<MStringView> chain(m_arena);
        return tryExtractMemberChainTarget(e, ov, of, chain);
    }

    [[nodiscard]] b8 isTopLevelAxisCoordExpr(const Expr& e)const noexcept{
        if(m_axisNames.size() == 1u)
            return e.kind == ExprKind::Identifier && e.text == m_axisNames[0];
        if(e.kind != ExprKind::Call
            || !e.lhs
            || e.lhs->kind != ExprKind::Identifier
            || !BuiltinTypeSemantics::IsIntegerVectorConstructorForDims(e.lhs->text, m_axisNames.size())
            || e.arguments.size() != m_axisNames.size())
            return false;
        for(usize i = 0u; i < m_axisNames.size(); ++i){
            const Expr* arg = e.arguments[i];
            if(!arg || arg->kind != ExprKind::Identifier || arg->text != m_axisNames[i])
                return false;
        }
        return true;
    }

    void recordWholeTargetUnconditionalWrite(const Expr& lhsExpr){
        if(lhsExpr.kind == ExprKind::Identifier){
            if(const ScopedVarInfo* outer = FindOuterVar(lhsExpr.text)){
                MVector<MStringView> emptyChain(m_arena);
                upsertGpuForCapture(outer, nullptr, emptyChain, lhsExpr.text, true, false, GpuForReductionKind::None, true);
            }
        }
        else if(lhsExpr.kind == ExprKind::ThisMember && m_ownerClass){
            if(const FieldDecl* field = SymbolTable::FindClassField(*m_ownerClass, lhsExpr.text); field && !field->isStatic){
                MString paramName("__adhd_this_", m_arena);
                paramName.append(field->name.data(), field->name.size());
                const MStringView interned = InternArenaString(m_arena, MStringView(paramName.data(), paramName.size()));
                MVector<MStringView> emptyChain(m_arena);
                recordFieldTraceRef(field);
                upsertGpuForCapture(nullptr, field, emptyChain, interned, true, false, GpuForReductionKind::None, true);
            }
        }
    }

    b8 recordTargetReduction(const Expr& lhsExpr, const GpuForReductionKind::Enum redKind){
        if(lhsExpr.kind == ExprKind::Identifier)
            return recordCapture(lhsExpr.text, true, true, redKind);
        if(lhsExpr.kind == ExprKind::ThisMember && m_ownerClass){
            const FieldDecl* field = SymbolTable::FindClassField(*m_ownerClass, lhsExpr.text);
            if(field && !field->isStatic)
                return recordFieldCapture(field, true, true, redKind);
        }
        const ScopedVarInfo* ov = nullptr;
        const FieldDecl* of = nullptr;
        MVector<MStringView> chain(m_arena);
        if(tryExtractMemberChainTarget(lhsExpr, ov, of, chain) && !chain.empty()){
            MString synthName(m_arena);
            synthName.append(of ? "__adhd_m_this_" : "__adhd_m_");
            const MStringView rootName = of ? of->name : ov->name;
            synthName.append(rootName.data(), rootName.size());
            for(const MStringView mem : chain){
                synthName.push_back('_');
                synthName.append(mem.data(), mem.size());
            }
            const MStringView interned = InternArenaString(m_arena, MStringView(synthName.data(), synthName.size()));
            if(of)
                recordFieldTraceRef(of);
            return recordChainCapture(ov, of, chain, interned, true, true, redKind, false);
        }
        return false;
    }

    void recordWholeThisCapture(const SourceSpan span, const b8 mutated){
        if(!capturesWholeThis){
            capturesWholeThis = true;
            firstWholeThisSpan = span;
        }
        wholeThisMutated |= mutated;
        if(!m_activeMethodTraces.empty())
            m_activeMethodTraces.back().usesWholeThis = true;
    }

    b8 recordCapture(
        const MStringView name,
        const b8 mutated,
        const b8 fromReduction = false,
        const GpuForReductionKind::Enum redKind = GpuForReductionKind::None
    ){
        if(m_inCapturedMethod || name.empty() || ContainsStringView(m_localNames, name))
            return false;
        const ScopedVarInfo* outer = FindOuterVar(name);
        if(!outer)
            return false;
        MVector<MStringView> emptyChain(m_arena);
        return upsertGpuForCapture(outer, nullptr, emptyChain, name, mutated, fromReduction, redKind, false);
    }

    void recordCapturedMethod(MethodDecl* const candidate){
        if(!candidate)
            return;
        for(const GpuForCapturedMethodInfo& existing : m_capturedMethods){
            if(existing.method == candidate)
                return;
        }
        for(const MethodDecl* visiting : m_visitingMethods){
            if(visiting == candidate)
                return;
        }
        m_visitingMethods.push_back(candidate);
        m_activeMethodTraces.emplace_back(m_arena);
        const b8 prevInMethod = m_inCapturedMethod;
        m_inCapturedMethod = true;
        const usize savedLocals = m_localNames.size();
        for(const ParamDecl& p : candidate->params){
            if(!p.name.empty() && !ContainsStringView(m_localNames, p.name))
                m_localNames.push_back(p.name);
        }
        scanStmtList(candidate->body);
        while(m_localNames.size() > savedLocals)
            m_localNames.pop_back();
        m_inCapturedMethod = prevInMethod;
        m_visitingMethods.pop_back();

        GpuForMethodUsageTrace trace = Move(m_activeMethodTraces.back());
        m_activeMethodTraces.pop_back();

        m_capturedMethods.emplace_back(m_arena);
        GpuForCapturedMethodInfo& info = m_capturedMethods.back();
        info.method = candidate;
        info.referencedFields = Move(trace.referencedFields);
        info.calledMethods = Move(trace.calledMethods);
        info.usesWholeThis = trace.usesWholeThis;
    }

    void recordFieldTraceRef(const FieldDecl* const field){
        if(!field || m_activeMethodTraces.empty())
            return;
        MVector<const FieldDecl*>& refs = m_activeMethodTraces.back().referencedFields;
        for(const FieldDecl* existingRef : refs){
            if(existingRef == field)
                return;
        }
        refs.push_back(field);
    }

    b8 recordFieldCapture(
        const FieldDecl* const field,
        const b8 mutated,
        const b8 fromReduction = false,
        const GpuForReductionKind::Enum redKind = GpuForReductionKind::None
    ){
        if(!field)
            return false;
        recordFieldTraceRef(field);
        MVector<MStringView> emptyChain(m_arena);
        for(const GpuForCaptureInfo& existing : m_captures){
            if(existing.ownerField == field && existing.memberChain.empty())
                return upsertGpuForCapture(nullptr, field, emptyChain, existing.rewrittenName, mutated, fromReduction, redKind, false);
        }
        MString paramName("__adhd_this_", m_arena);
        paramName.append(field->name.data(), field->name.size());
        const MStringView interned = InternArenaString(m_arena, MStringView(paramName.data(), paramName.size()));
        return upsertGpuForCapture(nullptr, field, emptyChain, interned, mutated, fromReduction, redKind, false);
    }

    b8 recordChainCapture(
        const ScopedVarInfo* const outerVar,
        const FieldDecl* const ownerField,
        const Span<const MStringView> chain,
        const MStringView rewrittenName,
        const b8 mutated,
        const b8 fromReduction,
        const GpuForReductionKind::Enum redKind,
        const b8 isUnconditionalWrite
    ){
        MVector<MStringView> chainCopy(m_arena);
        chainCopy.reserve(chain.size());
        for(const MStringView s : chain)
            chainCopy.push_back(s);
        return upsertGpuForCapture(outerVar, ownerField, chainCopy, rewrittenName, mutated, fromReduction, redKind, isUnconditionalWrite);
    }

private:
    b8 upsertGpuForCapture(
        const ScopedVarInfo* const outerVar,
        const FieldDecl* const ownerField,
        const Span<const MStringView> memberChain,
        const MStringView rewrittenName,
        const b8 mutated,
        const b8 fromReduction,
        const GpuForReductionKind::Enum redKind,
        const b8 isUnconditionalWrite
    ){
        for(GpuForCaptureInfo& existing : m_captures){
            const b8 matchedRoot = outerVar
                ? (existing.outerVar && existing.outerVar->name == outerVar->name)
                : (existing.ownerField == ownerField);
            if(!matchedRoot || existing.memberChain.size() != memberChain.size())
                continue;
            b8 sameChain = true;
            for(usize i = 0u; i < memberChain.size(); ++i){
                if(existing.memberChain[i] != memberChain[i]){
                    sameChain = false;
                    break;
                }
            }
            if(!sameChain)
                continue;
            existing.mutated |= mutated;
            if(m_inCapturedMethod && mutated)
                existing.mutatedInHelper = true;
            if(isUnconditionalWrite)
                existing.unconditionalWholeWrite = true;
            if(fromReduction){
                if(!existing.hasAnyReductionOp){
                    existing.hasAnyReductionOp = true;
                    existing.reductionKind = redKind;
                }
                else if(existing.reductionKind != redKind){
                    existing.hasNonReductionMutation = true;
                }
            }
            else if(mutated){
                existing.hasNonReductionMutation = true;
            }
            else{
                existing.hasRead = true;
                existing.readOutsideReduction = true;
            }
            return true;
        }
        m_captures.emplace_back(m_arena);
        GpuForCaptureInfo& info = m_captures.back();
        info.outerVar = outerVar;
        info.ownerField = ownerField;
        info.memberChain.reserve(memberChain.size());
        for(const MStringView s : memberChain)
            info.memberChain.push_back(s);
        info.rewrittenName = rewrittenName;
        info.mutated = mutated;
        info.mutatedInHelper = (m_inCapturedMethod && mutated);
        info.unconditionalWholeWrite = isUnconditionalWrite;
        if(fromReduction){
            info.hasAnyReductionOp = true;
            info.reductionKind = redKind;
        }
        else if(mutated){
            info.hasNonReductionMutation = true;
        }
        else{
            info.hasRead = true;
            info.readOutsideReduction = true;
        }
        return true;
    }

    MetaArena& m_arena;
    const TypeChecker& m_checker;
    const SymbolTable& m_symbols;
    const ClassDecl* m_ownerClass = nullptr;
    const MethodDecl& m_outerMethod;
    b8 m_isConstThis = false;
    b8 m_inCapturedMethod = false;
    b8 m_inConditionalOrLoopBranch = false;
    u32 m_innerLoopDepth = 0u;
    b8 m_sawEarlyExit = false;
    Span<const ScopedVarInfo> m_outerScope;
    Span<const MStringView> m_axisNames;
    MVector<GpuForCaptureInfo>& m_captures;
    MVector<GpuForCapturedMethodInfo>& m_capturedMethods;
    MVector<MethodDecl*> m_visitingMethods;
    MVector<GpuForMethodUsageTrace> m_activeMethodTraces;
    MVector<MStringView> m_localNames;
};


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 TypeChecker::StatementsContainReturn(const Span<const Stmt* const> stmts)noexcept{
    for(const Stmt* stmt : stmts){
        if(!stmt)
            continue;
        if(stmt->kind == StmtKind::Return)
            return true;
        if(StatementsContainReturn(stmt->statements) || StatementsContainReturn(stmt->elseStatements))
            return true;
        for(const SwitchCase& sc : stmt->switchCases){
            if(StatementsContainReturn(sc.statements))
                return true;
        }
    }
    return false;
}

b8 TypeChecker::checkMethodBody(ClassDecl* ownerClass, MethodDecl& method, MVector<ParseError>& errors){
    if(!method.hasBody)
        return true;

    b8 ok = true;
    m_gpuForCounter = 0u;
    MVector<ScopedVarInfo> scope(m_arena);
    for(const ParamDecl& param : method.params){
        if(!param.name.empty() && FindScopedVar(scope, param.name)){
            reportError(errors, param.span, "duplicate parameter name");
            ok = false;
        }
        ScopedVarInfo info;
        info.name = param.name;
        info.type = param.type;
        info.mode = param.mode;
        info.isConst = (param.mode == ParamPassingMode::In);
        info.isParam = true;
        info.retainsBorrow = param.retainsBorrow;
        scope.push_back(info);
    }

    const b8 savedGpuCtx = m_inGpuContext;
    const usize savedGroupSharedCount = m_activeComputeGroupSharedNames.size();
    m_inGpuContext = SymbolTable::IsShaderEntrypoint(method) || (ownerClass != nullptr && ownerClass->isGpuPipeline);
    if(!checkStatementList(ownerClass, method, method.body, scope, errors))
        ok = false;
    m_activeComputeGroupSharedNames.resize(savedGroupSharedCount);
    m_inGpuContext = savedGpuCtx;
    if(!method.isConstructor && !method.isDestructor && !IsVoidTypeRef(m_symbols.unwrapTypeAlias(method.returnType))){
        if(!StatementsContainReturn(method.body)){
            reportError(errors, method.span, "non-void function or method must contain a 'return' statement");
            ok = false;
        }
    }
    return ok;
}

b8 TypeChecker::checkStatementList(ClassDecl* ownerClass, MethodDecl& method, MVector<Stmt*>& statements, MVector<ScopedVarInfo>& scope, MVector<ParseError>& errors){
    const usize savedScopeSize = scope.size();
    const usize savedGpuTaskCount = m_visibleGpuTasks.size();
    b8 ok = true;

    for(Stmt* stmt : statements){
        if(!stmt)
            continue;
        if(!checkStatement(ownerClass, method, *stmt, scope, errors))
            ok = false;
    }

    LastUseMoveAnalyzer(m_symbols).analyze(statements, scope, savedScopeSize);
    const TypeLayoutAnalyzer layoutAnalyzer(m_symbols);
    for(const Stmt* stmt : statements){
        if(!stmt || stmt->kind != StmtKind::VarDecl || !stmt->expr)
            continue;
        const ParamPassingMode::Enum declRefMode = stmt->varType ? stmt->varType->refMode : ParamPassingMode::None;
        if(declRefMode != ParamPassingMode::None)
            continue;
        const TypeRef* effectiveType = (stmt->varType && stmt->varType->isAuto && stmt->inferredAutoType)
            ? stmt->inferredAutoType
            : stmt->varType;
        if(!effectiveType || effectiveType->refMode != ParamPassingMode::None)
            continue;
        if(isRvalueTemporaryExpr(ownerClass, &method, *stmt->expr, scope))
            continue;
        const b8 requireCopy = !stmt->expr->moveAtLastUse;
        if(!layoutAnalyzer.isTypeConstructible(*effectiveType, requireCopy)){
            reportError(errors, stmt->span, requireCopy
                ? "cannot copy a non-copyable type"
                : "cannot move or copy a non-constructible type");
            ok = false;
        }
    }
    m_visibleGpuTasks.resize(savedGpuTaskCount);
    while(scope.size() > savedScopeSize)
        scope.pop_back();

    return ok;
}







b8 TypeChecker::checkStatement(ClassDecl* ownerClass, MethodDecl& method, Stmt& stmt, MVector<ScopedVarInfo>& scope, MVector<ParseError>& errors){
    b8 ok = true;

    auto checkLoopOrParallelBody = [&](const b8 isPar) -> b8{
        const u32 savedLoop = m_loopDepth;
        const u32 savedSwitch = m_switchDepth;
        const b8 savedParScratch = m_activeParallelBlockUsesScratch;
        if(isPar){
            m_loopDepth = 0u;
            m_switchDepth = 0u;
            m_activeParallelBlockUsesScratch = false;
            ++m_parallelDepth;
        }
        else{
            ++m_loopDepth;
        }
        const b8 bodyOk = checkStatementList(ownerClass, method, stmt.statements, scope, errors);
        if(isPar){
            --m_parallelDepth;
            stmt.usesScratchArena = m_activeParallelBlockUsesScratch;
            m_activeParallelBlockUsesScratch = savedParScratch;
        }
        m_loopDepth = savedLoop;
        m_switchDepth = savedSwitch;
        return bodyOk;
    };

    switch(stmt.kind){
    case StmtKind::Block:{
        if(!checkStatementList(ownerClass, method, stmt.statements, scope, errors))
            ok = false;
        break;
    }
    case StmtKind::ParallelBlock:{
        method.usesTaskScope = true;
        if(!checkLoopOrParallelBody(true))
            ok = false;
        break;
    }
    case StmtKind::VarDecl:{
        if(!LocalVariableChecker(*this).check(ownerClass, method, stmt, scope, errors))
            ok = false;
        break;
    }
    case StmtKind::ExprStmt:{
        if(IsParallelWaitCallExpr(stmt.expr)){
            method.usesTaskScope = true;
            if(m_parallelDepth > 0u){
                reportError(errors, stmt.span, "'wait' cannot be used inside a 'parallel' or 'parallel_for' construct");
                ok = false;
            }
            if(!stmt.expr->callTemplateArgs.empty()){
                reportError(errors, stmt.span, "'wait' does not accept template arguments");
                ok = false;
            }
            if(stmt.expr->arguments.empty()){
                reportError(errors, stmt.span, "'wait' requires at least one 'parallel' task name argument");
                ok = false;
            }
            break;
        }
        if(stmt.expr && !checkExpr(ownerClass, scope, false, method, *stmt.expr, errors))
            ok = false;
        break;
    }
    case StmtKind::Return:{
        if(!ReturnStatementChecker(*this).check(ownerClass, scope, method, stmt, errors))
            ok = false;
        break;
    }
    case StmtKind::Break:{
        if(m_loopDepth == 0u && m_switchDepth == 0u){
            reportError(errors, stmt.span, "'break' cannot be used outside of a sequential loop or 'switch'");
            ok = false;
        }
        break;
    }
    case StmtKind::Continue:{
        if(m_loopDepth == 0u){
            reportError(errors, stmt.span, "'continue' cannot be used outside of a sequential loop");
            ok = false;
        }
        break;
    }
    case StmtKind::Discard:{
        break;
    }
    case StmtKind::ParallelCall:{
        method.usesTaskScope = true;
        const b8 savedParScratch = m_activeParallelBlockUsesScratch;
        m_activeParallelBlockUsesScratch = false;
        ++m_parallelDepth;
        if(stmt.expr && !checkExpr(ownerClass, scope, false, method, *stmt.expr, errors))
            ok = false;
        --m_parallelDepth;
        stmt.usesScratchArena = m_activeParallelBlockUsesScratch;
        m_activeParallelBlockUsesScratch = savedParScratch || stmt.usesScratchArena;
        break;
    }
    case StmtKind::If:{
        if(stmt.condition && !checkExpr(ownerClass, scope, false, method, *stmt.condition, errors))
            ok = false;
        if(!checkStatementList(ownerClass, method, stmt.statements, scope, errors))
            ok = false;
        if(!stmt.elseStatements.empty() && !checkStatementList(ownerClass, method, stmt.elseStatements, scope, errors))
            ok = false;
        break;
    }
    case StmtKind::Switch:{
        if(stmt.expr){
            if(!checkExpr(ownerClass, scope, false, method, *stmt.expr, errors))
                ok = false;
            const TypeRef* subjTypeRef = inferExprTypeRef(ownerClass, &method, *stmt.expr, scope);
            const MStringView subjectType = inferExprTypeName(ownerClass, &method, *stmt.expr, scope);
            const b8 isUserSubjType = m_symbols.hasTypeSymbol(subjectType);
            const b8 isNonSwitchableBuiltin = !isUserSubjType && (BuiltinTypeSemantics::IsFloatScalarType(subjectType) || BuiltinTypeSemantics::IsVoidTypeName(subjectType) || SymbolTable::IsSimdType(subjectType) || SymbolTable::IsUnalignedVectorType(subjectType) || FindBuiltinGenericType(subjectType) != nullptr);
            if(!subjectType.empty() && (isNonSwitchableBuiltin || (subjTypeRef && subjTypeRef->isFuncType))){
                reportError(errors, stmt.span, "invalid 'switch' subject type; floating-point, SIMD, container, callable, and 'void' types cannot be switched on");
                ok = false;
            }
            if(!isUserSubjType && SymbolTable::IsStringSwitchType(subjectType)){
                stmt.lowerSwitchToIfChain = true;
            }
            else{
                const ClassDecl* switchCls = nullptr;
                const MethodDecl* eqOp = resolveCustomOperator(ownerClass, &method, subjTypeRef, subjectType, OperatorSemantics::MapTokenTypeToOperatorSymbol(TokenType::EqualEqual), 1u, true, &switchCls);
                if(switchCls){
                    if(!eqOp && !(switchCls->isExtern && switchCls->isEqualitySwitch)){
                        reportError(errors, stmt.span, "switch on custom class requires 'operator==' to be defined on the class");
                        ok = false;
                    }
                    stmt.lowerSwitchToIfChain = true;
                }
                else if(subjTypeRef && m_symbols.findInterface(subjectType)){
                    if(!eqOp){
                        reportError(errors, stmt.span, "switch on interface requires 'operator==' to be declared on the interface");
                        ok = false;
                    }
                    stmt.lowerSwitchToIfChain = true;
                }
                else if(FindTemplateParam(ownerClass, &method, subjectType)){
                    if(!eqOp){
                        reportError(errors, stmt.span, "switch on template parameter requires 'operator==' in its interface bounds");
                        ok = false;
                    }
                    stmt.lowerSwitchToIfChain = true;
                }
                else if(eqOp){
                    stmt.lowerSwitchToIfChain = true;
                }
            }
        }
        ++m_switchDepth;
        const b8 useHashedSwitchDups = stmt.switchCases.size() > 16u;
        struct ScopeCaseKey{
            MStringView a;
            MStringView b;
            MStringView c;
            [[nodiscard]] b8 operator==(const ScopeCaseKey& rhs)const noexcept{ return a == rhs.a && b == rhs.b && c == rhs.c; }
        };
        struct ScopeCaseKeyHash{
            [[nodiscard]] usize operator()(const ScopeCaseKey& key)const noexcept{
                return static_cast<usize>(MixMurmur64Finalizer(
                    ComputeFnv64Bytes(key.a.data(), key.a.size())
                    ^ MixMurmur64Finalizer(ComputeFnv64Bytes(key.b.data(), key.b.size()))
                    ^ MixMurmur64Finalizer(ComputeFnv64Bytes(key.c.data(), key.c.size()))
                ));
            }
        };
        struct ConstCaseKey{
            i64 val = 0;
            u8 isBool = 0u;
            [[nodiscard]] b8 operator==(const ConstCaseKey& rhs)const noexcept{ return val == rhs.val && isBool == rhs.isBool; }
        };
        struct ConstCaseKeyHash{
            [[nodiscard]] usize operator()(const ConstCaseKey& key)const noexcept{
                return static_cast<usize>(MixMurmur64Finalizer(static_cast<u64>(key.val) ^ (static_cast<u64>(key.isBool) << 56u)));
            }
        };
        struct LitIdentCaseKey{
            u8 kind = 0u;
            MStringView text;
            [[nodiscard]] b8 operator==(const LitIdentCaseKey& rhs)const noexcept{ return kind == rhs.kind && text == rhs.text; }
        };
        struct LitIdentCaseKeyHash{
            [[nodiscard]] usize operator()(const LitIdentCaseKey& key)const noexcept{
                return static_cast<usize>(MixMurmur64Finalizer(ComputeFnv64Bytes(key.text.data(), key.text.size()) ^ (static_cast<u64>(key.kind) << 56u)));
            }
        };
        HashSet<LitIdentCaseKey, MetaArena, LitIdentCaseKeyHash> seenLitIdentCases(m_arena);
        HashSet<ScopeCaseKey, MetaArena, ScopeCaseKeyHash> seenScopeCases(m_arena);
        HashSet<ConstCaseKey, MetaArena, ConstCaseKeyHash> seenConstCases(m_arena);
        if(useHashedSwitchDups){
            seenLitIdentCases.reserve(stmt.switchCases.size());
            seenScopeCases.reserve(stmt.switchCases.size());
            seenConstCases.reserve(stmt.switchCases.size());
        }

        for(usize i = 0u; i < stmt.switchCases.size(); ++i){
            SwitchCase& sc = stmt.switchCases[i];
            if(sc.matchExpr){
                if(!checkExpr(ownerClass, scope, false, method, *sc.matchExpr, errors))
                    ok = false;
                if(sc.matchExpr->kind == ExprKind::StringLiteral)
                    stmt.lowerSwitchToIfChain = true;
                if(useHashedSwitchDups){
                    b8 isDup = false;
                    if(IsLiteralExprKind(sc.matchExpr->kind) || sc.matchExpr->kind == ExprKind::Identifier){
                        if(!seenLitIdentCases.insert(LitIdentCaseKey{ static_cast<u8>(sc.matchExpr->kind), sc.matchExpr->text }).second)
                            isDup = true;
                    }
                    else if(sc.matchExpr->kind == ExprKind::ScopeAccess && (sc.matchExpr->scopeChain.size() == 2u || sc.matchExpr->scopeChain.size() == 3u)){
                        const MStringView segC = (sc.matchExpr->scopeChain.size() == 3u) ? sc.matchExpr->scopeChain[2] : MStringView{};
                        if(!seenScopeCases.insert(ScopeCaseKey{ sc.matchExpr->scopeChain[0], sc.matchExpr->scopeChain[1], segC }).second)
                            isDup = true;
                    }
                    if(!isDup && !stmt.lowerSwitchToIfChain && sc.matchExpr->kind != ExprKind::StringLiteral){
                        i64 curConst = 0;
                        if(TryEvaluateExprConstant(sc.matchExpr, m_symbols, 0u, nullptr, curConst)){
                            const u8 curIsBool = (sc.matchExpr->kind == ExprKind::BoolLiteral) ? 1u : 0u;
                            if(!seenConstCases.insert(ConstCaseKey{ curConst, curIsBool }).second)
                                isDup = true;
                        }
                    }
                    if(isDup){
                        reportError(errors, sc.matchExpr->span, "duplicate 'case' value in 'switch' statement");
                        ok = false;
                    }
                }
                else{
                    for(usize j = 0u; j < i; ++j){
                        const SwitchCase& prevSc = stmt.switchCases[j];
                        if(prevSc.isDefault || !prevSc.matchExpr)
                            continue;
                        b8 isDup = false;
                        if(prevSc.matchExpr->kind == sc.matchExpr->kind){
                            if(IsLiteralExprKind(sc.matchExpr->kind) || sc.matchExpr->kind == ExprKind::Identifier){
                                isDup = (prevSc.matchExpr->text == sc.matchExpr->text);
                            }
                            else if(
                                sc.matchExpr->kind == ExprKind::ScopeAccess
                                && (sc.matchExpr->scopeChain.size() == 2u || sc.matchExpr->scopeChain.size() == 3u)
                                && prevSc.matchExpr->scopeChain.size() == sc.matchExpr->scopeChain.size()
                            ){
                                isDup = (prevSc.matchExpr->scopeChain[0] == sc.matchExpr->scopeChain[0]
                                    && prevSc.matchExpr->scopeChain[1] == sc.matchExpr->scopeChain[1]
                                    && (sc.matchExpr->scopeChain.size() < 3u || prevSc.matchExpr->scopeChain[2] == sc.matchExpr->scopeChain[2]));
                            }
                        }
                        if(!isDup && !stmt.lowerSwitchToIfChain && sc.matchExpr->kind != ExprKind::StringLiteral && prevSc.matchExpr->kind != ExprKind::StringLiteral){
                            i64 prevConst = 0;
                            i64 curConst = 0;
                            if(TryEvaluateExprConstant(prevSc.matchExpr, m_symbols, 0u, nullptr, prevConst) && TryEvaluateExprConstant(sc.matchExpr, m_symbols, 0u, nullptr, curConst)){
                                const b8 prevIsBool = (prevSc.matchExpr->kind == ExprKind::BoolLiteral);
                                const b8 curIsBool = (sc.matchExpr->kind == ExprKind::BoolLiteral);
                                if(prevIsBool == curIsBool && prevConst == curConst)
                                    isDup = true;
                            }
                        }
                        if(isDup){
                            reportError(errors, sc.matchExpr->span, "duplicate 'case' value in 'switch' statement");
                            ok = false;
                            break;
                        }
                    }
                }
            }
            if(!checkStatementList(ownerClass, method, sc.statements, scope, errors))
                ok = false;
        }
        --m_switchDepth;
        break;
    }
    case StmtKind::ForRange:
    case StmtKind::ParallelForRange:{
        const b8 isPar = (stmt.kind == StmtKind::ParallelForRange);
        if(isPar)
            method.usesTaskScope = true;
        if(!stmt.name.empty() && FindScopedVar(scope, stmt.name)){
            reportError(errors, stmt.span, "duplicate variable or parameter name in scope");
            ok = false;
        }
        if(stmt.expr && !checkExpr(ownerClass, scope, stmt.rangeMode == ParamPassingMode::Mut || stmt.rangeMode == ParamPassingMode::Out, method, *stmt.expr, errors))
            ok = false;
        const TypeRef* elemTypeRef = nullptr;
        MStringView resolvedElemName;
        if(stmt.varType){
            if(stmt.expr){
                const TypeRef* containerType = inferExprTypeRef(ownerClass, &method, *stmt.expr, scope);
                if(isPar && containerType){
                    const MStringView containerBaseName = m_symbols.resolveBaseTypeName(containerType->name);
                    if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(containerBaseName); genericInfo && genericInfo->isNonRandomAccessContainer){
                        reportError(errors, stmt.span, "range-based 'parallel_for' requires a random-access indexable container (such as 'Vector', 'Array', or 'Span')");
                        ok = false;
                    }
                }
                if(containerType && !containerType->templateArgs.empty() && containerType->templateArgs[0].type){
                    elemTypeRef = m_symbols.unwrapTypeAlias(containerType->templateArgs[0].type);
                    if(elemTypeRef){
                        if(stmt.rangeMode == ParamPassingMode::Mut && m_symbols.resolveRefMode(elemTypeRef) == ParamPassingMode::In){
                            reportError(errors, stmt.span, "cannot iterate with 'mut' over a container of read-only 'in' references");
                            ok = false;
                        }
                        resolvedElemName = m_symbols.resolveBaseTypeName(elemTypeRef->name);
                        if(stmt.varType->isAuto){
                            if(elemTypeRef->templateArgs.empty() && !elemTypeRef->isFuncType && SymbolTable::IsSimdType(resolvedElemName)){
                                stmt.varType->isAuto = false;
                                stmt.varType->name = resolvedElemName;
                            }
                        }
                        else if(elemTypeRef->refMode != ParamPassingMode::None && stmt.varType->refMode == ParamPassingMode::None){
                            stmt.varType->refMode = elemTypeRef->refMode;
                        }
                    }
                }
            }
            if(!checkTypeRef(*stmt.varType, ownerClass, &method, errors))
                ok = false;
        }
        const usize saved = scope.size();
        ScopedVarInfo loopVar;
        loopVar.name = stmt.name;
        loopVar.declStmt = &stmt;
        loopVar.type = elemTypeRef ? elemTypeRef : stmt.varType;
        loopVar.inferredTypeName = resolvedElemName;
        loopVar.mode = stmt.rangeMode;
        loopVar.isConst = (stmt.rangeMode == ParamPassingMode::In);
        if(stmt.expr){
            const MStringView collection = inferExprBaseType(ownerClass, &method, *stmt.expr, scope);
            if(const auto* owner = BorrowLifetimeAnalyzer(*this).localReferenceOwner(ownerClass, method, *stmt.expr, scope, !m_symbols.isBorrowViewType(collection)))
                loopVar.referenceOwnerName = owner->name;
        }
        loopVar.isParam = true;
        loopVar.retainsBorrow = true;
        scope.push_back(loopVar);
        if(!checkLoopOrParallelBody(isPar))
            ok = false;
        while(scope.size() > saved)
            scope.pop_back();
        break;
    }
    case StmtKind::ForIndex:
    case StmtKind::ParallelForIndex:{
        const b8 isPar = (stmt.kind == StmtKind::ParallelForIndex);
        if(isPar){
            method.usesTaskScope = true;
            const b8 validInit = stmt.initStmt && stmt.initStmt->kind == StmtKind::VarDecl && (stmt.initStmt->expr != nullptr || stmt.initStmt->isCtorInit);
            const b8 validCond = stmt.condition && stmt.condition->kind == ExprKind::Binary
                && (stmt.condition->op == TokenType::Less || stmt.condition->op == TokenType::LessEqual)
                && stmt.condition->lhs != nullptr
                && stmt.condition->lhs->kind == ExprKind::Identifier
                && stmt.initStmt != nullptr
                && stmt.condition->lhs->text == stmt.initStmt->name
                && stmt.condition->rhs != nullptr;
            b8 validStep = false;
            if(stmt.stepExpr && stmt.initStmt){
                const MStringView idxName = stmt.initStmt->name;
                if(stmt.stepExpr->kind == ExprKind::Unary && stmt.stepExpr->op == TokenType::PlusPlus && stmt.stepExpr->lhs && stmt.stepExpr->lhs->kind == ExprKind::Identifier && stmt.stepExpr->lhs->text == idxName){
                    validStep = true;
                }
                else if(stmt.stepExpr->kind == ExprKind::Binary && stmt.stepExpr->lhs && stmt.stepExpr->lhs->kind == ExprKind::Identifier && stmt.stepExpr->lhs->text == idxName && stmt.stepExpr->rhs){
                    const Expr* stepAmountExpr = nullptr;
                    if(stmt.stepExpr->op == TokenType::PlusEqual){
                        stepAmountExpr = stmt.stepExpr->rhs;
                    }
                    else if(stmt.stepExpr->op == TokenType::Equal && stmt.stepExpr->rhs->kind == ExprKind::Binary && stmt.stepExpr->rhs->op == TokenType::Plus && stmt.stepExpr->rhs->lhs && stmt.stepExpr->rhs->rhs){
                        if(stmt.stepExpr->rhs->lhs->kind == ExprKind::Identifier && stmt.stepExpr->rhs->lhs->text == idxName)
                            stepAmountExpr = stmt.stepExpr->rhs->rhs;
                        else if(stmt.stepExpr->rhs->rhs->kind == ExprKind::Identifier && stmt.stepExpr->rhs->rhs->text == idxName)
                            stepAmountExpr = stmt.stepExpr->rhs->lhs;
                    }
                    if(stepAmountExpr){
                        i64 constStep = 1;
                        validStep = !TryEvaluateExprConstant(stepAmountExpr, m_symbols, 0u, nullptr, constStep) || constStep > 0;
                    }
                }
            }
            if(!validInit || !validCond || !validStep){
                reportError(errors, stmt.span, "indexed 'parallel_for' requires canonical bounds ('parallel_for(usize i = start; i < end; ++i)')");
                ok = false;
            }
        }
        const usize saved = scope.size();
        if(stmt.initStmt && !checkStatement(ownerClass, method, *stmt.initStmt, scope, errors))
            ok = false;
        if(isPar && saved < scope.size()){
            const MStringView idxType = resolveScopedVarBaseType(scope[saved]);
            if(!idxType.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(idxType) && !FindTemplateParam(ownerClass, &method, idxType)){
                reportError(errors, stmt.span, "indexed 'parallel_for' requires an integer loop variable type");
                ok = false;
            }
        }
        if(isPar)
            ++m_parallelDepth;
        if(stmt.condition && !checkExpr(ownerClass, scope, false, method, *stmt.condition, errors))
            ok = false;
        if(stmt.stepExpr && !checkExpr(ownerClass, scope, false, method, *stmt.stepExpr, errors))
            ok = false;
        if(isPar)
            --m_parallelDepth;
        if(isPar){
            for(usize i = saved; i < scope.size(); ++i)
                scope[i].isConst = true;
        }
        if(!checkLoopOrParallelBody(isPar))
            ok = false;
        while(scope.size() > saved)
            scope.pop_back();
        break;
    }
    case StmtKind::While:
    case StmtKind::DoWhile:{
        if(stmt.condition && !checkExpr(ownerClass, scope, false, method, *stmt.condition, errors))
            ok = false;
        ++m_loopDepth;
        if(!checkStatementList(ownerClass, method, stmt.statements, scope, errors))
            ok = false;
        --m_loopDepth;
        break;
    }
    case StmtKind::GpuFor:{
        if(m_inGpuContext){
            reportError(errors, stmt.span, "cannot launch 'gpu_for' from inside a GPU kernel or shader");
            ok = false;
            break;
        }
        if(m_inClassArenaContext || (!method.hasBody && !method.isConstructor && !method.isDestructor && !method.isOperator)){
            reportError(errors, stmt.span, "'gpu_for' is not supported inside field or global variable initializers");
            ok = false;
            break;
        }
        if(!m_activeUnit || !stmt.gpuCommandExpr){
            ok = false;
            break;
        }
        if(!checkExpr(ownerClass, scope, true, method, *stmt.gpuCommandExpr, errors))
            ok = false;

        MStringView cmdBase;
        if(isGpuGraphPassExpr(ownerClass, &method, *stmt.gpuCommandExpr, scope, &cmdBase)){
            stmt.gpuForUsesGraphPass = true;
            if(cmdBase == "GpuGraphComputeScope")
                stmt.gpuForUsesGraphScope = true;
        }
        else if(cmdBase == "GpuTaskGraph"){
            reportError(errors, stmt.span, "raw 'GpuTaskGraph' cannot be passed directly to 'gpu_for'; use 'GpuGraphComputeScope' or 'GpuGraphComputePass'");
            ok = false;
        }

        stmt.gpuForUsesCpuTaskScope = stmt.gpuForHasCpuConsumer;
        if(!stmt.name.empty() || stmt.gpuForHasCpuConsumer || !stmt.parallelDependencies.empty()){
            recordRequiredHeader("<global/gpu_span.h>");
            recordBuiltinTypeHeader("Expected");
            if(stmt.gpuForUsesGraphPass)
                recordRequiredHeader("<core/task/gpu/types.h>");
        }
        if(stmt.gpuForHasCpuConsumer && !stmt.gpuForUsesGraphPass){
            reportError(errors, stmt.span, "CPU 'parallel' or 'wait' consumers of a named 'gpu_for' require 'GpuGraphComputeScope' or 'GpuGraphComputePass'");
            ok = false;
        }
        for(const MStringView dep : stmt.parallelDependencies){
            Stmt* prodGpu = nullptr;
            for(Stmt* visibleGpu : m_visibleGpuTasks){
                if(visibleGpu && visibleGpu->name == dep){
                    prodGpu = visibleGpu;
                    break;
                }
            }
            if(!prodGpu){
                stmt.gpuForUsesCpuTaskScope = true;
            }
            else if(!prodGpu->gpuForUsesGraphPass){
                reportError(errors, stmt.span, "named 'gpu_for' task dependency requires 'GpuGraphComputeScope' or 'GpuGraphComputePass' on the producer task");
                ok = false;
            }
            else if(!stmt.gpuForUsesGraphPass || stmt.hasGpuCpuThreshold){
                prodGpu->gpuForHasCpuConsumer = true;
                prodGpu->gpuForUsesCpuTaskScope = true;
                stmt.gpuForUsesCpuTaskScope = true;
            }
        }
        if(stmt.gpuForUsesCpuTaskScope)
            method.usesTaskScope = true;
        if(!stmt.name.empty())
            m_visibleGpuTasks.push_back(&stmt);

        const auto canCollapseInnerGpuFor = [&](const Stmt& inner) -> b8{
            if(inner.kind != StmtKind::GpuFor)
                return false;
            if(!stmt.name.empty()
                || !stmt.parallelDependencies.empty()
                || stmt.gpuForIsRange
                || stmt.gpuForIsIndirect
                || stmt.gpuForHasCpuConsumer
                || !inner.name.empty()
                || !inner.parallelDependencies.empty()
                || inner.gpuForIsRange
                || inner.gpuForIsIndirect
                || inner.gpuForHasCpuConsumer)
                return false;
            const u8 outerDim = stmt.effectiveGpuForDim();
            const u8 innerDim = inner.effectiveGpuForDim();
            if(static_cast<u32>(outerDim) + static_cast<u32>(innerDim) > 3u)
                return false;
            if(inner.hasGpuNumThreads
                || inner.gpuHasWaveSize
                || inner.hasGpuCpuThreshold
                || inner.hasShaderOpt
                || inner.noParamSpill
                || !inner.shaderDefines.empty()
                || inner.gpuShaderVariantExpr != nullptr)
                return false;
            if(!ExprsStructurallyEqual(stmt.gpuCommandExpr, inner.gpuCommandExpr))
                return false;
            MVector<MStringView> outerAxisNames(m_arena);
            for(u8 oa = 0u; oa < outerDim; ++oa){
                if(stmt.gpuForInitStmts[oa] && !stmt.gpuForInitStmts[oa]->name.empty())
                    outerAxisNames.push_back(stmt.gpuForInitStmts[oa]->name);
            }
            const Span<const MStringView> outerNamesSpan(outerAxisNames.data(), outerAxisNames.size());
            for(u8 ia = 0u; ia < innerDim; ++ia){
                const Stmt* init = inner.gpuForInitStmts[ia];
                const Expr* cond = inner.gpuForConditions[ia];
                const Expr* step = inner.gpuForStepExprs[ia];
                if(!init || init->name.empty() || ContainsStringView(outerNamesSpan, init->name))
                    return false;
                if(__hidden_adhd_adhd_stmt::ExprReferencesAnyName(init->expr, outerNamesSpan)
                    || (cond && __hidden_adhd_adhd_stmt::ExprReferencesAnyName(cond->rhs, outerNamesSpan))
                    || __hidden_adhd_adhd_stmt::ExprReferencesAnyName(step, outerNamesSpan))
                    return false;
            }
            return true;
        };

        while(stmt.statements.size() == 1u && stmt.statements[0] && canCollapseInnerGpuFor(*stmt.statements[0])){
            Stmt* inner = stmt.statements[0];
            const u8 outerDim = stmt.effectiveGpuForDim();
            const u8 innerDim = inner->effectiveGpuForDim();
            for(u8 ia = 0u; ia < innerDim; ++ia){
                const u8 dstAxis = static_cast<u8>(outerDim + ia);
                stmt.gpuForInitStmts[dstAxis] = inner->gpuForInitStmts[ia];
                stmt.gpuForConditions[dstAxis] = inner->gpuForConditions[ia];
                stmt.gpuForStepExprs[dstAxis] = inner->gpuForStepExprs[ia];
            }
            stmt.gpuForDim = static_cast<u8>(outerDim + innerDim);
            stmt.statements = Move(inner->statements);
            if(!stmt.hasGpuNumThreads){
                if(stmt.gpuForDim == 2u)
                    stmt.gpuNumThreads = { "8", "8", "1" };
                else if(stmt.gpuForDim == 3u)
                    stmt.gpuNumThreads = { "4", "4", "4" };
            }
        }

        auto lowerNestedGpuForInStmts = [&](const auto& self, const Span<Stmt* const> stmts) -> void{
            for(Stmt* s : stmts){
                if(!s)
                    continue;
                self(self, s->statements);
                self(self, s->elseStatements);
                if(s->initStmt)
                    self(self, Span<Stmt* const>(&s->initStmt, 1u));
                for(const SwitchCase& sc : s->switchCases)
                    self(self, sc.statements);
                if(s->kind == StmtKind::GpuFor){
                    if(s->hasGpuNumThreads
                        || s->gpuHasWaveSize
                        || s->hasGpuCpuThreshold
                        || s->hasShaderOpt
                        || s->noParamSpill
                        || !s->shaderDefines.empty()
                        || s->gpuShaderVariantExpr != nullptr
                        || !s->name.empty()
                        || !s->parallelDependencies.empty()
                        || s->gpuForIsIndirect
                        || s->gpuForIsRange)
                    {
                        reportError(errors, s->span, "nested 'gpu_for' lowered inside an outer 'gpu_for' cannot use separate task, indirect, range, or dispatch/cook attributes");
                        ok = false;
                    }
                    if(s->gpuCommandExpr && !ExprsStructurallyEqual(stmt.gpuCommandExpr, s->gpuCommandExpr)){
                        reportError(errors, s->span, "nested 'gpu_for' inside an outer 'gpu_for' must target the same command/pass expression");
                        ok = false;
                    }
                    const u8 innerDim = s->effectiveGpuForDim();
                    MVector<Stmt*> innerBody = Move(s->statements);
                    s->statements.clear();
                    Stmt* currentTarget = s;
                    for(u8 ia = 0u; ia < innerDim; ++ia){
                        if(ia > 0u){
                            Stmt* childLoop = AllocateAstNode<Stmt>(m_arena);
                            currentTarget->statements.push_back(childLoop);
                            currentTarget = childLoop;
                        }
                        currentTarget->kind = StmtKind::ForIndex;
                        currentTarget->span = s->span;
                        currentTarget->initStmt = s->gpuForInitStmts[ia];
                        currentTarget->condition = s->gpuForConditions[ia];
                        currentTarget->stepExpr = s->gpuForStepExprs[ia];
                    }
                    currentTarget->statements = Move(innerBody);
                    s->gpuCommandExpr = nullptr;
                    s->gpuShaderVariantExpr = nullptr;
                    s->gpuCpuThresholdExpr = nullptr;
                    s->hasGpuNumThreads = false;
                    s->gpuHasWaveSize = false;
                    s->hasGpuCpuThreshold = false;
                    s->hasShaderOpt = false;
                    s->shaderDefines.clear();
                }
            }
        };
        lowerNestedGpuForInStmts(lowerNestedGpuForInStmts, Span<Stmt* const>(stmt.statements.data(), stmt.statements.size()));

        const u8 dim = stmt.effectiveGpuForDim();
        MVector<MStringView> axisNames(m_arena);
        Array<TypeRef*, 3u> axisIdxTypeRefs{};
        Array<MStringView, 3u> axisIdxBases{};
        MVector<ScopedVarInfo> gpuScope(m_arena);
        TypeRef* rangeContainerElemType = nullptr;
        MStringView rangeBufBaseName;
        MVector<MStringView> rangeIdxIgnoredNames(m_arena);
        const MStringView rangeBufPlaceholderName = "__adhd_gf_range_buf";

        if(stmt.gpuForIsIndirect){
            if(stmt.hasGpuCpuThreshold){
                reportError(errors, stmt.span, "'[cpu_threshold(...)]' cannot be used on indirect 'gpu_for'");
                ok = false;
            }
            if(!stmt.gpuForIndirectBuf || !checkExpr(ownerClass, scope, false, method, *stmt.gpuForIndirectBuf, errors))
                ok = false;
            if(stmt.gpuForIndirectBuf){
                const TypeRef* ibType = inferExprTypeRef(ownerClass, &method, *stmt.gpuForIndirectBuf, scope);
                const TypeRef* ibUnw = ibType ? m_symbols.unwrapTypeAlias(ibType) : nullptr;
                const MStringView ibBase = ibUnw ? m_symbols.resolveBaseTypeName(ibUnw->name) : inferExprBaseType(ownerClass, &method, *stmt.gpuForIndirectBuf, scope);
                if(!ibBase.empty() && !BuiltinTypeSemantics::IsValidGpuIndirectBufferTypeName(ibBase)){
                    reportError(errors, stmt.gpuForIndirectBuf->span, "indirect 'gpu_for' buffer must be a 'BufferHandle', 'GpuBuffer', 'GpuSpan', 'GpuRawBuffer', 'GpuRWRawBuffer', 'Ptr', or a dual/owned-dual buffer");
                    ok = false;
                }
            }
            if(stmt.gpuForIndirectOffset){
                if(!checkExpr(ownerClass, scope, false, method, *stmt.gpuForIndirectOffset, errors))
                    ok = false;
                const MStringView offBase = inferExprBaseType(ownerClass, &method, *stmt.gpuForIndirectOffset, scope);
                if(!offBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(offBase)){
                    reportError(errors, stmt.gpuForIndirectOffset->span, "indirect 'gpu_for' byte offset must be an integer scalar");
                    ok = false;
                }
            }
            for(u8 axis = 0u; axis < dim; ++axis){
                Stmt* initStmt = stmt.gpuForInitStmts[axis];
                if(!initStmt){
                    if(axis == 0u){
                        TypeRef* u32Ref = AllocateAstNode<TypeRef>(m_arena);
                        u32Ref->name = BuiltinTypeSemantics::UInt32ScalarTypeName();
                        u32Ref->span = stmt.span;
                        axisNames.push_back("__adhd_gf_idx_0");
                        axisIdxTypeRefs[0] = u32Ref;
                        axisIdxBases[0] = BuiltinTypeSemantics::UInt32ScalarTypeName();
                        ScopedVarInfo idxVar;
                        idxVar.name = "__adhd_gf_idx_0";
                        idxVar.type = u32Ref;
                        idxVar.inferredTypeName = BuiltinTypeSemantics::UInt32ScalarTypeName();
                        idxVar.isConst = true;
                        gpuScope.push_back(idxVar);
                        continue;
                    }
                    break;
                }
                const MStringView idxName = initStmt->name;
                if(idxName.empty() || !initStmt->varType){
                    reportError(errors, initStmt->span, "indirect 'gpu_for' axis requires type and variable name");
                    ok = false;
                    continue;
                }
                if(FindScopedVar(scope, idxName) || ContainsStringView(axisNames, idxName)){
                    reportError(errors, initStmt->span, "duplicate variable or parameter name in scope");
                    ok = false;
                }
                axisNames.push_back(idxName);
                TypeRef* idxTypeRef = initStmt->varType;
                if(idxTypeRef->isAuto){
                    idxTypeRef = AllocateAstNode<TypeRef>(m_arena);
                    idxTypeRef->name = BuiltinTypeSemantics::UInt32ScalarTypeName();
                    idxTypeRef->span = initStmt->span;
                    initStmt->inferredAutoType = idxTypeRef;
                }
                else if(!checkTypeRef(*idxTypeRef, ownerClass, &method, errors)){
                    ok = false;
                }
                const TypeRef* idxUnw = m_symbols.unwrapTypeAlias(idxTypeRef);
                const MStringView idxBase = m_symbols.resolveBaseTypeName(idxUnw ? idxUnw->name : idxTypeRef->name);
                if(!idxBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(idxBase)){
                    reportError(errors, initStmt->span, "'gpu_for' loop variable must have an integer scalar type");
                    ok = false;
                }
                axisIdxTypeRefs[axis] = idxTypeRef;
                axisIdxBases[axis] = idxBase;
                ScopedVarInfo idxVar;
                idxVar.name = idxName;
                idxVar.type = idxTypeRef;
                idxVar.inferredTypeName = idxBase;
                idxVar.isConst = true;
                gpuScope.push_back(idxVar);
            }
        }
        else if(stmt.gpuForIsRange){
            const b8 elemMut = (stmt.gpuForRangeElemMode != ParamPassingMode::In);
            if(!stmt.gpuForRangeExpr || !checkExpr(ownerClass, scope, elemMut, method, *stmt.gpuForRangeExpr, errors))
                ok = false;
            if(!stmt.gpuForRangeElemName.empty() && FindScopedVar(scope, stmt.gpuForRangeElemName)){
                reportError(errors, stmt.span, "duplicate variable or parameter name in scope");
                ok = false;
            }
            const TypeRef* rangeType = stmt.gpuForRangeExpr
                ? inferExprTypeRef(ownerClass, &method, *stmt.gpuForRangeExpr, scope)
                : nullptr;
            const TypeRef* rangeUnw = rangeType ? m_symbols.unwrapTypeAlias(rangeType) : nullptr;
            rangeBufBaseName = rangeUnw
                ? m_symbols.resolveBaseTypeName(rangeUnw->name)
                : (stmt.gpuForRangeExpr ? inferExprBaseType(ownerClass, &method, *stmt.gpuForRangeExpr, scope) : MStringView{});
            const b8 isValidRangeContainer =
                rangeBufBaseName == "GpuSpan"
                || BuiltinTypeSemantics::IsGpuDualSpanTypeName(rangeBufBaseName)
                || BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(rangeBufBaseName)
                || rangeBufBaseName == "Span"
                || rangeBufBaseName == "Vector"
                || rangeBufBaseName == "Array"
                || rangeBufBaseName == "FixedVector";
            if(!isValidRangeContainer || !rangeUnw || rangeUnw->templateArgs.empty() || !rangeUnw->templateArgs[0].type){
                reportError(errors, stmt.gpuForRangeExpr ? stmt.gpuForRangeExpr->span : stmt.span, "range-based 'gpu_for' requires a sized container ('GpuSpan', 'GpuDualSpan', 'GpuOwnedDualBuffer', 'Span', 'Vector', 'Array', or 'FixedVector')");
                ok = false;
            }
            else{
                const TypeRef* elemUnw = m_symbols.unwrapTypeAlias(rangeUnw->templateArgs[0].type);
                rangeContainerElemType = CloneTypeRef(m_arena, elemUnw ? elemUnw : rangeUnw->templateArgs[0].type);
                if(rangeContainerElemType)
                    rangeContainerElemType->refMode = ParamPassingMode::None;
                if(stmt.gpuForRangeElemType){
                    if(stmt.gpuForRangeElemType->isAuto){
                        stmt.gpuForRangeElemType = CloneTypeRef(m_arena, rangeContainerElemType);
                    }
                    else{
                        if(!checkTypeRef(*stmt.gpuForRangeElemType, ownerClass, &method, errors))
                            ok = false;
                        if(rangeContainerElemType && !TypeComparator(m_symbols).areEquivalentIgnoringRefMode(stmt.gpuForRangeElemType, rangeContainerElemType)){
                            reportError(errors, stmt.span, "range element type in 'gpu_for' does not match container element type");
                            ok = false;
                        }
                    }
                }
            }
            if(elemMut && stmt.gpuForRangeExpr){
                if((BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(rangeBufBaseName)
                    || rangeBufBaseName == "Vector"
                    || rangeBufBaseName == "Array"
                    || rangeBufBaseName == "FixedVector"
                    || rangeBufBaseName == "Span")
                    && !isPotentiallyMutableLvalueExpr(ownerClass, method, *stmt.gpuForRangeExpr, scope))
                {
                    reportError(errors, stmt.gpuForRangeExpr->span, "cannot iterate with 'mut' or 'out' over a read-only container in 'gpu_for'");
                    ok = false;
                }
            }

            const MStringView ridxName = "__adhd_gf_ridx";
            TypeRef* u32Ref = AllocateAstNode<TypeRef>(m_arena);
            u32Ref->name = BuiltinTypeSemantics::UInt32ScalarTypeName();
            u32Ref->span = stmt.span;
            axisNames.push_back(ridxName);
            axisIdxTypeRefs[0] = u32Ref;
            axisIdxBases[0] = BuiltinTypeSemantics::UInt32ScalarTypeName();
            ScopedVarInfo idxVar;
            idxVar.name = ridxName;
            idxVar.type = u32Ref;
            idxVar.inferredTypeName = BuiltinTypeSemantics::UInt32ScalarTypeName();
            idxVar.isConst = true;
            gpuScope.push_back(idxVar);

            if(stmt.gpuForRangeElemType && !stmt.gpuForRangeElemName.empty()){
                rangeIdxIgnoredNames.push_back(rangeBufPlaceholderName);
                if(stmt.gpuForRangeElemMode == ParamPassingMode::In){
                    Expr* bufId = AllocateAstNode<Expr>(m_arena);
                    bufId->kind = ExprKind::Identifier;
                    bufId->text = rangeBufPlaceholderName;
                    bufId->span = stmt.span;

                    Expr* idxId = AllocateAstNode<Expr>(m_arena);
                    idxId->kind = ExprKind::Identifier;
                    idxId->text = ridxName;
                    idxId->span = stmt.span;

                    Expr* elemLoad = AllocateAstNode<Expr>(m_arena);
                    elemLoad->kind = ExprKind::Index;
                    elemLoad->lhs = bufId;
                    elemLoad->rhs = idxId;
                    elemLoad->span = stmt.span;

                    Stmt* elemDecl = AllocateAstNode<Stmt>(m_arena);
                    elemDecl->kind = StmtKind::VarDecl;
                    elemDecl->isConst = true;
                    elemDecl->varType = stmt.gpuForRangeElemType;
                    elemDecl->name = stmt.gpuForRangeElemName;
                    elemDecl->expr = elemLoad;
                    elemDecl->span = stmt.span;

                    MVector<Stmt*> rewrittenStmts(m_arena);
                    rewrittenStmts.reserve(stmt.statements.size() + 1u);
                    rewrittenStmts.push_back(elemDecl);
                    for(Stmt* bs : stmt.statements)
                        rewrittenStmts.push_back(bs);
                    stmt.statements = Move(rewrittenStmts);
                }
                else{
                    auto makeRangeElemIndexExpr = [&](const SourceSpan useSpan) -> Expr*{
                        Expr* bufId = AllocateAstNode<Expr>(m_arena);
                        bufId->kind = ExprKind::Identifier;
                        bufId->text = rangeBufPlaceholderName;
                        bufId->span = useSpan;

                        Expr* idxId = AllocateAstNode<Expr>(m_arena);
                        idxId->kind = ExprKind::Identifier;
                        idxId->text = ridxName;
                        idxId->span = useSpan;

                        Expr* elemIdx = AllocateAstNode<Expr>(m_arena);
                        elemIdx->kind = ExprKind::Index;
                        elemIdx->lhs = bufId;
                        elemIdx->rhs = idxId;
                        elemIdx->span = useSpan;
                        return elemIdx;
                    };
                    auto rewriteRangeElemExpr = [&](const auto& selfExpr, const auto& selfStmt, Expr*& ePtr, MVector<MStringView>& shadowed) -> void{
                        if(!ePtr)
                            return;
                        Expr& e = *ePtr;
                        if(e.kind == ExprKind::Identifier && e.text == stmt.gpuForRangeElemName && !ContainsStringView(shadowed, e.text)){
                            ePtr = makeRangeElemIndexExpr(e.span);
                            return;
                        }
                        if(e.lhs) selfExpr(selfExpr, selfStmt, e.lhs, shadowed);
                        if(e.rhs) selfExpr(selfExpr, selfStmt, e.rhs, shadowed);
                        for(Expr*& a : e.arguments){
                            if(a) selfExpr(selfExpr, selfStmt, a, shadowed);
                        }
                        if(e.kind == ExprKind::Lambda){
                            const usize saved = shadowed.size();
                            b8 capturedRangeElem = false;
                            for(usize ci = e.lambdaCaptures.size(); ci > 0u; --ci){
                                if(e.lambdaCaptures[ci - 1u].name == stmt.gpuForRangeElemName){
                                    e.lambdaCaptures.erase(e.lambdaCaptures.begin() + static_cast<isize>(ci - 1u));
                                    capturedRangeElem = true;
                                }
                            }
                            if(capturedRangeElem){
                                const auto ensureLambdaCapture = [&](const MStringView capName, const ParamPassingMode::Enum capMode){
                                    for(LambdaCapture& lc : e.lambdaCaptures){
                                        if(lc.name == capName){
                                            if(capMode == ParamPassingMode::Mut)
                                                lc.mode = ParamPassingMode::Mut;
                                            return;
                                        }
                                    }
                                    LambdaCapture lc{};
                                    lc.name = capName;
                                    lc.mode = capMode;
                                    lc.span = e.span;
                                    e.lambdaCaptures.push_back(lc);
                                };
                                ensureLambdaCapture(
                                    rangeBufPlaceholderName,
                                    (stmt.gpuForRangeElemMode == ParamPassingMode::In) ? ParamPassingMode::In : ParamPassingMode::Mut
                                );
                                if(!ridxName.empty())
                                    ensureLambdaCapture(ridxName, ParamPassingMode::In);
                            }
                            for(const ParamDecl& p : e.lambdaParams){
                                if(!p.name.empty()) shadowed.push_back(p.name);
                            }
                            selfStmt(selfStmt, e.lambdaBody, shadowed);
                            shadowed.resize(saved);
                        }
                    };
                    auto rewriteRangeElemStmtList = [&](const auto& selfStmt, const Span<Stmt* const> stmts, MVector<MStringView>& shadowed) -> void{
                        const usize saved = shadowed.size();
                        for(Stmt* s : stmts){
                            if(!s) continue;
                            if(s->kind == StmtKind::VarDecl){
                                if(s->expr) rewriteRangeElemExpr(rewriteRangeElemExpr, selfStmt, s->expr, shadowed);
                                for(Expr*& a : s->arguments){ if(a) rewriteRangeElemExpr(rewriteRangeElemExpr, selfStmt, a, shadowed); }
                                if(!s->name.empty()) shadowed.push_back(s->name);
                                continue;
                            }
                            if(s->kind == StmtKind::ForRange || s->kind == StmtKind::ParallelForRange){
                                if(s->expr) rewriteRangeElemExpr(rewriteRangeElemExpr, selfStmt, s->expr, shadowed);
                                const usize innerSaved = shadowed.size();
                                if(!s->name.empty()) shadowed.push_back(s->name);
                                selfStmt(selfStmt, s->statements, shadowed);
                                shadowed.resize(innerSaved);
                                continue;
                            }
                            if(s->kind == StmtKind::ForIndex || s->kind == StmtKind::ParallelForIndex){
                                const usize innerSaved = shadowed.size();
                                if(s->initStmt) selfStmt(selfStmt, Span<Stmt* const>(&s->initStmt, 1u), shadowed);
                                if(s->condition) rewriteRangeElemExpr(rewriteRangeElemExpr, selfStmt, s->condition, shadowed);
                                if(s->stepExpr) rewriteRangeElemExpr(rewriteRangeElemExpr, selfStmt, s->stepExpr, shadowed);
                                selfStmt(selfStmt, s->statements, shadowed);
                                shadowed.resize(innerSaved);
                                continue;
                            }
                            if(s->expr) rewriteRangeElemExpr(rewriteRangeElemExpr, selfStmt, s->expr, shadowed);
                            if(s->condition) rewriteRangeElemExpr(rewriteRangeElemExpr, selfStmt, s->condition, shadowed);
                            if(s->stepExpr) rewriteRangeElemExpr(rewriteRangeElemExpr, selfStmt, s->stepExpr, shadowed);
                            for(Expr*& a : s->arguments){ if(a) rewriteRangeElemExpr(rewriteRangeElemExpr, selfStmt, a, shadowed); }
                            selfStmt(selfStmt, s->statements, shadowed);
                            selfStmt(selfStmt, s->elseStatements, shadowed);
                            for(SwitchCase& sc : s->switchCases){
                                if(sc.matchExpr) rewriteRangeElemExpr(rewriteRangeElemExpr, selfStmt, sc.matchExpr, shadowed);
                                selfStmt(selfStmt, sc.statements, shadowed);
                            }
                        }
                        shadowed.resize(saved);
                    };
                    MVector<MStringView> elemShadow(m_arena);
                    rewriteRangeElemStmtList(rewriteRangeElemStmtList, Span<Stmt* const>(stmt.statements.data(), stmt.statements.size()), elemShadow);
                }
            }
        }
        else{
            for(u8 axis = 0u; axis < dim; ++axis){
                Stmt* initStmt = stmt.gpuForInitStmts[axis];
                Expr* condExpr = stmt.gpuForConditions[axis];
                Expr* stepExpr = stmt.gpuForStepExprs[axis];
                const MStringView idxName = initStmt ? initStmt->name : MStringView{};
                if(!initStmt || initStmt->kind != StmtKind::VarDecl || idxName.empty() || !initStmt->varType || !initStmt->expr){
                    reportError(errors, stmt.span, "'gpu_for' requires a loop initializer ('u32 i = start; i < count; ++i' or 'i += stride')");
                    ok = false;
                    continue;
                }
                if(FindScopedVar(scope, idxName) || ContainsStringView(axisNames, idxName)){
                    reportError(errors, initStmt->span, "duplicate variable or parameter name in scope");
                    ok = false;
                }
                axisNames.push_back(idxName);

                if(initStmt->expr && !checkExpr(ownerClass, scope, false, method, *initStmt->expr, errors))
                    ok = false;
                const MStringView startBase = initStmt->expr ? inferExprBaseType(ownerClass, &method, *initStmt->expr, scope) : MStringView{};
                if(!startBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(startBase)){
                    reportError(errors, initStmt->expr->span, "'gpu_for' start expression must have an integer scalar type");
                    ok = false;
                }
                i64 initConstVal = -1;
                const b8 initKnown = TryEvaluateExprConstant(initStmt->expr, m_symbols, 0u, nullptr, initConstVal);
                stmt.gpuForStarts[axis] = initStmt->expr;
                stmt.gpuForNeedsStartParam[axis] = !initKnown || initConstVal != 0;

                TypeRef* idxTypeRef = initStmt->varType;
                if(idxTypeRef->isAuto){
                    const TypeRef* deduced = inferExprTypeRef(ownerClass, &method, *initStmt->expr, scope);
                    if(deduced){
                        idxTypeRef = CloneTypeRef(m_arena, deduced);
                    }
                    else{
                        idxTypeRef = AllocateAstNode<TypeRef>(m_arena);
                        idxTypeRef->name = BuiltinTypeSemantics::UInt32ScalarTypeName();
                        idxTypeRef->span = initStmt->span;
                    }
                    initStmt->inferredAutoType = idxTypeRef;
                }
                else if(!checkTypeRef(*idxTypeRef, ownerClass, &method, errors)){
                    ok = false;
                }
                const TypeRef* idxUnwrapped = m_symbols.unwrapTypeAlias(idxTypeRef);
                const MStringView idxBase = m_symbols.resolveBaseTypeName(idxUnwrapped ? idxUnwrapped->name : idxTypeRef->name);
                if(!idxBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(idxBase)){
                    reportError(errors, initStmt->span, "'gpu_for' loop variable must have an integer scalar type");
                    ok = false;
                }
                axisIdxTypeRefs[axis] = idxTypeRef;
                axisIdxBases[axis] = idxBase;

                const b8 validCond = condExpr
                    && condExpr->kind == ExprKind::Binary
                    && (condExpr->op == TokenType::Less || condExpr->op == TokenType::LessEqual)
                    && condExpr->lhs != nullptr
                    && condExpr->lhs->kind == ExprKind::Identifier
                    && condExpr->lhs->text == idxName
                    && condExpr->rhs != nullptr;
                if(!validCond){
                    reportError(errors, condExpr ? condExpr->span : stmt.span, "'gpu_for' condition must be '<index> < <count>' or '<index> <= <last>'");
                    ok = false;
                }
                else{
                    stmt.gpuForInclusiveBound[axis] = (condExpr->op == TokenType::LessEqual);
                    stmt.gpuForCounts[axis] = condExpr->rhs;
                    if(!checkExpr(ownerClass, scope, false, method, *condExpr->rhs, errors))
                        ok = false;
                    const MStringView cntBase = inferExprBaseType(ownerClass, &method, *condExpr->rhs, scope);
                    if(!cntBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(cntBase)){
                        reportError(errors, condExpr->rhs->span, "'gpu_for' bound must be an integer scalar");
                        ok = false;
                    }
                }

                const b8 isIncStep = stepExpr
                    && stepExpr->kind == ExprKind::Unary
                    && stepExpr->op == TokenType::PlusPlus
                    && stepExpr->lhs != nullptr
                    && stepExpr->lhs->kind == ExprKind::Identifier
                    && stepExpr->lhs->text == idxName;
                Expr* stepAmountExpr = nullptr;
                if(!isIncStep && stepExpr && stepExpr->kind == ExprKind::Binary && stepExpr->lhs && stepExpr->lhs->kind == ExprKind::Identifier && stepExpr->lhs->text == idxName && stepExpr->rhs){
                    if(stepExpr->op == TokenType::PlusEqual){
                        stepAmountExpr = stepExpr->rhs;
                    }
                    else if(stepExpr->op == TokenType::Equal && stepExpr->rhs->kind == ExprKind::Binary && stepExpr->rhs->op == TokenType::Plus && stepExpr->rhs->lhs && stepExpr->rhs->rhs){
                        if(stepExpr->rhs->lhs->kind == ExprKind::Identifier && stepExpr->rhs->lhs->text == idxName)
                            stepAmountExpr = stepExpr->rhs->rhs;
                        else if(stepExpr->rhs->rhs->kind == ExprKind::Identifier && stepExpr->rhs->rhs->text == idxName)
                            stepAmountExpr = stepExpr->rhs->lhs;
                    }
                }
                i64 stepConstVal = isIncStep ? 1 : 0;
                if(!isIncStep && !stepAmountExpr){
                    reportError(errors, stepExpr ? stepExpr->span : stmt.span, "'gpu_for' step must be '++<index>', '<index>++', '<index> += <stride>', or '<index> = <index> + <stride>'");
                    ok = false;
                }
                else if(stepAmountExpr){
                    if(!checkExpr(ownerClass, scope, false, method, *stepAmountExpr, errors))
                        ok = false;
                    const MStringView stepBase = inferExprBaseType(ownerClass, &method, *stepAmountExpr, scope);
                    if(!stepBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(stepBase)){
                        reportError(errors, stepAmountExpr->span, "'gpu_for' stride must have an integer scalar type");
                        ok = false;
                    }
                    if(TryEvaluateExprConstant(stepAmountExpr, m_symbols, 0u, nullptr, stepConstVal)){
                        if(stepConstVal <= 0){
                            reportError(errors, stepAmountExpr->span, "'gpu_for' stride must be a positive integer");
                            ok = false;
                        }
                        else if(stepConstVal != 1){
                            stmt.gpuForSteps[axis] = stepAmountExpr;
                            stmt.gpuForNeedsStepParam[axis] = true;
                        }
                    }
                    else{
                        stepConstVal = 0;
                        stmt.gpuForSteps[axis] = stepAmountExpr;
                        stmt.gpuForNeedsStepParam[axis] = true;
                    }
                }

                i64 endConstVal = 0;
                if(validCond && initKnown && stepConstVal > 0
                    && TryEvaluateExprConstant(condExpr->rhs, m_symbols, 0u, nullptr, endConstVal)
                    && endConstVal > initConstVal)
                {
                    const u64 distance = static_cast<u64>(endConstVal) - static_cast<u64>(initConstVal);
                    const u64 lastTrip = (distance - static_cast<u64>(!stmt.gpuForInclusiveBound[axis])) / static_cast<u64>(stepConstVal);
                    if(lastTrip >= Limit<u32>::s_Max){
                        reportError(errors, condExpr->rhs->span, "'gpu_for' iteration count exceeds 32 bits on this axis");
                        ok = false;
                    }
                }

                ScopedVarInfo idxVar;
                idxVar.name = idxName;
                idxVar.type = idxTypeRef;
                idxVar.inferredTypeName = idxBase;
                idxVar.isConst = true;
                gpuScope.push_back(idxVar);
            }
        }

        Array<u32, 3u> resolvedGpuForDims{ 1u, 1u, 1u };
        b8 hasResolvedGpuForDims = false;
        if(stmt.hasGpuNumThreads){
            if(!validateThreadgroupDimensions(stmt.gpuNumThreadExprs, stmt.span, errors, ownerClass, &method, &resolvedGpuForDims, &hasResolvedGpuForDims))
                ok = false;
        }
        if(stmt.gpuHasWaveSize){
            if(!validateWaveSizeAttribute(stmt.gpuWaveSizeExpr, stmt.span, stmt.gpuWaveSize, errors))
                ok = false;
        }

        if(stmt.hasGpuCpuThreshold && stmt.gpuCpuThresholdExpr){
            if(stmt.gpuCpuThresholdParallel)
                method.usesTaskScope = true;
            Expr* const threshExpr = stmt.gpuCpuThresholdExpr;
            if(threshExpr->kind == ExprKind::Identifier
                && ownerClass
                && !FindScopedVar(scope, threshExpr->text)
                && SymbolTable::FindClassField(*ownerClass, threshExpr->text))
            {
                threshExpr->kind = ExprKind::ThisMember;
            }
            if(!checkExpr(ownerClass, scope, false, method, *threshExpr, errors))
                ok = false;
            const MStringView threshBase = inferExprBaseType(ownerClass, &method, *threshExpr, scope);
            if(!threshBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(threshBase)){
                reportError(errors, threshExpr->span, "'[cpu_threshold(...)]' value must be an integer scalar");
                ok = false;
            }
        }

        MVector<__hidden_adhd_adhd_stmt::GpuForCaptureInfo> captures(m_arena);
        MVector<__hidden_adhd_adhd_stmt::GpuForCapturedMethodInfo> capturedMethods(m_arena);
        __hidden_adhd_adhd_stmt::GpuForCaptureCollector collector(
            m_arena,
            *this,
            m_symbols,
            ownerClass,
            method,
            isThisConstInScope(method, scope),
            scope,
            Span<const MStringView>(axisNames.data(), axisNames.size()),
            captures,
            capturedMethods
        );
        for(const MStringView ign : rangeIdxIgnoredNames)
            collector.addIgnoredLocalName(ign);
        collector.scanStmtList(stmt.statements);
        collector.finalizeWriteOnly();
        b8 hasCustomStartOrStep = false;
        for(u8 a = 0u; a < dim; ++a){
            if(stmt.gpuForNeedsStartParam[a] || stmt.gpuForNeedsStepParam[a]){
                hasCustomStartOrStep = true;
                break;
            }
        }
        const auto extractTargetPath = [&](const Expr* const targetExpr, const ScopedVarInfo*& outOuter, const FieldDecl*& outField, MVector<MStringView>& outChain) -> b8{
            outOuter = nullptr;
            outField = nullptr;
            outChain.clear();
            const Expr* cur = targetExpr;
            MVector<MStringView> revChain(m_arena);
            while(cur && cur->kind == ExprKind::MemberAccess && cur->lhs){
                revChain.push_back(cur->text);
                cur = cur->lhs;
            }
            if(!cur)
                return false;
            if(cur->kind == ExprKind::Identifier)
                outOuter = FindScopedVar(scope, cur->text);
            else if(cur->kind == ExprKind::ThisMember && ownerClass && !cur->text.empty())
                outField = SymbolTable::FindClassField(*ownerClass, cur->text);
            if(!outOuter && !outField)
                return false;
            for(usize ci = revChain.size(); ci > 0u; --ci)
                outChain.push_back(revChain[ci - 1u]);
            return true;
        };
        const auto matchesTargetPath = [&](const Expr* const targetExpr, const __hidden_adhd_adhd_stmt::GpuForCaptureInfo& cap) -> b8{
            const ScopedVarInfo* tOuter = nullptr;
            const FieldDecl* tField = nullptr;
            MVector<MStringView> tChain(m_arena);
            if(!extractTargetPath(targetExpr, tOuter, tField, tChain))
                return false;
            const b8 sameRoot = (tOuter && cap.outerVar && cap.outerVar->name == tOuter->name)
                || (tField && cap.ownerField == tField);
            if(!sameRoot || tChain.size() != cap.memberChain.size())
                return false;
            for(usize ci = 0u; ci < tChain.size(); ++ci){
                if(tChain[ci] != cap.memberChain[ci])
                    return false;
            }
            return true;
        };
        for(__hidden_adhd_adhd_stmt::GpuForCaptureInfo& cap : captures){
            if(cap.writeOnlyKind == GpuForWriteOnlyKind::None)
                continue;
            if(stmt.gpuForIsIndirect || hasCustomStartOrStep || dim != 1u){
                cap.writeOnlyKind = GpuForWriteOnlyKind::None;
                continue;
            }
            if(stmt.gpuForIsRange){
                if(!stmt.gpuForRangeExpr || !matchesTargetPath(stmt.gpuForRangeExpr, cap))
                    cap.writeOnlyKind = GpuForWriteOnlyKind::None;
                continue;
            }
            const Expr* const cnt = stmt.gpuForCounts[0];
            const b8 isSizeCall = cnt
                && cnt->kind == ExprKind::Call
                && cnt->arguments.empty()
                && cnt->lhs
                && cnt->lhs->kind == ExprKind::MemberAccess
                && cnt->lhs->text == "size"
                && cnt->lhs->lhs
                && matchesTargetPath(cnt->lhs->lhs, cap);
            if(!isSizeCall)
                cap.needsIndexedExtentCheck = true;
        }
        if(collector.sawThisCapture){
            reportError(errors, collector.firstThisSpan, "'gpu_for' does not support capturing this member or method on 'this'");
            ok = false;
        }
        if(collector.sawNonConstMethodCall){
            reportError(errors, collector.nonConstMethodSpan, "cannot call non-'const' method on 'this' inside a 'const' method");
            ok = false;
        }
        if(collector.sawUnsupportedTemplateCall){
            reportError(errors, collector.unsupportedTemplateCallSpan, "'this.<method><...>(...)' inside 'gpu_for' requires a templated class method");
            ok = false;
        }
        if(collector.capturesWholeThis){
            if(!ownerClass){
                reportError(errors, collector.firstWholeThisSpan, "cannot capture 'this' inside 'gpu_for' outside a class method");
                ok = false;
            }
            else if(collector.wholeThisMutated){
                reportError(errors, collector.firstWholeThisSpan, "cannot mutate 'this' as a whole value inside 'gpu_for'; mutate individual fields instead");
                ok = false;
            }
        }

        const u32 localSeq = m_gpuForCounter++;
        const u32 overloadIndex = ShaderMetadataExtractor::ComputeCallableOverloadIndex(*m_activeUnit, ownerClass, method);
        const u32 helperUniqueId = m_gpuForHelperCounter++;
        MethodDecl* kernel = AllocateAstNode<MethodDecl>(m_arena);
        const MString kernelNameStr = ShaderMetadataExtractor::FormatGpuForKernelName(
            m_arena,
            ownerClass ? ownerClass->name : MStringView{},
            method.name,
            localSeq,
            overloadIndex
        );
        kernel->name = InternArenaString(m_arena, MStringView(kernelNameStr.data(), kernelNameStr.size()));
        kernel->span = stmt.span;
        kernel->importedSourceFile = method.importedSourceFile;
        kernel->hasBody = true;
        kernel->isGpuKernel = true;
        kernel->isGpuForKernel = true;
        kernel->gpuForOwner = &method;
        kernel->cppNamespace = method.cppNamespace;
        kernel->isImported = method.isImported;
        kernel->hasShaderOpt = stmt.hasShaderOpt;
        if(ownerClass)
            kernel->templateParams = ownerClass->templateParams;
        for(const TemplateParamDecl& tp : method.templateParams)
            kernel->templateParams.push_back(tp);
        kernel->noParamSpill = stmt.noParamSpill;
        kernel->gpuKernelDim = dim;
        kernel->shaderStage = "compute";
        kernel->hasNumThreads = true;
        kernel->numThreads = stmt.gpuNumThreads;
        kernel->resolvedNumThreads = resolvedGpuForDims;
        kernel->hasResolvedNumThreads = hasResolvedGpuForDims;
        kernel->numThreadExprs = stmt.gpuNumThreadExprs;
        kernel->hasWaveSize = stmt.gpuHasWaveSize;
        kernel->waveSizeText = stmt.gpuWaveSizeText;
        kernel->waveSizeExpr = stmt.gpuWaveSizeExpr;
        kernel->waveSize = stmt.gpuWaveSize;
        if(stmt.hasShaderOpt)
            kernel->shaderOptLevel = stmt.shaderOptLevel;
        kernel->shaderDefines.reserve(stmt.shaderDefines.size());
        for(const ShaderDefineAxis& ax : stmt.shaderDefines)
            kernel->shaderDefines.push_back(ax);
        if(stmt.gpuShaderVariantExpr){
            if(stmt.gpuShaderVariantExpr->kind == ExprKind::Identifier
                && ownerClass
                && !FindScopedVar(scope, stmt.gpuShaderVariantExpr->text)
                && SymbolTable::FindClassField(*ownerClass, stmt.gpuShaderVariantExpr->text))
            {
                stmt.gpuShaderVariantExpr->kind = ExprKind::ThisMember;
            }
            if(!checkExpr(ownerClass, scope, false, method, *stmt.gpuShaderVariantExpr, errors))
                ok = false;
            const MStringView varBase = inferExprBaseType(ownerClass, &method, *stmt.gpuShaderVariantExpr, scope);
            if(!varBase.empty() && varBase != "StringView" && varBase != "String"){
                reportError(errors, stmt.gpuShaderVariantExpr->span, "'[shader_variant(...)]' argument must be a 'StringView' or 'String'");
                ok = false;
            }
        }
        else{
            for(const ShaderDefineAxis& ax : stmt.shaderDefines){
                if(ax.values.size() > 1u){
                    reportError(errors, stmt.span, "'gpu_for' with multi-value '[shader_define(...)]' axes requires '[shader_variant(...)]'");
                    ok = false;
                    break;
                }
            }
        }
        kernel->isGpuReachable = true;
        kernel->isGpuOnly = true;
        kernel->returnType = AllocateAstNode<TypeRef>(m_arena);
        kernel->returnType->name = BuiltinTypeSemantics::VoidTypeName();
        kernel->returnType->span = stmt.span;

        stmt.arguments.clear();
        stmt.gpuForArgAdaptKind.clear();
        stmt.gpuForArgWriteOnly.clear();
        stmt.gpuForArgVecLanes.clear();
        stmt.gpuForRangeArgMerged = false;

        if(stmt.gpuForIsRange && stmt.gpuForRangeExpr){
            const ScopedVarInfo* rOuter = nullptr;
            const FieldDecl* rOwnerField = nullptr;
            MVector<MStringView> rMemberChain(m_arena);
            if(extractTargetPath(stmt.gpuForRangeExpr, rOuter, rOwnerField, rMemberChain)){
                for(__hidden_adhd_adhd_stmt::GpuForCaptureInfo& cap : captures){
                    const b8 sameTarget = ((rOuter && cap.outerVar && cap.outerVar->name == rOuter->name)
                        || (rOwnerField && cap.ownerField == rOwnerField))
                        && rMemberChain.size() == cap.memberChain.size();
                    if(!sameTarget)
                        continue;
                    b8 chainMatch = true;
                    for(usize ci = 0u; ci < rMemberChain.size(); ++ci){
                        if(rMemberChain[ci] != cap.memberChain[ci]){
                            chainMatch = false;
                            break;
                        }
                    }
                    if(!chainMatch)
                        continue;
                    stmt.gpuForRangeArgMerged = true;
                    const b8 elemMut = (stmt.gpuForRangeElemMode != ParamPassingMode::In);
                    cap.mutated |= elemMut;
                    if(stmt.gpuForRangeElemMode == ParamPassingMode::Mut){
                        cap.hasRead = true;
                        cap.writeOnlyKind = GpuForWriteOnlyKind::None;
                    }
                    else if(stmt.gpuForRangeElemMode == ParamPassingMode::Out && !cap.hasRead){
                        cap.writeOnlyKind = GpuForWriteOnlyKind::FullStatic;
                        cap.needsIndexedExtentCheck = false;
                    }
                    auto renameRangeBufExpr = [&](const auto& selfExpr, const auto& selfStmt, Expr* e) -> void{
                        if(!e) return;
                        if(e->kind == ExprKind::Identifier && e->text == rangeBufPlaceholderName){
                            e->text = cap.rewrittenName;
                            return;
                        }
                        selfExpr(selfExpr, selfStmt, e->lhs);
                        selfExpr(selfExpr, selfStmt, e->rhs);
                        for(Expr* a : e->arguments) selfExpr(selfExpr, selfStmt, a);
                        if(e->kind == ExprKind::Lambda) selfStmt(selfStmt, e->lambdaBody);
                    };
                    auto renameRangeBufStmt = [&](const auto& selfStmt, const Span<Stmt* const> stmts) -> void{
                        for(Stmt* s : stmts){
                            if(!s) continue;
                            if(s->initStmt) selfStmt(selfStmt, Span<Stmt* const>(&s->initStmt, 1u));
                            renameRangeBufExpr(renameRangeBufExpr, selfStmt, s->expr);
                            renameRangeBufExpr(renameRangeBufExpr, selfStmt, s->condition);
                            renameRangeBufExpr(renameRangeBufExpr, selfStmt, s->stepExpr);
                            for(Expr* a : s->arguments) renameRangeBufExpr(renameRangeBufExpr, selfStmt, a);
                            selfStmt(selfStmt, s->statements);
                            selfStmt(selfStmt, s->elseStatements);
                            for(SwitchCase& sc : s->switchCases){
                                renameRangeBufExpr(renameRangeBufExpr, selfStmt, sc.matchExpr);
                                selfStmt(selfStmt, sc.statements);
                            }
                        }
                    };
                    renameRangeBufStmt(renameRangeBufStmt, Span<Stmt* const>(stmt.statements.data(), stmt.statements.size()));
                    break;
                }
            }
        }

        b8 sawNonDualHandleCapture = false;
        MVector<ParamDecl> capturedFieldParams(m_arena);
        ParamDecl bareThisParam;
        b8 hasBareThisParam = false;

        if(collector.capturesWholeThis && ownerClass){
            TypeRef* thisType = AllocateAstNode<TypeRef>(m_arena);
            thisType->name = ownerClass->name;
            thisType->span = stmt.span;
            for(const TemplateParamDecl& tp : ownerClass->templateParams){
                TypeRef* tpRef = AllocateAstNode<TypeRef>(m_arena);
                tpRef->name = tp.name;
                tpRef->span = stmt.span;
                TypeArg targ;
                targ.type = tpRef;
                thisType->templateArgs.push_back(targ);
            }
            MStringView thisErr;
            if(kernel->templateParams.empty() && !GpuPartitionAnalyzer::IsValidGpuKernelParam(*thisType, ParamPassingMode::In, m_symbols, thisErr)){
                reportError(errors, collector.firstWholeThisSpan, thisErr);
                ok = false;
            }
            if(GpuPartitionAnalyzer::ContainsGpuHandleField(*thisType, m_symbols, false))
                sawNonDualHandleCapture = true;

            bareThisParam.mode = ParamPassingMode::In;
            bareThisParam.type = thisType;
            bareThisParam.name = "__adhd_this";
            bareThisParam.span = stmt.span;
            kernel->params.push_back(bareThisParam);
            hasBareThisParam = true;

            ScopedVarInfo tvar;
            tvar.name = bareThisParam.name;
            tvar.type = thisType;
            tvar.inferredTypeName = ownerClass->name;
            tvar.mode = ParamPassingMode::In;
            tvar.isConst = true;
            tvar.isParam = true;
            gpuScope.push_back(tvar);

            Expr* passThis = AllocateAstNode<Expr>(m_arena);
            passThis->kind = ExprKind::ThisMember;
            passThis->text = MStringView{};
            passThis->span = stmt.span;
            if(!checkExpr(ownerClass, scope, false, method, *passThis, errors))
                ok = false;
            stmt.arguments.push_back(passThis);
            stmt.gpuForArgAdaptKind.push_back(GpuForArgAdaptKind::BareThisValue);
            stmt.gpuForArgWriteOnly.push_back(0u);
            stmt.gpuForArgVecLanes.push_back(0u);
        }

        const auto resolveMemberChainType = [&](const TypeRef* rootType, b8& inOutReadOnly, const Span<const MStringView> chain) -> const TypeRef*{
            const TypeRef* curType = rootType;
            for(const MStringView memName : chain){
                if(!curType)
                    return nullptr;
                const TypeRef* unw = m_symbols.unwrapTypeAlias(curType);
                const MStringView clsName = m_symbols.resolveBaseTypeName(unw ? unw->name : curType->name);
                const ClassDecl* cls = m_symbols.findClass(clsName);
                if(!cls)
                    return nullptr;
                const FieldDecl* f = SymbolTable::FindClassField(*cls, memName);
                if(!f || !f->type)
                    return nullptr;
                if(f->isConst)
                    inOutReadOnly = true;
                curType = cls->templateParams.empty()
                    ? f->type
                    : m_symbols.substituteTypeParams(f->type, cls->templateParams, unw);
            }
            return curType;
        };

        for(__hidden_adhd_adhd_stmt::GpuForCaptureInfo& cap : captures){
            if(!cap.outerVar && !cap.ownerField)
                continue;

            const TypeRef* rawCapType = nullptr;
            MStringView capBase;
            b8 outerReadOnly = false;
            if(cap.outerVar){
                capBase = resolveScopedVarBaseType(*cap.outerVar);
                rawCapType = cap.outerVar->type;
                outerReadOnly = (cap.outerVar->isConst || cap.outerVar->mode == ParamPassingMode::In);
            }
            else{
                rawCapType = cap.ownerField->type;
                if(rawCapType){
                    const TypeRef* fu = m_symbols.unwrapTypeAlias(rawCapType);
                    capBase = m_symbols.resolveBaseTypeName(fu ? fu->name : rawCapType->name);
                }
                const ParamPassingMode::Enum fieldRefMode = m_symbols.resolveRefMode(rawCapType);
                if(fieldRefMode != ParamPassingMode::None)
                    outerReadOnly = (fieldRefMode == ParamPassingMode::In);
                else
                    outerReadOnly = isThisConstInScope(method, scope);
                if(cap.ownerField->isConst)
                    outerReadOnly = true;
            }

            if(!cap.memberChain.empty() && rawCapType){
                rawCapType = resolveMemberChainType(rawCapType, outerReadOnly, Span<const MStringView>(cap.memberChain.data(), cap.memberChain.size()));
                if(rawCapType){
                    const TypeRef* cu = m_symbols.unwrapTypeAlias(rawCapType);
                    capBase = m_symbols.resolveBaseTypeName(cu ? cu->name : rawCapType->name);
                }
            }

            if(!rawCapType && !capBase.empty()){
                TypeRef* synthRawCapType = AllocateAstNode<TypeRef>(m_arena);
                synthRawCapType->name = capBase;
                synthRawCapType->span = stmt.span;
                rawCapType = synthRawCapType;
            }
            if(!rawCapType){
                reportError(errors, stmt.span, "cannot deduce captured variable type in 'gpu_for'");
                ok = false;
                continue;
            }

            const TypeRef* capUnwrapped = m_symbols.unwrapTypeAlias(rawCapType);
            const MStringView effCapBase = capUnwrapped ? m_symbols.resolveBaseTypeName(capUnwrapped->name) : capBase;
            const b8 isDualSpan = BuiltinTypeSemantics::IsGpuDualSpanTypeName(effCapBase);
            const b8 isOwnedDualSpan = BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(effCapBase);
            const b8 isDualBuffer = BuiltinTypeSemantics::IsGpuDualBufferTypeName(effCapBase);
            const b8 isDualRaw = BuiltinTypeSemantics::IsGpuDualRawBufferTypeName(effCapBase);
            const b8 isOwnedDualRaw = BuiltinTypeSemantics::IsGpuOwnedDualRawBufferTypeName(effCapBase);
            const b8 isOwnedDualTex2D = BuiltinTypeSemantics::IsGpuOwnedDualTexture2DTypeName(effCapBase);
            const b8 isOwnedDualTex3D = BuiltinTypeSemantics::IsGpuOwnedDualTexture3DTypeName(effCapBase);
            const b8 isOwnedDualTex2DArray = BuiltinTypeSemantics::IsGpuOwnedDualTexture2DArrayTypeName(effCapBase);
            const b8 isOwnedDualTexCube = BuiltinTypeSemantics::IsGpuOwnedDualTextureCubeTypeName(effCapBase);
            const b8 isDualTexCube = BuiltinTypeSemantics::IsGpuDualTextureCubeTypeName(effCapBase);
            const b8 isDualAccel = BuiltinTypeSemantics::IsGpuDualAccelStructTypeName(effCapBase);
            const b8 isOwnedDualTex = isOwnedDualTex2D || isOwnedDualTex3D || isOwnedDualTex2DArray || isOwnedDualTexCube;
            const b8 hasGpuHandleCapture = capUnwrapped && GpuPartitionAnalyzer::ContainsGpuHandleField(*capUnwrapped, m_symbols, false);
            const b8 isHostContainer = !hasGpuHandleCapture
                && (effCapBase == "Span" || effCapBase == "Vector" || effCapBase == "Array" || effCapBase == "FixedVector");
            const b8 isAutoStageHostSpan = !cap.mutated && isHostContainer;
            const b8 isAutoStageWriteBackSpan = cap.mutated && isHostContainer;
            const b8 isWriteBackScalar = cap.mutated
                && !hasGpuHandleCapture
                && !isDualSpan
                && !isOwnedDualSpan
                && !isDualBuffer
                && !isDualRaw
                && !isOwnedDualRaw
                && !isOwnedDualTex
                && !isDualTexCube
                && !isDualAccel
                && !isHostContainer;

            TypeRef* kernelParamType = nullptr;
            MStringView kernelParamBase = effCapBase;
            u8 adaptKind = GpuForArgAdaptKind::None;
            if(isDualSpan || isOwnedDualSpan){
                if(!capUnwrapped || capUnwrapped->templateArgs.size() != 1u || !capUnwrapped->templateArgs[0].type){
                    reportError(errors, stmt.span, isOwnedDualSpan ? "'GpuOwnedDualBuffer<T>' requires exactly 1 element type argument" : "'GpuDualSpan<T>' requires exactly 1 element type argument");
                    ok = false;
                    continue;
                }
                TypeRef* unwrappedGpuSpan = AllocateAstNode<TypeRef>(m_arena);
                unwrappedGpuSpan->name = "GpuSpan";
                unwrappedGpuSpan->span = stmt.span;
                unwrappedGpuSpan->templateArgs.push_back(capUnwrapped->templateArgs[0]);
                kernelParamType = unwrappedGpuSpan;
                kernelParamBase = "GpuSpan";
                if(isOwnedDualSpan)
                    adaptKind = cap.mutated ? GpuForArgAdaptKind::OwnedDualSpanWrite : GpuForArgAdaptKind::OwnedDualSpanRead;
                else
                    adaptKind = GpuForArgAdaptKind::DualSpan;
            }
            else if(isDualBuffer){
                if(!capUnwrapped || capUnwrapped->templateArgs.size() != 1u || !capUnwrapped->templateArgs[0].type){
                    reportError(errors, stmt.span, "'GpuDualBuffer<T>' requires exactly 1 element type argument");
                    ok = false;
                    continue;
                }
                TypeRef* unwrappedGpuBuf = AllocateAstNode<TypeRef>(m_arena);
                unwrappedGpuBuf->name = "GpuBuffer";
                unwrappedGpuBuf->span = stmt.span;
                unwrappedGpuBuf->templateArgs.push_back(capUnwrapped->templateArgs[0]);
                kernelParamType = unwrappedGpuBuf;
                kernelParamBase = "GpuBuffer";
                adaptKind = GpuForArgAdaptKind::DualBuffer;
            }
            else if(isDualRaw || isOwnedDualRaw){
                TypeRef* unwrappedRaw = AllocateAstNode<TypeRef>(m_arena);
                unwrappedRaw->name = cap.mutated ? MStringView("GpuRWRawBuffer") : MStringView("GpuRawBuffer");
                unwrappedRaw->span = stmt.span;
                kernelParamType = unwrappedRaw;
                kernelParamBase = unwrappedRaw->name;
                if(isOwnedDualRaw)
                    adaptKind = cap.mutated ? GpuForArgAdaptKind::OwnedDualRawWrite : GpuForArgAdaptKind::OwnedDualRawRead;
                else
                    adaptKind = cap.mutated ? GpuForArgAdaptKind::DualRawWrite : GpuForArgAdaptKind::DualRawRead;
            }
            else if(isOwnedDualTex){
                if(!capUnwrapped || capUnwrapped->templateArgs.size() != 1u || !capUnwrapped->templateArgs[0].type){
                    reportError(errors, stmt.span, "dual owned texture requires exactly 1 texel type argument");
                    ok = false;
                    continue;
                }
                if(isOwnedDualTexCube && cap.mutated){
                    reportError(errors, stmt.span, "cannot mutate 'GpuOwnedDualTextureCube<T>'; cube textures are read-only inside 'gpu_for'");
                    ok = false;
                }
                MStringView targetTexName = cap.mutated ? MStringView("GpuRWTexture2D") : MStringView("GpuTexture2D");
                if(isOwnedDualTex3D)
                    targetTexName = cap.mutated ? MStringView("GpuRWTexture3D") : MStringView("GpuTexture3D");
                else if(isOwnedDualTex2DArray)
                    targetTexName = cap.mutated ? MStringView("GpuRWTexture2DArray") : MStringView("GpuTexture2DArray");
                else if(isOwnedDualTexCube)
                    targetTexName = "GpuTextureCube";
                TypeRef* unwrappedTex = AllocateAstNode<TypeRef>(m_arena);
                unwrappedTex->name = targetTexName;
                unwrappedTex->span = stmt.span;
                unwrappedTex->templateArgs.push_back(capUnwrapped->templateArgs[0]);
                kernelParamType = unwrappedTex;
                kernelParamBase = targetTexName;
                adaptKind = (cap.mutated && !isOwnedDualTexCube)
                    ? GpuForArgAdaptKind::OwnedDualTextureWrite
                    : GpuForArgAdaptKind::OwnedDualTextureRead;
            }
            else if(isDualTexCube){
                if(!capUnwrapped || capUnwrapped->templateArgs.size() != 1u || !capUnwrapped->templateArgs[0].type){
                    reportError(errors, stmt.span, "'GpuDualTextureCube<T>' requires exactly 1 texel type argument");
                    ok = false;
                    continue;
                }
                TypeRef* unwrappedCube = AllocateAstNode<TypeRef>(m_arena);
                unwrappedCube->name = "GpuTextureCube";
                unwrappedCube->span = stmt.span;
                unwrappedCube->templateArgs.push_back(capUnwrapped->templateArgs[0]);
                kernelParamType = unwrappedCube;
                kernelParamBase = "GpuTextureCube";
                adaptKind = GpuForArgAdaptKind::DualTextureCube;
            }
            else if(isDualAccel){
                TypeRef* unwrappedAccel = AllocateAstNode<TypeRef>(m_arena);
                unwrappedAccel->name = "GpuAccelStruct";
                unwrappedAccel->span = stmt.span;
                kernelParamType = unwrappedAccel;
                kernelParamBase = "GpuAccelStruct";
                adaptKind = GpuForArgAdaptKind::DualAccelStruct;
            }
            else if(isAutoStageHostSpan || isAutoStageWriteBackSpan){
                if(!capUnwrapped || capUnwrapped->templateArgs.empty() || !capUnwrapped->templateArgs[0].type){
                    reportError(errors, stmt.span, "captured host container requires an element type argument");
                    ok = false;
                    continue;
                }
                TypeRef* unwrappedGpuSpan = AllocateAstNode<TypeRef>(m_arena);
                unwrappedGpuSpan->name = "GpuSpan";
                unwrappedGpuSpan->span = stmt.span;
                unwrappedGpuSpan->templateArgs.push_back(capUnwrapped->templateArgs[0]);
                kernelParamType = unwrappedGpuSpan;
                kernelParamBase = "GpuSpan";
                adaptKind = isAutoStageWriteBackSpan ? GpuForArgAdaptKind::AutoStageWriteBackSpan : GpuForArgAdaptKind::AutoStageSpan;
            }
            else if(isWriteBackScalar){
                u8 vecLanes = 0u;
                MStringView vecLaneBase;
                const b8 isVectorRed = __hidden_adhd_adhd_stmt::TryResolveVectorReductionInfo(effCapBase, vecLanes, vecLaneBase);
                const b8 isBoolRed = (effCapBase == "b8");

                TypeRef* elemType = nullptr;
                if(isBoolRed){
                    elemType = AllocateAstNode<TypeRef>(m_arena);
                    elemType->name = BuiltinTypeSemantics::UInt32ScalarTypeName();
                    elemType->span = stmt.span;
                    adaptKind = GpuForArgAdaptKind::WriteBackBool;
                }
                else if(isVectorRed){
                    elemType = AllocateAstNode<TypeRef>(m_arena);
                    elemType->name = vecLaneBase;
                    elemType->span = stmt.span;
                    cap.vectorLanes = vecLanes;
                    cap.vectorLaneBase = vecLaneBase;
                    adaptKind = GpuForArgAdaptKind::WriteBackVector;
                }
                else{
                    elemType = CloneTypeRef(m_arena, rawCapType);
                    if(elemType)
                        elemType->refMode = ParamPassingMode::None;
                    adaptKind = GpuForArgAdaptKind::WriteBackScalar;
                }
                TypeRef* unwrappedGpuSpan = AllocateAstNode<TypeRef>(m_arena);
                unwrappedGpuSpan->name = "GpuSpan";
                unwrappedGpuSpan->span = stmt.span;
                TypeArg elemArg;
                elemArg.type = elemType;
                unwrappedGpuSpan->templateArgs.push_back(elemArg);
                kernelParamType = unwrappedGpuSpan;
                kernelParamBase = "GpuSpan";

                MString sBufName("__adhd_scalar_", m_arena);
                sBufName.append(cap.rewrittenName.data(), cap.rewrittenName.size());
                cap.scalarBufName = InternArenaString(m_arena, MStringView(sBufName.data(), sBufName.size()));
                cap.isPureReduction = !cap.mutatedInHelper
                    && !cap.hasNonReductionMutation
                    && !cap.readOutsideReduction
                    && cap.hasAnyReductionOp
                    && cap.reductionKind != __hidden_adhd_adhd_stmt::GpuForReductionKind::None
                    && __hidden_adhd_adhd_stmt::IsAtomicReductionSupported(effCapBase, cap.reductionKind);
                if(isVectorRed && !cap.isPureReduction){
                    reportError(errors, stmt.span, "vector reductions inside 'gpu_for' cannot read or non-atomically assign the reduced vector; accumulate into a local vector first");
                    ok = false;
                }
                if(isBoolRed && !cap.isPureReduction){
                    reportError(errors, stmt.span, "boolean reductions inside 'gpu_for' must be pure '||' or '&&' reductions without reading or non-atomically assigning the flag");
                    ok = false;
                }
            }
            else{
                kernelParamType = CloneTypeRef(m_arena, rawCapType);
            }

            ParamPassingMode::Enum capMode = ParamPassingMode::In;
            const GpuHandleKind::Enum capHandleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(kernelParamBase);
            const b8 hasWritableHandle = BuiltinTypeSemantics::IsGpuWritableHandleKind(capHandleKind)
                || (capHandleKind == GpuHandleKind::None && kernelParamType && GpuPartitionAnalyzer::ContainsGpuHandleField(*kernelParamType, m_symbols, true));
            if(hasWritableHandle){
                if(cap.mutated){
                    if(outerReadOnly){
                        reportError(errors, stmt.span, "cannot mutate read-only captured variable inside 'gpu_for'");
                        ok = false;
                    }
                    else{
                        capMode = ParamPassingMode::Mut;
                    }
                }
            }
            else if(cap.mutated){
                reportError(errors, stmt.span, "'gpu_for' cannot mutate read-only GPU handle");
                ok = false;
            }

            const b8 isCpuThresholdCompatibleSampler = (capHandleKind == GpuHandleKind::Sampler || capHandleKind == GpuHandleKind::SamplerComparison);
            if(!isDualSpan
                && !isOwnedDualSpan
                && !isDualBuffer
                && !isDualRaw
                && !isOwnedDualRaw
                && !isOwnedDualTex
                && !isDualTexCube
                && !isDualAccel
                && !isHostContainer
                && !isWriteBackScalar
                && !isCpuThresholdCompatibleSampler
                && (capHandleKind != GpuHandleKind::None || GpuPartitionAnalyzer::ContainsGpuHandleField(*kernelParamType, m_symbols, false)))
            {
                sawNonDualHandleCapture = true;
            }

            MStringView paramErr;
            if(kernel->templateParams.empty() && !GpuPartitionAnalyzer::IsValidGpuKernelParam(*kernelParamType, capMode, m_symbols, paramErr)){
                reportError(errors, stmt.span, paramErr);
                ok = false;
            }

            const MStringView paramName = isWriteBackScalar ? cap.scalarBufName : cap.rewrittenName;
            ParamDecl kp;
            kp.mode = capMode;
            kp.type = kernelParamType;
            kp.name = paramName;
            kp.span = stmt.span;
            kernel->params.push_back(kp);

            if(cap.ownerField)
                capturedFieldParams.push_back(kp);

            ScopedVarInfo gvar;
            gvar.name = paramName;
            gvar.type = kernelParamType;
            gvar.inferredTypeName = kernelParamBase;
            gvar.mode = capMode;
            gvar.isConst = (capMode == ParamPassingMode::In);
            gvar.isParam = true;
            gpuScope.push_back(gvar);

            Expr* passArg = AllocateAstNode<Expr>(m_arena);
            passArg->kind = cap.ownerField ? ExprKind::ThisMember : ExprKind::Identifier;
            passArg->text = cap.ownerField ? cap.ownerField->name : cap.outerVar->name;
            passArg->span = stmt.span;
            for(const MStringView memName : cap.memberChain){
                Expr* mem = AllocateAstNode<Expr>(m_arena);
                mem->kind = ExprKind::MemberAccess;
                mem->lhs = passArg;
                mem->text = memName;
                mem->span = stmt.span;
                passArg = mem;
            }
            passArg->isMutArg = (capMode == ParamPassingMode::Mut);
            if(!checkExpr(ownerClass, scope, passArg->isMutArg, method, *passArg, errors))
                ok = false;
            stmt.arguments.push_back(passArg);
            stmt.gpuForArgAdaptKind.push_back(adaptKind);
            if(cap.writeOnlyKind == GpuForWriteOnlyKind::FullStatic && cap.needsIndexedExtentCheck){
                b8 provenFull = false;
                if(isHostContainer && effCapBase == "Array" && capUnwrapped && capUnwrapped->templateArgs.size() >= 2u
                    && capUnwrapped->templateArgs[1].constantExpr && stmt.gpuForCounts[0])
                {
                    i64 arrCountVal = 0;
                    i64 loopCountVal = 0;
                    if(TryEvaluateExprConstant(capUnwrapped->templateArgs[1].constantExpr, m_symbols, 0u, nullptr, arrCountVal)
                        && TryEvaluateExprConstant(stmt.gpuForCounts[0], m_symbols, 0u, nullptr, loopCountVal)
                        && arrCountVal > 0
                        && loopCountVal >= 0)
                    {
                        const u64 writtenCount = static_cast<u64>(loopCountVal) + static_cast<u64>(stmt.gpuForInclusiveBound[0]);
                        if(writtenCount >= static_cast<u64>(arrCountVal))
                            provenFull = true;
                    }
                }
                if(!provenFull){
                    cap.writeOnlyKind = (isHostContainer || isOwnedDualSpan)
                        ? static_cast<u8>(GpuForWriteOnlyKind::CheckExtent1D)
                        : static_cast<u8>(GpuForWriteOnlyKind::None);
                }
            }
            stmt.gpuForArgWriteOnly.push_back(cap.writeOnlyKind);
            stmt.gpuForArgVecLanes.push_back(cap.vectorLanes);
        }

        if(stmt.gpuForIsRange && !stmt.gpuForRangeArgMerged && rangeContainerElemType && stmt.gpuForRangeExpr){
            const b8 rangeMut = (stmt.gpuForRangeElemMode != ParamPassingMode::In);
            const ParamPassingMode::Enum rMode = rangeMut ? ParamPassingMode::Mut : ParamPassingMode::In;
            TypeRef* rangeGpuSpan = AllocateAstNode<TypeRef>(m_arena);
            rangeGpuSpan->name = "GpuSpan";
            rangeGpuSpan->span = stmt.span;
            TypeArg rElemArg;
            rElemArg.type = rangeContainerElemType;
            rangeGpuSpan->templateArgs.push_back(rElemArg);

            MStringView rParamErr;
            if(kernel->templateParams.empty() && !GpuPartitionAnalyzer::IsValidGpuKernelParam(*rangeGpuSpan, rMode, m_symbols, rParamErr)){
                reportError(errors, stmt.span, rParamErr);
                ok = false;
            }

            ParamDecl rkp;
            rkp.mode = rMode;
            rkp.type = rangeGpuSpan;
            rkp.name = rangeBufPlaceholderName;
            rkp.span = stmt.span;
            kernel->params.push_back(rkp);

            ScopedVarInfo rgvar;
            rgvar.name = rangeBufPlaceholderName;
            rgvar.type = rangeGpuSpan;
            rgvar.inferredTypeName = "GpuSpan";
            rgvar.mode = rMode;
            rgvar.isConst = !rangeMut;
            rgvar.isParam = true;
            gpuScope.push_back(rgvar);

            u8 rangeAdaptKind = GpuForArgAdaptKind::None;
            if(BuiltinTypeSemantics::IsGpuDualSpanTypeName(rangeBufBaseName))
                rangeAdaptKind = GpuForArgAdaptKind::DualSpan;
            else if(BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(rangeBufBaseName))
                rangeAdaptKind = rangeMut ? GpuForArgAdaptKind::OwnedDualSpanWrite : GpuForArgAdaptKind::OwnedDualSpanRead;
            else if(rangeBufBaseName == "Span" || rangeBufBaseName == "Vector" || rangeBufBaseName == "Array" || rangeBufBaseName == "FixedVector")
                rangeAdaptKind = rangeMut ? GpuForArgAdaptKind::AutoStageWriteBackSpan : GpuForArgAdaptKind::AutoStageSpan;

            Expr* rangePassExpr = CloneExprAst(m_arena, *stmt.gpuForRangeExpr);
            rangePassExpr->isMutArg = rangeMut;
            if(!checkExpr(ownerClass, scope, rangeMut, method, *rangePassExpr, errors))
                ok = false;
            stmt.arguments.push_back(rangePassExpr);
            stmt.gpuForArgAdaptKind.push_back(rangeAdaptKind);
            stmt.gpuForArgWriteOnly.push_back(stmt.gpuForRangeElemMode == ParamPassingMode::Out ? static_cast<u8>(GpuForWriteOnlyKind::FullStatic) : static_cast<u8>(GpuForWriteOnlyKind::None));
            stmt.gpuForArgVecLanes.push_back(0u);
        }

        if(stmt.hasGpuCpuThreshold && sawNonDualHandleCapture){
            reportError(errors, stmt.span, "'[cpu_threshold(...)]' on 'gpu_for' requires captured GPU resources to use dual handles, auto-staged containers/scalars, or samplers");
            ok = false;
        }

        MVector<const FieldDecl*> capturedFieldDecls(m_arena);
        for(usize ci = 0u; ci < captures.size(); ++ci){
            if(captures[ci].ownerField)
                capturedFieldDecls.push_back(captures[ci].ownerField);
        }

        if(!capturedMethods.empty()){
            b8 closureChanged = true;
            while(closureChanged){
                closureChanged = false;
                for(__hidden_adhd_adhd_stmt::GpuForCapturedMethodInfo& caller : capturedMethods){
                    for(const MethodDecl* calleeDecl : caller.calledMethods){
                        for(const __hidden_adhd_adhd_stmt::GpuForCapturedMethodInfo& callee : capturedMethods){
                            if(callee.method != calleeDecl)
                                continue;
                            if(callee.usesWholeThis && !caller.usesWholeThis){
                                caller.usesWholeThis = true;
                                closureChanged = true;
                            }
                            for(const FieldDecl* rf : callee.referencedFields){
                                b8 hasField = false;
                                for(const FieldDecl* ef : caller.referencedFields){
                                    if(ef == rf){
                                        hasField = true;
                                        break;
                                    }
                                }
                                if(!hasField){
                                    caller.referencedFields.push_back(rf);
                                    closureChanged = true;
                                }
                            }
                        }
                    }
                }
            }
            for(__hidden_adhd_adhd_stmt::GpuForCapturedMethodInfo& info : capturedMethods){
                if(info.usesWholeThis && hasBareThisParam)
                    info.extraFieldParams.push_back(bareThisParam);
                for(usize fi = 0u; fi < capturedFieldDecls.size() && fi < capturedFieldParams.size(); ++fi){
                    const FieldDecl* fd = capturedFieldDecls[fi];
                    b8 needed = false;
                    for(const FieldDecl* rf : info.referencedFields){
                        if(rf == fd){
                            needed = true;
                            break;
                        }
                    }
                    if(needed)
                        info.extraFieldParams.push_back(capturedFieldParams[fi]);
                }
            }
        }

        MVector<MethodDecl*> synthesizedHelpers(m_arena);
        if(!capturedMethods.empty()){
            const auto appendDec = [](MString& dst, usize val){
                char buf[32];
                usize len = 0u;
                do{
                    buf[len++] = static_cast<char>('0' + (val % 10u));
                    val /= 10u;
                }while(val != 0u);
                while(len > 0u)
                    dst.push_back(buf[--len]);
            };

            for(usize mi = 0u; mi < capturedMethods.size(); ++mi){
                MethodDecl* const cm = capturedMethods[mi].method;
                if(!cm)
                    continue;
                cm->isCapturedByGpuFor = true;
                MString helperName("__adhd_gf_m_", m_arena);
                appendDec(helperName, helperUniqueId);
                helperName.push_back('_');
                appendDec(helperName, mi);
                helperName.push_back('_');
                helperName.append(cm->name.data(), cm->name.size());
                const MStringView internedHelper = InternArenaString(m_arena, MStringView(helperName.data(), helperName.size()));
                capturedMethods[mi].rewrittenName = internedHelper;

                MethodDecl* helper = AllocateAstNode<MethodDecl>(m_arena);
                helper->name = internedHelper;
                helper->span = cm->span;
                helper->importedSourceFile = cm->importedSourceFile;
                helper->hasBody = true;
                helper->isGpuReachable = true;
                helper->isGpuOnly = true;
                helper->isSynthesizedGpuHelper = true;
                helper->isInline = true;
                for(const TemplateParamDecl& tp : cm->templateParams)
                    helper->templateParams.push_back(tp);
                if(cm->returnType){
                    helper->returnType = CloneTypeRef(m_arena, cm->returnType);
                }
                else{
                    helper->returnType = AllocateAstNode<TypeRef>(m_arena);
                    helper->returnType->name = BuiltinTypeSemantics::VoidTypeName();
                    helper->returnType->span = cm->span;
                }
                for(const ParamDecl& origParam : cm->params){
                    ParamDecl p = origParam;
                    p.type = CloneTypeRef(m_arena, origParam.type);
                    helper->params.push_back(p);
                }
                for(const ParamDecl& fp : capturedMethods[mi].extraFieldParams)
                    helper->params.push_back(fp);
                for(const Stmt* s : cm->body)
                    helper->body.push_back(s ? CloneStmtAst(m_arena, *s) : nullptr);

                m_symbols.registerFreeFunction(helper);
                synthesizedHelpers.push_back(helper);
                m_synthesizedGpuKernels.push_back(helper);
            }
        }

        Array<MStringView, 3u> startParamNames{};
        Array<MStringView, 3u> stepParamNames{};
        const auto addSyntheticParam = [&](const MStringView prefix, const u8 axis, TypeRef* const axisType, const MStringView axisBase, MStringView& outName){
            MString nameBuf(prefix.data(), prefix.size(), m_arena);
            nameBuf.push_back(static_cast<MChar>('0' + axis));
            outName = InternArenaString(m_arena, MStringView(nameBuf.data(), nameBuf.size()));

            TypeRef* paramType = axisType ? axisType : AllocateAstNode<TypeRef>(m_arena);
            if(!axisType){
                paramType->name = BuiltinTypeSemantics::UInt32ScalarTypeName();
                paramType->span = stmt.span;
            }
            const MStringView paramBase = !axisBase.empty() ? axisBase : BuiltinTypeSemantics::UInt32ScalarTypeName();

            ParamDecl kp;
            kp.mode = ParamPassingMode::In;
            kp.type = paramType;
            kp.name = outName;
            kp.span = stmt.span;
            kernel->params.push_back(kp);

            ScopedVarInfo gvar;
            gvar.name = outName;
            gvar.type = paramType;
            gvar.inferredTypeName = paramBase;
            gvar.mode = ParamPassingMode::In;
            gvar.isConst = true;
            gvar.isParam = true;
            gpuScope.push_back(gvar);
        };
        for(u8 axis = 0u; axis < dim; ++axis){
            stmt.gpuForAxisTypes[axis] = axisIdxTypeRefs[axis];
            if(stmt.gpuForNeedsStartParam[axis] && stmt.gpuForStarts[axis])
                addSyntheticParam("__adhd_start_", axis, axisIdxTypeRefs[axis], axisIdxBases[axis], startParamNames[axis]);
            if(stmt.gpuForNeedsStepParam[axis] && stmt.gpuForSteps[axis])
                addSyntheticParam("__adhd_step_", axis, axisIdxTypeRefs[axis], axisIdxBases[axis], stepParamNames[axis]);
        }

        const b8 isOuterThisConst = isThisConstInScope(method, scope);
        auto rewriteCapturedFieldsInExpr = [&](const auto& self, const auto& stmtWalker, Expr& e, const MethodDecl& curMethod, const Span<const ScopedVarInfo> curScope, const Span<const MStringView> shadowed) -> void{
            if(e.kind == ExprKind::ScopeAccess && !e.scopeChain.empty() && KeywordSemantics::IsThisKeyword(e.scopeChain[0]) && ownerClass){
                e.scopeChain[0] = ownerClass->name;
                return;
            }
            if(e.kind == ExprKind::Call && e.lhs && e.lhs->kind == ExprKind::ThisMember && !e.lhs->text.empty()){
                const usize origArgCount = e.arguments.size();
                MVector<const __hidden_adhd_adhd_stmt::GpuForCapturedMethodInfo*> matchingMethods(m_arena);
                for(const __hidden_adhd_adhd_stmt::GpuForCapturedMethodInfo& cm : capturedMethods){
                    if(!cm.method || cm.method->name != e.lhs->text || !cm.method->acceptsArgCount(origArgCount))
                        continue;
                    if(!e.callTemplateArgs.empty() && cm.method->templateParams.empty())
                        continue;
                    matchingMethods.push_back(&cm);
                }
                const __hidden_adhd_adhd_stmt::GpuForCapturedMethodInfo* matchedMethod = nullptr;
                if(matchingMethods.size() == 1u){
                    matchedMethod = matchingMethods[0];
                }
                else if(matchingMethods.size() > 1u && ownerClass){
                    MVector<MStringView> argTypeNames(m_arena);
                    MVector<u8> argIsMut(m_arena);
                    buildCallArgHints(
                        ownerClass,
                        &curMethod,
                        Span<const Expr* const>(e.arguments.data(), e.arguments.size()),
                        curScope,
                        argTypeNames,
                        argIsMut
                    );
                    const MethodDecl* resolved = m_symbols.findClassMethod(
                        *ownerClass,
                        e.lhs->text,
                        &origArgCount,
                        isOuterThisConst,
                        false,
                        Span<const MStringView>(argTypeNames.data(), argTypeNames.size()),
                        Span<const u8>(argIsMut.data(), argIsMut.size())
                    );
                    for(const __hidden_adhd_adhd_stmt::GpuForCapturedMethodInfo* candidate : matchingMethods){
                        if(candidate->method == resolved){
                            matchedMethod = candidate;
                            break;
                        }
                    }
                    if(!matchedMethod)
                        matchedMethod = matchingMethods[0];
                }
                if(matchedMethod){
                    e.lhs->kind = ExprKind::Identifier;
                    e.lhs->text = matchedMethod->rewrittenName;
                    for(Expr* a : e.arguments){
                        if(a)
                            self(self, stmtWalker, *a, curMethod, curScope, shadowed);
                    }
                    for(const ParamDecl& fp : matchedMethod->extraFieldParams){
                        Expr* extraArg = AllocateAstNode<Expr>(m_arena);
                        extraArg->kind = ExprKind::Identifier;
                        extraArg->text = fp.name;
                        extraArg->span = e.span;
                        extraArg->isMutArg = (fp.mode == ParamPassingMode::Mut);
                        e.arguments.push_back(extraArg);
                    }
                    return;
                }
                if(ownerClass){
                    const MethodDecl* staticCandidate = m_symbols.findClassMethod(
                        *ownerClass,
                        e.lhs->text,
                        &origArgCount,
                        false,
                        false,
                        {},
                        {},
                        true
                    );
                    if(staticCandidate && staticCandidate->isStatic){
                        const MStringView fnName = e.lhs->text;
                        e.lhs->kind = ExprKind::ScopeAccess;
                        e.lhs->text = MStringView{};
                        e.lhs->scopeChain.clear();
                        e.lhs->scopeChain.push_back(ownerClass->name);
                        e.lhs->scopeChain.push_back(fnName);
                        for(Expr* a : e.arguments){
                            if(a)
                                self(self, stmtWalker, *a, curMethod, curScope, shadowed);
                        }
                        return;
                    }
                }
            }
            if(e.kind == ExprKind::MemberAccess){
                MVector<MStringView> revChain(m_arena);
                const Expr* cur = &e;
                while(cur && cur->kind == ExprKind::MemberAccess && !cur->text.empty()){
                    revChain.push_back(cur->text);
                    cur = cur->lhs;
                }
                if(cur && !revChain.empty()){
                    for(const __hidden_adhd_adhd_stmt::GpuForCaptureInfo& cap : captures){
                        if(cap.memberChain.size() != revChain.size())
                            continue;
                        const b8 sameRoot = (cur->kind == ExprKind::Identifier && !ContainsStringView(shadowed, cur->text) && cap.outerVar && cap.outerVar->name == cur->text)
                            || (cur->kind == ExprKind::ThisMember && cap.ownerField && cap.ownerField->name == cur->text);
                        if(!sameRoot)
                            continue;
                        b8 sameChain = true;
                        for(usize ci = 0u; ci < cap.memberChain.size(); ++ci){
                            if(cap.memberChain[ci] != revChain[cap.memberChain.size() - 1u - ci]){
                                sameChain = false;
                                break;
                            }
                        }
                        if(sameChain){
                            e.kind = ExprKind::Identifier;
                            e.text = cap.rewrittenName;
                            e.lhs = nullptr;
                            e.rhs = nullptr;
                            return;
                        }
                    }
                }
            }
            if(e.kind == ExprKind::ThisMember){
                if(e.text.empty()){
                    e.kind = ExprKind::Identifier;
                    e.text = "__adhd_this";
                    return;
                }
                for(const __hidden_adhd_adhd_stmt::GpuForCaptureInfo& cap : captures){
                    if(cap.ownerField && cap.memberChain.empty() && cap.ownerField->name == e.text){
                        e.kind = ExprKind::Identifier;
                        e.text = cap.rewrittenName;
                        return;
                    }
                }
                if(ownerClass){
                    if(const FieldDecl* staticField = SymbolTable::FindClassField(*ownerClass, e.text); staticField && staticField->isStatic){
                        const MStringView fieldName = e.text;
                        e.kind = ExprKind::ScopeAccess;
                        e.text = MStringView{};
                        e.scopeChain.clear();
                        e.scopeChain.push_back(ownerClass->name);
                        e.scopeChain.push_back(fieldName);
                        return;
                    }
                }
            }
            if(e.kind == ExprKind::Identifier && KeywordSemantics::IsThisKeyword(e.text)){
                e.text = "__adhd_this";
                return;
            }
            if(e.lhs)
                self(self, stmtWalker, *e.lhs, curMethod, curScope, shadowed);
            if(e.rhs)
                self(self, stmtWalker, *e.rhs, curMethod, curScope, shadowed);
            for(Expr* a : e.arguments){
                if(a)
                    self(self, stmtWalker, *a, curMethod, curScope, shadowed);
            }
            if(e.kind == ExprKind::Lambda){
                MVector<MStringView> lambdaShadow(m_arena);
                lambdaShadow.reserve(shadowed.size() + e.lambdaParams.size());
                for(const MStringView sv : shadowed)
                    lambdaShadow.push_back(sv);
                MVector<ScopedVarInfo> lambdaScope(m_arena);
                lambdaScope.reserve(curScope.size() + e.lambdaParams.size());
                for(const ScopedVarInfo& sv : curScope)
                    lambdaScope.push_back(sv);
                for(const ParamDecl& lp : e.lambdaParams){
                    if(!lp.name.empty())
                        lambdaShadow.push_back(lp.name);
                    ScopedVarInfo lsv;
                    lsv.name = lp.name;
                    lsv.type = lp.type;
                    lsv.mode = lp.mode;
                    lsv.isConst = (lp.mode == ParamPassingMode::In);
                    lsv.isParam = true;
                    lambdaScope.push_back(lsv);
                }
                stmtWalker(stmtWalker, e.lambdaBody, curMethod, Span<const ScopedVarInfo>(lambdaScope.data(), lambdaScope.size()), lambdaShadow);
            }
        };
        auto rewriteCapturedFieldsInStmtList = [&](const auto& self, const Span<Stmt* const> stmts, const MethodDecl& curMethod, const Span<const ScopedVarInfo> curScope, MVector<MStringView>& shadowed) -> void{
            const usize savedShadow = shadowed.size();
            MVector<ScopedVarInfo> blockScope(m_arena);
            blockScope.reserve(curScope.size() + stmts.size());
            for(const ScopedVarInfo& sv : curScope)
                blockScope.push_back(sv);
            const auto curShadowSpan = [&]()noexcept -> Span<const MStringView>{
                return Span<const MStringView>(shadowed.data(), shadowed.size());
            };
            const auto curScopeSpan = [&]()noexcept -> Span<const ScopedVarInfo>{
                return Span<const ScopedVarInfo>(blockScope.data(), blockScope.size());
            };
            const auto pushLocalVarDecl = [&](const Stmt& decl){
                if(!decl.name.empty())
                    shadowed.push_back(decl.name);
                ScopedVarInfo lv;
                lv.name = decl.name;
                lv.type = (decl.varType && !decl.varType->isAuto) ? decl.varType : decl.inferredAutoType;
                if(lv.type){
                    const TypeRef* unw = m_symbols.unwrapTypeAlias(lv.type);
                    lv.inferredTypeName = m_symbols.resolveBaseTypeName(unw ? unw->name : lv.type->name);
                }
                lv.isConst = decl.isConst;
                blockScope.push_back(lv);
            };
            for(Stmt* s : stmts){
                if(!s || s->kind == StmtKind::GpuFor)
                    continue;
                if(s->kind == StmtKind::VarDecl){
                    if(s->expr)
                        rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *s->expr, curMethod, curScopeSpan(), curShadowSpan());
                    for(Expr* a : s->arguments){
                        if(a)
                            rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *a, curMethod, curScopeSpan(), curShadowSpan());
                    }
                    pushLocalVarDecl(*s);
                    continue;
                }
                if(s->kind == StmtKind::ForRange || s->kind == StmtKind::ParallelForRange){
                    if(s->expr)
                        rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *s->expr, curMethod, curScopeSpan(), curShadowSpan());
                    const usize innerShadow = shadowed.size();
                    const usize innerScope = blockScope.size();
                    if(!s->name.empty())
                        shadowed.push_back(s->name);
                    ScopedVarInfo lv;
                    lv.name = s->name;
                    lv.type = (s->varType && !s->varType->isAuto) ? s->varType : s->inferredAutoType;
                    if(lv.type){
                        const TypeRef* unw = m_symbols.unwrapTypeAlias(lv.type);
                        lv.inferredTypeName = m_symbols.resolveBaseTypeName(unw ? unw->name : lv.type->name);
                    }
                    lv.isConst = (s->rangeMode == ParamPassingMode::In);
                    blockScope.push_back(lv);
                    self(self, s->statements, curMethod, curScopeSpan(), shadowed);
                    blockScope.resize(innerScope);
                    while(shadowed.size() > innerShadow)
                        shadowed.pop_back();
                    continue;
                }
                if(s->kind == StmtKind::ForIndex || s->kind == StmtKind::ParallelForIndex){
                    const usize innerShadow = shadowed.size();
                    const usize innerScope = blockScope.size();
                    if(s->initStmt){
                        if(s->initStmt->kind == StmtKind::VarDecl){
                            if(s->initStmt->expr)
                                rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *s->initStmt->expr, curMethod, curScopeSpan(), curShadowSpan());
                            for(Expr* a : s->initStmt->arguments){
                                if(a)
                                    rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *a, curMethod, curScopeSpan(), curShadowSpan());
                            }
                            pushLocalVarDecl(*s->initStmt);
                        }
                        else{
                            self(self, Span<Stmt* const>(&s->initStmt, 1u), curMethod, curScopeSpan(), shadowed);
                        }
                    }
                    if(s->condition)
                        rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *s->condition, curMethod, curScopeSpan(), curShadowSpan());
                    if(s->stepExpr)
                        rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *s->stepExpr, curMethod, curScopeSpan(), curShadowSpan());
                    self(self, s->statements, curMethod, curScopeSpan(), shadowed);
                    blockScope.resize(innerScope);
                    while(shadowed.size() > innerShadow)
                        shadowed.pop_back();
                    continue;
                }
                if(s->expr)
                    rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *s->expr, curMethod, curScopeSpan(), curShadowSpan());
                if(s->condition)
                    rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *s->condition, curMethod, curScopeSpan(), curShadowSpan());
                if(s->stepExpr)
                    rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *s->stepExpr, curMethod, curScopeSpan(), curShadowSpan());
                if(s->initStmt)
                    self(self, Span<Stmt* const>(&s->initStmt, 1u), curMethod, curScopeSpan(), shadowed);
                for(Expr* a : s->arguments){
                    if(a)
                        rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *a, curMethod, curScopeSpan(), curShadowSpan());
                }
                self(self, s->statements, curMethod, curScopeSpan(), shadowed);
                self(self, s->elseStatements, curMethod, curScopeSpan(), shadowed);
                for(const SwitchCase& sc : s->switchCases){
                    if(sc.matchExpr)
                        rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *sc.matchExpr, curMethod, curScopeSpan(), curShadowSpan());
                    self(self, sc.statements, curMethod, curScopeSpan(), shadowed);
                }
            }
            while(shadowed.size() > savedShadow)
                shadowed.pop_back();
        };
        MVector<MVector<ScopedVarInfo>> helperScopes(m_arena);
        helperScopes.reserve(synthesizedHelpers.size());
        for(MethodDecl* helper : synthesizedHelpers){
            helperScopes.emplace_back(m_arena);
            if(!helper)
                continue;
            MVector<ScopedVarInfo>& hScope = helperScopes.back();
            for(const ParamDecl& p : helper->params){
                ScopedVarInfo hv;
                hv.name = p.name;
                hv.type = p.type;
                if(p.type){
                    const TypeRef* unw = m_symbols.unwrapTypeAlias(p.type);
                    hv.inferredTypeName = m_symbols.resolveBaseTypeName(unw ? unw->name : p.type->name);
                }
                hv.mode = p.mode;
                hv.isConst = (p.mode == ParamPassingMode::In);
                hv.isParam = true;
                hScope.push_back(hv);
            }
            MVector<MStringView> helperShadow(m_arena);
            rewriteCapturedFieldsInStmtList(rewriteCapturedFieldsInStmtList, helper->body, *helper, Span<const ScopedVarInfo>(hScope.data(), hScope.size()), helperShadow);
        }
        MVector<MStringView> bodyShadow(m_arena);
        rewriteCapturedFieldsInStmtList(rewriteCapturedFieldsInStmtList, stmt.statements, *kernel, Span<const ScopedVarInfo>(gpuScope.data(), gpuScope.size()), bodyShadow);

        struct ScalarWriteBackPlan{
            MStringView varName;
            MStringView scalarBufName;
            MStringView elemBase;
            TypeRef* elemType = nullptr;
            __hidden_adhd_adhd_stmt::GpuForReductionKind::Enum reductionKind = __hidden_adhd_adhd_stmt::GpuForReductionKind::None;
            b8 isPureReduction = false;
            MStringView redVarName;
            MStringView redHasName;
            u8 vectorLanes = 0u;
            MStringView vectorLaneBase;
        };
        MVector<ScalarWriteBackPlan> scalarPlans(m_arena);
        b8 anyPureReduction = false;
        for(const __hidden_adhd_adhd_stmt::GpuForCaptureInfo& cap : captures){
            if(cap.scalarBufName.empty())
                continue;
            const TypeRef* capType = cap.ownerField ? cap.ownerField->type : cap.outerVar->type;
            if(!cap.memberChain.empty() && capType){
                b8 unusedRO = false;
                capType = resolveMemberChainType(capType, unusedRO, Span<const MStringView>(cap.memberChain.data(), cap.memberChain.size()));
            }
            TypeRef* elemType = CloneTypeRef(m_arena, capType);
            if(elemType)
                elemType->refMode = ParamPassingMode::None;
            const TypeRef* capUnw = elemType ? m_symbols.unwrapTypeAlias(elemType) : nullptr;
            const MStringView elemBase = elemType
                ? m_symbols.resolveBaseTypeName(capUnw ? capUnw->name : elemType->name)
                : MStringView{};
            ScalarWriteBackPlan plan;
            plan.varName = cap.rewrittenName;
            plan.scalarBufName = cap.scalarBufName;
            plan.elemBase = elemBase;
            plan.elemType = elemType;
            plan.reductionKind = cap.reductionKind;
            plan.isPureReduction = cap.isPureReduction;
            plan.vectorLanes = cap.vectorLanes;
            plan.vectorLaneBase = cap.vectorLaneBase;
            if(plan.isPureReduction){
                anyPureReduction = true;
                MString redName("__adhd_red_", m_arena);
                redName.append(cap.rewrittenName.data(), cap.rewrittenName.size());
                plan.redVarName = InternArenaString(m_arena, MStringView(redName.data(), redName.size()));
                MString hasName("__adhd_red_has_", m_arena);
                hasName.append(cap.rewrittenName.data(), cap.rewrittenName.size());
                plan.redHasName = InternArenaString(m_arena, MStringView(hasName.data(), hasName.size()));
            }
            scalarPlans.push_back(plan);
        }

        if(!scalarPlans.empty()){
            const auto findScalarPlan = [&](const MStringView name, const Span<const MStringView> shadowed) -> const ScalarWriteBackPlan*{
                if(name.empty() || ContainsStringView(shadowed, name))
                    return nullptr;
                for(const ScalarWriteBackPlan& sp : scalarPlans){
                    if(sp.varName == name)
                        return &sp;
                }
                return nullptr;
            };
            const auto buildScalarAtomicCall = [&](const ScalarWriteBackPlan& sp, const MStringView methodName, Expr* const valueArg, const SourceSpan callSpan) -> Expr*{
                Expr* recv = AllocateAstNode<Expr>(m_arena);
                recv->kind = ExprKind::Identifier;
                recv->text = sp.scalarBufName;
                recv->span = callSpan;

                Expr* mem = AllocateAstNode<Expr>(m_arena);
                mem->kind = ExprKind::MemberAccess;
                mem->lhs = recv;
                mem->text = methodName;
                mem->span = callSpan;

                Expr* zeroIdx = AllocateAstNode<Expr>(m_arena);
                zeroIdx->kind = ExprKind::IntegerLiteral;
                zeroIdx->text = "0u";
                zeroIdx->span = callSpan;

                Expr* call = AllocateAstNode<Expr>(m_arena);
                call->kind = ExprKind::Call;
                call->lhs = mem;
                call->span = callSpan;
                call->arguments.push_back(zeroIdx);
                call->arguments.push_back(valueArg);
                return call;
            };
            const auto buildNegatedScalarExpr = [&](const ScalarWriteBackPlan& sp, Expr* const val, const SourceSpan exprSpan) -> Expr*{
                Expr* sub = AllocateAstNode<Expr>(m_arena);
                sub->kind = ExprKind::Binary;
                sub->op = TokenType::Minus;
                sub->text = "-";
                sub->lhs = __hidden_adhd_adhd_stmt::MakeZeroScalarExpr(m_arena, sp.elemBase, exprSpan);
                sub->rhs = val;
                sub->span = exprSpan;
                return sub;
            };

            if(anyPureReduction){
                auto rewritePureReductionStmtList = [&](const auto& self, const Span<Stmt* const> stmts, MVector<MStringView>& shadowed) -> void{
                    const usize savedShadow = shadowed.size();
                    for(Stmt* s : stmts){
                        if(!s)
                            continue;
                        if(s->kind == StmtKind::VarDecl){
                            if(!s->name.empty())
                                shadowed.push_back(s->name);
                            continue;
                        }
                        if(s->kind == StmtKind::ForRange || s->kind == StmtKind::ParallelForRange){
                            const usize innerSaved = shadowed.size();
                            if(!s->name.empty())
                                shadowed.push_back(s->name);
                            self(self, s->statements, shadowed);
                            while(shadowed.size() > innerSaved)
                                shadowed.pop_back();
                            continue;
                        }
                        if(s->kind == StmtKind::ForIndex || s->kind == StmtKind::ParallelForIndex){
                            const usize innerSaved = shadowed.size();
                            if(s->initStmt && !s->initStmt->name.empty())
                                shadowed.push_back(s->initStmt->name);
                            self(self, s->statements, shadowed);
                            while(shadowed.size() > innerSaved)
                                shadowed.pop_back();
                            continue;
                        }
                        if(s->kind == StmtKind::Block || s->kind == StmtKind::ParallelBlock || s->kind == StmtKind::While || s->kind == StmtKind::DoWhile){
                            self(self, s->statements, shadowed);
                            continue;
                        }
                        if(s->kind == StmtKind::If){
                            self(self, s->statements, shadowed);
                            self(self, s->elseStatements, shadowed);
                            continue;
                        }
                        if(s->kind == StmtKind::Switch){
                            for(const SwitchCase& sc : s->switchCases)
                                self(self, sc.statements, shadowed);
                            continue;
                        }
                        if(s->kind != StmtKind::ExprStmt || !s->expr)
                            continue;

                        Expr* const root = s->expr;
                        const ScalarWriteBackPlan* matchedPlan = nullptr;
                        Stmt* updateStmt = nullptr;

                        Expr* redTarget = nullptr;
                        __hidden_adhd_adhd_stmt::GpuForReductionKind::Enum redKind = __hidden_adhd_adhd_stmt::GpuForReductionKind::None;
                        Expr* redOther = nullptr;
                        b8 redSubRhs = false;
                        if(__hidden_adhd_adhd_stmt::TryDecomposeAssignReduction(*root, redTarget, redKind, redOther, redSubRhs)
                            && redTarget && redTarget->kind == ExprKind::Identifier)
                        {
                            const ScalarWriteBackPlan* candidate = findScalarPlan(redTarget->text, Span<const MStringView>(shadowed.data(), shadowed.size()));
                            if(candidate && candidate->isPureReduction && candidate->reductionKind == redKind){
                                matchedPlan = candidate;
                                if(root->kind == ExprKind::Unary && root->lhs && root->lhs->kind == ExprKind::Identifier){
                                    root->lhs->text = matchedPlan->redVarName;
                                }
                                else if(root->kind == ExprKind::Binary && root->lhs && root->lhs->kind == ExprKind::Identifier && root->rhs){
                                    root->lhs->text = matchedPlan->redVarName;
                                    if(root->op == TokenType::Equal){
                                        if(root->rhs->kind == ExprKind::Call && root->rhs->arguments.size() == 2u){
                                            if(root->rhs->arguments[0] && root->rhs->arguments[0]->kind == ExprKind::Identifier && root->rhs->arguments[0]->text == candidate->varName)
                                                root->rhs->arguments[0]->text = matchedPlan->redVarName;
                                            else if(root->rhs->arguments[1] && root->rhs->arguments[1]->kind == ExprKind::Identifier && root->rhs->arguments[1]->text == candidate->varName)
                                                root->rhs->arguments[1]->text = matchedPlan->redVarName;
                                        }
                                        else if(root->rhs->kind == ExprKind::Binary){
                                            if(root->rhs->lhs && root->rhs->lhs->kind == ExprKind::Identifier && root->rhs->lhs->text == candidate->varName)
                                                root->rhs->lhs->text = matchedPlan->redVarName;
                                            else if(root->rhs->rhs && root->rhs->rhs->kind == ExprKind::Identifier && root->rhs->rhs->text == candidate->varName)
                                                root->rhs->rhs->text = matchedPlan->redVarName;
                                        }
                                    }
                                }
                                updateStmt = AllocateAstNode<Stmt>(m_arena);
                                updateStmt->kind = StmtKind::ExprStmt;
                                updateStmt->expr = root;
                                updateStmt->span = s->span;
                            }
                        }

                        if(matchedPlan && updateStmt){
                            Expr* hasIdent = AllocateAstNode<Expr>(m_arena);
                            hasIdent->kind = ExprKind::Identifier;
                            hasIdent->text = matchedPlan->redHasName;
                            hasIdent->span = s->span;

                            Expr* trueLit = AllocateAstNode<Expr>(m_arena);
                            trueLit->kind = ExprKind::BoolLiteral;
                            trueLit->text = "true";
                            trueLit->span = s->span;

                            Expr* markExpr = AllocateAstNode<Expr>(m_arena);
                            markExpr->kind = ExprKind::Binary;
                            markExpr->op = TokenType::Equal;
                            markExpr->text = "=";
                            markExpr->lhs = hasIdent;
                            markExpr->rhs = trueLit;
                            markExpr->span = s->span;

                            Stmt* markStmt = AllocateAstNode<Stmt>(m_arena);
                            markStmt->kind = StmtKind::ExprStmt;
                            markStmt->expr = markExpr;
                            markStmt->span = s->span;

                            s->kind = StmtKind::Block;
                            s->expr = nullptr;
                            s->statements.clear();
                            s->statements.push_back(updateStmt);
                            s->statements.push_back(markStmt);
                        }
                    }
                    while(shadowed.size() > savedShadow)
                        shadowed.pop_back();
                };
                MVector<MStringView> shadowed(m_arena);
                rewritePureReductionStmtList(rewritePureReductionStmtList, Span<Stmt* const>(stmt.statements.data(), stmt.statements.size()), shadowed);
            }

            const auto findRootIdentExpr = [](const Expr* ptr)noexcept -> const Expr*{
                while(ptr && (ptr->kind == ExprKind::MemberAccess || ptr->kind == ExprKind::Index))
                    ptr = ptr->lhs;
                return (ptr && ptr->kind == ExprKind::Identifier) ? ptr : nullptr;
            };
            auto rewriteGeneralScalarExpr = [&](const auto& self, Expr*& ePtr, MVector<MStringView>& shadowed, const b8 isExprRoot) -> void{
                if(!ePtr)
                    return;
                Expr& e = *ePtr;
                if(e.kind == ExprKind::Unary && (e.op == TokenType::PlusPlus || e.op == TokenType::MinusMinus) && e.lhs){
                    if(e.lhs->kind != ExprKind::Identifier){
                        if(const Expr* rootIdent = findRootIdentExpr(e.lhs)){
                            if(const ScalarWriteBackPlan* sp = findScalarPlan(rootIdent->text, Span<const MStringView>(shadowed.data(), shadowed.size())); sp && !sp->isPureReduction){
                                reportError(errors, e.span, "non-atomic mutation of captured host variable inside 'gpu_for' causes a data race; use a reduction/atomic operation on the scalar or write to a buffer/span");
                                ok = false;
                                return;
                            }
                        }
                    }
                    else{
                    const ScalarWriteBackPlan* sp = findScalarPlan(e.lhs->text, Span<const MStringView>(shadowed.data(), shadowed.size()));
                    if(sp && !sp->isPureReduction){
                        const __hidden_adhd_adhd_stmt::GpuForReductionKind::Enum redKind = __hidden_adhd_adhd_stmt::GpuForReductionKind::Add;
                        if(!__hidden_adhd_adhd_stmt::IsAtomicScalarReductionSupported(sp->elemBase, redKind)){
                            reportError(errors, e.span, "atomic scalar mutation on this type inside 'gpu_for' requires 'u32', 'i32', 'u64', 'i64', 'f32', 'f16', or 'f64'");
                            ok = false;
                            return;
                        }
                        Expr* one = __hidden_adhd_adhd_stmt::MakeOneScalarExpr(m_arena, sp->elemBase, e.span);
                        Expr* delta = (e.op == TokenType::MinusMinus) ? buildNegatedScalarExpr(*sp, one, e.span) : one;
                        Expr* atomicExpr = buildScalarAtomicCall(*sp, "atomicAdd", delta, e.span);
                        if(isExprRoot || e.isPostfix){
                            ePtr = atomicExpr;
                        }
                        else{
                            Expr* deltaCopy = (e.op == TokenType::MinusMinus)
                                ? buildNegatedScalarExpr(*sp, __hidden_adhd_adhd_stmt::MakeOneScalarExpr(m_arena, sp->elemBase, e.span), e.span)
                                : __hidden_adhd_adhd_stmt::MakeOneScalarExpr(m_arena, sp->elemBase, e.span);
                            Expr* addNew = AllocateAstNode<Expr>(m_arena);
                            addNew->kind = ExprKind::Binary;
                            addNew->op = TokenType::Plus;
                            addNew->text = "+";
                            addNew->lhs = atomicExpr;
                            addNew->rhs = deltaCopy;
                            addNew->span = e.span;
                            ePtr = addNew;
                        }
                        return;
                    }
                    }
                }
                if(e.kind == ExprKind::Binary && e.lhs){
                    if(e.lhs->kind != ExprKind::Identifier){
                        if(OperatorSemantics::IsCompoundOrSimpleAssignment(e.op)){
                            if(const Expr* rootIdent = findRootIdentExpr(e.lhs)){
                                if(const ScalarWriteBackPlan* sp = findScalarPlan(rootIdent->text, Span<const MStringView>(shadowed.data(), shadowed.size())); sp && !sp->isPureReduction){
                                    reportError(errors, e.span, "non-atomic mutation of captured host variable inside 'gpu_for' causes a data race; use a reduction/atomic operation on the scalar or write to a buffer/span");
                                    ok = false;
                                    return;
                                }
                            }
                        }
                    }
                    else{
                    const ScalarWriteBackPlan* sp = findScalarPlan(e.lhs->text, Span<const MStringView>(shadowed.data(), shadowed.size()));
                    if(sp && !sp->isPureReduction){
                        Expr* redTarget = nullptr;
                        __hidden_adhd_adhd_stmt::GpuForReductionKind::Enum rk = __hidden_adhd_adhd_stmt::GpuForReductionKind::None;
                        Expr* redOther = nullptr;
                        b8 redSubRhs = false;
                        if(__hidden_adhd_adhd_stmt::TryDecomposeAssignReduction(e, redTarget, rk, redOther, redSubRhs)
                            && redOther != nullptr)
                        {
                            if(!isExprRoot){
                                reportError(errors, e.span, "compound assignment on an atomic-captured 'gpu_for' scalar cannot be used as a value expression");
                                ok = false;
                                return;
                            }
                            if(sp->vectorLanes > 0u || !__hidden_adhd_adhd_stmt::IsAtomicScalarReductionSupported(sp->elemBase, rk)){
                                reportError(errors, e.span, "atomic scalar compound mutation is not supported for this operator and scalar type");
                                ok = false;
                                return;
                            }
                            Expr* mutableVal = redOther;
                            self(self, mutableVal, shadowed, false);
                            Expr* valArg = redSubRhs ? buildNegatedScalarExpr(*sp, mutableVal, e.span) : mutableVal;
                            const MStringView atomicMethod = __hidden_adhd_adhd_stmt::ReductionAtomicMethodName(rk);
                            ePtr = buildScalarAtomicCall(*sp, atomicMethod, valArg, e.span);
                            return;
                        }
                        if(OperatorSemantics::IsCompoundOrSimpleAssignment(e.op)){
                            reportError(errors, e.span, "non-atomic mutation of captured host scalar inside 'gpu_for' causes a data race; use a reduction/atomic operation ('+=', '-=', '*=', '|=', '&=', '^=', 'Min', 'Max', '++', '--') or write to a buffer/span");
                            ok = false;
                            return;
                        }
                    }
                    }
                }
                if(e.kind == ExprKind::Call){
                    for(Expr* a : e.arguments){
                        if(a && a->isMutArg){
                            if(const Expr* rootIdent = findRootIdentExpr(a)){
                                if(const ScalarWriteBackPlan* sp = findScalarPlan(rootIdent->text, Span<const MStringView>(shadowed.data(), shadowed.size())); sp && !sp->isPureReduction){
                                    reportError(errors, a->span, "cannot pass atomic-captured 'gpu_for' scalar as 'mut' or 'out' argument (non-atomic data race)");
                                    ok = false;
                                }
                            }
                        }
                    }
                }
                if(e.kind == ExprKind::Identifier){
                    const ScalarWriteBackPlan* sp = findScalarPlan(e.text, Span<const MStringView>(shadowed.data(), shadowed.size()));
                    if(sp && !sp->isPureReduction){
                        Expr* bufIdent = AllocateAstNode<Expr>(m_arena);
                        bufIdent->kind = ExprKind::Identifier;
                        bufIdent->text = sp->scalarBufName;
                        bufIdent->span = e.span;

                        Expr* zeroIdx = AllocateAstNode<Expr>(m_arena);
                        zeroIdx->kind = ExprKind::IntegerLiteral;
                        zeroIdx->text = "0u";
                        zeroIdx->span = e.span;

                        e.kind = ExprKind::Index;
                        e.text = MStringView{};
                        e.lhs = bufIdent;
                        e.rhs = zeroIdx;
                        return;
                    }
                }
                if(e.lhs)
                    self(self, e.lhs, shadowed, false);
                if(e.rhs)
                    self(self, e.rhs, shadowed, false);
                for(Expr*& a : e.arguments){
                    if(a)
                        self(self, a, shadowed, false);
                }
            };
            auto rewriteGeneralScalarStmtList = [&](const auto& self, const Span<Stmt* const> stmts, MVector<MStringView>& shadowed) -> void{
                const usize savedShadow = shadowed.size();
                for(Stmt* s : stmts){
                    if(!s || s->kind == StmtKind::GpuFor)
                        continue;
                    if(s->kind == StmtKind::VarDecl){
                        if(s->expr)
                            rewriteGeneralScalarExpr(rewriteGeneralScalarExpr, s->expr, shadowed, false);
                        for(Expr*& a : s->arguments){
                            if(a)
                                rewriteGeneralScalarExpr(rewriteGeneralScalarExpr, a, shadowed, false);
                        }
                        if(!s->name.empty())
                            shadowed.push_back(s->name);
                        continue;
                    }
                    if(s->kind == StmtKind::ForRange || s->kind == StmtKind::ParallelForRange){
                        if(s->expr)
                            rewriteGeneralScalarExpr(rewriteGeneralScalarExpr, s->expr, shadowed, false);
                        const usize innerSaved = shadowed.size();
                        if(!s->name.empty())
                            shadowed.push_back(s->name);
                        self(self, s->statements, shadowed);
                        while(shadowed.size() > innerSaved)
                            shadowed.pop_back();
                        continue;
                    }
                    if(s->kind == StmtKind::ForIndex || s->kind == StmtKind::ParallelForIndex){
                        const usize innerSaved = shadowed.size();
                        if(s->initStmt)
                            self(self, Span<Stmt* const>(&s->initStmt, 1u), shadowed);
                        if(s->condition)
                            rewriteGeneralScalarExpr(rewriteGeneralScalarExpr, s->condition, shadowed, false);
                        if(s->stepExpr)
                            rewriteGeneralScalarExpr(rewriteGeneralScalarExpr, s->stepExpr, shadowed, false);
                        self(self, s->statements, shadowed);
                        while(shadowed.size() > innerSaved)
                            shadowed.pop_back();
                        continue;
                    }
                    if(s->expr)
                        rewriteGeneralScalarExpr(rewriteGeneralScalarExpr, s->expr, shadowed, s->kind == StmtKind::ExprStmt);
                    if(s->condition)
                        rewriteGeneralScalarExpr(rewriteGeneralScalarExpr, s->condition, shadowed, false);
                    if(s->stepExpr)
                        rewriteGeneralScalarExpr(rewriteGeneralScalarExpr, s->stepExpr, shadowed, false);
                    for(Expr*& a : s->arguments){
                        if(a)
                            rewriteGeneralScalarExpr(rewriteGeneralScalarExpr, a, shadowed, false);
                    }
                    self(self, s->statements, shadowed);
                    self(self, s->elseStatements, shadowed);
                    for(SwitchCase& sc : s->switchCases){
                        if(sc.matchExpr)
                            rewriteGeneralScalarExpr(rewriteGeneralScalarExpr, sc.matchExpr, shadowed, false);
                        self(self, sc.statements, shadowed);
                    }
                }
                while(shadowed.size() > savedShadow)
                    shadowed.pop_back();
            };

            for(MethodDecl* helper : synthesizedHelpers){
                if(!helper)
                    continue;
                MVector<MStringView> helperShadow(m_arena);
                for(const ParamDecl& hp : helper->params){
                    if(!hp.name.empty())
                        helperShadow.push_back(hp.name);
                }
                rewriteGeneralScalarStmtList(rewriteGeneralScalarStmtList, Span<Stmt* const>(helper->body.data(), helper->body.size()), helperShadow);
            }
            MVector<MStringView> bodyShadow(m_arena);
            rewriteGeneralScalarStmtList(rewriteGeneralScalarStmtList, Span<Stmt* const>(stmt.statements.data(), stmt.statements.size()), bodyShadow);
        }

        const b8 savedGpu = m_inGpuContext;
        const u32 savedLoop = m_loopDepth;
        const u32 savedSwitch = m_switchDepth;
        const b8 savedInLambda = m_inLambda;
        MVector<MStringView> savedGroupSharedNames = Move(m_activeComputeGroupSharedNames);
        m_activeComputeGroupSharedNames.clear();
        m_inGpuContext = true;
        m_loopDepth = 0u;
        m_switchDepth = 0u;
        m_inLambda = false;
        for(usize hi = 0u; hi < synthesizedHelpers.size(); ++hi){
            MethodDecl* helper = synthesizedHelpers[hi];
            if(!helper)
                continue;
            m_loopDepth = 0u;
            m_switchDepth = 0u;
            m_inLambda = false;
            m_activeComputeGroupSharedNames.clear();
            if(!checkStatementList(nullptr, *helper, helper->body, helperScopes[hi], errors))
                ok = false;
        }
        if(anyPureReduction){
            auto rewritePureRedControlFlow = [&](const auto& self, const Span<Stmt* const> stmts, const u32 loopDepth, const u32 switchDepth) -> void{
                for(Stmt* s : stmts){
                    if(!s)
                        continue;
                    if(s->kind == StmtKind::Break && loopDepth == 0u && switchDepth == 0u){
                        reportError(errors, s->span, "'break' is not allowed at the top level of 'gpu_for'; use 'continue' to skip an element");
                        ok = false;
                        continue;
                    }
                    if(s->kind == StmtKind::Continue && loopDepth == 0u && switchDepth == 0u){
                        s->kind = StmtKind::Break;
                        s->expr = nullptr;
                        continue;
                    }
                    if(s->kind == StmtKind::Return){
                        if(loopDepth == 0u && switchDepth == 0u){
                            s->kind = StmtKind::Break;
                            s->expr = nullptr;
                        }
                        else{
                            reportError(errors, s->span, "early 'return' inside a nested loop or switch of a 'gpu_for' reduction is not supported; break out of the inner statement and use 'continue'");
                            ok = false;
                        }
                        continue;
                    }
                    if(s->kind == StmtKind::Block || s->kind == StmtKind::If){
                        self(self, s->statements, loopDepth, switchDepth);
                        self(self, s->elseStatements, loopDepth, switchDepth);
                    }
                    else if(s->kind == StmtKind::Switch){
                        for(const SwitchCase& sc : s->switchCases)
                            self(self, sc.statements, loopDepth, switchDepth + 1u);
                    }
                    else if(s->kind == StmtKind::While || s->kind == StmtKind::DoWhile || s->kind == StmtKind::ForRange
                        || s->kind == StmtKind::ForIndex || s->kind == StmtKind::ParallelForRange || s->kind == StmtKind::ParallelForIndex){
                        self(self, s->statements, loopDepth + 1u, switchDepth);
                    }
                }
            };
            rewritePureRedControlFlow(rewritePureRedControlFlow, stmt.statements, 0u, 0u);

            MVector<Stmt*> wrappedBody = Move(stmt.statements);
            stmt.statements.clear();

            for(const ScalarWriteBackPlan& sp : scalarPlans){
                if(!sp.isPureReduction)
                    continue;
                Stmt* accDecl = AllocateAstNode<Stmt>(m_arena);
                accDecl->kind = StmtKind::VarDecl;
                accDecl->isConst = false;
                accDecl->varType = sp.elemType;
                accDecl->name = sp.redVarName;
                accDecl->expr = (sp.vectorLanes > 0u)
                    ? __hidden_adhd_adhd_stmt::MakeVectorReductionIdentityExpr(m_arena, sp.elemBase, sp.vectorLaneBase, sp.vectorLanes, sp.reductionKind, stmt.span)
                    : __hidden_adhd_adhd_stmt::MakeReductionIdentityExpr(m_arena, sp.elemBase, sp.reductionKind, stmt.span);
                accDecl->span = stmt.span;
                stmt.statements.push_back(accDecl);

                TypeRef* b8Type = AllocateAstNode<TypeRef>(m_arena);
                b8Type->name = "b8";
                b8Type->span = stmt.span;

                Expr* falseLit = AllocateAstNode<Expr>(m_arena);
                falseLit->kind = ExprKind::BoolLiteral;
                falseLit->text = "false";
                falseLit->span = stmt.span;

                Stmt* hasDecl = AllocateAstNode<Stmt>(m_arena);
                hasDecl->kind = StmtKind::VarDecl;
                hasDecl->isConst = false;
                hasDecl->varType = b8Type;
                hasDecl->name = sp.redHasName;
                hasDecl->expr = falseLit;
                hasDecl->span = stmt.span;
                stmt.statements.push_back(hasDecl);
            }

            Expr* falseCond = AllocateAstNode<Expr>(m_arena);
            falseCond->kind = ExprKind::BoolLiteral;
            falseCond->text = "false";
            falseCond->span = stmt.span;

            Stmt* doLoop = AllocateAstNode<Stmt>(m_arena);
            doLoop->kind = StmtKind::DoWhile;
            doLoop->condition = falseCond;
            doLoop->statements = Move(wrappedBody);
            doLoop->span = stmt.span;
            stmt.statements.push_back(doLoop);

            for(const ScalarWriteBackPlan& sp : scalarPlans){
                if(!sp.isPureReduction)
                    continue;
                const MStringView atomicMethod = __hidden_adhd_adhd_stmt::ReductionAtomicMethodName(sp.reductionKind);
                const MStringView atomicElemBase = (sp.vectorLanes > 0u) ? sp.vectorLaneBase : sp.elemBase;
                const b8 usePortableF32Cas = (atomicElemBase == "f32")
                    && (sp.reductionKind == __hidden_adhd_adhd_stmt::GpuForReductionKind::Add
                        || sp.reductionKind == __hidden_adhd_adhd_stmt::GpuForReductionKind::Min
                        || sp.reductionKind == __hidden_adhd_adhd_stmt::GpuForReductionKind::Max);
                const auto makeAtomicEpStmt = [&](const u32 bufIndex, Expr* const valExpr) -> Stmt*{
                    const auto makeIdxLit = [&]() -> Expr*{
                        MString idxStr(m_arena);
                        AppendUnsignedDecimal(idxStr, bufIndex);
                        idxStr.push_back('u');
                        Expr* elemIdx = AllocateAstNode<Expr>(m_arena);
                        elemIdx->kind = ExprKind::IntegerLiteral;
                        elemIdx->text = InternArenaString(m_arena, MStringView(idxStr.data(), idxStr.size()));
                        elemIdx->span = stmt.span;
                        return elemIdx;
                    };
                    if(!usePortableF32Cas){
                        Expr* recv = AllocateAstNode<Expr>(m_arena);
                        recv->kind = ExprKind::Identifier;
                        recv->text = sp.scalarBufName;
                        recv->span = stmt.span;

                        Expr* mem = AllocateAstNode<Expr>(m_arena);
                        mem->kind = ExprKind::MemberAccess;
                        mem->lhs = recv;
                        mem->text = atomicMethod;
                        mem->span = stmt.span;

                        Expr* call = AllocateAstNode<Expr>(m_arena);
                        call->kind = ExprKind::Call;
                        call->lhs = mem;
                        call->span = stmt.span;
                        call->arguments.push_back(makeIdxLit());
                        call->arguments.push_back(valExpr);

                        Stmt* es = AllocateAstNode<Stmt>(m_arena);
                        es->kind = StmtKind::ExprStmt;
                        es->expr = call;
                        es->span = stmt.span;
                        return es;
                    }

                    const auto makeIdent = [&](const MStringView name) -> Expr*{
                        Expr* id = AllocateAstNode<Expr>(m_arena);
                        id->kind = ExprKind::Identifier;
                        id->text = name;
                        id->span = stmt.span;
                        return id;
                    };
                    const auto makeF32Type = [&]() -> TypeRef*{
                        TypeRef* tr = AllocateAstNode<TypeRef>(m_arena);
                        tr->name = "f32";
                        tr->span = stmt.span;
                        return tr;
                    };
                    const auto makeAsUIntCall = [&](const MStringView varName) -> Expr*{
                        Expr* call = AllocateAstNode<Expr>(m_arena);
                        call->kind = ExprKind::Call;
                        call->lhs = makeIdent("AsUInt");
                        call->span = stmt.span;
                        call->arguments.push_back(makeIdent(varName));
                        return call;
                    };
                    const auto makeBreakIf = [&](Expr* const condExpr) -> Stmt*{
                        Stmt* brk = AllocateAstNode<Stmt>(m_arena);
                        brk->kind = StmtKind::Break;
                        brk->span = stmt.span;

                        Stmt* ifSt = AllocateAstNode<Stmt>(m_arena);
                        ifSt->kind = StmtKind::If;
                        ifSt->condition = condExpr;
                        ifSt->statements.push_back(brk);
                        ifSt->span = stmt.span;
                        return ifSt;
                    };

                    Stmt* valDecl = AllocateAstNode<Stmt>(m_arena);
                    valDecl->kind = StmtKind::VarDecl;
                    valDecl->isConst = true;
                    valDecl->varType = makeF32Type();
                    valDecl->name = "__adhd_cas_val";
                    valDecl->expr = valExpr;
                    valDecl->span = stmt.span;

                    Expr* bufLoad = AllocateAstNode<Expr>(m_arena);
                    bufLoad->kind = ExprKind::Index;
                    bufLoad->lhs = makeIdent(sp.scalarBufName);
                    bufLoad->rhs = makeIdxLit();
                    bufLoad->span = stmt.span;

                    Stmt* curDecl = AllocateAstNode<Stmt>(m_arena);
                    curDecl->kind = StmtKind::VarDecl;
                    curDecl->isConst = false;
                    curDecl->varType = makeF32Type();
                    curDecl->name = "__adhd_cas_cur";
                    curDecl->expr = bufLoad;
                    curDecl->span = stmt.span;

                    Stmt* casLoop = AllocateAstNode<Stmt>(m_arena);
                    casLoop->kind = StmtKind::ForIndex;
                    casLoop->span = stmt.span;

                    Expr* nextArg = nullptr;
                    if(sp.reductionKind == __hidden_adhd_adhd_stmt::GpuForReductionKind::Add){
                        Expr* addExpr = AllocateAstNode<Expr>(m_arena);
                        addExpr->kind = ExprKind::Binary;
                        addExpr->op = TokenType::Plus;
                        addExpr->text = "+";
                        addExpr->lhs = makeIdent("__adhd_cas_cur");
                        addExpr->rhs = makeIdent("__adhd_cas_val");
                        addExpr->span = stmt.span;

                        Stmt* nextDecl = AllocateAstNode<Stmt>(m_arena);
                        nextDecl->kind = StmtKind::VarDecl;
                        nextDecl->isConst = true;
                        nextDecl->varType = makeF32Type();
                        nextDecl->name = "__adhd_cas_next";
                        nextDecl->expr = addExpr;
                        nextDecl->span = stmt.span;
                        casLoop->statements.push_back(nextDecl);

                        nextArg = makeIdent("__adhd_cas_next");
                    }
                    else{
                        const b8 isMin = (sp.reductionKind == __hidden_adhd_adhd_stmt::GpuForReductionKind::Min);
                        Expr* cmpExpr = AllocateAstNode<Expr>(m_arena);
                        cmpExpr->kind = ExprKind::Binary;
                        cmpExpr->op = isMin ? TokenType::Less : TokenType::Greater;
                        cmpExpr->text = isMin ? MStringView("<") : MStringView(">");
                        cmpExpr->lhs = makeIdent("__adhd_cas_val");
                        cmpExpr->rhs = makeIdent("__adhd_cas_cur");
                        cmpExpr->span = stmt.span;

                        Expr* notCmp = AllocateAstNode<Expr>(m_arena);
                        notCmp->kind = ExprKind::Unary;
                        notCmp->op = TokenType::Bang;
                        notCmp->text = "!";
                        notCmp->lhs = cmpExpr;
                        notCmp->span = stmt.span;

                        casLoop->statements.push_back(makeBreakIf(notCmp));
                        nextArg = makeIdent("__adhd_cas_val");
                    }

                    Expr* casMem = AllocateAstNode<Expr>(m_arena);
                    casMem->kind = ExprKind::MemberAccess;
                    casMem->lhs = makeIdent(sp.scalarBufName);
                    casMem->text = "atomicCompareExchange";
                    casMem->span = stmt.span;

                    Expr* casCall = AllocateAstNode<Expr>(m_arena);
                    casCall->kind = ExprKind::Call;
                    casCall->lhs = casMem;
                    casCall->span = stmt.span;
                    casCall->arguments.push_back(makeIdxLit());
                    casCall->arguments.push_back(makeIdent("__adhd_cas_cur"));
                    casCall->arguments.push_back(nextArg);

                    Stmt* prevDecl = AllocateAstNode<Stmt>(m_arena);
                    prevDecl->kind = StmtKind::VarDecl;
                    prevDecl->isConst = true;
                    prevDecl->varType = makeF32Type();
                    prevDecl->name = "__adhd_cas_prev";
                    prevDecl->expr = casCall;
                    prevDecl->span = stmt.span;
                    casLoop->statements.push_back(prevDecl);

                    Expr* bitEq = AllocateAstNode<Expr>(m_arena);
                    bitEq->kind = ExprKind::Binary;
                    bitEq->op = TokenType::EqualEqual;
                    bitEq->text = "==";
                    bitEq->lhs = makeAsUIntCall("__adhd_cas_prev");
                    bitEq->rhs = makeAsUIntCall("__adhd_cas_cur");
                    bitEq->span = stmt.span;
                    casLoop->statements.push_back(makeBreakIf(bitEq));

                    Expr* curAssign = AllocateAstNode<Expr>(m_arena);
                    curAssign->kind = ExprKind::Binary;
                    curAssign->op = TokenType::Equal;
                    curAssign->text = "=";
                    curAssign->lhs = makeIdent("__adhd_cas_cur");
                    curAssign->rhs = makeIdent("__adhd_cas_prev");
                    curAssign->span = stmt.span;

                    Stmt* curAssignStmt = AllocateAstNode<Stmt>(m_arena);
                    curAssignStmt->kind = StmtKind::ExprStmt;
                    curAssignStmt->expr = curAssign;
                    curAssignStmt->span = stmt.span;
                    casLoop->statements.push_back(curAssignStmt);

                    Stmt* block = AllocateAstNode<Stmt>(m_arena);
                    block->kind = StmtKind::Block;
                    block->span = stmt.span;
                    block->statements.push_back(valDecl);
                    block->statements.push_back(curDecl);
                    block->statements.push_back(casLoop);
                    return block;
                };

                if(sp.elemBase == "b8"){
                    Expr* hasRef = AllocateAstNode<Expr>(m_arena);
                    hasRef->kind = ExprKind::Identifier;
                    hasRef->text = sp.redHasName;
                    hasRef->span = stmt.span;

                    Expr* accRef = AllocateAstNode<Expr>(m_arena);
                    accRef->kind = ExprKind::Identifier;
                    accRef->text = sp.redVarName;
                    accRef->span = stmt.span;

                    Expr* waveCondArg = nullptr;
                    Expr* writeMaskLit = AllocateAstNode<Expr>(m_arena);
                    writeMaskLit->kind = ExprKind::IntegerLiteral;
                    writeMaskLit->span = stmt.span;
                    if(sp.reductionKind == __hidden_adhd_adhd_stmt::GpuForReductionKind::LogicalOr){
                        Expr* bothTrue = AllocateAstNode<Expr>(m_arena);
                        bothTrue->kind = ExprKind::Binary;
                        bothTrue->op = TokenType::AmpersandAmpersand;
                        bothTrue->text = "&&";
                        bothTrue->lhs = hasRef;
                        bothTrue->rhs = accRef;
                        bothTrue->span = stmt.span;
                        waveCondArg = bothTrue;
                        writeMaskLit->text = "1u";
                    }
                    else{
                        Expr* notAcc = AllocateAstNode<Expr>(m_arena);
                        notAcc->kind = ExprKind::Unary;
                        notAcc->op = TokenType::Bang;
                        notAcc->text = "!";
                        notAcc->lhs = accRef;
                        notAcc->span = stmt.span;

                        Expr* falsified = AllocateAstNode<Expr>(m_arena);
                        falsified->kind = ExprKind::Binary;
                        falsified->op = TokenType::AmpersandAmpersand;
                        falsified->text = "&&";
                        falsified->lhs = hasRef;
                        falsified->rhs = notAcc;
                        falsified->span = stmt.span;
                        waveCondArg = falsified;
                        writeMaskLit->text = "0u";
                    }

                    Expr* waveAnyId = AllocateAstNode<Expr>(m_arena);
                    waveAnyId->kind = ExprKind::Identifier;
                    waveAnyId->text = "WaveActiveAnyTrue";
                    waveAnyId->span = stmt.span;

                    Expr* waveAnyCall = AllocateAstNode<Expr>(m_arena);
                    waveAnyCall->kind = ExprKind::Call;
                    waveAnyCall->lhs = waveAnyId;
                    waveAnyCall->span = stmt.span;
                    waveAnyCall->arguments.push_back(waveCondArg);

                    Expr* firstLaneId = AllocateAstNode<Expr>(m_arena);
                    firstLaneId->kind = ExprKind::Identifier;
                    firstLaneId->text = "WaveIsFirstLane";
                    firstLaneId->span = stmt.span;

                    Expr* firstLaneCall = AllocateAstNode<Expr>(m_arena);
                    firstLaneCall->kind = ExprKind::Call;
                    firstLaneCall->lhs = firstLaneId;
                    firstLaneCall->span = stmt.span;

                    Expr* condAnd = AllocateAstNode<Expr>(m_arena);
                    condAnd->kind = ExprKind::Binary;
                    condAnd->op = TokenType::AmpersandAmpersand;
                    condAnd->text = "&&";
                    condAnd->lhs = waveAnyCall;
                    condAnd->rhs = firstLaneCall;
                    condAnd->span = stmt.span;

                    Stmt* ifStmt = AllocateAstNode<Stmt>(m_arena);
                    ifStmt->kind = StmtKind::If;
                    ifStmt->condition = condAnd;
                    ifStmt->statements.push_back(makeAtomicEpStmt(0u, writeMaskLit));
                    ifStmt->span = stmt.span;
                    stmt.statements.push_back(ifStmt);
                }
                else if(sp.vectorLanes > 0u){
                    static constexpr MStringView s_VecCompNames[4u] = { "x", "y", "z", "w" };
                    const b8 useWave = __hidden_adhd_adhd_stmt::SupportsWaveReduction(sp.vectorLaneBase, sp.reductionKind);
                    Expr* hasRef = AllocateAstNode<Expr>(m_arena);
                    hasRef->kind = ExprKind::Identifier;
                    hasRef->text = sp.redHasName;
                    hasRef->span = stmt.span;

                    Stmt* ifStmt = AllocateAstNode<Stmt>(m_arena);
                    ifStmt->kind = StmtKind::If;
                    ifStmt->span = stmt.span;
                    if(useWave){
                        MString anyVarStr("__adhd_red_any_", m_arena);
                        anyVarStr.append(sp.varName.data(), sp.varName.size());
                        const MStringView anyVarName = InternArenaString(m_arena, MStringView(anyVarStr.data(), anyVarStr.size()));

                        Expr* waveAnyId = AllocateAstNode<Expr>(m_arena);
                        waveAnyId->kind = ExprKind::Identifier;
                        waveAnyId->text = "WaveActiveAnyTrue";
                        waveAnyId->span = stmt.span;

                        Expr* waveAnyCall = AllocateAstNode<Expr>(m_arena);
                        waveAnyCall->kind = ExprKind::Call;
                        waveAnyCall->lhs = waveAnyId;
                        waveAnyCall->span = stmt.span;
                        waveAnyCall->arguments.push_back(hasRef);

                        TypeRef* b8Type = AllocateAstNode<TypeRef>(m_arena);
                        b8Type->name = "b8";
                        b8Type->span = stmt.span;

                        Stmt* anyDecl = AllocateAstNode<Stmt>(m_arena);
                        anyDecl->kind = StmtKind::VarDecl;
                        anyDecl->isConst = true;
                        anyDecl->varType = b8Type;
                        anyDecl->name = anyVarName;
                        anyDecl->expr = waveAnyCall;
                        anyDecl->span = stmt.span;
                        stmt.statements.push_back(anyDecl);

                        Expr* anyRef = AllocateAstNode<Expr>(m_arena);
                        anyRef->kind = ExprKind::Identifier;
                        anyRef->text = anyVarName;
                        anyRef->span = stmt.span;

                        Expr* firstLaneId = AllocateAstNode<Expr>(m_arena);
                        firstLaneId->kind = ExprKind::Identifier;
                        firstLaneId->text = "WaveIsFirstLane";
                        firstLaneId->span = stmt.span;

                        Expr* firstLaneCall = AllocateAstNode<Expr>(m_arena);
                        firstLaneCall->kind = ExprKind::Call;
                        firstLaneCall->lhs = firstLaneId;
                        firstLaneCall->span = stmt.span;

                        Expr* condAnd = AllocateAstNode<Expr>(m_arena);
                        condAnd->kind = ExprKind::Binary;
                        condAnd->op = TokenType::AmpersandAmpersand;
                        condAnd->text = "&&";
                        condAnd->lhs = anyRef;
                        condAnd->rhs = firstLaneCall;
                        condAnd->span = stmt.span;
                        ifStmt->condition = condAnd;
                    }
                    else{
                        ifStmt->condition = hasRef;
                    }

                    for(u8 lane = 0u; lane < sp.vectorLanes; ++lane){
                        Expr* accRef = AllocateAstNode<Expr>(m_arena);
                        accRef->kind = ExprKind::Identifier;
                        accRef->text = sp.redVarName;
                        accRef->span = stmt.span;

                        Expr* laneMem = AllocateAstNode<Expr>(m_arena);
                        laneMem->kind = ExprKind::MemberAccess;
                        laneMem->lhs = accRef;
                        laneMem->text = s_VecCompNames[lane];
                        laneMem->span = stmt.span;

                        Expr* atomicArg = laneMem;
                        if(useWave){
                            Expr* waveOpId = AllocateAstNode<Expr>(m_arena);
                            waveOpId->kind = ExprKind::Identifier;
                            waveOpId->text = __hidden_adhd_adhd_stmt::ReductionWaveBuiltinName(sp.reductionKind);
                            waveOpId->span = stmt.span;

                            Expr* waveOpCall = AllocateAstNode<Expr>(m_arena);
                            waveOpCall->kind = ExprKind::Call;
                            waveOpCall->lhs = waveOpId;
                            waveOpCall->span = stmt.span;
                            waveOpCall->arguments.push_back(laneMem);

                            MString waveLaneStr("__adhd_red_wave_", m_arena);
                            waveLaneStr.append(sp.varName.data(), sp.varName.size());
                            waveLaneStr.push_back('_');
                            AppendUnsignedDecimal(waveLaneStr, lane);
                            const MStringView waveLaneName = InternArenaString(m_arena, MStringView(waveLaneStr.data(), waveLaneStr.size()));

                            TypeRef* laneType = AllocateAstNode<TypeRef>(m_arena);
                            laneType->name = sp.vectorLaneBase;
                            laneType->span = stmt.span;

                            Stmt* waveLaneDecl = AllocateAstNode<Stmt>(m_arena);
                            waveLaneDecl->kind = StmtKind::VarDecl;
                            waveLaneDecl->isConst = true;
                            waveLaneDecl->varType = laneType;
                            waveLaneDecl->name = waveLaneName;
                            waveLaneDecl->expr = waveOpCall;
                            waveLaneDecl->span = stmt.span;
                            stmt.statements.push_back(waveLaneDecl);

                            Expr* waveLaneRef = AllocateAstNode<Expr>(m_arena);
                            waveLaneRef->kind = ExprKind::Identifier;
                            waveLaneRef->text = waveLaneName;
                            waveLaneRef->span = stmt.span;
                            atomicArg = waveLaneRef;
                        }
                        ifStmt->statements.push_back(makeAtomicEpStmt(lane, atomicArg));
                    }
                    stmt.statements.push_back(ifStmt);
                }
                else if(__hidden_adhd_adhd_stmt::SupportsWaveReduction(sp.elemBase, sp.reductionKind)){
                    MString anyVarStr("__adhd_red_any_", m_arena);
                    anyVarStr.append(sp.varName.data(), sp.varName.size());
                    const MStringView anyVarName = InternArenaString(m_arena, MStringView(anyVarStr.data(), anyVarStr.size()));

                    MString waveVarStr("__adhd_red_wave_", m_arena);
                    waveVarStr.append(sp.varName.data(), sp.varName.size());
                    const MStringView waveVarName = InternArenaString(m_arena, MStringView(waveVarStr.data(), waveVarStr.size()));

                    Expr* hasRef = AllocateAstNode<Expr>(m_arena);
                    hasRef->kind = ExprKind::Identifier;
                    hasRef->text = sp.redHasName;
                    hasRef->span = stmt.span;

                    Expr* waveAnyId = AllocateAstNode<Expr>(m_arena);
                    waveAnyId->kind = ExprKind::Identifier;
                    waveAnyId->text = "WaveActiveAnyTrue";
                    waveAnyId->span = stmt.span;

                    Expr* waveAnyCall = AllocateAstNode<Expr>(m_arena);
                    waveAnyCall->kind = ExprKind::Call;
                    waveAnyCall->lhs = waveAnyId;
                    waveAnyCall->span = stmt.span;
                    waveAnyCall->arguments.push_back(hasRef);

                    TypeRef* b8Type = AllocateAstNode<TypeRef>(m_arena);
                    b8Type->name = "b8";
                    b8Type->span = stmt.span;

                    Stmt* anyDecl = AllocateAstNode<Stmt>(m_arena);
                    anyDecl->kind = StmtKind::VarDecl;
                    anyDecl->isConst = true;
                    anyDecl->varType = b8Type;
                    anyDecl->name = anyVarName;
                    anyDecl->expr = waveAnyCall;
                    anyDecl->span = stmt.span;
                    stmt.statements.push_back(anyDecl);

                    Expr* accRef = AllocateAstNode<Expr>(m_arena);
                    accRef->kind = ExprKind::Identifier;
                    accRef->text = sp.redVarName;
                    accRef->span = stmt.span;

                    Expr* waveOpId = AllocateAstNode<Expr>(m_arena);
                    waveOpId->kind = ExprKind::Identifier;
                    waveOpId->text = __hidden_adhd_adhd_stmt::ReductionWaveBuiltinName(sp.reductionKind);
                    waveOpId->span = stmt.span;

                    Expr* waveOpCall = AllocateAstNode<Expr>(m_arena);
                    waveOpCall->kind = ExprKind::Call;
                    waveOpCall->lhs = waveOpId;
                    waveOpCall->span = stmt.span;
                    waveOpCall->arguments.push_back(accRef);

                    Stmt* waveDecl = AllocateAstNode<Stmt>(m_arena);
                    waveDecl->kind = StmtKind::VarDecl;
                    waveDecl->isConst = true;
                    waveDecl->varType = sp.elemType;
                    waveDecl->name = waveVarName;
                    waveDecl->expr = waveOpCall;
                    waveDecl->span = stmt.span;
                    stmt.statements.push_back(waveDecl);

                    Expr* anyRef = AllocateAstNode<Expr>(m_arena);
                    anyRef->kind = ExprKind::Identifier;
                    anyRef->text = anyVarName;
                    anyRef->span = stmt.span;

                    Expr* firstLaneId = AllocateAstNode<Expr>(m_arena);
                    firstLaneId->kind = ExprKind::Identifier;
                    firstLaneId->text = "WaveIsFirstLane";
                    firstLaneId->span = stmt.span;

                    Expr* firstLaneCall = AllocateAstNode<Expr>(m_arena);
                    firstLaneCall->kind = ExprKind::Call;
                    firstLaneCall->lhs = firstLaneId;
                    firstLaneCall->span = stmt.span;

                    Expr* condAnd = AllocateAstNode<Expr>(m_arena);
                    condAnd->kind = ExprKind::Binary;
                    condAnd->op = TokenType::AmpersandAmpersand;
                    condAnd->text = "&&";
                    condAnd->lhs = anyRef;
                    condAnd->rhs = firstLaneCall;
                    condAnd->span = stmt.span;

                    Expr* waveRef = AllocateAstNode<Expr>(m_arena);
                    waveRef->kind = ExprKind::Identifier;
                    waveRef->text = waveVarName;
                    waveRef->span = stmt.span;

                    Stmt* ifStmt = AllocateAstNode<Stmt>(m_arena);
                    ifStmt->kind = StmtKind::If;
                    ifStmt->condition = condAnd;
                    ifStmt->statements.push_back(makeAtomicEpStmt(0u, waveRef));
                    ifStmt->span = stmt.span;
                    stmt.statements.push_back(ifStmt);
                }
                else{
                    Expr* hasRef = AllocateAstNode<Expr>(m_arena);
                    hasRef->kind = ExprKind::Identifier;
                    hasRef->text = sp.redHasName;
                    hasRef->span = stmt.span;

                    Expr* accRef = AllocateAstNode<Expr>(m_arena);
                    accRef->kind = ExprKind::Identifier;
                    accRef->text = sp.redVarName;
                    accRef->span = stmt.span;

                    Stmt* ifStmt = AllocateAstNode<Stmt>(m_arena);
                    ifStmt->kind = StmtKind::If;
                    ifStmt->condition = hasRef;
                    ifStmt->statements.push_back(makeAtomicEpStmt(0u, accRef));
                    ifStmt->span = stmt.span;
                    stmt.statements.push_back(ifStmt);
                }
            }
        }
        else{
            auto rewriteOuterGpuForContinue = [&](const auto& self, const Span<Stmt* const> stmts)noexcept -> void{
                for(Stmt* s : stmts){
                    if(!s)
                        continue;
                    if(s->kind == StmtKind::Continue){
                        s->kind = StmtKind::Return;
                        s->expr = nullptr;
                        continue;
                    }
                    if(s->kind == StmtKind::Block || s->kind == StmtKind::If){
                        self(self, s->statements);
                        self(self, s->elseStatements);
                    }
                    else if(s->kind == StmtKind::Switch){
                        for(const SwitchCase& sc : s->switchCases)
                            self(self, sc.statements);
                    }
                }
            };
            rewriteOuterGpuForContinue(rewriteOuterGpuForContinue, stmt.statements);
        }

        m_loopDepth = 0u;
        m_switchDepth = 0u;
        m_inLambda = false;
        m_activeComputeGroupSharedNames.clear();
        if(!checkStatementList(nullptr, *kernel, stmt.statements, gpuScope, errors))
            ok = false;
        m_activeComputeGroupSharedNames = Move(savedGroupSharedNames);
        m_inLambda = savedInLambda;
        m_switchDepth = savedSwitch;
        m_loopDepth = savedLoop;
        m_inGpuContext = savedGpu;

        static constexpr MStringView s_AxisComponentNames[3u] = { "x", "y", "z" };
        for(u8 axis = 0u; axis < dim && axis < axisNames.size(); ++axis){
            const Stmt* axisInitStmt = stmt.gpuForInitStmts[axis];
            const SourceSpan axisSpan = axisInitStmt ? axisInitStmt->span : stmt.span;

            Expr* gpuIdxIdent = AllocateAstNode<Expr>(m_arena);
            gpuIdxIdent->kind = ExprKind::Identifier;
            gpuIdxIdent->text = (dim == 1u) ? MStringView("GpuIndex") : (dim == 2u ? MStringView("GpuIndex2") : MStringView("GpuIndex3"));
            gpuIdxIdent->span = axisSpan;

            Expr* gpuIdxCall = AllocateAstNode<Expr>(m_arena);
            gpuIdxCall->kind = ExprKind::Call;
            gpuIdxCall->lhs = gpuIdxIdent;
            gpuIdxCall->isBuiltinCall = true;
            gpuIdxCall->span = axisSpan;

            Expr* rawIndexExpr = gpuIdxCall;
            if(dim >= 2u){
                Expr* compAccess = AllocateAstNode<Expr>(m_arena);
                compAccess->kind = ExprKind::MemberAccess;
                compAccess->lhs = gpuIdxCall;
                compAccess->text = s_AxisComponentNames[axis];
                compAccess->span = axisSpan;
                rawIndexExpr = compAccess;
            }

            if(axisIdxTypeRefs[axis] && axisIdxBases[axis] != BuiltinTypeSemantics::UInt32ScalarTypeName()){
                Expr* castExpr = AllocateAstNode<Expr>(m_arena);
                castExpr->kind = ExprKind::Cast;
                castExpr->targetType = axisIdxTypeRefs[axis];
                castExpr->lhs = rawIndexExpr;
                castExpr->span = axisSpan;
                rawIndexExpr = castExpr;
            }

            if(stmt.gpuForNeedsStepParam[axis] && !stepParamNames[axis].empty()){
                Expr* stepIdent = AllocateAstNode<Expr>(m_arena);
                stepIdent->kind = ExprKind::Identifier;
                stepIdent->text = stepParamNames[axis];
                stepIdent->span = axisSpan;

                Expr* scaled = AllocateAstNode<Expr>(m_arena);
                scaled->kind = ExprKind::Binary;
                scaled->op = TokenType::Star;
                scaled->text = "*";
                scaled->lhs = rawIndexExpr;
                scaled->rhs = stepIdent;
                scaled->span = axisSpan;
                rawIndexExpr = scaled;
            }

            if(stmt.gpuForNeedsStartParam[axis] && !startParamNames[axis].empty()){
                Expr* startIdent = AllocateAstNode<Expr>(m_arena);
                startIdent->kind = ExprKind::Identifier;
                startIdent->text = startParamNames[axis];
                startIdent->span = axisSpan;

                Expr* shifted = AllocateAstNode<Expr>(m_arena);
                shifted->kind = ExprKind::Binary;
                shifted->op = TokenType::Plus;
                shifted->text = "+";
                shifted->lhs = startIdent;
                shifted->rhs = rawIndexExpr;
                shifted->span = axisSpan;
                rawIndexExpr = shifted;
            }

            Stmt* idxDecl = AllocateAstNode<Stmt>(m_arena);
            idxDecl->kind = StmtKind::VarDecl;
            idxDecl->isConst = true;
            idxDecl->varType = axisIdxTypeRefs[axis];
            idxDecl->name = axisNames[axis];
            idxDecl->expr = rawIndexExpr;
            idxDecl->span = axisSpan;
            idxDecl->isSynthesizedAxisDecl = true;
            kernel->body.push_back(idxDecl);
        }
        for(Stmt* bodyStmt : stmt.statements){
            if(bodyStmt)
                kernel->body.push_back(bodyStmt);
        }

        if(stmt.hasGpuCpuThreshold && kernel->templateParams.empty()){
            m_pendingCpuRunChecks.push_back(PendingCpuRunCheck{
                stmt.span,
                kernel,
                nullptr,
                {},
                MVector<TypeArg>(m_arena),
                "'[cpu_threshold(...)]' on 'gpu_for' body uses shader-only constructs and cannot execute on CPU"
            });
        }

        stmt.synthesizedGpuKernel = kernel;
        m_synthesizedGpuKernels.push_back(kernel);
        break;
    }
    case StmtKind::Diagnostic:{
        for(usize i = 0u; i < stmt.arguments.size(); ++i){
            Expr* arg = stmt.arguments[i];
            if(!arg)
                continue;
            if(!checkExpr(ownerClass, scope, false, method, *arg, errors))
                ok = false;
            const b8 isAfterCond = (stmt.diagnosticKind != DiagnosticKind::Assert) || (i >= 1u);
            if(isAfterCond)
                markStringToPathAdaptation(ownerClass, &method, scope, *arg);
            const b8 isFormatValue = stmt.diagnosticKind == DiagnosticKind::Assert ? i >= 2u : i >= 1u;
            if(isFormatValue){
                if(!inferExprTypeRef(ownerClass, &method, *arg, scope)){
                    const MStringView fmtType = inferExprBaseType(ownerClass, &method, *arg, scope);
                    if(!fmtType.empty()){
                        TypeRef* synthType = AllocateAstNode<TypeRef>(m_arena);
                        synthType->name = fmtType;
                        synthType->span = arg->span;
                        arg->cachedTypeRef = synthType;
                        arg->hasCachedTypeRef = true;
                    }
                }
                markFormatArgWrap(ownerClass, &method, *arg, scope, true);
            }
        }
        break;
    }
    default:
        break;
    }

    return ok;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


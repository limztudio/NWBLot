// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "ast_types.h"
#include "builtin_type_semantics.h"
#include "keyword_semantics.h"

#include <global/numeric_text.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct Stmt;
struct Expr;
struct MethodDecl;
struct ClassDecl;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct LayoutQuery{
    MStringView keyword;
    MStringView cppPrefix;
    MStringView cppSuffix;
    b8 booleanResult;
};

namespace LayoutQueryKind{
    enum Enum : u8{
        Size,
        Alignment,
        Offset,
        StandardLayout,
        TriviallyCopyable,
        CppConstructible,
        NothrowCall,
        kCount,
    };
}

inline constexpr Array<LayoutQuery, LayoutQueryKind::kCount> s_LayoutQueries = {{
    { .keyword = "size_of",               .cppPrefix = "sizeof(",                                .cppSuffix = ")",                        .booleanResult = false },
    { .keyword = "align_of",              .cppPrefix = "alignof(",                               .cppSuffix = ")",                        .booleanResult = false },
    { .keyword = "offset_of",             .cppPrefix = "[]()constexpr{ using AdhdLayoutType = ", .cppSuffix = "; return offsetof(AdhdLayoutType, ", .booleanResult = false },
    { .keyword = "is_standard_layout",    .cppPrefix = "::IsStandardLayout_V<",                  .cppSuffix = ">",                        .booleanResult = true  },
    { .keyword = "is_trivially_copyable", .cppPrefix = "::IsTriviallyCopyable_V<",               .cppSuffix = ">",                        .booleanResult = true  },
    { .keyword = "is_cpp_constructible",  .cppPrefix = "",                                       .cppSuffix = "",                         .booleanResult = true  },
    { .keyword = "is_nothrow_call",       .cppPrefix = "",                                       .cppSuffix = "",                         .booleanResult = true  },
}};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace ExprKind{
    enum Enum : u8{
        IntegerLiteral,
        FloatLiteral,
        DoubleLiteral,
        HalfLiteral,
        BoolLiteral,
        StringLiteral,
        Identifier,
        ThisMember,
        MemberAccess,
        ScopeAccess,
        Call,
        Index,
        Unary,
        Binary,
        Cast,
        BitCast,
        LayoutQuery,
        Lambda,
    };
};

struct LiteralTokenInfo{
    TokenType::Enum tokenType;
    ExprKind::Enum exprKind;
    MStringView adhdTypeName;
};

inline constexpr Array<LiteralTokenInfo, 5> s_LiteralTokens = {{
    { .tokenType = TokenType::IntegerLiteral, .exprKind = ExprKind::IntegerLiteral, .adhdTypeName = ""           },
    { .tokenType = TokenType::FloatLiteral,   .exprKind = ExprKind::FloatLiteral,   .adhdTypeName = "f32"        },
    { .tokenType = TokenType::DoubleLiteral,  .exprKind = ExprKind::DoubleLiteral,  .adhdTypeName = "f64"        },
    { .tokenType = TokenType::HalfLiteral,    .exprKind = ExprKind::HalfLiteral,    .adhdTypeName = "f16"        },
    { .tokenType = TokenType::StringLiteral,  .exprKind = ExprKind::StringLiteral,  .adhdTypeName = "StringView" },
}};

[[nodiscard]] constexpr b8 IsLiteralExprKind(const ExprKind::Enum kind)noexcept{
    if(kind == ExprKind::BoolLiteral)
        return true;
    for(const LiteralTokenInfo& entry : s_LiteralTokens){
        if(kind == entry.exprKind)
            return true;
    }
    return false;
}

[[nodiscard]] constexpr b8 IsAlwaysRvalueExprKind(const ExprKind::Enum kind)noexcept{
    if(IsLiteralExprKind(kind))
        return true;
    switch(kind){
    case ExprKind::ScopeAccess:
    case ExprKind::Binary:
    case ExprKind::Cast:
    case ExprKind::BitCast:
    case ExprKind::LayoutQuery:
    case ExprKind::Lambda:
        return true;
    default:
        return false;
    }
}

struct CastKeywordInfo{
    MStringView keyword;
    ExprKind::Enum exprKind;
};

inline constexpr Array<CastKeywordInfo, 2> s_CastKeywords = {{
    { .keyword = "cast",     .exprKind = ExprKind::Cast    },
    { .keyword = "bit_cast", .exprKind = ExprKind::BitCast },
}};

[[nodiscard]] constexpr b8 TryParseCastKeyword(const MStringView text, ExprKind::Enum& outKind)noexcept{
    for(const CastKeywordInfo& entry : s_CastKeywords){
        if(text == entry.keyword){
            outKind = entry.exprKind;
            return true;
        }
    }
    return false;
}

[[nodiscard]] constexpr b8 TryMapLiteralTokenToExprKind(const TokenType::Enum tokenType, ExprKind::Enum& outKind)noexcept{
    for(const LiteralTokenInfo& entry : s_LiteralTokens){
        if(tokenType == entry.tokenType){
            outKind = entry.exprKind;
            return true;
        }
    }
    return false;
}

[[nodiscard]] constexpr MStringView LookupFixedLiteralExprTypeName(const ExprKind::Enum kind)noexcept{
    if(kind == ExprKind::BoolLiteral)
        return BuiltinTypeSemantics::BoolScalarTypeName();
    for(const LiteralTokenInfo& entry : s_LiteralTokens){
        if(kind == entry.exprKind)
            return entry.adhdTypeName;
    }
    return {};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct LambdaCapture{
    ParamPassingMode::Enum mode = ParamPassingMode::None;
    MStringView name;
    SourceSpan span;
    b8 isGlobalConstant = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ParamDecl{
    ParamPassingMode::Enum mode = ParamPassingMode::None;
    TypeRef* type = nullptr;
    MStringView name;
    SourceSpan span;
    MStringView shaderSemantic;
    MStringView vkLocationText;
    u8 shaderInterpolationMask = 0u;
    b8 hasVkLocation = false;
    b8 isRowMajor = false;
    b8 isGloballyCoherent = false;
    b8 isShaderPayload = false;
    b8 retainsBorrow = false;
    b8 cppConstReference = false;
    b8 forwardsArgument = false;
    b8 copiesArgument = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct Expr{
    ExprKind::Enum kind = ExprKind::Identifier;
    LayoutQueryKind::Enum layoutQuery = LayoutQueryKind::kCount;
    SourceSpan span;
    MStringView text;
    MStringView resolvedSimdType;
    MStringView resolvedUnalignedType;
    MStringView resolvedScalarType;
    MStringView resolvedCppNamespace;
    MStringView resolvedCppExportName;
    Expr* lhs = nullptr;
    Expr* rhs = nullptr;
    TypeRef* targetType = nullptr;
    MVector<TypeArg> callTemplateArgs;
    MVector<TypeArg> deducedTemplateArgs;
    MVector<Expr*> arguments;
    MVector<MStringView> scopeChain;
    MVector<LambdaCapture> lambdaCaptures;
    MVector<ParamDecl> lambdaParams;
    TypeRef* lambdaReturnType = nullptr;
    MVector<Stmt*> lambdaBody;
    TokenType::Enum op = TokenType::EndOfFile;
    b8 isPostfix = false;
    b8 isSwizzle = false;
    b8 moveAtLastUse = false;
    b8 adaptToTChar = false;
    b8 adaptToByteView = false;
    b8 isPointerMemberAccess = false;
    b8 isNotNullRebind = false;
    b8 derefNotNull = false;
    b8 isMutArg = false;
    b8 isRetainedArg = false;
    b8 injectScratchArena = false;
    b8 injectClassArena = false;
    b8 returnsFromThisArena = false;
    b8 lambdaUsesScratchArena = false;
    b8 lambdaUsesTaskScope = false;
    b8 lambdaInjectsCallerArena = false;
    b8 lambdaAllowsUnwind = false;
    b8 useAdhdAssign = false;
    b8 useAdhdWrappedClassAssign = false;
    b8 useAdhdWrappedScratchAssign = false;
    b8 useAdhdMapIndex = false;
    b8 hasMutLocalCapture = false;
    b8 hasMutContainerCapture = false;
    b8 isVectorRawIndex = false;
    b8 isMatrixRowIndex = false;
    b8 isBuiltinCall = false;
    b8 isUserCallableCall = false;
    b8 isBuiltinConstant = false;
    b8 isNamespaceScopedSymbol = false;
    b8 isStringSubstr = false;
    b8 isStringByteRead = false;
    b8 isStringByteConstRef = false;
    b8 isStringByteMutRef = false;
    b8 wrapInSimdResult = false;
    b8 wrapInNotNull = false;
    b8 unwrapSimdResultValue = false;
    u8 formatArgWrapKind = 0u;
    b8 isVectorBoolOp = false;
    const TypeRef* wrapInFuncType = nullptr;
    const MethodDecl* resolvedCallee = nullptr;
    const MethodDecl* resolvedGpuKernel = nullptr;
    const ClassDecl* resolvedGpuPipeline = nullptr;
    u32 resolvedGpuResourceCount = 0u;
    u32 resolvedGpuVertexAttrCount = 0u;
    struct GpuKernelCallKind{
        enum Enum : u8{
            None,
            Dispatch,
            DispatchVariant,
            DispatchIndirect,
            DispatchIndirectVariant,
            DispatchGroups,
            DispatchGroupsVariant,
            Draw,
            DrawVariant,
            DrawIndexed,
            DrawIndexedVariant,
            DrawIndirect,
            DrawIndirectVariant,
            DrawIndexedIndirect,
            DrawIndexedIndirectVariant,
            DispatchMesh,
            DispatchMeshVariant,
            DispatchMeshIndirect,
            DispatchMeshIndirectVariant,
            DispatchRays,
            DispatchRaysVariant,
            PackParams,
            ParamsByteSize,
            CollectResources,
            ShaderId,
            BuildVertexAttributes,
            RunCpu,
            RunCpuParallel,
        };
    };
    GpuKernelCallKind::Enum gpuKernelCallKind = GpuKernelCallKind::None;
    b8 isGpuHandleIndex = false;
    b8 semanticChecked = false;
    mutable b8 hasCachedTypeRef = false;
    mutable const TypeRef* cachedTypeRef = nullptr;

    [[nodiscard]] constexpr b8 isGpuHostIntrinsic()const noexcept{
        return gpuKernelCallKind != GpuKernelCallKind::None;
    }

    [[nodiscard]] constexpr b8 isGpuCpuRun()const noexcept{
        return gpuKernelCallKind == GpuKernelCallKind::RunCpu || gpuKernelCallKind == GpuKernelCallKind::RunCpuParallel;
    }

    [[nodiscard]] constexpr b8 isGpuTargetArg0()const noexcept{
        switch(gpuKernelCallKind){
        case GpuKernelCallKind::PackParams:
        case GpuKernelCallKind::ParamsByteSize:
        case GpuKernelCallKind::CollectResources:
        case GpuKernelCallKind::ShaderId:
        case GpuKernelCallKind::BuildVertexAttributes:
        case GpuKernelCallKind::RunCpu:
        case GpuKernelCallKind::RunCpuParallel:
            return true;
        default:
            return false;
        }
    }

    [[nodiscard]] constexpr usize gpuTargetArgIndex()const noexcept{
        return isGpuTargetArg0() ? 0u : 1u;
    }

    [[nodiscard]] constexpr b8 isGpuDispatchLike()const noexcept{
        return isGpuHostIntrinsic() && !isGpuCpuRun();
    }


public:
    explicit Expr(MetaArena& arena)noexcept
        : callTemplateArgs(arena)
        , deducedTemplateArgs(arena)
        , arguments(arena)
        , scopeChain(arena)
        , lambdaCaptures(arena)
        , lambdaParams(arena)
        , lambdaBody(arena)
    {}
};

[[nodiscard]] constexpr b8 IsParallelWaitCallExpr(const Expr* expr)noexcept{
    return expr && expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::Identifier && KeywordSemantics::IsParallelWaitKeyword(expr->lhs->text);
}

constexpr void PromoteStringByteReadToConstRef(Expr& expr)noexcept{
    if(expr.isStringByteRead){
        expr.isStringByteRead = false;
        expr.isStringByteConstRef = true;
    }
}

[[nodiscard]] inline Expr* AllocateSignedIntegerLiteral(MetaArena& arena, const i64 val){
    const u64 absVal = (val < 0)
        ? (0ull - static_cast<u64>(val))
        : static_cast<u64>(val);
    Array<char, s_UsizeDecimalDigitCount> valBuf = {};
    const AStringView digits = FormatDecimal(static_cast<usize>(absVal), valBuf);

    Expr* lit = AllocateAstNode<Expr>(arena);
    lit->kind = ExprKind::IntegerLiteral;
    lit->text = InternArenaString(arena, digits);
    if(val >= 0)
        return lit;

    Expr* neg = AllocateAstNode<Expr>(arena);
    neg->kind = ExprKind::Unary;
    neg->op = TokenType::Minus;
    neg->text = InternArenaString(arena, "-");
    neg->rhs = lit;
    return neg;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


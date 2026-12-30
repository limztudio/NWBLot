// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "ast_types.h"
#include "builtin_type_semantics.h"
#include "keyword_semantics.h"
#include "operator_semantics.h"

#include <global/numeric_text.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct Stmt;
struct Expr;
struct MethodDecl;
struct ClassDecl;
struct InterfaceDecl;
struct GpuTemplateInstantiation;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct GpuLaunchResource{
    usize index;
    MStringView path;
    b8 writable;
};

struct GpuLaunchOverlapCheck{
    usize first;
    usize second;
    const GpuLaunchOverlapCheck* next;
    Span<const GpuLaunchResource> resources{};
};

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
};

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


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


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


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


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
    const TypeRef* capturedType = nullptr;
    const Stmt* resolvedDecl = nullptr;
    b8 isGlobalConstant = false;
    b8 isNotNullLocal = false;
    b8 isThisCapture = false;
    b8 capturedSourceIsConst = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ParamDecl{
    ParamPassingMode::Enum mode = ParamPassingMode::None;
    TypeRef* type = nullptr;
    MStringView name;
    SourceSpan span;
    MStringView shaderSemantic;
    u8 shaderInterpolationMask = 0u;
    GeometryInputPrimitiveKind::Enum geometryInputPrimitive = GeometryInputPrimitiveKind::None;
    b8 isGloballyCoherent = false;
    b8 isShaderPayload = false;
    b8 isShaderRecord = false;
    b8 isPatchConstantInput = false;
    b8 retainsBorrow = false;
    b8 cppConstReference = false;
    b8 forwardsArgument = false;
    b8 copiesArgument = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct Expr{
    struct GpuKernelCallKind{
        enum Enum : u8{
            None,
            Dispatch,
            DispatchVariant,
            DispatchAuto,
            DispatchAutoVariant,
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
            DispatchRaysIndirect,
            DispatchRaysIndirectVariant,
            PackParams,
            ParamsByteSize,
            CollectResources,
            ShaderId,
            WaveSize,
            SpecConst,
            SpecConstId,
            BuildSpecializations,
            BuildVertexAttributes,
            PipelineStateKey,
            BuildRenderState,
            BuildPipelineDesc,
            BuildFramebufferInfo,
            BuildRayTracingStateConfig,
            VariantName,
            RunCpu,
            RunCpuParallel,
            LoadMaterial,
            DispatchInterface,
            RegisterCpuInterface,
            UnregisterCpuInterface,
            ClearCpuInterface,
            InterfaceStateByteSize,
            PackInterfaceState,
            UnpackInterfaceState,
        };
    };
    struct MaterialIntrinsicKind{
        enum Enum : u8{
            None = 0u,
            LayoutHash,
            ConstantByteSize,
            MutableByteSize,
            PackConstant,
            UnpackConstant,
            PackMutable,
            UnpackMutable,
            PackMutablePatch,
        };
    };

    struct GpuKernelCallKindDesc{
        MStringView baseMethodName{};
        MStringView variantMethodName{};
        u8 pipelineTypedCastArgCount = 0u;
        u8 indirectScalarCount = 0u;
        i8 signedCastArgOffset = -1;
        b8 isTargetArg0 = false;
        b8 isValueReturning = false;
        b8 isPipelineStateBuilder = false;
        b8 isVariant = false;
        b8 isIndirectGraphics = false;
        b8 isComputeIndirect = false;
        b8 isRayIndirect = false;
        b8 isMeshLaunch = false;
        b8 isRayLaunch = false;
        b8 isPipelineOnlyLaunch = false;
        b8 isCpuRun = false;

        [[nodiscard]] constexpr b8 isDraw()const noexcept{
            return isPipelineOnlyLaunch && !isMeshLaunch && !isRayLaunch;
        }

        [[nodiscard]] constexpr b8 isIndirect()const noexcept{
            return isComputeIndirect || isIndirectGraphics || isRayIndirect;
        }
    };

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
    b8 useAdhdSwap = false;
    b8 hasMutLocalCapture = false;
    b8 hasMutContainerCapture = false;
    b8 isVectorRawIndex = false;
    b8 isMatrixRowIndex = false;
    b8 isBuiltinCall = false;
    b8 isUserCallableCall = false;
    b8 isFuncInvocation = false;
    b8 isBuiltinConstant = false;
    b8 isNamespaceScopedSymbol = false;
    b8 hasLeadingScope = false;
    b8 isStringSubstr = false;
    b8 isStringByteRead = false;
    b8 isStringByteConstRef = false;
    b8 isStringByteMutRef = false;
    b8 wrapInSimdResult = false;
    b8 wrapInNotNull = false;
    b8 unwrapSimdResultValue = false;
    u8 formatArgWrapKind = 0u;
    u8 lambdaKernelSemanticMask = 0u;
    b8 isVectorBoolOp = false;
    const TypeRef* wrapInFuncType = nullptr;
    MethodDecl* resolvedCallee = nullptr;
    const Stmt* resolvedLocalDecl = nullptr;
    const MethodDecl* resolvedGpuKernel = nullptr;
    const ClassDecl* resolvedGpuPipeline = nullptr;
    const GpuTemplateInstantiation* resolvedGpuTemplateInst = nullptr;
    ClassDecl* resolvedMaterialInterface = nullptr;
    const InterfaceDecl* resolvedDispatchInterface = nullptr;
    const ClassDecl* resolvedDispatchImplClass = nullptr;
    const ClassDecl* resolvedExportClass = nullptr;
    u32 resolvedGpuResourceCount = 0u;
    u32 resolvedGpuVertexAttrCount = 0u;
    u32 resolvedGpuSpecConstCount = 0u;
    u32 gpuVariantAxisArgCount = 0u;
    MStringView gpuVariantStageName;
    const Stmt* resolvedSpecConstDecl = nullptr;
    b8 hasGpuSpecConstArg = false;

    MaterialIntrinsicKind::Enum materialIntrinsicKind = MaterialIntrinsicKind::None;
    GpuKernelCallKind::Enum gpuKernelCallKind = GpuKernelCallKind::None;
    const GpuLaunchOverlapCheck* gpuLaunchOverlapChecks = nullptr;
    b8 isGpuGraphLaunch = false;
    b8 isGpuDispatchInterfaceStateful = false;
    b8 isGpuDispatchInterfaceMutable = false;
    b8 isGpuHandleIndex = false;
    b8 isReadOnlyGpuView = false;
    b8 semanticChecked = false;
    mutable b8 hasCachedTypeRef = false;
    mutable const TypeRef* cachedTypeRef = nullptr;

    [[nodiscard]] static constexpr const GpuKernelCallKindDesc& GetGpuKernelCallKindDesc(const GpuKernelCallKind::Enum kind)noexcept{
        static constexpr GpuKernelCallKindDesc s_None{};
        static constexpr Array<GpuKernelCallKindDesc, 47u> s_Descs = {{
            {},
            { "Dispatch", {}, 0u, 0u, -1, false, true },
            { "Dispatch", "DispatchVariant", 0u, 0u, -1, false, true, false, true },
            { "Dispatch", {}, 0u, 0u, -1, false, true },
            { "Dispatch", "DispatchVariant", 0u, 0u, -1, false, true, false, true },
            { "DispatchIndirect", {}, 0u, 1u, -1, false, true, false, false, false, true },
            { "DispatchIndirect", "DispatchIndirectVariant", 0u, 1u, -1, false, true, false, true, false, true },
            { "DispatchGroups", {}, 3u, 0u, -1, false, true },
            { "DispatchGroups", "DispatchGroupsVariant", 3u, 0u, -1, false, true, false, true },
            { "Draw", {}, 4u, 0u, -1, false, true, false, false, false, false, false, false, false, true },
            { "Draw", "DrawVariant", 4u, 0u, -1, false, true, false, true, false, false, false, false, false, true },
            { "DrawIndexed", {}, 5u, 0u, 3, false, true, false, false, false, false, false, false, false, true },
            { "DrawIndexed", "DrawIndexedVariant", 5u, 0u, 3, false, true, false, true, false, false, false, false, false, true },
            { "DrawIndirect", {}, 0u, 2u, -1, false, true, false, false, true, false, false, false, false, true },
            { "DrawIndirect", "DrawIndirectVariant", 0u, 2u, -1, false, true, false, true, true, false, false, false, false, true },
            { "DrawIndexedIndirect", {}, 0u, 2u, -1, false, true, false, false, true, false, false, false, false, true },
            { "DrawIndexedIndirect", "DrawIndexedIndirectVariant", 0u, 2u, -1, false, true, false, true, true, false, false, false, false, true },
            { "DispatchMesh", {}, 3u, 0u, -1, false, true, false, false, false, false, false, true, false, true },
            { "DispatchMesh", "DispatchMeshVariant", 3u, 0u, -1, false, true, false, true, false, false, false, true, false, true },
            { "DispatchMeshIndirect", {}, 0u, 2u, -1, false, true, false, false, true, false, false, true, false, true },
            { "DispatchMeshIndirect", "DispatchMeshIndirectVariant", 0u, 2u, -1, false, true, false, true, true, false, false, true, false, true },
            { "DispatchRays", {}, 3u, 0u, -1, false, true, false, false, false, false, false, false, true, true },
            { "DispatchRays", "DispatchRaysVariant", 3u, 0u, -1, false, true, false, true, false, false, false, false, true, true },
            { "DispatchRaysIndirect", {}, 0u, 1u, -1, false, true, false, false, false, false, true, false, true, true },
            { "DispatchRaysIndirect", "DispatchRaysIndirectVariant", 0u, 1u, -1, false, true, false, true, false, false, true, false, true, true },
            { {}, {}, 0u, 0u, -1, true, true },
            { {}, {}, 0u, 0u, -1, true, true },
            { {}, {}, 0u, 0u, -1, true, true },
            { {}, {}, 0u, 0u, -1, true, true },
            { {}, {}, 0u, 0u, -1, true, true },
            { {}, {}, 0u, 0u, -1, true, true },
            { {}, {}, 0u, 0u, -1, true, true },
            { {}, {}, 0u, 0u, -1, true, true },
            { {}, {}, 0u, 0u, -1, true, true },
            { {}, {}, 0u, 0u, -1, true, true },
            { "::BuildRenderState<", {}, 0u, 0u, -1, true, true, true },
            { "::BuildPipelineDesc<", {}, 0u, 0u, -1, true, true, true },
            { "::BuildFramebufferInfo<", {}, 0u, 0u, -1, true, true, true },
            { "::BuildRayTracingStateConfig<", {}, 0u, 0u, -1, true, true, true },
            { {}, {}, 0u, 0u, -1, true, true },
            { "RunCpu", {}, 3u, 0u, -1, true, false, false, false, false, false, false, false, false, false, true },
            { "RunCpuWith", {}, 3u, 0u, -1, true, false, false, false, false, false, false, false, false, false, true },
            {},
            {},
            {},
            {},
            {},
        }};
        const usize idx = static_cast<usize>(kind);
        return idx < s_Descs.size() ? s_Descs[idx] : s_None;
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

    [[nodiscard]] constexpr b8 isGpuLoadMaterial()const noexcept{
        return gpuKernelCallKind == GpuKernelCallKind::LoadMaterial;
    }

    [[nodiscard]] constexpr b8 isGpuDispatchInterface()const noexcept{
        return gpuKernelCallKind == GpuKernelCallKind::DispatchInterface;
    }

    [[nodiscard]] constexpr b8 isGpuHostIntrinsic()const noexcept{
        return gpuKernelCallKind != GpuKernelCallKind::None && gpuKernelCallKind != GpuKernelCallKind::LoadMaterial && gpuKernelCallKind != GpuKernelCallKind::DispatchInterface && gpuKernelCallKind != GpuKernelCallKind::InterfaceStateByteSize;
    }

    [[nodiscard]] constexpr b8 hasCpuOnlyLowering()const noexcept{
        return injectScratchArena || injectClassArena || returnsFromThisArena || useAdhdMapIndex || isStringSubstr || adaptToTChar || adaptToByteView || formatArgWrapKind != 0u;
    }

    [[nodiscard]] constexpr b8 isGpuCpuRun()const noexcept{
        return GetGpuKernelCallKindDesc(gpuKernelCallKind).isCpuRun;
    }

    [[nodiscard]] constexpr b8 isGpuTargetArg0()const noexcept{
        return GetGpuKernelCallKindDesc(gpuKernelCallKind).isTargetArg0;
    }

    [[nodiscard]] constexpr usize gpuTargetArgIndex()const noexcept{
        return isGpuTargetArg0() ? 0u : 1u;
    }

    [[nodiscard]] constexpr b8 isGpuDispatchLike()const noexcept{
        return isGpuHostIntrinsic() && !isGpuCpuRun();
    }

    [[nodiscard]] constexpr b8 isDirectGpuLaunch()const noexcept{
        return !isGpuGraphLaunch && gpuKernelCallKind >= GpuKernelCallKind::Dispatch && gpuKernelCallKind <= GpuKernelCallKind::DispatchRaysIndirectVariant;
    }
};

struct GpuHostIntrinsicInfo{
    MStringView name;
    Expr::GpuKernelCallKind::Enum kind = Expr::GpuKernelCallKind::None;
    b8 isGraph = false;
};

inline constexpr Array<GpuHostIntrinsicInfo, 63u> s_GpuHostIntrinsics = {{
    { "GpuPackParams",                  Expr::GpuKernelCallKind::PackParams,                  false },
    { "GpuParamsByteSize",              Expr::GpuKernelCallKind::ParamsByteSize,              false },
    { "GpuCollectResources",            Expr::GpuKernelCallKind::CollectResources,            false },
    { "GpuShaderId",                    Expr::GpuKernelCallKind::ShaderId,                    false },
    { "GpuWaveSize",                    Expr::GpuKernelCallKind::WaveSize,                    false },
    { "GpuSpecConst",                   Expr::GpuKernelCallKind::SpecConst,                   false },
    { "GpuSpecConstId",                 Expr::GpuKernelCallKind::SpecConstId,                 false },
    { "GpuBuildSpecializations",        Expr::GpuKernelCallKind::BuildSpecializations,        false },
    { "GpuBuildVertexAttributes",       Expr::GpuKernelCallKind::BuildVertexAttributes,       false },
    { "GpuPipelineStateKey",            Expr::GpuKernelCallKind::PipelineStateKey,            false },
    { "GpuBuildRenderState",            Expr::GpuKernelCallKind::BuildRenderState,            false },
    { "GpuBuildPipelineDesc",           Expr::GpuKernelCallKind::BuildPipelineDesc,           false },
    { "GpuBuildFramebufferInfo",        Expr::GpuKernelCallKind::BuildFramebufferInfo,        false },
    { "GpuBuildRayTracingStateConfig",  Expr::GpuKernelCallKind::BuildRayTracingStateConfig,  false },
    { "GpuVariantName",                 Expr::GpuKernelCallKind::VariantName,                 false },
    { "GpuRunCpu",                      Expr::GpuKernelCallKind::RunCpu,                      false },
    { "GpuRunCpuParallel",              Expr::GpuKernelCallKind::RunCpuParallel,              false },
    { "GpuDispatch",                    Expr::GpuKernelCallKind::Dispatch,                    false },
    { "GpuDispatchVariant",             Expr::GpuKernelCallKind::DispatchVariant,             false },
    { "GpuDispatchAuto",                Expr::GpuKernelCallKind::DispatchAuto,                false },
    { "GpuDispatchAutoVariant",         Expr::GpuKernelCallKind::DispatchAutoVariant,         false },
    { "GpuDispatchIndirect",            Expr::GpuKernelCallKind::DispatchIndirect,            false },
    { "GpuDispatchIndirectVariant",     Expr::GpuKernelCallKind::DispatchIndirectVariant,     false },
    { "GpuDispatchGroups",              Expr::GpuKernelCallKind::DispatchGroups,              false },
    { "GpuDispatchGroupsVariant",       Expr::GpuKernelCallKind::DispatchGroupsVariant,       false },
    { "GpuDraw",                        Expr::GpuKernelCallKind::Draw,                        false },
    { "GpuDrawVariant",                 Expr::GpuKernelCallKind::DrawVariant,                 false },
    { "GpuDrawIndexed",                 Expr::GpuKernelCallKind::DrawIndexed,                 false },
    { "GpuDrawIndexedVariant",          Expr::GpuKernelCallKind::DrawIndexedVariant,          false },
    { "GpuDrawIndirect",                Expr::GpuKernelCallKind::DrawIndirect,                false },
    { "GpuDrawIndirectVariant",         Expr::GpuKernelCallKind::DrawIndirectVariant,         false },
    { "GpuDrawIndexedIndirect",         Expr::GpuKernelCallKind::DrawIndexedIndirect,         false },
    { "GpuDrawIndexedIndirectVariant",  Expr::GpuKernelCallKind::DrawIndexedIndirectVariant,  false },
    { "GpuDispatchMesh",                Expr::GpuKernelCallKind::DispatchMesh,                false },
    { "GpuDispatchMeshVariant",         Expr::GpuKernelCallKind::DispatchMeshVariant,         false },
    { "GpuDispatchMeshIndirect",        Expr::GpuKernelCallKind::DispatchMeshIndirect,        false },
    { "GpuDispatchMeshIndirectVariant", Expr::GpuKernelCallKind::DispatchMeshIndirectVariant, false },
    { "GpuDispatchRays",                Expr::GpuKernelCallKind::DispatchRays,                false },
    { "GpuDispatchRaysVariant",         Expr::GpuKernelCallKind::DispatchRaysVariant,         false },
    { "GpuDispatchRaysIndirect",        Expr::GpuKernelCallKind::DispatchRaysIndirect,        false },
    { "GpuDispatchRaysIndirectVariant", Expr::GpuKernelCallKind::DispatchRaysIndirectVariant, false },
    { "GpuGraphDispatch",                    Expr::GpuKernelCallKind::Dispatch,                    true },
    { "GpuGraphDispatchVariant",             Expr::GpuKernelCallKind::DispatchVariant,             true },
    { "GpuGraphDispatchIndirect",            Expr::GpuKernelCallKind::DispatchIndirect,            true },
    { "GpuGraphDispatchIndirectVariant",     Expr::GpuKernelCallKind::DispatchIndirectVariant,     true },
    { "GpuGraphDispatchGroups",              Expr::GpuKernelCallKind::DispatchGroups,              true },
    { "GpuGraphDispatchGroupsVariant",       Expr::GpuKernelCallKind::DispatchGroupsVariant,       true },
    { "GpuGraphDraw",                        Expr::GpuKernelCallKind::Draw,                        true },
    { "GpuGraphDrawVariant",                 Expr::GpuKernelCallKind::DrawVariant,                 true },
    { "GpuGraphDrawIndexed",                 Expr::GpuKernelCallKind::DrawIndexed,                 true },
    { "GpuGraphDrawIndexedVariant",          Expr::GpuKernelCallKind::DrawIndexedVariant,          true },
    { "GpuGraphDrawIndirect",                Expr::GpuKernelCallKind::DrawIndirect,                true },
    { "GpuGraphDrawIndirectVariant",         Expr::GpuKernelCallKind::DrawIndirectVariant,         true },
    { "GpuGraphDrawIndexedIndirect",         Expr::GpuKernelCallKind::DrawIndexedIndirect,         true },
    { "GpuGraphDrawIndexedIndirectVariant",  Expr::GpuKernelCallKind::DrawIndexedIndirectVariant,  true },
    { "GpuGraphDispatchMesh",                Expr::GpuKernelCallKind::DispatchMesh,                true },
    { "GpuGraphDispatchMeshVariant",         Expr::GpuKernelCallKind::DispatchMeshVariant,         true },
    { "GpuGraphDispatchMeshIndirect",        Expr::GpuKernelCallKind::DispatchMeshIndirect,        true },
    { "GpuGraphDispatchMeshIndirectVariant", Expr::GpuKernelCallKind::DispatchMeshIndirectVariant, true },
    { "GpuGraphDispatchRays",                Expr::GpuKernelCallKind::DispatchRays,                true },
    { "GpuGraphDispatchRaysVariant",         Expr::GpuKernelCallKind::DispatchRaysVariant,         true },
    { "GpuGraphDispatchRaysIndirect",        Expr::GpuKernelCallKind::DispatchRaysIndirect,        true },
    { "GpuGraphDispatchRaysIndirectVariant", Expr::GpuKernelCallKind::DispatchRaysIndirectVariant, true },
}};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] constexpr const GpuHostIntrinsicInfo* FindGpuHostIntrinsic(const MStringView fnName)noexcept{
    for(const GpuHostIntrinsicInfo& info : s_GpuHostIntrinsics){
        if(info.name == fnName)
            return &info;
    }
    return nullptr;
}

[[nodiscard]] constexpr b8 IsParallelWaitCallExpr(const Expr* expr)noexcept{
    return expr && expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::Identifier && KeywordSemantics::IsParallelWaitKeyword(expr->lhs->text);
}

constexpr void PromoteStringByteReadToConstRef(Expr& expr)noexcept{
    if(expr.isStringByteRead){
        expr.isStringByteRead = false;
        expr.isStringByteConstRef = true;
    }
}

[[nodiscard]] inline TypeRef* CloneTypeRef(MetaArena& arena, const TypeRef* const src, b8 internStrings = false);

[[nodiscard]] inline Expr* MakeUnsignedLiteralExpr(MetaArena& arena, const u64 value, const SourceSpan span = {}, const b8 appendUnsignedSuffix = false, const b8 wide = false){
    Array<char, s_UsizeDecimalDigitCount + 2u> valBuf = {};
    const AStringView digits = FormatDecimal(static_cast<usize>(value), valBuf);
    MString text(arena);
    text.append(digits.data(), digits.size());
    if(appendUnsignedSuffix)
        text.push_back('u');
    if(wide)
        text.append("ll");
    Expr* lit = AllocateAstNode<Expr>(arena);
    lit->kind = ExprKind::IntegerLiteral;
    lit->text = InternArenaString(arena, MStringView(text.data(), text.size()));
    lit->span = span;
    return lit;
}

[[nodiscard]] inline Expr* AllocateSignedIntegerLiteral(MetaArena& arena, const i64 value, const SourceSpan span = {}, const b8 wide = false){
    if(value >= 0)
        return MakeUnsignedLiteralExpr(arena, static_cast<u64>(value), span, false, wide);
    const b8 minimum = value == Limit<i64>::s_Min || (!wide && value == Limit<i32>::s_Min);
    const u64 magnitude = 0ull - static_cast<u64>(value);
    Expr* neg = AllocateAstNode<Expr>(arena);
    neg->kind = ExprKind::Unary;
    neg->op = TokenType::Minus;
    neg->text = "-";
    neg->span = span;
    neg->lhs = MakeUnsignedLiteralExpr(arena, magnitude - (minimum ? 1u : 0u), span, false, wide);
    if(!minimum)
        return neg;
    Expr* difference = AllocateAstNode<Expr>(arena);
    difference->kind = ExprKind::Binary;
    difference->op = TokenType::Minus;
    difference->text = "-";
    difference->span = span;
    difference->lhs = neg;
    difference->rhs = MakeUnsignedLiteralExpr(arena, 1u, span, false, wide);
    return difference;
}

[[nodiscard]] inline Expr* MakeBoolLiteralExpr(MetaArena& arena, const MStringView text, const SourceSpan span = {}){
    Expr* lit = AllocateAstNode<Expr>(arena);
    lit->kind = ExprKind::BoolLiteral;
    lit->text = InternArenaString(arena, text);
    lit->span = span;
    return lit;
}

[[nodiscard]] inline Expr* MakeIdentifierExpr(MetaArena& arena, const MStringView name, const SourceSpan span = {}){
    Expr* id = AllocateAstNode<Expr>(arena);
    id->kind = ExprKind::Identifier;
    id->text = InternArenaString(arena, name);
    id->span = span;
    return id;
}

[[nodiscard]] inline Expr* CloneConstantExpr(MetaArena& arena, const Expr* const src, const b8 internStrings = false){
    if(!src)
        return nullptr;
    Expr* dst = AllocateAstNode<Expr>(arena);
    dst->kind = src->kind;
    dst->layoutQuery = src->layoutQuery;
    dst->op = src->op;
    dst->span = src->span;
    dst->text = internStrings ? InternArenaString(arena, src->text) : src->text;
    dst->isPostfix = src->isPostfix;
    dst->lhs = CloneConstantExpr(arena, src->lhs, internStrings);
    dst->rhs = CloneConstantExpr(arena, src->rhs, internStrings);
    dst->targetType = CloneTypeRef(arena, src->targetType, internStrings);
    if(!src->scopeChain.empty()){
        dst->scopeChain.reserve(src->scopeChain.size());
        for(const MStringView seg : src->scopeChain)
            dst->scopeChain.push_back(internStrings ? InternArenaString(arena, seg) : seg);
    }
    if(!src->arguments.empty()){
        dst->arguments.reserve(src->arguments.size());
        for(const Expr* const arg : src->arguments)
            dst->arguments.push_back(CloneConstantExpr(arena, arg, internStrings));
    }
    return dst;
}

[[nodiscard]] inline TypeRef* CloneTypeRef(MetaArena& arena, const TypeRef* const src, const b8 internStrings){
    if(!src)
        return nullptr;
    TypeRef* dst = AllocateAstNode<TypeRef>(arena);
    dst->name = internStrings ? InternArenaString(arena, src->name) : src->name;
    dst->nestedMemberName = internStrings ? InternArenaString(arena, src->nestedMemberName) : src->nestedMemberName;
    dst->refMode = src->refMode;
    dst->funcCaptureBytes = src->funcCaptureBytes;
    dst->span = src->span;
    dst->isFuncType = src->isFuncType;
    dst->isAuto = src->isAuto;
    if(!src->templateArgs.empty()){
        dst->templateArgs.reserve(src->templateArgs.size());
        for(const TypeArg& targ : src->templateArgs){
            TypeArg copyArg;
            copyArg.type = CloneTypeRef(arena, targ.type, internStrings);
            copyArg.constantExpr = CloneConstantExpr(arena, targ.constantExpr, internStrings);
            dst->templateArgs.push_back(copyArg);
        }
    }
    dst->funcReturnType = CloneTypeRef(arena, src->funcReturnType, internStrings);
    if(!src->funcParams.empty()){
        dst->funcParams.reserve(src->funcParams.size());
        for(const FuncParamType& fp : src->funcParams){
            FuncParamType copyFp;
            copyFp.mode = fp.mode;
            copyFp.type = CloneTypeRef(arena, fp.type, internStrings);
            dst->funcParams.push_back(copyFp);
        }
    }
    return dst;
}

[[nodiscard]] inline TypeRef* CloneTypeRefWithMode(MetaArena& arena, const TypeRef& src, const ParamPassingMode::Enum refMode){
    TypeRef* cloned = CloneTypeRef(arena, &src);
    cloned->refMode = refMode;
    return cloned;
}

[[nodiscard]] constexpr b8 IsSimpleConstantExpr(const Expr& expr)noexcept{
    return expr.kind == ExprKind::IntegerLiteral || expr.kind == ExprKind::BoolLiteral || expr.kind == ExprKind::Identifier;
}

[[nodiscard]] inline b8 ExprsStructurallyEqual(const Expr* const a, const Expr* const b, const b8 compareArgs = true, const u32 depth = 0u)noexcept{
    if(a == b)
        return true;
    if(!a || !b || depth > 32u)
        return false;
    if(a->kind != b->kind || a->op != b->op || a->isPostfix != b->isPostfix || a->layoutQuery != b->layoutQuery || a->text != b->text)
        return false;
    if(a->scopeChain.size() != b->scopeChain.size())
        return false;
    for(usize i = 0u; i < a->scopeChain.size(); ++i){
        if(a->scopeChain[i] != b->scopeChain[i])
            return false;
    }
    if(compareArgs){
        if(a->arguments.size() != b->arguments.size() || a->callTemplateArgs.size() != b->callTemplateArgs.size())
            return false;
        for(usize i = 0u; i < a->arguments.size(); ++i){
            if(!ExprsStructurallyEqual(a->arguments[i], b->arguments[i], true, depth + 1u))
                return false;
        }
    }
    else{
        if((a->targetType != nullptr) != (b->targetType != nullptr))
            return false;
        if(a->targetType && a->targetType->name != b->targetType->name)
            return false;
    }
    return ExprsStructurallyEqual(a->lhs, b->lhs, compareArgs, depth + 1u) && ExprsStructurallyEqual(a->rhs, b->rhs, compareArgs, depth + 1u);
}

inline void FormatConstantExprAdhd(MString& out, const Expr& expr, const u8 parentPrecedence = 0u, const b8 isRightChild = false){
    switch(expr.kind){
    case ExprKind::IntegerLiteral:
    case ExprKind::BoolLiteral:
    case ExprKind::Identifier:
        out.append(expr.text.data(), expr.text.size());
        return;
    case ExprKind::ScopeAccess:
        for(usize i = 0u; i < expr.scopeChain.size(); ++i){
            if(i > 0u)
                out.append("::");
            out.append(expr.scopeChain[i].data(), expr.scopeChain[i].size());
        }
        return;
    case ExprKind::MemberAccess:
        if(expr.lhs)
            FormatConstantExprAdhd(out, *expr.lhs, 15u, false);
        out.push_back('.');
        out.append(expr.text.data(), expr.text.size());
        return;
    case ExprKind::Unary:{
        const Expr* operand = expr.lhs ? expr.lhs : expr.rhs;
        const MStringView sym = OperatorSemantics::MapTokenTypeToOperatorSymbol(expr.op);
        if(parentPrecedence > 11u)
            out.push_back('(');
        if(!expr.isPostfix)
            out.append(sym.data(), sym.size());
        if(operand){
            if(!expr.isPostfix && !sym.empty() && sym[0] == '-' && operand->kind == ExprKind::Unary && operand->op == TokenType::Minus)
                out.push_back(' ');
            FormatConstantExprAdhd(out, *operand, 11u, false);
        }
        if(expr.isPostfix)
            out.append(sym.data(), sym.size());
        if(parentPrecedence > 11u)
            out.push_back(')');
        return;
    }
    case ExprKind::Binary:{
        const u8 prec = OperatorSemantics::BinaryOperatorPrecedence(expr.op);
        const b8 needParens = (parentPrecedence > 0u && (prec < parentPrecedence || (isRightChild && prec == parentPrecedence)))
            || (parentPrecedence == 0u && (expr.op == TokenType::Greater || expr.op == TokenType::GreaterGreater || expr.op == TokenType::GreaterEqual));
        if(needParens)
            out.push_back('(');
        if(expr.lhs)
            FormatConstantExprAdhd(out, *expr.lhs, prec, false);
        const MStringView sym = OperatorSemantics::MapTokenTypeToOperatorSymbol(expr.op);
        out.push_back(' ');
        out.append(sym.data(), sym.size());
        out.push_back(' ');
        if(expr.rhs)
            FormatConstantExprAdhd(out, *expr.rhs, prec, true);
        if(needParens)
            out.push_back(')');
        return;
    }
    case ExprKind::Cast:
        out.append("cast<");
        if(expr.targetType)
            out.append(expr.targetType->name.data(), expr.targetType->name.size());
        out.append(">(");
        if(expr.lhs)
            FormatConstantExprAdhd(out, *expr.lhs, 0u, false);
        out.push_back(')');
        return;
    default:
        out.append(expr.text.data(), expr.text.size());
        return;
    }
}

[[nodiscard]] inline Span<const TypeArg> EffectiveCallTemplateArgs(const Expr& expr)noexcept{
    return !expr.callTemplateArgs.empty() ? Span<const TypeArg>(expr.callTemplateArgs.data(), expr.callTemplateArgs.size()) : Span<const TypeArg>(expr.deducedTemplateArgs.data(), expr.deducedTemplateArgs.size());
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


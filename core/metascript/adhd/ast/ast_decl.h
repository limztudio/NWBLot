// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "ast_stmt.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace ArenaCtorMode{
    enum Enum : u8{
        Default = 0u,
        First = 1u,
        Omit = 2u,
    };
};

struct EnumEntry{
    MStringView name;
    Expr* valueExpr = nullptr;
    SourceSpan span;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] constexpr b8 IsDeclCppExtern(
    const b8 isExtern,
    const b8 isSlangExtern,
    const MStringView cppRequiredHeader,
    const MStringView cppExportName,
    const b8 hasCppExternParent = false
)noexcept{
    return isExtern && (!isSlangExtern || !cppRequiredHeader.empty() || !cppExportName.empty() || hasCppExternParent);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AttributeTargetMask{
    inline constexpr u8 None      = 0u;
    inline constexpr u8 Class     = 1u << 0u;
    inline constexpr u8 Interface = 1u << 1u;
    inline constexpr u8 Enum      = 1u << 2u;
    inline constexpr u8 Field     = 1u << 3u;
    inline constexpr u8 Method    = 1u << 4u;
    inline constexpr u8 Function  = 1u << 5u;
    inline constexpr u8 All       = Class | Interface | Enum | Field | Method | Function;
};

namespace AttributeParamKind{
    enum Enum : u8{
        String = 0u,
        Integer = 1u,
        Float = 2u,
        Bool = 3u,
    };
};

struct AttributeParamDecl{
    MStringView name;
    AttributeParamKind::Enum kind = AttributeParamKind::String;
    b8 hasDefault = false;
    MStringView defaultValue;
    TokenType::Enum defaultKind = TokenType::Identifier;
};

struct AttributeDecl{
    MStringView name;
    u8 targetMask = AttributeTargetMask::All;
    b8 isRepeatable = false;
    MVector<AttributeParamDecl> params;
    SourceSpan span;
    b8 isImported = false;


public:
    explicit AttributeDecl(MetaArena& arena)noexcept
        : params(arena)
    {}
};

struct CustomAttributeArg{
    MStringView paramName;
    MStringView value;
    AttributeParamKind::Enum kind = AttributeParamKind::String;
    SourceSpan span;
};

struct CustomAttribute{
    MStringView name;
    MVector<CustomAttributeArg> arguments;
    SourceSpan span;


public:
    explicit CustomAttribute(MetaArena& arena)noexcept
        : arguments(arena)
    {}
};

struct EnumDecl{
    MStringView name;
    MStringView sizeTypeName;
    MVector<EnumEntry> entries;
    MVector<CustomAttribute> customAttributes;
    SourceSpan span;
    usize underlyingSize = 1u;
    usize underlyingAlign = 1u;
    MStringView cppNamespace;
    MStringView cppExportName;
    MStringView requiredHeader;
    MStringView slangExportName;
    MStringView slangRequiredHeader;
    MStringView importedTopInclude;
    MStringView importedSourceFile;
    b8 isFlag = false;
    b8 isImported = false;
    b8 isExtern = false;
    b8 isSlangExtern = false;
    b8 isDirectCppEnum = false;
    b8 isGpuReachable = false;
    b8 isGpuOnly = false;


public:
    explicit EnumDecl(MetaArena& arena)noexcept
        : entries(arena)
        , customAttributes(arena)
    {}

    [[nodiscard]] constexpr b8 isCppExtern()const noexcept{
        return IsDeclCppExtern(isExtern, isSlangExtern, requiredHeader, cppExportName);
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct TypeAliasDecl{
    MStringView name;
    MVector<TemplateParamDecl> templateParams;
    TypeRef* aliasedType = nullptr;
    SourceSpan span;
    MStringView cppNamespace;
    MStringView cppExportName;
    MStringView requiredHeader;
    MStringView slangExportName;
    MStringView slangRequiredHeader;
    MStringView importedTopInclude;
    MStringView importedSourceFile;
    b8 isImported = false;
    b8 isExtern = false;
    b8 isSlangExtern = false;
    b8 isGpuReachable = false;
    b8 isGpuOnly = false;


public:
    explicit TypeAliasDecl(MetaArena& arena)noexcept
        : templateParams(arena)
    {}

    [[nodiscard]] constexpr b8 isCppExtern()const noexcept{
        return IsDeclCppExtern(isExtern, isSlangExtern, requiredHeader, cppExportName);
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ClassDecl;

struct FieldDecl{
    const ClassDecl* declaringClass = nullptr;
    AccessSpecifier::Enum access = AccessSpecifier::None;
    TypeRef* type = nullptr;
    MStringView name;
    Expr* defaultExpr = nullptr;
    const MethodDecl* resolvedConstructor = nullptr;
    MVector<Expr*> ctorArgs;
    MVector<CustomAttribute> customAttributes;
    SourceSpan span;
    MStringView shaderSemantic;
    MStringView vertexFormat;
    usize resolvedSize = 0u;
    usize resolvedAlign = 1u;
    usize resolvedOffset = 0u;
    usize originalIndex = 0u;
    u32 vertexBufferIndex = 0u;
    u8 shaderInterpolationMask = 0u;
    b8 hasVertexBufferIndex = false;
    b8 isVertexInstanced = false;
    b8 isGloballyCoherent = false;
    b8 isConst = false;
    b8 hasCtorInit = false;
    b8 usesClassArena = false;
    b8 arenaFirstDefaultInit = false;
    b8 isTransient = false;
    b8 isReflect = false;
    b8 isStatic = false;


public:
    explicit FieldDecl(MetaArena& arena)noexcept
        : ctorArgs(arena)
        , customAttributes(arena)
    {}
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace ShaderCapabilityBit{
    inline constexpr u32 None                         = 0u;
    inline constexpr u32 SpvGroupNonUniform           = 1u << 0u;
    inline constexpr u32 SpvGroupNonUniformBallot     = 1u << 1u;
    inline constexpr u32 SpvGroupNonUniformArithmetic = 1u << 2u;
    inline constexpr u32 SpvGroupNonUniformVote       = 1u << 3u;
    inline constexpr u32 SpvGroupNonUniformShuffle    = 1u << 4u;
    inline constexpr u32 SpvRayQueryKHR               = 1u << 5u;
    inline constexpr u32 SpvInt64Atomics              = 1u << 6u;
    inline constexpr u32 SpvAtomicFloat32AddEXT       = 1u << 7u;
    inline constexpr u32 SpvAtomicFloat32MinMaxEXT    = 1u << 8u;
    inline constexpr u32 SpvRayTracingKHR              = 1u << 9u;
    inline constexpr u32 SpvShaderInvocationReorderEXT = 1u << 10u;
    inline constexpr u32 SpvGroupNonUniformQuad        = 1u << 11u;
    inline constexpr u32 SpvCooperativeVectorNV        = 1u << 12u;
    inline constexpr u32 SpvCooperativeVectorTrainingNV = 1u << 13u;
};

inline constexpr u32 s_MaxGpuRenderTargets = 8u;
inline constexpr u32 s_MaxGpuVertexStreams = 16u;

namespace ShaderStageRequirementBit{
    inline constexpr u32 None           = 0u;
    inline constexpr u32 RayGen         = 1u << 0u;
    inline constexpr u32 AnyHit         = 1u << 1u;
    inline constexpr u32 ClosestHit     = 1u << 2u;
    inline constexpr u32 Miss           = 1u << 3u;
    inline constexpr u32 Intersection   = 1u << 4u;
    inline constexpr u32 Callable       = 1u << 5u;
    inline constexpr u32 Mesh           = 1u << 6u;
    inline constexpr u32 Amplification  = 1u << 7u;
    inline constexpr u32 Hull           = 1u << 8u;
    inline constexpr u32 Domain         = 1u << 9u;
    inline constexpr u32 Geometry       = 1u << 10u;
    inline constexpr u32 OtherStage     = 1u << 11u;
    inline constexpr u32 NonRayTracing  = Mesh | Amplification | Hull | Domain | Geometry | OtherStage;
    inline constexpr u32 AllStages      = RayGen | AnyHit | ClosestHit | Miss | Intersection | Callable | NonRayTracing;
};

namespace KernelSemanticBit{
    inline constexpr u8 None             = 0u;
    inline constexpr u8 DispatchThreadId = 1u << 0u;
    inline constexpr u8 GroupThreadId    = 1u << 1u;
    inline constexpr u8 GroupId          = 1u << 2u;
    inline constexpr u8 GroupIndex       = 1u << 3u;
};

namespace NoexceptClauseKind{
    enum Enum : u8{
        NothrowDestructible = 0u,
        NothrowDefaultConstructible = 1u,
        ExprNoexcept = 2u,
    };
};

struct NoexceptLocalBinding{
    MStringView name;
    const TypeRef* type = nullptr;
    b8 isConst = false;
    b8 isMapEntry = false;
};

struct NoexceptSubexprBinding{
    const Expr* expr = nullptr;
    const TypeRef* type = nullptr;
    b8 preserveRefMode = false;
    b8 isMutableLvalue = false;
    b8 isConstRef = false;
};

struct NoexceptClause{
    NoexceptClauseKind::Enum kind = NoexceptClauseKind::NothrowDestructible;
    const TypeRef* targetType = nullptr;
    const Expr* expr = nullptr;
    const TypeRef* conversionTarget = nullptr;
    b8 staticCastBool = false;
    MVector<NoexceptLocalBinding> localBindings;
    MVector<NoexceptSubexprBinding> subexprBindings;


public:
    explicit NoexceptClause(MetaArena& arena)noexcept
        : localBindings(arena)
        , subexprBindings(arena)
    {}
};

struct NumericMethodSpecialization{
    const MethodDecl* origin = nullptr;
    TypeRef owner;
    MVector<TypeArg> arguments;
    b8 needsCppSpecialization = false;

    explicit NumericMethodSpecialization(MetaArena& arena)noexcept
        : owner(arena)
        , arguments(arena)
    {}
};

struct MethodDecl{
    const ClassDecl* declaringClass = nullptr;
    const NumericMethodSpecialization* numericSpecialization = nullptr;
    AccessSpecifier::Enum access = AccessSpecifier::None;
    MStringView ownerClassName;
    MVector<MStringView> ownerTemplateParams;
    MVector<TemplateParamDecl> ownerTemplateParamDecls;
    MVector<TemplateParamDecl> templateParams;
    TypeRef* returnType = nullptr;
    MStringView name;
    MVector<ParamDecl> params;
    MVector<Stmt*> body;

    [[nodiscard]] b8 containsGpuFor()const noexcept{
        const auto visit = [](const auto& self, const Span<Stmt* const> statements)noexcept -> b8{
            for(const Stmt* stmt : statements){
                if(!stmt)
                    continue;
                if(stmt->kind == StmtKind::GpuFor || self(self, stmt->statements) || self(self, stmt->elseStatements))
                    return true;
                for(const SwitchCase& branch : stmt->switchCases){
                    if(self(self, branch.statements))
                        return true;
                }
            }
            return false;
        };
        return visit(visit, body);
    }

    SourceSpan span;
    b8 hasBody = false;
    b8 isConst = false;
    b8 isOverride = false;
    b8 isConstructor = false;
    b8 isDestructor = false;
    b8 isOperator = false;
    b8 isInline = false;
    b8 isOutOfLine = false;
    b8 allowsCppUnwind = false;
    b8 declaredBodylessInImport = false;
    b8 forceNothrowContract = false;
    b8 isOpenVirtualContract = false;
    b8 hasSeparateForwardDecl = false;
    struct DeducedCppBaseInit{
        MStringView baseName;
        MVector<MStringView> argNames;
        b8 isNothrow = false;

        explicit DeducedCppBaseInit(MetaArena& arena)noexcept
            : argNames(arena)
        {}
    };
    MVector<DeducedCppBaseInit> deducedCppBaseInits;
    MVector<NoexceptClause> synthesizedNoexceptClauses;
    MVector<const ClassDecl*> noexceptClassDeps;
    MVector<const Stmt*> noexceptConstDeps;
    MVector<const MethodDecl*> noexceptFreeFnDeps;
    b8 isReflect = false;
    b8 usesScratchArena = false;
    b8 usesTaskScope = false;
    b8 injectsCallerArena = false;
    b8 returnsFromOwnerArena = false;
    b8 hasSynthesizedArenaParams = false;
    MStringView cppNamespace;
    MStringView cppExportName;
    MStringView requiredHeader;
    MStringView slangExportName;
    MStringView slangRequiredHeader;
    MStringView importedTopInclude;
    MStringView importedSourceFile;
    MStringView shaderStage;
    MStringView outputTopology;
    MStringView tessDomain;
    MStringView tessPartitioning;
    MStringView patchConstantFunc;
    MStringView outputControlPointsText;
    MStringView maxTessFactorText;
    MStringView maxVertexCountText;
    MStringView geometryInstanceCountText;
    MStringView returnSemantic;
    MStringView shaderCustomName;
    MVector<ShaderDefineAxis> shaderDefines;
    Array<MStringView, 3u> numThreads{};
    Array<u32, 3u> resolvedNumThreads{ 1u, 1u, 1u };
    Array<Expr*, 3u> numThreadExprs{};
    MStringView waveSizeText;
    Expr* waveSizeExpr = nullptr;
    Expr* outputControlPointsExpr = nullptr;
    Expr* maxTessFactorExpr = nullptr;
    Expr* maxVertexCountExpr = nullptr;
    Expr* geometryInstanceCountExpr = nullptr;
    u32 waveSize = 0u;
    u32 deducedShaderCapabilityMask = ShaderCapabilityBit::None;
    u32 deducedStageRequirementMask = ShaderStageRequirementBit::None;
    u8 deducedKernelSemanticMask = KernelSemanticBit::None;
    usize minArgCount = 0u;
    b8 hasNumThreads = false;
    b8 hasResolvedNumThreads = false;
    b8 hasWaveSize = false;
    b8 isGpuKernel = false;
    b8 isGpuForKernel = false;
    const MethodDecl* gpuForOwner = nullptr;
    b8 hasGpuCpuThreshold = false;
    b8 gpuCpuThresholdParallel = false;
    Expr* gpuCpuThresholdExpr = nullptr;
    b8 isMaterialLoader = false;
    b8 isSynthesizedGpuHelper = false;
    b8 isSynthesizedMaterialMethod = false;
    b8 isCapturedByGpuFor = false;
    u8 gpuKernelDim = 1u;
    b8 isGpuReachable = false;
    b8 isGpuOnly = false;
    b8 isEarlyDepthStencil = false;
    b8 hasDefaultArgs = false;
    b8 isStatic = false;
    b8 returnsReference = false;
    b8 isImported = false;
    b8 isExtern = false;
    b8 isSlangExtern = false;
    b8 isCppExternMember = false;
    b8 isResolvedExtern = false;
    MVector<CustomAttribute> customAttributes;
    b8 isVariadic = false;
    b8 returnsBorrowedView = false;
    u32 byteViewArgMask = 0u;
    u32 platformLiteralArgMask = 0u;


public:
    explicit MethodDecl(MetaArena& arena)noexcept
        : ownerTemplateParams(arena)
        , ownerTemplateParamDecls(arena)
        , templateParams(arena)
        , params(arena)
        , body(arena)
        , deducedCppBaseInits(arena)
        , synthesizedNoexceptClauses(arena)
        , noexceptClassDeps(arena)
        , noexceptConstDeps(arena)
        , noexceptFreeFnDeps(arena)
        , shaderDefines(arena)
        , customAttributes(arena)
    {}

    [[nodiscard]] constexpr b8 isCppExtern()const noexcept{
        return IsDeclCppExtern(isExtern, isSlangExtern, requiredHeader, cppExportName, isCppExternMember);
    }

    [[nodiscard]] constexpr b8 acceptsArgCount(const usize count)const noexcept{
        if(isVariadic)
            return count >= minArgCount;
        return params.size() == count || (hasDefaultArgs && count >= minArgCount && count <= params.size());
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct InterfaceDecl{
    MStringView name;
    MVector<TemplateParamDecl> templateParams;
    MVector<TypeRef*> baseInterfaces;
    MVector<MethodDecl*> methods;
    MVector<CustomAttribute> customAttributes;
    MStringView assetTypeName;
    SourceSpan span;
    MStringView cppNamespace;
    MStringView cppExportName;
    MStringView requiredHeader;
    MStringView slangExportName;
    MStringView slangRequiredHeader;
    MStringView importedTopInclude;
    MStringView importedSourceFile;
    b8 isImported = false;
    b8 isExtern = false;
    b8 isSlangExtern = false;
    b8 isGpuReachable = false;
    b8 isGpuOnly = false;


public:
    explicit InterfaceDecl(MetaArena& arena)noexcept
        : templateParams(arena)
        , baseInterfaces(arena)
        , methods(arena)
        , customAttributes(arena)
    {}

    [[nodiscard]] constexpr b8 isCppExtern()const noexcept{
        return IsDeclCppExtern(isExtern, isSlangExtern, requiredHeader, cppExportName);
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ClassDecl;

struct GpuPipelineBlendTargetState{
    u32 targetIndex = 0u;
    b8 blendEnable = false;
    MStringView srcBlend = "One";
    MStringView destBlend = "Zero";
    MStringView blendOp = "Add";
    MStringView srcBlendAlpha = "One";
    MStringView destBlendAlpha = "Zero";
    MStringView blendOpAlpha = "Add";
    u8 colorMask = 0xFu;
    Expr* targetIndexExpr = nullptr;
    Expr* blendEnableExpr = nullptr;
    b8 hasAlphaToCoverageEnable = false;
    b8 alphaToCoverageEnable = false;
    Expr* alphaToCoverageEnableExpr = nullptr;
};

struct GpuPipelineStencilOpState{
    MStringView failOp = "Keep";
    MStringView depthFailOp = "Keep";
    MStringView passOp = "Keep";
    MStringView stencilFunc = "Always";
};

struct GpuPipelineRayHitGroupState{
    MStringView exportName = "hitGroup";
    b8 hasClosestHit = true;
    b8 hasAnyHit = false;
    b8 hasIntersection = false;
    b8 isProcedural = false;
    MStringView closestHitMethod;
    MStringView anyHitMethod;
    MStringView intersectionMethod;
    Expr* closestHitExpr = nullptr;
    Expr* anyHitExpr = nullptr;
    Expr* intersectionExpr = nullptr;
    SourceSpan span;
};

struct GpuPipelineStateDesc{
    b8 hasTopology = false;
    MStringView primitiveType = "TriangleList";
    u32 patchControlPoints = 0u;
    Expr* patchControlPointsExpr = nullptr;

    b8 hasRaster = false;
    MStringView fillMode = "Solid";
    MStringView cullMode = "Back";
    b8 frontCounterClockwise = false;
    b8 depthClipEnable = false;
    i32 depthBias = 0;
    f32 depthBiasClamp = 0.0f;
    f32 slopeScaledDepthBias = 0.0f;
    Expr* frontCounterClockwiseExpr = nullptr;
    Expr* depthClipEnableExpr = nullptr;
    Expr* depthBiasExpr = nullptr;
    Expr* depthBiasClampExpr = nullptr;
    Expr* slopeScaledDepthBiasExpr = nullptr;

    b8 hasDepthStencil = false;
    b8 depthTestEnable = true;
    b8 depthWriteEnable = true;
    MStringView depthFunc = "Less";
    b8 stencilEnable = false;
    u8 stencilReadMask = 0xFFu;
    u8 stencilWriteMask = 0xFFu;
    u8 stencilRefValue = 0u;
    b8 dynamicStencilRef = false;
    Expr* depthTestEnableExpr = nullptr;
    Expr* depthWriteEnableExpr = nullptr;
    Expr* stencilEnableExpr = nullptr;
    Expr* stencilReadMaskExpr = nullptr;
    Expr* stencilWriteMaskExpr = nullptr;
    Expr* stencilRefValueExpr = nullptr;
    Expr* dynamicStencilRefExpr = nullptr;
    GpuPipelineStencilOpState frontFaceStencil;
    GpuPipelineStencilOpState backFaceStencil;

    b8 hasBlend = false;
    b8 alphaToCoverageEnable = false;
    Expr* alphaToCoverageEnableExpr = nullptr;
    MVector<GpuPipelineBlendTargetState> blendTargets;

    b8 hasDeclaredFramebufferInfo = false;
    b8 hasRtFormats = false;
    MVector<MStringView> rtFormats;
    b8 hasDepthFormat = false;
    MStringView depthFormat = "UNKNOWN";
    b8 hasSampleCount = false;
    u32 sampleCount = 1u;
    Expr* sampleCountExpr = nullptr;

    b8 hasRayTracing = false;
    u32 maxPayloadSize = 0u;
    u32 maxAttributeSize = 8u;
    u32 maxRecursionDepth = 1u;
    b8 allowOpacityMicromaps = false;
    b8 allowClusterAccelerationStructures = false;
    b8 allowSpheres = false;
    b8 allowLinearSweptSpheres = false;
    Expr* maxRecursionDepthExpr = nullptr;
    Expr* allowOpacityMicromapsExpr = nullptr;
    Expr* allowClusterAccelerationStructuresExpr = nullptr;
    Expr* allowSpheresExpr = nullptr;
    Expr* allowLinearSweptSpheresExpr = nullptr;
    MVector<GpuPipelineRayHitGroupState> rayHitGroups;

    explicit GpuPipelineStateDesc(MetaArena& arena)noexcept
        : blendTargets(arena)
        , rtFormats(arena)
        , rayHitGroups(arena)
    {}
};

struct ClassDecl{
    MStringView name;
    MVector<TemplateParamDecl> templateParams;
    MVector<TypeRef*> implementedInterfaces;
    MVector<MStringView> friendClasses;
    MVector<FieldDecl*> fields;
    MVector<FieldDecl*> orderedFields;
    MVector<MethodDecl*> methods;
    MStringView assetTypeName;
    MStringView systemTypeName;
    MStringView componentTypeName;
    MStringView subsystemTypeName;
    MStringView logicTypeName;
    MVector<MStringView> subsystemParentTypeNames;
    b8 componentAllowsMultiple = false;
    b8 isSubsystem = false;
    b8 isLogic = false;
    SourceSpan span;
    usize totalSize = 1u;
    usize totalAlign = 1u;
    usize recordAlignment = 0u;
    const ClassDecl* concreteBase = nullptr;
    b8 isExtensible = false;
    b8 isSerialize = false;
    b8 isReflect = false;
    b8 isArenaOwner = false;
    b8 needsClassArena = false;
    MStringView cppNamespace;
    MStringView cppExportName;
    MStringView requiredHeader;
    MStringView slangExportName;
    MStringView slangRequiredHeader;
    MStringView importedTopInclude;
    MStringView importedSourceFile;
    MVector<ShaderDefineAxis> shaderDefines;
    GpuPipelineStateDesc pipelineState;
    struct GpuPipelineStageBorrow{
        MStringView targetPipelineName;
        MStringView explicitStageName;
        SourceSpan span;
        const ClassDecl* resolvedTarget = nullptr;
        const MethodDecl* resolvedMethod = nullptr;
        MStringView resolvedStageName;
    };
    MVector<GpuPipelineStageBorrow> borrowedStages;
    b8 isImported = false;
    b8 isExtern = false;
    b8 isSlangExtern = false;
    b8 isExternLayoutResolved = false;
    b8 isSlangStruct = false;
    b8 isAbstract = false;
    b8 isCopyConstructible = true;
    b8 isMoveConstructible = true;
    b8 isCopyAssignable = true;
    b8 isMoveAssignable = true;
    b8 hasExplicitDestructor = false;
    b8 hasExplicitLayout = false;
    u8 arenaCtorMode = ArenaCtorMode::Default;
    b8 isSelfDefaulted = false;
    b8 isNothrowDefaultConstructible = false;
    b8 isSmallValue = false;
    b8 isBorrowView = false;
    b8 isBinarySerializable = false;
    b8 emitsBraceFieldInit = false;
    b8 isEqualitySwitch = false;
    b8 isNonThreadSafeContainer = false;
    b8 isPolymorphicBase = false;
    b8 isEmptyBase = false;
    b8 isGpuPipeline = false;
    b8 isGpuSpecConstants = false;
    MStringView cppOwnerTemplateExportName;
    MStringView cppNestedMemberName;
    b8 hasGpuCpuThreshold = false;
    b8 gpuCpuThresholdParallel = false;
    Expr* gpuCpuThresholdExpr = nullptr;
    b8 isMaterialConstant = false;
    b8 isMaterialMutable = false;
    b8 isMaterialInterface = false;
    b8 isMaterialContext = false;
    b8 isMaterialInstance = false;
    b8 isMaterialMutablePatch = false;
    b8 isMaterialInterfacePatch = false;
    const ClassDecl* materialSourceClass = nullptr;
    b8 isGpuStageIo = false;
    b8 isGpuReachable = false;
    b8 isGpuReachableInDefiningFile = false;
    u32 gpuArrayRank = 0u;
    b8 isGpuOnly = false;
    struct ExternBaseCtorParam{
        MStringView canonicalType;
        b8 isConst = false;
        b8 isReference = false;
    };
    struct ExternBaseCtorInfo{
        u32 minArgs = 0u;
        b8 isNothrow = false;
        MVector<ExternBaseCtorParam> params;

        explicit ExternBaseCtorInfo(MetaArena& arena)noexcept
            : params(arena)
        {}
    };
    MVector<ExternBaseCtorInfo> externBaseConstructors;
    MVector<ExternBaseCtorParam> externImplicitConversions;
    MVector<CustomAttribute> customAttributes;


public:
    explicit ClassDecl(MetaArena& arena)noexcept
        : templateParams(arena)
        , implementedInterfaces(arena)
        , friendClasses(arena)
        , fields(arena)
        , orderedFields(arena)
        , methods(arena)
        , subsystemParentTypeNames(arena)
        , shaderDefines(arena)
        , pipelineState(arena)
        , borrowedStages(arena)
        , externBaseConstructors(arena)
        , externImplicitConversions(arena)
        , customAttributes(arena)
    {}

    [[nodiscard]] constexpr b8 usesStaticClassArena()const noexcept{
        return isArenaOwner && !isLogic && !isSubsystem && assetTypeName.empty() && systemTypeName.empty();
    }

    [[nodiscard]] constexpr b8 canBorrowMotherArena()const noexcept{
        return !isSerialize && !usesStaticClassArena();
    }

    [[nodiscard]] constexpr b8 isCppExtern()const noexcept{
        return IsDeclCppExtern(isExtern, isSlangExtern, requiredHeader, cppExportName);
    }

    [[nodiscard]] constexpr b8 isMaterialBlock()const noexcept{
        return isMaterialConstant || isMaterialMutable;
    }

    [[nodiscard]] constexpr b8 isMaterialStruct()const noexcept{
        return isMaterialConstant || isMaterialMutable || isMaterialInterface;
    }

    [[nodiscard]] constexpr b8 isMaterialPatch()const noexcept{
        return isMaterialMutablePatch || isMaterialInterfacePatch;
    }
};

[[nodiscard]] constexpr const TemplateParamDecl* FindEnclosingTemplateParam(const ClassDecl* const ownerClass, const MethodDecl* const method, const MStringView name, const b8 wantConstValue)noexcept{
    if(method){
        if(const TemplateParamDecl* tp = FindTemplateParamByName(Span<const TemplateParamDecl>(method->templateParams.data(), method->templateParams.size()), name)){
            if((tp->constValueType != nullptr) == wantConstValue)
                return tp;
        }
    }
    if(ownerClass){
        if(const TemplateParamDecl* tp = FindTemplateParamByName(Span<const TemplateParamDecl>(ownerClass->templateParams.data(), ownerClass->templateParams.size()), name)){
            if((tp->constValueType != nullptr) == wantConstValue)
                return tp;
        }
    }
    return nullptr;
}

[[nodiscard]] constexpr b8 ShouldEmitCallableInHeader(const ClassDecl* const ownerClass, const MethodDecl& callable)noexcept{
    return callable.hasBody && ((ownerClass && !ownerClass->templateParams.empty()) || !callable.templateParams.empty() || callable.isInline || callable.hasSynthesizedArenaParams);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ClassTemplateInstantiation{
    const ClassDecl* templateDecl = nullptr;
    MVector<TypeArg> templateArgs;
    MVector<FieldDecl*> orderedFields;
    usize totalSize = 1u;
    usize totalAlign = 1u;
    b8 needsClassArena = false;
    b8 isImported = false;


public:
    explicit ClassTemplateInstantiation(MetaArena& arena)noexcept
        : templateArgs(arena)
        , orderedFields(arena)
    {}
};


struct GpuTemplateInstantiation{
    MStringView targetQualifier;
    MStringView targetName;
    MVector<TypeArg> templateArgs;
    MStringView canonicalArgSig;
    MStringView mangledSuffix;
    MStringView mangledEntryBase;
    MStringView shaderCustomName;
    SourceSpan span;
    b8 isImported = false;
    b8 isProgrammatic = false;
    MStringView cppNamespace;
    MStringView requiredHeader;
    MStringView importedSourceFile;
    const MethodDecl* templateKernel = nullptr;
    const ClassDecl* templatePipeline = nullptr;
    MethodDecl* concreteKernel = nullptr;
    ClassDecl* concretePipeline = nullptr;


public:
    explicit GpuTemplateInstantiation(MetaArena& arena)noexcept
        : templateArgs(arena)
    {}
};

struct ResolvedInterfaceDispatchEntry{
    u32 dispatchId = 0u;
    const ClassDecl* implClass = nullptr;
};

struct ResolvedInterfaceDispatchTable{
    MStringView interfaceName;
    const InterfaceDecl* iface = nullptr;
    MVector<ResolvedInterfaceDispatchEntry> entries;


public:
    explicit ResolvedInterfaceDispatchTable(MetaArena& arena)noexcept
        : entries(arena)
    {}
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ImportedCppHeader{
    MStringView headerPath;
    SourceSpan span;
    b8 isSystemHeader = true;
};

struct ImportedSlangHeader{
    MStringView headerPath;
    SourceSpan span;
    b8 isSystemHeader = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AssetRegistration{
    MStringView className;
    TypeRef* registrar;
    SourceSpan span;
};

struct RegistrationBinding{
    MStringView name;
    MStringView cppName;
    MStringView header;
    usize parameterCount = 0u;
};

struct RegistrationCall{
    MStringView cppName;
    MVector<MStringView> arguments;
};

struct StaticAssertion{
    Expr* condition;
    Expr* message;
};

struct ShaderGlobalDecl{
    TypeRef* type = nullptr;
    MStringView name;
    SourceSpan span;
    MStringView cppNamespace;
    MStringView importedTopInclude;
    MStringView importedSourceFile;
    b8 isImported = false;
    b8 isGpuReachable = false;


public:
    explicit ShaderGlobalDecl(MetaArena&)noexcept{}
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct TranslationUnit{
    struct ResolvedAdhdInclude{
        MString resolvedKey;
        MString canonicalPath;
    };

    AstNodePool astNodePool;
    MStringView shaderVirtualFilePath;
    MStringView sourceVirtualFilePath;
    MStringView namespaceWrapper;
    MStringView cppNamespace;
    MVector<MString> sourceFiles;
    MVector<StaticAssertion> staticAssertions;
    MVector<AssetRegistration> assetRegistrations;
    MVector<RegistrationBinding> registrationBindings;
    MVector<RegistrationCall> registrationCalls;
    MVector<AttributeDecl*> attributeDecls;
    MVector<MStringView> registrationHeaders;
    MVector<MStringView> requiredGlobalHeaders;
    MVector<MString> includedAdhdFiles;
    MVector<MString> includedAdhdResolvedKeys;
    MVector<ResolvedAdhdInclude> resolvedAdhdIncludes;
    MVector<MString> cppIncludedAdhdFiles;
    MVector<MString> macroCustomizedAdhdFiles;
    MVector<MString> resolvedIncludedFiles;
    MVector<MString> resolvedSlangFiles;
    MVector<Stmt*> globalConstants;
    MVector<TypeAliasDecl*> typeAliases;
    MVector<EnumDecl*> enums;
    MVector<InterfaceDecl*> interfaces;
    MVector<ClassDecl*> classes;
    MVector<ClassTemplateInstantiation*> templateInstantiations;
    MVector<GpuTemplateInstantiation*> gpuTemplateInstantiations;
    MVector<MethodDecl*> freeFunctions;
    MVector<MethodDecl*> outOfLineMethods;
    MVector<ShaderGlobalDecl*> shaderGlobals;
    MVector<ImportedCppHeader> importedCppHeaders;
    MVector<ImportedSlangHeader> importedSlangHeaders;
    MVector<ResolvedInterfaceDispatchTable> interfaceDispatchTables;
    MVector<MString> injectedModuleNamespaces;
    MVector<MString> injectedModuleResolvedKeys;
    b8 hasGpuCode = false;
    b8 usesGpuInterfaceDispatch = false;
    b8 emitOnlyProgrammaticGpuEntrypoints = false;


public:
    [[nodiscard]] b8 hasGpuForTemplates()const noexcept{
        for(const MethodDecl* fn : freeFunctions){
            if(fn && !fn->templateParams.empty() && fn->containsGpuFor())
                return true;
        }
        for(const ClassDecl* cls : classes){
            if(!cls)
                continue;
            for(const MethodDecl* method : cls->methods){
                if(method && (!cls->templateParams.empty() || !method->templateParams.empty()) && method->containsGpuFor())
                    return true;
            }
        }
        for(const MethodDecl* method : outOfLineMethods){
            if(method && (!method->ownerTemplateParams.empty() || !method->templateParams.empty()) && method->containsGpuFor())
                return true;
        }
        return false;
    }

    explicit TranslationUnit(MetaArena& arena)noexcept
        : astNodePool(arena)
        , sourceFiles(arena)
        , staticAssertions(arena)
        , assetRegistrations(arena)
        , registrationBindings(arena)
        , registrationCalls(arena)
        , attributeDecls(arena)
        , registrationHeaders(arena)
        , requiredGlobalHeaders(arena)
        , includedAdhdFiles(arena)
        , includedAdhdResolvedKeys(arena)
        , resolvedAdhdIncludes(arena)
        , cppIncludedAdhdFiles(arena)
        , macroCustomizedAdhdFiles(arena)
        , resolvedIncludedFiles(arena)
        , resolvedSlangFiles(arena)
        , globalConstants(arena)
        , typeAliases(arena)
        , enums(arena)
        , interfaces(arena)
        , classes(arena)
        , templateInstantiations(arena)
        , gpuTemplateInstantiations(arena)
        , freeFunctions(arena)
        , outOfLineMethods(arena)
        , shaderGlobals(arena)
        , importedCppHeaders(arena)
        , importedSlangHeaders(arena)
        , interfaceDispatchTables(arena)
        , injectedModuleNamespaces(arena)
        , injectedModuleResolvedKeys(arena)
    {}

    [[nodiscard]] AStringView sourceFileForIndex(const u32 fileIndex)const noexcept{
        if(fileIndex < sourceFiles.size() && !sourceFiles[fileIndex].empty())
            return AStringView(sourceFiles[fileIndex].data(), sourceFiles[fileIndex].size());
        if(!sourceVirtualFilePath.empty())
            return sourceVirtualFilePath;
        return shaderVirtualFilePath;
    }
};

template<typename DeclT>
[[nodiscard]] constexpr b8 IsDeclSlangOnly(const DeclT* const decl)noexcept{
    return decl && decl->isExtern && decl->isSlangExtern && !decl->isCppExtern();
}

template<typename DeclT>
[[nodiscard]] constexpr b8 IsDeclNonCpu(const DeclT* const decl)noexcept{
    return !decl || decl->isGpuOnly || IsDeclSlangOnly(decl);
}

[[nodiscard]] constexpr b8 HasShaderFieldAttrs(const FieldDecl& field)noexcept{
    return !field.shaderSemantic.empty() || field.shaderInterpolationMask != 0u || !field.vertexFormat.empty() || field.hasVertexBufferIndex || field.isVertexInstanced;
}

[[nodiscard]] constexpr b8 HasShaderParamAttrs(const ParamDecl& param)noexcept{
    return
        !param.shaderSemantic.empty()
        || param.isGloballyCoherent
        || param.isShaderPayload
        || param.isShaderRecord
        || param.isPatchConstantInput
        || param.geometryInputPrimitive != GeometryInputPrimitiveKind::None
        || param.shaderInterpolationMask != 0u
    ;
}

[[nodiscard]] constexpr b8 HasShaderMethodAttrs(const MethodDecl& method, const b8 includeGpuKernel = false)noexcept{
    return
        !method.shaderStage.empty()
        || (includeGpuKernel && method.isGpuKernel)
        || method.hasNumThreads
        || !method.outputTopology.empty()
        || !method.tessDomain.empty()
        || !method.tessPartitioning.empty()
        || !method.patchConstantFunc.empty()
        || !method.outputControlPointsText.empty()
        || !method.maxTessFactorText.empty()
        || !method.maxVertexCountText.empty()
        || !method.geometryInstanceCountText.empty()
        || method.isEarlyDepthStencil
        || !method.returnSemantic.empty()
    ;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


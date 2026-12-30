// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "layout_optimizer.h"
#include "parallel_graph.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ScopedVarInfo{
    MStringView name;
    MStringView inferredTypeName;
    MStringView borrowedLocalOwnerName;
    MStringView referenceOwnerName;
    const TypeRef* type = nullptr;
    const TypeRef* mapEntryContainer = nullptr;
    const Expr* lambdaExpr = nullptr;
    MethodDecl* callableFunction = nullptr;
    const Stmt* declStmt = nullptr;
    ParamPassingMode::Enum mode = ParamPassingMode::None;
    u32 declaredParallelDepth = 0u;
    b8 isConst = false;
    b8 isParam = false;
    b8 retainsBorrow = false;
    b8 borrowsLocalStringOwner = false;
    b8 isGroupShared = false;


    [[nodiscard]] const TypeRef* bindRangeElement(const SymbolTable& symbols, const TypeRef* rangeType)noexcept;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] MStringView ResolveScopedVarBaseType(const SymbolTable& symbols, const ScopedVarInfo& var)noexcept;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class TypeChecker final{
    friend class BorrowLifetimeAnalyzer;
    friend class LambdaCaptureAnalyzer;
    friend class CallableTemplateDeduction;
    friend class CallableArgumentChecker;
    friend class ConstructorArgumentChecker;
    friend class LambdaExpressionChecker;
    friend class BinaryExpressionChecker;
    friend class LocalVariableChecker;
    friend class ReturnStatementChecker;
    friend class ExceptionSpecAnalyzer;


private:
    struct GpuVariantScopeCallMatch final{
        const GpuVariantTargetInfo* target = nullptr;
        const GpuVariantStageInfo* stage = nullptr;

        [[nodiscard]] explicit operator bool()const noexcept{ return target != nullptr; }

        [[nodiscard]] b8 overflow()const noexcept{ return stage ? stage->overflow : (target ? target->overflow : false); }
    };


private:
    struct PendingCpuRunCheck{
        SourceSpan span{};
        const MethodDecl* kernel = nullptr;
        const ClassDecl* pipeline = nullptr;
        Span<const TemplateParamDecl> tmplParams{};
        MVector<TypeArg> tmplArgs;
        MStringView errorMessage{};
    };

    struct GpuForCall{
        const MethodDecl* caller;
        const ClassDecl* callerOwner;
        MethodDecl* target;
        ClassDecl* owner;
        const TypeRef* receiver;
        const Expr* call;
    };

    struct PendingAggregateCall{
        const MethodDecl* caller;
        const MethodDecl* target;
        const TypeRef* receiver;
        Expr* call;
    };
    struct NonNumericHelperCall{
        const MethodDecl* target;
        SourceSpan span;
    };


private:
    static constexpr usize s_InvalidStmtIndex = Limit<usize>::s_Max;


private:
    [[nodiscard]] static b8 IsValidConstFieldTarget(const TypeRef& typeRef, const SymbolTable& symbols, u32 depth = 0u)noexcept;


private:
    [[nodiscard]] static const ScopedVarInfo* FindScopedVar(Span<const ScopedVarInfo> scope, MStringView name, usize* outIndex = nullptr)noexcept;
    [[nodiscard]] static ScopedVarInfo* FindMutableScopedVar(MStringView name, Span<ScopedVarInfo> scope, usize* outIndex = nullptr)noexcept;
    [[nodiscard]] static const TemplateParamDecl* FindTemplateParam(const ClassDecl* ownerClass, const MethodDecl* method, MStringView name)noexcept;
    [[nodiscard]] static b8 StatementsContainReturn(Span<const Stmt* const> stmts)noexcept;
    [[nodiscard]] static const Expr* UnwrapMemberOrIndexRoot(const Expr* expr)noexcept;
    [[nodiscard]] static b8 DoesSynthesizedClassCtorPassArena(const ClassDecl& ctorCls, MStringView baseClassName, usize argCount, MStringView firstArgBaseType)noexcept;


private:
    [[nodiscard]] static b8 HasNonImportedInstantiation(const TranslationUnit& unit, const ClassDecl& owner)noexcept;


public:
    TypeChecker(MetaArena& arena, SymbolTable& symbols)noexcept
        : m_arena(arena)
        , m_symbols(symbols)
        , m_layoutOptimizer(arena, symbols)
        , m_parallelValidator(arena)
        , m_recordedRequiredHeaders(arena)
        , m_recordedTypeHeaders(arena)
        , m_synthesizedGpuKernels(arena)
        , m_gpuForCalls(arena)
        , m_numericHelpers(arena)
        , m_pendingNumericHelpers(arena)
        , m_pendingAggregateCalls(arena)
        , m_numericOperatorTemplates(arena)
        , m_nonNumericHelperCalls(arena)
        , m_activeComputeGroupSharedNames(arena)
        , m_visibleGpuTasks(arena)
        , m_localResolvedGpuVirtualNames(arena)
        , m_checkedGpuInstantiations(arena)
        , m_checkedHostMethods(arena)
        , m_importedHostHelpers(arena)
        , m_pendingCpuRunChecks(arena)
    {}


public:
    [[nodiscard]] b8 checkTranslationUnit(TranslationUnit& unit, MVector<ParseError>& errors);
    [[nodiscard]] b8 collectImplicitGpuTemplateInstantiations(TranslationUnit& unit, MVector<ParseError>& errors);
    [[nodiscard]] const GpuTemplateInstantiation* findOrSynthesizeGpuTemplateInstantiation(
        Span<const TypeArg> args,
        SourceSpan span,
        MethodDecl* kernel,
        ClassDecl* pipeline,
        MVector<ParseError>& errors
    );
    void buildCallArgHints(const ClassDecl* ownerClass, const MethodDecl* method, Span<const Expr* const> args, Span<const ScopedVarInfo> scope, MVector<MStringView>& outArgTypes, MVector<u8>& outArgIsMut)const;
    [[nodiscard]] MetaArena& arena()const noexcept{ return m_arena; }


private:
    [[nodiscard]] MStringView resolveScopedVarBaseType(const ScopedVarInfo& var)const noexcept;
    [[nodiscard]] b8 isThisConstInScope(const MethodDecl& method, Span<const ScopedVarInfo> scope)const noexcept;
    [[nodiscard]] b8 validateThisAccess(const ClassDecl* ownerClass, SourceSpan span, Span<const ScopedVarInfo> scope, MVector<ParseError>& errors)const;
    [[nodiscard]] b8 isConstructibleTypeName(MStringView calleeName, MStringView baseCallee)const noexcept;
    [[nodiscard]] b8 isRvalueTemporaryExpr(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, Span<const ScopedVarInfo> scope)const noexcept;
    [[nodiscard]] MethodDecl* resolveCustomOperator(
        const ClassDecl* ownerClass,
        const MethodDecl* method,
        const TypeRef* lhsTypeRef,
        MStringView lhsBaseType,
        MStringView opSym,
        usize arity,
        b8 recvIsConst,
        const ClassDecl** outDeclaringClass = nullptr
    )const noexcept;
    [[nodiscard]] MStringView resolveScopeAccessEnumTypeName(
        const ClassDecl* ownerClass,
        const MethodDecl* method,
        const Expr& expr,
        Span<const ScopedVarInfo> scope,
        const ClassDecl** outAccessedClass = nullptr,
        const FieldDecl** outAccessedField = nullptr
    )const noexcept;
    void reportError(MVector<ParseError>& errors, const SourceSpan span, const MStringView message)const{ ReportAdhdDiagnostic(m_arena, errors, span, message); }
    void recordRequiredHeader(MStringView header)noexcept;
    void recordBuiltinTypeHeader(MStringView typeName)noexcept;
    void recordBuiltinReturnTypeHeaders(MStringView returnTypeName, MStringView returnTypeArgName, MStringView returnNestedTypeArgName, MStringView returnErrorTypeName)noexcept;
    void markScratchArenaUsed(MethodDecl& method)noexcept;
    [[nodiscard]] b8 isUnshadowedTypeScopeAccess(Span<const ScopedVarInfo> scope, MStringView scopeName)const noexcept;
    [[nodiscard]] b8 isOwnedStackLocalVar(const ScopedVarInfo& local)const noexcept;
    [[nodiscard]] const TypeRef* wrappedReferenceType(const TypeRef* wrapper)const noexcept;
    [[nodiscard]] b8 checkWrappedReferenceArgument(const ClassDecl* ownerClass, const MethodDecl& method, const TypeRef& target, Span<const ScopedVarInfo> scope, Expr& argument, MVector<ParseError>& errors)const;
    [[nodiscard]] b8 isTaskLocalIdentifierExpr(const Expr& expr, Span<const ScopedVarInfo> scope)const noexcept;
    void initSimdConstructor(Expr& expr, MStringView expected, SourceSpan span);
    void adaptSimdStorageInitializer(const TypeRef* type, SourceSpan span, Expr*& value, b8& directInit, MVector<Expr*>& args);
    void adaptSimdVectorValue(MStringView expected, Expr& expr);
    [[nodiscard]] b8 adaptSimdInput(
        const ClassDecl* ownerClass,
        const MethodDecl& method,
        Span<const ScopedVarInfo> scope,
        MStringView expected,
        b8 writable,
        Expr& expr,
        MVector<ParseError>& errors
    );
    void markSimdResultWrapperAdaptation(const TypeRef* targetTypeRef, Expr& argExpr)const noexcept;
    void markFormatArgWrap(const ClassDecl* ownerClass, const MethodDecl* method, Span<const ScopedVarInfo> scope, b8 requireDiagnosticWrapFlag, Expr& arg)const noexcept;
    void deduceGlobalConstantAutoType(Stmt& gc, MethodDecl& dummyCtx, Span<const ScopedVarInfo> emptyScope)const noexcept;
    [[nodiscard]] b8 checkBuiltinVectorOrMatrixCtorCall(
        const ClassDecl* ownerClass,
        const MethodDecl& method,
        MStringView baseCallee,
        Span<const ScopedVarInfo> scope,
        SourceSpan errorSpan,
        b8 checkSingleValueMaxArity,
        Span<Expr* const> arguments,
        MVector<ParseError>& errors
    )const;

    [[nodiscard]] b8 checkTemplateParamBounds(Span<const TemplateParamDecl> params, const ClassDecl* enclosingClass, const MethodDecl* enclosingMethod, MVector<ParseError>& errors);
    [[nodiscard]] b8 interfaceInheritsFrom(const TypeRef& ifaceRef, const TypeRef& requiredIface, u32 depth = 0u)const noexcept;
    [[nodiscard]] b8 classImplementsInterface(const ClassDecl& cls, const TypeRef* implClassRef, const TypeRef& requiredIface)const noexcept;
    [[nodiscard]] b8 checkTemplateArgBounds(Span<const TemplateParamDecl> params, const ClassDecl* enclosingClass, const MethodDecl* enclosingMethod, SourceSpan span, Span<TypeArg> args, MVector<ParseError>& errors);
    [[nodiscard]] b8 checkTemplateArgTypes(MVector<ParseError>& errors, Span<TypeArg> templateArgs, const ClassDecl* enclosingClass, const MethodDecl* enclosingMethod, SourceSpan fallbackSpan, b8 allowFirstVoidArg = false, b8 allowInterfaceArgs = false);
    [[nodiscard]] b8 checkTypeRef(TypeRef& typeRef, MVector<ParseError>& errors, const ClassDecl* enclosingClass, const MethodDecl* enclosingMethod, b8 allowVoid);
    [[nodiscard]] b8 checkTypeRef(TypeRef& typeRef, MVector<ParseError>& errors, const ClassDecl* enclosingClass, const MethodDecl* enclosingMethod){ return checkTypeRef(typeRef, errors, enclosingClass, enclosingMethod, false); }
    [[nodiscard]] b8 checkReturnTypeRef(TypeRef& returnType, MVector<ParseError>& errors, const ClassDecl* enclosingClass, const MethodDecl* enclosingMethod, SourceSpan errorSpan);
    void markStringToPathAdaptation(const ClassDecl* ownerClass, const MethodDecl* method, Span<const ScopedVarInfo> scope, Expr& expr)const noexcept;
    [[nodiscard]] b8 verifyConcreteClassImplementsInterface(
        const ClassDecl* ownerClass,
        const MethodDecl& method,
        const Expr& rhsExpr,
        const TypeRef* expectedInterfaceType,
        Span<const ScopedVarInfo> scope,
        SourceSpan errorSpan,
        MStringView errorMessage,
        MVector<ParseError>& errors
    );

    [[nodiscard]] b8 checkInterfaceDecl(InterfaceDecl& iface, MVector<ParseError>& errors);
    [[nodiscard]] b8 validateClassImplementsInterfaceMethods(
        const ClassDecl& classDecl,
        const TypeRef& ifaceRef,
        MStringView missingMethodMessage,
        MVector<const MethodDecl*>& outMatchedImpls,
        MVector<ParseError>& errors
    )const;
    [[nodiscard]] b8 checkCallableSignature(const ClassDecl* enclosingClass, MethodDecl& method, MVector<ParseError>& errors);
    [[nodiscard]] b8 hasFieldInlineOrAutoDefault(const ClassDecl& classDecl, const FieldDecl& field)const noexcept;
    [[nodiscard]] b8 checkClassDecl(ClassDecl& classDecl, MVector<ParseError>& errors);
    [[nodiscard]] b8 checkConstructorInitialization(ClassDecl& classDecl, MethodDecl& ctor, MVector<ParseError>& errors);
    [[nodiscard]] b8 checkClassFieldInitializers(ClassDecl& owner, MVector<ParseError>& errors);

    [[nodiscard]] b8 instantiateGpuForCalls(TranslationUnit& unit, MVector<ParseError>& errors);
    [[nodiscard]] b8 checkMethodBody(ClassDecl* ownerClass, MethodDecl& method, MVector<ParseError>& errors);
    [[nodiscard]] b8 checkStatementList(ClassDecl* ownerClass, MethodDecl& method, MVector<Stmt*>& statements, MVector<ScopedVarInfo>& scope, MVector<ParseError>& errors);
    [[nodiscard]] b8 checkStatement(ClassDecl* ownerClass, MethodDecl& method, Stmt& stmt, MVector<ScopedVarInfo>& scope, MVector<ParseError>& errors, Span<Stmt* const> remainingStatements = {});

    [[nodiscard]] b8 checkExpr(b8 isMutationTarget, ClassDecl* ownerClass, Span<ScopedVarInfo> scope, MethodDecl& method, Expr& expr, MVector<ParseError>& errors);
    [[nodiscard]] b8 checkCallTargetExpr(ClassDecl* ownerClass, Span<ScopedVarInfo> scope, MethodDecl& method, Expr& expr, MVector<ParseError>& errors);
    [[nodiscard]] b8 checkExprImpl(b8 isMutationTarget, b8 isCallTarget, ClassDecl* ownerClass, Span<ScopedVarInfo> scope, MethodDecl& method, Expr& expr, MVector<ParseError>& errors);
    [[nodiscard]] b8 checkGpuViewRange(const ClassDecl* owner, const MethodDecl& method, Span<const ScopedVarInfo> scope, Span<Expr* const> args, MVector<ParseError>& errors)const;
    [[nodiscard]] b8 checkIndirectOffset(const Expr& offset, MStringView base, MVector<ParseError>& errors)const;
    [[nodiscard]] b8 checkGpuTypedView(const ClassDecl* owner, const MethodDecl& method, MStringView target, const TypeRef* element, Span<const ScopedVarInfo> scope, Span<Expr* const> args, b8& readOnly, MVector<ParseError>& errors)const;
    [[nodiscard]] b8 isReceiverConst(const ClassDecl* ownerClass, const MethodDecl& method, const Expr& recv, Span<const ScopedVarInfo> scope)const noexcept;
    [[nodiscard]] b8 isPotentiallyMutableLvalueExpr(const ClassDecl* ownerClass, const MethodDecl& method, const Expr& expr, Span<const ScopedVarInfo> scope)const noexcept;
    [[nodiscard]] b8 isConstGpuHandleFieldExpr(const ClassDecl* ownerClass, const MethodDecl& method, const Expr& expr, Span<const ScopedVarInfo> scope)const noexcept;

    [[nodiscard]] b8 checkCallExpr(b8 isMutationTarget, ClassDecl* ownerClass, Span<ScopedVarInfo> scope, MethodDecl& method, Expr& expr, MVector<ParseError>& errors);
    [[nodiscard]] b8 checkGpuHostIntrinsicCall(b8 isMutationTarget, Expr::GpuKernelCallKind::Enum callKind, b8 isGraph, ClassDecl* ownerClass, Span<ScopedVarInfo> scope, MethodDecl& method, Expr& expr, MVector<ParseError>& errors);
    [[nodiscard]] b8 checkGpuLoadMaterialCall(b8 isMutationTarget, ClassDecl* ownerClass, Span<ScopedVarInfo> scope, MethodDecl& method, Expr& expr, MVector<ParseError>& errors);
    [[nodiscard]] b8 checkGpuDispatchInterfaceCall(b8 isMutationTarget, ClassDecl* ownerClass, Span<ScopedVarInfo> scope, MethodDecl& method, Expr& expr, MVector<ParseError>& errors);
    [[nodiscard]] b8 checkCpuInterfaceRegistryCall(b8 isMutationTarget, Expr::GpuKernelCallKind::Enum callKind, ClassDecl* ownerClass, Span<ScopedVarInfo> scope, MethodDecl& method, Expr& expr, MVector<ParseError>& errors);
    [[nodiscard]] b8 checkInterfaceStateIntrinsicCall(b8 isMutationTarget, Expr::GpuKernelCallKind::Enum callKind, ClassDecl* ownerClass, Span<ScopedVarInfo> scope, MethodDecl& method, Expr& expr, MVector<ParseError>& errors);

    [[nodiscard]] GpuVariantScopeCallMatch resolveGpuVariantScopeCall(
        MStringView qual,
        MStringView targetName,
        MStringView memberName
    )const noexcept;
    [[nodiscard]] b8 deduceGpuHostIntrinsicTemplateArgs(
        const ClassDecl* ownerClass,
        const MethodDecl& enclosingMethod,
        Span<const ScopedVarInfo> scope,
        Expr::GpuKernelCallKind::Enum callKind,
        const Expr::GpuKernelCallKindDesc& kindDesc,
        const Expr& callExpr,
        usize targetArgIdx,
        MStringView targetQual,
        MStringView targetName,
        Span<const TemplateParamDecl> targetTmplParams,
        MethodDecl* kernel,
        ClassDecl* pipeline,
        MVector<TypeArg>& outDeducedArgs,
        MStringView& outErrorMsg
    )const;
    [[nodiscard]] b8 validateInterfaceDispatchTables(TranslationUnit& unit, MVector<ParseError>& errors);
    [[nodiscard]] b8 checkMaterialHostIntrinsicCall(b8 isMutationTarget, Expr::MaterialIntrinsicKind::Enum intrinsicKind, ClassDecl* ownerClass, Span<ScopedVarInfo> scope, MethodDecl& method, Expr& expr, MVector<ParseError>& errors);
    [[nodiscard]] b8 validateThreadgroupDimensions(
        const Array<Expr*, 3u>& dimExprs,
        SourceSpan span,
        const ClassDecl* enclosingClass,
        const MethodDecl* enclosingMethod,
        MVector<ParseError>& errors,
        Array<u32, 3u>* outResolvedDims = nullptr,
        b8* outAllKnown = nullptr
    )const;
    [[nodiscard]] b8 validateWaveSizeAttribute(u32& outWaveSize, MVector<ParseError>& errors, const Expr* waveSizeExpr, SourceSpan span, const ClassDecl* enclosingClass = nullptr, const MethodDecl* enclosingMethod = nullptr)const;
    void prepareGpuPipelineStageIoParams(ClassDecl& pipeline)const;
    [[nodiscard]] b8 resolveGpuPipelineBorrowedStages(ClassDecl& pipeline, MVector<ParseError>& errors, MVector<const ClassDecl*>& visiting)const;
    [[nodiscard]] b8 validateGpuPipelineStageAttrs(const ClassDecl* pipeline, MStringView stageName, SourceSpan errorSpan, MethodDecl& method, MVector<ParseError>& errors)const;
    [[nodiscard]] b8 validateGpuPipelineStageParamAttribute(const ClassDecl& pipeline, const MethodDecl& stageMethod, SourceSpan errorSpan, ParamDecl& param, MVector<ParseError>& errors)const;
    [[nodiscard]] b8 validateGpuPipelineGraphicsChain(ClassDecl& pipeline, MVector<ParseError>& errors)const;
    [[nodiscard]] b8 validateGpuPipelineMeshAndFragment(ClassDecl& pipeline, MVector<ParseError>& errors)const;
    [[nodiscard]] b8 validateGpuPipelineState(ClassDecl& pipeline, MVector<ParseError>& errors)const;
    [[nodiscard]] b8 evaluateAttrIntExpr(
        const Expr* attrExpr,
        const ClassDecl* enclosingClass,
        const MethodDecl* enclosingMethod,
        Span<const TemplateParamDecl> subParams,
        Span<const TypeArg> subArgs,
        SourceSpan span,
        i64& outVal,
        b8& outDependent,
        MVector<ParseError>& errors
    )const;
    [[nodiscard]] b8 evaluateAttrBoolExpr(
        const Expr* attrExpr,
        const ClassDecl* enclosingClass,
        const MethodDecl* enclosingMethod,
        Span<const TemplateParamDecl> subParams,
        Span<const TypeArg> subArgs,
        SourceSpan span,
        b8& outVal,
        b8& outDependent,
        MVector<ParseError>& errors
    )const;
    [[nodiscard]] b8 evaluateAttrFloatExpr(
        const Expr* attrExpr,
        const ClassDecl* enclosingClass,
        const MethodDecl* enclosingMethod,
        Span<const TemplateParamDecl> subParams,
        Span<const TypeArg> subArgs,
        SourceSpan span,
        f32& outVal,
        b8& outDependent,
        MVector<ParseError>& errors
    )const;
    [[nodiscard]] b8 evaluatePipelineStateExprs(
        const ClassDecl* enclosingClass,
        Span<const TemplateParamDecl> subParams,
        Span<const TypeArg> subArgs,
        SourceSpan span,
        b8 allowDependent,
        GpuPipelineStateDesc& ps,
        MVector<ParseError>& errors
    )const;
    [[nodiscard]] b8 canonicalizeGpuTemplateArgs(
        Span<const TemplateParamDecl> tmplParams,
        SourceSpan span,
        MVector<TypeArg>& args,
        MVector<ParseError>& errors
    )const;
    [[nodiscard]] b8 isValueHelperTemplate(const MethodDecl& method, b8 allowAggregate)const noexcept;
    [[nodiscard]] b8 canDeferTemplateOperator(const ClassDecl* ownerClass, const MethodDecl& method, const TemplateParamDecl& param);
    void specializeNumericHelper(const MethodDecl& target, const TypeRef* receiver, const MethodDecl* caller, Expr& call, MVector<ParseError>& errors);
    [[nodiscard]] TypeRef* cloneSpecializedType(const TypeRef* type, Span<const TemplateParamDecl> params, Span<const TypeArg> args);
    [[nodiscard]] MethodDecl* cloneSpecializedMethod(
        const MethodDecl& original, MStringView name, Span<const TemplateParamDecl> params, Span<const TypeArg> args
    );
    [[nodiscard]] b8 concretizeGpuTemplateInstantiation(
        TranslationUnit& unit,
        GpuTemplateInstantiation& inst,
        MethodDecl* kernel,
        ClassDecl* pipeline,
        MVector<MString>* localResolvedVirtualNames,
        MVector<ParseError>& errors
    );
    [[nodiscard]] b8 finalizeGpuPipelineRayTracingSizes(TranslationUnit& unit, MVector<ParseError>& errors)const;
    [[nodiscard]] b8 finalizeGpuPipelineAmplificationPayloads(TranslationUnit& unit, MVector<ParseError>& errors)const;
    void queueCpuRunCheck(
        SourceSpan span,
        const MethodDecl* kernel,
        const ClassDecl* pipeline,
        MStringView errorMessage,
        Span<const TemplateParamDecl> templateParams = {},
        Span<const TypeArg> templateArgs = {}
    );
    [[nodiscard]] b8 checkCpuThresholdExpr(ClassDecl* pipeline, MethodDecl& context, Expr& threshold, MVector<ParseError>& errors);
    [[nodiscard]] b8 prepareGpuDeclarations(b8 fullCheck, TranslationUnit& unit, MVector<ParseError>& errors);
    [[nodiscard]] b8 checkGpuTemplateInstantiations(TranslationUnit& unit, MVector<ParseError>& errors);
    [[nodiscard]] b8 checkPendingGpuTemplateInstantiationBodies(TranslationUnit& unit, MVector<ParseError>& errors);

    [[nodiscard]] const TypeRef* inferGpuKernelCallTypeRef(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, Span<const ScopedVarInfo> scope)const noexcept;
    [[nodiscard]] MStringView inferExprTypeNameFastPrefix(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, Span<const ScopedVarInfo> scope)const noexcept;
    [[nodiscard]] MStringView inferExprTypeNameFallbackSuffix(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, Span<const ScopedVarInfo> scope)const noexcept;
    [[nodiscard]] MStringView inferExprTypeName(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, Span<const ScopedVarInfo> scope)const noexcept;
    [[nodiscard]] const TypeRef* inferExprTypeRefUncached(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, Span<const ScopedVarInfo> scope)const noexcept;
    [[nodiscard]] const TypeRef* inferExprTypeRef(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, Span<const ScopedVarInfo> scope)const noexcept;
    [[nodiscard]] MStringView inferExprBaseType(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, Span<const ScopedVarInfo> scope, const TypeRef** outTypeRef = nullptr)const noexcept;
    [[nodiscard]] b8 isGpuGraphPassExpr(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& arg0, Span<const ScopedVarInfo> scope, MStringView* outCmdBase = nullptr)const noexcept;


private:
    MetaArena& m_arena;
    SymbolTable& m_symbols;
    LayoutOptimizer m_layoutOptimizer;
    ParallelGraphValidator m_parallelValidator;
    HashMap<MStringView, u8, MetaArena, MStringViewHash> m_recordedRequiredHeaders;
    HashMap<MStringView, u8, MetaArena, MStringViewHash> m_recordedTypeHeaders;

    MVector<MethodDecl*> m_synthesizedGpuKernels;
    MVector<GpuForCall> m_gpuForCalls;
    HashMap<MStringView, MethodDecl*, MetaArena, MStringViewHash> m_numericHelpers;
    MVector<MethodDecl*> m_pendingNumericHelpers;

    MVector<PendingAggregateCall> m_pendingAggregateCalls;
    HashSet<const MethodDecl*, MetaArena> m_numericOperatorTemplates;

    MVector<NonNumericHelperCall> m_nonNumericHelperCalls;
    b8 m_hasGpuForTemplates = false;
    MVector<MStringView> m_activeComputeGroupSharedNames;
    MVector<Stmt*> m_visibleGpuTasks;
    MVector<MString> m_localResolvedGpuVirtualNames;
    HashSet<const GpuTemplateInstantiation*, MetaArena> m_checkedGpuInstantiations;
    MVector<const MethodDecl*> m_checkedHostMethods;
    MVector<MethodDecl*> m_importedHostHelpers;
    MVector<PendingCpuRunCheck> m_pendingCpuRunChecks;
    TranslationUnit* m_activeUnit = nullptr;
    const TypeRef* m_activeLambdaReturnType = nullptr;
    u32 m_parallelDepth = 0u;
    u32 m_loopDepth = 0u;
    u32 m_switchDepth = 0u;
    u32 m_gpuForCounter = 0u;
    u32 m_gpuForHelperCounter = 0u;
    b8 m_inGpuContext = false;
    b8 m_inLambda = false;
    b8 m_activeLambdaMutatesContainer = false;
    b8 m_inClassArenaContext = false;
    b8 m_activeParallelBlockUsesScratch = false;
    b8 m_recordGlobalHeaders = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


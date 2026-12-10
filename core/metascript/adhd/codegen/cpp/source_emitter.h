// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../codegen_common.h"
#include "cpp_type_emitter.h"
#include "simd_codegen_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 IsNameLiteralOnlyUnit(const TranslationUnit& unit)noexcept;
[[nodiscard]] b8 IsScalarLiteralOnlyUnit(const TranslationUnit& unit)noexcept;


class SourceEmitter final{
public:
    SourceEmitter(MetaArena& arena, const SymbolTable& symbols)noexcept
        : m_arena(arena)
        , m_symbols(symbols)
        , m_typeEmitter(symbols)
        , m_activeLocalVarDecls(arena)
    {}


public:
    [[nodiscard]] MString emitSource(const TranslationUnit& unit, MStringView headerIncludePath, MStringView namespacePath)const;

    void setCurrentNamespace(const MStringView namespacePath)const noexcept{ m_typeEmitter.setCurrentNamespace(namespacePath); }
    void setLocalNamespace(const MStringView namespacePath)const noexcept{ m_typeEmitter.setLocalNamespace(namespacePath); }

    void setActiveOwnerClassContext(const ClassDecl* ownerClass, const b8 ownerNeedsArena)const noexcept{
        m_activeOwnerClass = ownerClass;
        m_activeOwnerNeedsArena = ownerNeedsArena;
    }
    void setActiveTemplateContext(
        const Span<const TemplateParamDecl> templateParams,
        const Span<const TypeArg> templateArgs,
        const Span<const FieldDecl* const> orderedFields
    )const noexcept{
        m_activeTemplateParams = templateParams;
        m_activeTemplateArgs = templateArgs;
        m_activeOrderedFields = orderedFields;
    }
    void setInFieldInitializer(const b8 inFieldInit)const noexcept{ m_inFieldInitializer = inFieldInit; }
    [[nodiscard]] MStringView lambdaExceptionSpec()const noexcept{ return m_allowsCppUnwind ? "" : "noexcept"; }
    [[nodiscard]] b8 inFieldInitializer()const noexcept{ return m_inFieldInitializer; }
    [[nodiscard]] Span<const TemplateParamDecl> activeTemplateParams()const noexcept{ return m_activeTemplateParams; }
    [[nodiscard]] Span<const TypeArg> activeTemplateArgs()const noexcept{ return m_activeTemplateArgs; }
    [[nodiscard]] Span<const FieldDecl* const> activeOrderedFields()const noexcept{ return m_activeOrderedFields; }
    [[nodiscard]] const ClassDecl* activeOwnerClass()const noexcept{ return m_activeOwnerClass; }
    [[nodiscard]] b8 activeOwnerNeedsArena()const noexcept{ return m_activeOwnerNeedsArena; }
    [[nodiscard]] MStringView activeClassArenaExpr()const noexcept{
        return (m_activeOwnerClass && m_activeOwnerClass->usesStaticClassArena())
            ? MStringView("static_cast<::ArenaBase&>(s_ClassArena)")
            : MStringView("(*this->__adhd_arena)");
    }

    void emitSynthesizedNoexceptClauses(MString& out, Span<const NoexceptClause> clauses)const;
    void emitOutOfClassCallable(MString& out, const ClassDecl* ownerClass, const MethodDecl& callable, b8 emitBody, b8 emitInlineKeyword, b8 includeTemplateDefaults = false)const;
    struct CpuRunnerEmitKind{
        enum Enum : u8{
            DeclRunCpu,
            DefRunCpu,
            DefRunCpuImpl,
        };
    };
    struct CpuAtomicOp{
        enum Enum : u8{
            None,
            Add,
            And,
            Or,
            Xor,
            Exchange,
            Min,
            Max,
            CompareExchange,
        };
    };
    [[nodiscard]] static CpuAtomicOp::Enum TryClassifyCpuAtomicOp(MStringView opName)noexcept;
    void emitGpuCpuHelperMethods(MString& out, const ClassDecl* ownerPipeline, const MVector<const MethodDecl*>& helpers, b8 runnerUsesWaveSync = false)const;
    void emitCpuRunnerTypeCpp(MString& out, const TypeRef& type, b8 isMut)const;
    void emitCpuRunnerHandleStructDefs(MString& out, const MethodDecl& kernel, Span<const MethodDecl* const> helpers, const ClassDecl* ownerPipeline)const;
    void emitParallelForIndexLambda(MString& out)const;
    void emitGpuKernelCpuRunnerSignature(MString& out, const MethodDecl& kernel, CpuRunnerEmitKind::Enum kind, const ClassDecl* ownerPipeline = nullptr, const GpuTemplateInstantiation* gpuTemplateInst = nullptr)const;
    void emitGpuKernelCpuRunnerImpl(MString& out, const MethodDecl& kernel, const ClassDecl* ownerPipeline = nullptr, const GpuTemplateInstantiation* gpuTemplateInst = nullptr)const;
    void emitGpuKernelCpuRunner(MString& out, const MethodDecl& kernel, const ClassDecl* ownerPipeline = nullptr)const;
    void emitMethodBodyBlock(MString& out, const MethodDecl& method, u32 indent)const;
    void emitConstructorNotNullInitializers(MString& out, Span<const FieldDecl* const> orderedFields, const MethodDecl& ctor)const;
    void emitExpr(MString& out, const Expr& expr, b8 omitOuterBinaryParens = false)const;
    void beginLineTracking(const TranslationUnit* unit, MStringView generatedFilename)const noexcept{
        m_lineTracker.begin(unit, generatedFilename);
    }
    void resetLineTrackingToGenerated(MString& out)const{
        m_lineTracker.resetToGenerated(out);
    }

    struct SuppressLineDirectivesScope final : NoCopy{
        explicit SuppressLineDirectivesScope(const SourceEmitter& self)noexcept
            : m_self(self)
        {
            ++m_self.m_suppressLineDirectivesDepth;
        }
        ~SuppressLineDirectivesScope()noexcept{
            --m_self.m_suppressLineDirectivesDepth;
        }

    private:
        const SourceEmitter& m_self;
    };


private:
    friend class SimdConstructorEmitter;
    friend class SimdEmissionFragments;
    friend class SimdBinaryEmitter;
    friend class SimdCallEmitter;
    friend class SimdStorageEmitter;
    friend class SimdLogicEmitter;
    friend class BuiltinCallEmitter;
    friend class ParallelStatementEmitter;
    friend class SwitchStatementEmitter;
    friend class ConstructorArgumentEmitter;


private:
    void emitCallTargetExpr(MString& out, const Expr* lhs, b8 isBuiltinCall, b8 isUserCallableCall, Span<const TypeArg> callTemplateArgs = {})const;
    void emitExprImpl(MString& out, const Expr& expr, b8 omitOuterBinaryParens, u8 suppressWrapMask)const;
    void emitIndent(MString& out, u32 indent)const;
    void emitScratchArenaPrologue(MString& out, u32 indent, MStringView arenaName)const;
    [[nodiscard]] b8 statementsNeedSimdFloatingPointEnv(Span<const Stmt* const> statements)const noexcept;
    void emitUnusedParamSuppressions(MString& out, Span<const ParamDecl> params, Span<const Stmt* const> statements, u32 indent)const;
    void emitStatementList(MString& out, Span<const Stmt* const> statements, u32 indent)const;
    void emitWaveScopeGuardIfNeeded(MString& out, Span<const Stmt* const> statements, u32 indent)const;
    void emitLoopBodyStatements(MString& out, Span<const Stmt* const> statements, u32 indent)const;
    void emitWaveLoopBegin(MString& out, const Stmt& loopStmt, u32 indent, u32& outLoopSiteId, u32& outLoopIndent, b8 extraInitOne = false)const;
    void emitWaveLoopEnd(MString& out, b8 wrapWaveLoop, u32 indent)const;
    void emitWaveLoopCondition(MString& out, b8 wrapWaveLoop, u32 loopSiteId, const Expr* condExpr, b8 advanceAfterCond = false)const;
    void emitCpuRunnerHelperCall(MString& out, usize helperIndex, const MethodDecl& helperFn, MStringView extraArgsText, Span<const Expr* const> argExprs)const;
    void emitStmt(MString& out, const Stmt& stmt, u32 indent)const;
    [[nodiscard]] b8 isDirectSimdRegExpr(const Expr& expr)const noexcept;
    [[nodiscard]] b8 tryEmitSimdVarDeclStmt(MString& out, const Stmt& stmt, u32 indent)const;
    [[nodiscard]] b8 tryEmitSimdAssignStmt(MString& out, const Stmt& stmt, u32 indent)const;
    [[nodiscard]] b8 tryEmitSimdReturnStmt(MString& out, const Stmt& stmt, u32 indent)const;
    void emitSimdLaneGetExpr(MString& out, const Expr& vecExpr, u32 lane, const Expr* dynamicIndexExpr)const;
    void emitSimdRegExpr(MString& out, const Expr& expr, MStringView expectedSimdType)const;
    [[nodiscard]] b8 tryEmitScalarFloatExpr(MString& out, const Expr& expr)const;
    [[nodiscard]] b8 tryEmitScalarFloatCall(MString& out, const Expr& expr)const;
    [[nodiscard]] b8 tryEmitSimdRegisterCall(MString& out, MStringView callee, const Expr& expr)const;
    [[nodiscard]] b8 tryEmitFusedSimdLogicChain(MString& out, const Expr& expr, b8 omitOuterBinaryParens)const;
    void emitHoistedGroupSharedVarDecl(MString& out, const Stmt& stmt, MStringView remappedName, u32 indent)const;
    static void EmitCpuAtomicBody(
        MString& out,
        CpuAtomicOp::Enum op,
        MStringView destVar,
        MStringView elemType,
        MStringView valExpr,
        MStringView cmpExpr,
        MStringView parallelCond,
        b8 isConstexprParallel,
        MStringView prevOutVar
    );

    static constexpr u8 s_SuppressDirectSimdReg = 1u << 6u;


private:
    MetaArena& m_arena;
    const SymbolTable& m_symbols;
    CppTypeEmitter m_typeEmitter;
    [[nodiscard]] Span<const Stmt* const> activeLocalVarDecls()const noexcept{
        return Span<const Stmt* const>(m_activeLocalVarDecls.data(), m_activeLocalVarDecls.size());
    }


private:
    mutable const ClassDecl* m_activeOwnerClass = nullptr;
    mutable b8 m_activeOwnerNeedsArena = false;
    mutable Span<const TemplateParamDecl> m_activeTemplateParams{};
    mutable Span<const TypeArg> m_activeTemplateArgs{};
    mutable Span<const FieldDecl* const> m_activeOrderedFields{};
    mutable b8 m_inFieldInitializer = false;
    mutable b8 m_inGpuCpuRunner = false;
    mutable b8 m_inGpuCpuCoroutine = false;
    mutable b8 m_inGpuCpuWaveCoroutine = false;
    mutable b8 m_inGpuCpuHasHelperGroupShared = false;
    mutable b8 m_inGpuCpuRunnerUsesWaveSync = false;
    mutable u32 m_gpuCpuWaveSiteCounter = 0u;
    mutable b8 m_allowsCppUnwind = false;
    mutable b8 m_inConditionalNoexcept = false;
    mutable b8 m_emittingScalarSimd = false;
    mutable const MVector<const MethodDecl*>* m_cpuRunnerHelpers = nullptr;
    mutable const ClassDecl* m_cpuRunnerPipeline = nullptr;
    mutable const HashMap<const Stmt*, MString, MetaArena>* m_cpuRunnerGroupSharedRemap = nullptr;
    mutable const MStringMap<MString>* m_noexceptLocalSubstitutions = nullptr;
    mutable const HashMap<const Expr*, MString, MetaArena>* m_noexceptSubexprSubstitutions = nullptr;
    mutable const Expr* m_wrappedAssignOwnerSubExpr = nullptr;
    mutable MStringView m_wrappedAssignOwnerSubName;
    struct CpuRunnerEmitScope;
    [[nodiscard]] b8 collectCpuRunnerHelpers(const MethodDecl& kernel, const ClassDecl* ownerPipeline, MVector<const MethodDecl*>& outHelpers)const noexcept;
    [[nodiscard]] b8 instantiatedStatementsNeedScratchArena(Span<const Stmt* const> statements)const;
    [[nodiscard]] b8 instantiatedExprNeedsScratchArena(const Expr* expr)const;
    mutable const TypeRef* m_activeCallerArenaReturnType = nullptr;
    mutable u32 m_parallelWorkerDepth = 0u;
    mutable b8 m_hasActiveTaskScope = false;
    mutable u32 m_taskGuardCounter = 0u;
    mutable u32 m_activeSwitchBreakLabelLine = 0u;
    mutable TokenType::Enum m_unfusedLogicOp = TokenType::EndOfFile;
    mutable const MVector<const Expr*>* m_skippedCtorAssignExprs = nullptr;
    mutable MVector<const Stmt*> m_activeLocalVarDecls;
    mutable Span<const Stmt* const> m_remainingBlockStatements;
    mutable LineDirectiveTracker m_lineTracker;
    mutable u32 m_suppressLineDirectivesDepth = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


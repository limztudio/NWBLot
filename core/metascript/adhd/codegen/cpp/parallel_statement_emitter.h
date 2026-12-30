// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "source_emitter.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class ParallelStatementEmitter final{
public:
    class BlockTaskScopeTracker final{
    public:
        BlockTaskScopeTracker(const SourceEmitter& emitter, Span<const Stmt* const> statements)noexcept;
        ~BlockTaskScopeTracker()noexcept;


    public:
        void beforeStatement(MString& out, usize index, u32 indent);
        void afterStatement(MString& out, const Stmt& stmt, Span<const Stmt* const> remaining, u32 indent);


    private:
        const SourceEmitter& m_emitter;
        Span<const Stmt* const> m_statements;
        b8 m_prevHasActiveTaskScope = false;
        b8 m_pendingLocalScope = false;
        usize m_firstTaskStmtIndex = 0u;
        usize m_prevGpuForTaskCount = 0u;
        usize m_prevGpuComputeScopeCount = 0u;
        usize m_gpuGuardEpochStart = 0u;
    };


public:
    [[nodiscard]] static b8 StmtUsesTaskScope(const Stmt& stmt, b8 includeNestedLambdasAndGpuFor = false)noexcept;
    [[nodiscard]] static b8 StmtsUseTaskScope(Span<const Stmt* const> statements, b8 includeNestedLambdasAndGpuFor = false)noexcept;
    [[nodiscard]] static b8 StatementsContainAsyncParallelStmt(Span<const Stmt* const> statements)noexcept;
    [[nodiscard]] static b8 NeedsLocalTaskScopeInList(Span<const Stmt* const> statements, usize& outFirstTaskStmtIndex)noexcept;


public:
    explicit ParallelStatementEmitter(const SourceEmitter& emitter)noexcept
        : m_emitter(emitter)
    {}


public:
    void emitTaskSchedulerPrologue(MString& out, u32 indent)const;
    void emitTaskScopeDecl(MString& out, u32 indent)const;
    void emitGpuComputeScopeFlushGuard(MString& out, MStringView scopeVarName, u32 indent)const;
    void emitFlushActiveGpuScopes(MString& out, u32 indent)const;
    void emitTaskScopeJoinGuard(MString& out, u32 indent, u32 guardId)const;
    void emitLoopBodyTaskGuardIfNeeded(MString& out, Span<const Stmt* const> statements, u32 indent)const;

    [[nodiscard]] b8 tryEmitParallelWaitStmt(MString& out, const Stmt& stmt, u32 indent)const;
    void emitParallelStmt(MString& out, const Stmt& stmt, u32 indent)const;


private:
    const SourceEmitter& m_emitter;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


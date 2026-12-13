// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "slang_expr_emitter.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class LineDirectiveTracker;

class SlangStmtEmitter final{
public:
    SlangStmtEmitter(MetaArena& arena, const SlangTypeEmitter& typeEmitter, const SlangExprEmitter& exprEmitter)noexcept
        : m_arena(arena)
        , m_typeEmitter(typeEmitter)
        , m_exprEmitter(exprEmitter)
        , m_forRangeRemap(arena)
    {}


public:
    void resetCounters()const noexcept{
        m_forRangeCounter = 0u;
        m_activeSwitchOuterContinueFlagId = 0u;
        m_subscriptRewriteReturnAsSet = false;
        m_forRangeRemap.clear();
        m_exprEmitter.setForRangeRemap(nullptr);
    }
    void setLineTracker(const LineDirectiveTracker* const lineTracker)const noexcept{ m_lineTracker = lineTracker; }
    void setSubscriptRewriteReturnAsSet(const b8 enabled)const noexcept{ m_subscriptRewriteReturnAsSet = enabled; }
    void emitCallableBody(MString& out, Span<const Stmt* const> statements, u32 indent, const TypeRef* returnType)const;
    void emitStatementList(MString& out, Span<const Stmt* const> statements, u32 indent)const;
    void emitStmt(MString& out, const Stmt& stmt, u32 indent)const;


private:
    void emitDiagnosticStmt(MString& out, const Stmt& stmt, u32 indent)const;
    void emitIfChainStatements(MString& out, Span<const Stmt* const> statements, u32 indent)const;
    void emitSwitchStmt(MString& out, const Stmt& stmt, u32 indent)const;


private:
    MetaArena& m_arena;
    const SlangTypeEmitter& m_typeEmitter;
    const SlangExprEmitter& m_exprEmitter;
    mutable const LineDirectiveTracker* m_lineTracker = nullptr;
    mutable const TypeRef* m_returnType = nullptr;
    mutable u32 m_forRangeCounter = 0u;
    mutable u32 m_activeSwitchOuterContinueFlagId = 0u;
    mutable b8 m_subscriptRewriteReturnAsSet = false;
    mutable HashMap<const Stmt*, MString, MetaArena> m_forRangeRemap;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


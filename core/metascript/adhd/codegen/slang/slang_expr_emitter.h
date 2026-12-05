// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "slang_type_emitter.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class SlangExprEmitter final{
public:
    SlangExprEmitter(MetaArena& arena, const SlangTypeEmitter& typeEmitter)noexcept
        : m_arena(arena)
        , m_typeEmitter(typeEmitter)
    {}


public:
    void setGroupSharedRemap(const HashMap<MStringView, MString, MetaArena, MStringViewHash>* const remap)const noexcept{ m_groupSharedRemap = remap; }
    void setOwnerClass(const ClassDecl* const ownerClass)const noexcept{ m_ownerClass = ownerClass; }
    void emitExpr(MString& out, const Expr& expr, b8 omitOuterBinaryParens = false)const;
    void emitBuiltinConstructExpr(MString& out, MStringView baseType, Span<const Expr* const> arguments)const;


private:
    void emitExprImpl(MString& out, const Expr& expr, b8 omitOuterBinaryParens, b8 padRegSwizzle)const;
    void emitCallExpr(MString& out, const Expr& expr)const;


private:
    MetaArena& m_arena;
    const SlangTypeEmitter& m_typeEmitter;
    mutable const HashMap<MStringView, MString, MetaArena, MStringViewHash>* m_groupSharedRemap = nullptr;
    mutable const ClassDecl* m_ownerClass = nullptr;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "slang_type_emitter.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct SlangKernelSemantics{
    struct Entry{
        u8 bit;
        MStringView type;
        MStringView name;
        MStringView input;
        MStringView semantic;
    };
    static constexpr Array<Entry, 4> s_Entries = {{
        { KernelSemanticBit::DispatchThreadId, "uint3", "__adhd_tid",  "__in_tid",  "SV_DispatchThreadID" },
        { KernelSemanticBit::GroupThreadId,    "uint3", "__adhd_gtid", "__in_gtid", "SV_GroupThreadID" },
        { KernelSemanticBit::GroupId,          "uint3", "__adhd_gid",  "__in_gid",  "SV_GroupID" },
        { KernelSemanticBit::GroupIndex,       "uint",  "__adhd_gidx", "__in_gidx", "SV_GroupIndex" },
    }};

    [[nodiscard]] static u8 CallableMask(const MethodDecl* method)noexcept{
        return method && !method->isSlangExtern && !SymbolTable::IsShaderEntrypoint(*method)
            ? method->deducedKernelSemanticMask
            : KernelSemanticBit::None;
    }

    static void AppendArgs(MString& out, const u8 mask, b8& needComma){
        for(const Entry& entry : s_Entries){
            if((mask & entry.bit) == 0u)
                continue;
            if(needComma)
                out.append(", ");
            needComma = true;
            out.append(entry.name);
        }
    }
};

struct SlangCallableConformedInterface{
    MString interfaceTypeText;

    explicit SlangCallableConformedInterface(MetaArena& arena)noexcept
        : interfaceTypeText(arena)
    {}
};

struct SlangFuncSigEntry{
    MString name;
    const TypeRef* returnType = nullptr;
    MVector<ParamDecl> params;
    MVector<TemplateParamDecl> genericParams;
    Span<const TemplateParamDecl> instTemplateParams;
    Span<const TypeArg> instTemplateArgs;
    MString key;

    explicit SlangFuncSigEntry(MetaArena& arena)noexcept
        : name(arena)
        , params(arena)
        , genericParams(arena)
        , key(arena)
    {}
};

struct SlangLambdaFunctorEntry{
    const Expr* expr = nullptr;
    i32 instIndex = -1;
    const ClassDecl* ownerClass = nullptr;
    MString name;
    MString declNamespace;
    MVector<SlangCallableConformedInterface> conformedInterfaces;
    MVector<TemplateParamDecl> ownerTemplateParams;
    Span<const TemplateParamDecl> instTemplateParams;
    Span<const TypeArg> instTemplateArgs;

    explicit SlangLambdaFunctorEntry(MetaArena& arena)noexcept
        : name(arena)
        , declNamespace(arena)
        , conformedInterfaces(arena)
        , ownerTemplateParams(arena)
    {}
};

struct SlangFreeFnWrapperEntry{
    const MethodDecl* fn = nullptr;
    MString name;
    MString declNamespace;
    MString calleeNamespace;
    MVector<SlangCallableConformedInterface> conformedInterfaces;

    explicit SlangFreeFnWrapperEntry(MetaArena& arena)noexcept
        : name(arena)
        , declNamespace(arena)
        , calleeNamespace(arena)
        , conformedInterfaces(arena)
    {}
};

struct SlangMethodFuncParamBinding{
    usize paramIndex = 0u;
    MString genericParamName;
    MString constraintTypeText;
    usize funcSigIndex = 0u;

    explicit SlangMethodFuncParamBinding(MetaArena& arena)noexcept
        : genericParamName(arena)
        , constraintTypeText(arena)
    {}
};

struct SlangMethodFuncInfo{
    const MethodDecl* method = nullptr;
    MVector<SlangMethodFuncParamBinding> bindings;

    explicit SlangMethodFuncInfo(MetaArena& arena)noexcept
        : bindings(arena)
    {}
};

class SlangCallableRegistry final{
public:
    explicit SlangCallableRegistry(MetaArena& arena)noexcept
        : m_arena(arena)
        , funcSigs(arena)
        , lambdas(arena)
        , freeFnWrappers(arena)
        , methodFuncInfos(arena)
    {}

    [[nodiscard]] const SlangLambdaFunctorEntry* findLambda(const Expr* const expr, const i32 instIndex)const noexcept{
        if(!expr)
            return nullptr;
        for(const SlangLambdaFunctorEntry& entry : lambdas){
            if(entry.expr == expr && entry.instIndex == instIndex)
                return &entry;
        }
        for(const SlangLambdaFunctorEntry& entry : lambdas){
            if(entry.expr == expr && entry.instIndex == -1)
                return &entry;
        }
        return nullptr;
    }

    [[nodiscard]] const SlangFreeFnWrapperEntry* findFreeFnWrapper(const MethodDecl* const fn)const noexcept{
        if(!fn)
            return nullptr;
        for(const SlangFreeFnWrapperEntry& entry : freeFnWrappers){
            if(entry.fn == fn)
                return &entry;
        }
        return nullptr;
    }

    [[nodiscard]] const SlangMethodFuncInfo* findMethodFuncInfo(const MethodDecl* const method)const noexcept{
        if(!method)
            return nullptr;
        for(const SlangMethodFuncInfo& info : methodFuncInfos){
            if(info.method == method)
                return &info;
        }
        return nullptr;
    }

public:
    MetaArena& m_arena;
    MVector<SlangFuncSigEntry> funcSigs;
    MVector<SlangLambdaFunctorEntry> lambdas;
    MVector<SlangFreeFnWrapperEntry> freeFnWrappers;
    MVector<SlangMethodFuncInfo> methodFuncInfos;
};

class SlangExprEmitter final{
public:
    SlangExprEmitter(MetaArena& arena, const SlangTypeEmitter& typeEmitter, SlangHelperNeeds& helpers)noexcept
        : m_arena(arena)
        , m_typeEmitter(typeEmitter)
        , m_helpers(helpers)
    {}


public:
    void setGroupSharedRemap(const HashMap<const Stmt*, MString, MetaArena>* const remap)const noexcept{ m_groupSharedRemap = remap; }
    void setForRangeRemap(const HashMap<const Stmt*, MString, MetaArena>* const remap)const noexcept{ m_forRangeRemap = remap; }
    void setOwnerClass(const ClassDecl* const ownerClass)const noexcept{ m_ownerClass = ownerClass; }
    void setLambdaThisRemap(const b8 remap)const noexcept{ m_inLambdaThisRemap = remap; }
    void setCallableRegistry(const SlangCallableRegistry* const registry)const noexcept{ m_callableRegistry = registry; }
    void setActiveCallableInstIndex(const i32 instIndex)const noexcept{ m_activeCallableInstIndex = instIndex; }
    [[nodiscard]] SlangExprEmitter forConstantInitializer()const noexcept{
        SlangExprEmitter result(*this);
        result.m_constantInitializer = true;
        return result;
    }
    [[nodiscard]] const SlangCallableRegistry* callableRegistry()const noexcept{ return m_callableRegistry; }
    void emitCallableTypeName(MString& out, const Expr& initExpr)const;
    void emitExpr(MString& out, const Expr& expr, b8 omitOuterBinaryParens = false)const;
    void emitValueForType(MString& out, const Expr& expr, const TypeRef* destination)const;
    [[nodiscard]] b8 emitGpuTypedView(MString& out, Span<const Expr* const> arguments)const;
    void emitArguments(MString& out, Span<const Expr* const> arguments, const MethodDecl* targetMethod = nullptr, const TypeRef* constructorType = nullptr)const;
    void emitBuiltinConstructExpr(MString& out, MStringView baseType, Span<const Expr* const> arguments)const;


private:
    struct ExpressionOptions{
        b8 omitOuterBinaryParens = false;
        b8 padRegSwizzle = true;
        b8 narrowToHalf = false;
        MStringView targetScalar{};
    };

    void emitExprImpl(MString& out, const Expr& expr, ExpressionOptions options)const;
    void emitCallExpr(MString& out, const Expr& expr, b8 widenHalfInputs)const;


private:
    MetaArena& m_arena;
    const SlangTypeEmitter& m_typeEmitter;
    SlangHelperNeeds& m_helpers;
    mutable const HashMap<const Stmt*, MString, MetaArena>* m_groupSharedRemap = nullptr;
    mutable const HashMap<const Stmt*, MString, MetaArena>* m_forRangeRemap = nullptr;
    mutable const ClassDecl* m_ownerClass = nullptr;
    b8 m_constantInitializer = false;
    mutable b8 m_inLambdaThisRemap = false;
    mutable const SlangCallableRegistry* m_callableRegistry = nullptr;
    mutable i32 m_activeCallableInstIndex = -1;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


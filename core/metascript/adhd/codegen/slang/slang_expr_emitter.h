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

    static void AppendArgs(const u8 mask, MString& out, b8& needComma){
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


public:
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

struct SlangUniformFieldKey{
    const void* owner = nullptr;
    u32 paramIndex = 0u;
    MStringView fieldName;

    [[nodiscard]] b8 operator==(const SlangUniformFieldKey& rhs)const noexcept = default;
};

struct SlangUniformFieldKeyHash{
    [[nodiscard]] usize operator()(const SlangUniformFieldKey& key)const noexcept{
        usize seed = static_cast<usize>(reinterpret_cast<uintptr_t>(key.owner));
        HashCombineHash(seed, static_cast<usize>(key.paramIndex));
        HashCombineHash(seed, MStringViewHash{}(key.fieldName));
        return seed;
    }
};

struct SlangUniformityInfo{
    HashMap<const Stmt*, u8, MetaArena> uniformLocals;
    HashMap<const Stmt*, u8, MetaArena> reassignedLocals;
    HashMap<const MethodDecl*, u64, MetaArena> uniformParamMasks;
    HashMap<const MethodDecl*, u64, MetaArena> reassignedParamMasks;
    HashMap<const MethodDecl*, u8, MetaArena> escapedFunctions;
    HashMap<const MethodDecl*, u8, MetaArena> returnsUniform;
    HashMap<const MethodDecl*, u8, MetaArena> returnsUniformIfArgsUniform;
    HashMap<const MethodDecl*, u8, MetaArena> uniformThisMethods;
    HashMap<SlangUniformFieldKey, u8, MetaArena, SlangUniformFieldKeyHash> uniformLocalFields;
    HashMap<SlangUniformFieldKey, u8, MetaArena, SlangUniformFieldKeyHash> uniformParamFields;
    HashMap<SlangUniformFieldKey, u8, MetaArena, SlangUniformFieldKeyHash> uniformThisFields;
    HashMap<SlangUniformFieldKey, u8, MetaArena, SlangUniformFieldKeyHash> uniformClassFields;
    HashMap<SlangUniformFieldKey, u8, MetaArena, SlangUniformFieldKeyHash> uniformReturnFields;

    explicit SlangUniformityInfo(MetaArena& arena)noexcept
        : uniformLocals(arena)
        , reassignedLocals(arena)
        , uniformParamMasks(arena)
        , reassignedParamMasks(arena)
        , escapedFunctions(arena)
        , returnsUniform(arena)
        , returnsUniformIfArgsUniform(arena)
        , uniformThisMethods(arena)
        , uniformLocalFields(arena)
        , uniformParamFields(arena)
        , uniformThisFields(arena)
        , uniformClassFields(arena)
        , uniformReturnFields(arena)
    {}

    [[nodiscard]] b8 isLocalUniform(const Stmt* decl)const noexcept{
        return decl && uniformLocals.find(decl) != uniformLocals.end();
    }

    [[nodiscard]] b8 isParamUniform(const MethodDecl* method, MStringView name)const noexcept;

    [[nodiscard]] b8 isExprUniform(
        const Expr& expr,
        const MethodDecl* activeMethod,
        const ClassDecl* ownerClass,
        const SymbolTable& symbols,
        const SlangTypeEmitter& typeEmitter
    )const noexcept;
};

[[nodiscard]] const TypeRef* ResolveFallbackTypeRef(
    const Expr& target,
    const MethodDecl* activeMethod,
    const ClassDecl* ownerClass,
    const SymbolTable& symbols,
    const SlangTypeEmitter* typeEmitter = nullptr,
    u32 depth = 0u
)noexcept;

class SlangExprEmitter final{
private:
    struct ExpressionOptions{
        b8 omitOuterBinaryParens = false;
        b8 padRegSwizzle = true;
        b8 narrowToHalf = false;
        b8 isLValue = false;
        b8 isStatementRoot = false;
        MStringView targetScalar{};
    };


public:
    SlangExprEmitter(MetaArena& arena, const SlangTypeEmitter& typeEmitter, SlangHelperNeeds& helpers, const b8 strictHalfRounding = true)noexcept
        : m_arena(arena)
        , m_typeEmitter(typeEmitter)
        , m_helpers(helpers)
        , m_strictHalfRounding(strictHalfRounding)
    {}


public:
    void setGroupSharedRemap(const HashMap<const Stmt*, MString, MetaArena>* const remap)const noexcept{ m_groupSharedRemap = remap; }
    void setForRangeRemap(const HashMap<const Stmt*, MString, MetaArena>* const remap)const noexcept{ m_forRangeRemap = remap; }
    void setOwnerClass(const ClassDecl* const ownerClass)const noexcept{ m_ownerClass = ownerClass; }
    void setLambdaThisRemap(const b8 remap)const noexcept{ m_inLambdaThisRemap = remap; }
    void setCallableRegistry(const SlangCallableRegistry* const registry)const noexcept{ m_callableRegistry = registry; }
    void setActiveCallableInstIndex(const i32 instIndex)const noexcept{ m_activeCallableInstIndex = instIndex; }
    void setUniformityInfo(const SlangUniformityInfo* const info)const noexcept{ m_uniformityInfo = info; }
    void setActiveMethod(const MethodDecl* const method)const noexcept{ m_activeMethod = method; }
    [[nodiscard]] const MethodDecl* activeMethod()const noexcept{ return m_activeMethod; }
    [[nodiscard]] SlangExprEmitter forConstantInitializer()const noexcept{
        SlangExprEmitter result(*this);
        result.m_constantInitializer = true;
        return result;
    }
    [[nodiscard]] const SlangCallableRegistry* callableRegistry()const noexcept{ return m_callableRegistry; }
    void emitCallableTypeName(MString& out, const Expr& initExpr)const;
    void emitExpr(MString& out, const Expr& expr, b8 omitOuterBinaryParens = false)const;
    void emitStmtExpr(MString& out, const Expr& expr)const;
    void emitValueForType(MString& out, const Expr& expr, const TypeRef* destination)const;
    [[nodiscard]] b8 emitGpuTypedView(MString& out, Span<const Expr* const> arguments)const;
    void emitArguments(MString& out, Span<const Expr* const> arguments, const MethodDecl* targetMethod = nullptr, const TypeRef* constructorType = nullptr)const;
    void emitBuiltinConstructExpr(MString& out, MStringView baseType, Span<const Expr* const> arguments)const;


private:
    [[nodiscard]] GpuHandleKind::Enum resolveGpuHandleKind(const Expr& expr)const noexcept;
    void emitUniformHandleReceiver(MString& out, const Expr& recv)const;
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
    b8 m_strictHalfRounding = true;
    mutable b8 m_inLambdaThisRemap = false;
    mutable const SlangCallableRegistry* m_callableRegistry = nullptr;
    mutable i32 m_activeCallableInstIndex = -1;
    mutable const SlangUniformityInfo* m_uniformityInfo = nullptr;
    mutable const MethodDecl* m_activeMethod = nullptr;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


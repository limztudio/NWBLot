// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../ast/ast_decl.h"
#include "../ast/builtin_type_semantics.h"
#include "../ast/operator_semantics.h"
#include "../sema/const_eval.h"

#include <global/numeric_text.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class SymbolTable;


inline constexpr MStringView s_AdhdGeneratedFileBanner = "// Compiled by ADHD Compiler " NWB_ADHD_COMPILER_VERSION "\r\n";
inline constexpr usize s_AdhdEmitReserveBytes = 4096u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GlobalInitializerAnalysis final{
public:
    enum Target : u8{ Cpp, Slang };
    enum Kind : u8{ Constant, Runtime, Scoped };


private:
    struct ClassInit{
        const ClassDecl* cls;
        const TypeRef* instance;
        b8 runtime;
    };


public:
    GlobalInitializerAnalysis(MetaArena& arena, const SymbolTable& symbols, const Target target)noexcept
        : m_symbols(symbols)
        , m_target(target)
        , m_kinds(arena)
        , m_classes(arena)
    {}


public:
    [[nodiscard]] Kind classify(const Stmt& decl);


private:
    [[nodiscard]] b8 classNeedsRuntime(const ClassDecl& cls, const TypeRef* instance);
    [[nodiscard]] Kind classifyExpr(const Expr* expr);
    [[nodiscard]] Kind classifyInitializer(const Expr* expr, Span<const Expr* const> args);


private:
    const SymbolTable& m_symbols;
    Target m_target;
    HashMap<const Stmt*, Kind, MetaArena> m_kinds;
    MVector<ClassInit> m_classes;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct PartitionedUnitDecls{
    HashMap<MStringView, u8, MetaArena, MStringViewHash> localAliasNames;
    HashMap<MStringView, u8, MetaArena, MStringViewHash> localClassNames;
    MVector<const TypeAliasDecl*> sortedAliases;
    MVector<const InterfaceDecl*> sortedInterfaces;
    MVector<const ClassDecl*> sortedClasses;
    MVector<const Stmt*> preAliasConsts;
    MVector<const Stmt*> preClassConsts;
    MVector<const Stmt*> postClassConsts;
    MVector<const Stmt*> postGpuWrapperConsts;


public:
    explicit PartitionedUnitDecls(MetaArena& arena)noexcept
        : localAliasNames(arena)
        , localClassNames(arena)
        , sortedAliases(arena)
        , sortedInterfaces(arena)
        , sortedClasses(arena)
        , preAliasConsts(arena)
        , preClassConsts(arena)
        , postClassConsts(arena)
        , postGpuWrapperConsts(arena)
    {}
};

inline void EmitCodegenIndent(MString& out, const u32 indent){
    for(u32 i = 0u; i < indent; ++i)
        out.append("    ");
}

[[nodiscard]] MStringView MapVkSpecConstBaseTypeName(const TypeRef* tr, const SymbolTable& symbols)noexcept;
[[nodiscard]] MStringView MapVkSpecConstFactoryName(const TypeRef* tr, const SymbolTable& symbols)noexcept;
[[nodiscard]] MStringView MapVkSpecConstCppTypeName(const TypeRef* tr, const SymbolTable& symbols)noexcept;

void SplitNamespacePath(MStringView namespacePath, MVector<MStringView>& outSegments);
void PartitionUnitDeclarations(const TranslationUnit& unit, const SymbolTable& symbols, MetaArena& arena, PartitionedUnitDecls& out);
void AppendEscapedLineDirectivePath(MString& out, AStringView path);
void AppendIntegerLiteral(MString& out, MStringView text, b8 stripSeparators = false);
[[nodiscard]] MString DeriveGeneratedOutputName(MStringView virtualFilePath, MStringView suffix, MetaArena& arena);

struct SwitchCaseGroup{
    usize beginIndex = 0u;
    usize endIndex = 0u;
    b8 hasDefault = false;
};

[[nodiscard]] inline SwitchCaseGroup AdvanceSwitchCaseGroup(const Span<const SwitchCase> cases, const usize startIdx)noexcept{
    SwitchCaseGroup group{ startIdx, startIdx, cases[startIdx].isDefault };
    while(group.endIndex + 1u < cases.size() && cases[group.endIndex].statements.empty()){
        ++group.endIndex;
        if(cases[group.endIndex].isDefault)
            group.hasDefault = true;
    }
    return group;
}

[[nodiscard]] b8 StatementsContainBreak(Span<const Stmt* const> statements)noexcept;
[[nodiscard]] b8 StatementsContainOuterLoopContinue(Span<const Stmt* const> statements)noexcept;
[[nodiscard]] b8 CaseNeedsDoWhileBreakLowering(Span<const Stmt* const> statements)noexcept;
[[nodiscard]] b8 TypeRefUsesLocalGpuVariantEnum(const TypeRef& type, const SymbolTable& symbols, u32 depth = 0u)noexcept;

inline void AppendSignedI64Decimal(MString& out, const i64 value){
    if(value < 0){
        out.push_back('-');
        const u64 absVal = static_cast<u64>(-(value + 1)) + 1u;
        AppendUnsignedDecimal(out, absVal);
        return;
    }
    AppendUnsignedDecimal(out, static_cast<u64>(value));
}

template<typename Hooks>
void EmitConstantExprCommon(
    MString& out,
    const Expr& expr,
    const SymbolTable& symbols,
    const u8 parentPrecedence,
    const b8 isRightChild,
    Hooks&& hooks
){
    switch(expr.kind){
    case ExprKind::IntegerLiteral:
        hooks.emitIntOrFallback(out, expr);
        return;
    case ExprKind::BoolLiteral:
        out.append(expr.text.data(), expr.text.size());
        return;
    case ExprKind::Identifier:
        hooks.emitToken(out, expr.text);
        return;
    case ExprKind::ScopeAccess:{
        if(expr.scopeChain.empty())
            return;
        if(!hooks.tryEmitScopeHead(out, expr))
            return;
        for(usize i = 1u; i < expr.scopeChain.size(); ++i){
            out.append("::");
            out.append(expr.scopeChain[i].data(), expr.scopeChain[i].size());
        }
        return;
    }
    case ExprKind::MemberAccess:{
        i64 evaluated = 0;
        if(TryEvaluateExprConstant(&expr, symbols, evaluated)){
            AppendSignedI64Decimal(out, evaluated);
            return;
        }
        if(expr.lhs)
            EmitConstantExprCommon(out, *expr.lhs, symbols, 15u, false, hooks);
        out.push_back('.');
        out.append(expr.text.data(), expr.text.size());
        return;
    }
    case ExprKind::Unary:{
        const Expr* const operand = expr.lhs ? expr.lhs : expr.rhs;
        const MStringView sym = OperatorSemantics::MapTokenTypeToOperatorSymbol(expr.op);
        if(parentPrecedence > 11u)
            out.push_back('(');
        if(!expr.isPostfix)
            out.append(sym.data(), sym.size());
        if(operand){
            if(!expr.isPostfix && !sym.empty() && sym[0] == '-' && operand->kind == ExprKind::Unary && operand->op == TokenType::Minus)
                out.push_back(' ');
            EmitConstantExprCommon(out, *operand, symbols, 11u, false, hooks);
        }
        if(expr.isPostfix)
            out.append(sym.data(), sym.size());
        if(parentPrecedence > 11u)
            out.push_back(')');
        return;
    }
    case ExprKind::Binary:{
        const u8 prec = OperatorSemantics::BinaryOperatorPrecedence(expr.op);
        const b8 needParens = (parentPrecedence > 0u && (prec != parentPrecedence || (isRightChild && prec == parentPrecedence)))
            || (parentPrecedence == 0u && (expr.op == TokenType::Greater || expr.op == TokenType::GreaterGreater || expr.op == TokenType::GreaterEqual));
        if(needParens)
            out.push_back('(');
        if(expr.lhs)
            EmitConstantExprCommon(out, *expr.lhs, symbols, prec, false, hooks);
        const MStringView sym = OperatorSemantics::MapTokenTypeToOperatorSymbol(expr.op);
        out.push_back(' ');
        out.append(sym.data(), sym.size());
        out.push_back(' ');
        if(expr.rhs)
            EmitConstantExprCommon(out, *expr.rhs, symbols, prec, true, hooks);
        if(needParens)
            out.push_back(')');
        return;
    }
    case ExprKind::Cast:
        if(hooks.emitCastBegin(out, expr)){
            if(expr.lhs)
                EmitConstantExprCommon(out, *expr.lhs, symbols, 0u, false, hooks);
            out.push_back(')');
        }
        else if(expr.lhs){
            EmitConstantExprCommon(out, *expr.lhs, symbols, parentPrecedence, isRightChild, hooks);
        }
        return;
    default:
        hooks.emitIntOrFallback(out, expr);
        return;
    }
}

namespace GpuPushConstantKind{
    enum Enum : u8{
        Regular = 0u,
        Span,
        Ptr,
        OpaqueHandle,
        Bool32,
    };
};

struct GpuPushConstantFieldInfo{
    GpuPushConstantKind::Enum kind = GpuPushConstantKind::Regular;
    GpuHandleKind::Enum handleKind = GpuHandleKind::None;
    MStringView baseName;
    const TypeRef* effectiveType = nullptr;
};

[[nodiscard]] GpuPushConstantFieldInfo ClassifyGpuPushConstantField(const TypeRef& type, const SymbolTable& symbols)noexcept;


class LineDirectiveTracker final{
public:
    void begin(const TranslationUnit* const unit, const MStringView generatedFilename = {})noexcept{
        m_unit = unit;
        m_generatedFilename = generatedFilename;
        m_lastFileIndex = Limit<u32>::s_Max;
        m_lastLine = 0u;
        m_inGeneratedCode = true;
        m_hasEmittedUserLine = false;
        m_countedOffset = 0u;
        m_physicalLine = 1u;
    }

    void emitLine(MString& out, SourceSpan span)const;
    void resetToGenerated(MString& out)const;
    [[nodiscard]] const TranslationUnit* unit()const noexcept{ return m_unit; }


private:
    void advancePhysicalLineCounter(const MString& out)const noexcept;


private:
    const TranslationUnit* m_unit = nullptr;
    MStringView m_generatedFilename{};
    mutable u32 m_lastFileIndex = Limit<u32>::s_Max;
    mutable u32 m_lastLine = 0u;
    mutable b8 m_inGeneratedCode = true;
    mutable b8 m_hasEmittedUserLine = false;
    mutable usize m_countedOffset = 0u;
    mutable u32 m_physicalLine = 1u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


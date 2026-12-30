// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "borrow_lifetime_analyzer.h"
#include "gpu_partition_analyzer.h"
#include "const_eval.h"

#include <core/metascript/adhd/ast/operator_semantics.h>

#include <global/numeric_text.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_borrow_lifetime{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct WriteBackBlock{
    const WriteBackBlock* outer;
    Span<Stmt* const> statements;
    usize index;
};

[[nodiscard]] MStringView ExprTypeName(const Expr& expr, const SymbolTable& symbols)noexcept{
    const TypeRef* type = expr.cachedTypeRef;
    if(!type && expr.resolvedLocalDecl)
        type = expr.resolvedLocalDecl->inferredAutoType ? expr.resolvedLocalDecl->inferredAutoType : expr.resolvedLocalDecl->varType;
    type = symbols.unwrapTypeAlias(type);
    return type ? symbols.resolveBaseTypeName(type->name) : MStringView{};
}

[[nodiscard]] const Expr* Initializer(const Stmt& decl)noexcept{
    return decl.expr ? decl.expr : (decl.isCtorInit && !decl.arguments.empty() ? decl.arguments[0] : nullptr);
}

struct ResourceRange{
    const Expr* owner = nullptr;
    u64 begin = 0u;
    u64 end = Limit<u64>::s_Max;
    b8 dynamic = false;
    ResourceRange* next = nullptr;

    void append(MetaArena& arena, const ResourceRange& value){
        for(const ResourceRange* src = &value; src && src->owner; src = src->next){
            ResourceRange* tail = this;
            while(tail->owner){
                if(tail->owner == src->owner && tail->begin == src->begin && tail->end == src->end && tail->dynamic == src->dynamic)
                    break;
                if(!tail->next)
                    tail->next = ::new(arena.allocate(alignof(ResourceRange), sizeof(ResourceRange))) ResourceRange{};
                tail = tail->next;
            }
            if(!tail->owner){
                *tail = *src;
                tail->next = nullptr;
            }
        }
    }

    template<typename Predicate>
    [[nodiscard]] b8 any(const Predicate& matches)const{
        for(const ResourceRange* option = this; option; option = option->next){
            if(matches(*option))
                return true;
        }
        return false;
    }

    [[nodiscard]] b8 disjoint(const ResourceRange& rhs)const noexcept{
        return begin == end || rhs.begin == rhs.end || end <= rhs.begin || rhs.end <= begin;
    }

    void slice(const Expr* offset, const Expr* count, const SymbolTable& symbols, const b8 fromEnd = false){
        for(ResourceRange* option = this; option; option = option->next)
            option->sliceOne(offset, count, symbols, fromEnd);
    }

    void selectElement(const b8 last = false)noexcept{
        for(ResourceRange* option = this; option; option = option->next){
            if(option->dynamic || option->begin == option->end)
                continue;
            if(!last)
                option->end = option->begin + 1u;
            else if(option->end != Limit<u64>::s_Max)
                option->begin = option->end - 1u;
        }
    }

    void sliceOne(const Expr* offset, const Expr* count, const SymbolTable& symbols, const b8 fromEnd)noexcept{
        i64 start = 0;
        i64 length = 0;
        if((offset && (!TryEvaluateExprConstant(offset, symbols, start) || start < 0))
            || (count && (!TryEvaluateExprConstant(count, symbols, length) || length < 0))){
            dynamic = true;
            return;
        }
        if(count && !length){
            end = begin;
            return;
        }
        if(dynamic)
            return;
        if(fromEnd){
            if(end == Limit<u64>::s_Max || static_cast<u64>(length) > end - begin)
                dynamic = true;
            else
                begin = end - static_cast<u64>(length);
            return;
        }
        if(static_cast<u64>(start) > end - begin){
            dynamic = true;
            return;
        }
        begin += static_cast<u64>(start);
        if(count){
            if(static_cast<u64>(length) > end - begin)
                dynamic = true;
            else
                end = begin + static_cast<u64>(length);
        }
    }

    void compose(const ResourceRange& relative)noexcept{
        for(ResourceRange* option = this; option; option = option->next){
            option->dynamic |= relative.dynamic;
            if(option->dynamic || relative.begin > option->end - option->begin){
                option->dynamic = true;
                continue;
            }
            if(relative.end < option->end - option->begin)
                option->end = option->begin + relative.end;
            option->begin += relative.begin;
        }
    }
};

[[nodiscard]] b8 IsHostContainer(const MStringView type)noexcept{
    return type == "Span" || type == "Array" || type == "Vector" || type == "FixedVector";
}

[[nodiscard]] b8 IsBorrowedBuffer(const MStringView type)noexcept{
    return
        type == "Span" || type == "GpuSpan" || type == "GpuBuffer" || type == "GpuConstant" || type == "GpuRawBuffer" || type == "GpuRWRawBuffer"
        || BuiltinTypeSemantics::IsGpuDualSpanTypeName(type) || BuiltinTypeSemantics::IsGpuDualBufferTypeName(type)
        || BuiltinTypeSemantics::IsGpuDualRawBufferTypeName(type)
    ;
}

[[nodiscard]] b8 IsTrackedBuffer(const MStringView type)noexcept{
    return
        IsHostContainer(type) || IsBorrowedBuffer(type) || BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(type)
        || BuiltinTypeSemantics::IsGpuOwnedDualRawBufferTypeName(type)
    ;
}

[[nodiscard]] b8 IsTrackedTexture(const MStringView name)noexcept{
    return
        BuiltinTypeSemantics::IsGpuHandleCpuTextureCompatible(BuiltinTypeSemantics::ClassifyGpuHandleType(name))
        || BuiltinTypeSemantics::IsGpuOwnedDualTextureTypeName(name)
        || BuiltinTypeSemantics::IsGpuCpuTextureTypeName(name)
        || BuiltinTypeSemantics::IsGpuDualTextureCubeTypeName(name)
    ;
}

[[nodiscard]] const Expr* InvokedLambda(const Expr& expr){
    if(expr.kind != ExprKind::Call || !expr.lhs || expr.resolvedCallee)
        return nullptr;
    const Expr* fn = expr.lhs;
    while(fn && fn->kind == ExprKind::Identifier && fn->resolvedLocalDecl)
        fn = Initializer(*fn->resolvedLocalDecl);
    return fn && fn->kind == ExprKind::Lambda ? fn : nullptr;
}

[[nodiscard]] ResourceRange ProjectMember(MetaArena& arena, const ResourceRange& view, const ResourceRange& receivers){
    const Expr* base = view.owner;
    if(!receivers.owner || (!receivers.next && receivers.owner == base->lhs))
        return view;
    ResourceRange projected;
    for(const ResourceRange* receiver = &receivers; receiver; receiver = receiver->next){
        Expr* member = AllocateAstNode<Expr>(arena);
        member->kind = base->kind == ExprKind::Index ? ExprKind::Index : ExprKind::MemberAccess;
        member->text = base->text;
        member->lhs = const_cast<Expr*>(receiver->owner);
        member->rhs = base->rhs;
        member->span = base->span;
        member->cachedTypeRef = base->cachedTypeRef;
        projected.append(arena, { member, view.begin, view.end, view.dynamic });
    }
    return projected;
}

struct CallBinding;

[[nodiscard]] ResourceRange TraceRange(const Expr* expr, const SymbolTable& symbols, b8 pointer = false, const CallBinding* active = nullptr);

struct CallBinding{
    const Expr& call;
    const MethodDecl* method;
    const CallBinding* outer;
    const Expr* lambda = nullptr;

    [[nodiscard]] static ResourceRange Resolve(MetaArena& arena, const SymbolTable& symbols, ResourceRange view, const CallBinding* binding, const CallBinding* active = nullptr, const Expr* localFallback = nullptr){
        const Expr* base = view.owner;
        if(!binding || !base)
            return view;
        if(view.next){
            ResourceRange mapped;
            for(const ResourceRange* option = &view; option; option = option->next){
                ResourceRange single = *option;
                single.next = nullptr;
                mapped.append(arena, Resolve(arena, symbols, single, binding, active, localFallback));
            }
            return mapped;
        }
        const Expr& call = binding->call;
        if(base->kind == ExprKind::Identifier && !base->resolvedLocalDecl){
            const auto& params = binding->lambda ? binding->lambda->lambdaParams : binding->method->params;
            for(usize i = 0u; i < params.size() && i < call.arguments.size(); ++i){
                if(params[i].name != base->text)
                    continue;
                ResourceRange actual = TraceRange(call.arguments[i], symbols, false, active);
                actual.compose(view);
                return Resolve(arena, symbols, actual, binding->outer, active);
            }
            if(binding->lambda){
                for(const LambdaCapture& cap : binding->lambda->lambdaCaptures){
                    if(cap.name != base->text || cap.isThisCapture || cap.isGlobalConstant)
                        continue;
                    if(cap.mode != ParamPassingMode::Mut && !IsBorrowedBuffer(ExprTypeName(*base, symbols)))
                        break;
                    Expr* source = AllocateAstNode<Expr>(arena);
                    source->kind = ExprKind::Identifier;
                    source->text = cap.name;
                    source->span = cap.span;
                    source->cachedTypeRef = cap.capturedType;
                    source->resolvedLocalDecl = cap.resolvedDecl;
                    ResourceRange actual = TraceRange(source, symbols, false, active);
                    actual.compose(view);
                    return Resolve(arena, symbols, actual, binding->outer, active);
                }
            }
        }
        if(base->kind == ExprKind::ThisMember && call.lhs && call.lhs->kind == ExprKind::MemberAccess)
            return ProjectMember(arena, view, Resolve(arena, symbols, TraceRange(call.lhs->lhs, symbols, false, active), binding->outer, active));
        if(base->kind == ExprKind::MemberAccess || base->kind == ExprKind::Index){
            const ResourceRange baseResolved = Resolve(arena, symbols, TraceRange(base->lhs, symbols, false, active), binding, active, localFallback);
            if(localFallback){
                if(!baseResolved.next && baseResolved.owner == localFallback)
                    return { localFallback };
                if(baseResolved.next){
                    ResourceRange mapped;
                    for(const ResourceRange* option = &baseResolved; option; option = option->next){
                        ResourceRange single = *option;
                        single.next = nullptr;
                        if(single.owner == localFallback)
                            mapped.append(arena, { localFallback });
                        else
                            mapped.append(arena, ProjectMember(arena, view, single));
                    }
                    return mapped;
                }
            }
            return ProjectMember(arena, view, baseResolved);
        }
        if(localFallback && base->kind != ExprKind::ThisMember && base->kind != ExprKind::ScopeAccess
            && !(base->kind == ExprKind::Identifier && !base->resolvedLocalDecl))
            return { localFallback };
        return view;
    }
};

[[nodiscard]] b8 KnownBoolean(const Expr* expr, const SymbolTable& symbols, i64& value);
[[nodiscard]] b8 SkipsLoopBody(const Stmt& stmt, const SymbolTable& symbols);

[[nodiscard]] ResourceRange ReturnedRanges(const Expr& call, const SymbolTable& symbols, const b8 pointer, const CallBinding* active){
    const MethodDecl* callee = call.resolvedCallee;
    for(const CallBinding* caller = active; caller; caller = caller->outer){
        if(caller->method == callee)
            return { &call };
    }
    const CallBinding nested{ call, callee, active };
    const CallBinding frame{ call, callee, nullptr };
    MetaArena& arena = symbols.arena();
    ResourceRange result;
    const auto collect = [&](const auto& self, const Span<Stmt* const> body) -> b8{
        for(const Stmt* stmt : body){
            if(!stmt)
                continue;
            if(stmt->kind == StmtKind::Return){
                const ResourceRange returned = TraceRange(stmt->expr, symbols, pointer, &nested);
                result.append(arena, CallBinding::Resolve(arena, symbols, returned, &frame, &nested, &call));
                return false;
            }
            if(stmt->kind == StmtKind::If){
                const Expr* condition = stmt->condition;
                const b8 negated = condition && condition->kind == ExprKind::Unary && condition->op == TokenType::Bang;
                if(negated)
                    condition = condition->lhs ? condition->lhs : condition->rhs;
                const ResourceRange bound = CallBinding::Resolve(arena, symbols, { condition }, &nested, &nested);
                i64 value = 0;
                const b8 known = !bound.next && KnownBoolean(bound.owner, symbols, value);
                const b8 taken = (value != 0) != negated;
                const b8 thenContinues = (!known || taken) && self(self, stmt->statements);
                const b8 elseContinues = (!known || !taken) && self(self, stmt->elseStatements);
                if(!thenContinues && !elseContinues)
                    return false;
            }
            else if(stmt->kind == StmtKind::Block){
                if(!self(self, stmt->statements))
                    return false;
            }
            else if(stmt->kind == StmtKind::Switch){
                b8 fallsThrough = false;
                b8 hasDefault = false;
                for(const SwitchCase& branch : stmt->switchCases){
                    hasDefault |= branch.isDefault;
                    fallsThrough |= self(self, branch.statements);
                }
                if(hasDefault && !fallsThrough)
                    return false;
            }
            else if(IsSequentialLoopStmtKind(stmt->kind) && !SkipsLoopBody(*stmt, symbols))
                self(self, stmt->statements);
        }
        return true;
    };
    collect(collect, callee->body);
    return result.owner ? result : ResourceRange{ &call };
}

[[nodiscard]] ResourceRange TraceRange(const Expr* expr, const SymbolTable& symbols, const b8 pointer, const CallBinding* active){
    const auto trace = [&](const Expr* source, const b8 asPointer = false){
        return TraceRange(source, symbols, asPointer, active);
    };
    if(!expr)
        return {};
    if(expr->kind == ExprKind::Cast && expr->lhs)
        return trace(expr->lhs, pointer);
    if(expr->kind == ExprKind::Identifier && expr->resolvedLocalDecl){
        const Stmt& decl = *expr->resolvedLocalDecl;
        const Expr* init = Initializer(decl);
        const MStringView type = ExprTypeName(*expr, symbols);
        if(!init && type != "Array")
            return { expr };
        if(type == "Span"){
            ResourceRange view = trace(init, decl.isCtorInit && decl.arguments.size() > 1u);
            if(decl.isCtorInit && decl.arguments.size() > 1u)
                view.slice(nullptr, decl.arguments[1], symbols);
            return view;
        }
        if(init && ((pointer && !IsHostContainer(type)) || symbols.resolveRefMode(decl.varType) != ParamPassingMode::None
            || (IsBorrowedBuffer(type) && (!decl.isCtorInit || decl.arguments.size() == 1u) && ExprTypeName(*init, symbols) == type)))
            return trace(init, pointer);
        if(init && IsBorrowedBuffer(type) && init->kind == ExprKind::Call && init->lhs && init->lhs->kind == ExprKind::MemberAccess)
            return trace(init);
        if(type == "Array" && decl.varType && decl.varType->templateArgs.size() > 1u){
            ResourceRange array{ expr };
            array.slice(nullptr, decl.varType->templateArgs[1].constantExpr, symbols);
            return array;
        }
    }
    if((expr->kind == ExprKind::MemberAccess || expr->kind == ExprKind::Index) && expr->lhs){
        const ResourceRange receivers = trace(expr->lhs);
        if(receivers.next)
            return ProjectMember(symbols.arena(), { expr }, receivers);
    }
    if(pointer && expr->kind == ExprKind::Binary && (expr->op == TokenType::Plus || expr->op == TokenType::Minus)){
        const b8 reverse = expr->op == TokenType::Plus && expr->rhs && expr->rhs->kind == ExprKind::Call && expr->rhs->lhs && expr->rhs->lhs->text == "data";
        ResourceRange view = trace(reverse ? expr->rhs : expr->lhs, true);
        if(expr->op == TokenType::Minus){
            for(ResourceRange* option = &view; option; option = option->next)
                option->dynamic = true;
        }
        else
            view.slice(reverse ? expr->lhs : expr->rhs, nullptr, symbols);
        return view;
    }
    if(expr->kind == ExprKind::Call && expr->lhs){
        const MethodDecl* callee = expr->resolvedCallee;
        if(callee && callee->hasBody && !callee->body.empty() && callee->returnType
            && (symbols.resolveRefMode(callee->returnType) != ParamPassingMode::None || IsBorrowedBuffer(ExprTypeName(*expr, symbols)))){
            const ResourceRange returned = ReturnedRanges(*expr, symbols, pointer, active);
            const MStringView resultType = ExprTypeName(*expr, symbols);
            if(returned.next && (BuiltinTypeSemantics::IsGpuGraphPassTypeName(resultType)
                || resultType == "GpuKernelCommandContext" || resultType == "GpuGraphicsCommandContext" || resultType == "GpuRayTracingCommandContext"))
                return { expr };
            return returned;
        }
        const MStringView name = expr->lhs->text;
        if(expr->lhs->kind == ExprKind::Identifier && symbols.resolveBaseTypeName(name) == "Span" && !expr->arguments.empty()){
            ResourceRange view = trace(expr->arguments[0], expr->arguments.size() > 1u);
            if(expr->arguments.size() > 1u)
                view.slice(nullptr, expr->arguments[1], symbols);
            return view;
        }
        if(expr->lhs->kind == ExprKind::MemberAccess){
            const Expr* receiver = expr->lhs->lhs;
            if(name == "data" || name == "borrowSpan" || name == "borrowBuffer" || name == "borrowRaw"
                || ((name == "gpuSrv" || name == "gpuUav") && receiver && BuiltinTypeSemantics::IsGpuOwnedDualTextureTypeName(ExprTypeName(*receiver, symbols))))
                return trace(receiver);
            if((name == "subspan" || name == "first" || name == "last") && !expr->arguments.empty()){
                ResourceRange view = trace(receiver);
                if(name == "subspan")
                    view.slice(expr->arguments[0], expr->arguments.size() > 1u ? expr->arguments[1] : nullptr, symbols);
                else
                    view.slice(nullptr, expr->arguments[0], symbols, name == "last");
                return view;
            }
        }
    }
    return { expr };
}

[[nodiscard]] const Expr* UnwrapLocalBorrow(const Expr* expr, const SymbolTable& symbols){
    const ResourceRange range = TraceRange(expr, symbols);
    return range.next ? expr : range.owner;
}

[[nodiscard]] const Stmt* LocalStorage(const Expr* expr, const SymbolTable& symbols){
    while((expr = UnwrapLocalBorrow(expr, symbols)) != nullptr){
        if(expr->kind == ExprKind::Identifier)
            return expr->resolvedLocalDecl;
        if(expr->kind != ExprKind::MemberAccess && expr->kind != ExprKind::Index)
            break;
        expr = expr->lhs;
    }
    return nullptr;
}

[[nodiscard]] const Expr* SubmissionReceiver(const Expr* expr, const SymbolTable& symbols){
    if(expr && expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::MemberAccess && expr->lhs->text == "pass")
        expr = expr->lhs->lhs;
    expr = UnwrapLocalBorrow(expr, symbols);
    if(expr && expr->resolvedLocalDecl && ExprTypeName(*expr, symbols) == "GpuGraphComputeBatch"){
        const Expr* init = Initializer(*expr->resolvedLocalDecl);
        if(init && init->kind == ExprKind::Call && init->lhs && init->lhs->text == "GpuGraphComputeBatch" && !init->arguments.empty())
            init = init->arguments[0];
        if(init)
            return UnwrapLocalBorrow(init, symbols);
    }
    return expr;
}

[[nodiscard]] b8 SameReceiver(const Expr* lhs, const Expr* rhs, const SymbolTable& symbols){
    lhs = UnwrapLocalBorrow(lhs, symbols);
    rhs = UnwrapLocalBorrow(rhs, symbols);
    if(!lhs || !rhs)
        return false;
    if(lhs == rhs)
        return true;
    if(lhs->kind == ExprKind::Index && rhs->kind == ExprKind::Index){
        i64 left = 0;
        i64 right = 0;
        return
            TryEvaluateExprConstant(lhs->rhs, symbols, left) && TryEvaluateExprConstant(rhs->rhs, symbols, right)
            && left == right && SameReceiver(lhs->lhs, rhs->lhs, symbols)
        ;
    }
    if(lhs->text != rhs->text)
        return false;
    if(lhs->kind == ExprKind::MemberAccess && rhs->kind == ExprKind::MemberAccess)
        return SameReceiver(lhs->lhs, rhs->lhs, symbols);
    if(lhs->kind == ExprKind::ScopeAccess && rhs->kind == ExprKind::ScopeAccess){
        if(lhs->scopeChain.size() != rhs->scopeChain.size())
            return false;
        for(usize i = 0u; i < lhs->scopeChain.size(); ++i){
            if(lhs->scopeChain[i] != rhs->scopeChain[i])
                return false;
        }
        return true;
    }
    return
        (lhs->kind == ExprKind::Identifier || lhs->kind == ExprKind::ThisMember)
        && (rhs->kind == ExprKind::Identifier || rhs->kind == ExprKind::ThisMember)
        && lhs->resolvedLocalDecl == rhs->resolvedLocalDecl
    ;
}

[[nodiscard]] b8 ContainsOwner(const Expr* base, const Expr* child, const SymbolTable& symbols){
    for(const Expr* e = child; e; e = UnwrapLocalBorrow(e->lhs, symbols)){
        if(SameReceiver(base, e, symbols))
            return true;
        if(e->kind != ExprKind::MemberAccess && e->kind != ExprKind::Index)
            return false;
    }
    return false;
}

using LaunchCounts = Array<const Expr*, 3u>;

[[nodiscard]] LaunchCounts WriteBackCounts(const Stmt& stmt){
    LaunchCounts counts{};
    if(!stmt.gpuForIsRange && !stmt.gpuForIsIndirect){
        for(usize i = 0u; i < stmt.effectiveGpuForDim(); ++i){
            if(!stmt.gpuForNeedsStartParam[i] && !stmt.gpuForInclusiveBound[i])
                counts[i] = stmt.gpuForCounts[i];
        }
    }
    return counts;
}

[[nodiscard]] LaunchCounts WriteBackCounts(const Expr& expr){
    LaunchCounts counts{};
    const auto& desc = Expr::GetGpuKernelCallKindDesc(expr.gpuKernelCallKind);
    if(desc.isIndirect())
        return counts;
    const usize first = expr.gpuTargetArgIndex() + 1u + (expr.hasGpuSpecConstArg ? 1u : 0u)
        + (expr.gpuVariantAxisArgCount ? expr.gpuVariantAxisArgCount : (desc.isVariant ? 1u : 0u));
    usize count = desc.isDraw() ? 2u : desc.pipelineTypedCastArgCount;
    if(expr.resolvedGpuKernel)
        count = expr.resolvedGpuKernel->gpuKernelDim;
    else if(!count && expr.resolvedGpuPipeline){
        const MethodDecl* stage = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*expr.resolvedGpuPipeline, "compute");
        if(stage)
            count = GpuPartitionAnalyzer::ComputeThreadgroupDim(*stage);
    }
    for(usize i = 0u; i < count && i < counts.size() && first + i < expr.arguments.size(); ++i)
        counts[i] = expr.arguments[first + i];
    return counts;
}

template<typename Fn>
void VisitWriteBacks(const Stmt& stmt, const Fn& visit){
    u32 slot = 0u;
    for(usize i = 0u; i < stmt.arguments.size() && i < stmt.gpuForArgAdaptKind.size(); ++i){
        if(stmt.arguments[i] && GpuForArgAdaptKind::IsWriteBack(stmt.gpuForArgAdaptKind[i]))
            visit(*stmt.arguments[i], slot++);
    }
}

[[nodiscard]] b8 SameWriteBackRange(const Expr& source, const Expr& target, const SymbolTable& symbols){
    if(source.resolvedLocalDecl && source.resolvedLocalDecl == target.resolvedLocalDecl)
        return true;
    const ResourceRange lhs = TraceRange(&source, symbols);
    const ResourceRange rhs = TraceRange(&target, symbols);
    return
        !lhs.next && !rhs.next && !lhs.dynamic && !rhs.dynamic && lhs.begin == rhs.begin && lhs.end == rhs.end
        && SameReceiver(lhs.owner, rhs.owner, symbols)
    ;
}

void LinkGpuWriteBacks(const Span<Stmt* const> statements, const SymbolTable& symbols){
    for(usize i = statements.size(); i > 0u; --i){
        Stmt* child = statements[i - 1u];
        if(!child || child->kind != StmtKind::GpuFor || child->name.empty() || !child->gpuForUsesGraphPass || child->parallelNeedsGpuFlush)
            continue;
        child->gpuForWriteBackInputs = nullptr;
        for(const MStringView dep : child->parallelDependencies){
            for(Stmt* parent : statements.first(i - 1u)){
                if(!parent || parent->kind != StmtKind::GpuFor || parent->name != dep)
                    continue;
                if(!SameReceiver(parent->gpuCommandExpr, child->gpuCommandExpr, symbols))
                    break;
                VisitWriteBacks(*parent, [&](const Expr& source, const u32 sourceSlot){
                    VisitWriteBacks(*child, [&](const Expr& target, const u32 targetSlot){
                        if(!SameWriteBackRange(source, target, symbols))
                            return;
                        void* memory = symbols.arena().allocate(alignof(GpuForWriteBackLink), sizeof(GpuForWriteBackLink));
                        child->gpuForWriteBackInputs = ::new(memory) GpuForWriteBackLink{ dep, sourceSlot, targetSlot, child->gpuForWriteBackInputs };
                        if((child->gpuForHasCpuConsumer || child->gpuForExportsWriteBack) && !child->gpuForKnownNonempty && !child->gpuForIsIndirect)
                            parent->gpuForExportsWriteBack = true;
                    });
                });
                break;
            }
        }
    }
}

void CollectWriteBackWaits(const WriteBackBlock& site, const u32 slot, const SymbolTable& symbols, MVector<const Stmt*>& waits){
    const Stmt& launch = *site.statements[site.index];
    if(launch.name.empty())
        return;
    struct Producer{
        const Stmt* stmt;
        u32 slot;
    };
    MVector<Producer> producers(symbols.arena());
    producers.push_back({ &launch, slot });
    const auto find = [&](const MStringView name) -> const Producer*{
        for(const Producer& producer : producers){
            if(producer.stmt->name == name)
                return &producer;
        }
        return nullptr;
    };
    for(const Stmt* stmt : site.statements.subspan(site.index + 1u)){
        if(!stmt)
            continue;
        if(stmt->kind == StmtKind::ParallelBlock || stmt->kind == StmtKind::GpuFor){
            for(const MStringView dependency : stmt->parallelDependencies){
                const Producer* parent = find(dependency);
                if(!parent)
                    continue;
                if(stmt->kind == StmtKind::ParallelBlock){
                    if(!stmt->name.empty())
                        producers.push_back({ stmt, 0u });
                    waits.push_back(stmt);
                }
                else if(parent->stmt->kind == StmtKind::ParallelBlock || !stmt->gpuForUsesGraphPass || stmt->parallelNeedsGpuFlush)
                    waits.push_back(stmt);
                else{
                    const GpuForWriteBackLink* link = stmt->gpuForWriteBackInputs;
                    while(link && (link->producer != dependency || link->sourceSlot != parent->slot))
                        link = link->next;
                    if(!link)
                        continue;
                    producers.push_back({ stmt, link->targetSlot });
                }
                break;
            }
        }
        else if(stmt->kind == StmtKind::ExprStmt && IsParallelWaitCallExpr(stmt->expr)){
            for(const Expr* arg : stmt->expr->arguments){
                if(arg && find(arg->text)){
                    waits.push_back(stmt);
                    break;
                }
            }
        }
    }
}

[[nodiscard]] b8 KnownBoolean(const Expr* expr, const SymbolTable& symbols, i64& value){
    const Expr* operand = expr;
    while(operand && operand->kind == ExprKind::Unary && operand->op == TokenType::Bang)
        operand = operand->lhs ? operand->lhs : operand->rhs;
    return operand && operand->kind == ExprKind::BoolLiteral && TryEvaluateExprConstant(expr, symbols, value);
}

[[nodiscard]] b8 SkipsRightOperand(const Expr& expr, const SymbolTable& symbols){
    if(expr.kind != ExprKind::Binary || (expr.op != TokenType::AmpersandAmpersand && expr.op != TokenType::PipePipe))
        return false;
    i64 value = 0;
    return KnownBoolean(expr.lhs, symbols, value) && (expr.op == TokenType::PipePipe ? value != 0 : value == 0);
}

[[nodiscard]] b8 SkipsLoopBody(const Stmt& stmt, const SymbolTable& symbols){
    if(stmt.kind != StmtKind::While && stmt.kind != StmtKind::ForIndex && stmt.kind != StmtKind::ParallelForIndex)
        return false;
    const Expr* condition = stmt.condition;
    i64 first = 0;
    if(KnownBoolean(condition, symbols, first))
        return !first;
    if(!condition || condition->kind != ExprKind::Binary || !condition->lhs || !condition->rhs
        || !stmt.initStmt || !stmt.initStmt->varType || condition->lhs->resolvedLocalDecl != stmt.initStmt)
        return false;
    const Expr* start = Initializer(*stmt.initStmt);
    const Expr* bound = condition->rhs;
    i64 last = 0;
    if(!start || start->kind != ExprKind::IntegerLiteral || bound->kind != ExprKind::IntegerLiteral
        || !TryEvaluateExprConstant(start, symbols, first) || !TryEvaluateExprConstant(bound, symbols, last)
        || first < 0 || last < 0)
        return false;
    const auto* type = BuiltinTypeSemantics::FindBuiltinScalarType(symbols.resolveBaseTypeName(stmt.initStmt->varType->name));
    if(!type || !type->isInteger || static_cast<u64>(first) > static_cast<u64>(type->maxIntValue))
        return false;
    switch(condition->op){
    case TokenType::Less: return first >= last;
    case TokenType::LessEqual: return first > last;
    case TokenType::Greater: return first <= last;
    case TokenType::GreaterEqual: return first < last;
    case TokenType::EqualEqual: return first != last;
    case TokenType::BangEqual: return first == last;
    default: return false;
    }
}

[[nodiscard]] const Expr* OptionalPresenceReceiver(const Expr& expr)noexcept{
    return
        expr.kind == ExprKind::Call && expr.lhs && expr.lhs->kind == ExprKind::MemberAccess
        && expr.lhs->text == "has_value" && expr.arguments.empty()
            ? expr.lhs->lhs
            : nullptr
    ;
}

template<typename Fn>
void VisitGpuForHostExpressions(const Stmt& stmt, const Fn& visit){
    for(const Expr* expr : { stmt.gpuCommandExpr, stmt.gpuForRangeExpr, stmt.gpuForIndirectBuf, stmt.gpuForIndirectOffset, stmt.gpuCpuThresholdExpr, stmt.gpuShaderVariantExpr })
        visit(expr);
    for(usize axis = 0u; axis < stmt.effectiveGpuForDim(); ++axis){
        visit(stmt.gpuForStarts[axis]);
        visit(stmt.gpuForSteps[axis]);
        visit(stmt.gpuForCounts[axis]);
    }
}

struct PendingWriteResults{
    enum Value : u8{
        Unknown,
        Accepted,
        Rejected,
    };
    struct Result{
        const Stmt* decl;
        const Result* previous;
        Value value;
    };
    const Result* latest = nullptr;
    usize mutableCount = 0u;

    [[nodiscard]] Value lookup(const Stmt* decl)const{
        for(const Result* result = latest; result; result = result->previous){
            if(result->decl == decl)
                return result->value;
        }
        return Unknown;
    }

    [[nodiscard]] Value evaluate(const Expr* expr, const SymbolTable& symbols)const{
        if(!expr || !latest)
            return Unknown;
        if(expr->kind == ExprKind::Unary && expr->op == TokenType::Bang){
            const Value operand = evaluate(expr->lhs ? expr->lhs : expr->rhs, symbols);
            return operand == Accepted ? Rejected : operand == Rejected ? Accepted : Unknown;
        }
        if(const Expr* receiver = OptionalPresenceReceiver(*expr))
            return evaluate(receiver, symbols);
        if(expr->kind != ExprKind::Identifier || !expr->resolvedLocalDecl)
            return Unknown;
        const Stmt* decl = expr->resolvedLocalDecl;
        if(symbols.resolveRefMode(decl->varType) != ParamPassingMode::None)
            return evaluate(Initializer(*decl), symbols);
        return lookup(decl);
    }

    void record(const Stmt* decl, const Value value, const SymbolTable& symbols){
        const Value old = lookup(decl);
        if(old == value)
            return;
        if(!decl->isConst){
            if(value == Unknown)
                --mutableCount;
            else if(old == Unknown)
                ++mutableCount;
        }
        void* memory = symbols.arena().allocate(alignof(Result), sizeof(Result));
        latest = ::new(memory) Result{ decl, latest, value };
    }

    void intersect(const PendingWriteResults& other, const SymbolTable& symbols){
        for(const Result* result = latest; result; result = result->previous){
            if(result->value != Unknown && other.lookup(result->decl) != result->value)
                record(result->decl, Unknown, symbols);
        }
    }

    void invalidate(const Stmt* decl, const SymbolTable& symbols){
        if(!decl)
            return;
        if(symbols.resolveRefMode(decl->varType) == ParamPassingMode::Mut)
            observe(Initializer(*decl), symbols, true);
        else
            record(decl, Unknown, symbols);
    }

    void observe(const Expr* expr, const SymbolTable& symbols, const b8 mutableAccess = false){
        if(!expr || !mutableCount)
            return;
        const b8 write = mutableAccess || expr->isMutArg;
        if(write && expr->kind == ExprKind::Identifier)
            invalidate(expr->resolvedLocalDecl, symbols);
        for(const LambdaCapture& capture : expr->lambdaCaptures){
            if(capture.mode == ParamPassingMode::Mut)
                invalidate(capture.resolvedDecl, symbols);
        }
        const b8 assignment = expr->kind == ExprKind::Binary && OperatorSemantics::IsCompoundOrSimpleAssignment(expr->op);
        const b8 increment = expr->kind == ExprKind::Unary && (expr->op == TokenType::PlusPlus || expr->op == TokenType::MinusMinus);
        const b8 method = expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::MemberAccess && !OptionalPresenceReceiver(*expr);
        observe(expr->lhs, symbols, write || assignment || increment || method);
        if(!SkipsRightOperand(*expr, symbols))
            observe(expr->rhs, symbols);
        for(const Expr* arg : expr->arguments)
            observe(arg, symbols);
    }

    void observe(const Stmt& stmt, const SymbolTable& symbols){
        if(!mutableCount)
            return;
        if(stmt.initStmt)
            observe(*stmt.initStmt, symbols);
        observe(stmt.expr, symbols);
        observe(stmt.condition, symbols);
        for(const Expr* arg : stmt.arguments)
            observe(arg, symbols);
        if(SkipsLoopBody(stmt, symbols))
            return;
        observe(stmt.stepExpr, symbols);
        if(stmt.kind == StmtKind::GpuFor)
            VisitGpuForHostExpressions(stmt, [&](const Expr* host){ observe(host, symbols); });
        const auto visit = [&](const Span<Stmt* const> body){
            for(const Stmt* nested : body){
                if(nested)
                    observe(*nested, symbols);
            }
        };
        i64 condition = 0;
        const b8 known = stmt.kind == StmtKind::If && KnownBoolean(stmt.condition, symbols, condition);
        if(!known || condition)
            visit(stmt.statements);
        if(!known || !condition)
            visit(stmt.elseStatements);
        for(const SwitchCase& sc : stmt.switchCases)
            visit(sc.statements);
    }
};

struct WriteBackUse{
    enum : u32{
        Completed = 0u,
        Pending = 1u,
        Returned = 2u,
        Broken = 4u,
        Continued = 8u,
        Invalidated = 16u,
        Premature = 32u,
        Conflicting = 64u,
        Violations = Invalidated | Premature | Conflicting,
    };

    enum : u32{
        OnTrue = 128u,
        OnFalse = 256u,
        Either = OnTrue | OnFalse,
        NoLaunch = 512u,
    };

    const SymbolTable& symbols;
    const Stmt& launch;
    const Expr* call;
    const Expr* cmd;
    ResourceRange dst;
    Span<const Stmt* const> waits;
    const Expr* batch;
    MetaArena& arena;
    const CallBinding* binding = nullptr;
    b8 beforeFinish = false;

    [[nodiscard]] ResourceRange range(const Expr* expr, const b8 pointer = false)const{
        return CallBinding::Resolve(arena, symbols, TraceRange(expr, symbols, pointer), binding);
    }

    [[nodiscard]] b8 finishesBatch(const Expr* expr)const{
        return
            batch && expr && expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::MemberAccess
            && expr->lhs->text == "finish" && SameReceiver(range(expr->lhs->lhs).owner, batch, symbols)
        ;
    }

    [[nodiscard]] b8 invalidates(const Expr* receiver)const{
        if(!receiver)
            return false;
        return range(receiver).any([&](const ResourceRange& view){
            if(!view.owner)
                return false;
            const MStringView type = ExprTypeName(*view.owner, symbols);
            return (type == "Vector" || type == "FixedVector") && ContainsOwner(view.owner, dst.owner, symbols);
        });
    }

    [[nodiscard]] b8 touches(const ResourceRange& accessed)const{
        return accessed.any([&](const ResourceRange& view){
            return SameReceiver(view.owner, dst.owner, symbols) && !dst.disjoint(view);
        });
    }

    [[nodiscard]] u32 inspectCall(const Expr& expr)const{
        const MethodDecl* callee = expr.resolvedCallee;
        const Expr* lambda = InvokedLambda(expr);
        if(!callee && !lambda && binding && binding->method && binding->method->isImported && expr.lhs){
            const Expr& fn = *expr.lhs;
            if(fn.kind == ExprKind::Identifier){
                b8 ambiguous = false;
                callee = symbols.findUniqueFreeFunction(fn.text, ambiguous);
            }
            else if(fn.kind == ExprKind::ThisMember || fn.kind == ExprKind::MemberAccess){
                const Expr* receiver = range(fn.lhs).owner;
                const ClassDecl* owner = receiver ? symbols.findClass(ExprTypeName(*receiver, symbols)) : binding->method->declaringClass;
                if(owner && !symbols.hasMultipleClassMethods(*owner, fn.text))
                    callee = symbols.findClassMethod(*owner, fn.text);
            }
        }
        if(!lambda && (!callee || callee->isExtern || !callee->hasBody))
            return Pending;
        for(const CallBinding* frame = binding; frame; frame = frame->outer){
            if(frame->method == callee && frame->lambda == lambda)
                return Pending;
        }
        const auto relevant = [&](const Expr* value){
            return range(value).any([&](const ResourceRange& view){
                return ContainsOwner(view.owner, dst.owner, symbols) || ContainsOwner(view.owner, cmd, symbols) || (batch && ContainsOwner(view.owner, batch, symbols));
            });
        };
        b8 involved = lambda || (expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && relevant(expr.lhs->lhs));
        for(const Expr* arg : expr.arguments){
            if(!involved && relevant(arg))
                involved = true;
        }
        if(!involved)
            return Pending;
        const CallBinding frame{ expr, callee, binding, lambda };
        WriteBackUse nested = *this;
        nested.binding = &frame;
        const u32 flow = nested.after(lambda ? lambda->lambdaBody : callee->body);
        return (flow & Violations) ? (flow & Violations) : (flow ? Pending : Completed);
    }

    [[nodiscard]] u32 outcomes(const Expr* expr, const b8 seekLaunch = false, PendingWriteResults results = {})const{
        if(!expr)
            return seekLaunch ? NoLaunch : Either;
        if(expr == call && seekLaunch)
            return call->isDirectGpuLaunch() || call->isGpuGraphLaunch ? OnTrue : Either;
        if(expr->kind == ExprKind::Unary && expr->op == TokenType::Bang){
            const u32 flow = outcomes(expr->lhs ? expr->lhs : expr->rhs, seekLaunch, results);
            return flow == OnTrue ? OnFalse : flow == OnFalse ? OnTrue : flow;
        }
        if(expr->kind == ExprKind::Binary && (expr->op == TokenType::AmpersandAmpersand || expr->op == TokenType::PipePipe)){
            const u32 left = outcomes(expr->lhs, seekLaunch, results);
            if(left == NoLaunch)
                return outcomes(expr->rhs, true);
            const u32 required = expr->op == TokenType::AmpersandAmpersand ? OnTrue : OnFalse;
            if(!(left & required))
                return left;
            results.observe(expr->lhs, symbols);
            return (left & ~required) | outcomes(expr->rhs, false, results);
        }
        if(const Expr* receiver = OptionalPresenceReceiver(*expr))
            return outcomes(receiver, seekLaunch, results);
        if(seekLaunch){
            u32 flow = outcomes(expr->lhs, true);
            if(flow == NoLaunch)
                flow = outcomes(expr->rhs, true);
            for(const Expr* arg : expr->arguments){
                if(flow == NoLaunch)
                    flow = outcomes(arg, true);
            }
            return flow & Either ? Either : flow;
        }
        i64 value = 0;
        if(KnownBoolean(expr, symbols, value))
            return value ? OnTrue : OnFalse;
        const u32 effect = expression(expr);
        if(effect != Pending)
            return effect;
        if(finishesBatch(expr))
            return OnTrue;
        const auto status = results.evaluate(expr, symbols);
        return status == PendingWriteResults::Accepted ? OnTrue : status == PendingWriteResults::Rejected ? OnFalse : Either;
    }

    [[nodiscard]] u32 expression(const Expr* expr, const PendingWriteResults results = {})const{
        if(!expr)
            return Pending;
        if(expr->kind == ExprKind::Binary && (expr->op == TokenType::AmpersandAmpersand || expr->op == TokenType::PipePipe)){
            const u32 flow = outcomes(expr, false, results);
            return flow & Violations ? flow & Violations : flow ? Pending : Completed;
        }
        if(expr->kind == ExprKind::Lambda){
            for(const LambdaCapture& capture : expr->lambdaCaptures){
                if(capture.mode == ParamPassingMode::Mut || capture.isGlobalConstant || capture.isThisCapture)
                    continue;
                Expr source(arena);
                source.kind = ExprKind::Identifier;
                source.text = capture.name;
                source.cachedTypeRef = capture.capturedType;
                source.resolvedLocalDecl = capture.resolvedDecl;
                if(ExprTypeName(source, symbols) != "Span" && range(&source).any([&](const ResourceRange& view){
                    return ContainsOwner(view.owner, dst.owner, symbols);
                }))
                    return Conflicting;
            }
        }
        if(expr->isGpuCpuRun()){
            for(const Expr* arg : expr->arguments){
                if(arg && touches(range(arg)))
                    return Conflicting;
            }
        }
        if(expr->isGpuGraphLaunch || expr->isDirectGpuLaunch()){
            for(const Expr* arg : expr->arguments){
                if(arg && !IsTrackedBuffer(ExprTypeName(*arg, symbols)) && (expression(arg) & Violations))
                    return Conflicting;
            }
            return Pending;
        }
        if(expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::MemberAccess){
            const MStringView name = expr->lhs->text;
            const Expr* receiver = expr->lhs->lhs;
            if(beforeFinish && finishesBatch(expr))
                return Completed;
            if((name == "executeAndSync" || name == "applyPendingWriteBacks" || name == "flushAndApplyWriteBacks")
                && SameReceiver(SubmissionReceiver(range(receiver).owner, symbols), cmd, symbols))
                return beforeFinish ? Premature : Completed;
            if((name == "resize" || name == "reserve" || name == "clear" || name == "assign" || name == "shrink_to_fit"
                || name == "push_back" || name == "emplace_back" || name == "pop_back" || name == "erase" || name == "insert"
                || name == "emplace" || name == "swap") && invalidates(receiver))
                return Invalidated;
            if(name == "swap" && !expr->arguments.empty() && invalidates(expr->arguments[0]))
                return Invalidated;
            if(name == "data" || name == "front" || name == "back" || name == "at" || name == "begin" || name == "end"){
                ResourceRange access = range(receiver);
                if(name == "at" && !expr->arguments.empty())
                    access.slice(expr->arguments[0], nullptr, symbols);
                if(name == "front" || name == "at" || name == "back")
                    access.selectElement(name == "back");
                if(touches(access))
                    return Conflicting;
            }
        }
        if(expr->kind == ExprKind::Index){
            ResourceRange access = range(expr->lhs, true);
            access.slice(expr->rhs, nullptr, symbols);
            access.selectElement();
            if(touches(access))
                return Conflicting;
        }
        if(expr->kind == ExprKind::Binary && expr->op == TokenType::Equal){
            if(invalidates(expr->lhs))
                return Invalidated;
            if(expr->lhs && ExprTypeName(*expr->lhs, symbols) != "Span" && touches(range(expr->rhs)))
                return Conflicting;
        }
        if((expr->kind == ExprKind::Identifier || expr->kind == ExprKind::MemberAccess || expr->kind == ExprKind::ThisMember)
            && !IsHostContainer(ExprTypeName(*dst.owner, symbols)) && touches(range(expr)))
            return Conflicting;
        const u32 lhs = expression(expr->lhs);
        if(lhs != Pending)
            return lhs;
        const u32 rhs = expression(expr->rhs);
        if(rhs != Pending)
            return rhs;
        for(const Expr* arg : expr->arguments){
            const u32 result = expression(arg);
            if(result != Pending)
                return result;
        }
        return expr->kind == ExprKind::Call ? inspectCall(*expr) : Pending;
    }

    [[nodiscard]] u32 branches(const Stmt& stmt, const u32 paths, PendingWriteResults& results)const{
        results.observe(stmt.condition, symbols);
        PendingWriteResults taken = results;
        const u32 yes = paths & OnTrue ? after(stmt.statements, taken, &taken) : Completed;
        const u32 no = paths & OnFalse ? after(stmt.elseStatements, results, &results) : Completed;
        if(yes & Pending){
            if(!(no & Pending))
                results = taken;
            else
                results.intersect(taken, symbols);
        }
        return (paths & Violations) | yes | no;
    }

    [[nodiscard]] u32 after(const Span<Stmt* const> body, PendingWriteResults results = {}, PendingWriteResults* surviving = nullptr)const{
        u32 flow = Pending;
        for(const Stmt* stmt : body){
            if(!stmt || !(flow & Pending))
                continue;
            flow = (flow & ~Pending) | statement(*stmt, results);
            if(flow & Pending){
                if(stmt->kind != StmtKind::If && stmt->kind != StmtKind::Block)
                    results.observe(*stmt, symbols);
                if(stmt->kind == StmtKind::VarDecl && stmt->expr && symbols.resolveRefMode(stmt->varType) == ParamPassingMode::None){
                    const auto status = finishesBatch(stmt->expr) ? PendingWriteResults::Accepted : results.evaluate(stmt->expr, symbols);
                    if(status != PendingWriteResults::Unknown)
                        results.record(stmt, status, symbols);
                }
            }
        }
        if(surviving)
            *surviving = results;
        return flow;
    }

    [[nodiscard]] u32 statement(const Stmt& stmt, PendingWriteResults& results)const{
        for(const Stmt* wait : waits){
            if(wait == &stmt)
                return stmt.kind == StmtKind::ParallelBlock ? Pending : Completed;
        }
        if(stmt.kind == StmtKind::GpuFor){
            u32 hostViolation = Completed;
            VisitGpuForHostExpressions(stmt, [&](const Expr* host){
                if(!hostViolation)
                    hostViolation = expression(host) & Violations;
            });
            if(hostViolation)
                return hostViolation;
            for(usize i = 0u; i < stmt.arguments.size() && i < stmt.gpuForArgAdaptKind.size(); ++i){
                if(stmt.gpuForArgAdaptKind[i] == GpuForArgAdaptKind::None){
                    if(const u32 violation = expression(stmt.arguments[i]) & Violations)
                        return violation;
                }
            }
            return Pending;
        }
        if((stmt.kind == StmtKind::ForRange || stmt.kind == StmtKind::ParallelForRange) && touches(range(stmt.expr)))
            return Conflicting;
        if(stmt.kind == StmtKind::VarDecl && symbols.resolveRefMode(stmt.varType) == ParamPassingMode::None){
            const Expr* src = Initializer(stmt);
            const TypeRef* type = symbols.unwrapTypeAlias(stmt.inferredAutoType ? stmt.inferredAutoType : stmt.varType);
            const MStringView name = type ? symbols.resolveBaseTypeName(type->name) : MStringView{};
            if(src && name != "Span" && IsHostContainer(name) && touches(range(src)))
                return Conflicting;
        }
        u32 effect = stmt.initStmt ? expression(stmt.initStmt->expr) : Pending;
        if(stmt.initStmt)
            results.observe(*stmt.initStmt, symbols);
        if(effect == Pending)
            effect = expression(stmt.expr, results);
        if(effect == Pending && stmt.kind != StmtKind::DoWhile && stmt.kind != StmtKind::If)
            effect = expression(stmt.condition);
        for(const Expr* arg : stmt.arguments){
            if(effect == Pending)
                effect = expression(arg);
        }
        if(effect != Pending)
            return effect;
        if(SkipsLoopBody(stmt, symbols))
            return Pending;
        switch(stmt.kind){
        case StmtKind::Return: return Returned;
        case StmtKind::Break: return Broken;
        case StmtKind::Continue: return Continued;
        case StmtKind::Block: return after(stmt.statements, results, &results);
        case StmtKind::ParallelBlock:
        case StmtKind::ParallelForRange:
        case StmtKind::ParallelForIndex:
            return Pending | (after(stmt.statements) & Violations);
        case StmtKind::If: return branches(stmt, outcomes(stmt.condition, false, results), results);
        case StmtKind::Switch:{
            u32 flow = Completed;
            b8 hasDefault = false;
            results.observe(stmt.expr, symbols);
            for(const auto& sc : stmt.switchCases){
                hasDefault |= sc.isDefault;
                flow |= after(sc.statements, results);
            }
            if(!hasDefault || (flow & Broken))
                flow |= Pending;
            return flow & ~Broken;
        }
        default:
            if(!IsSequentialLoopStmtKind(stmt.kind))
                return Pending;
            results.observe(stmt, symbols);
            u32 flow = after(stmt.statements, results);
            if(flow & (Pending | Continued)){
                if(const u32 violation = expression(stmt.stepExpr) & Violations)
                    return violation;
            }
            if(stmt.kind == StmtKind::DoWhile && (flow & (Pending | Continued)))
                flow = (flow & ~(Pending | Continued)) | expression(stmt.condition);
            if(stmt.kind != StmtKind::DoWhile || (flow & Broken))
                flow |= Pending;
            return flow & ~(Broken | Continued);
        }
    }

    [[nodiscard]] u32 check(const WriteBackBlock& site, const Stmt* owner)const{
        const Stmt* scope = cmd && ExprTypeName(*cmd, symbols) == "GpuGraphComputeScope" ? LocalStorage(cmd, symbols) : nullptr;
        u32 flow = launch.kind == StmtKind::Return ? Returned : Pending;
        if(call){
            const u32 paths = outcomes(launch.condition ? launch.condition : launch.expr, true);
            if(paths & Violations)
                return paths & Violations;
            if(paths == Completed)
                return Completed;
            if(launch.kind == StmtKind::If){
                PendingWriteResults results;
                flow = branches(launch, paths == NoLaunch ? Either : paths, results);
            }
        }
        for(const WriteBackBlock* block = &site; block && flow; block = block->outer){
            const Stmt& parent = *block->statements[block->index];
            if(block != &site && (IsSequentialLoopStmtKind(parent.kind) || parent.kind == StmtKind::Switch)){
                if(IsSequentialLoopStmtKind(parent.kind) && (flow & (Pending | Continued))){
                    if(const u32 violation = (expression(parent.stepExpr) | expression(parent.condition)) & Violations)
                        return violation;
                    flow |= after(parent.statements) & (Returned | Violations);
                    flow = (flow & ~Continued) | Pending;
                }
                if(flow & Broken)
                    flow = (flow & ~Broken) | Pending;
            }
            if(flow & Pending){
                const usize next = block->index + 1u;
                PendingWriteResults results;
                if(block == &site && launch.kind == StmtKind::VarDecl && launch.expr == call && call && (call->isDirectGpuLaunch() || call->isGpuGraphLaunch))
                    results.record(&launch, PendingWriteResults::Accepted, symbols);
                flow = (flow & ~Pending) | after(block->statements.subspan(next), results);
            }
            if(flow & Violations)
                return flow & Violations;
            if(!flow)
                return Completed;
            for(usize i = block->index; i > 0u; --i){
                const Stmt* declaration = block->statements[i - 1u];
                if(declaration && declaration == owner)
                    return Pending;
                if(declaration && declaration == scope)
                    return Completed;
            }
        }
        return flow;
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 BorrowLifetimeAnalyzer::checkGpuAliasing(
    const ClassDecl* owner, const Span<const GpuLaunchAccess> accesses, const GpuLaunchOverlapCheck*& checks, MVector<ParseError>& errors
)const{
    using namespace __hidden_adhd_borrow_lifetime;
    const SymbolTable& symbols = m_checker.m_symbols;
    checks = nullptr;
    if(accesses.empty())
        return true;

    const auto staticField = [&](const Expr* value) -> const FieldDecl*{
        if(!value)
            return nullptr;
        if(owner && (value->kind == ExprKind::ThisMember || (value->kind == ExprKind::Identifier && !value->resolvedLocalDecl)))
            return SymbolTable::FindClassField(*owner, value->text);
        if(value->kind == ExprKind::ScopeAccess && value->scopeChain.size() >= 2u){
            const usize last = value->scopeChain.size() - 1u;
            const MStringView qual = SymbolTable::JoinScopeQualifier(Span<const MStringView>(value->scopeChain.data(), last - 1u), value->hasLeadingScope, m_checker.m_arena);
            if(const ClassDecl* cls = symbols.findClassQualified(qual, value->scopeChain[last - 1u]))
                return SymbolTable::FindClassField(*cls, value->scopeChain[last]);
        }
        return nullptr;
    };

    MetaArena& arena = m_checker.m_arena;
    MVector<ResourceRange> views(arena);
    MVector<GpuLaunchResource> resources(arena);
    MString path(arena);
    b8 nested = false;
    b8 writes = false;
    for(const GpuLaunchAccess& access : accesses){
        views.push_back(TraceRange(access.argument, symbols));
        const auto flatten = [&](const auto& self, const TypeRef* raw, const b8 writable, const u32 depth) -> void{
            const TypeRef* type = symbols.unwrapTypeAlias(raw);
            if(!type || depth > 16u)
                return;
            const MStringView name = symbols.resolveBaseTypeName(type->name);
            const GpuHandleKind::Enum kind = BuiltinTypeSemantics::ClassifyGpuHandleType(name);
            const b8 array = name == "Array" && type->templateArgs.size() == 2u && type->templateArgs[0].type
                && GpuPartitionAnalyzer::ContainsGpuHandleField(*type->templateArgs[0].type, symbols, false);
            if(!array && (IsTrackedBuffer(name) || IsTrackedTexture(name))){
                const b8 write = BuiltinTypeSemantics::IsGpuInherentWritableHandleKind(kind)
                    || (writable && (kind == GpuHandleKind::None || BuiltinTypeSemantics::IsGpuWritableHandleKind(kind)));
                resources.push_back({ access.index, InternArenaString(arena, MStringView(path.data(), path.size())), write });
                nested |= !path.empty();
                writes |= write;
                return;
            }
            const usize prefix = path.size();
            if(array){
                u64 count = 0u;
                if(!TryEvaluateGpuHandleArrayExtent(type->templateArgs[1], symbols, count))
                    return;
                for(u64 i = 0u; i < count; ++i){
                    path.push_back('[');
                    AppendUnsignedDecimal(path, i);
                    path.push_back(']');
                    self(self, type->templateArgs[0].type, writable, depth + 1u);
                    path.resize(prefix);
                }
                return;
            }
            const ClassDecl* cls = symbols.findClass(name);
            if(kind != GpuHandleKind::None || !cls || (cls->isExtern && !cls->isSlangStruct) || cls->isGpuPipeline)
                return;
            for(const FieldDecl* field : cls->fields){
                if(!field || field->isStatic || !field->type)
                    continue;
                const TypeRef* ft = cls->templateParams.empty() ? field->type : symbols.substituteTypeParams(field->type, cls->templateParams, type);
                if(!ft || !GpuPartitionAnalyzer::ContainsGpuHandleField(*ft, symbols, false))
                    continue;
                path.push_back('.');
                path.append(field->name);
                self(self, ft, writable && !field->isConst, depth + 1u);
                path.resize(prefix);
            }
        };
        flatten(flatten, access.argument->cachedTypeRef, access.writable, 0u);
    }
    if(nested && writes && resources.size() > 1u){
        const usize size = resources.size() * sizeof(GpuLaunchResource);
        auto* leaves = static_cast<GpuLaunchResource*>(arena.allocate(alignof(GpuLaunchResource), size));
        for(usize i = 0u; i < resources.size(); ++i)
            ::new(leaves + i) GpuLaunchResource(resources[i]);
        void* memory = arena.allocate(alignof(GpuLaunchOverlapCheck), sizeof(GpuLaunchOverlapCheck));
        checks = ::new(memory) GpuLaunchOverlapCheck{ 0u, 0u, nullptr, { leaves, resources.size() } };
    }
    b8 ok = true;
    for(usize i = 0u; i < accesses.size(); ++i){
        for(usize j = i + 1u; j < accesses.size(); ++j){
            const GpuLaunchAccess& a = accesses[i];
            const GpuLaunchAccess& b = accesses[j];
            if(!a.writable && !b.writable)
                continue;
            const ResourceRange& x = views[i];
            const ResourceRange& y = views[j];
            const FieldDecl* field = staticField(x.owner);
            const b8 alternatives = x.next || y.next;
            const b8 same = !alternatives && (ContainsOwner(x.owner, y.owner, symbols) || ContainsOwner(y.owner, x.owner, symbols)
                || (field && field == staticField(y.owner)));
            if(same && x.disjoint(y))
                continue;
            if(same && ((!x.dynamic && !y.dynamic) || (SameReceiver(a.argument, b.argument, symbols)
                && a.argument->resolvedLocalDecl && a.argument->resolvedLocalDecl == b.argument->resolvedLocalDecl))){
                m_checker.reportError(errors, b.argument->span, "aliased GPU resource passed to multiple parameters in the same launch with at least one writable access");
                ok = false;
                continue;
            }
            const MStringView leftType = ExprTypeName(*a.argument, symbols);
            const MStringView rightType = ExprTypeName(*b.argument, symbols);
            if(!nested && ((IsTrackedTexture(leftType) && IsTrackedTexture(rightType)) ||
                (IsTrackedBuffer(leftType) && IsTrackedBuffer(rightType)
                    && (alternatives || same || IsBorrowedBuffer(leftType) || IsBorrowedBuffer(rightType)
                        || (!LocalStorage(x.owner, symbols) && !LocalStorage(y.owner, symbols)))))){
                void* memory = arena.allocate(alignof(GpuLaunchOverlapCheck), sizeof(GpuLaunchOverlapCheck));
                checks = ::new(memory) GpuLaunchOverlapCheck{ a.index, b.index, checks };
            }
        }
    }
    return ok;
}

b8 BorrowLifetimeAnalyzer::checkGpuWriteBackLifetimes(const Span<const MethodDecl* const> methods, MVector<ParseError>& errors)const{
    using namespace __hidden_adhd_borrow_lifetime;
    const SymbolTable& symbols = m_checker.m_symbols;
    MetaArena& arena = m_checker.m_arena;
    struct RetainedWrite{
        const MethodDecl* method;
        const Expr* lambda;
        const Expr* cmd;
        ResourceRange dst;
        LaunchCounts counts;
        const Expr* origin;
    };
    MVector<RetainedWrite> retained(arena);
    const MethodDecl* current = nullptr;
    const Expr* currentLambda = nullptr;
    usize firstEffect = 0u;
    usize lastEffect = 0u;
    b8 ok = true;
    const auto checkDestination = [&](
        const WriteBackBlock& site,
        const Expr& cmd,
        const ResourceRange dst,
        const Expr* call,
        const LaunchCounts& counts,
        const Span<const Stmt* const> waits = {}
    ){
        if(!dst.owner)
            return;
        for(const Expr* count : counts){
            i64 value = 0;
            if(count && TryEvaluateExprConstant(count, symbols, value) && !value)
                return;
        }
        const Stmt* owner = LocalStorage(dst.owner, symbols);
        const Expr* batch = ExprTypeName(cmd, symbols) == "GpuGraphComputeBatch" ? &cmd : nullptr;
        WriteBackUse use{ symbols, *site.statements[site.index], call, SubmissionReceiver(&cmd, symbols), dst, waits, batch, arena };
        u32 result = WriteBackUse::Completed;
        if(batch){
            use.beforeFinish = true;
            result = use.check(site, owner);
            use.beforeFinish = false;
        }
        if(result == WriteBackUse::Completed)
            result = use.check(site, owner);
        if(result == WriteBackUse::Completed)
            return;
        if(!owner && !(result & WriteBackUse::Violations)){
            const Expr* command = batch && !batch->resolvedLocalDecl ? batch : use.cmd;
            if(!command || LocalStorage(command, symbols))
                return;
            ResourceRange retainedRange = dst;
            for(const RetainedWrite& effect : retained){
                if(effect.method != current || effect.lambda != currentLambda || effect.counts != counts || !SameReceiver(effect.cmd, command, symbols)
                    || !SameReceiver(effect.dst.owner, dst.owner, symbols))
                    continue;
                if(effect.dst.begin <= dst.begin && effect.dst.end >= dst.end)
                    return;
                if(effect.origin == call && call && call->resolvedCallee)
                    retainedRange = { dst.owner, 0u, Limit<u64>::s_Max, true };
            }
            retained.push_back({ current, currentLambda, command, retainedRange, counts, call });
            return;
        }
        MString message(m_checker.m_arena);
        if(owner)
            message.append("GPU write-back may outlive local '").append(owner->name).append("'; ");
        else
            message.append("GPU write-back destination may be invalidated; ");
        if(result & WriteBackUse::Conflicting)
            message.append("complete the write-back before accessing its storage on the CPU");
        else if(result & WriteBackUse::Premature)
            message.append("finish the GPU batch before applying write-backs on its pass");
        else if(result == WriteBackUse::Invalidated)
            message.append("complete the write-back before resizing or replacing its storage");
        else
            message.append("complete the write-back before leaving its scope or declare the destination before its owning GpuGraphComputeScope");
        m_checker.reportError(errors, dst.owner->span, message);
        ok = false;
    };
    const auto checkWrite = [&](
        const WriteBackBlock& site,
        const Expr& cmd,
        const ResourceRange destinations,
        const Expr* call,
        const LaunchCounts& counts,
        const Span<const Stmt* const> waits = {}
    ){
        for(const ResourceRange* option = &destinations; option; option = option->next){
            ResourceRange single = *option;
            single.next = nullptr;
            checkDestination(site, cmd, single, call, counts, waits);
        }
    };
    const auto checkBlock = [&](const auto& self, const Span<Stmt* const> statements, const WriteBackBlock* outer) -> void{
        if(!lastEffect)
            LinkGpuWriteBacks(statements, symbols);
        WriteBackBlock site{ outer, statements, 0u };
        const auto checkExpr = [&](const auto& visit, const Expr* expr) -> void{
            if(!expr)
                return;
            if(expr->kind == ExprKind::Lambda){
                const Expr* outerLambda = currentLambda;
                currentLambda = expr;
                self(self, expr->lambdaBody, nullptr);
                currentLambda = outerLambda;
            }
            const Expr* lambda = InvokedLambda(*expr);
            if(lastEffect && expr->kind == ExprKind::Call && (expr->resolvedCallee || lambda)){
                for(usize i = firstEffect; i < lastEffect; ++i){
                    const RetainedWrite effect = retained[i];
                    if(effect.lambda != lambda || (!lambda && effect.method != expr->resolvedCallee))
                        continue;
                    const CallBinding binding{ *expr, expr->resolvedCallee, nullptr, lambda };
                    const ResourceRange destination = CallBinding::Resolve(arena, symbols, effect.dst, &binding);
                    const ResourceRange command = CallBinding::Resolve(arena, symbols, { effect.cmd }, &binding);
                    if(command.owner){
                        LaunchCounts counts = effect.counts;
                        for(const Expr*& count : counts){
                            if(count && count->kind == ExprKind::Identifier)
                                count = CallBinding::Resolve(arena, symbols, { count }, &binding).owner;
                        }
                        checkWrite(site, *command.owner, destination, expr, counts);
                    }
                }
            }
            if(!lastEffect && (expr->isGpuGraphLaunch || expr->isDirectGpuLaunch()) && !expr->arguments.empty() && expr->arguments[0]){
                const LaunchCounts counts = WriteBackCounts(*expr);
                for(usize i = 2u; i < expr->arguments.size(); ++i){
                    const Expr* arg = expr->arguments[i];
                    if(!arg || !arg->isMutArg)
                        continue;
                    if(IsHostContainer(ExprTypeName(*arg, symbols)))
                        checkWrite(site, *expr->arguments[0], TraceRange(arg, symbols), expr, counts);
                }
            }
            visit(visit, expr->lhs);
            if(!SkipsRightOperand(*expr, symbols))
                visit(visit, expr->rhs);
            for(const Expr* arg : expr->arguments)
                visit(visit, arg);
        };
        for(; site.index < statements.size(); ++site.index){
            const Stmt* stmt = statements[site.index];
            if(!stmt)
                continue;
            if(stmt->kind == StmtKind::GpuFor){
                if(!lastEffect && stmt->gpuCommandExpr && !stmt->gpuForKnownEmpty){
                    VisitWriteBacks(*stmt, [&](const Expr& arg, const u32 slot){
                        MVector<const Stmt*> waits(m_checker.m_arena);
                        CollectWriteBackWaits(site, slot, symbols, waits);
                        checkWrite(site, *stmt->gpuCommandExpr, TraceRange(&arg, symbols), nullptr, WriteBackCounts(*stmt), waits);
                    });
                }
                continue;
            }
            checkExpr(checkExpr, stmt->expr);
            checkExpr(checkExpr, stmt->condition);
            if(stmt->initStmt)
                checkExpr(checkExpr, stmt->initStmt->expr);
            for(const Expr* arg : stmt->arguments)
                checkExpr(checkExpr, arg);
            i64 condition = 0;
            if(SkipsLoopBody(*stmt, symbols))
                continue;
            checkExpr(checkExpr, stmt->stepExpr);
            const b8 constant = stmt->kind == StmtKind::If && KnownBoolean(stmt->condition, symbols, condition);
            if(!stmt->statements.empty() && (!constant || condition))
                self(self, stmt->statements, &site);
            if(!stmt->elseStatements.empty() && (!constant || !condition))
                self(self, stmt->elseStatements, &site);
            for(const SwitchCase& sc : stmt->switchCases)
                self(self, sc.statements, &site);
        }
    };
    do{
        firstEffect = lastEffect;
        lastEffect = retained.size();
        for(const MethodDecl* method : methods){
            current = method;
            checkBlock(checkBlock, method->body, nullptr);
        }
    }while(ok && lastEffect != retained.size());
    return ok;
}


b8 BorrowLifetimeAnalyzer::isTemporaryOwnerExpr(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, const Span<const ScopedVarInfo> scope, const b8 requireObject)const noexcept{
    const TypeRef* exprTypeRef = nullptr;
    const MStringView baseType = m_checker.inferExprBaseType(ownerClass, method, expr, scope, &exprTypeRef);
    if(m_checker.m_symbols.resolveRefMode(exprTypeRef) != ParamPassingMode::None){
        if(requireObject && expr.kind == ExprKind::Call && expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            const TypeRef* receiverType = nullptr;
            const MStringView receiver = m_checker.inferExprBaseType(ownerClass, method, *expr.lhs->lhs, scope, &receiverType);
            const b8 unwrapsBorrow = m_checker.wrappedReferenceType(receiverType) && FindSpecialMethodSemantics(expr.lhs->text) == SpecialMethodKind::UnwrapValue;
            if(!unwrapsBorrow && !m_checker.m_symbols.isBorrowViewType(receiver))
                return isTemporaryOwnerExpr(ownerClass, method, *expr.lhs->lhs, scope, true);
        }
        return false;
    }
    if(!requireObject && m_checker.m_symbols.isBorrowViewType(baseType))
        return false;

    switch(expr.kind){
    case ExprKind::Identifier:
    case ExprKind::ThisMember:
        return false;
    case ExprKind::MemberAccess:
        return expr.lhs != nullptr && isTemporaryOwnerExpr(ownerClass, method, *expr.lhs, scope, requireObject);
    case ExprKind::Index:{
        if(!expr.lhs)
            return false;
        const TypeRef* containerTypeRef = nullptr;
        const MStringView lhsBase = m_checker.inferExprBaseType(ownerClass, method, *expr.lhs, scope, &containerTypeRef);
        if(m_checker.m_symbols.isBorrowViewType(lhsBase))
            return false;
        const b8 recvIsConst = method ? m_checker.isReceiverConst(ownerClass, *method, *expr.lhs, scope) : false;
        if(const MethodDecl* customOp = m_checker.resolveCustomOperator(ownerClass, method, containerTypeRef, lhsBase, OperatorSemantics::s_SubscriptSymbol, 1u, recvIsConst))
            return m_checker.m_symbols.resolveRefMode(customOp->returnType) == ParamPassingMode::None;
        return isTemporaryOwnerExpr(ownerClass, method, *expr.lhs, scope);
    }
    case ExprKind::Call:{
        if(expr.lhs && expr.lhs->kind == ExprKind::Identifier){
            if(const BuiltinFunctionInfo* fnInfo = FindBuiltinFunction(expr.lhs->text); fnInfo && fnInfo->returnsReference)
                return false;
        }
        if(expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            const MStringView mName = expr.lhs->text;
            const MStringView recvBase = m_checker.inferExprBaseType(ownerClass, method, *expr.lhs->lhs, scope);
            if(IsContainerOrWrapperValueAccessMethod(recvBase, mName, true)){
                return isTemporaryOwnerExpr(ownerClass, method, *expr.lhs->lhs, scope);
            }
            if(!m_checker.m_symbols.hasTypeSymbol(recvBase)){
                if(const BuiltinReceiverMethodInfo* recvMethod = FindBuiltinReceiverMethod(recvBase, mName)){
                    if(recvMethod->returnsReference)
                        return isTemporaryOwnerExpr(ownerClass, method, *expr.lhs->lhs, scope);
                    if(recvMethod->synthesizeTypeRef && recvMethod->returnTypeName.empty()
                        && !recvMethod->isShaderOnly && !recvMethod->returnsFirstTypeArg && !recvMethod->returnsReceiverType)
                        return false;
                }
            }
            if(m_checker.m_symbols.isBorrowViewType(recvBase)){
                const BuiltinMemberMethodInfo* memberInfo = FindBuiltinMemberMethod(mName);
                if((memberInfo && !memberInfo->isMutating && memberInfo->returnRule == BuiltinMemberReturnRule::FirstTypeArg) || IsStringByteAccessorMethod(recvBase, mName))
                    return false;
            }
        }
        return true;
    }
    case ExprKind::Binary:
        if(OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op))
            return expr.lhs != nullptr && isTemporaryOwnerExpr(ownerClass, method, *expr.lhs, scope);
        return true;
    case ExprKind::Unary:
        if(!expr.isPostfix && OperatorSemantics::IsIncrementOrDecrementOperatorToken(expr.op))
            return expr.lhs != nullptr && isTemporaryOwnerExpr(ownerClass, method, *expr.lhs, scope);
        return true;
    default:
        return true;
    }
}

const ScopedVarInfo* BorrowLifetimeAnalyzer::localReferenceOwner(const ClassDecl* ownerClass, const MethodDecl& method, const Expr& expr, const Span<const ScopedVarInfo> scope, const b8 takingAddress)const noexcept{
    const b8 needsStorage = takingAddress || expr.wrapInNotNull;
    if(expr.kind == ExprKind::Identifier){
        const ScopedVarInfo* local = TypeChecker::FindScopedVar(scope, expr.text);
        if(!local)
            return nullptr;
        if(!local->referenceOwnerName.empty())
            return TypeChecker::FindScopedVar(scope, local->referenceOwnerName);
        if(!needsStorage)
            return nullptr;
        if(local->isParam)
            return local->mode == ParamPassingMode::Const && !local->retainsBorrow ? local : nullptr;
        return m_checker.m_symbols.resolveRefMode(local->type) == ParamPassingMode::None && local->mode == ParamPassingMode::None ? local : nullptr;
    }
    if((expr.kind == ExprKind::MemberAccess || expr.kind == ExprKind::Index) && expr.lhs){
        if(expr.kind == ExprKind::Index){
            const MStringView container = m_checker.inferExprBaseType(ownerClass, &method, *expr.lhs, scope);
            if(m_checker.m_symbols.isBorrowViewType(container))
                return localReferenceOwner(ownerClass, method, *expr.lhs, scope);
        }
        return localReferenceOwner(ownerClass, method, *expr.lhs, scope, needsStorage);
    }
    if(expr.kind != ExprKind::Call)
        return nullptr;
    const TypeRef* const result = m_checker.inferExprTypeRef(ownerClass, &method, expr, scope);
    const b8 borrowedResult = m_checker.wrappedReferenceType(result) != nullptr || m_checker.m_symbols.resolveRefMode(result) != ParamPassingMode::None;
    const b8 createsView = expr.lhs && expr.lhs->kind == ExprKind::Identifier && m_checker.m_symbols.isBorrowViewType(m_checker.m_symbols.resolveBaseTypeName(expr.lhs->text));
    if(expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs && (needsStorage || borrowedResult)){
        const Expr& receiver = *expr.lhs->lhs;
        const TypeRef* const receiverType = m_checker.inferExprTypeRef(ownerClass, &method, receiver, scope);
        const b8 readsStoredBorrow = m_checker.wrappedReferenceType(receiverType) != nullptr && FindSpecialMethodSemantics(expr.lhs->text) == SpecialMethodKind::UnwrapValue;
        if(const auto* owner = localReferenceOwner(ownerClass, method, receiver, scope, !readsStoredBorrow))
            return owner;
    }
    for(const Expr* arg : expr.arguments){
        if(!arg)
            continue;
        if(const auto* owner = localReferenceOwner(ownerClass, method, *arg, scope, createsView || (borrowedResult && (arg->isRetainedArg || arg->isMutArg))))
            return owner;
    }
    return nullptr;
}

b8 BorrowLifetimeAnalyzer::borrowsTemporaryStringOwner(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, const Span<const ScopedVarInfo> scope)const noexcept{
    const MStringView baseType = m_checker.inferExprBaseType(ownerClass, method, expr, scope);
    if(IsOwningStringType(baseType))
        return isTemporaryOwnerExpr(ownerClass, method, expr, scope);
    if(!IsStringBorrowViewType(baseType))
        return false;

    if(expr.kind == ExprKind::Call && expr.lhs){
        if(expr.lhs->kind == ExprKind::Identifier){
            const MStringView baseCallee = m_checker.m_symbols.resolveBaseTypeName(expr.lhs->text);
            if((IsBuiltinStringViewBorrowFunction(expr.lhs->text) || baseCallee == BuiltinTypeSemantics::StringViewTypeName()) && !expr.arguments.empty() && expr.arguments[0])
                return borrowsTemporaryStringOwner(ownerClass, method, *expr.arguments[0], scope);
        }
        else if(expr.lhs->kind == ExprKind::ScopeAccess && expr.lhs->scopeChain.size() == 2u){
            if(const BuiltinFunctionInfo* scopedFn = FindBuiltinScopedFunction(expr.lhs->scopeChain[0], expr.lhs->scopeChain[1]); scopedFn && scopedFn->returnsBorrowedView && !expr.arguments.empty() && expr.arguments[0])
                return borrowsTemporaryStringOwner(ownerClass, method, *expr.arguments[0], scope);
        }
        else if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            const MStringView mName = expr.lhs->text;
            const MStringView recvBase = m_checker.inferExprBaseType(ownerClass, method, *expr.lhs->lhs, scope);
            if(IsStringReceiverBorrowViewMethod(recvBase, mName)){
                if(borrowsTemporaryStringOwner(ownerClass, method, *expr.lhs->lhs, scope))
                    return true;
            }
        }
        for(const Expr* arg : expr.arguments){
            if(!arg)
                continue;
            const MStringView argBase = m_checker.inferExprBaseType(ownerClass, method, *arg, scope);
            if(IsStringLikeType(argBase) && borrowsTemporaryStringOwner(ownerClass, method, *arg, scope))
                return true;
        }
        return false;
    }
    if(expr.kind == ExprKind::Binary && OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op) && expr.rhs)
        return borrowsTemporaryStringOwner(ownerClass, method, *expr.rhs, scope);
    if((expr.kind == ExprKind::Cast || expr.kind == ExprKind::BitCast) && expr.lhs)
        return borrowsTemporaryStringOwner(ownerClass, method, *expr.lhs, scope);
    return false;
}

b8 BorrowLifetimeAnalyzer::borrowsLocalStringOwner(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, const Span<const ScopedVarInfo> scope, MStringView* outOwnerName, usize* outOwnerScopeIndex)const noexcept{
    const auto checkRootLocalOwner = [&](const Expr& candidate)noexcept -> b8{
        const Expr* root = &candidate;
        while(root){
            if(root->kind == ExprKind::MemberAccess && root->lhs){
                const TypeRef* midType = m_checker.inferExprTypeRef(ownerClass, method, *root, scope);
                if(m_checker.m_symbols.resolveRefMode(midType) != ParamPassingMode::None)
                    return false;
                root = root->lhs;
                continue;
            }
            if(root->kind == ExprKind::Index && root->lhs){
                const TypeRef* midType = m_checker.inferExprTypeRef(ownerClass, method, *root, scope);
                if(m_checker.m_symbols.resolveRefMode(midType) != ParamPassingMode::None)
                    return false;
                const MStringView parentBase = m_checker.inferExprBaseType(ownerClass, method, *root->lhs, scope);
                if(m_checker.m_symbols.isBorrowViewType(parentBase))
                    return false;
                root = root->lhs;
                continue;
            }
            if(root->kind == ExprKind::Call && root->lhs && root->lhs->kind == ExprKind::MemberAccess && root->lhs->lhs){
                const MStringView mName = root->lhs->text;
                const MStringView recvBase = m_checker.inferExprBaseType(ownerClass, method, *root->lhs->lhs, scope);
                if(IsContainerOrWrapperValueAccessMethod(recvBase, mName, false)){
                    root = root->lhs->lhs;
                    continue;
                }
            }
            break;
        }
        if(!root || root->kind != ExprKind::Identifier)
            return false;
        usize localIdx = 0u;
        const ScopedVarInfo* local = TypeChecker::FindScopedVar(scope, root->text, &localIdx);
        if(!local)
            return false;
        if(local->borrowsLocalStringOwner){
            usize ownerIdx = localIdx;
            if(!local->borrowedLocalOwnerName.empty() && !TypeChecker::FindScopedVar(scope, local->borrowedLocalOwnerName, &ownerIdx))
                ownerIdx = localIdx;
            if(outOwnerName)
                *outOwnerName = local->borrowedLocalOwnerName;
            if(outOwnerScopeIndex)
                *outOwnerScopeIndex = ownerIdx;
            return true;
        }
        const MStringView candidateBase = m_checker.inferExprBaseType(ownerClass, method, candidate, scope);
        if(IsOwningStringType(candidateBase) && m_checker.isOwnedStackLocalVar(*local)){
            if(outOwnerName)
                *outOwnerName = local->name;
            if(outOwnerScopeIndex)
                *outOwnerScopeIndex = localIdx;
            return true;
        }
        return false;
    };

    const MStringView baseType = m_checker.inferExprBaseType(ownerClass, method, expr, scope);
    if(IsOwningStringType(baseType))
        return checkRootLocalOwner(expr);
    if(checkRootLocalOwner(expr))
        return true;
    if(!IsStringBorrowViewType(baseType))
        return false;

    if(expr.kind == ExprKind::Call && expr.lhs){
        if(expr.lhs->kind == ExprKind::Identifier){
            const MStringView baseCallee = m_checker.m_symbols.resolveBaseTypeName(expr.lhs->text);
            if((IsBuiltinStringViewBorrowFunction(expr.lhs->text) || baseCallee == BuiltinTypeSemantics::StringViewTypeName()) && !expr.arguments.empty() && expr.arguments[0])
                return borrowsLocalStringOwner(ownerClass, method, *expr.arguments[0], scope, outOwnerName, outOwnerScopeIndex);
        }
        else if(expr.lhs->kind == ExprKind::ScopeAccess && expr.lhs->scopeChain.size() == 2u){
            if(const BuiltinFunctionInfo* scopedFn = FindBuiltinScopedFunction(expr.lhs->scopeChain[0], expr.lhs->scopeChain[1]); scopedFn && scopedFn->returnsBorrowedView && !expr.arguments.empty() && expr.arguments[0])
                return borrowsLocalStringOwner(ownerClass, method, *expr.arguments[0], scope, outOwnerName, outOwnerScopeIndex);
        }
        else if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            const MStringView mName = expr.lhs->text;
            const MStringView recvBase = m_checker.inferExprBaseType(ownerClass, method, *expr.lhs->lhs, scope);
            if(IsStringReceiverBorrowViewMethod(recvBase, mName)){
                if(borrowsLocalStringOwner(ownerClass, method, *expr.lhs->lhs, scope, outOwnerName, outOwnerScopeIndex))
                    return true;
            }
        }
        for(const Expr* arg : expr.arguments){
            if(!arg)
                continue;
            const MStringView argBase = m_checker.inferExprBaseType(ownerClass, method, *arg, scope);
            if(IsStringLikeType(argBase)
                && borrowsLocalStringOwner(ownerClass, method, *arg, scope, outOwnerName, outOwnerScopeIndex)){
                return true;
            }
        }
        return false;
    }
    if(expr.kind == ExprKind::Binary && OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op) && expr.rhs)
        return borrowsLocalStringOwner(ownerClass, method, *expr.rhs, scope, outOwnerName, outOwnerScopeIndex);
    if((expr.kind == ExprKind::Cast || expr.kind == ExprKind::BitCast) && expr.lhs)
        return borrowsLocalStringOwner(ownerClass, method, *expr.lhs, scope, outOwnerName, outOwnerScopeIndex);
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


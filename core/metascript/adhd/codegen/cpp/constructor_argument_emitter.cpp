// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "constructor_argument_emitter.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void ConstructorArgumentEmitter::emit(MString& out, const MStringView baseTypeName, const Span<const Expr* const> arguments, const MStringView injectedArenaName, const b8 useBracesForList, const b8 emptyUsesBraces)const{
    const BuiltinUnalignedVectorInfo* unaligned = FindBuiltinUnalignedVectorType(baseTypeName);
    const auto emitArgument = [&](const Expr& value){
        const b8 encodeHalf = unaligned && unaligned->isHalfFloat && unaligned->laneScalarType == "u16"
            && BuiltinTypeSemantics::IsFloatScalarType(value.resolvedScalarType);
        if(encodeHalf)
            out.append("static_cast<::Float16>(");
        m_emitter.emitExpr(out, value);
        if(encodeHalf)
            out.append(").bits");
    };
    const b8 scalarSplat = arguments.size() == 1u && arguments[0] && GetExprVectorOrMatrixType(*arguments[0]).empty();
    const auto emitScalarSplat = [&](const u32 count, const b8 matrix){
        const Expr& scalar = *arguments[0];
        const b8 bindOnce = !SimdExpressionAnalysis::IsPureSimdAddressExpr(scalar);
        if(bindOnce)
            out.append("([](const auto __adhd_lane)noexcept{ return ").append(CppTypeEmitter::MapBuiltinCppType(baseTypeName));
        out.append(matrix ? "{ .raw = { " : (useBracesForList ? "{" : "("));
        for(u32 i = 0u; i < count; ++i){
            if(i > 0u)
                out.append(", ");
            if(bindOnce)
                out.append("__adhd_lane");
            else
                emitArgument(scalar);
        }
        out.append(matrix ? " } }" : (useBracesForList ? "}" : ")"));
        if(bindOnce){
            out.append("; }(");
            emitArgument(scalar);
            out.append("))");
        }
    };
    if(!baseTypeName.empty() && SymbolTable::IsSimdMatrixType(baseTypeName)){
        b8 allZeroArgs = true;
        for(const Expr* arg : arguments){
            if(!arg || !SimdExpressionAnalysis::IsZeroScalarLiteral(*arg, &m_emitter.m_symbols)){
                allZeroArgs = false;
                break;
            }
        }
        if(arguments.empty() || allZeroArgs){
            out.append("{}");
        }
        else if(!useBracesForList && arguments.size() == 1u && arguments[0] && SymbolTable::IsSimdMatrixType(arguments[0]->resolvedSimdType)){
            out.push_back('(');
            emitArgument(*arguments[0]);
            out.push_back(')');
        }
        else if(scalarSplat){
            const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(baseTypeName);
            emitScalarSplat(matInfo ? matInfo->elemCount : 16u, true);
        }
        else{
            out.append("{ .raw = { ");
            for(usize i = 0u; i < arguments.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                if(arguments[i])
                    emitArgument(*arguments[i]);
            }
            out.append(" } }");
        }
        return;
    }

    if(arguments.empty() && injectedArenaName.empty() && emptyUsesBraces){
        out.append("{}");
        return;
    }

    u32 ctorVecLanes = 0u;
    const b8 isStorageOrUnalignedVecCtor = !baseTypeName.empty()
        && SymbolTable::IsSimdStorageOrUnalignedVectorType(baseTypeName, ctorVecLanes);
    if(isStorageOrUnalignedVecCtor){
        b8 allZeroVecArgs = true;
        for(const Expr* arg : arguments){
            if(!arg || !SimdExpressionAnalysis::IsZeroScalarLiteral(*arg, &m_emitter.m_symbols)){
                allZeroVecArgs = false;
                break;
            }
        }
        if(arguments.empty() || allZeroVecArgs){
            out.append("{}");
            return;
        }
    }

    if(scalarSplat && (isStorageOrUnalignedVecCtor || SymbolTable::IsSimdVectorType(baseTypeName, ctorVecLanes))){
        emitScalarSplat(ctorVecLanes, false);
        return;
    }

    const b8 aggregateList = useBracesForList || baseTypeName == "Array";
    out.push_back(aggregateList ? '{' : '(');
    if(!useBracesForList && injectedArenaName.empty() && arguments.size() == 1u && arguments[0] && arguments[0]->kind == ExprKind::Call){
        out.push_back('(');
        emitArgument(*arguments[0]);
        out.push_back(')');
    }
    else{
        const b8 omitsArena = !baseTypeName.empty() && !m_emitter.m_symbols.hasTypeSymbol(baseTypeName) && OmitsArenaInCtorType(baseTypeName);
        const MStringView effArenaName = omitsArena ? MStringView{} : injectedArenaName;
        const b8 arenaLast = !baseTypeName.empty() && !m_emitter.m_symbols.hasTypeSymbol(baseTypeName) && SymbolTable::IsArenaBackedContainer(baseTypeName) && !IsArenaFirstCtorType(baseTypeName);
        const b8 arenaFirst = !effArenaName.empty() && !arenaLast;
        if(arenaFirst){
            out.append(effArenaName.data(), effArenaName.size());
            if(!arguments.empty())
                out.append(", ");
        }
        for(usize i = 0u; i < arguments.size(); ++i){
            if(i > 0u)
                out.append(", ");
            if(arguments[i])
                emitArgument(*arguments[i]);
        }
        if(!effArenaName.empty() && !arenaFirst){
            if(!arguments.empty())
                out.append(", ");
            out.append(effArenaName.data(), effArenaName.size());
        }
    }
    out.push_back(aggregateList ? '}' : ')');
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


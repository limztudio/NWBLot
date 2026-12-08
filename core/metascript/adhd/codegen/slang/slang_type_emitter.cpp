// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "slang_type_emitter.h"
#include "slang_semantics.h"
#include "../../sema/const_eval.h"
#include "../../sema/gpu_partition_analyzer.h"
#include "../../sema/type_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_slang_type_emitter{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 ClassifyPrintfScalar(const MStringView scalarBase, SlangPrintfValueInfo& outInfo)noexcept{
    if(
        scalarBase == BuiltinTypeSemantics::BoolScalarTypeName()
        || scalarBase == BuiltinTypeSemantics::ByteScalarTypeName()
        || scalarBase == "u16"
    ){
        outInfo.specifier = "%u";
        outInfo.castPrefix = "uint(";
        outInfo.castSuffix = ")";
        return true;
    }
    if(scalarBase == "i8" || scalarBase == "i16"){
        outInfo.specifier = "%d";
        outInfo.castPrefix = "int(";
        outInfo.castSuffix = ")";
        return true;
    }
    if(scalarBase == BuiltinTypeSemantics::Int32ScalarTypeName()){
        outInfo.specifier = "%d";
        return true;
    }
    if(scalarBase == BuiltinTypeSemantics::UInt32ScalarTypeName()){
        outInfo.specifier = "%u";
        return true;
    }
    if(scalarBase == BuiltinTypeSemantics::Int64ScalarTypeName()){
        outInfo.specifier = "%lld";
        return true;
    }
    if(scalarBase == BuiltinTypeSemantics::UInt64ScalarTypeName()){
        outInfo.specifier = "%llu";
        return true;
    }
    if(scalarBase == BuiltinTypeSemantics::Float32ScalarTypeName()){
        outInfo.specifier = "%f";
        return true;
    }
    if(scalarBase == BuiltinTypeSemantics::Float16ScalarTypeName() || scalarBase == BuiltinTypeSemantics::Float64ScalarTypeName()){
        outInfo.specifier = "%f";
        outInfo.castPrefix = "float(";
        outInfo.castSuffix = ")";
        return true;
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 SlangTypeEmitter::TryClassifyPrintfValue(const Expr& expr, const SymbolTable& symbols, SlangPrintfValueInfo& outInfo)noexcept{
    outInfo = SlangPrintfValueInfo{};

    MStringView effectiveBase;
    if(!expr.resolvedSimdType.empty()){
        effectiveBase = expr.resolvedSimdType;
    }
    else if(!expr.resolvedUnalignedType.empty()){
        effectiveBase = expr.resolvedUnalignedType;
    }
    else if(expr.cachedTypeRef){
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(expr.cachedTypeRef);
        const TypeRef& eff = unwrapped ? *unwrapped : *expr.cachedTypeRef;
        if(eff.refMode != ParamPassingMode::None || !eff.templateArgs.empty())
            return false;
        effectiveBase = symbols.resolveBaseTypeName(eff.name);
    }
    else if(expr.kind == ExprKind::BoolLiteral){
        effectiveBase = BuiltinTypeSemantics::BoolScalarTypeName();
    }
    else if(expr.kind == ExprKind::FloatLiteral){
        effectiveBase = BuiltinTypeSemantics::Float32ScalarTypeName();
    }
    else if(expr.kind == ExprKind::DoubleLiteral){
        effectiveBase = BuiltinTypeSemantics::Float64ScalarTypeName();
    }
    else if(expr.kind == ExprKind::HalfLiteral){
        effectiveBase = BuiltinTypeSemantics::Float16ScalarTypeName();
    }
    if(effectiveBase.empty())
        return false;

    if(const BuiltinSimdVectorInfo* simdInfo = FindBuiltinSimdVectorType(effectiveBase)){
        if(simdInfo->isMixed || simdInfo->lanes < 2u || simdInfo->lanes > 4u)
            return false;
        const MStringView slangVec = SlangSemantics::MapVectorType(effectiveBase);
        if(slangVec.empty() || !__hidden_adhd_slang_type_emitter::ClassifyPrintfScalar(simdInfo->xyzScalarType, outInfo))
            return false;
        outInfo.lanes = static_cast<u8>(simdInfo->lanes);
        outInfo.slangVectorType = slangVec;
        return true;
    }
    if(const BuiltinUnalignedVectorInfo* unalignedInfo = FindBuiltinUnalignedVectorType(effectiveBase)){
        if(unalignedInfo->lanes < 2u || unalignedInfo->lanes > 4u)
            return false;
        const MStringView scalar = unalignedInfo->isHalfFloat ? BuiltinTypeSemantics::Float16ScalarTypeName() : unalignedInfo->laneScalarType;
        const MStringView slangVec = SlangSemantics::MapVectorType(effectiveBase);
        if(slangVec.empty() || !__hidden_adhd_slang_type_emitter::ClassifyPrintfScalar(scalar, outInfo))
            return false;
        outInfo.lanes = static_cast<u8>(unalignedInfo->lanes);
        outInfo.slangVectorType = slangVec;
        return true;
    }
    if(const EnumDecl* e = symbols.findEnum(effectiveBase)){
        if(e->isExtern && !e->isSlangExtern)
            return false;
        const MStringView underlying = !e->sizeTypeName.empty() ? symbols.resolveBaseTypeName(e->sizeTypeName) : BuiltinTypeSemantics::UInt32ScalarTypeName();
        if(!__hidden_adhd_slang_type_emitter::ClassifyPrintfScalar(underlying, outInfo))
            return false;
        if(outInfo.castPrefix.empty()){
            if(underlying == BuiltinTypeSemantics::Int32ScalarTypeName())
                outInfo.castPrefix = "int(";
            else if(underlying == BuiltinTypeSemantics::UInt32ScalarTypeName())
                outInfo.castPrefix = "uint(";
            else if(underlying == BuiltinTypeSemantics::Int64ScalarTypeName())
                outInfo.castPrefix = "int64_t(";
            else if(underlying == BuiltinTypeSemantics::UInt64ScalarTypeName())
                outInfo.castPrefix = "uint64_t(";
            if(!outInfo.castPrefix.empty())
                outInfo.castSuffix = ")";
        }
        outInfo.lanes = 1u;
        return true;
    }

    if(__hidden_adhd_slang_type_emitter::ClassifyPrintfScalar(effectiveBase, outInfo)){
        outInfo.lanes = 1u;
        return true;
    }
    return false;
}

b8 SlangTypeEmitter::FormatPrintfMessage(const MStringView rawText, const Span<const SlangPrintfValueInfo> valueInfos, MString* const outFmt, usize& outPlaceholderCount){
    outPlaceholderCount = 0u;
    for(usize i = 0u; i < rawText.size(); ){
        const MChar ch = rawText[i];
        if(ch == '\\' && i + 1u < rawText.size()){
            if(outFmt){
                outFmt->push_back(ch);
                outFmt->push_back(rawText[i + 1u]);
            }
            i += 2u;
            continue;
        }
        if(ch == '{'){
            if(i + 1u < rawText.size() && rawText[i + 1u] == '{'){
                if(outFmt)
                    outFmt->push_back('{');
                i += 2u;
                continue;
            }
            usize closeIdx = i + 1u;
            while(closeIdx < rawText.size() && rawText[closeIdx] != '}'){
                if(rawText[closeIdx] == '{')
                    return false;
                if(rawText[closeIdx] == '\\' && closeIdx + 1u < rawText.size())
                    ++closeIdx;
                ++closeIdx;
            }
            if(closeIdx >= rawText.size())
                return false;
            if(outFmt && outPlaceholderCount < valueInfos.size()){
                const SlangPrintfValueInfo& info = valueInfos[outPlaceholderCount];
                if(info.lanes <= 1u){
                    outFmt->append(info.specifier.data(), info.specifier.size());
                }
                else{
                    outFmt->push_back('(');
                    for(u8 lane = 0u; lane < info.lanes; ++lane){
                        if(lane > 0u)
                            outFmt->append(", ");
                        outFmt->append(info.specifier.data(), info.specifier.size());
                    }
                    outFmt->push_back(')');
                }
            }
            ++outPlaceholderCount;
            i = closeIdx + 1u;
            continue;
        }
        if(ch == '}'){
            if(i + 1u < rawText.size() && rawText[i + 1u] == '}'){
                if(outFmt)
                    outFmt->push_back('}');
                i += 2u;
                continue;
            }
            return false;
        }
        if(ch == '%'){
            if(outFmt)
                outFmt->append("%%");
            ++i;
            continue;
        }
        if(outFmt)
            outFmt->push_back(ch);
        ++i;
    }
    return true;
}


b8 SlangTypeEmitter::HasExplicitDefaultCtor(const ClassDecl& decl)noexcept{
    for(const MethodDecl* method : decl.methods){
        if(method && method->isConstructor && method->params.empty())
            return true;
    }
    return false;
}

b8 SlangTypeEmitter::HasSynthesizedDefaultCtor(const ClassDecl& decl)noexcept{
    b8 hasDefaultedField = false;
    for(const FieldDecl* field : decl.fields){
        if(field && !field->isStatic && (field->defaultExpr || field->hasCtorInit)){
            hasDefaultedField = true;
            break;
        }
    }
    if(!hasDefaultedField)
        return false;
    return !HasExplicitDefaultCtor(decl);
}

void SlangTypeEmitter::emitCleanNumericLiteral(MString& out, const MStringView text)const{
    for(const MChar ch : text){
        if(ch != '\'')
            out.push_back(ch);
    }
}

void SlangTypeEmitter::emitConstantToken(MString& out, const MStringView text, const MStringView qualifyNamespace, const b8 atGlobalScope)const{
    if(atGlobalScope || !qualifyNamespace.empty()){
        if(const Stmt* gc = m_symbols.findGlobalConstant(text)){
            const MStringView nsPrefix = !gc->cppNamespace.empty()
                ? gc->cppNamespace
                : (gc->isSlangExtern ? MStringView{} : qualifyNamespace);
            if(!nsPrefix.empty()){
                out.append(nsPrefix.data(), nsPrefix.size());
                out.append("::");
            }
            out.append(text.data(), text.size());
            return;
        }
    }
    emitCleanNumericLiteral(out, text);
}

void SlangTypeEmitter::emitConstantExpr(
    MString& out,
    const Expr& expr,
    const MStringView qualifyNamespace,
    const b8 atGlobalScope,
    const u8 parentPrecedence,
    const b8 isRightChild
)const{
    switch(expr.kind){
    case ExprKind::IntegerLiteral:
        emitCleanNumericLiteral(out, expr.text);
        return;
    case ExprKind::BoolLiteral:
        out.append(expr.text.data(), expr.text.size());
        return;
    case ExprKind::Identifier:
        emitConstantToken(out, expr.text, qualifyNamespace, atGlobalScope);
        return;
    case ExprKind::ScopeAccess:{
        if(expr.scopeChain.empty())
            return;
        const MStringView head = expr.scopeChain[0];
        if(expr.scopeChain.size() >= 2u && (atGlobalScope || !qualifyNamespace.empty())){
            const MStringView typeNs = m_symbols.findTypeNamespace(head);
            const EnumDecl* enumDecl = m_symbols.findEnum(head);
            const b8 isSlangExtern = enumDecl && enumDecl->isSlangExtern;
            if(!isSlangExtern){
                const MStringView nsPrefix = !typeNs.empty() ? typeNs : qualifyNamespace;
                if(!nsPrefix.empty()){
                    out.append(nsPrefix.data(), nsPrefix.size());
                    out.append("::");
                }
            }
            out.append(head.data(), head.size());
        }
        else{
            emitConstantToken(out, head, qualifyNamespace, atGlobalScope);
        }
        for(usize i = 1u; i < expr.scopeChain.size(); ++i){
            out.append("::");
            out.append(expr.scopeChain[i].data(), expr.scopeChain[i].size());
        }
        return;
    }
    case ExprKind::MemberAccess:{
        i64 evaluated = 0;
        if(TryEvaluateExprConstant(&expr, m_symbols, evaluated)){
            if(evaluated < 0){
                out.push_back('-');
                const u64 absVal = static_cast<u64>(-(evaluated + 1)) + 1u;
                AppendUnsignedDecimal(out, absVal);
            }
            else{
                AppendUnsignedDecimal(out, static_cast<u64>(evaluated));
            }
            return;
        }
        if(expr.lhs)
            emitConstantExpr(out, *expr.lhs, qualifyNamespace, atGlobalScope, 15u, false);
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
            emitConstantExpr(out, *operand, qualifyNamespace, atGlobalScope, 11u, false);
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
            emitConstantExpr(out, *expr.lhs, qualifyNamespace, atGlobalScope, prec, false);
        const MStringView sym = OperatorSemantics::MapTokenTypeToOperatorSymbol(expr.op);
        out.push_back(' ');
        out.append(sym.data(), sym.size());
        out.push_back(' ');
        if(expr.rhs)
            emitConstantExpr(out, *expr.rhs, qualifyNamespace, atGlobalScope, prec, true);
        if(needParens)
            out.push_back(')');
        return;
    }
    case ExprKind::Cast:
        if(expr.targetType){
            emitType(out, *expr.targetType, qualifyNamespace, atGlobalScope);
            out.push_back('(');
            if(expr.lhs)
                emitConstantExpr(out, *expr.lhs, qualifyNamespace, atGlobalScope, 0u, false);
            out.push_back(')');
        }
        else if(expr.lhs){
            emitConstantExpr(out, *expr.lhs, qualifyNamespace, atGlobalScope, parentPrecedence, isRightChild);
        }
        return;
    default:
        emitCleanNumericLiteral(out, expr.text);
        return;
    }
}

void SlangTypeEmitter::appendGpuHandleMangledSuffix(MString& out, const TypeRef& elemType)const{
    MString emitted(out.get_allocator().arena());
    emitType(emitted, elemType, m_defaultNamespace);
    if(emitted.empty()){
        out.append("unknown");
        return;
    }
    for(const MChar ch : emitted){
        const b8 isAlnum = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
        out.push_back(isAlnum ? ch : '_');
    }
}

void SlangTypeEmitter::emitGpuHandleType(
    MString& out,
    const GpuHandleKind::Enum kind,
    const ParamPassingMode::Enum mode,
    const TypeRef* const elemType,
    const MStringView qualifyNamespace,
    const b8 isGloballyCoherent
)const{
    const b8 isInherentlyWritable = (kind == GpuHandleKind::RWRawBuffer
        || kind == GpuHandleKind::RWTexture2D
        || kind == GpuHandleKind::RWTexture3D
        || kind == GpuHandleKind::RWTexture2DArray);
    const b8 isWritable = (mode == ParamPassingMode::Mut || mode == ParamPassingMode::Out || isInherentlyWritable);
    const b8 isCoherent = isWritable && isGloballyCoherent;
    switch(kind){
    case GpuHandleKind::Span:
        out.append(isWritable ? (isCoherent ? "__AdhdGpuSpanRWCoherent<" : "__AdhdGpuSpanRW<") : "__AdhdGpuSpanRO<");
        if(elemType)
            emitType(out, *elemType, qualifyNamespace);
        out.push_back('>');
        return;
    case GpuHandleKind::Buffer:
        out.append(isWritable ? (isCoherent ? "__AdhdGpuBufferRWCoherent<" : "__AdhdGpuBufferRW<") : "__AdhdGpuBufferRO<");
        if(elemType)
            emitType(out, *elemType, qualifyNamespace);
        out.push_back('>');
        return;
    case GpuHandleKind::Constant:
        out.append("__AdhdGpuConstant_");
        if(elemType)
            appendGpuHandleMangledSuffix(out, *elemType);
        return;
    case GpuHandleKind::Texture2D:
        out.append("__AdhdGpuTexture2D_");
        if(elemType)
            appendGpuHandleMangledSuffix(out, *elemType);
        return;
    case GpuHandleKind::RWTexture2D:
        out.append(isCoherent ? "__AdhdGpuRWTexture2DCoherent_" : "__AdhdGpuRWTexture2D_");
        if(elemType)
            appendGpuHandleMangledSuffix(out, *elemType);
        return;
    case GpuHandleKind::Texture3D:
        out.append("__AdhdGpuTexture3D_");
        if(elemType)
            appendGpuHandleMangledSuffix(out, *elemType);
        return;
    case GpuHandleKind::RWTexture3D:
        out.append(isCoherent ? "__AdhdGpuRWTexture3DCoherent_" : "__AdhdGpuRWTexture3D_");
        if(elemType)
            appendGpuHandleMangledSuffix(out, *elemType);
        return;
    case GpuHandleKind::Sampler:
        out.append("__AdhdGpuSampler");
        return;
    case GpuHandleKind::Texture2DArray:
        out.append("__AdhdGpuTexture2DArray_");
        if(elemType)
            appendGpuHandleMangledSuffix(out, *elemType);
        return;
    case GpuHandleKind::RWTexture2DArray:
        out.append(isCoherent ? "__AdhdGpuRWTexture2DArrayCoherent_" : "__AdhdGpuRWTexture2DArray_");
        if(elemType)
            appendGpuHandleMangledSuffix(out, *elemType);
        return;
    case GpuHandleKind::TextureCube:
        out.append("__AdhdGpuTextureCube_");
        if(elemType)
            appendGpuHandleMangledSuffix(out, *elemType);
        return;
    case GpuHandleKind::SamplerComparison:
        out.append("__AdhdGpuSamplerComparison");
        return;
    case GpuHandleKind::RawBuffer:
        out.append("__AdhdGpuRawBuffer");
        return;
    case GpuHandleKind::RWRawBuffer:
        out.append(isCoherent ? "__AdhdGpuRWRawBufferCoherent" : "__AdhdGpuRWRawBuffer");
        return;
    case GpuHandleKind::AccelStruct:
        out.append("__AdhdGpuAccelStruct");
        return;
    default:
        return;
    }
}

void SlangTypeEmitter::emitTypeForAccess(
    MString& out,
    const TypeRef& type,
    const ParamPassingMode::Enum mode,
    const b8 isGloballyCoherent,
    const MStringView qualifyNamespace,
    const b8 atGlobalScope
)const{
    const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(&type);
    const TypeRef& effective = unwrapped ? *unwrapped : type;
    const MStringView baseName = m_symbols.resolveBaseTypeName(effective.name);
    if(baseName == "Array" && effective.templateArgs.size() >= 2u && effective.templateArgs[0].type){
        if(GpuPartitionAnalyzer::ContainsGpuHandleField(*effective.templateArgs[0].type, m_symbols, false)){
            emitTypeForAccess(out, *effective.templateArgs[0].type, mode, isGloballyCoherent, qualifyNamespace, atGlobalScope);
            out.push_back('[');
            u64 count = 0u;
            if(effective.templateArgs[1].constantExpr
                && !IsSimpleConstantExpr(*effective.templateArgs[1].constantExpr)
                && TryEvaluateGpuHandleArrayExtent(effective.templateArgs[1], m_symbols, count)){
                AppendUnsignedDecimal(out, static_cast<u32>(count));
                out.push_back('u');
            }
            else{
                emitTypeArg(out, effective.templateArgs[1], qualifyNamespace, atGlobalScope);
            }
            out.push_back(']');
            return;
        }
        emitType(out, type, qualifyNamespace, atGlobalScope);
        return;
    }
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(hk != GpuHandleKind::None){
        const TypeRef* elemType = !effective.templateArgs.empty() ? effective.templateArgs[0].type : nullptr;
        emitGpuHandleType(out, hk, mode, elemType, qualifyNamespace, isGloballyCoherent);
        return;
    }
    if(isGloballyCoherent){
        if(const ClassDecl* cls = m_symbols.findClass(baseName);
            cls && !cls->isExtern && !cls->isGpuPipeline && GpuPartitionAnalyzer::ContainsGpuHandleField(effective, m_symbols, true)){
            if(!qualifyNamespace.empty()){
                const MStringView declNs = !cls->cppNamespace.empty() ? cls->cppNamespace : (cls->isImported ? MStringView{} : qualifyNamespace);
                if(!declNs.empty()){
                    out.append(declNs.data(), declNs.size());
                    out.append("::");
                }
            }
            out.append("__AdhdCoherent_");
            out.append(cls->name.data(), cls->name.size());
            if(!effective.templateArgs.empty())
                emitTypeArgList(out, effective.templateArgs, qualifyNamespace, atGlobalScope);
            return;
        }
    }
    emitType(out, type, qualifyNamespace, atGlobalScope);
}

void SlangTypeEmitter::emitType(MString& out, const TypeRef& type, const MStringView qualifyNamespace, const b8 atGlobalScope)const{
    const MStringView baseName = m_symbols.resolveBaseTypeName(type.name);

    if(baseName == "Array" && type.templateArgs.size() >= 2u){
        if(type.templateArgs[0].type)
            emitType(out, *type.templateArgs[0].type, qualifyNamespace, atGlobalScope);
        out.push_back('[');
        u64 count = 0u;
        if(type.templateArgs[1].constantExpr
            && !IsSimpleConstantExpr(*type.templateArgs[1].constantExpr)
            && TryEvaluateGpuHandleArrayExtent(type.templateArgs[1], m_symbols, count)){
            AppendUnsignedDecimal(out, static_cast<u32>(count));
            out.push_back('u');
        }
        else{
            emitTypeArg(out, type.templateArgs[1], qualifyNamespace, atGlobalScope);
        }
        out.push_back(']');
        return;
    }

    const GpuHandleKind::Enum handleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(handleKind != GpuHandleKind::None){
        const TypeRef* elemType = !type.templateArgs.empty() ? type.templateArgs[0].type : nullptr;
        const ParamPassingMode::Enum fieldOrLocalMode =
            BuiltinTypeSemantics::IsGpuWritableHandleKind(handleKind) ? ParamPassingMode::Mut : ParamPassingMode::In;
        emitGpuHandleType(out, handleKind, fieldOrLocalMode, elemType, qualifyNamespace);
        return;
    }

    if(baseName == "Optional" && type.templateArgs.size() == 1u && type.templateArgs[0].type){
        out.append("Optional<");
        emitType(out, *type.templateArgs[0].type, qualifyNamespace, atGlobalScope);
        out.push_back('>');
        return;
    }

    if(const MStringView slangBuiltin = SlangSemantics::MapBuiltinValueType(baseName); !slangBuiltin.empty()){
        out.append(slangBuiltin.data(), slangBuiltin.size());
        return;
    }

    if(const MStringView shaderType = FindShaderBuiltinTypeSlangName(baseName); !shaderType.empty()){
        out.append(shaderType.data(), shaderType.size());
        if(!type.templateArgs.empty())
            emitTypeArgList(out, type.templateArgs, qualifyNamespace, atGlobalScope);
        return;
    }

    if(m_symbols.hasTypeSymbol(type.name)){
        b8 isSlangExternType = false;
        MStringView slangExportName;
        if(const ClassDecl* cls = m_symbols.findClass(type.name)){
            isSlangExternType = cls->isSlangExtern;
            slangExportName = cls->slangExportName;
        }
        else if(const EnumDecl* e = m_symbols.findEnum(type.name)){
            isSlangExternType = e->isSlangExtern;
            slangExportName = e->slangExportName;
        }
        else if(const InterfaceDecl* iface = m_symbols.findInterface(type.name)){
            isSlangExternType = iface->isSlangExtern;
            slangExportName = iface->slangExportName;
        }
        else if(const TypeAliasDecl* alias = m_symbols.findTypeAlias(type.name)){
            isSlangExternType = alias->isSlangExtern;
            slangExportName = alias->slangExportName;
        }
        if(isSlangExternType){
            const MStringView emittedName = !slangExportName.empty() ? slangExportName : type.name;
            out.append(emittedName.data(), emittedName.size());
            if(!type.templateArgs.empty())
                emitTypeArgList(out, type.templateArgs, qualifyNamespace, atGlobalScope);
            return;
        }
        if(!qualifyNamespace.empty() || atGlobalScope){
            const MStringView typeNs = m_symbols.findTypeNamespace(type.name);
            const MStringView nsPrefix = !typeNs.empty() ? typeNs : qualifyNamespace;
            if(!nsPrefix.empty()){
                out.append(nsPrefix.data(), nsPrefix.size());
                out.append("::");
            }
        }
    }

    out.append(type.name.data(), type.name.size());
    if(!type.templateArgs.empty())
        emitTypeArgList(out, type.templateArgs, qualifyNamespace, atGlobalScope);
}

void SlangTypeEmitter::emitTypeArg(MString& out, const TypeArg& arg, const MStringView qualifyNamespace, const b8 atGlobalScope)const{
    if(arg.type)
        emitType(out, *arg.type, qualifyNamespace, atGlobalScope);
    else if(arg.constantExpr)
        emitConstantExpr(out, *arg.constantExpr, qualifyNamespace, atGlobalScope);
}

void SlangTypeEmitter::emitTypeArgList(MString& out, const Span<const TypeArg> args, const MStringView qualifyNamespace, const b8 atGlobalScope)const{
    if(args.empty())
        return;
    out.push_back('<');
    for(usize i = 0u; i < args.size(); ++i){
        if(i > 0u)
            out.append(", ");
        emitTypeArg(out, args[i], qualifyNamespace, atGlobalScope);
    }
    out.push_back('>');
}

void SlangTypeEmitter::emitTemplateParams(MString& out, const Span<const TemplateParamDecl> params)const{
    if(params.empty())
        return;
    out.push_back('<');
    for(usize i = 0u; i < params.size(); ++i){
        if(i > 0u)
            out.append(", ");
        const TemplateParamDecl& tp = params[i];
        if(tp.constValueType){
            out.append("let ");
            out.append(tp.name.data(), tp.name.size());
            out.append(" : ");
            emitType(out, *tp.constValueType);
        }
        else{
            out.append(tp.name.data(), tp.name.size());
            if(tp.interfaceBounds.size() == 1u && tp.interfaceBounds[0]){
                out.append(" : ");
                emitType(out, *tp.interfaceBounds[0]);
            }
        }
    }
    out.push_back('>');
}

void SlangTypeEmitter::emitTemplateWhereClauses(MString& out, const Span<const TemplateParamDecl> params)const{
    for(const TemplateParamDecl& tp : params){
        if(tp.constValueType || tp.interfaceBounds.size() < 2u)
            continue;
        for(const TypeRef* bound : tp.interfaceBounds){
            if(!bound)
                continue;
            out.append(" where ");
            out.append(tp.name.data(), tp.name.size());
            out.append(" : ");
            emitType(out, *bound);
        }
    }
}

void SlangTypeEmitter::emitShaderFieldOrParamQualifiers(MString& out, const u8 interpMask, const b8 isRowMajor)const{
    if((interpMask & ShaderInterpolationFlags::NoInterpolation) != 0u)
        out.append("nointerpolation ");
    if((interpMask & ShaderInterpolationFlags::NoPerspective) != 0u)
        out.append("noperspective ");
    if((interpMask & ShaderInterpolationFlags::Centroid) != 0u)
        out.append("centroid ");
    if((interpMask & ShaderInterpolationFlags::Sample) != 0u)
        out.append("sample ");
    if(isRowMajor)
        out.append("row_major ");
}

void SlangTypeEmitter::emitParamList(MString& out, const Span<const ParamDecl> params, const MStringView qualifyNamespace)const{
    out.push_back('(');
    for(usize i = 0u; i < params.size(); ++i){
        if(i > 0u)
            out.append(", ");
        const ParamDecl& p = params[i];
        const MStringView paramBase = p.type ? m_symbols.resolveBaseTypeName(p.type->name) : MStringView{};
        if((paramBase == "OutputVertices" || paramBase == "OutputIndices" || paramBase == "OutputPrimitives")
            && p.type && p.type->templateArgs.size() >= 2u && p.type->templateArgs[0].type){
            out.append(paramBase == "OutputVertices" ? "out vertices " : (paramBase == "OutputIndices" ? "out indices " : "out primitives "));
            emitType(out, *p.type->templateArgs[0].type, qualifyNamespace);
            if(!p.name.empty()){
                out.push_back(' ');
                out.append(p.name.data(), p.name.size());
            }
            out.push_back('[');
            emitTypeArg(out, p.type->templateArgs[1], qualifyNamespace);
            out.push_back(']');
            continue;
        }
        const GpuHandleKind::Enum handleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(paramBase);
        if(handleKind != GpuHandleKind::None){
            const TypeRef* elemType = (p.type && !p.type->templateArgs.empty()) ? p.type->templateArgs[0].type : nullptr;
            out.append((p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out) ? "inout " : "in ");
            emitGpuHandleType(out, handleKind, p.mode, elemType, qualifyNamespace, p.isGloballyCoherent);
            if(!p.name.empty()){
                out.push_back(' ');
                out.append(p.name.data(), p.name.size());
            }
            continue;
        }
        if(p.hasVkLocation){
            out.append("[[vk::location(");
            emitConstantToken(out, p.vkLocationText, qualifyNamespace);
            out.append(")]] ");
        }
        emitShaderFieldOrParamQualifiers(out, p.shaderInterpolationMask, p.isRowMajor);
        if(p.mode == ParamPassingMode::Mut || (p.mode == ParamPassingMode::Out && p.type && GpuPartitionAnalyzer::ContainsGpuHandleField(*p.type, m_symbols, false)))
            out.append("inout ");
        else if(p.mode == ParamPassingMode::Out)
            out.append("out ");
        else if(p.mode == ParamPassingMode::In)
            out.append("in ");
        if(p.isShaderPayload)
            out.append("payload ");
        if(p.type)
            emitTypeForAccess(out, *p.type, p.mode, p.isGloballyCoherent, qualifyNamespace);
        if(!p.name.empty()){
            out.push_back(' ');
            out.append(p.name.data(), p.name.size());
        }
        if(!p.shaderSemantic.empty()){
            out.append(" : ");
            out.append(p.shaderSemantic.data(), p.shaderSemantic.size());
        }
    }
    out.push_back(')');
}

void SlangTypeEmitter::emitTypeDefaultValue(MString& out, const TypeRef& type)const{
    const MStringView baseName = m_symbols.resolveBaseTypeName(type.name);
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(hk == GpuHandleKind::Span){
        out.append("{ 0xFFFFFFFFu, 0u, 0u }");
        return;
    }
    if(hk != GpuHandleKind::None){
        out.append("{ 0xFFFFFFFFu }");
        return;
    }
    if(baseName == "Optional"){
        out.append("none");
        return;
    }
    if(baseName == "Array"){
        if(type.templateArgs.size() >= 2u && type.templateArgs[0].type && GpuPartitionAnalyzer::ContainsGpuHandleField(*type.templateArgs[0].type, m_symbols, false)){
            u64 count = 0u;
            if(TryEvaluateGpuHandleArrayExtent(type.templateArgs[1], m_symbols, count)){
                out.append("{ ");
                for(u64 i = 0u; i < count; ++i){
                    if(i > 0u)
                        out.append(", ");
                    emitTypeDefaultValue(out, *type.templateArgs[0].type);
                }
                out.append(" }");
                return;
            }
        }
        out.append("{}");
        return;
    }
    if(baseName == "b8"){
        out.append("false");
        return;
    }
    if(baseName == "f16"){
        out.append("0.0h");
        return;
    }
    if(baseName == "f32"){
        out.append("0.0f");
        return;
    }
    if(baseName == "f64"){
        out.append("0.0");
        return;
    }
    if(const MStringView scalar = SlangSemantics::MapScalarType(baseName); !scalar.empty()){
        out.push_back('0');
        return;
    }
    if(const MStringView vec = SlangSemantics::MapVectorType(baseName); !vec.empty()){
        out.append(vec.data(), vec.size());
        out.append("(0)");
        return;
    }
    if(const MStringView mat = SlangSemantics::MapMatrixType(baseName); !mat.empty()){
        out.append(mat.data(), mat.size());
        out.append("(0)");
        return;
    }
    if(m_symbols.findEnum(type.name)){
        out.append(type.name.data(), type.name.size());
        out.append("(0)");
        return;
    }
    if(const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(&type); unwrapped && unwrapped != &type){
        emitTypeDefaultValue(out, *unwrapped);
        return;
    }
    if(const ClassDecl* cls = m_symbols.findClass(baseName)){
        if(HasExplicitDefaultCtor(*cls) || HasSynthesizedDefaultCtor(*cls)){
            emitType(out, type);
            out.append("()");
            return;
        }
    }
    out.append("{}");
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


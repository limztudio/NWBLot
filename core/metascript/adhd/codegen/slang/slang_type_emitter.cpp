// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "slang_type_emitter.h"
#include "slang_expr_emitter.h"
#include "slang_semantics.h"
#include "../codegen_common.h"
#include "../../sema/const_eval.h"
#include "../../sema/gpu_partition_analyzer.h"
#include "../../sema/type_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_slang_type_emitter{

void AppendNumericToken(MString& out, const MStringView text){
    for(const MChar ch : text){
        if(ch != '\'')
            out.push_back(ch);
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 IsZeroLiteral(const Expr& expr, const SymbolTable& symbols)noexcept{
    switch(expr.kind){
    case ExprKind::IntegerLiteral:
    case ExprKind::BoolLiteral:{
        i64 value = 0;
        return TryEvaluateExprConstant(&expr, symbols, value) && value == 0;
    }
    case ExprKind::FloatLiteral:
    case ExprKind::DoubleLiteral:
    case ExprKind::HalfLiteral:{
        b8 sawZero = false;
        for(const MChar ch : expr.text){
            if(ch == 'e' || ch == 'E' || ch == 'f' || ch == 'F' || ch == 'h' || ch == 'H' || ch == 'd' || ch == 'D')
                break;
            if(ch == '0')
                sawZero = true;
            else if(ch != '.' && ch != '\'')
                return false;
        }
        return sawZero;
    }
    default:
        return false;
    }
}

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

const TypeArg* SlangTypeEmitter::findActiveTemplateArg(const MStringView name)const noexcept{
    if(name.empty())
        return nullptr;
    const usize count = m_activeTemplateParams.size() < m_activeTemplateArgs.size()
        ? m_activeTemplateParams.size()
        : m_activeTemplateArgs.size();
    for(usize i = 0u; i < count; ++i){
        if(m_activeTemplateParams[i].name == name)
            return &m_activeTemplateArgs[i];
    }
    return nullptr;
}

b8 SlangTypeEmitter::HasExplicitDefaultCtor(const ClassDecl& decl)noexcept{
    for(const MethodDecl* method : decl.methods){
        if(method && method->isConstructor && method->params.empty())
            return true;
    }
    return false;
}

b8 SlangTypeEmitter::HasSynthesizedDefaultCtor(const ClassDecl& decl, const SymbolTable& symbols)noexcept{
    if(HasExplicitDefaultCtor(decl))
        return false;
    if(HasGenericFieldDefaults(decl))
        return true;
    for(const FieldDecl* field : decl.fields){
        if(!field || field->isStatic || !field->type)
            continue;
        if(field->defaultExpr || field->hasCtorInit || field->resolvedConstructor)
            return true;
        const TypeRef* element = UnwrapArrayElementType(symbols, field->type);
        if(element && symbols.findClassForTypeRef(*element) && symbols.isSelfDefaultedType(*element, &decl))
            return true;
    }
    return false;
}

b8 SlangTypeEmitter::HasZeroFieldDefaults(const ClassDecl& decl, const SymbolTable& symbols)noexcept{
    if(decl.concreteBase || decl.fields.empty())
        return false;
    for(const MethodDecl* method : decl.methods){
        if(method && method->isConstructor)
            return false;
    }
    for(const FieldDecl* field : decl.fields){
        if(!field || field->isStatic)
            continue;
        if(!field->type || !field->type->templateArgs.empty() || field->hasCtorInit || field->resolvedConstructor || !field->defaultExpr)
            return false;
        const MStringView name = field->type->name;
        const Expr& expr = *field->defaultExpr;
        if(BuiltinTypeSemantics::IsScalarType(name)){
            if(!__hidden_adhd_slang_type_emitter::IsZeroLiteral(expr, symbols))
                return false;
            continue;
        }
        if(!FindBuiltinUnalignedVectorType(name) && !FindBuiltinSimdVectorType(name))
            return false;
        if(expr.kind != ExprKind::Call || !expr.lhs || expr.lhs->kind != ExprKind::Identifier || expr.lhs->text != name || expr.arguments.empty())
            return false;
        for(const Expr* arg : expr.arguments){
            if(!arg || !__hidden_adhd_slang_type_emitter::IsZeroLiteral(*arg, symbols))
                return false;
        }
    }
    return true;
}

b8 SlangTypeEmitter::NeedsDefaultFactory(const ClassDecl& decl, const SymbolTable& symbols)noexcept{
    return HasSynthesizedDefaultCtor(decl, symbols) && (HasGenericFieldDefaults(decl) || !HasZeroFieldDefaults(decl, symbols));
}

b8 SlangTypeEmitter::NeedsArrayFactory(const ClassDecl& decl, const SymbolTable& symbols)noexcept{
    if(decl.isExtern || !symbols.isSelfDefaultedType(decl.name))
        return false;
    if(!decl.templateParams.empty() || HasExplicitDefaultCtor(decl))
        return true;
    return HasSynthesizedDefaultCtor(decl, symbols) && !HasZeroFieldDefaults(decl, symbols);
}

MStringView SlangTypeEmitter::GpuHandleDefaultInitArgs(const GpuHandleKind::Enum hk)noexcept{
    if(hk == GpuHandleKind::Span)
        return "0xFFFFFFFFu, 0u, 0u";
    if(hk == GpuHandleKind::Ptr)
        return "0ull";
    return "0xFFFFFFFFu";
}

void SlangTypeEmitter::EmitGpuHandleDefaultInitializer(MString& out, const GpuHandleKind::Enum hk){
    out.append("{ ");
    const MStringView args = GpuHandleDefaultInitArgs(hk);
    out.append(args.data(), args.size());
    out.append(" }");
}

MString SlangTypeEmitter::FormatDispatchInterfaceHelperName(
    MetaArena& arena,
    const InterfaceDecl& iface,
    const MethodDecl& method,
    const SymbolTable& symbols,
    const DispatchInterfaceStatefulMode::Enum statefulMode
){
    u32 overloadIndex = 0u;
    u32 totalOverloads = 0u;
    const auto countOverloads = [&](const auto& self, const InterfaceDecl& cur, const u32 depth)noexcept -> void{
        if(depth > 16u)
            return;
        for(const MethodDecl* m : cur.methods){
            if(!m || m->name != method.name)
                continue;
            if(m == &method)
                overloadIndex = totalOverloads;
            ++totalOverloads;
        }
        for(const TypeRef* baseRef : cur.baseInterfaces){
            if(!baseRef)
                continue;
            if(const InterfaceDecl* baseIface = symbols.findInterface(symbols.resolveBaseTypeName(baseRef->name)))
                self(self, *baseIface, depth + 1u);
        }
    };
    countOverloads(countOverloads, iface, 0u);

    MString helper(arena);
    helper.append("__adhd_dispatch_");
    helper.append(iface.name.data(), iface.name.size());
    helper.push_back('_');
    helper.append(method.name.data(), method.name.size());
    if(totalOverloads > 1u){
        helper.push_back('_');
        AppendUnsignedDecimal(helper, overloadIndex);
    }
    if(statefulMode == DispatchInterfaceStatefulMode::ReadOnlyRaw)
        helper.append("_sro");
    else if(statefulMode == DispatchInterfaceStatefulMode::ReadWriteRawConst)
        helper.append("_srw_ro");
    else if(statefulMode == DispatchInterfaceStatefulMode::ReadWriteRawMut)
        helper.append("_srw_rw");
    return helper;
}

DispatchInterfaceStatefulMode::Enum SlangTypeEmitter::ResolveDispatchInterfaceStatefulMode(const Expr& expr, const SymbolTable& symbols)noexcept{
    if(!expr.isGpuDispatchInterfaceStateful)
        return DispatchInterfaceStatefulMode::Stateless;
    if(expr.lhs && expr.lhs->lhs && expr.lhs->lhs->arguments.size() >= 2u && expr.lhs->lhs->arguments[1]){
        const TypeRef* sbType = expr.lhs->lhs->arguments[1]->cachedTypeRef;
        if(sbType){
            const TypeRef* unw = symbols.unwrapTypeAlias(sbType);
            const MStringView baseName = symbols.resolveBaseTypeName(unw ? unw->name : sbType->name);
            if(BuiltinTypeSemantics::ClassifyGpuHandleType(baseName) == GpuHandleKind::RWRawBuffer)
                return expr.isGpuDispatchInterfaceMutable ? DispatchInterfaceStatefulMode::ReadWriteRawMut : DispatchInterfaceStatefulMode::ReadWriteRawConst;
        }
    }
    return DispatchInterfaceStatefulMode::ReadOnlyRaw;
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
        || kind == GpuHandleKind::RWTexture2DArray
        || kind == GpuHandleKind::RWTexture1D);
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
    case GpuHandleKind::Texture1D:
        out.append("__AdhdGpuTexture1D_");
        if(elemType)
            appendGpuHandleMangledSuffix(out, *elemType);
        return;
    case GpuHandleKind::RWTexture1D:
        out.append(isCoherent ? "__AdhdGpuRWTexture1DCoherent_" : "__AdhdGpuRWTexture1D_");
        if(elemType)
            appendGpuHandleMangledSuffix(out, *elemType);
        return;
    case GpuHandleKind::Texture2DMS:
        out.append("__AdhdGpuTexture2DMS_");
        if(elemType)
            appendGpuHandleMangledSuffix(out, *elemType);
        return;
    case GpuHandleKind::TextureCubeArray:
        out.append("__AdhdGpuTextureCubeArray_");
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
    case GpuHandleKind::Ptr:
        out.append(isWritable ? "__AdhdGpuPtrRW<" : "__AdhdGpuPtrRO<");
        if(elemType)
            emitType(out, *elemType, qualifyNamespace);
        out.push_back('>');
        return;
    default:
        return;
    }
}

void SlangTypeEmitter::emitNumericLiteral(MString& out, const Expr& expr)const{
    if(expr.kind == ExprKind::IntegerLiteral){
        AppendIntegerLiteral(out, expr.text, true);
        return;
    }
    __hidden_adhd_slang_type_emitter::AppendNumericToken(out, expr.text);
    if(expr.kind == ExprKind::DoubleLiteral)
        out.push_back('L');
}

void SlangTypeEmitter::emitConstantToken(MString& out, const MStringView text, const MStringView qualifyNamespace, const b8 atGlobalScope)const{
    if(const TypeArg* targ = findActiveTemplateArg(text)){
        const Span<const TemplateParamDecl> prevParams = m_activeTemplateParams;
        const Span<const TypeArg> prevArgs = m_activeTemplateArgs;
        clearActiveTemplateContext();
        if(targ->constantExpr)
            emitConstantExpr(out, *targ->constantExpr, qualifyNamespace, atGlobalScope, 14u, false);
        else if(targ->type)
            emitType(out, *targ->type, qualifyNamespace, atGlobalScope);
        setActiveTemplateContext(prevParams, prevArgs);
        return;
    }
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
    __hidden_adhd_slang_type_emitter::AppendNumericToken(out, text);
}

void SlangTypeEmitter::emitConstantExpr(
    MString& out,
    const Expr& expr,
    const MStringView qualifyNamespace,
    const b8 atGlobalScope,
    const u8 parentPrecedence,
    const b8 isRightChild
)const{
    struct Hooks{
        const SlangTypeEmitter& self;
        MStringView qualifyNamespace;
        b8 atGlobalScope;
        void emitIntOrFallback(MString& dst, const Expr& e)const{
            self.emitNumericLiteral(dst, e);
        }
        void emitToken(MString& dst, const MStringView token)const{
            self.emitConstantToken(dst, token, qualifyNamespace, atGlobalScope);
        }
        [[nodiscard]] b8 tryEmitScopeHead(MString& dst, const Expr& e)const{
            const MStringView head = e.scopeChain[0];
            if(e.scopeChain.size() >= 2u){
                const MStringView typeNs = self.m_symbols.findTypeNamespace(head);
                const b8 forceInjectedNs = !typeNs.empty() && typeNs != self.m_activeEmitNamespace && self.isInjectedNamespace(typeNs);
                if(atGlobalScope || !qualifyNamespace.empty() || forceInjectedNs){
                    const EnumDecl* enumDecl = self.m_symbols.findEnum(head);
                    const b8 isSlangExtern = enumDecl && enumDecl->isSlangExtern;
                    if(!isSlangExtern){
                        const MStringView nsPrefix = !typeNs.empty() ? typeNs : qualifyNamespace;
                        if(!nsPrefix.empty()){
                            dst.append(nsPrefix.data(), nsPrefix.size());
                            dst.append("::");
                        }
                    }
                    dst.append(head.data(), head.size());
                }
                else{
                    self.emitConstantToken(dst, head, qualifyNamespace, atGlobalScope);
                }
            }
            else{
                self.emitConstantToken(dst, head, qualifyNamespace, atGlobalScope);
            }
            return true;
        }
        [[nodiscard]] b8 emitCastBegin(MString& dst, const Expr& e)const{
            if(!e.targetType)
                return false;
            self.emitType(dst, *e.targetType, qualifyNamespace, atGlobalScope);
            dst.push_back('(');
            return true;
        }
    };
    EmitConstantExprCommon(out, expr, m_symbols, parentPrecedence, isRightChild, Hooks{ *this, qualifyNamespace, atGlobalScope });
}

void SlangTypeEmitter::emitType(MString& out, const TypeRef& type, const MStringView qualifyNamespace, const b8 atGlobalScope)const{
    if(const TypeArg* targ = findActiveTemplateArg(type.name); targ && targ->type){
        const Span<const TemplateParamDecl> prevParams = m_activeTemplateParams;
        const Span<const TypeArg> prevArgs = m_activeTemplateArgs;
        clearActiveTemplateContext();
        emitType(out, *targ->type, qualifyNamespace, atGlobalScope);
        setActiveTemplateContext(prevParams, prevArgs);
        return;
    }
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
            BuiltinTypeSemantics::IsGpuWritableHandleKind(handleKind) ? ParamPassingMode::Mut : ParamPassingMode::Const;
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
        m_helpers.useBuiltinType(slangBuiltin);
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
        const MStringView typeNs = m_symbols.findTypeNamespace(type.name);
        const b8 forceInjectedNs = !typeNs.empty() && typeNs != m_activeEmitNamespace && isInjectedNamespace(typeNs);
        if(!qualifyNamespace.empty() || atGlobalScope || forceInjectedNs){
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

void SlangTypeEmitter::emitTypeForAccess(
    MString& out,
    const TypeRef& type,
    const ParamPassingMode::Enum mode,
    const b8 isGloballyCoherent,
    const MStringView qualifyNamespace,
    const b8 atGlobalScope
)const{
    if(const TypeArg* targ = findActiveTemplateArg(type.name); targ && targ->type){
        const Span<const TemplateParamDecl> prevParams = m_activeTemplateParams;
        const Span<const TypeArg> prevArgs = m_activeTemplateArgs;
        clearActiveTemplateContext();
        emitTypeForAccess(out, *targ->type, mode, isGloballyCoherent, qualifyNamespace, atGlobalScope);
        setActiveTemplateContext(prevParams, prevArgs);
        return;
    }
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
        const TypeRef* elemUnw = m_symbols.unwrapTypeAlias(effective.templateArgs[0].type);
        const MStringView elemBase = m_symbols.resolveBaseTypeName(elemUnw ? elemUnw->name : effective.templateArgs[0].type->name);
        if(isGloballyCoherent && (elemBase == "RWStructuredBuffer"
            || elemBase == "RWByteAddressBuffer"
            || elemBase == "RWTexture2D"
            || elemBase == "RWTexture3D"
            || elemBase == "RWTexture2DArray"
            || elemBase == "RWTexture1D")){
            out.append("globallycoherent ");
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
            cls && (!cls->isExtern || cls->isSlangStruct) && !cls->isGpuPipeline && GpuPartitionAnalyzer::ContainsGpuHandleField(effective, m_symbols, true)){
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
    if(isGloballyCoherent && (baseName == "RWStructuredBuffer"
        || baseName == "RWByteAddressBuffer"
        || baseName == "RWTexture2D"
        || baseName == "RWTexture3D"
        || baseName == "RWTexture2DArray"
        || baseName == "RWTexture1D")){
        out.append("globallycoherent ");
    }
    emitType(out, type, qualifyNamespace, atGlobalScope);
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

void SlangTypeEmitter::emitTemplateParams(
    MString& out,
    const Span<const TemplateParamDecl> params,
    const MStringView extraParams,
    const MStringView qualifyNamespace,
    const b8 atGlobalScope
)const{
    if(params.empty() && extraParams.empty())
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
            emitType(out, *tp.constValueType, qualifyNamespace, atGlobalScope);
        }
        else{
            out.append(tp.name.data(), tp.name.size());
            if(tp.interfaceBounds.size() == 1u && tp.interfaceBounds[0]){
                out.append(" : ");
                emitType(out, *tp.interfaceBounds[0], qualifyNamespace, atGlobalScope);
            }
        }
    }
    if(!extraParams.empty()){
        if(!params.empty())
            out.append(", ");
        out.append(extraParams.data(), extraParams.size());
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

void SlangTypeEmitter::emitParamList(MString& out, const Span<const ParamDecl> params, const MStringView qualifyNamespace, const b8 atGlobalScope)const{
    out.push_back('(');
    b8 needComma = false;
    appendParams(out, needComma, params, qualifyNamespace, atGlobalScope);
    out.push_back(')');
}

void SlangTypeEmitter::appendParams(MString& out, b8& needComma, const Span<const ParamDecl> params, const MStringView qualifyNamespace, const b8 atGlobalScope)const{
    for(const ParamDecl& p : params){
        if(needComma)
            out.append(", ");
        needComma = true;
        const TypeRef* pUnw = p.type ? m_symbols.unwrapTypeAlias(p.type) : nullptr;
        const TypeRef* pEff = pUnw ? pUnw : p.type;
        const MStringView paramBase = pEff ? m_symbols.resolveBaseTypeName(pEff->name) : MStringView{};
        const b8 meshOutput = paramBase == "OutputVertices" || paramBase == "OutputIndices" || paramBase == "OutputPrimitives";
        const b8 geometryInput = p.geometryInputPrimitive != GeometryInputPrimitiveKind::None && paramBase == "Array";
        if((meshOutput || geometryInput) && pEff && pEff->templateArgs.size() >= 2u && pEff->templateArgs[0].type){
            if(meshOutput)
                out.append(paramBase == "OutputVertices" ? "out vertices " : (paramBase == "OutputIndices" ? "out indices " : "out primitives "));
            else{
                switch(p.geometryInputPrimitive){
                case GeometryInputPrimitiveKind::Point:       out.append("point in "); break;
                case GeometryInputPrimitiveKind::Line:        out.append("line in "); break;
                case GeometryInputPrimitiveKind::Triangle:    out.append("triangle in "); break;
                case GeometryInputPrimitiveKind::LineAdj:     out.append("lineadj in "); break;
                case GeometryInputPrimitiveKind::TriangleAdj: out.append("triangleadj in "); break;
                default: break;
                }
            }
            emitType(out, *pEff->templateArgs[0].type, qualifyNamespace, atGlobalScope);
            if(!p.name.empty()){
                out.push_back(' ');
                out.append(p.name.data(), p.name.size());
            }
            out.push_back('[');
            emitTypeArg(out, pEff->templateArgs[1], qualifyNamespace, atGlobalScope);
            out.push_back(']');
            continue;
        }
        const GpuHandleKind::Enum handleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(paramBase);
        if(handleKind != GpuHandleKind::None){
            const TypeRef* elemType = (pEff && !pEff->templateArgs.empty()) ? pEff->templateArgs[0].type : nullptr;
            out.append((p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out) ? "inout " : "in ");
            emitGpuHandleType(out, handleKind, p.mode, elemType, qualifyNamespace, p.isGloballyCoherent);
            if(!p.name.empty()){
                out.push_back(' ');
                out.append(p.name.data(), p.name.size());
            }
            continue;
        }
        emitShaderFieldOrParamQualifiers(out, p.shaderInterpolationMask);
        const b8 arrayReference = paramBase == "Array" && !p.isShaderPayload && p.shaderSemantic.empty() && p.shaderInterpolationMask == 0u;
        if(arrayReference && p.mode == ParamPassingMode::Mut)
            out.append("__ref ");
        else if(arrayReference && p.mode == ParamPassingMode::Const)
            out.append("__constref ");
        else if(p.mode == ParamPassingMode::Mut || (p.mode == ParamPassingMode::Out && p.type && GpuPartitionAnalyzer::ContainsGpuHandleField(*p.type, m_symbols, false)))
            out.append("inout ");
        else if(p.mode == ParamPassingMode::Out)
            out.append("out ");
        else if(p.mode == ParamPassingMode::Const)
            out.append("in ");
        if(p.isShaderPayload)
            out.append("payload ");
        if(p.type)
            emitTypeForAccess(out, *p.type, p.mode, p.isGloballyCoherent, qualifyNamespace, atGlobalScope);
        if(!p.name.empty()){
            out.push_back(' ');
            out.append(p.name.data(), p.name.size());
        }
        if(!p.shaderSemantic.empty()){
            out.append(" : ");
            out.append(p.shaderSemantic.data(), p.shaderSemantic.size());
        }
    }
}

void SlangTypeEmitter::emitShaderFieldOrParamQualifiers(MString& out, const u8 interpMask)const{
    if((interpMask & (ShaderInterpolationFlags::NoInterpolation | ShaderInterpolationFlags::DeducedNoInterpolation)) != 0u)
        out.append("nointerpolation ");
    if((interpMask & ShaderInterpolationFlags::NoPerspective) != 0u)
        out.append("noperspective ");
    if((interpMask & ShaderInterpolationFlags::Centroid) != 0u)
        out.append("centroid ");
    if((interpMask & ShaderInterpolationFlags::Sample) != 0u)
        out.append("sample ");
    if((interpMask & ShaderInterpolationFlags::PerPrimitive) != 0u)
        out.append("perprimitive ");
}

b8 SlangTypeEmitter::HasGenericFieldDefaults(const ClassDecl& decl)noexcept{
    if(decl.isExtern || decl.templateParams.empty())
        return false;
    for(const FieldDecl* field : decl.fields){
        if(field && !field->isStatic && !field->defaultExpr && !field->hasCtorInit && field->type)
            return true;
    }
    return false;
}

void SlangTypeEmitter::appendGenericFieldDefaults(MString& out, b8& needComma, const TypeRef& type)const{
    const TypeRef* eff = m_symbols.unwrapTypeAlias(&type);
    const ClassDecl* cls = eff && !eff->templateArgs.empty() ? m_symbols.findClassForTypeRef(*eff) : nullptr;
    if(!cls || !HasGenericFieldDefaults(*cls))
        return;
    if(needComma)
        out.append(", ");
    out.append("{ ");
    b8 any = false;
    for(const FieldDecl* field : cls->fields){
        if(!field || field->isStatic || field->defaultExpr || field->hasCtorInit || !field->type)
            continue;
        if(any)
            out.append(", ");
        const TypeRef* concrete = m_symbols.substituteTypeParams(field->type, cls->templateParams, eff);
        emitTypeDefaultValue(out, *concrete);
        any = true;
    }
    out.append(" }");
    needComma = true;
}

void SlangTypeEmitter::emitTypeDefaultValue(MString& out, const TypeRef& type)const{
    if(const TypeArg* targ = findActiveTemplateArg(type.name); targ && targ->type){
        const Span<const TemplateParamDecl> prevParams = m_activeTemplateParams;
        const Span<const TypeArg> prevArgs = m_activeTemplateArgs;
        clearActiveTemplateContext();
        emitTypeDefaultValue(out, *targ->type);
        setActiveTemplateContext(prevParams, prevArgs);
        return;
    }
    const TypeRef* unw = m_symbols.unwrapTypeAlias(&type);
    const TypeRef& eff = unw ? *unw : type;
    const MStringView baseName = m_symbols.resolveBaseTypeName(eff.name);
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(hk != GpuHandleKind::None){
        EmitGpuHandleDefaultInitializer(out, hk);
        return;
    }
    if(baseName == "Optional"){
        out.append("none");
        return;
    }
    if(baseName == "Array"){
        const TypeRef* leaf = UnwrapArrayElementType(m_symbols, &eff);
        const ClassDecl* cls = leaf ? m_symbols.findClassForTypeRef(*leaf) : nullptr;
        if(cls && NeedsArrayFactory(*cls, m_symbols)){
            MVector<const TypeArg*> extents(m_symbols.arena());
            const TypeRef* arrayType = &eff;
            while(arrayType && arrayType->name == "Array" && arrayType->templateArgs.size() == 2u){
                extents.push_back(&arrayType->templateArgs[1]);
                arrayType = m_symbols.unwrapTypeAlias(arrayType->templateArgs[0].type);
            }
            emitType(out, *leaf);
            out.append("::__adhd_default_array");
            AppendUnsignedDecimal(out, extents.size());
            out.push_back('<');
            for(usize i = 0u; i < extents.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                emitTypeArg(out, *extents[extents.size() - 1u - i]);
            }
            out.append(">(");
            b8 comma = false;
            if(!cls->templateParams.empty())
                emitTypeDefaultValue(out, *leaf);
            else
                SlangKernelSemantics::AppendArgs(SlangKernelSemantics::CallableMask(m_symbols.findClassConstructor(*cls, 0u)), out, comma);
            out.push_back(')');
            return;
        }
        if(eff.templateArgs.size() >= 2u && eff.templateArgs[0].type && GpuPartitionAnalyzer::ContainsGpuHandleField(*eff.templateArgs[0].type, m_symbols, false)){
            u64 count = 0u;
            if(TryEvaluateGpuHandleArrayExtent(eff.templateArgs[1], m_symbols, count)){
                out.append("{ ");
                for(u64 i = 0u; i < count; ++i){
                    if(i > 0u)
                        out.append(", ");
                    emitTypeDefaultValue(out, *eff.templateArgs[0].type);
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
        m_helpers.useBuiltinType(vec);
        out.append(vec.data(), vec.size());
        if(const BuiltinSimdVectorInfo* simdInfo = FindBuiltinSimdVectorType(baseName); simdInfo && simdInfo->isMixed)
            out.append("()");
        else
            out.append("(0)");
        return;
    }
    if(const MStringView mat = SlangSemantics::MapMatrixType(baseName); !mat.empty()){
        out.append(mat.data(), mat.size());
        out.append("(0)");
        return;
    }
    if(m_symbols.findEnum(type.name)){
        emitType(out, type);
        out.append("(0)");
        return;
    }
    if(const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(&type); unwrapped && unwrapped != &type){
        emitTypeDefaultValue(out, *unwrapped);
        return;
    }
    if(const ClassDecl* cls = m_symbols.findClass(baseName)){
        if(HasExplicitDefaultCtor(*cls)){
            b8 needComma = false;
            emitType(out, type);
            out.push_back('(');
            SlangKernelSemantics::AppendArgs(SlangKernelSemantics::CallableMask(m_symbols.findClassConstructor(*cls, 0u)), out, needComma);
            appendGenericFieldDefaults(out, needComma, eff);
            out.push_back(')');
            return;
        }
        if(NeedsDefaultFactory(*cls, m_symbols)){
            b8 needComma = false;
            emitType(out, type);
            out.append("::__adhd_default(");
            appendGenericFieldDefaults(out, needComma, eff);
            out.push_back(')');
            return;
        }
    }
    out.append("{}");
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


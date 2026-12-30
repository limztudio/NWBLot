// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "layout_optimizer.h"
#include "template_instantiation_collector.h"
#include "type_comparator.h"
#include "type_layout_analyzer.h"

#include <global/algorithm.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_layout_optimizer{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 FieldPrecedes(const FieldDecl& lhs, const FieldDecl& rhs)noexcept{
    if(lhs.resolvedAlign != rhs.resolvedAlign)
        return lhs.resolvedAlign > rhs.resolvedAlign;
    if(lhs.resolvedSize != rhs.resolvedSize)
        return lhs.resolvedSize > rhs.resolvedSize;
    return lhs.originalIndex < rhs.originalIndex;
}

[[nodiscard]] b8 IsInlineValueGenericType(const MStringView name)noexcept{
    if(const BuiltinGenericTypeInfo* info = FindBuiltinGenericType(name))
        return info->byteSize == 0u;
    return false;
}

[[nodiscard]] b8 TypeReferencesClassByValue(const TypeRef& type, const MStringView targetClassName, const SymbolTable& symbols, const u32 depth = 0u)noexcept{
    if(depth > 16u || type.refMode != ParamPassingMode::None)
        return false;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&type);
    if(!unwrapped || unwrapped->refMode != ParamPassingMode::None || unwrapped->isFuncType)
        return false;
    const MStringView name = unwrapped->name;
    if(name == targetClassName)
        return true;
    if(IsInlineValueGenericType(name)){
        for(const TypeArg& targ : unwrapped->templateArgs){
            if(targ.type && TypeReferencesClassByValue(*targ.type, targetClassName, symbols, depth + 1u))
                return true;
        }
        return false;
    }
    if(const ClassDecl* subCls = symbols.findClass(name)){
        for(const FieldDecl* subField : subCls->fields){
            if(!subField || !subField->type)
                continue;
            const TypeRef* subFieldType = symbols.substituteTypeParams(subField->type, subCls->templateParams, unwrapped);
            if(subFieldType && TypeReferencesClassByValue(*subFieldType, targetClassName, symbols, depth + 1u))
                return true;
        }
    }
    return false;
}

[[nodiscard]] Expected<void, MStringView> ValidateSerializableType(const TypeRef& type, const SymbolTable& symbols, const u32 depth)noexcept{
    if(depth >= 16u)
        return {};

    if(type.refMode != ParamPassingMode::None){
        return MakeUnexpected(MStringView("'[serialize]' class cannot contain non-transient 'const'/'mut' reference members"));
    }

    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&type);
    if(!unwrapped)
        return {};

    if(unwrapped->refMode != ParamPassingMode::None){
        return MakeUnexpected(MStringView("'[serialize]' class cannot contain non-transient 'const'/'mut' reference members"));
    }

    if(unwrapped->isFuncType){
        return MakeUnexpected(MStringView("'[serialize]' class cannot contain non-transient dynamic heap, view, or callable members; mark with '[transient]' or use fixed-size types"));
    }

    const MStringView name = unwrapped->name;
    if(IsNonSerializableBuiltinType(name)){
        return MakeUnexpected(MStringView("'[serialize]' class cannot contain non-transient dynamic heap, view, or atomic members; mark with '[transient]' or use fixed-size types"));
    }

    if(IsInlineValueGenericType(name)){
        for(const TypeArg& targ : unwrapped->templateArgs){
            if(targ.type){
                if(const auto nested = ValidateSerializableType(*targ.type, symbols, depth + 1u); !nested)
                    return nested;
            }
        }
        return {};
    }

    if(const ClassDecl* subCls = symbols.findClass(name)){
        if(subCls->isExtern && subCls->isBinarySerializable)
            return {};
        if(symbols.hasPolymorphicInterface(*subCls)){
            return MakeUnexpected(MStringView("'[serialize]' class cannot contain non-transient polymorphic class members implementing an interface"));
        }
        for(const FieldDecl* subField : subCls->fields){
            if(subField && !subField->isTransient && subField->type){
                const TypeRef* subFieldType = symbols.substituteTypeParams(subField->type, subCls->templateParams, unwrapped);
                if(subFieldType){
                    if(const auto nested = ValidateSerializableType(*subFieldType, symbols, depth + 1u); !nested)
                        return nested;
                }
            }
        }
    }

    return {};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void LayoutOptimizer::SortAndPackFields(const b8 keepFieldOrder, const b8 packSerialize, const usize minimumAlignment, const usize headerPointerCount, MVector<FieldDecl*>& orderedFields, usize& outTotalSize, usize& outTotalAlign)noexcept{
    if(!keepFieldOrder){
        for(usize i = 1u; i < orderedFields.size(); ++i){
            FieldDecl* key = orderedFields[i];
            usize j = i;
            while(j > 0u){
                const FieldDecl* prev = orderedFields[j - 1u];
                if(!__hidden_adhd_layout_optimizer::FieldPrecedes(*key, *prev))
                    break;
                orderedFields[j] = orderedFields[j - 1u];
                --j;
            }
            orderedFields[j] = key;
        }
    }
    else{
        for(usize i = 1u; i < orderedFields.size(); ++i){
            FieldDecl* key = orderedFields[i];
            usize j = i;
            while(j > 0u && orderedFields[j - 1u]->originalIndex > key->originalIndex){
                orderedFields[j] = orderedFields[j - 1u];
                --j;
            }
            orderedFields[j] = key;
        }
    }

    usize currentOffset = headerPointerCount * 8u;
    usize maxAlign = packSerialize ? 1u : (headerPointerCount > 0u ? 8u : 1u);
    maxAlign = Max(maxAlign, minimumAlignment);
    for(FieldDecl* field : orderedFields){
        const usize align = field->resolvedAlign;
        if(align > maxAlign)
            maxAlign = align;
        currentOffset = ::AlignUp(currentOffset, align);
        field->resolvedOffset = currentOffset;
        currentOffset += field->resolvedSize;
    }

    outTotalAlign = maxAlign;
    outTotalSize = currentOffset == 0u ? maxAlign : ::AlignUp(currentOffset, maxAlign);
}

b8 LayoutOptimizer::optimizeTranslationUnit(TranslationUnit& unit, MVector<ParseError>& errors){
    m_unit = &unit;
    const TypeLayoutAnalyzer analyzer(m_symbols);

    struct ClassLayoutMeta final{
        b8 hasPolyBase = false;
        b8 packSerialize = false;
        b8 keepFieldOrder = false;
    };

    MVector<ClassLayoutMeta> classMeta(m_arena);
    classMeta.resize(unit.classes.size());

    b8 ok = true;
    for(usize ci = 0u; ci < unit.classes.size(); ++ci){
        ClassDecl& classDecl = *unit.classes[ci];
        ClassLayoutMeta& meta = classMeta[ci];
        meta.hasPolyBase = m_symbols.hasPolymorphicBase(classDecl);
        if(!classDecl.isExtern){
            meta.packSerialize = classDecl.isSerialize && !classDecl.recordAlignment && analyzer.shouldPackSerializeClass(classDecl.fields);
            meta.keepFieldOrder = classDecl.isGpuReachableInDefiningFile || analyzer.requiresDeclarationFieldOrder(classDecl, Span<const FieldDecl* const>(classDecl.fields.data(), classDecl.fields.size()));
        }
        if(!validateAndInitClassLayout(meta.hasPolyBase, meta.packSerialize, meta.keepFieldOrder, classDecl, errors))
            ok = false;
    }
    if(!ok)
        return false;

    auto recomputeAllClassLayouts = [&]() -> b8{
        b8 changed = false;
        for(usize ci = 0u; ci < unit.classes.size(); ++ci){
            ClassDecl& classDecl = *unit.classes[ci];
            if(classDecl.isExtern && classDecl.hasExplicitLayout)
                continue;
            const usize prevSize = classDecl.totalSize;
            const usize prevAlign = classDecl.totalAlign;
            const b8 prevArena = classDecl.needsClassArena;
            recomputeClassLayout(classDecl, classMeta[ci].hasPolyBase, classMeta[ci].packSerialize, classMeta[ci].keepFieldOrder);
            if(classDecl.totalSize != prevSize || classDecl.totalAlign != prevAlign || classDecl.needsClassArena != prevArena)
                changed = true;
        }
        return changed;
    };

    for(usize iter = 0u; iter < unit.classes.size(); ++iter){
        if(!recomputeAllClassLayouts())
            break;
    }

    TemplateInstantiationCollector(m_arena, m_symbols, *this).collectAllTemplateInstantiations(unit);

    MVector<ClassLayoutMeta> instMeta(m_arena);
    instMeta.resize(unit.templateInstantiations.size());
    for(usize ii = 0u; ii < unit.templateInstantiations.size(); ++ii){
        const ClassTemplateInstantiation* inst = unit.templateInstantiations[ii];
        if(!inst || !inst->templateDecl)
            continue;
        const ClassDecl& tmpl = *inst->templateDecl;
        if(tmpl.isSerialize){
            for(const FieldDecl* clonedField : inst->orderedFields){
                if(!clonedField || clonedField->isTransient || !clonedField->type)
                    continue;
                const auto serializable = __hidden_adhd_layout_optimizer::ValidateSerializableType(*clonedField->type, m_symbols, 0u);
                if(!serializable){
                    ReportAdhdDiagnostic(m_arena, errors, clonedField->span, serializable.error());
                    return false;
                }
            }
        }
        ClassLayoutMeta& meta = instMeta[ii];
        meta.hasPolyBase = m_symbols.hasPolymorphicBase(tmpl);
        meta.packSerialize = tmpl.isSerialize && !tmpl.recordAlignment && analyzer.shouldPackSerializeClass(Span<const FieldDecl* const>(inst->orderedFields.data(), inst->orderedFields.size()));
        meta.keepFieldOrder = tmpl.isGpuReachableInDefiningFile || analyzer.requiresDeclarationFieldOrder(tmpl, Span<const FieldDecl* const>(inst->orderedFields.data(), inst->orderedFields.size()));
    }

    const usize maxPostPasses = unit.classes.size() + unit.templateInstantiations.size() + 1u;
    for(usize iter = 0u; iter < maxPostPasses; ++iter){
        b8 changed = false;
        for(usize ii = 0u; ii < unit.templateInstantiations.size(); ++ii){
            ClassTemplateInstantiation* inst = unit.templateInstantiations[ii];
            if(!inst || !inst->templateDecl)
                continue;
            const usize prevSize = inst->totalSize;
            const usize prevAlign = inst->totalAlign;
            const b8 prevArena = inst->needsClassArena;
            for(FieldDecl* clonedField : inst->orderedFields){
                if(clonedField && clonedField->type)
                    markFieldArenaUsage(*clonedField->type, *inst->templateDecl, *clonedField, inst->needsClassArena);
            }
            const b8 hasMotherArenaPointer = inst->templateDecl->canBorrowMotherArena() && inst->needsClassArena;
            finalizeClassFieldLayouts(*inst->templateDecl, instMeta[ii].hasPolyBase, hasMotherArenaPointer, instMeta[ii].packSerialize, instMeta[ii].keepFieldOrder, inst->orderedFields, inst->totalSize, inst->totalAlign);
            if(inst->totalSize != prevSize || inst->totalAlign != prevAlign || inst->needsClassArena != prevArena)
                changed = true;
        }
        if(recomputeAllClassLayouts())
            changed = true;
        if(!changed)
            break;
    }

    for(const ClassDecl* decl : unit.classes){
        if(!decl->recordAlignment || decl->isImported || decl->isExtern || decl->isSerialize || !decl->templateParams.empty() || decl->needsClassArena)
            continue;
        usize naturalAlign = 1u;
        b8 wouldReorder = false;
        const FieldDecl* prev = nullptr;
        for(const FieldDecl* field : decl->orderedFields){
            naturalAlign = Max(naturalAlign, field->resolvedAlign);
            if(prev && __hidden_adhd_layout_optimizer::FieldPrecedes(*field, *prev))
                wouldReorder = true;
            prev = field;
        }
        if(decl->recordAlignment != naturalAlign)
            continue;
        const Span<const FieldDecl* const> fields(decl->fields.data(), decl->fields.size());
        if(wouldReorder && !decl->isGpuReachableInDefiningFile && !analyzer.requiresDeclarationFieldOrder(*decl, fields, true))
            continue;
        ReportAdhdDiagnostic(m_arena, errors, decl->span, "'[align(...)]' is redundant when natural alignment and field order already match");
        ok = false;
    }
    return ok;
}

void LayoutOptimizer::resolveTypeSizeAndAlign(const TypeRef& type, const u32 depth, usize& outSize, usize& outAlign)const noexcept{
    if(depth > 16u || m_symbols.resolveRefMode(&type) != ParamPassingMode::None){
        outSize = 8u;
        outAlign = 8u;
        return;
    }

    if(type.isFuncType){
        outSize = (type.funcCaptureBytes == 0u) ? 8u : (type.funcCaptureBytes + 8u);
        outAlign = 8u;
        return;
    }

    const MStringView name = type.name;

    if(const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(&type)){
        if(unwrapped != &type){
            resolveTypeSizeAndAlign(*unwrapped, depth + 1u, outSize, outAlign);
            return;
        }
    }

    if(const EnumDecl* enumDecl = m_symbols.findEnum(name)){
        outSize = enumDecl->underlyingSize;
        outAlign = enumDecl->underlyingAlign;
        return;
    }

    if(const ClassDecl* classDecl = m_symbols.findClass(name)){
        if(classDecl->hasExplicitLayout){
            outSize = classDecl->totalSize;
            outAlign = classDecl->totalAlign;
            return;
        }
        if(!type.templateArgs.empty()){
            const TranslationUnit& tu = m_unit ? *m_unit : m_symbols.translationUnit();
            for(const ClassTemplateInstantiation* inst : tu.templateInstantiations){
                if(inst && inst->templateDecl == classDecl && TypeComparator(m_symbols).areTemplateArgListsEqual(inst->templateArgs, type.templateArgs)){
                    outSize = inst->totalSize;
                    outAlign = inst->totalAlign;
                    return;
                }
            }
        }
        outSize = classDecl->totalSize;
        outAlign = classDecl->totalAlign;
        return;
    }

    if(!m_symbols.hasTypeSymbol(name)){
        if(FindBuiltinFixedLayout(name, outSize, outAlign))
            return;

        if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(name)){
            const auto resolveInner = [&](const TypeRef& innerType, const u32 innerDepth, usize& innerSize, usize& innerAlign)noexcept{
                resolveTypeSizeAndAlign(innerType, innerDepth, innerSize, innerAlign);
            };
            const auto parseCount = [&](const TypeArg& countArg)noexcept -> usize{
                return ParseUnsignedConstant(countArg, m_symbols);
            };
            if(ResolveInlineGenericLayout(*genericInfo, type, depth, resolveInner, parseCount, outSize, outAlign))
                return;
        }

        if(const BuiltinEnumInfo* builtinEnum = FindBuiltinEnum(name)){
            outSize = builtinEnum->byteSize;
            outAlign = builtinEnum->byteAlign;
            return;
        }
    }

    outSize = 8u;
    outAlign = 8u;
}

void LayoutOptimizer::markFieldArenaUsage(const TypeRef& fieldType, const ClassDecl& classDecl, FieldDecl& field, b8& inOutNeedsClassArena)const noexcept{
    if(classDecl.isSerialize)
        return;
    if(m_symbols.resolveRefMode(&fieldType) == ParamPassingMode::None){
        const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(&fieldType);
        const TypeLayoutAnalyzer layoutAnalyzer(m_symbols);
        if(unwrapped && SymbolTable::IsArenaBackedContainer(unwrapped->name)){
            field.usesClassArena = true;
            field.arenaFirstDefaultInit = IsArenaFirstCtorType(unwrapped->name);
            inOutNeedsClassArena = true;
            return;
        }
        if(unwrapped && layoutAnalyzer.isNonRootMotherArenaType(*unwrapped)){
            field.usesClassArena = true;
            field.arenaFirstDefaultInit = true;
            inOutNeedsClassArena = true;
            return;
        }
        if(unwrapped && layoutAnalyzer.isFixedArrayNeedingArenaDefaultInit(*unwrapped)){
            field.usesClassArena = true;
            inOutNeedsClassArena = true;
            return;
        }
        if(layoutAnalyzer.requiresMotherArena(fieldType))
            inOutNeedsClassArena = true;
    }
}

b8 LayoutOptimizer::validateAndInitClassLayout(const b8 hasPolymorphicBase, const b8 packSerialize, const b8 keepFieldOrder, ClassDecl& classDecl, MVector<ParseError>& errors){
    if(classDecl.isExtern){
        if(!classDecl.hasExplicitLayout){
            const auto resolveField = [&](const TypeRef& fieldType, usize& fieldSize, usize& fieldAlign)noexcept{
                resolveTypeSizeAndAlign(fieldType, fieldSize, fieldAlign);
            };
            ComputeSequentialExternClassLayout(classDecl, hasPolymorphicBase, resolveField, classDecl.totalSize, classDecl.totalAlign);
        }
        return true;
    }

    if(!classDecl.isImported && classDecl.isSerialize && m_symbols.hasPolymorphicInterface(classDecl)){
        ReportAdhdDiagnostic(m_arena, errors, classDecl.span, "'[serialize]' class cannot implement an interface (virtual table pointers cannot be binary serialized)");
        return false;
    }

    if(classDecl.isLogic || classDecl.isSubsystem || !classDecl.systemTypeName.empty() || (classDecl.concreteBase && classDecl.concreteBase->canBorrowMotherArena() && classDecl.concreteBase->needsClassArena))
        classDecl.needsClassArena = true;

    classDecl.orderedFields.clear();
    classDecl.orderedFields.reserve(classDecl.fields.size());

    for(FieldDecl* field : classDecl.fields){
        if(!field->type || field->isStatic)
            continue;

        if(!classDecl.isImported && __hidden_adhd_layout_optimizer::TypeReferencesClassByValue(*field->type, classDecl.name, m_symbols)){
            ReportAdhdDiagnostic(m_arena, errors, field->span, "recursive by-value class member layout is prohibited; use 'const'/'mut' reference or 'Vector<T>'");
            return false;
        }

        markFieldArenaUsage(*field->type, classDecl, *field, classDecl.needsClassArena);

        if(!classDecl.isImported && classDecl.isSerialize && !field->isTransient){
            const auto serializable = __hidden_adhd_layout_optimizer::ValidateSerializableType(*field->type, m_symbols, 0u);
            if(!serializable){
                ReportAdhdDiagnostic(m_arena, errors, field->span, serializable.error());
                return false;
            }
        }

        classDecl.orderedFields.push_back(field);
    }

    const b8 hasMotherArenaPointer = classDecl.canBorrowMotherArena() && classDecl.needsClassArena;
    finalizeClassFieldLayouts(classDecl, hasPolymorphicBase, hasMotherArenaPointer, packSerialize, keepFieldOrder, classDecl.orderedFields, classDecl.totalSize, classDecl.totalAlign);
    return true;
}

void LayoutOptimizer::recomputeClassLayout(ClassDecl& classDecl, const b8 hasPolymorphicBase, const b8 packSerialize, const b8 keepFieldOrder){
    if(classDecl.isExtern){
        if(!classDecl.hasExplicitLayout){
            const auto resolveField = [&](const TypeRef& fieldType, usize& fieldSize, usize& fieldAlign)noexcept{
                resolveTypeSizeAndAlign(fieldType, fieldSize, fieldAlign);
            };
            ComputeSequentialExternClassLayout(classDecl, hasPolymorphicBase, resolveField, classDecl.totalSize, classDecl.totalAlign);
        }
        return;
    }

    if(classDecl.isLogic || classDecl.isSubsystem || !classDecl.systemTypeName.empty() || (classDecl.concreteBase && classDecl.concreteBase->canBorrowMotherArena() && classDecl.concreteBase->needsClassArena))
        classDecl.needsClassArena = true;

    if(keepFieldOrder){
        classDecl.orderedFields.clear();
        classDecl.orderedFields.reserve(classDecl.fields.size());
        for(FieldDecl* field : classDecl.fields){
            if(!field || !field->type || field->isStatic)
                continue;
            classDecl.orderedFields.push_back(field);
        }
    }

    for(FieldDecl* field : classDecl.orderedFields){
        if(field && field->type)
            markFieldArenaUsage(*field->type, classDecl, *field, classDecl.needsClassArena);
    }

    const b8 hasMotherArenaPointer = classDecl.canBorrowMotherArena() && classDecl.needsClassArena;
    finalizeClassFieldLayouts(classDecl, hasPolymorphicBase, hasMotherArenaPointer, packSerialize, keepFieldOrder, classDecl.orderedFields, classDecl.totalSize, classDecl.totalAlign);
}

void LayoutOptimizer::finalizeClassFieldLayouts(const ClassDecl& decl, const b8 hasVtablePointer, const b8 hasMotherArenaPointer, MVector<FieldDecl*>& orderedFields, usize& outTotalSize, usize& outTotalAlign)const noexcept{
    const TypeLayoutAnalyzer analyzer(m_symbols);
    const b8 packSerialize = decl.isSerialize && !decl.recordAlignment && analyzer.shouldPackSerializeClass(orderedFields);
    const b8 keepFieldOrder = decl.isGpuReachable || analyzer.requiresDeclarationFieldOrder(decl, Span<const FieldDecl* const>(orderedFields.data(), orderedFields.size()));
    finalizeClassFieldLayouts(decl, hasVtablePointer, hasMotherArenaPointer, packSerialize, keepFieldOrder, orderedFields, outTotalSize, outTotalAlign);
}

void LayoutOptimizer::finalizeClassFieldLayouts(
    const ClassDecl& decl,
    const b8 hasVtablePointer,
    const b8 hasMotherArenaPointer,
    const b8 packSerialize,
    const b8 keepFieldOrder,
    MVector<FieldDecl*>& orderedFields,
    usize& outTotalSize,
    usize& outTotalAlign
)const noexcept{
    for(FieldDecl* field : orderedFields){
        if(!field || !field->type)
            continue;
        usize fieldSize = 8u;
        usize fieldAlign = 8u;
        resolveTypeSizeAndAlign(*field->type, fieldSize, fieldAlign);
        field->resolvedSize = fieldSize;
        field->resolvedAlign = packSerialize ? 1u : fieldAlign;
    }
    const usize baseBytes = decl.concreteBase ? decl.concreteBase->totalSize : (hasVtablePointer || decl.isExtensible ? 8u : 0u);
    const usize headerPointerCount = (baseBytes + 7u) / 8u + (hasMotherArenaPointer ? 1u : 0u);
    SortAndPackFields(keepFieldOrder, packSerialize, decl.concreteBase ? Max(decl.recordAlignment, decl.concreteBase->totalAlign) : decl.recordAlignment, headerPointerCount, orderedFields, outTotalSize, outTotalAlign);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

